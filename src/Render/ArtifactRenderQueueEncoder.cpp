module;

#include <QCoreApplication>
#include <QByteArray>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>
#include <QThread>
#include <QVariant>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>

module Artifact.Render.Queue.Encoder;

import Artifact.Render.Queue.Job;
import Encoder.FFmpegEncoder;
import Image.ImageF32x4_RGBA;
import Core.Diagnostics.Recorder;
import Core.Diagnostics.Snapshot;
import Core.Diagnostics.Trace;
import Time.Code;
import Configuration.LayeredConfigStore;

namespace Artifact {

    static QVariant xpuEncoderStartupOverride(
        const char* environmentName, const char* configKey,
        const char* legacyEnvironmentName = nullptr,
        bool reportConflict = true)
    {
        const QVariant configured = ArtifactCore::LayeredConfigStore::instance()
            .value(QString::fromLatin1(configKey));
        const QByteArray environmentValue = qgetenv(environmentName);
        const QByteArray legacyEnvironmentValue = legacyEnvironmentName
            ? qgetenv(legacyEnvironmentName) : QByteArray{};
        if (configured.isValid()) {
            if (reportConflict && (!environmentValue.isEmpty() ||
                                   !legacyEnvironmentValue.isEmpty())) {
                static std::atomic_flag reportedConflict = ATOMIC_FLAG_INIT;
                if (!reportedConflict.test_and_set(
                        std::memory_order_relaxed)) {
                    qWarning().noquote()
                        << "[StartupFlags]" << environmentName
                        << "is set in the environment but" << configKey
                        << "is set in ArtifactStartup.json; the JSON value wins.";
                }
            }
            return configured;
        }
        if (!environmentValue.isEmpty()) {
            return QString::fromLocal8Bit(environmentValue);
        }
        if (!legacyEnvironmentValue.isEmpty()) {
            return QString::fromLocal8Bit(legacyEnvironmentValue);
        }
        return {};
    }

    static QString xpuEncoderSpec()
    {
        static const QVariant setting = xpuEncoderStartupOverride(
            "ARTIFACT_XPU", "RenderQueue/XpuSpec", "ARTIFACT_HETERO", false);
        return setting.toString().trimmed().toLower();
    }

    static int xpuMaxHardwareEncoderCount()
    {
        static const int limit = [] {
            bool ok = false;
            const QVariant setting = xpuEncoderStartupOverride(
                "ARTIFACT_XPU_MAX_HW_ENCODERS",
                "RenderQueue/XpuMaxHwEncoders");
            const int configured = setting.toInt(&ok);
            return ok ? std::clamp(configured, 1, 16) : 2;
        }();
        return limit;
    }

    class XpuHardwareEncoderSlot final {
    public:
        XpuHardwareEncoderSlot() = default;
        XpuHardwareEncoderSlot(const XpuHardwareEncoderSlot&) = delete;
        XpuHardwareEncoderSlot& operator=(const XpuHardwareEncoderSlot&) = delete;
        ~XpuHardwareEncoderSlot() { release(); }

        bool tryAcquire()
        {
            if (held_) {
                return true;
            }
            auto& active = activeCount();
            int observed = active.load(std::memory_order_relaxed);
            const int limit = xpuMaxHardwareEncoderCount();
            while (observed < limit) {
                if (active.compare_exchange_weak(
                        observed, observed + 1,
                        std::memory_order_acq_rel,
                        std::memory_order_relaxed)) {
                    held_ = true;
                    return true;
                }
            }
            return false;
        }

        void release()
        {
            if (held_) {
                activeCount().fetch_sub(1, std::memory_order_acq_rel);
                held_ = false;
            }
        }

    private:
        static std::atomic<int>& activeCount()
        {
            static std::atomic<int> active{0};
            return active;
        }

        bool held_ = false;
    };

    static QString resolveFfmpegExePath()
    {
        const QString executable = QStringLiteral("ffmpeg.exe");
        const QString candidate = QDir(QCoreApplication::applicationDirPath()).filePath(executable);
        return QFileInfo::exists(candidate) ? QFileInfo(candidate).absoluteFilePath() : executable;
    }

    static bool ffmpegExeSupportsEncoder(const QString& ffmpegPath,
                                         const QString& encoderName)
    {
        if (ffmpegPath.trimmed().isEmpty() || encoderName.trimmed().isEmpty()) return false;
        QProcess probe;
        probe.setProcessChannelMode(QProcess::MergedChannels);
        probe.start(ffmpegPath, {QStringLiteral("-hide_banner"), QStringLiteral("-encoders")});
        if (!probe.waitForFinished(5000)) {
            probe.kill();
            probe.waitForFinished(1000);
            return false;
        }
        return QString::fromUtf8(probe.readAllStandardOutput())
            .contains(encoderName, Qt::CaseInsensitive);
    }

    // ffmpeg.exe が「エンコーダ一覧に載っている」だけでなく、実際にその
    // エンコーダを開けるかを 1 フレームの試しエンコードで検証する。NVENC 等は
    // ドライバ側の API バージョン不足で avcodec_open2 の時点で失敗するため、
    // -encoders の一覧だけでは判定できない（例: 同梱 ffmpeg は NVENC API 13.1 を
    // 要求するが実ドライバは 13.0 のみ）。事前に弾くことで Auto 経路が
    // ソフトウェア (libx264) へフォールバックできる。
    static bool ffmpegExeCanOpenEncoder(const QString& ffmpegPath,
                                        const QString& encoderName,
                                        const QStringList& deviceArgs,
                                        int width,
                                        int height,
                                        double fps)
    {
        if (ffmpegPath.trimmed().isEmpty() || encoderName.trimmed().isEmpty()) {
            return false;
        }
        const int probeWidth = std::max(64, width);
        const int probeHeight = std::max(64, height);
        const double probeFps = fps > 0.0 ? fps : 30.0;
        const bool vulkanEncoder = encoderName.endsWith(QStringLiteral("_vulkan"));

        QStringList args;
        args << QStringLiteral("-hide_banner")
             << QStringLiteral("-loglevel") << QStringLiteral("error");
        for (const QString& arg : deviceArgs) {
            args << arg;
        }
        args << QStringLiteral("-f") << QStringLiteral("rawvideo")
             << QStringLiteral("-pixel_format") << QStringLiteral("rgba")
             << QStringLiteral("-video_size")
             << QStringLiteral("%1x%2").arg(probeWidth).arg(probeHeight)
             << QStringLiteral("-framerate") << QString::number(probeFps, 'f', 6)
             << QStringLiteral("-i") << QStringLiteral("-")
             << QStringLiteral("-frames:v") << QStringLiteral("1")
             << QStringLiteral("-c:v") << encoderName;
        if (vulkanEncoder) {
            args << QStringLiteral("-vf") << QStringLiteral("format=rgba,hwupload");
        } else {
            args << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
        }
        args << QStringLiteral("-f") << QStringLiteral("null") << QStringLiteral("-");

        QProcess probe;
        probe.setProcessChannelMode(QProcess::MergedChannels);
        probe.start(ffmpegPath, args);
        if (!probe.waitForStarted(5000)) {
            probe.kill();
            probe.waitForFinished(1000);
            return false;
        }
        const QByteArray frame(
            static_cast<int>(static_cast<qint64>(probeWidth) * probeHeight * 4),
            '\0');
        probe.write(frame);
        probe.closeWriteChannel();
        if (!probe.waitForFinished(10000)) {
            probe.kill();
            probe.waitForFinished(1000);
            return false;
        }
        return probe.exitStatus() == QProcess::NormalExit && probe.exitCode() == 0;
    }

    enum class VideoEncodeBackendKind {
        Auto,
        Pipe,
        PipeHardware,
        PipeVulkan,
        Native,
        GPU
    };

    static VideoEncodeBackendKind parseVideoEncodeBackend(const QString& backend)
    {
        const QString value = backend.trimmed().toLower();
        if (value == QLatin1String("pipe-hw") || value == QLatin1String("pipe-hw (nvenc)")
            || value == QLatin1String("ffmpeg-hw")
            || value == QLatin1String("hardware") || value == QLatin1String("hw")) {
            return VideoEncodeBackendKind::PipeHardware;
        }
        if (value == QLatin1String("pipe-vulkan") || value == QLatin1String("ffmpeg-vulkan")
            || value == QLatin1String("vulkan-hw") || value == QLatin1String("vulkan")) {
            return VideoEncodeBackendKind::PipeVulkan;
        }
        if (value == QLatin1String("pipe") || value == QLatin1String("ffmpeg.exe") || value == QLatin1String("ffmpeg")) {
            return VideoEncodeBackendKind::Pipe;
        }
        if (value == QLatin1String("native") || value == QLatin1String("api") || value == QLatin1String("ffmpegapi")) {
            return VideoEncodeBackendKind::Native;
        }
        if (value == QLatin1String("gpu") || value == QLatin1String("hardware")) {
            return VideoEncodeBackendKind::GPU;
        }
        return VideoEncodeBackendKind::Auto;
    }

    QString normalizeVideoEncodeBackendName(const QString& backend)
    {
        switch (parseVideoEncodeBackend(backend)) {
        case VideoEncodeBackendKind::Pipe:
            return QStringLiteral("pipe");
        case VideoEncodeBackendKind::PipeHardware:
            return QStringLiteral("pipe-hw");
        case VideoEncodeBackendKind::PipeVulkan:
            return QStringLiteral("pipe-vulkan");
        case VideoEncodeBackendKind::Native:
            return QStringLiteral("native");
        case VideoEncodeBackendKind::GPU:
            return QStringLiteral("gpu");
        case VideoEncodeBackendKind::Auto:
        default:
            return QStringLiteral("auto");
        }
    }

    static QString hardwareEncoderNameForCodec(const QString& codec)
    {
        const QString c = codec.trimmed().toLower();
        const QStringList candidates = [&]() {
            if (c == QStringLiteral("h264")) {
                return QStringList{QStringLiteral("h264_nvenc"), QStringLiteral("h264_qsv"), QStringLiteral("h264_amf"), QStringLiteral("h264_vaapi")};
            }
            if (c == QStringLiteral("h265")) {
                return QStringList{QStringLiteral("hevc_nvenc"), QStringLiteral("hevc_qsv"), QStringLiteral("hevc_amf"), QStringLiteral("hevc_vaapi")};
            }
            if (c == QStringLiteral("vp9")) {
                return QStringList{QStringLiteral("vp9_qsv"), QStringLiteral("vp9_vaapi")};
            }
            return QStringList{};
        }();

        for (const auto& name : candidates) {
            if (ArtifactCore::FFmpegEncoder::isEncoderAvailableByName(name)) {
                return name;
            }
        }
        return QString();
    }

    QString normalizeRenderBackend(const QString& backend)
    {
        const QString value = backend.trimmed().toLower();
        if (value == QLatin1String("gpu") || value == QLatin1String("diligent") || value == QLatin1String("hardware")) {
            return QStringLiteral("gpu");
        }
        if (value == QLatin1String("cpu") || value == QLatin1String("software") || value == QLatin1String("qpainter") || value == QLatin1String("qpaint")) {
            return QStringLiteral("cpu");
        }
        if (value == QLatin1String("external") || value == QLatin1String("external-cycles") || value == QLatin1String("process") || value == QLatin1String("outofprocess")) {
            return QStringLiteral("external");
        }
        return QStringLiteral("auto");
    }

    QString deriveContainerFromJob(const ArtifactRenderJob& job)
    {
        const QFileInfo info(job.outputPath.trimmed());
        const QString suffix = info.suffix().toLower();
        if (!suffix.isEmpty()) {
            return suffix;
        }
        const QString fmt = job.outputFormat.trimmed().toLower();
        // 固有形式を先に見る。"XXX Sequence" 一律で png に落とすと
        // EXR/DPX などの連番ジョブが黙って PNG になるため。
        if (fmt.contains(QStringLiteral("exr"))) {
            return QStringLiteral("exr");
        }
        if (fmt.contains(QStringLiteral("tiff")) || fmt.contains(QStringLiteral("tif"))) {
            return QStringLiteral("tiff");
        }
        if (fmt.contains(QStringLiteral("dpx"))) {
            return QStringLiteral("dpx");
        }
        if (fmt.contains(QStringLiteral("hdr"))) {
            return QStringLiteral("hdr");
        }
        if (fmt.contains(QStringLiteral("tga"))) {
            return QStringLiteral("tga");
        }
        if (fmt.contains(QStringLiteral("jpeg")) || fmt.contains(QStringLiteral("jpg"))) {
            return QStringLiteral("jpeg");
        }
        if (fmt.contains(QStringLiteral("bmp"))) {
            return QStringLiteral("bmp");
        }
        if (fmt.contains(QStringLiteral("sequence")) || fmt == QStringLiteral("png")) {
            return QStringLiteral("png");
        }
        if (fmt.contains(QStringLiteral("webm"))) {
            return QStringLiteral("webm");
        }
        if (fmt.contains(QStringLiteral("mkv")) || fmt.contains(QStringLiteral("matroska"))) {
            return QStringLiteral("mkv");
        }
        if (fmt.contains(QStringLiteral("mov")) || fmt.contains(QStringLiteral("qt"))) {
            return QStringLiteral("mov");
        }
        if (fmt.contains(QStringLiteral("avi"))) {
            return QStringLiteral("avi");
        }
        if (fmt.contains(QStringLiteral("wmv"))) {
            return QStringLiteral("wmv");
        }
        if (fmt.contains(QStringLiteral("gif"))) {
            return QStringLiteral("gif");
        }
        if (fmt.contains(QStringLiteral("apng"))) {
            return QStringLiteral("apng");
        }
        if (fmt.contains(QStringLiteral("webp"))) {
            return QStringLiteral("webp");
        }
        // Audio-only containers. "Audio (MP3)" style preset names must resolve
        // before the generic fallthrough below.
        if (fmt.contains(QStringLiteral("mp3"))) {
            return QStringLiteral("mp3");
        }
        if (fmt.contains(QStringLiteral("flac"))) {
            return QStringLiteral("flac");
        }
        if (fmt.contains(QStringLiteral("ogg")) || fmt.contains(QStringLiteral("vorbis"))) {
            return QStringLiteral("ogg");
        }
        if (fmt.contains(QStringLiteral("m4a"))) {
            return QStringLiteral("m4a");
        }
        if (fmt.contains(QStringLiteral("wav")) || fmt.contains(QStringLiteral("wave"))) {
            return QStringLiteral("wav");
        }
        if (fmt.contains(QStringLiteral("h.264")) || fmt.contains(QStringLiteral("h264")) ||
            fmt.contains(QStringLiteral("avc")) || fmt.contains(QStringLiteral("mpeg4"))) {
            return QStringLiteral("mp4");
        }
        if (fmt.contains(QStringLiteral("h.265")) || fmt.contains(QStringLiteral("h265")) ||
            fmt.contains(QStringLiteral("hevc"))) {
            return QStringLiteral("mkv");
        }
        if (!fmt.isEmpty()) {
            return fmt;
        }
        return QStringLiteral("mp4");
    }

    static QString sanitizeFileComponent(QString value)
    {
        value = value.trimmed();
        if (value.isEmpty()) {
            return QStringLiteral("output");
        }
        value.replace(QRegularExpression(QStringLiteral(R"([\\/:*?"<>|]+)")), QStringLiteral("_"));
        value.replace(QRegularExpression(QStringLiteral(R"(\s+)")), QStringLiteral("_"));
        value.remove(QRegularExpression(QStringLiteral(R"(^[._-]+)")));
        value.remove(QRegularExpression(QStringLiteral(R"([._-]+$)")));
        return value.isEmpty() ? QStringLiteral("output") : value;
    }

    static QString defaultOutputStemForJob(const ArtifactRenderJob& job)
    {
        const QString jobName = sanitizeFileComponent(job.jobName);
        if (jobName != QStringLiteral("output")) {
            return jobName;
        }
        const QString compName = sanitizeFileComponent(job.compositionName);
        return compName == QStringLiteral("output") ? QStringLiteral("output") : compName;
    }

    QString defaultOutputPathForJob(const ArtifactRenderJob& job)
    {
        const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
        const QDir baseDir(desktop.isEmpty() ? QDir::homePath() : desktop);
        const QString stem = defaultOutputStemForJob(job);

        const QString format = job.outputFormat.trimmed().toLower();
        if (format.contains(QStringLiteral("sequence")) ||
            format == QStringLiteral("png") ||
            format == QStringLiteral("exr") ||
            format == QStringLiteral("tiff") ||
            format == QStringLiteral("tif") ||
            format == QStringLiteral("jpeg") ||
            format == QStringLiteral("jpg") ||
            format == QStringLiteral("bmp") ||
            format == QStringLiteral("dpx") ||
            format == QStringLiteral("hdr") ||
            format == QStringLiteral("tga")) {
            return baseDir.filePath(QStringLiteral("%1_sequence").arg(stem));
        }

        const QString ext = Artifact::deriveContainerFromJob(job);
        return baseDir.filePath(QStringLiteral("%1.%2").arg(stem, ext));
    }

    bool isImageSequenceContainer(const QString& format)
    {
        const QString value = format.trimmed().toLower();
        return value.contains(QStringLiteral("sequence")) ||
               value == QStringLiteral("png") ||
               value == QStringLiteral("exr") ||
               value == QStringLiteral("tiff") ||
               value == QStringLiteral("tif") ||
               value == QStringLiteral("jpeg") ||
               value == QStringLiteral("jpg") ||
               value == QStringLiteral("bmp") ||
               value == QStringLiteral("dpx") ||
               value == QStringLiteral("hdr") ||
               value == QStringLiteral("tga") ||
               value == QStringLiteral("svg");
    }

    QString sequenceExtension(const QString& format, const QString& codec)
    {
        const QString fmt = format.trimmed().toLower();
        const QString cdc = codec.trimmed().toLower();
        // Check codec first, then format
        for (const auto& s : {cdc, fmt}) {
            if (s.contains("exr"))  return QStringLiteral("exr");
            if (s.contains("tiff") || s.contains("tif")) return QStringLiteral("tiff");
            if (s.contains("dpx"))  return QStringLiteral("dpx");
            if (s.contains("hdr"))  return QStringLiteral("hdr");
            if (s.contains("tga"))  return QStringLiteral("tga");
            if (s.contains("jpeg") || s.contains("jpg")) return QStringLiteral("jpg");
            if (s.contains("webp")) return QStringLiteral("webp");
            if (s.contains("bmp"))  return QStringLiteral("bmp");
            if (s.contains("png"))  return QStringLiteral("png");
            if (s.contains("svg"))  return QStringLiteral("svg");
        }
        return QStringLiteral("png"); // default
    }

    bool isVideoContainer(const QString& format)
    {
        const QString value = format.trimmed().toLower();
        return value == QStringLiteral("mp4") ||
               value == QStringLiteral("mov") ||
               value == QStringLiteral("avi") ||
               value == QStringLiteral("mkv") ||
               value == QStringLiteral("webm") ||
               value == QStringLiteral("wmv") ||
               value == QStringLiteral("gif") ||
               value == QStringLiteral("apng") ||
               value == QStringLiteral("webp");
    }

    bool isAudioContainer(const QString& format)
    {
        const QString value = format.trimmed().toLower();
        // Audio-only deliverables. WAV is written natively; the rest are
        // produced from the WAV mix by FFmpegAudioEncoder::encodeAudio.
        return value == QStringLiteral("wav") ||
               value == QStringLiteral("mp3") ||
               value == QStringLiteral("flac") ||
               value == QStringLiteral("ogg") ||
               value == QStringLiteral("m4a") ||
               value == QStringLiteral("aac");
    }

    // Audio codec that a compressed audio-only container implies. Returns an
    // empty string for WAV, whose PCM flavour comes from job.codec instead.
    QString audioCodecForContainer(const QString& format)
    {
        const QString value = format.trimmed().toLower();
        if (value == QStringLiteral("mp3")) return QStringLiteral("mp3");
        if (value == QStringLiteral("flac")) return QStringLiteral("flac");
        if (value == QStringLiteral("ogg")) return QStringLiteral("vorbis");
        if (value == QStringLiteral("m4a") || value == QStringLiteral("aac")) {
            return QStringLiteral("aac");
        }
        return {};
    }

    QString normalizeCodecName(const QString& codec)
    {
        const QString value = codec.trimmed().toLower();
        if (value.isEmpty() || value == QStringLiteral("h.264") || value == QStringLiteral("h264") ||
            value == QStringLiteral("avc") || value == QStringLiteral("libx264")) {
            return QStringLiteral("h264");
        }
        if (value == QStringLiteral("h.265") || value == QStringLiteral("h265") ||
            value == QStringLiteral("hevc") || value == QStringLiteral("libx265")) {
            return QStringLiteral("h265");
        }
        if (value == QStringLiteral("prores") || value == QStringLiteral("apple_prores")) {
            return QStringLiteral("prores");
        }
        if (value == QStringLiteral("mjpeg") || value == QStringLiteral("motion_jpeg")) {
            return QStringLiteral("mjpeg");
        }
        if (value == QStringLiteral("dnxhd")) {
            return QStringLiteral("dnxhd");
        }
        if (value == QStringLiteral("wmv") || value == QStringLiteral("wmv2")) {
            return QStringLiteral("wmv2");
        }
        if (value == QStringLiteral("rawvideo")) {
            return QStringLiteral("rawvideo");
        }
        if (value == QStringLiteral("png")) {
            return QStringLiteral("png");
        }
        if (value == QStringLiteral("gif")) {
            return QStringLiteral("gif");
        }
        if (value == QStringLiteral("apng")) {
            return QStringLiteral("apng");
        }
        if (value == QStringLiteral("webp")) {
            return QStringLiteral("webp");
        }
        if (value == QStringLiteral("vp9") || value == QStringLiteral("libvpx-vp9")) {
            return QStringLiteral("vp9");
        }
        // Audio-only display names from the output settings dialog. PCM 16/24-bit
        // both resolve to the bit-depth-specific FFmpeg PCM codec the WAV writer
        // selects from job.codec.
        if (value == QStringLiteral("pcm 16-bit") || value == QStringLiteral("pcm16")) {
            return QStringLiteral("pcm_s16le");
        }
        if (value == QStringLiteral("pcm 24-bit") || value == QStringLiteral("pcm24") ||
            value == QStringLiteral("pcm")) {
            return QStringLiteral("pcm_s24le");
        }
        if (value == QStringLiteral("vorbis") || value == QStringLiteral("ogg")) {
            return QStringLiteral("vorbis");
        }
        if (value == QStringLiteral("flac")) {
            return QStringLiteral("flac");
        }
        if (value == QStringLiteral("mp3")) {
            return QStringLiteral("mp3");
        }
        if (value == QStringLiteral("aac") || value == QStringLiteral("m4a")) {
            return QStringLiteral("aac");
        }
        if (value == QStringLiteral("opus")) {
            return QStringLiteral("opus");
        }
        return value;
    }

    static QString ffmpegPipeEncoderName(const QString& codec, bool preferHardware = false)
    {
        const QString value = normalizeCodecName(codec);
        if (preferHardware) {
            if (value == QStringLiteral("h264")) return QStringLiteral("h264_nvenc");
            if (value == QStringLiteral("h265")) return QStringLiteral("hevc_nvenc");
        }
        if (value == QStringLiteral("h264")) return QStringLiteral("libx264");
        if (value == QStringLiteral("h265")) return QStringLiteral("libx265");
        if (value == QStringLiteral("prores")) return QStringLiteral("prores_ks");
        if (value == QStringLiteral("dnxhd")) return QStringLiteral("dnxhd");
        if (value == QStringLiteral("wmv2")) return QStringLiteral("wmv2");
        if (value == QStringLiteral("rawvideo")) return QStringLiteral("rawvideo");
        if (value == QStringLiteral("mjpeg")) return QStringLiteral("mjpeg");
        if (value == QStringLiteral("png")) return QStringLiteral("png");
        if (value == QStringLiteral("gif")) return QStringLiteral("gif");
        if (value == QStringLiteral("apng")) return QStringLiteral("apng");
        if (value == QStringLiteral("webp")) return QStringLiteral("libwebp_anim");
        if (value == QStringLiteral("vp9")) return QStringLiteral("libvpx-vp9");
        return QStringLiteral("libx264");
    }

    static QString ffmpegPipeVulkanEncoderName(const QString& codec)
    {
        const QString value = normalizeCodecName(codec);
        if (value == QStringLiteral("h264")) return QStringLiteral("h264_vulkan");
        if (value == QStringLiteral("h265")) return QStringLiteral("hevc_vulkan");
        return QString();
    }

    static QString normalizeProresProfile(const QString& profile)
    {
        const QString value = profile.trimmed().toLower();
        if (value.isEmpty() || value == QStringLiteral("422") || value == QStringLiteral("hq") || value == QStringLiteral("prores422")) {
            return QStringLiteral("hq");
        }
        if (value == QStringLiteral("4444") || value == QStringLiteral("prores4444")) {
            return QStringLiteral("4444");
        }
        if (value == QStringLiteral("lt") || value == QStringLiteral("proxy") || value == QStringLiteral("standard")) {
            return value;
        }
        return QStringLiteral("hq");
    }

    static QString ffmpegPipeProresProfileFlag(const QString& profile)
    {
        const QString value = normalizeProresProfile(profile);
        if (value == QStringLiteral("4444")) return QStringLiteral("4");
        if (value == QStringLiteral("lt")) return QStringLiteral("2");
        if (value == QStringLiteral("proxy")) return QStringLiteral("1");
        if (value == QStringLiteral("standard")) return QStringLiteral("3");
        return QStringLiteral("3");
    }

    static QString ffmpegPipePixelFormat(const QString& codec, const QString& codecProfile = QString())
    {
        const QString value = normalizeCodecName(codec);
        if (value == QStringLiteral("prores")) {
            const QString profile = normalizeProresProfile(codecProfile);
            if (profile == QStringLiteral("4444")) {
                return QStringLiteral("yuva444p10le");
            }
            return QStringLiteral("yuv422p10le");
        }
        if (value == QStringLiteral("h265") &&
            codecProfile.trimmed().compare(QStringLiteral("main10"), Qt::CaseInsensitive) == 0) {
            return QStringLiteral("yuv420p10le");
        }
        if (value == QStringLiteral("mjpeg")) return QStringLiteral("yuvj420p");
        if (value == QStringLiteral("png")) return QStringLiteral("rgba");
        if (value == QStringLiteral("gif")) return QStringLiteral("pal8");
        if (value == QStringLiteral("apng")) return QStringLiteral("rgba");
        if (value == QStringLiteral("webp")) return QStringLiteral("rgba");
        return QStringLiteral("yuv420p");
    }

    QString alphaStateName(ArtifactRenderJob::AlphaState state)
    {
        switch (state) {
        case ArtifactRenderJob::AlphaState::Opaque:
            return QStringLiteral("opaque");
        case ArtifactRenderJob::AlphaState::Straight:
            return QStringLiteral("straight");
        case ArtifactRenderJob::AlphaState::Premultiplied:
            return QStringLiteral("premultiplied");
        case ArtifactRenderJob::AlphaState::AlphaOnly:
            return QStringLiteral("alpha-only");
        case ArtifactRenderJob::AlphaState::Auto:
        default:
            return QStringLiteral("auto");
        }
    }

    ArtifactRenderJob::AlphaState alphaStateFromName(const QString& name, bool* ok)
    {
        const QString value = name.trimmed().toLower();
        if (ok) *ok = true;
        if (value == QStringLiteral("opaque") || value == QStringLiteral("rgb")) {
            return ArtifactRenderJob::AlphaState::Opaque;
        }
        if (value == QStringLiteral("straight") || value == QStringLiteral("unpremultiplied")) {
            return ArtifactRenderJob::AlphaState::Straight;
        }
        if (value == QStringLiteral("premultiplied")) {
            return ArtifactRenderJob::AlphaState::Premultiplied;
        }
        if (value == QStringLiteral("alpha-only") || value == QStringLiteral("alpha_only") ||
            value == QStringLiteral("alphaonly") || value == QStringLiteral("alpha")) {
            return ArtifactRenderJob::AlphaState::AlphaOnly;
        }
        if (value.isEmpty() || value == QStringLiteral("auto")) {
            return ArtifactRenderJob::AlphaState::Auto;
        }
        if (ok) *ok = false;
        return ArtifactRenderJob::AlphaState::Auto;
    }

    bool alphaStateCarriesAlpha(ArtifactRenderJob::AlphaState state)
    {
        return state == ArtifactRenderJob::AlphaState::Straight ||
               state == ArtifactRenderJob::AlphaState::Premultiplied ||
               state == ArtifactRenderJob::AlphaState::AlphaOnly;
    }

    bool outputFormatCarriesAlpha(const ArtifactRenderJob& job)
    {
        const QString format = Artifact::deriveContainerFromJob(job);
        if (format == QStringLiteral("png") || format == QStringLiteral("exr") ||
            format == QStringLiteral("tiff") || format == QStringLiteral("apng") ||
            format == QStringLiteral("webp")) {
            return true;
        }
        const QString codec = normalizeCodecName(job.codec);
        if (codec == QStringLiteral("prores")) {
            return normalizeProresProfile(job.codecProfile) == QStringLiteral("4444");
        }
        return codec == QStringLiteral("png") || codec == QStringLiteral("apng") ||
               codec == QStringLiteral("webp") || codec == QStringLiteral("vp9");
    }

    ArtifactRenderJob::AlphaState effectiveAlphaStateForJob(const ArtifactRenderJob& job)
    {
        if (job.alphaState != ArtifactRenderJob::AlphaState::Auto) {
            return job.alphaState;
        }
        // Auto resolves only the combinations that already carried alpha
        // before the contract existed, so old jobs keep their old output.
        const QString codec = normalizeCodecName(job.codec);
        if (codec == QStringLiteral("png") || codec == QStringLiteral("apng") ||
            codec == QStringLiteral("webp")) {
            return ArtifactRenderJob::AlphaState::Straight;
        }
        if (codec == QStringLiteral("prores") &&
            normalizeProresProfile(job.codecProfile) == QStringLiteral("4444")) {
            return ArtifactRenderJob::AlphaState::Straight;
        }
        return ArtifactRenderJob::AlphaState::Opaque;
    }

    QString ffmpegPixelFormatForJob(const ArtifactRenderJob& job)
    {
        const QString legacy = ffmpegPipePixelFormat(job.codec, job.codecProfile);
        const ArtifactRenderJob::AlphaState state = effectiveAlphaStateForJob(job);
        if (!alphaStateCarriesAlpha(state)) {
            // An explicit Opaque request must also remove alpha from formats
            // whose profile would otherwise imply it (e.g. ProRes 4444).
            if (job.alphaState == ArtifactRenderJob::AlphaState::Opaque &&
                normalizeCodecName(job.codec) == QStringLiteral("prores") &&
                normalizeProresProfile(job.codecProfile) == QStringLiteral("4444")) {
                return QStringLiteral("yuv422p10le");
            }
            const QString codec = normalizeCodecName(job.codec);
            if (job.alphaState == ArtifactRenderJob::AlphaState::Opaque &&
                (codec == QStringLiteral("png") || codec == QStringLiteral("apng") ||
                 codec == QStringLiteral("webp"))) {
                return QStringLiteral("rgb24");
            }
            return legacy;
        }
        // Auto is handled by the legacy table above. An explicit state is a
        // deliberate request, so honour it at the codec level even when the
        // container is a poor fit; preflight reports that mismatch separately.
        if (job.alphaState == ArtifactRenderJob::AlphaState::Auto) {
            return legacy;
        }
        // AlphaOnly is rejected by preflight; keep a valid format here so an
        // accidental run still produces a playable file instead of failing late.
        if (state == ArtifactRenderJob::AlphaState::AlphaOnly) {
            return legacy;
        }
        const QString codec = normalizeCodecName(job.codec);
        if (codec == QStringLiteral("prores")) {
            return normalizeProresProfile(job.codecProfile) == QStringLiteral("4444")
                ? QStringLiteral("yuva444p10le") : legacy;
        }
        if (codec == QStringLiteral("png") || codec == QStringLiteral("apng") ||
            codec == QStringLiteral("webp")) {
            return QStringLiteral("rgba");
        }
        if (codec == QStringLiteral("h264") || codec == QStringLiteral("h265") ||
            codec == QStringLiteral("vp9")) {
            return QStringLiteral("yuva420p");
        }
        return legacy;
    }

    bool videoOutputUsesYuv(const ArtifactRenderJob& job)
    {
        const QString pixelFormat = ffmpegPixelFormatForJob(job).trimmed().toLower();
        return pixelFormat.startsWith(QStringLiteral("yuv")) ||
               pixelFormat.startsWith(QStringLiteral("yuva"));
    }

    static QStringList ffmpegPipeQualityArgs(const ArtifactRenderJob& job, bool preferHardware = false)
    {
        const QString value = normalizeCodecName(job.codec);
        // Bitrate mode makes the Bitrate field authoritative. Hardware encoders
        // were already bitrate-based, so only the software branch changes.
        const bool bitrateMode = job.rateControlMode == ArtifactRenderJob::RateControlMode::Bitrate;
        const int targetBitrate = std::max(1, job.bitrate) * 1000;
        QStringList args;
        if (preferHardware && (value == QStringLiteral("h264") || value == QStringLiteral("h265"))) {
            args << QStringLiteral("-preset") << QStringLiteral("p5")
                 << QStringLiteral("-b:v") << QString::number(targetBitrate)
                 << QStringLiteral("-maxrate") << QString::number(std::max(1, job.bitrate) * 1200)
                 << QStringLiteral("-bufsize") << QString::number(std::max(1, job.bitrate) * 2000);
            return args;
        }
        if (value == QStringLiteral("h264") || value == QStringLiteral("h265")) {
            args << QStringLiteral("-preset") << QStringLiteral("slow");
            if (bitrateMode) {
                args << QStringLiteral("-b:v") << QString::number(targetBitrate);
            } else {
                args << QStringLiteral("-crf") << QString::number(std::clamp(job.crf, 0, 51));
            }
            const QString profile = value == QStringLiteral("h265")
                ? (job.codecProfile.trimmed().compare(QStringLiteral("main10"), Qt::CaseInsensitive) == 0
                       ? QStringLiteral("main10")
                       : QStringLiteral("main"))
                : QStringLiteral("high");
            args << QStringLiteral("-profile:v") << profile;
            return args;
        }
        if (value == QStringLiteral("vp9")) {
            if (bitrateMode) {
                args << QStringLiteral("-b:v") << QString::number(targetBitrate);
            } else {
                args << QStringLiteral("-b:v") << QStringLiteral("0")
                     << QStringLiteral("-crf") << QString::number(std::clamp(job.crf, 0, 51));
            }
            args << QStringLiteral("-deadline") << QStringLiteral("good")
                 << QStringLiteral("-cpu-used") << QStringLiteral("2");
            return args;
        }
        if (value == QStringLiteral("prores")) {
            args << QStringLiteral("-profile:v") << ffmpegPipeProresProfileFlag(job.codecProfile);
            return args;
        }
        if (value == QStringLiteral("mjpeg")) {
            args << QStringLiteral("-q:v") << QStringLiteral("2");
            return args;
        }
        if (value == QStringLiteral("gif")) {
            args << QStringLiteral("-loop") << QStringLiteral("0");
            return args;
        }
        if (value == QStringLiteral("apng")) {
            args << QStringLiteral("-plays") << QStringLiteral("0");
            return args;
        }
        if (value == QStringLiteral("webp")) {
            args << QStringLiteral("-loop") << QStringLiteral("0");
            return args;
        }
        return args;
    }

    // XPU P3: エンコードスレッド数。0=encoder default（現行動作）。
    // プリセット・画質設定には触らない（NFR-6）。
    static int xpuEncoderThreadCount()
    {
        bool ok = false;
        static const QVariant setting = xpuEncoderStartupOverride(
            "ARTIFACT_XPU_ENCODER_THREADS",
            "RenderQueue/XpuEncoderThreads");
        const int configured = setting.toInt(&ok);
        const int value = ok ? std::clamp(configured, 0, 64) : 0;
        if (!xpuEncoderSpec().contains(QStringLiteral("mixed=on"))) {
            return value;
        }
        const int hardwareThreads = std::max(
            1, QThread::idealThreadCount());
        const int mixedBudget = std::max(1, hardwareThreads - 3);
        // Zero means FFmpeg's automatic count outside mixed XPU jobs. Mixed
        // rendering shares CPU capacity with the encoder, so make the default
        // bounded and cap explicit requests to the host's usable threads.
        return value > 0 ? std::min(value, mixedBudget) : 1;
    }

    // XPU P3: preset override for bench (output-varying, opt-in).
    // ARTIFACT_XPU_PRESET / ARTIFACT_XPU=preset=<value> で上書き。
    // 未設定時は従来の "slow"（GPU時は "p4"）を維持。
    static QString xpuPresetOverride()
    {
        static const QVariant directSetting = xpuEncoderStartupOverride(
            "ARTIFACT_XPU_PRESET", "RenderQueue/XpuPreset");
        const QString direct = directSetting.toString().trimmed().toLower();
        if (directSetting.isValid()) {
            return direct;
        }
        const QString spec = xpuEncoderSpec();
        const QString key = QStringLiteral("preset=");
        const int idx = spec.indexOf(key);
        if (idx >= 0) {
            const QString rest = spec.mid(idx + key.size()).trimmed();
            const int end = rest.indexOf(QRegularExpression(QStringLiteral("[,; ]")));
            const QString value = (end >= 0 ? rest.left(end) : rest).trimmed();
            if (!value.isEmpty()) {
                return value;
            }
        }
        return {};
    }

    static ArtifactCore::FFmpegEncoderSettings buildNativeVideoSettings(
        const ArtifactRenderJob& job,
        bool applyXpuPresetOverride = true)
    {
        ArtifactCore::FFmpegEncoderSettings settings;
        settings.threadCount = xpuEncoderThreadCount();
        const QString presetOverride = xpuPresetOverride();
        settings.width = std::max(1, job.resolutionWidth);
        settings.height = std::max(1, job.resolutionHeight);
        settings.fps = job.frameRate > 0.0 ? job.frameRate : 30.0;
        // Carry the composition's TimeCode into the encoder so the container gets a
        // tmcd track. -1 keeps the previous "no timecode" behaviour.
        settings.startTimeCodeFrame = job.startTimeCodeFrame;
        settings.dropFrame = job.dropFrame;
        settings.bitrateKbps = std::max(1, job.bitrate);
        settings.rateControlMode = job.rateControlMode == ArtifactRenderJob::RateControlMode::Bitrate
            ? ArtifactCore::RateControlMode::Bitrate
            : ArtifactCore::RateControlMode::Crf;
        const int jobCrf = std::clamp(job.crf, 0, 51);
        const QString codec = normalizeCodecName(job.codec);
        if (codec == QStringLiteral("h264")) {
            settings.videoCodec = QStringLiteral("h264");
            settings.preset = QStringLiteral("slow");
            settings.crf = jobCrf;
            settings.gopSize = std::max(1, static_cast<int>(std::round(settings.fps * 2.0)));
            settings.profile = QStringLiteral("high");
            settings.zerolatency = false;
        } else if (codec == QStringLiteral("h265")) {
            settings.videoCodec = QStringLiteral("h265");
            settings.preset = QStringLiteral("slow");
            settings.crf = jobCrf;
            settings.gopSize = std::max(1, static_cast<int>(std::round(settings.fps * 2.0)));
            settings.profile = job.codecProfile.trimmed().compare(
                QStringLiteral("main10"), Qt::CaseInsensitive) == 0
                    ? QStringLiteral("main10")
                    : QStringLiteral("main");
            settings.zerolatency = false;
        } else if (codec == QStringLiteral("prores")) {
            settings.videoCodec = QStringLiteral("prores");
            settings.preset = QStringLiteral("slow");
            settings.profile = normalizeProresProfile(job.codecProfile);
            settings.zerolatency = false;
        } else if (codec == QStringLiteral("mjpeg")) {
            settings.videoCodec = QStringLiteral("mjpeg");
            settings.preset = QStringLiteral("slow");
            settings.zerolatency = false;
        } else if (codec == QStringLiteral("png")) {
            settings.videoCodec = QStringLiteral("png");
            settings.preset = QStringLiteral("slow");
            settings.zerolatency = false;
        } else if (codec == QStringLiteral("gif")) {
            settings.videoCodec = QStringLiteral("gif");
            settings.container = QStringLiteral("gif");
            settings.preset = QStringLiteral("slow");
            settings.zerolatency = false;
        } else if (codec == QStringLiteral("apng")) {
            settings.videoCodec = QStringLiteral("apng");
            settings.container = QStringLiteral("apng");
            settings.preset = QStringLiteral("slow");
            settings.zerolatency = false;
        } else if (codec == QStringLiteral("webp")) {
            settings.videoCodec = QStringLiteral("webp");
            settings.container = QStringLiteral("webp");
            settings.preset = QStringLiteral("slow");
            settings.zerolatency = false;
        } else if (codec == QStringLiteral("vp9")) {
            settings.videoCodec = QStringLiteral("vp9");
            settings.preset = QStringLiteral("slow");
            settings.crf = jobCrf;
            settings.gopSize = std::max(1, static_cast<int>(std::round(settings.fps * 2.0)));
            settings.zerolatency = false;
        } else {
            settings.videoCodec = codec;
            settings.preset = QStringLiteral("slow");
            settings.crf = jobCrf;
            settings.gopSize = std::max(1, static_cast<int>(std::round(settings.fps * 2.0)));
            settings.zerolatency = false;
        }
        if (applyXpuPresetOverride && !presetOverride.isEmpty()) {
            settings.preset = presetOverride;
        }
        settings.container = Artifact::deriveContainerFromJob(job);
        // Any explicit state overrides the codec default; Auto keeps the
        // previous behaviour of the native backend.
        if (codec == QStringLiteral("h265") && settings.profile == QStringLiteral("main10") &&
            !alphaStateCarriesAlpha(effectiveAlphaStateForJob(job))) {
            settings.pixelFormat = QStringLiteral("yuv420p10le");
        } else if (job.alphaState != ArtifactRenderJob::AlphaState::Auto) {
            settings.pixelFormat = ffmpegPixelFormatForJob(job);
        }
        settings.hdrColorSpace = videoOutputUsesYuv(job)
            ? ArtifactCore::HDRColorSpace::SDR_BT709
            : ArtifactCore::HDRColorSpace::SDR_SRGB;
        return settings;
    }

    bool sequenceVideoOutputOptionsForJob(
        const ArtifactRenderJob& job,
        SequenceVideoOutputOptions* options,
        QStringList* formatArguments,
        QString* errorMessage)
    {
        if (!options || !formatArguments) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("Sequence video output options are unavailable.");
            }
            return false;
        }

        const QString format = deriveContainerFromJob(job).trimmed().toLower();
        QString codec = job.codec.trimmed().isEmpty()
            ? QStringLiteral("h264")
            : normalizeCodecName(job.codec);
        if (format == QStringLiteral("webm") && job.codec.trimmed().isEmpty()) {
            codec = QStringLiteral("vp9");
        } else if (format == QStringLiteral("gif") && job.codec.trimmed().isEmpty()) {
            codec = QStringLiteral("gif");
        } else if (format == QStringLiteral("apng") && job.codec.trimmed().isEmpty()) {
            codec = QStringLiteral("apng");
        } else if (format == QStringLiteral("webp") && job.codec.trimmed().isEmpty()) {
            codec = QStringLiteral("webp");
        } else if (format == QStringLiteral("wmv") && job.codec.trimmed().isEmpty()) {
            codec = QStringLiteral("wmv2");
        }

        static const QStringList supportedCodecs{
            QStringLiteral("h264"), QStringLiteral("h265"),
            QStringLiteral("prores"), QStringLiteral("mjpeg"),
            QStringLiteral("dnxhd"), QStringLiteral("wmv2"),
            QStringLiteral("rawvideo"), QStringLiteral("png"),
            QStringLiteral("gif"), QStringLiteral("apng"),
            QStringLiteral("webp"), QStringLiteral("vp9")};
        if (!supportedCodecs.contains(codec)) {
            if (errorMessage) {
                *errorMessage = QStringLiteral(
                    "External sequence encoding does not support codec '%1'.")
                    .arg(job.codec.trimmed());
            }
            return false;
        }

        if ((format == QStringLiteral("webm") && codec != QStringLiteral("vp9")) ||
            (format == QStringLiteral("gif") && codec != QStringLiteral("gif")) ||
            (format == QStringLiteral("apng") && codec != QStringLiteral("apng")) ||
            (format == QStringLiteral("webp") && codec != QStringLiteral("webp")) ||
            (format == QStringLiteral("wmv") && codec != QStringLiteral("wmv2"))) {
            if (errorMessage) {
                *errorMessage = QStringLiteral(
                    "Codec '%1' is not supported by the selected '%2' container.")
                    .arg(codec, format);
            }
            return false;
        }

        ArtifactRenderJob normalizedJob = job;
        normalizedJob.codec = codec;
        const ArtifactCore::FFmpegEncoderSettings settings =
            buildNativeVideoSettings(normalizedJob, false);
        const QString encoderName = ffmpegPipeEncoderName(codec, false);
        if (encoderName.isEmpty()) {
            if (errorMessage) {
                *errorMessage = QStringLiteral(
                    "No FFmpeg encoder is mapped for codec '%1'.").arg(codec);
            }
            return false;
        }

        QString profile = job.codecProfile.trimmed().toLower();
        if (codec == QStringLiteral("prores") && !profile.isEmpty()) {
            static const QStringList supportedProResProfiles{
                QStringLiteral("422"), QStringLiteral("hq"),
                QStringLiteral("prores422"), QStringLiteral("4444"),
                QStringLiteral("prores4444"), QStringLiteral("lt"),
                QStringLiteral("proxy"), QStringLiteral("standard")};
            if (!supportedProResProfiles.contains(profile)) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral(
                        "Unsupported ProRes profile '%1'.").arg(profile);
                }
                return false;
            }
            profile = normalizeProresProfile(profile);
        }
        if (profile.isEmpty()) {
            profile = settings.profile.trimmed().toLower();
        }
        if (codec == QStringLiteral("h264") && !profile.isEmpty() &&
            profile != QStringLiteral("baseline") &&
            profile != QStringLiteral("main") &&
            profile != QStringLiteral("high")) {
            if (errorMessage) {
                *errorMessage = QStringLiteral(
                    "Unsupported H.264 profile '%1'.").arg(profile);
            }
            return false;
        }
        if (codec == QStringLiteral("h265") && !profile.isEmpty() &&
            profile != QStringLiteral("main") &&
            profile != QStringLiteral("main10")) {
            if (errorMessage) {
                *errorMessage = QStringLiteral(
                    "Unsupported H.265 profile '%1'.").arg(profile);
            }
            return false;
        }
        if (codec == QStringLiteral("h265") && profile == QStringLiteral("main10") &&
            alphaStateCarriesAlpha(effectiveAlphaStateForJob(job))) {
            if (errorMessage) {
                *errorMessage = QStringLiteral(
                    "HEVC Main10 output does not support the requested alpha state.");
            }
            return false;
        }

        SequenceVideoOutputOptions resolved;
        resolved.encoderName = encoderName;
        resolved.pixelFormat = ffmpegPixelFormatForJob(normalizedJob);
        resolved.profile = profile;
        resolved.preset = settings.preset;
        resolved.bitrateKbps = std::max(1, settings.bitrateKbps);
        resolved.gopSize = settings.gopSize;
        resolved.threadCount = settings.threadCount;

        QStringList args{QStringLiteral("-c:v"), resolved.encoderName};
        if (!resolved.pixelFormat.isEmpty()) {
            args << QStringLiteral("-pix_fmt") << resolved.pixelFormat;
        }
        if (codec == QStringLiteral("h264") || codec == QStringLiteral("h265")) {
            args << QStringLiteral("-preset") << resolved.preset
                 << QStringLiteral("-profile:v") << resolved.profile;
            if (resolved.gopSize > 0) {
                args << QStringLiteral("-g") << QString::number(resolved.gopSize);
            }
            if (job.rateControlMode == ArtifactRenderJob::RateControlMode::Bitrate) {
                args << QStringLiteral("-b:v")
                     << QString::number(static_cast<qint64>(resolved.bitrateKbps) * 1000);
            } else {
                args << QStringLiteral("-crf")
                     << QString::number(std::clamp(job.crf, 0, 51));
            }
        } else if (codec == QStringLiteral("vp9")) {
            args << QStringLiteral("-deadline") << QStringLiteral("good")
                 << QStringLiteral("-cpu-used") << QStringLiteral("2");
            if (resolved.gopSize > 0) {
                args << QStringLiteral("-g") << QString::number(resolved.gopSize);
            }
            if (job.rateControlMode == ArtifactRenderJob::RateControlMode::Bitrate) {
                args << QStringLiteral("-b:v")
                     << QString::number(static_cast<qint64>(resolved.bitrateKbps) * 1000);
            } else {
                args << QStringLiteral("-b:v") << QStringLiteral("0")
                     << QStringLiteral("-crf")
                     << QString::number(std::clamp(job.crf, 0, 51));
            }
        } else if (codec == QStringLiteral("prores")) {
            args << QStringLiteral("-profile:v")
                 << ffmpegPipeProresProfileFlag(resolved.profile);
        } else if (codec == QStringLiteral("mjpeg") ||
                   codec == QStringLiteral("dnxhd") ||
                   codec == QStringLiteral("wmv2")) {
            args << QStringLiteral("-b:v")
                 << QString::number(static_cast<qint64>(resolved.bitrateKbps) * 1000);
        } else if (codec == QStringLiteral("gif")) {
            args << QStringLiteral("-filter_complex")
                 << QStringLiteral("split[s0][s1];[s0]palettegen=max_colors=256:reserve_transparent=1[p];[s1][p]paletteuse=dither=sierra2_4a")
                 << QStringLiteral("-loop") << QStringLiteral("0");
        } else if (codec == QStringLiteral("apng")) {
            args << QStringLiteral("-plays") << QStringLiteral("0");
        } else if (codec == QStringLiteral("webp")) {
            args << QStringLiteral("-loop") << QStringLiteral("0");
        }
        if (resolved.threadCount > 0) {
            args << QStringLiteral("-threads")
                 << QString::number(resolved.threadCount);
        }

        *options = std::move(resolved);
        *formatArguments = std::move(args);
        if (errorMessage) errorMessage->clear();
        return true;
    }

    static ArtifactCore::FFmpegEncoderSettings buildGpuVideoSettings(const ArtifactRenderJob& job,
                                                                     QString* selectedEncoder,
                                                                     QString* errorMessage)
    {
        ArtifactCore::FFmpegEncoderSettings settings = buildNativeVideoSettings(job);
        const QString encoderName = hardwareEncoderNameForCodec(job.codec);
        if (encoderName.isEmpty()) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("No hardware encoder found for codec: %1 (available: %2)")
                    .arg(normalizeCodecName(job.codec),
                         ArtifactCore::FFmpegEncoder::availableVideoCodecs().join(QStringLiteral(", ")));
            }
            if (selectedEncoder) {
                selectedEncoder->clear();
            }
            return settings;
        }

        settings.videoCodec = encoderName;
        settings.encoderName = encoderName;
        settings.preferHardware = true;
        // Hardware encoders only accept their own fixed pixel formats.
        settings.pixelFormat.clear();
        // XPU P3: preset override for bench. Unset = "p4" (現行).
        const QString presetOverride = xpuPresetOverride();
        settings.preset = presetOverride.isEmpty() ? QStringLiteral("p4") : presetOverride;
        settings.zerolatency = false;
        if (selectedEncoder) {
            *selectedEncoder = encoderName;
        }
        if (errorMessage) {
            errorMessage->clear();
        }
        return settings;
    }

    static void recordEncodeFailure(const char* code,
                                    const QString& message,
                                    const QString& objectId = QString(),
                                    const std::int64_t frameIndex = -1)
    {
        auto diagnostic = ArtifactCore::makeDiagnosticEvent(
            ArtifactCore::CoreDiagnosticSeverity::Error,
            code,
            message.toStdString(),
            "RenderEncoder",
            code,
            objectId.toStdString());
        diagnostic.frameIndex = frameIndex;
        ArtifactCore::DiagnosticRecorder::instance().record(std::move(diagnostic));
    }

    class PipeFFmpegExeBackend final : public IVideoEncodeBackend {
    public:
        explicit PipeFFmpegExeBackend(bool preferHardware = false, bool preferVulkan = false)
            : preferHardware_(preferHardware)
            , preferVulkan_(preferVulkan)
        {
        }

        bool open(const ArtifactRenderJob& job, QString* errorMessage) override
        {
            close(nullptr);

            process_ = std::make_unique<QProcess>();
            process_->setProcessChannelMode(QProcess::MergedChannels);

            const int width = std::max(1, job.resolutionWidth);
            const int height = std::max(1, job.resolutionHeight);
            const double fps = job.frameRate > 0.0 ? job.frameRate : 30.0;
            const QString codec = normalizeCodecName(job.codec);
            const bool yuvOutput = Artifact::videoOutputUsesYuv(job);
            if ((preferHardware_ || preferVulkan_) && codec != QStringLiteral("h264") && codec != QStringLiteral("h265")) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral("Hardware pipe encoding is only supported for H.264/H.265 jobs");
                }
                lastError_ = QStringLiteral("Unsupported hardware codec: %1").arg(codec);
                recordEncodeFailure("encode.open_failed", lastError_, job.outputPath);
                return false;
            }

            QStringList args;
            args << QStringLiteral("-y");
            if (preferVulkan_) {
                args << QStringLiteral("-init_hw_device") << QStringLiteral("vulkan=artifact_vk:0")
                     << QStringLiteral("-filter_hw_device") << QStringLiteral("artifact_vk");
            }
            args << QStringLiteral("-f") << QStringLiteral("rawvideo")
                 << QStringLiteral("-pixel_format") << QStringLiteral("rgba")
                 << QStringLiteral("-video_size") << QStringLiteral("%1x%2").arg(width).arg(height)
                 << QStringLiteral("-framerate") << QString::number(fps, 'f', 6)
                 << QStringLiteral("-i") << QStringLiteral("-")
                 << QStringLiteral("-c:v") << (preferVulkan_ ? ffmpegPipeVulkanEncoderName(codec)
                                                              : ffmpegPipeEncoderName(codec, preferHardware_));

            // -timecode is an output option. MOV/MP4 write a tmcd track by
            // default when this metadata is present; AVI stores timecode in
            // container metadata. Keep the legacy ProRes path for other muxers.
            const QString container = deriveContainerFromJob(job).trimmed().toLower();
            const bool containerStoresTimecode =
                container == QStringLiteral("mov") ||
                container == QStringLiteral("mp4") ||
                container == QStringLiteral("avi");
            if (job.startTimeCodeFrame >= 0 &&
                (containerStoresTimecode || codec == QStringLiteral("prores"))) {
                ArtifactCore::TimeCode startTimeCode(
                    static_cast<int>(std::min<long long>(
                        job.startTimeCodeFrame,
                        static_cast<long long>(std::numeric_limits<int>::max()))),
                    fps);
                startTimeCode.setDropFrame(job.dropFrame);
                args << QStringLiteral("-timecode") << startTimeCode.toString();
            }

            const QStringList qualityArgs = ffmpegPipeQualityArgs(job, preferHardware_);
            for (const QString& arg : qualityArgs) {
                args << arg;
            }
            const QString pixelFormat = (preferHardware_ || preferVulkan_)
                ? ffmpegPipePixelFormat(codec, job.codecProfile)
                : ffmpegPixelFormatForJob(job);
            if (yuvOutput && !preferVulkan_) {
                const bool fullRange = pixelFormat.startsWith(QStringLiteral("yuvj"));
                args << QStringLiteral("-vf")
                     << QStringLiteral("scale=in_range=pc:out_range=%1:out_color_matrix=bt709")
                            .arg(fullRange ? QStringLiteral("pc") : QStringLiteral("tv"));
            }
            if (preferVulkan_) {
                args << QStringLiteral("-vf") << QStringLiteral("format=rgba,hwupload")
                     << QStringLiteral("-b:v") << QString::number(std::max(1, job.bitrate) * 1000);
            } else {
                // Hardware encoders (NVENC/Vulkan) only accept their fixed
                // pixel formats; the alpha-aware choices are software-only.
                args << QStringLiteral("-pix_fmt") << pixelFormat;
            }
            if (yuvOutput) {
                const bool fullRange = pixelFormat.startsWith(QStringLiteral("yuvj"));
                args << QStringLiteral("-color_primaries") << QStringLiteral("bt709")
                     << QStringLiteral("-color_trc") << QStringLiteral("bt709")
                     << QStringLiteral("-colorspace") << QStringLiteral("bt709")
                     << QStringLiteral("-color_range")
                     << (fullRange ? QStringLiteral("pc") : QStringLiteral("tv"));
            } else {
                // RGB and palette codecs keep the rendered sRGB code values.
                args << QStringLiteral("-color_primaries") << QStringLiteral("bt709")
                     << QStringLiteral("-color_trc") << QStringLiteral("iec61966-2-1")
                     << QStringLiteral("-colorspace") << QStringLiteral("rgb")
                     << QStringLiteral("-color_range") << QStringLiteral("pc");
            }
            const int threadCount = xpuEncoderThreadCount();
            if (threadCount > 0) {
                args << QStringLiteral("-threads") << QString::number(threadCount);
            }
            args << job.outputPath;
            processArguments_ = args;

            if ((preferHardware_ || preferVulkan_) &&
                !hardwareEncoderSlot_.tryAcquire()) {
                lastError_ = QStringLiteral(
                    "XPU hardware encoder limit reached (max=%1)")
                    .arg(xpuMaxHardwareEncoderCount());
                if (errorMessage) *errorMessage = lastError_;
                qWarning() << "[Encode][Pipe] hardware encoder limit reached"
                           << "max=" << xpuMaxHardwareEncoderCount()
                           << "codec=" << codec;
                return false;
            }

            const QString ffmpegPath = resolveFfmpegExePath();
            if (preferHardware_ || preferVulkan_) {
                const QString hwEncoder = preferVulkan_
                    ? ffmpegPipeVulkanEncoderName(codec)
                    : (codec == QStringLiteral("h265"))
                    ? QStringLiteral("hevc_nvenc")
                    : QStringLiteral("h264_nvenc");
                QStringList hwDeviceArgs;
                if (preferVulkan_) {
                    hwDeviceArgs << QStringLiteral("-init_hw_device")
                                 << QStringLiteral("vulkan=artifact_vk:0")
                                 << QStringLiteral("-filter_hw_device")
                                 << QStringLiteral("artifact_vk");
                }
                if (!ffmpegExeSupportsEncoder(ffmpegPath, hwEncoder)) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral("ffmpeg.exe does not advertise %1").arg(hwEncoder);
                    }
                    lastError_ = QStringLiteral("Missing hardware encoder: %1").arg(hwEncoder);
                    recordEncodeFailure("encode.open_failed", lastError_, job.outputPath);
                    close(nullptr);
                    return false;
                }
                // 一覧に載っていても実ドライバで開けないハードウェア
                // エンコーダ（NVENC の API バージョン不足等）を事前に弾き、
                // 呼び出し側がソフトウェアエンコードへフォールバックできるようにする。
                if (!ffmpegExeCanOpenEncoder(ffmpegPath, hwEncoder, hwDeviceArgs,
                                             width, height, fps)) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral(
                            "ffmpeg.exe cannot open %1 on this system (driver/API mismatch)")
                                            .arg(hwEncoder);
                    }
                    lastError_ = QStringLiteral(
                        "Hardware encoder unavailable at runtime: %1").arg(hwEncoder);
                    recordEncodeFailure("encode.open_failed", lastError_, job.outputPath);
                    close(nullptr);
                    return false;
                }
            }
            process_->start(ffmpegPath, args);
            if (!process_->waitForStarted()) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral(
                        "Failed to start ffmpeg.exe bridge: %1 (%2)")
                        .arg(ffmpegPath, process_->errorString());
                }
                lastError_ = errorMessage ? *errorMessage
                                          : process_->errorString();
                recordEncodeFailure("encode.open_failed", lastError_, job.outputPath);
                close(nullptr);
                return false;
            }

            qInfo() << "[Encode][Pipe] started"
                    << "program=" << ffmpegPath
                    << "arguments=" << args
                    << "output=" << job.outputPath;
            lastError_.clear();
            return true;
        }

        bool addFrame(const QImage& frame, int frameIndex, QString* errorMessage) override
        {
            if (!process_) {
                const QString message = QStringLiteral("ffmpeg.exe bridge is not open");
                lastError_ = message;
                if (errorMessage) *errorMessage = message;
                return false;
            }

            // canvas は既に Format_RGBA8888 のため変換不要
            const QImage& rgba = (frame.format() == QImage::Format_RGBA8888)
                ? frame
                : frame.convertToFormat(QImage::Format_RGBA8888);
            const qint64 expectedBytes = static_cast<qint64>(rgba.width()) * rgba.height() * 4;
            const qint64 written = process_->write(reinterpret_cast<const char*>(rgba.constBits()), expectedBytes);
            if (written != expectedBytes) {
                const QString processOutput = QString::fromUtf8(process_->readAll());
                const QString message = QStringLiteral(
                    "Failed to write frame %1 to ffmpeg.exe: expected=%2 written=%3 "
                    "processState=%4 output=%5")
                    .arg(frameIndex)
                    .arg(expectedBytes)
                    .arg(written)
                    .arg(static_cast<int>(process_->state()))
                    .arg(processOutput.right(2048));
                lastError_ = message;
                if (errorMessage) *errorMessage = message;
                return false;
            }

            if (!process_->waitForBytesWritten(30000)) {
                const QString message = QStringLiteral(
                    "Timed out while writing frame %1 to ffmpeg.exe: %2")
                    .arg(frameIndex)
                    .arg(QString::fromUtf8(process_->readAll()).right(2048));
                lastError_ = message;
                if (errorMessage) *errorMessage = message;
                return false;
            }

            ++writtenFrameCount_;
            writtenFrameBytes_ += expectedBytes;

            return true;
        }

        bool close(QString* errorMessage) override
        {
            if (!process_) {
                hardwareEncoderSlot_.release();
                return lastError_.isEmpty();
            }

            process_->closeWriteChannel();
            bool finished = process_->state() == QProcess::NotRunning ||
                            process_->waitForFinished(30000);
            if (!finished) {
                process_->terminate();
                if (!process_->waitForFinished(5000)) {
                    process_->kill();
                    finished = process_->waitForFinished(5000);
                } else {
                    finished = true;
                }
            }
            const int exitCode = process_->exitCode();
            const QProcess::ExitStatus exitStatus = process_->exitStatus();
            const QString processOutput =
                QString::fromUtf8(process_->readAll()).right(4096);
            const QString diagnosticPath = qEnvironmentVariable(
                "ARTIFACT_UI_TEST_TEXT_ANIMATION_VIDEO_ENCODER_REPORT").trimmed();
            if (!diagnosticPath.isEmpty()) {
                QSaveFile diagnostic(diagnosticPath);
                if (diagnostic.open(QIODevice::WriteOnly)) {
                    const QJsonObject object{
                        {QStringLiteral("backend"), QStringLiteral("pipe")},
                        {QStringLiteral("frameWrites"), writtenFrameCount_},
                        {QStringLiteral("frameBytes"), writtenFrameBytes_},
                        {QStringLiteral("arguments"), QJsonArray::fromStringList(processArguments_)},
                        {QStringLiteral("processOutput"), processOutput},
                    };
                    diagnostic.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
                    diagnostic.commit();
                }
            }
            const bool success = finished &&
                                 exitStatus == QProcess::NormalExit &&
                                 exitCode == 0;
            if (!success) {
                lastError_ = QStringLiteral(
                    "ffmpeg.exe finalization failed: finished=%1 exitStatus=%2 "
                    "exitCode=%3 processError=%4 output=%5")
                    .arg(finished)
                    .arg(static_cast<int>(exitStatus))
                    .arg(exitCode)
                    .arg(process_->errorString())
                    .arg(processOutput);
                if (errorMessage) *errorMessage = lastError_;
                qWarning() << "[Encode][Pipe] finalize failed" << lastError_;
                recordEncodeFailure("encode.finalize_failed", lastError_);
            } else {
                qInfo() << "[Encode][Pipe] finalized"
                        << "exitCode=" << exitCode
                        << "output=" << processOutput;
            }
            process_.reset();
            hardwareEncoderSlot_.release();
            return success;
        }

        QString lastError() const { return lastError_; }

    private:
        XpuHardwareEncoderSlot hardwareEncoderSlot_;
        std::unique_ptr<QProcess> process_;
        QString lastError_;
        QStringList processArguments_;
        qint64 writtenFrameCount_ = 0;
        qint64 writtenFrameBytes_ = 0;
        bool preferHardware_ = false;
        bool preferVulkan_ = false;
    };

    class NativeFFmpegBackend final : public IVideoEncodeBackend {
    public:
        explicit NativeFFmpegBackend(bool useGpuBackend = false)
            : useGpuBackend_(useGpuBackend)
        {
        }

        bool open(const ArtifactRenderJob& job, QString* errorMessage) override
        {
            QString selectedEncoder;
            ArtifactCore::FFmpegEncoderSettings settings = useGpuBackend_
                ? buildGpuVideoSettings(job, &selectedEncoder, errorMessage)
                : buildNativeVideoSettings(job);
            if (useGpuBackend_ && selectedEncoder.isEmpty()) {
                lastError_ = errorMessage ? *errorMessage : QStringLiteral("No hardware encoder available");
                recordEncodeFailure("encode.open_failed", lastError_, job.outputPath);
                return false;
            }
            if (useGpuBackend_ && !hardwareEncoderSlot_.tryAcquire()) {
                lastError_ = QStringLiteral(
                    "XPU hardware encoder limit reached (max=%1)")
                    .arg(xpuMaxHardwareEncoderCount());
                if (errorMessage) *errorMessage = lastError_;
                qWarning() << "[Encode][Native] hardware encoder limit reached"
                           << "max=" << xpuMaxHardwareEncoderCount()
                           << "codec=" << settings.videoCodec;
                return false;
            }
            if (!encoder_.open(job.outputPath, settings)) {
                hardwareEncoderSlot_.release();
                lastError_ = encoder_.lastError();
                if (errorMessage) *errorMessage = lastError_;
                qWarning() << "[Encode][Native] open failed"
                           << "output=" << job.outputPath
                           << "codec=" << settings.videoCodec
                           << "encoder=" << settings.encoderName
                           << "container=" << settings.container
                           << "resolution=" << settings.width << "x"
                           << settings.height
                           << "fps=" << settings.fps
                           << "error=" << lastError_;
                recordEncodeFailure("encode.open_failed", lastError_, job.outputPath);
                return false;
            }

            qInfo() << "[Encode][Native] opened"
                     << "output=" << job.outputPath
                     << "codec=" << settings.videoCodec
                     << "encoder=" << settings.encoderName
                     << "container=" << settings.container
                     << "resolution=" << settings.width << "x"
                     << settings.height
                     << "fps=" << settings.fps
                     << "bitrateKbps=" << settings.bitrateKbps
                     << "threads=" << settings.threadCount;
            lastError_.clear();
            return true;
        }

        bool addFrame(const QImage& frame, int /*frameIndex*/, QString* errorMessage) override
        {
            const QImage rgba = (frame.format() == QImage::Format_RGBA8888)
                ? frame
                : frame.convertToFormat(QImage::Format_RGBA8888);
            if (!encoder_.addImage(rgba)) {
                lastError_ = encoder_.lastError();
                if (errorMessage) *errorMessage = lastError_;
                return false;
            }
            return true;
        }

        bool supportsFloatFrames() const override { return !useGpuBackend_; }

        bool addFloatFrame(
            const ArtifactCore::ImageF32x4_RGBA& frame, int /*frameIndex*/,
            QString* errorMessage) override
        {
            if (useGpuBackend_) {
                lastError_ = QStringLiteral(
                    "The native GPU encoder does not accept float render frames");
                if (errorMessage) *errorMessage = lastError_;
                return false;
            }
            if (!encoder_.addImage(frame)) {
                lastError_ = encoder_.lastError();
                if (errorMessage) *errorMessage = lastError_;
                return false;
            }
            return true;
        }

        // FFmpegEncoder is plain CPU state with no QObject affinity, so the
        // XPU bounded lookahead may call addFrame() from its encode thread.
        bool encodeOnWorkerThread() const override { return true; }

        bool close(QString* errorMessage) override
        {
            encoder_.close();
            hardwareEncoderSlot_.release();
            lastError_ = encoder_.lastError();
            if (!lastError_.isEmpty()) {
                if (errorMessage) *errorMessage = lastError_;
                qWarning() << "[Encode][Native] finalize failed" << lastError_;
                recordEncodeFailure("encode.finalize_failed", lastError_);
                return false;
            }
            qInfo() << "[Encode][Native] finalized";
            return true;
        }

        QString lastError() const { return lastError_; }

    private:
        bool useGpuBackend_ = false;
        XpuHardwareEncoderSlot hardwareEncoderSlot_;
        ArtifactCore::FFmpegEncoder encoder_;
        QString lastError_;
    };

    std::unique_ptr<IVideoEncodeBackend> createVideoEncodeBackend(const ArtifactRenderJob& job,
                                                                          QString* backendName,
                                                                          QString* errorMessage)
    {
        const VideoEncodeBackendKind requested = parseVideoEncodeBackend(job.encoderBackend);
        const QString codec = normalizeCodecName(job.codec);
        const QString codecProfile = job.codecProfile.trimmed().toLower();
        if (codec == QStringLiteral("h265") && !codecProfile.isEmpty() &&
            codecProfile != QStringLiteral("main") &&
            codecProfile != QStringLiteral("main10")) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("Unsupported H.265 profile '%1'.").arg(codecProfile);
            }
            return nullptr;
        }
        const auto tryGpu = [&]() -> std::unique_ptr<IVideoEncodeBackend> {
            QString localError;
            auto backend = std::make_unique<NativeFFmpegBackend>(true);
            if (backend->open(job, &localError)) {
                if (backendName) {
                    const QString encoderName = hardwareEncoderNameForCodec(job.codec);
                    *backendName = encoderName.isEmpty()
                        ? QStringLiteral("gpu")
                        : QStringLiteral("gpu:%1").arg(encoderName);
                }
                if (errorMessage) errorMessage->clear();
                return backend;
            }
            qWarning() << "[RenderQueue] GPU FFmpeg backend failed; falling back to native"
                       << "jobId=" << job.compositionId.toString()
                       << "codec=" << job.codec
                       << "error=" << localError;
            if (errorMessage) *errorMessage = localError;
            return nullptr;
        };
        const auto tryNative = [&]() -> std::unique_ptr<IVideoEncodeBackend> {
            QString localError;
            auto backend = std::make_unique<NativeFFmpegBackend>();
            if (backend->open(job, &localError)) {
                if (backendName) *backendName = QStringLiteral("native");
                if (errorMessage) errorMessage->clear();
                return backend;
            }
            qWarning() << "[Encode][Native] backend attempt failed"
                       << "jobId=" << job.compositionId.toString()
                       << "codec=" << job.codec
                       << "error=" << localError;
            if (errorMessage) *errorMessage = localError;
            return nullptr;
        };
        const auto tryPipe = [&]() -> std::unique_ptr<IVideoEncodeBackend> {
            QString localError;
            auto backend = std::make_unique<PipeFFmpegExeBackend>();
            if (backend->open(job, &localError)) {
                if (backendName) *backendName = QStringLiteral("pipe");
                if (errorMessage) errorMessage->clear();
                return backend;
            }
            qWarning() << "[Encode][Pipe] backend attempt failed"
                       << "jobId=" << job.compositionId.toString()
                       << "codec=" << job.codec
                       << "error=" << localError;
            if (errorMessage) *errorMessage = localError;
            return nullptr;
        };
        const auto tryPipeHardware = [&]() -> std::unique_ptr<IVideoEncodeBackend> {
            QString localError;
            auto backend = std::make_unique<PipeFFmpegExeBackend>(true);
            if (backend->open(job, &localError)) {
                if (backendName) *backendName = QStringLiteral("pipe-hw");
                if (errorMessage) errorMessage->clear();
                return backend;
            }
            qWarning() << "[RenderQueue] pipe-hw backend failed; falling back to pipe"
                       << "jobId=" << job.compositionId.toString()
                       << "codec=" << job.codec
                       << "error=" << localError;
            if (errorMessage) *errorMessage = localError;
            return nullptr;
        };
        const auto tryPipeVulkan = [&]() -> std::unique_ptr<IVideoEncodeBackend> {
            QString localError;
            auto backend = std::make_unique<PipeFFmpegExeBackend>(false, true);
            if (backend->open(job, &localError)) {
                if (backendName) *backendName = QStringLiteral("pipe-vulkan");
                if (errorMessage) errorMessage->clear();
                return backend;
            }
            qWarning() << "[RenderQueue] pipe-vulkan backend failed; falling back to pipe"
                       << "jobId=" << job.compositionId.toString()
                       << "codec=" << job.codec
                       << "error=" << localError;
            if (errorMessage) *errorMessage = localError;
            return nullptr;
        };

        const bool hevcMain10 = codec == QStringLiteral("h265") &&
            codecProfile == QStringLiteral("main10");
        if (hevcMain10) {
            if (alphaStateCarriesAlpha(effectiveAlphaStateForJob(job))) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral(
                        "HEVC Main10 output does not support the requested alpha state.");
                }
                return nullptr;
            }
            if (requested == VideoEncodeBackendKind::Pipe) {
                return tryPipe();
            }
            if (requested == VideoEncodeBackendKind::Native) {
                if (auto nativeBackend = tryNative()) {
                    return nativeBackend;
                }
                qInfo() << "[RenderQueue] HEVC Main10 native encoder failed; falling back to software pipe"
                        << "jobId=" << job.compositionId.toString();
                if (auto pipeBackend = tryPipe()) {
                    if (backendName) *backendName = QStringLiteral("pipe-main10-fallback");
                    return pipeBackend;
                }
                return nullptr;
            }

            if (requested != VideoEncodeBackendKind::Auto) {
                qInfo() << "[RenderQueue] HEVC Main10 uses a software encoder to preserve 10-bit output"
                        << "jobId=" << job.compositionId.toString()
                        << "requestedBackend=" << normalizeVideoEncodeBackendName(job.encoderBackend);
            }
            if (auto nativeBackend = tryNative()) {
                if (requested != VideoEncodeBackendKind::Auto && backendName) {
                    *backendName = QStringLiteral("native-main10-fallback");
                }
                return nativeBackend;
            }
            if (auto pipeBackend = tryPipe()) {
                if (requested != VideoEncodeBackendKind::Auto && backendName) {
                    *backendName = QStringLiteral("pipe-main10-fallback");
                }
                return pipeBackend;
            }
            return nullptr;
        }

        // Hardware FFmpeg backends pick their pixel format internally and
        // would silently drop alpha. Native now accepts an explicit pixel
        // format through FFmpegEncoderSettings, so it can keep the job's alpha
        // state; all other requests fall back to the software pipe encoder.
        const bool alphaVideoJob =
            isVideoContainer(deriveContainerFromJob(job)) &&
            job.alphaState != ArtifactRenderJob::AlphaState::Auto &&
            alphaStateCarriesAlpha(effectiveAlphaStateForJob(job));
        if (alphaVideoJob && requested != VideoEncodeBackendKind::Native) {
            if (requested != VideoEncodeBackendKind::Pipe) {
                qInfo() << "[RenderQueue] alpha video job routed to software pipe encoder"
                        << "jobId=" << job.compositionId.toString()
                        << "alphaState=" << alphaStateName(effectiveAlphaStateForJob(job))
                        << "requestedBackend=" << normalizeVideoEncodeBackendName(job.encoderBackend);
            }
            return tryPipe();
        }

        switch (requested) {
        case VideoEncodeBackendKind::Pipe:
            return tryPipe();
        case VideoEncodeBackendKind::PipeHardware:
            if (auto hardwareBackend = tryPipeHardware()) {
                return hardwareBackend;
            }
            return tryPipe();
        case VideoEncodeBackendKind::PipeVulkan:
            if (auto vulkanBackend = tryPipeVulkan()) {
                return vulkanBackend;
            }
            return tryPipe();
        case VideoEncodeBackendKind::Native:
            return tryNative();
        case VideoEncodeBackendKind::GPU:
            if (auto gpuBackend = tryGpu()) {
                return gpuBackend;
            }
            if (auto hardwarePipeBackend = tryPipeHardware()) {
                return hardwarePipeBackend;
            }
            if (auto vulkanPipeBackend = tryPipeVulkan()) {
                return vulkanPipeBackend;
            }
            if (auto nativeBackend = tryNative()) {
                if (backendName) *backendName = QStringLiteral("native-fallback");
                if (errorMessage) {
                    *errorMessage = QStringLiteral("GPU backend unavailable, fell back to native FFmpeg encoding");
                }
                return nativeBackend;
            }
            if (errorMessage) {
                *errorMessage = QStringLiteral("GPU backend unavailable and native fallback failed");
            }
            return tryPipe();
        case VideoEncodeBackendKind::Auto:
        default:
            if (auto gpuBackend = tryGpu()) {
                return gpuBackend;
            }
            if (auto hardwarePipeBackend = tryPipeHardware()) {
                return hardwarePipeBackend;
            }
            if (auto vulkanPipeBackend = tryPipeVulkan()) {
                return vulkanPipeBackend;
            }
            if (auto nativeBackend = tryNative()) {
                return nativeBackend;
            }
            qWarning() << "[RenderQueue] auto backend fell back to pipe encoding"
                       << "jobId=" << job.compositionId.toString()
                       << "codec=" << job.codec;
            return tryPipe();
        }
    }


}
