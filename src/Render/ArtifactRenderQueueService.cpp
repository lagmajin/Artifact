module;
#include <QTransform>
#include <QPointF>
#include <QRectF>
#include <QObject>
#include <QList>
#include <QThread>
#include <QEventLoop>
#include <QDir>
#include <QImage>
#include <QHash>
#include <QSet>
#include <QColor>
#include <QPainter>
#include <QFont>
#include <QSize>
#include <QSizeF>
#include <QMatrix4x4>
#include <Render/SceneShadowProjection.hpp>
#include <QFile>
#include <QDataStream>
#include <QTextOption>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QByteArray>
#include <QVariant>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>
#include <QRegularExpression>
#include <QLoggingCategory>
#include <QProcess>
#include <QUuid>
#include <QCoreApplication>
#include <QTextStream>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <OpenImageIO/typedesc.h>
#include <wobjectimpl.h>
#include <mutex>
#include <map>
#include <iostream>
#include <vector>
#include <string>
#include <unordered_map>
#include <set>
#include <unordered_set>
#include <memory>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <functional>
#include <optional>
#include <utility>
#include <array>
#include <mutex>
#include <thread>
#include <future>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <variant>
#include <any>
#include <atomic>
#include <condition_variable>
#include <queue>
#include <deque>
#include <list>
#include <tuple>
#include <numeric>
#include <regex>
#include <random>
module Artifact.Render.Queue.Service;

import Memory.SharedPtr;
import Event.Bus;
import Artifact.Event.Effects.Types;




import Render.Queue.Manager;
import Artifact.Render.Queue.Encoder;
import Artifact.Render.Queue.Job;
import Frame.Range;
import Frame.Debug;
import Time.Rational;
import Core.Diagnostics.Trace;
import Core.Diagnostics.Recorder;
import Core.Diagnostics.ProjectDiagnostic;
import Diagnostics.Logger;
import Artifact.Project.Manager;
import Artifact.Project.Items;
import Core.Defaults;
import Core.Parallel;
import Image.ImageF32x4_RGBA;
import Image.MultiChannelImage;
import Image.Cryptomatte.Pixel;
import Image.Cryptomatte.Image;
import Image.DeepImageBuffer;
import Image.OpenEXR;
import CvUtils;
import Audio.Segment;
import Audio.Effect.Spectrum;
import Utils.Id;
import Artifact.Render.SoftwareCompositor;
import Artifact.Render.IRenderer;
import Artifact.Render.DiligentDeviceManager;
import Artifact.Render.CompositionViewDrawing;
import Artifact.Render.Context;
import Artifact.Render.ROI;
import Artifact.Render.GPUTextureCacheManager;
import Graphics.LayerBlendPipeline;
import Core.Diagnostics.SessionLedger;
import Encoder.FFmpegEncoder;
import Media.Encoder.FFmpegAudioEncoder;
import Configuration.LayeredConfigStore;
import IO.ImageExporter;
import IO.VectorExport;
import Image.ExportOptions;
import Artifact.Composition.Abstract;
import Core.ArtifactArray;
import Artifact.Layer.Abstract;
import Artifact.Render.Pipeline;
import Artifact.Render.MotionBlurPass;
import Artifact.Effect.Abstract;
import Artifact.Layer.Matte;
import Artifact.Layer.Image;
import Artifact.Layer.Composition;
import Artifact.Layer.Svg;
import Artifact.Layer.Text;
import Artifact.Layer.Video;
import Artifact.Layers.SolidImage;
import Artifact.Layer.Shape;
import Artifact.Layer.Particle;
import Artifact.Layer.FormParticle;
import Artifact.Layer.Procedural3D;
import Artifact.Layers.Model3D;
import Artifact.Layer.MpmSand2D;
import Artifact.Layer.Camera;
import Core.Camera;
import Artifact.Layer.Light;
import Core.Light;
import Math.Vec;
import Layer.Blend;
import Color.Float;
import Composition.TemplateLock;
import Render.Farm.Master;
import Render.Farm.Types;
import Render.Farm.Progress;
import Render.Farm.Log;
import Application.AppSettings;
import Memory.SharedPtr;

namespace Artifact
{
    // Frame-level diagnostics stay behind a dedicated category, but the
    // threshold is debug so a render that never starts or stalls is visible
    // in the log by default. Silence with
    // QT_LOGGING_RULES="artifact.render.queue.frames.debug=false".
    Q_LOGGING_CATEGORY(renderQueueFrameLog,
                       "artifact.render.queue.frames",
                       QtDebugMsg)

    namespace {
        // Mirrors MeshRenderer::Impl::MaxSceneLights. The offline pass reports
        // the drop once instead of letting extra lights vanish silently.
        constexpr std::size_t kQueueMaxSceneLights = 8;

        const std::array<std::uint8_t, 256>& srgbToBt709ByteLut() {
            static const std::array<std::uint8_t, 256> lookup = [] {
                std::array<std::uint8_t, 256> values{};
                for (std::size_t code = 0; code < values.size(); ++code) {
                    const double srgb = static_cast<double>(code) / 255.0;
                    const double linear = srgb <= 0.04045
                        ? srgb / 12.92
                        : std::pow((srgb + 0.055) / 1.055, 2.4);
                    const double bt709 = linear < 0.018
                        ? 4.5 * linear
                        : 1.099 * std::pow(linear, 0.45) - 0.099;
                    values[code] = static_cast<std::uint8_t>(
                        std::clamp(bt709, 0.0, 1.0) * 255.0 + 0.5);
                }
                return values;
            }();
            return lookup;
        }

        bool convertSrgbFrameToBt709InPlace(QImage& frame) {
            if (frame.isNull()) {
                return false;
            }
            if (frame.format() != QImage::Format_RGBA8888) {
                frame = frame.convertToFormat(QImage::Format_RGBA8888);
                if (frame.isNull()) {
                    return false;
                }
            }

            const auto& lookup = srgbToBt709ByteLut();
            for (int y = 0; y < frame.height(); ++y) {
                auto* row = frame.scanLine(y);
                for (int x = 0; x < frame.width(); ++x) {
                    auto* pixel = row + static_cast<std::size_t>(x) * 4u;
                    pixel[0] = lookup[pixel[0]];
                    pixel[1] = lookup[pixel[1]];
                    pixel[2] = lookup[pixel[2]];
                }
            }
            return true;
        }

        FootageItem* findProjectRenderInput(const ArtifactCore::Id& projectItemId) {
            if (projectItemId.isNil()) return {};
            auto project = ArtifactProjectManager::getInstance().getCurrentProjectSharedPtr();
            if (!project) return {};
            FootageItem* matched = nullptr;
            std::function<void(ProjectItem*)> find = [&](ProjectItem* item) {
                if (!item || matched) return;
                if (item->id == projectItemId && item->type() == eProjectItemType::Footage) {
                    auto* footage = static_cast<FootageItem*>(item);
                    if (footage->assetUsage == ProjectAssetUsage::RenderInput) matched = footage;
                    return;
                }
                for (auto* child : item->children) find(child);
            };
            for (auto* root : project->projectItems()) find(root);
            return matched;
        }

        QImage resolveProjectRenderInputImage(const ArtifactCore::Id& projectItemId,
                                              const std::int64_t frameNumber) {
            FootageItem* matched = findProjectRenderInput(projectItemId);
            if (!matched) return {};
            QString path = matched->filePath;
            if (matched->isSequence && !matched->sequencePaths.isEmpty()) {
                const auto count = static_cast<std::int64_t>(matched->sequencePaths.size());
                const auto index = static_cast<int>(((frameNumber % count) + count) % count);
                path = matched->sequencePaths.at(index);
            }
            ArtifactCore::ImageF32x4_RGBA decoded;
            if (path.trimmed().isEmpty() || !decoded.load(path)) return {};
            return decoded.toQImage();
        }

        struct EffectiveRenderFrameRange {
            int startFrame = 0;
            int endFrame = 100;

            int count() const {
                return std::max(0, endFrame - startFrame);
            }
        };

        QString resolveFfmpegExePath()
        {
            const QString executableName = QStringLiteral("ffmpeg.exe");
            const QString executableStem = QStringLiteral("ffmpeg");

            const QString appDir = QCoreApplication::applicationDirPath();
            const QString currentDir = QDir::currentPath();

            const QStringList candidatePaths = {
                QDir(appDir).filePath(executableName),
                QDir(appDir).filePath(executableStem),
                QDir(appDir).filePath(QStringLiteral("ffmpeg/") + executableName),
                QDir(appDir).filePath(QStringLiteral("ffmpeg/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("tools/") + executableName),
                QDir(appDir).filePath(QStringLiteral("tools/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("tools/ffmpeg/") + executableName),
                QDir(appDir).filePath(QStringLiteral("tools/ffmpeg/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("bin/") + executableName),
                QDir(appDir).filePath(QStringLiteral("bin/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("../") + executableName),
                QDir(appDir).filePath(QStringLiteral("../") + executableStem),
                QDir(appDir).filePath(QStringLiteral("../ffmpeg/") + executableName),
                QDir(appDir).filePath(QStringLiteral("../ffmpeg/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("../tools/") + executableName),
                QDir(appDir).filePath(QStringLiteral("../tools/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("../tools/ffmpeg/") + executableName),
                QDir(appDir).filePath(QStringLiteral("../tools/ffmpeg/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("../bin/") + executableName),
                QDir(appDir).filePath(QStringLiteral("../bin/") + executableStem),
                QDir(currentDir).filePath(executableName),
                QDir(currentDir).filePath(executableStem),
                QDir(currentDir).filePath(QStringLiteral("ffmpeg/") + executableName),
                QDir(currentDir).filePath(QStringLiteral("ffmpeg/") + executableStem),
                QDir(currentDir).filePath(QStringLiteral("tools/") + executableName),
                QDir(currentDir).filePath(QStringLiteral("tools/") + executableStem),
                QDir(currentDir).filePath(QStringLiteral("bin/") + executableName),
                QDir(currentDir).filePath(QStringLiteral("bin/") + executableStem)
            };

            for (const QString& candidate : candidatePaths) {
                const QFileInfo info(candidate);
                if (info.exists() && info.isFile()) {
                    return info.absoluteFilePath();
                }
            }

            const QStringList envPath = QProcessEnvironment::systemEnvironment()
                                            .value(QStringLiteral("PATH"))
                                            .split(QDir::listSeparator(), Qt::SkipEmptyParts);
            for (const QString& pathEntry : envPath) {
                const QString candidate = QDir(pathEntry).filePath(executableName);
                const QFileInfo info(candidate);
                if (info.exists() && info.isFile()) {
                    return info.absoluteFilePath();
                }
            }

            return executableName;
        }

        bool ffmpegExeSupportsEncoder(const QString& ffmpegPath, const QString& encoderName)
        {
            if (ffmpegPath.trimmed().isEmpty() || encoderName.trimmed().isEmpty()) {
                return false;
            }

            QProcess probe;
            probe.setProcessChannelMode(QProcess::MergedChannels);
            probe.start(ffmpegPath, {QStringLiteral("-hide_banner"), QStringLiteral("-encoders")});
            if (!probe.waitForFinished(5000)) {
                probe.kill();
                probe.waitForFinished(1000);
                return false;
            }
            const QString output = QString::fromUtf8(probe.readAllStandardOutput());
            return output.contains(encoderName, Qt::CaseInsensitive);
        }

        QString deriveIntegratedVideoTempPath(const QString& finalOutputPath)
        {
            const QFileInfo info(finalOutputPath);
            const QString suffix = info.suffix().isEmpty() ? QStringLiteral("mp4") : info.suffix();
            const QString baseName = info.completeBaseName().isEmpty()
                ? QStringLiteral("render")
                : info.completeBaseName();
            return info.dir().filePath(QStringLiteral("%1.__video_tmp__.%2").arg(baseName, suffix));
        }

        QString deriveStagedVideoOutputPath(const QString& targetPath)
        {
            const QFileInfo info(targetPath);
            QString stagedName =
                info.completeBaseName() + QStringLiteral(".partial-") +
                QUuid::createUuid().toString(QUuid::WithoutBraces);
            if (!info.suffix().isEmpty()) {
                stagedName += QLatin1Char('.') + info.suffix();
            }
            return info.dir().filePath(stagedName);
        }

        bool promoteStagedVideoOutput(const QString& stagedPath,
                                      const QString& finalPath,
                                      const bool autoVersionOutput,
                                      QString* errorMessage)
        {
            const QFileInfo stagedInfo(stagedPath);
            if (!stagedInfo.isFile() || stagedInfo.size() <= 0) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral(
                        "The encoder did not produce a non-empty staged video file.");
                }
                return false;
            }

            QString backupPath;
            if (QFileInfo::exists(finalPath)) {
                if (autoVersionOutput) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral(
                            "The output path became occupied while encoding; the existing file was preserved.");
                    }
                    return false;
                }
                if (!QFileInfo(finalPath).isFile()) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral(
                            "The output path exists but is not a regular file.");
                    }
                    return false;
                }
                backupPath = finalPath + QStringLiteral(".backup-") +
                    QUuid::createUuid().toString(QUuid::WithoutBraces);
                QFile existingOutput(finalPath);
                if (!existingOutput.rename(backupPath)) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral(
                            "Could not preserve the existing output before replacement.");
                    }
                    return false;
                }
            }

            QFile stagedOutput(stagedPath);
            if (!stagedOutput.rename(finalPath)) {
                QString restoreFailure;
                if (!backupPath.isEmpty()) {
                    QFile backupOutput(backupPath);
                    if (!backupOutput.rename(finalPath)) {
                        restoreFailure = QStringLiteral(
                            " The previous output remains at %1.").arg(backupPath);
                    }
                }
                if (errorMessage) {
                    *errorMessage = QStringLiteral(
                        "Could not move the completed encode to its output path.%1")
                        .arg(restoreFailure);
                }
                return false;
            }
            if (!backupPath.isEmpty() && !QFile::remove(backupPath)) {
                qWarning() << "[RenderQueue] Completed output but could not remove backup"
                           << backupPath;
            }
            return true;
        }

        void removeStagedVideoOutput(const QString& path, const char* context)
        {
            if (path.isEmpty()) {
                return;
            }
            if (!QFile::remove(path) && QFileInfo::exists(path)) {
                qWarning() << "[RenderQueue] Could not remove staged video output"
                           << "context=" << context
                           << "path=" << path;
            }
        }

        QString deriveIntegratedAudioTempPath(const QString& finalOutputPath)
        {
            const QFileInfo info(finalOutputPath);
            const QString baseName = info.completeBaseName().isEmpty()
                ? QStringLiteral("render")
                : info.completeBaseName();
            return info.dir().filePath(QStringLiteral("%1.__audio_tmp__.wav").arg(baseName));
        }

        // Intermediate WAV for an audio-only deliverable that will be transcoded
        // to a compressed container (mp3/flac/ogg/m4a).
        QString deriveAudioOnlyTempPath(const QString& finalOutputPath)
        {
            const QFileInfo info(finalOutputPath);
            const QString baseName = info.completeBaseName().isEmpty()
                ? QStringLiteral("audio")
                : info.completeBaseName();
            return info.dir().filePath(QStringLiteral("%1.__audio_encode_tmp__.wav").arg(baseName));
        }

        EffectiveRenderFrameRange effectiveRenderRangeForComposition(
            const ArtifactCompositionPtr& composition)
        {
            if (!composition) {
                return {};
            }
            const auto totalRange = composition->frameRange();
            if (totalRange.duration() <= 0) {
                return {};
            }
            return {
                static_cast<int>(std::max<int64_t>(0, totalRange.start())),
                static_cast<int>(std::max<int64_t>(
                    std::max<int64_t>(0, totalRange.start() + 1),
                    totalRange.end()))
            };
        }

        bool writeAudioSegmentAsWav(const QString& filePath,
                                    const ArtifactCore::AudioSegment& segment,
                                    QString* errorMessage,
                                    int bitDepth = 16)
        {
            const int channels = std::max(1, segment.channelCount());
            const int frameCount = segment.frameCount();
            const int sampleRate = std::max(1, segment.sampleRate);
            if (frameCount <= 0 || sampleRate <= 0 || segment.channelData.isEmpty()) {
                if (errorMessage) *errorMessage = QStringLiteral("Audio segment is empty");
                return false;
            }

            QFile file(filePath);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                if (errorMessage) *errorMessage = QStringLiteral("Failed to open audio temp file: %1").arg(filePath);
                return false;
            }

            if (bitDepth != 16 && bitDepth != 24) {
                if (errorMessage) *errorMessage = QStringLiteral("Unsupported WAV bit depth");
                return false;
            }
            const quint32 bytesPerSample = static_cast<quint32>(bitDepth / 8);
            const quint32 dataBytes = static_cast<quint32>(frameCount) * static_cast<quint32>(channels) * bytesPerSample;
            const quint32 riffSize = 36u + dataBytes;

            QDataStream out(&file);
            out.setByteOrder(QDataStream::LittleEndian);

            auto writeTag = [&](const char* tag) {
                if (out.writeRawData(tag, 4) != 4) {
                    return false;
                }
                return true;
            };

            if (!writeTag("RIFF")) return false;
            out << riffSize;
            if (!writeTag("WAVE")) return false;
            if (!writeTag("fmt ")) return false;
            out << quint32(16);
            out << quint16(1);
            out << quint16(channels);
            out << quint32(sampleRate);
            out << quint32(sampleRate * channels * bytesPerSample);
            out << quint16(channels * bytesPerSample);
            out << quint16(bitDepth);
            if (!writeTag("data")) return false;
            out << dataBytes;

            for (int i = 0; i < frameCount; ++i) {
                for (int ch = 0; ch < channels; ++ch) {
                    const float sample = (ch < segment.channelData.size() && i < segment.channelData[ch].size())
                        ? segment.channelData[ch][i]
                        : 0.0f;
                    const float safeSample = std::isfinite(sample) ? sample : 0.0f;
                    const float clamped = std::clamp(safeSample, -1.0f, 1.0f);
                    if (bitDepth == 24) {
                        const qint32 pcm = static_cast<qint32>(std::lround(clamped * 8388607.0f));
                        out << static_cast<quint8>(pcm & 0xff);
                        out << static_cast<quint8>((pcm >> 8) & 0xff);
                        out << static_cast<quint8>((pcm >> 16) & 0xff);
                    } else {
                        const qint16 pcm = static_cast<qint16>(std::lround(clamped * 32767.0f));
                        out << pcm;
                    }
                }
            }

            return out.status() == QDataStream::Ok;
        }

        bool exportCompositionAudioToWav(const ArtifactCompositionPtr& composition,
                                         int startFrame,
                                         int endFrame,
                                         const QString& wavPath,
                                         QString* errorMessage,
                                         int bitDepth = 16)
        {
            if (!composition) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition is null");
                return false;
            }
            if (!composition->hasAudio()) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition has no audio");
                return false;
            }

            const double fps = composition->frameRate().framerate() > 0.0
                ? composition->frameRate().framerate()
                : 30.0;
            const int frameCount = std::max(1, endFrame - startFrame);
            const int sampleRate = 48000;
            qint64 tailSamples = 0;
            if (const auto mixer = composition->getAudioMixer()) {
                tailSamples = std::max<qint64>(0, mixer->graphTailSamples());
            }
            const qint64 baseSamples = static_cast<qint64>(std::ceil(
                (static_cast<double>(frameCount) / fps) * sampleRate));
            const qint64 requestedSamples = baseSamples + tailSamples;
            if (requestedSamples <= 0 || requestedSamples > std::numeric_limits<int>::max()) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio range is too large");
                return false;
            }

            ArtifactCore::AudioSegment segment;
            if (!composition->getAudio(segment, ArtifactCore::FramePosition(startFrame),
                                       static_cast<int>(requestedSamples), sampleRate)) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio extraction failed");
                return false;
            }

            if (segment.channelCount() == 0) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio segment is empty");
                return false;
            }

            return writeAudioSegmentAsWav(wavPath, segment, errorMessage, bitDepth);
        }

        bool measureCompositionAudioForPreflight(
            const ArtifactCompositionPtr& composition,
            int startFrame,
            int endFrame,
            int sampleRate,
            ArtifactCore::AudioSpectrum& analyzer,
            QString* errorMessage)
        {
            if (!composition || !composition->hasAudio()) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition has no audio");
                return false;
            }
            const double fps = composition->frameRate().framerate() > 0.0
                ? composition->frameRate().framerate() : 30.0;
            const qint64 frameCount = std::max<qint64>(1, static_cast<qint64>(endFrame) - startFrame);
            qint64 tailSamples = 0;
            if (const auto mixer = composition->getAudioMixer()) {
                tailSamples = std::max<qint64>(0, mixer->graphTailSamples());
            }
            const qint64 baseSamples = static_cast<qint64>(std::ceil(
                (static_cast<double>(frameCount) / fps) * std::max(1, sampleRate)));
            const qint64 requestedSamples = baseSamples + tailSamples;
            if (requestedSamples <= 0 || requestedSamples > std::numeric_limits<int>::max()) {
                if (errorMessage) *errorMessage = QStringLiteral("Audio measurement range is too large");
                return false;
            }

            ArtifactCore::AudioSegment segment;
            if (!composition->getAudio(
                    segment,
                    ArtifactCore::FramePosition(startFrame),
                    static_cast<int>(requestedSamples),
                    std::max(1, sampleRate))) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio extraction failed");
                return false;
            }
            if (segment.channelCount() == 0 || segment.frameCount() <= 0) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio segment is empty");
                return false;
            }
            analyzer.resetLoudnessMeasurement();
            analyzer.process(segment);
            return std::isfinite(analyzer.getIntegratedLufs()) ||
                   std::isfinite(analyzer.getTruePeakDb());
        }

        ArtifactCore::ProjectDiagnostic makePreflightDiagnostic(
            ArtifactCore::DiagnosticSeverity severity,
            ArtifactCore::DiagnosticCategory category,
            const QString& message,
            const QString& description = QString(),
            const QString& fixAction = QString(),
            const QString& compId = QString(),
            const QString& layerId = QString())
        {
            ArtifactCore::ProjectDiagnostic diag(severity, category, message);
            if (!description.isEmpty()) {
                diag.setDescription(description);
            }
            if (!fixAction.isEmpty()) {
                diag.setFixAction(fixAction);
            }
            if (!compId.isEmpty()) {
                diag.setSourceCompId(compId);
            }
            if (!layerId.isEmpty()) {
                diag.setSourceLayerId(layerId);
            }
            return diag;
        }

        struct AlphaEdgeStats {
            qint64 sampledPixels = 0;
            qint64 edgePixels = 0;
            qint64 brighterThanAlpha = 0;
            qint64 darkerThanAlpha = 0;
            qint64 hiddenColorPixels = 0;
        };

        // Samples a rendered frame for the classic straight/premultiplied
        // mismatch signals. Fully transparent pixels that still carry colour
        // are the main source of fringes after resampling; on partial-coverage
        // pixels, premultiplied RGB can never exceed alpha, while straight RGB
        // normally does.
        AlphaEdgeStats inspectAlphaEdges(const QImage& image, int sampleStep)
        {
            AlphaEdgeStats stats;
            if (image.isNull() || image.format() != QImage::Format_RGBA8888 ||
                sampleStep < 1) {
                return stats;
            }
            const int step = std::max(1, sampleStep);
            for (int y = 0; y < image.height(); y += step) {
                const uchar* row = image.constScanLine(y);
                if (!row) continue;
                for (int x = 0; x < image.width(); x += step) {
                    const uchar* pixel = row + static_cast<qsizetype>(x) * 4;
                    const int r = pixel[0];
                    const int g = pixel[1];
                    const int b = pixel[2];
                    const int a = pixel[3];
                    const int maxChannel = std::max({r, g, b});
                    ++stats.sampledPixels;
                    if (a == 0) {
                        if (maxChannel > 16) ++stats.hiddenColorPixels;
                    } else if (a < 255) {
                        ++stats.edgePixels;
                        if (maxChannel > a + 8) ++stats.brighterThanAlpha;
                        if (maxChannel + 8 < a) ++stats.darkerThanAlpha;
                    }
                }
            }
            return stats;
        }

        QString summarizePreflightDiagnostics(const ArtifactCore::DiagnosticResult& result)
        {
            const auto diagnostics = result.getDiagnostics();
            if (diagnostics.empty()) {
                return QStringLiteral("Preflight blocked");
            }

            const auto& first = diagnostics.front();
            const QString prefix = first.isError()
                ? QStringLiteral("Preflight error")
                : first.isWarning()
                    ? QStringLiteral("Preflight warning")
                    : QStringLiteral("Preflight info");
            if (diagnostics.size() == 1) {
                return QStringLiteral("%1: %2").arg(prefix, first.getMessage());
            }
            return QStringLiteral("%1: %2 (+%3 more)")
                .arg(prefix)
                .arg(first.getMessage())
                .arg(static_cast<int>(diagnostics.size()) - 1);
        }

        QStringList buildPreflightDetails(const ArtifactCore::DiagnosticResult& result)
        {
            QStringList details;
            for (const auto& diagnostic : result.getDiagnostics()) {
                const QString severity = diagnostic.isError()
                    ? QStringLiteral("ERROR")
                    : diagnostic.isWarning()
                        ? QStringLiteral("WARNING")
                        : QStringLiteral("INFO");
                details << QStringLiteral("%1: %2").arg(severity, diagnostic.getMessage());
                if (!diagnostic.getDescription().isEmpty()) {
                    details << QStringLiteral("  %1").arg(diagnostic.getDescription());
                }
                if (!diagnostic.getFixAction().isEmpty()) {
                    details << QStringLiteral("  Fix: %1").arg(diagnostic.getFixAction());
                }
            }
            return details;
        }

        void appendMissingAssetDiagnostics(const ArtifactCompositionPtr& composition,
                                           const QString& compId,
                                           ArtifactCore::DiagnosticResult& result)
        {
            if (!composition) {
                return;
            }

            const auto layers = composition->allLayer();
            for (const auto& layer : layers) {
                if (!layer) {
                    continue;
                }

                const auto json = layer->toJson();
                QString sourcePath;
                if (json.contains(QStringLiteral("video.sourcePath"))) {
                    sourcePath = json.value(QStringLiteral("video.sourcePath")).toString();
                } else if (json.contains(QStringLiteral("image.sourcePath"))) {
                    sourcePath = json.value(QStringLiteral("image.sourcePath")).toString();
                } else if (json.contains(QStringLiteral("svg.sourcePath"))) {
                    sourcePath = json.value(QStringLiteral("svg.sourcePath")).toString();
                } else if (json.contains(QStringLiteral("model.sourcePath"))) {
                    sourcePath = json.value(QStringLiteral("model.sourcePath")).toString();
                } else if (json.contains(QStringLiteral("sourcePath"))) {
                    sourcePath = json.value(QStringLiteral("sourcePath")).toString();
                }

                const QJsonValue sequenceValue =
                    json.value(QStringLiteral("image.sequencePaths"));
                bool sourcePathIsSequenceFrame = false;
                if (sequenceValue.isArray()) {
                    QSet<QString> checkedPaths;
                    if (!sourcePath.trimmed().isEmpty()) {
                        QString sourceIdentity = QDir::cleanPath(
                            QFileInfo(sourcePath).absoluteFilePath());
#ifdef Q_OS_WIN
                        sourceIdentity = sourceIdentity.toCaseFolded();
#endif
                        for (const QJsonValue& frameValue : sequenceValue.toArray()) {
                            if (!frameValue.isString()) {
                                continue;
                            }
                            QString frameIdentity = QDir::cleanPath(
                                QFileInfo(frameValue.toString().trimmed()).absoluteFilePath());
#ifdef Q_OS_WIN
                            frameIdentity = frameIdentity.toCaseFolded();
#endif
                            if (frameIdentity == sourceIdentity) {
                                sourcePathIsSequenceFrame = true;
                                break;
                            }
                        }
                    }
                    for (const QJsonValue& frameValue : sequenceValue.toArray()) {
                        if (!frameValue.isString()) {
                            continue;
                        }
                        const QString framePath = frameValue.toString().trimmed();
                        if (framePath.isEmpty()) {
                            continue;
                        }
                        QString frameIdentity = QDir::cleanPath(
                            QFileInfo(framePath).absoluteFilePath());
#ifdef Q_OS_WIN
                        frameIdentity = frameIdentity.toCaseFolded();
#endif
                        if (checkedPaths.contains(frameIdentity)) {
                            continue;
                        }
                        checkedPaths.insert(frameIdentity);
                        const QFileInfo frameInfo(framePath);
                        if (frameInfo.exists() && frameInfo.isFile()) {
                            continue;
                        }
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::File,
                            QStringLiteral("Missing image sequence frame"),
                            QStringLiteral("Layer '%1' references a missing sequence frame: %2")
                                .arg(layer->layerName(), framePath),
                            QStringLiteral("Restore the frame file or relink the sequence"),
                            compId,
                            layer->id().toString()));
                    }
                }
                const QFileInfo sourceInfo(sourcePath);
                if (!sourcePath.isEmpty() && !sourcePathIsSequenceFrame &&
                    (!sourceInfo.exists() || !sourceInfo.isFile())) {
                    auto diag = ArtifactCore::ProjectDiagnostic::createMissingFile(
                        sourcePath,
                        layer->id().toString());
                    diag.setSourceCompId(compId);
                    result.addDiagnostic(diag);
                }
            }
        }

        void appendMatteReferenceDiagnostics(const ArtifactCompositionPtr& composition,
                                             const QString& compId,
                                             ArtifactCore::DiagnosticResult& result)
        {
            if (!composition) {
                return;
            }

            const auto layers = composition->allLayer();
            QHash<QString, ArtifactAbstractLayerPtr> layerMap;
            for (const auto& layer : layers) {
                if (layer) {
                    layerMap.insert(layer->id().toString(), layer);
                }
            }

            QSet<QString> reportedCycleKeys;
            for (const auto& layer : layers) {
                if (!layer) {
                    continue;
                }

                const QString layerId = layer->id().toString();
                const QString layerName = layer->layerName();
                for (const auto& ref : layer->matteReferences()) {
                    if (!ref.enabled || ref.sourceLayerId.isNil()) {
                        continue;
                    }

                    const QString sourceId = ref.sourceLayerId.toString();
                    if (!layerMap.contains(sourceId) &&
                        !findProjectRenderInput(ref.sourceLayerId) &&
                        (ref.sourceAssetPath.isEmpty() ||
                         !QFileInfo::exists(ref.sourceAssetPath))) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Matte source is missing for layer '%1'")
                                .arg(layerName),
                            QStringLiteral("Layer '%1' references source layer '%2', which is not present in the composition.")
                                .arg(layerName, sourceId),
                            QStringLiteral("Select a different layer as the matte source"),
                            compId, layerId));
                        continue;
                    }

                    if (sourceId == layerId) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Layer '%1' references itself as matte source")
                                .arg(layerName),
                            QStringLiteral("A layer cannot use its own rendered surface as a track matte source."),
                            QStringLiteral("Select a different layer as the matte source"),
                            compId, layerId));
                    } else if (const auto sourceLayer = layerMap.value(sourceId);
                               sourceLayer && !sourceLayer->isVisible()) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Warning,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Matte source '%1' is hidden")
                                .arg(sourceLayer->layerName()),
                            QStringLiteral("Layer '%1' uses a hidden layer as its track matte source; the matte will still be evaluated.")
                                .arg(layerName),
                            QStringLiteral("Show the matte source layer if this is unintended"),
                            compId, sourceId));
                    }
                }

                int enabledMatteCount = 0;
                for (const auto& ref : layer->matteReferences()) {
                    if (ref.enabled && !ref.sourceLayerId.isNil()) {
                        ++enabledMatteCount;
                    }
                }
                if (enabledMatteCount > 3) {
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Warning,
                        ArtifactCore::DiagnosticCategory::Matte,
                        QStringLiteral("Layer '%1' has %2 track mattes; GPU render applies at most 3")
                            .arg(layerName).arg(enabledMatteCount),
                        QStringLiteral("Layer '%1' references %2 enabled matte sources. The GPU track-matte pass supports up to 3; additional mattes are ignored on GPU renders.")
                            .arg(layerName).arg(enabledMatteCount),
                        QStringLiteral("Reduce to 3 or fewer enabled mattes, or render on the CPU path"),
                        compId, layerId));
                }

                const auto hasCycleFrom = [&layerMap](
                        const QString& currentId, QSet<QString>& path,
                        QStringList& chain, QString& cycleKey,
                        const auto& self) -> bool {
                    if (path.contains(currentId)) {
                        const int cycleStart = chain.indexOf(currentId);
                        if (cycleStart >= 0) {
                            QStringList cycleIds;
                            for (int i = cycleStart; i < chain.size(); ++i) {
                                cycleIds.push_back(chain.at(i));
                            }
                            std::sort(cycleIds.begin(), cycleIds.end());
                            cycleKey = cycleIds.join(QStringLiteral("|"));
                        }
                        return true;
                    }
                    const auto currentLayer = layerMap.value(currentId);
                    if (!currentLayer) {
                        return false;
                    }

                    path.insert(currentId);
                    chain.push_back(currentId);
                    for (const auto& ref : currentLayer->matteReferences()) {
                        if (!ref.enabled || ref.sourceLayerId.isNil() ||
                            !layerMap.contains(ref.sourceLayerId.toString())) {
                            continue;
                        }
                        if (ref.sourceLayerId.toString() == currentId) {
                            continue;
                        }
                        if (self(ref.sourceLayerId.toString(), path, chain,
                                 cycleKey, self)) {
                            chain.removeLast();
                            path.remove(currentId);
                            return true;
                        }
                    }
                    chain.removeLast();
                    path.remove(currentId);
                    return false;
                };

                QSet<QString> path;
                QStringList chain;
                QString cycleKey;
                if (hasCycleFrom(layerId, path, chain, cycleKey, hasCycleFrom) &&
                    !reportedCycleKeys.contains(cycleKey)) {
                    reportedCycleKeys.insert(cycleKey);
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Error,
                        ArtifactCore::DiagnosticCategory::CircularDep,
                        QStringLiteral("Matte reference cycle detected"),
                        QStringLiteral("Layer '%1' participates in a circular track matte chain.")
                            .arg(layerName),
                        QStringLiteral("Break the matte chain by selecting a different source"),
                        compId, layerId));
                }
            }
        }

        void appendCompositionMismatchWarnings(const ArtifactRenderJob& job,
                                                const ArtifactCompositionPtr& composition,
                                                const QString& compId,
                                                ArtifactCore::DiagnosticResult& result);

        void appendTemplateLockDiagnostics(const ArtifactCompositionPtr& composition,
                                            const QString& compId,
                                            ArtifactCore::DiagnosticResult& result);
    }

    namespace {
        using RendererChannel = ArtifactIRenderer::ChannelType;

        constexpr std::array<RendererChannel, 21> kAllRendererChannels = {
            RendererChannel::Red,
            RendererChannel::Green,
            RendererChannel::Blue,
            RendererChannel::Alpha,
            RendererChannel::Depth,
            RendererChannel::NormalX,
            RendererChannel::NormalY,
            RendererChannel::NormalZ,
            RendererChannel::VelocityX,
            RendererChannel::VelocityY,
            RendererChannel::ObjectId,
            RendererChannel::MaterialId,
            RendererChannel::AlbedoR,
            RendererChannel::AlbedoG,
            RendererChannel::AlbedoB,
            RendererChannel::Emission,
            RendererChannel::PositionX,
            RendererChannel::PositionY,
            RendererChannel::PositionZ,
            RendererChannel::U,
            RendererChannel::V,
        };

        constexpr std::array<RendererChannel, 21> kDefaultMultiChannelExportChannels = {
            RendererChannel::Red,
            RendererChannel::Green,
            RendererChannel::Blue,
            RendererChannel::Alpha,
            RendererChannel::Depth,
            RendererChannel::NormalX,
            RendererChannel::NormalY,
            RendererChannel::NormalZ,
            RendererChannel::VelocityX,
            RendererChannel::VelocityY,
            RendererChannel::ObjectId,
            RendererChannel::MaterialId,
            RendererChannel::AlbedoR,
            RendererChannel::AlbedoG,
            RendererChannel::AlbedoB,
            RendererChannel::Emission,
            RendererChannel::PositionX,
            RendererChannel::PositionY,
            RendererChannel::PositionZ,
            RendererChannel::U,
            RendererChannel::V,
        };

        QString rendererChannelKey(RendererChannel channel)
        {
            switch (channel) {
            case RendererChannel::Red:
                return QStringLiteral("R");
            case RendererChannel::Green:
                return QStringLiteral("G");
            case RendererChannel::Blue:
                return QStringLiteral("B");
            case RendererChannel::Alpha:
                return QStringLiteral("A");
            case RendererChannel::Depth:
                return QStringLiteral("Depth");
            case RendererChannel::NormalX:
                return QStringLiteral("Normal.X");
            case RendererChannel::NormalY:
                return QStringLiteral("Normal.Y");
            case RendererChannel::NormalZ:
                return QStringLiteral("Normal.Z");
            case RendererChannel::VelocityX:
                return QStringLiteral("Velocity.X");
            case RendererChannel::VelocityY:
                return QStringLiteral("Velocity.Y");
            case RendererChannel::ObjectId:
                return QStringLiteral("ObjectId");
            case RendererChannel::MaterialId:
                return QStringLiteral("MaterialId");
            case RendererChannel::AlbedoR:
                return QStringLiteral("Albedo.R");
            case RendererChannel::AlbedoG:
                return QStringLiteral("Albedo.G");
            case RendererChannel::AlbedoB:
                return QStringLiteral("Albedo.B");
            case RendererChannel::Emission:
                return QStringLiteral("Emission");
            case RendererChannel::PositionX:
                return QStringLiteral("Position.X");
            case RendererChannel::PositionY:
                return QStringLiteral("Position.Y");
            case RendererChannel::PositionZ:
                return QStringLiteral("Position.Z");
            case RendererChannel::U:
                return QStringLiteral("UV.U");
            case RendererChannel::V:
                return QStringLiteral("UV.V");
            case RendererChannel::Custom:
                return QStringLiteral("Custom");
            }
            return QStringLiteral("Unknown");
        }

        std::optional<RendererChannel> rendererChannelFromKey(const QString& key)
        {
            const QString normalized = key.trimmed();
            for (const auto channel : kAllRendererChannels) {
                if (rendererChannelKey(channel).compare(normalized, Qt::CaseInsensitive) == 0) {
                    return channel;
                }
            }
            return std::nullopt;
        }

        QStringList sanitizeMultiChannelExportChannelKeys(
            const QStringList& requestedChannels);

        ArtifactCore::ChannelType coreChannelFromRendererChannel(RendererChannel channel)
        {
            switch (channel) {
            case RendererChannel::Red: return ArtifactCore::ChannelType::Red;
            case RendererChannel::Green: return ArtifactCore::ChannelType::Green;
            case RendererChannel::Blue: return ArtifactCore::ChannelType::Blue;
            case RendererChannel::Alpha: return ArtifactCore::ChannelType::Alpha;
            case RendererChannel::Depth: return ArtifactCore::ChannelType::Depth;
            case RendererChannel::NormalX: return ArtifactCore::ChannelType::NormalX;
            case RendererChannel::NormalY: return ArtifactCore::ChannelType::NormalY;
            case RendererChannel::NormalZ: return ArtifactCore::ChannelType::NormalZ;
            case RendererChannel::VelocityX: return ArtifactCore::ChannelType::VelocityX;
            case RendererChannel::VelocityY: return ArtifactCore::ChannelType::VelocityY;
            case RendererChannel::ObjectId: return ArtifactCore::ChannelType::ObjectId;
            case RendererChannel::MaterialId: return ArtifactCore::ChannelType::MaterialId;
            case RendererChannel::AlbedoR: return ArtifactCore::ChannelType::AlbedoR;
            case RendererChannel::AlbedoG: return ArtifactCore::ChannelType::AlbedoG;
            case RendererChannel::AlbedoB: return ArtifactCore::ChannelType::AlbedoB;
            case RendererChannel::Emission: return ArtifactCore::ChannelType::Emission;
            case RendererChannel::PositionX: return ArtifactCore::ChannelType::PositionX;
            case RendererChannel::PositionY: return ArtifactCore::ChannelType::PositionY;
            case RendererChannel::PositionZ: return ArtifactCore::ChannelType::PositionZ;
            case RendererChannel::U: return ArtifactCore::ChannelType::U;
            case RendererChannel::V: return ArtifactCore::ChannelType::V;
            case RendererChannel::Custom: return ArtifactCore::ChannelType::Custom;
            }
            return ArtifactCore::ChannelType::Custom;
        }

        QStringList missingRequestedMultiChannelChannels(
            const ArtifactRenderJob& job,
            const ArtifactCore::MultiChannelImage& image)
        {
            QStringList missing;
            const size_t expectedSamples = static_cast<size_t>(image.width()) * image.height();
            for (const auto& key : sanitizeMultiChannelExportChannelKeys(
                     job.multiChannelExportChannels)) {
                const auto rendererChannel = rendererChannelFromKey(key);
                if (!rendererChannel) {
                    missing.push_back(key);
                    continue;
                }
                const auto channel = image.getChannel(
                    coreChannelFromRendererChannel(*rendererChannel));
                if (!channel || !channel->data() || channel->size() != expectedSamples) {
                    missing.push_back(key);
                }
            }
            return missing;
        }

        ArtifactCore::DeepImageBuffer deepImageFromResolvedChannels(
            const ArtifactCore::MultiChannelImage& image)
        {
            const int width = image.width();
            const int height = image.height();
            if (width <= 0 || height <= 0) return {};

            const size_t pixelCount = static_cast<size_t>(width) *
                static_cast<size_t>(height);
            if (pixelCount > std::numeric_limits<size_t>::max() / 4u) {
                return {};
            }
            const auto red = image.getChannel(ArtifactCore::ChannelType::Red);
            const auto green = image.getChannel(ArtifactCore::ChannelType::Green);
            const auto blue = image.getChannel(ArtifactCore::ChannelType::Blue);
            const auto alpha = image.getChannel(ArtifactCore::ChannelType::Alpha);
            const auto depth = image.getChannel(ArtifactCore::ChannelType::Depth);
            if (!red || !green || !blue || !alpha || !depth ||
                !red->data() || !green->data() || !blue->data() ||
                !alpha->data() || !depth->data() ||
                red->size() != pixelCount || green->size() != pixelCount ||
                blue->size() != pixelCount || alpha->size() != pixelCount ||
                depth->size() != pixelCount) {
                return {};
            }

            // Render-queue output is a cold path. The resolved AOV payload is
            // already on the CPU, so do not issue a second GPU readback merely
            // to construct the one-sample-per-pixel Deep interchange buffer.
            std::vector<float> rgba(pixelCount * 4u);
            for (size_t index = 0; index < pixelCount; ++index) {
                rgba[index * 4u + 0u] = red->data()[index];
                rgba[index * 4u + 1u] = green->data()[index];
                rgba[index * 4u + 2u] = blue->data()[index];
                rgba[index * 4u + 3u] = alpha->data()[index];
            }
            return ArtifactCore::DeepImageBuffer::fromFlatRGBAWithDepth(
                rgba.data(), depth->data(), width, height);
        }

        QStringList defaultMultiChannelExportChannelKeys()
        {
            QStringList names;
            names.reserve(static_cast<int>(kDefaultMultiChannelExportChannels.size()));
            for (const auto channel : kDefaultMultiChannelExportChannels) {
                names.push_back(rendererChannelKey(channel));
            }
            return names;
        }

        QStringList sanitizeMultiChannelExportChannelKeys(const QStringList& requestedChannels)
        {
            QStringList sanitized;
            for (const auto& name : requestedChannels) {
                const auto parsed = rendererChannelFromKey(name.trimmed());
                if (!parsed.has_value()) {
                    continue;
                }
                const QString canonical = rendererChannelKey(*parsed);
                if (!sanitized.contains(canonical, Qt::CaseInsensitive)) {
                    sanitized.push_back(canonical);
                }
            }
            if (sanitized.isEmpty()) {
                sanitized = defaultMultiChannelExportChannelKeys();
            }
            return sanitized;
        }

        bool requestedMultiChannelContains(const ArtifactRenderJob& job,
                                           const QString& channelName)
        {
            const QStringList channels =
                sanitizeMultiChannelExportChannelKeys(job.multiChannelExportChannels);
            return channels.contains(channelName, Qt::CaseInsensitive);
        }

        quint32 cryptomatteMurmurHash(const QString& value)
        {
            // The render pass and manifest must use precisely the same
            // 32-bit MurmurHash payload. Keep the conversion owned by the Core
            // Cryptomatte contract instead of maintaining a local variant.
            return ArtifactCore::Image::Cryptomatte::CryptoSample::nameToId(value);
        }

        QString cryptomatteMetadataId(const QString& layerName)
        {
            // Cryptomatte's metadata id is the first seven hexadecimal
            // digits of the adjusted uint32-to-float payload.
            QString value = QString::number(
                ArtifactCore::Image::Cryptomatte::CryptoSample::nameToId(layerName),
                16).rightJustified(8, QLatin1Char('0'));
            value.chop(1);
            return value;
        }

        QString buildCryptomatteManifestJson(const ArtifactCompositionPtr& composition,
                                             bool materialManifest)
        {
            if (!composition) {
                return QStringLiteral("{}");
            }

            QJsonObject manifest;
            const auto& layers = composition->allLayerRef();
            for (const auto& layer : layers) {
                if (!layer) {
                    continue;
                }

                QString entryName;
                quint32 hashedValue = 0;
                if (materialManifest) {
                    entryName = layer->layerName() + QStringLiteral("|material");
                    if (auto* modelLayer =
                            dynamic_cast<Artifact3DLayer*>(layer.get())) {
                        entryName = modelLayer->materialSignature();
                    }
                    hashedValue = cryptomatteMurmurHash(entryName);
                } else {
                    entryName = layer->id().toString();
                    hashedValue = cryptomatteMurmurHash(entryName);
                }

                if (entryName.trimmed().isEmpty()) {
                    continue;
                }
                // Cryptomatte manifests map the original name to its encoded
                // uint32 bit payload in hexadecimal. Nuke uses this exact
                // direction when rebuilding its ID-to-name lookup.
                const QString hashValue =
                    QString::number(static_cast<qulonglong>(hashedValue), 16)
                        .rightJustified(8, QLatin1Char('0'));
                if (!manifest.contains(entryName)) {
                    manifest.insert(entryName, hashValue);
                }
            }

            return QString::fromUtf8(
                QJsonDocument(manifest).toJson(QJsonDocument::Compact));
        }

        void appendCryptomatteMetadata(
            ArtifactCore::ImageExportOptions& options, const QString& draftPrefix,
            const QString& standardId, const QString& displayName,
            const QString& manifestJson)
        {
            options.stringAttributes.insert(
                QStringLiteral("%1.name").arg(draftPrefix), displayName);
            options.stringAttributes.insert(
                QStringLiteral("%1.hash").arg(draftPrefix),
                QStringLiteral("MurmurHash3_32"));
            options.stringAttributes.insert(
                QStringLiteral("%1.manifest").arg(draftPrefix), manifestJson);

            const QString standardPrefix =
                QStringLiteral("cryptomatte/%1").arg(standardId);
            options.stringAttributes.insert(
                QStringLiteral("%1/name").arg(standardPrefix), displayName);
            options.stringAttributes.insert(
                QStringLiteral("%1/hash").arg(standardPrefix),
                QStringLiteral("MurmurHash3_32"));
            options.stringAttributes.insert(
                QStringLiteral("%1/conversion").arg(standardPrefix),
                QStringLiteral("uint32_to_float32"));
            options.stringAttributes.insert(
                QStringLiteral("%1/manifest").arg(standardPrefix),
                manifestJson);
        }

        void populateCryptomatteDraftAttributes(
            const ArtifactRenderJob& job, const ArtifactCompositionPtr& composition,
            ArtifactCore::ImageExportOptions& options)
        {
            if (!job.multiChannelExportEnabled || !composition) {
                return;
            }

            options.creator = QStringLiteral("ArtifactStudio");
            if (requestedMultiChannelContains(job, QStringLiteral("ObjectId"))) {
                appendCryptomatteMetadata(
                    options, QStringLiteral("artifact.cryptomatte.object"),
                    cryptomatteMetadataId(QStringLiteral("CryptoObject")),
                    QStringLiteral("CryptoObject"),
                    buildCryptomatteManifestJson(composition, false));
            }
            if (requestedMultiChannelContains(job, QStringLiteral("MaterialId"))) {
                appendCryptomatteMetadata(
                    options, QStringLiteral("artifact.cryptomatte.material"),
                    cryptomatteMetadataId(QStringLiteral("CryptoMaterial")),
                    QStringLiteral("CryptoMaterial"),
                    buildCryptomatteManifestJson(composition, true));
            }
        }

        void configureRendererChannelsForRenderQueueJob(
            ArtifactIRenderer& renderer, const ArtifactRenderJob& job)
        {
            const bool requiresChannels = job.multiChannelExportEnabled ||
                job.deepExportEnabled;
            renderer.setMultiChannelEnabled(requiresChannels);
            for (const auto channel : kAllRendererChannels) {
                renderer.setChannelEnabled(channel, false);
                renderer.setAuxiliaryChannelSource(channel, nullptr);
            }

            if (!requiresChannels) {
                return;
            }

            QStringList requestedChannels =
                sanitizeMultiChannelExportChannelKeys(job.multiChannelExportChannels);
            if (job.deepExportEnabled) {
                requestedChannels << QStringLiteral("R") << QStringLiteral("G")
                                  << QStringLiteral("B") << QStringLiteral("A")
                                  << QStringLiteral("Depth");
                requestedChannels.removeDuplicates();
            }
            for (const auto& channelName : requestedChannels) {
                const auto channel = rendererChannelFromKey(channelName);
                if (channel.has_value()) {
                    renderer.setChannelEnabled(*channel, true);
                }
            }
        }

        void appendCompositionMismatchWarnings(const ArtifactRenderJob& job,
                                               const ArtifactCompositionPtr& composition,
                                               const QString& compId,
                                               ArtifactCore::DiagnosticResult& result)
        {
            if (!composition) {
                return;
            }

            const QSize compSize = composition->effectiveCompositionSize();
            const int compWidth = std::max(1, compSize.width());
            const int compHeight = std::max(1, compSize.height());
            if (compWidth > 0 && compHeight > 0 &&
                (job.resolutionWidth != compWidth || job.resolutionHeight != compHeight)) {
                const QString variantId = composition->activeResponsiveLayoutVariantId().trimmed();
                auto diag = makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Render size differs from composition size"),
                    QStringLiteral("Job output is %1x%2 while the composition is %3x%4.")
                        .arg(job.resolutionWidth)
                        .arg(job.resolutionHeight)
                        .arg(compWidth)
                        .arg(compHeight),
                    variantId.isEmpty()
                        ? QStringLiteral("Confirm whether the mismatch is intentional")
                        : QStringLiteral("Active layout variant is %1. Confirm whether the mismatch is intentional.")
                              .arg(variantId),
                    compId);
                result.addDiagnostic(diag);
            }

            const double compFps = composition->frameRate().framerate();
            if (compFps > 0.0 && job.frameRate > 0.0 &&
                std::abs(job.frameRate - compFps) > 0.01) {
                auto diag = makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Render frame rate differs from composition frame rate"),
                    QStringLiteral("Job frame rate is %1 fps while the composition is %2 fps.")
                        .arg(job.frameRate, 0, 'f', 3)
                        .arg(compFps, 0, 'f', 3),
                    QStringLiteral("Confirm whether the mismatch is intentional"),
                    compId);
                result.addDiagnostic(diag);
            }
        }

        void appendTemplateLockDiagnostics(const ArtifactCompositionPtr& composition,
                                            const QString& compId,
                                            ArtifactCore::DiagnosticResult& result)
        {
            if (!composition) {
                return;
            }

            const auto compJson = composition->toJson();
            const auto templateLockObj = compJson.object().value(QStringLiteral("templateLock")).toObject();
            if (templateLockObj.isEmpty()) {
                return;
            }

            const auto schema = ArtifactCore::TemplateLockSchema::fromJson(templateLockObj);
            if (!schema.isEnabled) {
                return;
            }

            for (const auto& region : schema.protectedRegions) {
                if (region.editability == ArtifactCore::Editability::Locked) {
                    auto diag = makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Warning,
                        ArtifactCore::DiagnosticCategory::Configuration,
                        QStringLiteral("Template locked region will be exported"),
                        QStringLiteral("Protected region '%1' (%2) is locked and will be included as-is in the export.")
                            .arg(region.displayName, region.description),
                        QStringLiteral("Verify the protected region does not contain sensitive or incorrect content"),
                        compId);
                    result.addDiagnostic(diag);
                }
            }

            if (!schema.editableFields.isEmpty()) {
                int editableCount = 0;
                for (const auto& field : schema.editableFields) {
                    if (!field.fieldId.isEmpty()) {
                        ++editableCount;
                    }
                }
                if (editableCount > 0) {
                    auto diag = makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Info,
                        ArtifactCore::DiagnosticCategory::Configuration,
                        QStringLiteral("Template has editable fields"),
                        QStringLiteral("The template has %1 editable field(s) that can be customized per export.")
                            .arg(editableCount),
                        QStringLiteral("Use template variations to customize output"),
                        compId);
                    result.addDiagnostic(diag);
                }
            }
        }

        QImage makeMultiChannelPreview(
            const ArtifactCore::MultiChannelImage& image, const QSize& previewSize)
        {
            if (image.isEmpty() || previewSize.isEmpty()) return {};
            const auto red = image.getChannel(ArtifactCore::ChannelType::Red);
            const auto green = image.getChannel(ArtifactCore::ChannelType::Green);
            const auto blue = image.getChannel(ArtifactCore::ChannelType::Blue);
            const auto fallbackTypes = image.channelTypes();
            ArtifactCore::SharedPtr<const ArtifactCore::VideoChannel> fallback;
            if (!fallbackTypes.empty()) {
                fallback = image.getChannel(fallbackTypes.front());
            }
            if ((!red || !green || !blue) && !fallback) return {};

            QImage preview(previewSize, QImage::Format_RGBA8888);
            const auto channelData = [](const auto& channel) -> const float* {
                return channel && channel->data() ? channel->data() : nullptr;
            };
            const float* redData = channelData(red);
            const float* greenData = channelData(green);
            const float* blueData = channelData(blue);
            const float* fallbackData = channelData(fallback);
            const size_t redSize = red ? red->size() : 0u;
            const size_t greenSize = green ? green->size() : 0u;
            const size_t blueSize = blue ? blue->size() : 0u;
            const size_t fallbackSize = fallback ? fallback->size() : 0u;
            const int previewHeight = preview.height();
            const int previewWidth = preview.width();
            const int sourceWidth = image.width();
            const int sourceHeight = image.height();
            const auto buildPreviewRow = [&](int y) {
                auto* dst = preview.scanLine(y);
                const int sourceY = static_cast<int>(
                    static_cast<std::int64_t>(y) * sourceHeight / previewHeight);
                for (int x = 0; x < previewWidth; ++x) {
                    const int sourceX = static_cast<int>(
                        static_cast<std::int64_t>(x) * sourceWidth / previewWidth);
                    const size_t pixel = static_cast<size_t>(sourceY) *
                                         static_cast<size_t>(sourceWidth) +
                                         static_cast<size_t>(sourceX);
                    const auto sample = [pixel](const float* data, size_t size) {
                        return data && size > pixel ? data[pixel] : 0.0f;
                    };
                    const float gray = sample(fallbackData, fallbackSize);
                    const auto toByte = [](float value) {
                        return static_cast<uint8_t>(
                            std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
                    };
                    const size_t byteIndex = static_cast<size_t>(x) * 4u;
                    dst[byteIndex + 0] = toByte(red ? sample(redData, redSize) : gray);
                    dst[byteIndex + 1] = toByte(green ? sample(greenData, greenSize) : gray);
                    dst[byteIndex + 2] = toByte(blue ? sample(blueData, blueSize) : gray);
                    dst[byteIndex + 3] = 255;
                }
            };
            ArtifactCore::Parallel::ForPixels(
                0, previewHeight, previewWidth, previewHeight,
                buildPreviewRow);
            return preview;
        }

        void appendUnsupportedAovWarnings(const ArtifactRenderJob& job,
                                           const QString& compId,
                                           ArtifactCore::DiagnosticResult& result)
        {
            if (!job.multiChannelExportEnabled) {
                return;
            }

            if (Artifact::deriveContainerFromJob(job) != QStringLiteral("exr")) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Multi-channel output requires EXR"),
                    QStringLiteral("Named AOV channels are only serialized by the EXR image-sequence path."),
                    QStringLiteral("Choose EXR Sequence for this render job"),
                    compId));
            }
            const QString requestedBackend = job.renderBackend.trimmed().toLower();
            if (requestedBackend == QStringLiteral("cpu") ||
                requestedBackend.startsWith(QStringLiteral("external"))) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Multi-channel output requires GPU rendering"),
                    QStringLiteral("The CPU composition path does not produce named AOV attachments."),
                    QStringLiteral("Choose Auto or GPU as the render backend"),
                    compId));
            }
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Info,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("AOV export uses the scene render boundary"),
                QStringLiteral("Beauty and named AOVs are captured before composition final-image effects. This keeps Depth, Normal, Velocity, Position, UV, and ID channels spatially aligned."),
                QStringLiteral("Bake final-image effects into layers when they must affect the exported Beauty channel"),
                compId));

            if (job.deepExportEnabled) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Info,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Deep EXR uses one sample per pixel"),
                    QStringLiteral("This Deep EXR is constructed from Beauty plus the resolved Depth AOV. "
                                   "It preserves one visible depth sample per pixel, not native multi-hit visibility."),
                    QStringLiteral("Use it for depth-aware interchange; native multi-sample Deep requires renderer support"),
                    compId));
            }

            const QStringList channels =
                sanitizeMultiChannelExportChannelKeys(job.multiChannelExportChannels);
            const bool requestsVelocity =
                channels.contains(QStringLiteral("Velocity.X"), Qt::CaseInsensitive) ||
                channels.contains(QStringLiteral("Velocity.Y"), Qt::CaseInsensitive);
            if (requestsVelocity) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Velocity AOV covers 3D and transform-based 2D motion"),
                    QStringLiteral("This job requests Velocity.X/Y. 3D object and active camera motion are exported from the GPU velocity pass, and 2D layer vectors are generated on the export path from each layer's frame-to-frame transform delta in matching NDC units. The 2D vectors cover layer transforms only; effect and mesh-vertex deformation are not included."),
                    QStringLiteral("Velocity covers 3D/camera motion and transform-based 2D layer motion; effect-driven 2D deformation is not exported"),
                    compId));
            }

            const bool requestsObjectId =
                channels.contains(QStringLiteral("ObjectId"), Qt::CaseInsensitive);
            const bool requestsMaterialId =
                channels.contains(QStringLiteral("MaterialId"), Qt::CaseInsensitive);
            if (requestsObjectId || requestsMaterialId) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Info,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Cryptomatte export uses ranked coverage"),
                    QStringLiteral("ObjectId/MaterialId exports add CryptoObject/CryptoMaterial channels with ranked coverage: 2D layer coverage is measured from solo-layer alpha, GPU 3D IDs are merged as a single beauty-alpha rank, and the EXR carries a MurmurHash3 manifest, uint32_to_float32 conversion, and cryptomatte/* metadata. Deeper translucent 3D coverage beyond the front rank and full 2D/3D mixed-pixel reconciliation are not included."),
                    QStringLiteral("Use the EXR as ranked Cryptomatte for 2D and front-most 3D coverage; multi-layer translucent 3D selection remains a deep-AOV limitation"),
                    compId));
            }
        }
    }
    // Select a storage type the chosen image-sequence format can represent.
    // DPX uses unsigned integer samples for 10/12/16-bit output; EXR/TIFF retain
    // their existing HALF/FLOAT behavior for 16/32-bit output.
    static OIIO::TypeDesc bitDepthToTypeDesc(int bitDepth,
                                             const QString& outputExtension)
    {
        const QString extension = outputExtension.trimmed().toLower();
        const bool isDpx = extension == QStringLiteral("dpx");
        const bool isExrOrTiff = extension == QStringLiteral("exr") ||
            extension == QStringLiteral("tiff") ||
            extension == QStringLiteral("tif");
        switch (bitDepth) {
        case 10:
        case 12:
            return isDpx ? OIIO::TypeDesc::UINT16 : OIIO::TypeDesc::UINT8;
        case 16:
            return isDpx ? OIIO::TypeDesc::UINT16
                         : (isExrOrTiff ? OIIO::TypeDesc::HALF
                                        : OIIO::TypeDesc::UINT8);
        case 32:
            return (isDpx || isExrOrTiff) ? OIIO::TypeDesc::FLOAT
                                          : OIIO::TypeDesc::UINT8;
        case 8:
        default:
            return OIIO::TypeDesc::UINT8;
        }
    }

    struct OutputFramePatternMarker {
        int position = -1;
        int length = 0;
    };

    static OutputFramePatternMarker firstOutputFramePatternMarker(
        const QString& fileName)
    {
        OutputFramePatternMarker marker;
        const auto consider = [&marker](int position, int length) {
            if (position >= 0 &&
                (marker.position < 0 || position < marker.position)) {
                marker = OutputFramePatternMarker{position, length};
            }
        };

        const int bracketedHashPosition = fileName.indexOf(QStringLiteral("[####]"));
        consider(bracketedHashPosition, bracketedHashPosition >= 0 ? 6 : 0);
        const int hashPosition = fileName.indexOf(QStringLiteral("####"));
        consider(hashPosition, hashPosition >= 0 ? 4 : 0);
        const int wildcardPosition = fileName.indexOf(QLatin1Char('*'));
        consider(wildcardPosition, wildcardPosition >= 0 ? 1 : 0);

        static const QRegularExpression percentFrameToken(
            QStringLiteral("%(?:0\\d+)?d"));
        const auto percentMatch = percentFrameToken.match(fileName);
        if (percentMatch.hasMatch()) {
            consider(percentMatch.capturedStart(), percentMatch.capturedLength());
        }
        return marker;
    }

    static QString sequenceFramePath(const QString& outputPath,
                                     int frameNumber,
                                     int framePadding,
                                     const QString& frameExtension)
    {
        const QFileInfo info(outputPath);
        QString baseName = info.completeBaseName();
        if (baseName.isEmpty()) baseName = QStringLiteral("render");
        QString extension = frameExtension.trimmed();
        if (extension.isEmpty()) extension = info.suffix();
        const QString frame = QStringLiteral("%1")
            .arg(frameNumber, std::clamp(framePadding, 1, 10), 10,
                 QLatin1Char('0'));
        const OutputFramePatternMarker marker =
            firstOutputFramePatternMarker(baseName);
        if (marker.position >= 0) {
            baseName.replace(marker.position, marker.length, frame);
        } else {
            baseName += QLatin1Char('_') + frame;
        }
        const QString fileName = extension.isEmpty()
            ? baseName
            : baseName + QLatin1Char('.') + extension;
        return info.dir().filePath(fileName);
    }

    static QString outputSequenceReservationKey(const QString& outputPath,
                                                const QString& frameExtension)
    {
        const QFileInfo info(outputPath);
        QString baseName = info.completeBaseName();
        if (baseName.isEmpty()) baseName = QStringLiteral("render");
        const OutputFramePatternMarker marker =
            firstOutputFramePatternMarker(baseName);
        if (marker.position >= 0) {
            baseName.replace(marker.position, marker.length,
                             QStringLiteral("<frame>"));
        } else {
            baseName += QStringLiteral("_<frame>");
        }
        const QString extension = frameExtension.trimmed().isEmpty()
            ? info.suffix() : frameExtension.trimmed();
        const QString fileName = extension.isEmpty()
            ? baseName
            : baseName + QLatin1Char('.') + extension;
        QString key = QDir::cleanPath(info.dir().absoluteFilePath(fileName));
#ifdef Q_OS_WIN
        key = key.toCaseFolded();
#endif
        return key;
    }

    static bool outputPathExists(const QString& outputPath,
                                 bool imageSequence,
                                 const QString& frameExtension)
    {
        const QFileInfo info(outputPath);
        if (!imageSequence) {
            return info.exists();
        }

        const QString baseName = info.completeBaseName().isEmpty()
            ? QStringLiteral("render") : info.completeBaseName();
        const OutputFramePatternMarker marker =
            firstOutputFramePatternMarker(baseName);
        QString expression = QStringLiteral("^");
        if (marker.position >= 0) {
            expression += QRegularExpression::escape(baseName.left(marker.position));
            expression += QStringLiteral("\\d+");
            expression += QRegularExpression::escape(
                baseName.mid(marker.position + marker.length));
        } else {
            expression += QRegularExpression::escape(baseName);
            expression += QStringLiteral("_\\d+");
        }
        const QString extension = frameExtension.trimmed().isEmpty()
            ? info.suffix() : frameExtension.trimmed();
        if (!extension.isEmpty()) {
            expression += QStringLiteral("\\.") +
                          QRegularExpression::escape(extension);
        }
        expression += QLatin1Char('$');
        QRegularExpression matcher(expression);
#ifdef Q_OS_WIN
        matcher.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
#endif
        const QDir directory = info.dir();
        const QStringList entries = directory.entryList(
            QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
        for (const QString& entry : entries) {
            if (matcher.match(entry).hasMatch()) {
                return true;
            }
        }
        return false;
    }

    static QString outputPathReservationKey(const QString& outputPath)
    {
        if (outputPath.trimmed().isEmpty()) {
            return {};
        }
        QString key = QDir::cleanPath(QFileInfo(outputPath).absoluteFilePath());
#ifdef Q_OS_WIN
        key = key.toCaseFolded();
#endif
        return key;
    }

    static bool isImageSequenceOutput(const ArtifactRenderJob& job)
    {
        return Artifact::isImageSequenceContainer(
            Artifact::deriveContainerFromJob(job));
    }

    static QString outputSequenceExtension(const ArtifactRenderJob& job)
    {
        const QString format = job.outputFormat.trimmed().isEmpty()
            ? Artifact::deriveContainerFromJob(job)
            : job.outputFormat;
        return Artifact::sequenceExtension(format, job.codec);
    }

    static QString outputPathReservationKey(const ArtifactRenderJob& job)
    {
        if (isImageSequenceOutput(job)) {
            return outputSequenceReservationKey(job.outputPath,
                                                outputSequenceExtension(job));
        }
        return outputPathReservationKey(job.outputPath);
    }

    static QString outputVersionBaseName(const QString& fileName,
                                         int patternPosition = -1)
    {
        QString base = patternPosition >= 0
            ? fileName.left(patternPosition)
            : QFileInfo(fileName).completeBaseName();
        if (patternPosition >= 0 && !base.isEmpty() &&
            (base.endsWith(QLatin1Char('_')) || base.endsWith(QLatin1Char('-')) ||
             base.endsWith(QLatin1Char('.')))) {
            base.chop(1);
        }
        static const QRegularExpression versionSuffix(
            QStringLiteral("_v(\\d+)$"), QRegularExpression::CaseInsensitiveOption);
        const auto match = versionSuffix.match(base);
        base = match.hasMatch() ? base.left(match.capturedStart()) : base;
        return base.isEmpty() ? QStringLiteral("render") : base;
    }

    static int firstOutputVersion(const QString& fileName,
                                  int patternPosition = -1)
    {
        QString base = patternPosition >= 0
            ? fileName.left(patternPosition)
            : QFileInfo(fileName).completeBaseName();
        if (patternPosition >= 0 && !base.isEmpty() &&
            (base.endsWith(QLatin1Char('_')) || base.endsWith(QLatin1Char('-')) ||
             base.endsWith(QLatin1Char('.')))) {
            base.chop(1);
        }
        static const QRegularExpression versionSuffix(
            QStringLiteral("_v(\\d+)$"), QRegularExpression::CaseInsensitiveOption);
        const auto match = versionSuffix.match(base);
        if (!match.hasMatch()) {
            return 1;
        }
        bool ok = false;
        const int previous = match.captured(1).toInt(&ok);
        return ok && previous < std::numeric_limits<int>::max()
            ? std::max(1, previous + 1) : 1;
    }

    static QString versionedOutputCandidate(const QString& outputPath,
                                            qint64 version,
                                            bool imageSequence)
    {
        const QFileInfo info(outputPath);
        const QString baseName = info.completeBaseName();
        const OutputFramePatternMarker marker = imageSequence
            ? firstOutputFramePatternMarker(baseName)
            : OutputFramePatternMarker{};
        const QString versionTag = QStringLiteral("_v%1")
            .arg(version, 3, 10, QLatin1Char('0'));

        if (marker.position >= 0) {
            QString prefix = baseName.left(marker.position);
            QString separator;
            if (!prefix.isEmpty() &&
                (prefix.endsWith(QLatin1Char('_')) ||
                 prefix.endsWith(QLatin1Char('-')) ||
                 prefix.endsWith(QLatin1Char('.')))) {
                separator = prefix.right(1);
                prefix.chop(1);
            }
            prefix = outputVersionBaseName(baseName, marker.position);
            const QString extension = info.suffix().isEmpty()
                ? QString() : QLatin1Char('.') + info.suffix();
            return info.dir().filePath(prefix + versionTag + separator +
                baseName.mid(marker.position) + extension);
        }

        const QString base = outputVersionBaseName(info.fileName());
        const QString suffix = info.suffix();
        const QString candidateName = suffix.isEmpty()
            ? base + versionTag
            : base + versionTag + QLatin1Char('.') + suffix;
        return info.dir().filePath(candidateName);
    }

    // Resolve output collisions once, at the job-start boundary. Sequence paths
    // are checked against their generated frame names before any frame is written.
    static bool resolveOutputPath(const ArtifactRenderJob& job,
                                  bool autoVersionOutput,
                                  const QSet<QString>& reservedOutputs,
                                  QString* resolvedPath,
                                  QString* errorMessage)
    {
        if (!resolvedPath) {
            if (errorMessage) *errorMessage = QStringLiteral("Output path result is unavailable.");
            return false;
        }
        const QString requested = job.outputPath.trimmed();
        if (requested.isEmpty()) {
            *resolvedPath = requested;
            return true;
        }
        if (!autoVersionOutput) {
            *resolvedPath = requested;
            return true;
        }
        const bool imageSequence = isImageSequenceOutput(job);
        const QString frameExtension = outputSequenceExtension(job);
        const QString requestedKey = imageSequence
            ? outputSequenceReservationKey(requested, frameExtension)
            : outputPathReservationKey(requested);
        const bool collides = outputPathExists(requested, imageSequence,
                                               frameExtension) ||
            reservedOutputs.contains(requestedKey);
        if (!collides) {
            *resolvedPath = requested;
            return true;
        }

        const QFileInfo info(requested);
        const OutputFramePatternMarker marker = imageSequence
            ? firstOutputFramePatternMarker(info.completeBaseName())
            : OutputFramePatternMarker{};
        const int firstVersion = firstOutputVersion(
            imageSequence ? info.completeBaseName() : info.fileName(),
            marker.position);
        for (int attempt = 0; attempt < 100000; ++attempt) {
            const qint64 version = static_cast<qint64>(firstVersion) + attempt;
            const QString candidate = versionedOutputCandidate(
                requested, version, imageSequence);
            const QString candidateKey = imageSequence
                ? outputSequenceReservationKey(candidate, frameExtension)
                : outputPathReservationKey(candidate);
            if (!outputPathExists(candidate, imageSequence, frameExtension) &&
                !reservedOutputs.contains(candidateKey)) {
                *resolvedPath = candidate;
                return true;
            }
        }
        if (errorMessage) {
            *errorMessage = QStringLiteral("Could not find an unused versioned output path.");
        }
        return false;
    }

    static void registerRenderQueueContextSnapshot(const ArtifactRenderJob& job,
                                                   const QString& compositionId,
                                                   const ArtifactCompositionPtr& composition,
                                                   int frameNumber)
    {
        const QSize outputSize(std::max(1, job.resolutionWidth), std::max(1, job.resolutionHeight));
        const QSize compSize = composition
            ? composition->effectiveCompositionSize()
            : outputSize;
        const int canvasW = std::max(1, compSize.width());
        const int canvasH = std::max(1, compSize.height());
        const float resolutionScale = canvasW > 0
            ? static_cast<float>(outputSize.width()) / static_cast<float>(canvasW)
            : 1.0f;
        auto ctx = createFinalExportContext(frameNumber,
                                            outputSize,
                                            QSizeF(canvasW, canvasH),
                                            RenderROI(0.0f,
                                                      0.0f,
                                                      static_cast<float>(canvasW),
                                                      static_cast<float>(canvasH)),
                                            resolutionScale);
        ctx->frameRate = static_cast<float>(job.frameRate > 0.0 ? job.frameRate : 30.0);

        const QString key = RenderContextRegistry::instance().makeKey(
            RenderPurpose::FinalExport,
            compositionId,
            frameNumber,
            ctx->resolutionScale);
        auto snapshot = createRenderContextSnapshot(*ctx, RenderPurpose::FinalExport, key);
        RenderContextRegistry::instance().registerSnapshot(snapshot);
    }

    // レンダリングキューマネージャクラス
    class ArtifactRenderQueueManager {
    public:
        // 失敗フレーム情報
        struct FailedFrameInfo {
            int jobId;
            int frameNumber;
            QString errorMessage;
            qint64 timestamp;
        };
        
        // 失敗フレーム検出器
        class FailedFrameDetector {
        public:
            QList<FailedFrameInfo> detectFailedFrames(int jobId, const ArtifactRenderJob& job) {
                QList<FailedFrameInfo> failedFrames;
                const int startFrame = job.startFrame;
                const int endFrame = job.endFrame;
                QString outputPath = job.outputPath.trimmed();
                
                // 画像シーケンスかどうかを判定
                const QString ext = QFileInfo(outputPath).suffix().toLower();
                const QString format = Artifact::deriveContainerFromJob(job);
                const bool isSequence = Artifact::isImageSequenceContainer(format) ||
                                        ext == QLatin1String("png") || ext == QLatin1String("exr") ||
                                        ext == QLatin1String("tiff") || ext == QLatin1String("tif") ||
                                        ext == QLatin1String("jpg") || ext == QLatin1String("jpeg") ||
                                        ext == QLatin1String("bmp") || ext == QLatin1String("dpx") ||
                                        ext == QLatin1String("hdr") || ext == QLatin1String("tga");
                
                if (isSequence) {
                    // シーケンスの場合、各フレームの存在をチェック
                    for (int f = startFrame; f < endFrame; ++f) {
                        QString framePath = generateFramePath(
                            outputPath, f, job.framePadding,
                            outputSequenceExtension(job));
                        if (!QFile::exists(framePath)) {
                            failedFrames.append(FailedFrameInfo{jobId, f, QStringLiteral("Frame not found"), QDateTime::currentMSecsSinceEpoch()});
                        } else if (QFileInfo(framePath).size() == 0) {
                            failedFrames.append(FailedFrameInfo{jobId, f, QStringLiteral("Frame is empty"), QDateTime::currentMSecsSinceEpoch()});
                        } else {
                            QImage image(framePath);
                            if (!image.isNull()) {
                                bool hasVisiblePixel = false;
                                const int stepX = std::max(1, image.width() / 16);
                                const int stepY = std::max(1, image.height() / 16);
                                for (int y = 0; y < image.height() && !hasVisiblePixel; y += stepY) {
                                    for (int x = 0; x < image.width(); x += stepX) {
                                        const QColor pixel = image.pixelColor(x, y);
                                        if (pixel.red() > 2 || pixel.green() > 2 || pixel.blue() > 2) {
                                            hasVisiblePixel = true;
                                            break;
                                        }
                                    }
                                }
                                if (!hasVisiblePixel) {
                                    failedFrames.append(FailedFrameInfo{jobId, f, QStringLiteral("Frame is black"), QDateTime::currentMSecsSinceEpoch()});
                                }
                            }
                        }
                    }
                } else {
                    // 動画ファイルの場合、ファイルの存在とサイズをチェック
                    if (!QFile::exists(outputPath)) {
                        failedFrames.append(FailedFrameInfo{jobId, -1, QStringLiteral("Output file not found"), QDateTime::currentMSecsSinceEpoch()});
                    } else if (QFileInfo(outputPath).size() == 0) {
                        failedFrames.append(FailedFrameInfo{jobId, -1, QStringLiteral("Output file is empty"), QDateTime::currentMSecsSinceEpoch()});
                    }
                }
                
                return failedFrames;
            }
            
        private:
            QString generateFramePath(const QString& basePath,
                                      int frameNumber,
                                      int framePadding,
                                      const QString& frameExtension) {
                return sequenceFramePath(basePath, frameNumber, framePadding,
                                         frameExtension);
            }
        };
        void addJob(const ArtifactRenderJob& job) {
            ArtifactRenderJob normalized = job;
            if (normalized.outputPath.trimmed().isEmpty()) {
                normalized.outputPath = defaultOutputPathForJob(normalized);
            }
            jobs.append(normalized);
            if (jobAdded) jobAdded(jobs.size() - 1);
        }

        void removeJob(int index) {
            if (index >= 0 && index < jobs.size()) {
                jobs.removeAt(index);
                if (jobRemoved) jobRemoved(index);
            }
        }

        void removeAllJobs() {
            jobs.clear();
            if (allJobsRemoved) allJobsRemoved();
        }

        void moveJob(int fromIndex, int toIndex) {
            if (fromIndex < 0 || fromIndex >= jobs.size() || toIndex < 0) {
                return;
            }
            if (toIndex > jobs.size()) {
                toIndex = jobs.size();
            }
            ArtifactRenderJob job = jobs.takeAt(fromIndex);
            if (fromIndex < toIndex) {
                --toIndex;
            }
            toIndex = std::clamp<int>(toIndex, 0, static_cast<int>(jobs.size()));
            jobs.insert(toIndex, job);
            if (queueReordered) queueReordered(fromIndex, toIndex);
        }

        void startRendering(int index) {
            if (index >= 0 && index < jobs.size()) {
                jobs[index].status = ArtifactRenderJob::Status::Rendering;
                if (jobStatusChanged) jobStatusChanged(index, jobs[index].status);
            }
        }

        void pauseRendering(int index) {
            if (index >= 0 && index < jobs.size()) {
                jobs[index].status = ArtifactRenderJob::Status::Pending;
                if (jobStatusChanged) jobStatusChanged(index, jobs[index].status);
            }
        }

        void cancelRendering(int index) {
            if (index >= 0 && index < jobs.size()) {
                jobs[index].status = ArtifactRenderJob::Status::Canceled;
                if (jobStatusChanged) jobStatusChanged(index, jobs[index].status);
            }
        }

        void startAllJobs() {
            QSet<QString> reservedOutputs;
            for (int i = 0; i < jobs.size(); ++i) {
                if (jobs[i].status == ArtifactRenderJob::Status::Rendering) {
                    const QString key = outputPathReservationKey(jobs[i]);
                    if (!key.isEmpty()) reservedOutputs.insert(key);
                }
            }
            for (int i = 0; i < jobs.size(); ++i) {
                if (jobs[i].status == ArtifactRenderJob::Status::Pending) {
                    QString resolvedOutput;
                    QString versionError;
                    if (!resolveOutputPath(jobs[i],
                                           jobs[i].autoVersionOutput,
                                           reservedOutputs,
                                           &resolvedOutput,
                                           &versionError)) {
                        markJobFailed(i, QStringLiteral("Output path versioning failed: %1")
                                             .arg(versionError));
                        continue;
                    }
                    if (resolvedOutput != jobs[i].outputPath.trimmed()) {
                        jobs[i].outputPath = resolvedOutput;
                        if (jobUpdated) jobUpdated(i);
                    }
                    const QString outputKey = outputPathReservationKey(jobs[i]);
                    if (!outputKey.isEmpty()) reservedOutputs.insert(outputKey);
                    jobs[i].status = ArtifactRenderJob::Status::Rendering;
                    if (jobStatusChanged) jobStatusChanged(i, jobs[i].status);
                }
            }
        }

        void setJobStatus(int index, ArtifactRenderJob::Status status) {
            if (index < 0 || index >= jobs.size()) {
                return;
            }
            jobs[index].status = status;
            if (jobStatusChanged) {
                jobStatusChanged(index, jobs[index].status);
            }
        }

        void setJobProgress(int index, int progress) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].progress = std::clamp(progress, 0, 100);
            if (jobProgressChanged) jobProgressChanged(index, jobs[index].progress);
            if (jobUpdated) jobUpdated(index);
        }

        void setJobCompleted(int index) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].progress = 100;
            jobs[index].status = ArtifactRenderJob::Status::Completed;
            qInfo() << "[EncodeSession][Job] status=completed"
                    << "index=" << index
                    << "output=" << jobs[index].outputPath;
            if (jobProgressChanged) jobProgressChanged(index, jobs[index].progress);
            if (jobStatusChanged) jobStatusChanged(index, jobs[index].status);
            if (jobUpdated) jobUpdated(index);
        }

        void markJobFailed(int index, const QString& message) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].status = ArtifactRenderJob::Status::Failed;
            jobs[index].progress = 0;  // 失敗時に進捗率をリセット（再実行時に分かりやすくする）
            jobs[index].errorMessage = message;
            qWarning() << "[EncodeSession][Job] status=failed"
                       << "index=" << index
                       << "output=" << jobs[index].outputPath
                       << "format=" << jobs[index].outputFormat
                       << "codec=" << jobs[index].codec
                       << "encoderBackend=" << jobs[index].encoderBackend
                       << "reason=" << message;
            if (jobStatusChanged) jobStatusChanged(index, jobs[index].status);
            if (jobProgressChanged) jobProgressChanged(index, jobs[index].progress);  // 進捗更新も発火
            if (jobUpdated) jobUpdated(index);
        }

        void setJobOutputPath(int index, const QString& outputPath) {
            if (index < 0 || index >= jobs.size()) return;
            auto& job = jobs[index];
            const QString trimmed = outputPath.trimmed().left(32768);
            job.outputPath = trimmed.isEmpty() ? defaultOutputPathForJob(job) : trimmed;
            if (jobUpdated) jobUpdated(index);
        }

        bool jobFrameRangeAt(int index, int* startFrame, int* endFrame) const {
            if (index < 0 || index >= jobs.size()) {
                return false;
            }
            if (startFrame) *startFrame = jobs[index].startFrame;
            if (endFrame) *endFrame = jobs[index].endFrame;
            return true;
        }

        void setJobFrameRange(int index, int startFrame, int endFrame) {
            if (index < 0 || index >= jobs.size()) return;
            const int clampedStart = std::max(0, startFrame);
            const int clampedEnd = std::max(clampedStart, endFrame);
            jobs[index].startFrame = clampedStart;
            jobs[index].endFrame = clampedEnd;
            if (jobUpdated) jobUpdated(index);
        }

        bool jobOutputSettingsAt(
            int index,
            QString* outputFormat,
            QString* codec,
            QString* codecProfile,
            int* width,
            int* height,
            double* fps,
            int* bitrateKbps) const
        {
            if (index < 0 || index >= jobs.size()) {
                return false;
            }
            const auto& job = jobs[index];
            if (outputFormat) *outputFormat = job.outputFormat;
            if (codec) *codec = job.codec;
            if (codecProfile) *codecProfile = job.codecProfile;
            if (width) *width = job.resolutionWidth;
            if (height) *height = job.resolutionHeight;
            if (fps) *fps = job.frameRate;
            if (bitrateKbps) *bitrateKbps = job.bitrate;
            return true;
        }

        void setJobOutputSettings(
            int index,
            const QString& outputFormat,
            const QString& codec,
            const QString& codecProfile,
            int width,
            int height,
            double fps,
            int bitrateKbps)
        {
            if (index < 0 || index >= jobs.size()) return;
            auto& job = jobs[index];
            const QString fmt = outputFormat.trimmed().left(256);
            const QString cdc = codec.trimmed().left(256);
            ArtifactRenderJob normalizedJob;
            normalizedJob.outputFormat = fmt.isEmpty() ? QStringLiteral("MP4") : fmt;
            job.outputFormat = Artifact::deriveContainerFromJob(normalizedJob);
            job.codec = cdc.isEmpty() ? QStringLiteral("H.264") : cdc;
            const QString normalizedProfile = codecProfile.trimmed().left(256);
            job.codecProfile = normalizedProfile.isEmpty()
                ? (normalizeCodecName(job.codec) == QStringLiteral("prores") ? QStringLiteral("hq") : QString())
                : normalizedProfile;
            job.resolutionWidth = std::clamp(width, 16, 16384);
            job.resolutionHeight = std::clamp(height, 16, 16384);
            job.frameRate = std::isfinite(fps) ? std::clamp(fps, 1.0, 240.0) : 30.0;
            job.bitrate = std::clamp(bitrateKbps, 128, 200000);
            if (jobUpdated) jobUpdated(index);
        }

        bool jobIntegratedRenderEnabledAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return false;
            }
            return jobs[index].integratedRenderEnabled;
        }

        void setJobIntegratedRenderEnabled(int index, bool enabled) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].integratedRenderEnabled = enabled;
            if (jobUpdated) jobUpdated(index);
        }

        bool jobMultiChannelEnabledAt(int index) const {
            if (index < 0 || index >= jobs.size()) return false;
            return jobs[index].multiChannelExportEnabled;
        }

        void setJobMultiChannelEnabled(int index, bool enabled) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].multiChannelExportEnabled = enabled;
            if (!enabled) {
                jobs[index].deepExportEnabled = false;
            }
            if (enabled) {
                jobs[index].multiChannelExportChannels =
                    sanitizeMultiChannelExportChannelKeys(
                        jobs[index].multiChannelExportChannels);
            }
            if (jobUpdated) jobUpdated(index);
        }

        QStringList jobMultiChannelChannelsAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return defaultMultiChannelExportChannelKeys();
            }
            return sanitizeMultiChannelExportChannelKeys(
                jobs[index].multiChannelExportChannels);
        }

        void setJobMultiChannelChannels(int index, const QStringList& channels) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].multiChannelExportChannels =
                sanitizeMultiChannelExportChannelKeys(channels);
            if (jobUpdated) jobUpdated(index);
        }

        bool jobDeepExportEnabledAt(int index) const {
            if (index < 0 || index >= jobs.size()) return false;
            return jobs[index].deepExportEnabled;
        }

        void setJobDeepExportEnabled(int index, bool enabled) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].deepExportEnabled = enabled;
            if (enabled) {
                jobs[index].multiChannelExportEnabled = true;
                jobs[index].multiChannelExportChannels =
                    sanitizeMultiChannelExportChannelKeys(
                        jobs[index].multiChannelExportChannels);
            }
            if (jobUpdated) jobUpdated(index);
        }

        int jobFramePaddingAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 4;
            return jobs[index].framePadding;
        }

        void setJobFramePadding(int index, int padding) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].framePadding = std::clamp(padding, 1, 10);
            if (jobUpdated) jobUpdated(index);
        }

        long long jobStartTimeCodeFrameAt(int index) const {
            if (index < 0 || index >= jobs.size()) return -1;
            return jobs[index].startTimeCodeFrame;
        }

        bool jobDropFrameAt(int index) const {
            if (index < 0 || index >= jobs.size()) return false;
            return jobs[index].dropFrame;
        }

        void setJobTimeCode(int index, long long startTimeCodeFrame, bool dropFrame) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].startTimeCodeFrame = startTimeCodeFrame < 0 ? -1 : startTimeCodeFrame;
            jobs[index].dropFrame = dropFrame;
            if (jobUpdated) jobUpdated(index);
        }

        int jobBitDepthAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 8;
            return jobs[index].bitDepth;
        }

        void setJobBitDepth(int index, int bitDepth) {
            if (index < 0 || index >= jobs.size()) return;
            // Only depths exposed by the output dialog are accepted.
            const int clamped = bitDepth == 10 || bitDepth == 12 ||
                bitDepth == 16 || bitDepth == 32 ? bitDepth : 8;
            jobs[index].bitDepth = clamped;
            if (jobUpdated) jobUpdated(index);
        }

        QString jobExrCompressionAt(int index) const {
            if (index < 0 || index >= jobs.size()) return QStringLiteral("zip");
            return jobs[index].exrCompression;
        }

        void setJobExrCompression(int index, const QString& compression) {
            if (index < 0 || index >= jobs.size()) return;
            // Only the methods the EXR writer accepts; anything else falls back to zip.
            static const QStringList kSupported = {
                QStringLiteral("none"), QStringLiteral("zip"), QStringLiteral("zips"),
                QStringLiteral("piz"), QStringLiteral("pxr24")};
            const QString normalized = compression.trimmed().toLower();
            jobs[index].exrCompression =
                kSupported.contains(normalized) ? normalized : QStringLiteral("zip");
            if (jobUpdated) jobUpdated(index);
        }

        ArtifactRenderJob::RateControlMode jobRateControlModeAt(int index) const {
            if (index < 0 || index >= jobs.size()) return ArtifactRenderJob::RateControlMode::Crf;
            return jobs[index].rateControlMode;
        }

        void setJobRateControlMode(int index, ArtifactRenderJob::RateControlMode mode) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].rateControlMode = mode == ArtifactRenderJob::RateControlMode::Bitrate
                ? ArtifactRenderJob::RateControlMode::Bitrate
                : ArtifactRenderJob::RateControlMode::Crf;
            if (jobUpdated) jobUpdated(index);
        }

        int jobCrfAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 18;
            return jobs[index].crf;
        }

        void setJobCrf(int index, int crf) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].crf = std::clamp(crf, 0, 51);
            if (jobUpdated) jobUpdated(index);
        }

        QString jobAlphaStateAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return QStringLiteral("auto");
            }
            return Artifact::alphaStateName(jobs[index].alphaState);
        }

        void setJobAlphaState(int index, const QString& state) {
            if (index < 0 || index >= jobs.size()) return;
            bool known = false;
            const auto parsed = Artifact::alphaStateFromName(state, &known);
            jobs[index].alphaState = known ? parsed : ArtifactRenderJob::AlphaState::Auto;
            if (jobUpdated) jobUpdated(index);
        }

        QString jobAudioSourcePathAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return {};
            }
            return jobs[index].audioSourcePath;
        }

        void setJobAudioSourcePath(int index, const QString& path) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].audioSourcePath = path.trimmed().left(32768);
            if (jobUpdated) jobUpdated(index);
        }

        QString jobAudioCodecAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return QStringLiteral("aac");
            }
            return jobs[index].audioCodec;
        }

        void setJobAudioCodec(int index, const QString& codec) {
            if (index < 0 || index >= jobs.size()) return;
            const QString normalized = codec.trimmed().left(256);
            jobs[index].audioCodec = normalized.isEmpty() ? QStringLiteral("aac") : normalized;
            if (jobUpdated) jobUpdated(index);
        }

        int jobAudioBitrateKbpsAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return 128;
            }
            return jobs[index].audioBitrateKbps;
        }

        void setJobAudioBitrateKbps(int index, int bitrateKbps) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].audioBitrateKbps = std::clamp(bitrateKbps, 32, 1024);
            if (jobUpdated) jobUpdated(index);
        }

        QString jobAudioChannelModeAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return QStringLiteral("stereo");
            }
            return jobs[index].audioChannelMode;
        }

        void setJobAudioChannelMode(int index, const QString& mode) {
            if (index < 0 || index >= jobs.size()) return;
            const QString normalized = mode.trimmed().toLower();
            jobs[index].audioChannelMode =
                normalized == QStringLiteral("mono") || normalized == QStringLiteral("5.1")
                    || normalized == QStringLiteral("7.1")
                    || normalized == QStringLiteral("7.1.4")
                    || normalized == QStringLiteral("source")
                ? normalized
                : QStringLiteral("stereo");
            if (jobUpdated) jobUpdated(index);
        }

        int jobAudioSampleRateAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return 48000;
            }
            return jobs[index].audioSampleRate;
        }

        void setJobAudioSampleRate(int index, int sampleRate) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].audioSampleRate =
                sampleRate == 0 || sampleRate == 48000 || sampleRate == 96000
                ? sampleRate
                : 48000;
            if (jobUpdated) jobUpdated(index);
        }

        void updateJob(int index, const ArtifactRenderJob& job) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index] = job;
            jobs[index].outputFormat = jobs[index].outputFormat.trimmed().left(256).isEmpty()
                ? QStringLiteral("MP4") : jobs[index].outputFormat.trimmed().left(256);
            jobs[index].jobName = jobs[index].jobName.trimmed().left(256);
            jobs[index].audioSourcePath = jobs[index].audioSourcePath.trimmed().left(32768);
            jobs[index].outputPath = jobs[index].outputPath.trimmed().left(32768);
            jobs[index].codec = jobs[index].codec.trimmed().left(256).isEmpty()
                ? QStringLiteral("H.264") : jobs[index].codec.trimmed().left(256);
            jobs[index].codecProfile = jobs[index].codecProfile.trimmed().left(256);
            jobs[index].audioCodec = jobs[index].audioCodec.trimmed().left(256).isEmpty()
                ? QStringLiteral("aac") : jobs[index].audioCodec.trimmed().left(256);
            const QString audioMode = jobs[index].audioChannelMode.trimmed().toLower();
            jobs[index].audioChannelMode =
                audioMode == QStringLiteral("mono") || audioMode == QStringLiteral("5.1") ||
                        audioMode == QStringLiteral("7.1") || audioMode == QStringLiteral("7.1.4") ||
                        audioMode == QStringLiteral("source")
                    ? audioMode : QStringLiteral("stereo");
            jobs[index].resolutionWidth = std::clamp(jobs[index].resolutionWidth, 16, 16384);
            jobs[index].resolutionHeight = std::clamp(jobs[index].resolutionHeight, 16, 16384);
            jobs[index].frameRate = std::isfinite(jobs[index].frameRate)
                ? std::clamp(jobs[index].frameRate, 1.0, 240.0) : 30.0;
            jobs[index].bitrate = std::clamp(jobs[index].bitrate, 128, 200000);
            jobs[index].audioBitrateKbps = std::clamp(jobs[index].audioBitrateKbps, 32, 1024);
            jobs[index].audioSampleRate =
                jobs[index].audioSampleRate == 0 || jobs[index].audioSampleRate == 48000 ||
                        jobs[index].audioSampleRate == 96000
                    ? jobs[index].audioSampleRate : 48000;
            jobs[index].startFrame = std::max(0, jobs[index].startFrame);
            jobs[index].endFrame = std::max(jobs[index].startFrame, jobs[index].endFrame);
            jobs[index].overlayOffsetX = std::isfinite(jobs[index].overlayOffsetX)
                ? std::clamp(jobs[index].overlayOffsetX, -100000.0f, 100000.0f) : 0.0f;
            jobs[index].overlayOffsetY = std::isfinite(jobs[index].overlayOffsetY)
                ? std::clamp(jobs[index].overlayOffsetY, -100000.0f, 100000.0f) : 0.0f;
            jobs[index].overlayScale = std::isfinite(jobs[index].overlayScale)
                ? std::clamp(jobs[index].overlayScale, 0.05f, 8.0f) : 1.0f;
            jobs[index].overlayRotationDeg = std::isfinite(jobs[index].overlayRotationDeg)
                ? std::clamp(jobs[index].overlayRotationDeg, -360000.0f, 360000.0f) : 0.0f;
            if (jobs[index].outputPath.trimmed().isEmpty()) {
                jobs[index].outputPath = defaultOutputPathForJob(jobs[index]);
            }
            if (jobUpdated) jobUpdated(index);
        }

        void pauseAllJobs() {
            for (int i = 0; i < jobs.size(); ++i) {
                if (jobs[i].status == ArtifactRenderJob::Status::Rendering) {
                    jobs[i].status = ArtifactRenderJob::Status::Pending;
                    if (jobStatusChanged) jobStatusChanged(i, jobs[i].status);
                }
            }
        }

        void cancelAllJobs() {
            for (int i = 0; i < jobs.size(); ++i) {
                if (jobs[i].status == ArtifactRenderJob::Status::Rendering ||
                    jobs[i].status == ArtifactRenderJob::Status::Pending) {
                    jobs[i].status = ArtifactRenderJob::Status::Canceled;
                    if (jobStatusChanged) jobStatusChanged(i, jobs[i].status);
                }
            }
        }

        ArtifactRenderJob getJob(int index) const {
            return index >= 0 && index < jobs.size() ? jobs[index] : ArtifactRenderJob();
        }

        QString jobCompositionNameAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return {};
            }
            return jobs[index].compositionName;
        }

        QString jobNameAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return {};
            }
            const auto& job = jobs[index];
            return job.jobName.isEmpty() ? job.compositionName : job.jobName;
        }

        void setJobName(int index, const QString& name) {
            if (index < 0 || index >= jobs.size()) {
                return;
            }
            jobs[index].jobName = name.trimmed().left(256);
            if (jobUpdated) jobUpdated(index);
        }

        int jobPriorityAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 0;
            return jobs[index].priority;
        }

        void setJobPriority(int index, int priority) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].priority = std::clamp(priority, -1000, 1000);
            if (jobUpdated) jobUpdated(index);
        }

        int jobTimeoutMsAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 0;
            return jobs[index].jobTimeoutMs;
        }

        void setJobTimeoutMs(int index, int timeoutMs) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].jobTimeoutMs = std::clamp(timeoutMs, 0, 7 * 24 * 60 * 60 * 1000);
            if (jobUpdated) jobUpdated(index);
        }

        int jobFrameTimeoutMsAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 0;
            return jobs[index].frameTimeoutMs;
        }

        void setJobFrameTimeoutMs(int index, int timeoutMs) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].frameTimeoutMs = std::clamp(timeoutMs, 0, 24 * 60 * 60 * 1000);
            if (jobUpdated) jobUpdated(index);
        }

        QStringList jobDependenciesAt(int index) const {
            if (index < 0 || index >= jobs.size()) return {};
            return jobs[index].dependsOn;
        }

        QString jobWorkerPoolAt(int index) const {
            if (index < 0 || index >= jobs.size()) return {};
            return jobs[index].workerPool;
        }

        void setJobWorkerPool(int index, const QString& pool) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].workerPool = pool.trimmed().left(128);
            if (jobUpdated) jobUpdated(index);
        }

        QJsonObject jobWorkerRequirementsAt(int index) const {
            if (index < 0 || index >= jobs.size()) return {};
            return jobs[index].workerRequirements;
        }

        void setJobWorkerRequirements(int index, const QJsonObject& requirements) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].workerRequirements = requirements;
            if (jobUpdated) jobUpdated(index);
        }

        void setJobDependencies(int index, const QStringList& dependencies) {
            if (index < 0 || index >= jobs.size()) return;
            QStringList normalized;
            const QString currentName = jobs[index].jobName;
            const auto reaches = [this](const QString& from, const QString& target,
                                        const auto& self, QStringList visiting) -> bool {
                if (from == target) return true;
                if (visiting.contains(from)) return false;
                visiting.append(from);
                for (const auto& candidate : jobs) {
                    if (candidate.jobName == from) {
                        for (const auto& dependency : candidate.dependsOn) {
                            if (self(dependency, target, self, visiting)) return true;
                        }
                    }
                }
                return false;
            };
            for (const auto& dependency : dependencies) {
                const QString name = dependency.trimmed().left(256);
                if (!name.isEmpty() && name != jobs[index].jobName
                    && !normalized.contains(name, Qt::CaseSensitive)) {
                    if (normalized.size() >= 64) break;
                    if (reaches(name, currentName, reaches, QStringList{})) continue;
                    normalized.append(name);
                }
            }
            jobs[index].dependsOn = normalized;
            if (jobUpdated) jobUpdated(index);
        }

        QString jobStatusAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return QStringLiteral("Pending");
            }
            switch (jobs[index].status) {
            case ArtifactRenderJob::Status::Pending: return QStringLiteral("Pending");
            case ArtifactRenderJob::Status::Rendering: return QStringLiteral("Rendering");
            case ArtifactRenderJob::Status::Completed: return QStringLiteral("Completed");
            case ArtifactRenderJob::Status::Failed: return QStringLiteral("Failed");
            case ArtifactRenderJob::Status::Canceled: return QStringLiteral("Canceled");
            default: return QStringLiteral("Pending");
            }
        }

        QString jobOutputPathAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return {};
            }
            return jobs[index].outputPath;
        }

        int jobProgressAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return 0;
            }
            return jobs[index].progress;
        }

        QString jobErrorMessageAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return {};
            }
            return jobs[index].errorMessage;
        }

        bool jobOverlayTransformAt(int index, float* offsetX, float* offsetY, float* scale, float* rotationDeg) const {
            if (index < 0 || index >= jobs.size()) {
                return false;
            }
            const auto& job = jobs[index];
            if (offsetX) *offsetX = job.overlayOffsetX;
            if (offsetY) *offsetY = job.overlayOffsetY;
            if (scale) *scale = job.overlayScale;
            if (rotationDeg) *rotationDeg = job.overlayRotationDeg;
            return true;
        }

        void setJobOverlayTransform(int index, float offsetX, float offsetY, float scale, float rotationDeg) {
            if (index < 0 || index >= jobs.size()) {
                return;
            }
            auto& job = jobs[index];
            job.overlayOffsetX = std::isfinite(offsetX)
                ? std::clamp(offsetX, -100000.0f, 100000.0f) : 0.0f;
            job.overlayOffsetY = std::isfinite(offsetY)
                ? std::clamp(offsetY, -100000.0f, 100000.0f) : 0.0f;
            job.overlayScale = std::isfinite(scale)
                ? std::clamp(scale, 0.05f, 8.0f) : 1.0f;
            job.overlayRotationDeg = std::isfinite(rotationDeg)
                ? std::clamp(rotationDeg, -360000.0f, 360000.0f) : 0.0f;
            if (jobUpdated) jobUpdated(index);
        }

        bool resetJobForRerun(int index) {
            if (index < 0 || index >= jobs.size()) {
                return false;
            }
            auto& job = jobs[index];
            const bool wasRenderable = (job.status == ArtifactRenderJob::Status::Completed
                || job.status == ArtifactRenderJob::Status::Failed
                || job.status == ArtifactRenderJob::Status::Canceled);
            
            // Keep the requested path here. The shared resolver applies the
            // job's overwrite/version policy when the rerun actually starts.
            job.status = ArtifactRenderJob::Status::Pending;
            job.progress = 0;
            job.errorMessage.clear();
            if (jobStatusChanged) jobStatusChanged(index, job.status);
            if (jobProgressChanged) jobProgressChanged(index, job.progress);
            if (jobUpdated) jobUpdated(index);
            return wasRenderable;
        }

        int resetCompletedAndFailedJobsForRerun() {
            int changed = 0;
            for (int i = 0; i < jobs.size(); ++i) {
                const auto status = jobs[i].status;
                if (status == ArtifactRenderJob::Status::Completed
                    || status == ArtifactRenderJob::Status::Failed) {
                    resetJobForRerun(i);
                    ++changed;
                }
            }
            return changed;
        }

        int countJobsForComposition(const ArtifactCore::CompositionID& compositionId) const {
            int count = 0;
            for (const auto& job : jobs) {
                if (job.compositionId == compositionId) {
                    ++count;
                }
            }
            return count;
        }

        bool hasJobForComposition(const ArtifactCore::CompositionID& compositionId) const {
            return countJobsForComposition(compositionId) > 0;
        }

        ArtifactCore::CompositionID jobCompositionIdAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return ArtifactCore::CompositionID::Nil();
            }
            return jobs[index].compositionId;
        }

        void removeJobsForComposition(const ArtifactCore::CompositionID& compositionId) {
            for (int i = jobs.size() - 1; i >= 0; --i) {
                if (jobs[i].compositionId == compositionId) {
                    jobs.removeAt(i);
                    if (jobRemoved) {
                        jobRemoved(i);
                    }
                }
            }
            if (jobs.isEmpty() && allJobsRemoved) {
                allJobsRemoved();
            }
        }

        int jobCount() const {
            return jobs.size();
        }

        int getTotalProgress() const {
            if (jobs.isEmpty()) return 0;

            int totalProgress = 0;
            int activeJobs = 0;

            for (const ArtifactRenderJob& job : jobs) {
                if (job.status == ArtifactRenderJob::Status::Rendering || job.status == ArtifactRenderJob::Status::Completed) {
                    totalProgress += job.progress;
                    activeJobs++;
                }
            }

            return activeJobs > 0 ? totalProgress / activeJobs : 0;
        }

        // シグナル
        std::function<void(int)> jobAdded;
        std::function<void(int)> jobRemoved;
        std::function<void(int)> jobUpdated;
        std::function<void(int, ArtifactRenderJob::Status)> jobStatusChanged;
        std::function<void(int, int)> jobStatusChangedForUi;
        std::function<void(int, int)> jobProgressChanged;
        std::function<void()> allJobsCompleted;
        std::function<void()> allJobsRemoved;
        std::function<void(int, int)> queueReordered;

    private:
        QList<ArtifactRenderJob> jobs;
    };

    namespace {
        constexpr qsizetype kMaxCompletedHistoryEntries = 64;
        constexpr qsizetype kMaxCompletedHistoryJobJsonBytes = 262144;
        constexpr qsizetype kMaxCompletedHistoryRecordJsonBytes = 589824;

        QJsonObject renderQueueJobToJson(const ArtifactRenderJob& job) {
            const auto idsToJson = [](const QList<ArtifactCore::LayerID>& ids) {
                QJsonArray result;
                for (const auto& id : ids) result.append(id.toString());
                return result;
            };
            const auto filterToInt = [](ArtifactRenderJob::LayerFilterMode mode) {
                return static_cast<int>(mode);
            };

            QJsonObject obj;
            obj["compositionId"] = job.compositionId.toString();
            obj["compositionName"] = job.compositionName;
            obj["jobName"] = job.jobName;
            obj["priority"] = job.priority;
            obj["jobTimeoutMs"] = job.jobTimeoutMs;
            obj["frameTimeoutMs"] = job.frameTimeoutMs;
            obj["dependsOn"] = QJsonArray::fromStringList(job.dependsOn);
            obj["workerPool"] = job.workerPool;
            obj["workerRequirements"] = job.workerRequirements;
            obj["status"] = static_cast<int>(job.status);
            obj["progress"] = job.progress;
            obj["errorMessage"] = job.errorMessage;
            obj["outputPath"] = job.outputPath;
            obj["outputFormat"] = job.outputFormat;
            obj["codec"] = job.codec;
            obj["codecProfile"] = job.codecProfile;
            obj["encoderBackend"] = job.encoderBackend;
            obj["renderBackend"] = job.renderBackend;
            obj["integratedRenderEnabled"] = job.integratedRenderEnabled;
            obj["multiChannelExportEnabled"] = job.multiChannelExportEnabled;
            obj["deepExportEnabled"] = job.deepExportEnabled;
            obj["autoVersionOutput"] = job.autoVersionOutput;
            obj["multiChannelExportChannels"] = QJsonArray::fromStringList(
                sanitizeMultiChannelExportChannelKeys(job.multiChannelExportChannels));
            obj["framePadding"] = job.framePadding;
            obj["audioSourcePath"] = job.audioSourcePath;
            obj["audioCodec"] = job.audioCodec;
            obj["audioBitrateKbps"] = job.audioBitrateKbps;
            obj["audioChannelMode"] = job.audioChannelMode;
            obj["audioSampleRate"] = job.audioSampleRate;
            obj["resolutionWidth"] = job.resolutionWidth;
            obj["resolutionHeight"] = job.resolutionHeight;
            obj["frameRate"] = job.frameRate;
            obj["startTimeCodeFrame"] = static_cast<qint64>(job.startTimeCodeFrame);
            obj["dropFrame"] = job.dropFrame;
            obj["bitDepth"] = job.bitDepth;
            obj["exrCompression"] = job.exrCompression;
            obj["alphaState"] = Artifact::alphaStateName(job.alphaState);
            obj["bitrate"] = job.bitrate;
            obj["rateControlMode"] = job.rateControlMode == ArtifactRenderJob::RateControlMode::Bitrate
                ? QStringLiteral("bitrate") : QStringLiteral("crf");
            obj["crf"] = job.crf;
            obj["startFrame"] = job.startFrame;
            obj["endFrame"] = job.endFrame;
            obj["frameRangeMode"] = static_cast<int>(job.frameRangeMode);

            QJsonArray selectedRanges;
            for (const auto& range : job.selectedFrameRanges) {
                QJsonObject rangeObject;
                rangeObject["start"] = range.first;
                rangeObject["end"] = range.second;
                selectedRanges.append(rangeObject);
            }
            obj["selectedFrameRanges"] = selectedRanges;
            obj["regionMode"] = static_cast<int>(job.regionMode);
            obj["cropX"] = job.cropX;
            obj["cropY"] = job.cropY;
            obj["cropW"] = job.cropW;
            obj["cropH"] = job.cropH;
            obj["layerFilterMode"] = filterToInt(job.layerFilterMode);
            obj["layerWhitelist"] = idsToJson(job.layerWhitelist);
            obj["layerBlacklist"] = idsToJson(job.layerBlacklist);
            obj["excludeGuideLayers"] = job.excludeGuideLayers;
            obj["excludeAdjustmentLayers"] = job.excludeAdjustmentLayers;
            obj["splitPasses"] = job.splitPasses;
            obj["resolutionPreset"] = static_cast<int>(job.resolutionPreset);

            QJsonArray passArray;
            for (const auto& pass : job.renderPasses) {
                QJsonObject passObject;
                passObject["name"] = pass.name;
                passObject["layerFilter"] = filterToInt(pass.layerFilter);
                passObject["layerIds"] = idsToJson(pass.layerIds);
                passObject["enabled"] = pass.enabled;
                passObject["overrideChannels"] = pass.overrideChannels;
                passObject["channels"] = QJsonArray::fromStringList(pass.channels);
                passObject["overrideDeepExport"] = pass.overrideDeepExport;
                passObject["deepExport"] = pass.deepExport;
                passArray.append(passObject);
            }
            obj["renderPasses"] = passArray;
            obj["overlayOffsetX"] = static_cast<double>(job.overlayOffsetX);
            obj["overlayOffsetY"] = static_cast<double>(job.overlayOffsetY);
            obj["overlayScale"] = static_cast<double>(job.overlayScale);
            obj["overlayRotationDeg"] = static_cast<double>(job.overlayRotationDeg);
            return obj;
        }

        ArtifactRenderJob renderQueueJobFromJson(const QJsonObject& obj) {
            const auto intToFrameRange = [](int value) {
                return value >= 0 && value <= static_cast<int>(ArtifactRenderJob::FrameRangeMode::SingleFrame)
                    ? static_cast<ArtifactRenderJob::FrameRangeMode>(value)
                    : ArtifactRenderJob::FrameRangeMode::Composition;
            };
            const auto intToRegion = [](int value) {
                return value >= 0 && value <= static_cast<int>(ArtifactRenderJob::RegionMode::CustomCrop)
                    ? static_cast<ArtifactRenderJob::RegionMode>(value)
                    : ArtifactRenderJob::RegionMode::Full;
            };
            const auto intToFilter = [](int value) {
                return value >= 0 && value <= static_cast<int>(ArtifactRenderJob::LayerFilterMode::Custom)
                    ? static_cast<ArtifactRenderJob::LayerFilterMode>(value)
                    : ArtifactRenderJob::LayerFilterMode::All;
            };
            const auto intToResolution = [](int value) {
                return value >= 0 && value <= static_cast<int>(ArtifactRenderJob::ResolutionPreset::Quarter)
                    ? static_cast<ArtifactRenderJob::ResolutionPreset>(value)
                    : ArtifactRenderJob::ResolutionPreset::Composition;
            };
            const auto jsonToIds = [](const QJsonArray& values) {
                QList<ArtifactCore::LayerID> result;
                constexpr qsizetype kMaxLayerIds = 10000;
                for (const auto& value : values) {
                    if (result.size() >= kMaxLayerIds) break;
                    if (!value.isString()) continue;
                    const QString id = value.toString().trimmed();
                    if (!id.isEmpty() && id.size() <= 1024) {
                        result.append(ArtifactCore::LayerID(id));
                    }
                }
                return result;
            };

            ArtifactRenderJob job;
            job.compositionId = ArtifactCore::CompositionID(obj["compositionId"].toString());
            job.compositionName = obj["compositionName"].toString().trimmed();
            job.jobName = obj["jobName"].toString().trimmed();
            job.priority = std::clamp(obj["priority"].toInt(0), -1000, 1000);
            job.jobTimeoutMs = std::clamp(obj["jobTimeoutMs"].toInt(0), 0, 7 * 24 * 60 * 60 * 1000);
            job.frameTimeoutMs = std::clamp(obj["frameTimeoutMs"].toInt(0), 0, 24 * 60 * 60 * 1000);
            for (const auto& dependency : obj["dependsOn"].toArray()) {
                if (job.dependsOn.size() >= 64) break;
                const QString name = dependency.toString().trimmed();
                if (!name.isEmpty() && name != job.jobName) {
                    job.dependsOn.append(name.left(256));
                }
            }
            job.workerPool = obj["workerPool"].toString().trimmed().left(128);
            job.workerRequirements = obj["workerRequirements"].toObject();
            const int savedStatus = obj["status"].toInt(static_cast<int>(ArtifactRenderJob::Status::Pending));
            if (savedStatus == static_cast<int>(ArtifactRenderJob::Status::Completed)
                || savedStatus == static_cast<int>(ArtifactRenderJob::Status::Failed)
                || savedStatus == static_cast<int>(ArtifactRenderJob::Status::Canceled)) {
                job.status = static_cast<ArtifactRenderJob::Status>(savedStatus);
            }
            job.progress = std::clamp(obj["progress"].toInt(0), 0, 100);
            job.errorMessage = obj["errorMessage"].toString().left(4096);
            job.outputPath = obj["outputPath"].toString().trimmed();
            job.outputFormat = obj["outputFormat"].toString().trimmed();
            job.codec = obj["codec"].toString().trimmed();
            job.codecProfile = obj["codecProfile"].toString().trimmed();
            job.encoderBackend = obj["encoderBackend"].toString("auto").trimmed();
            const QString savedRenderBackend = obj["renderBackend"].toString("auto");
            job.renderBackend = savedRenderBackend.trimmed().compare(
                QStringLiteral("external-cycles"), Qt::CaseInsensitive) == 0
                ? QStringLiteral("external-cycles")
                : normalizeRenderBackend(savedRenderBackend);
            job.integratedRenderEnabled = obj["integratedRenderEnabled"].toBool(false);
            job.multiChannelExportEnabled = obj["multiChannelExportEnabled"].toBool(false);
            job.deepExportEnabled = obj["deepExportEnabled"].toBool(false);
            job.autoVersionOutput = obj["autoVersionOutput"].toBool(true);
            if (job.deepExportEnabled) job.multiChannelExportEnabled = true;
            qsizetype channelCount = 0;
            for (const auto& value : obj["multiChannelExportChannels"].toArray()) {
                if (channelCount++ >= 128) break;
                job.multiChannelExportChannels.push_back(value.toString());
            }
            if (job.multiChannelExportEnabled) {
                job.multiChannelExportChannels = sanitizeMultiChannelExportChannelKeys(
                    job.multiChannelExportChannels);
            }
            job.framePadding = obj["framePadding"].toInt(4);
            job.audioSourcePath = obj["audioSourcePath"].toString().trimmed();
            job.audioCodec = obj["audioCodec"].toString("aac").trimmed();
            job.audioBitrateKbps = std::clamp(obj["audioBitrateKbps"].toInt(128), 0, 1000000);
            job.audioChannelMode = obj["audioChannelMode"].toString("stereo").trimmed();
            job.audioSampleRate = obj["audioSampleRate"].toInt(48000);
            if (job.audioChannelMode != QStringLiteral("source")
                && job.audioChannelMode != QStringLiteral("mono")
                && job.audioChannelMode != QStringLiteral("stereo")
                && job.audioChannelMode != QStringLiteral("5.1")
                && job.audioChannelMode != QStringLiteral("7.1")) {
                job.audioChannelMode = QStringLiteral("stereo");
            }
            if (job.audioSampleRate != 0 && job.audioSampleRate != 48000
                && job.audioSampleRate != 96000) {
                job.audioSampleRate = 48000;
            }
            job.resolutionWidth = std::clamp(obj["resolutionWidth"].toInt(1920), 1, 16384);
            job.resolutionHeight = std::clamp(obj["resolutionHeight"].toInt(1080), 1, 16384);
            const double frameRate = obj["frameRate"].toDouble(30.0);
            job.frameRate = std::isfinite(frameRate) ? std::clamp(frameRate, 0.001, 240.0) : 30.0;
            job.startTimeCodeFrame = obj.contains("startTimeCodeFrame")
                ? static_cast<long long>(obj["startTimeCodeFrame"].toVariant().toLongLong())
                : -1;
            job.dropFrame = obj["dropFrame"].toBool(false);
            job.bitDepth = obj["bitDepth"].toInt(8);
            job.exrCompression = obj["exrCompression"].toString(QStringLiteral("zip"));
            bool alphaStateKnown = false;
            job.alphaState = Artifact::alphaStateFromName(
                obj["alphaState"].toString(QStringLiteral("auto")), &alphaStateKnown);
            if (!alphaStateKnown) job.alphaState = ArtifactRenderJob::AlphaState::Auto;
            job.bitrate = std::clamp(obj["bitrate"].toInt(8000), 0, 1000000);
            job.rateControlMode =
                obj["rateControlMode"].toString(QStringLiteral("crf")).compare(
                    QStringLiteral("bitrate"), Qt::CaseInsensitive) == 0
                    ? ArtifactRenderJob::RateControlMode::Bitrate
                    : ArtifactRenderJob::RateControlMode::Crf;
            job.crf = std::clamp(obj["crf"].toInt(18), 0, 51);
            job.startFrame = std::max(0, obj["startFrame"].toInt(0));
            job.endFrame = std::max(job.startFrame, obj["endFrame"].toInt(100));
            job.frameRangeMode = intToFrameRange(obj["frameRangeMode"].toInt(0));
            qsizetype rangeCount = 0;
            for (const auto& rangeValue : obj["selectedFrameRanges"].toArray()) {
                if (rangeCount++ >= 10000) break;
                if (!rangeValue.isObject()) continue;
                const auto rangeObject = rangeValue.toObject();
                const int start = rangeObject["start"].toInt(-1);
                const int end = rangeObject["end"].toInt(-1);
                if (start >= 0 && end > start) job.selectedFrameRanges.append(qMakePair(start, end));
            }
            job.regionMode = intToRegion(obj["regionMode"].toInt(0));
            job.cropX = obj["cropX"].toInt(0);
            job.cropY = obj["cropY"].toInt(0);
            job.cropW = std::max(0, obj["cropW"].toInt(0));
            job.cropH = std::max(0, obj["cropH"].toInt(0));
            job.layerFilterMode = intToFilter(obj["layerFilterMode"].toInt(0));
            job.layerWhitelist = jsonToIds(obj["layerWhitelist"].toArray());
            job.layerBlacklist = jsonToIds(obj["layerBlacklist"].toArray());
            job.excludeGuideLayers = obj["excludeGuideLayers"].toBool(false);
            job.excludeAdjustmentLayers = obj["excludeAdjustmentLayers"].toBool(false);
            job.splitPasses = obj["splitPasses"].toBool(false);
            job.resolutionPreset = intToResolution(obj["resolutionPreset"].toInt(1));
            qsizetype passCount = 0;
            for (const auto& passValue : obj["renderPasses"].toArray()) {
                if (passCount++ >= 256) break;
                if (!passValue.isObject()) continue;
                const auto passObject = passValue.toObject();
                ArtifactRenderJob::RenderPassConfig pass;
                pass.name = passObject["name"].toString();
                pass.layerFilter = intToFilter(passObject["layerFilter"].toInt(0));
                pass.layerIds = jsonToIds(passObject["layerIds"].toArray());
                pass.enabled = passObject["enabled"].toBool(true);
                pass.overrideChannels = passObject["overrideChannels"].toBool(false);
                qsizetype passChannelCount = 0;
                for (const auto& channelValue : passObject["channels"].toArray()) {
                    if (passChannelCount++ >= 128) break;
                    pass.channels.append(channelValue.toString());
                }
                pass.overrideDeepExport = passObject["overrideDeepExport"].toBool(false);
                pass.deepExport = passObject["deepExport"].toBool(false);
                job.renderPasses.append(pass);
            }
            const double overlayOffsetX = obj["overlayOffsetX"].toDouble(0.0);
            const double overlayOffsetY = obj["overlayOffsetY"].toDouble(0.0);
            const double overlayScale = obj["overlayScale"].toDouble(1.0);
            const double overlayRotation = obj["overlayRotationDeg"].toDouble(0.0);
            job.overlayOffsetX = std::isfinite(overlayOffsetX)
                ? std::clamp(static_cast<float>(overlayOffsetX), -100000.0f, 100000.0f) : 0.0f;
            job.overlayOffsetY = std::isfinite(overlayOffsetY)
                ? std::clamp(static_cast<float>(overlayOffsetY), -100000.0f, 100000.0f) : 0.0f;
            job.overlayScale = std::isfinite(overlayScale)
                ? std::clamp(static_cast<float>(overlayScale), 0.001f, 1000.0f) : 1.0f;
            job.overlayRotationDeg = std::isfinite(overlayRotation)
                ? std::clamp(static_cast<float>(overlayRotation), -360000.0f, 360000.0f) : 0.0f;
            return job;
        }

        bool isValidCompletedHistoryJobJson(const QJsonObject& jobJson) {
            return jobJson.value(QStringLiteral("compositionId")).isString()
                && jobJson.value(QStringLiteral("outputPath")).isString()
                && jobJson.value(QStringLiteral("outputFormat")).isString()
                && jobJson.value(QStringLiteral("codec")).isString();
        }
    }

    class ArtifactRenderQueueService::Impl {
    public:
        Impl() {
            // ArtifactCoreのレンダリングキューマネージャにコールバックを登録
            // （FFmpegEncoder disabled: エンコーダへの供給は processFramesForJob
            //  の消費者ループが担うため、このコールバックは空が正。旧 frameBuffer
            //  直列化バッファは参照ゼロのため撤去。instance 寿命に縛らない
            //  captureless lambda で登録）
            auto& coreQueueManager = ArtifactCore::RendererQueueManager::instance();
            coreQueueManager.setRenderFrameFunc(
                [](const ArtifactCore::Id&, int, const QString&) {
                });

            queueManager.jobAdded = [this](int index) {
                handleJobAdded(index);
            };

            queueManager.jobRemoved = [this](int index) {
                handleJobRemoved(index);
            };

            queueManager.jobUpdated = [this](int index) {
                handleJobUpdated(index);
            };

            queueManager.jobStatusChanged = [this](int index, ArtifactRenderJob::Status status) {
                handleJobStatusChanged(index, status);
            };

            queueManager.jobProgressChanged = [this](int index, int progress) {
                handleJobProgressChanged(index, progress);
            };

            queueManager.allJobsRemoved = [this]() {
                publishServiceEvent(RenderQueueServiceChangedEvent{
                    RenderQueueServiceChangeKind::AllJobsRemoved});
                if (allJobsRemoved) {
                    allJobsRemoved();
                }
            };

            queueManager.queueReordered = [this](int fromIndex, int toIndex) {
                publishServiceEvent(RenderQueueServiceChangedEvent{
                    RenderQueueServiceChangeKind::QueueReordered, fromIndex,
                    0, toIndex});
                if (queueReordered) {
                    queueReordered(fromIndex, toIndex);
                }
            };
        }

        ~Impl() {
            shutdownRequested_.store(true, std::memory_order_release);
            if (workerThread_.joinable()) {
                workerThread_.join();
            }
            finishEncodeSessionCapture(QStringLiteral("service-destroyed"));
            if (gpuRenderer_ && gpuRenderer_->isInitialized()) {
                gpuRenderer_->destroy();
            }
        }

        struct CompletedHistoryEntry {
            ArtifactRenderJob job;
            QJsonObject jobJson;
        };

        ArtifactRenderQueueManager queueManager;
        QList<CompletedHistoryEntry> completedHistory;
        void expandEnabledRenderPasses();
        void expandSelectedFrameRanges();
        std::mutex queueMutex;
        std::atomic<bool> isRendering_{false};
        std::atomic<bool> shutdownRequested_{false};
        std::set<int> selectiveJobIndices_;
        bool selectiveRun_ = false;
        std::thread workerThread_;
        bool encodeSessionActive_ = false;
        QDateTime encodeSessionStartedAt_;

        void beginEncodeSessionCapture() {
            if (encodeSessionActive_) {
                return;
            }
            auto* logger = ArtifactCore::Logger::instance();
            logger->install();
            // A render that stalls never reaches finishEncodeSessionCapture(). Keep
            // the live application log enabled so its last completed stage survives.
            logger->setFileLoggingEnabled(true);
            encodeSessionActive_ = true;
            encodeSessionStartedAt_ = QDateTime::currentDateTime();
            qInfo() << "[EncodeSession] begin"
                    << "jobs=" << queueManager.jobCount()
                    << "selective=" << selectiveRun_;
            for (int index = 0; index < queueManager.jobCount(); ++index) {
                const auto job = queueManager.getJob(index);
                if (selectiveRun_ && !selectiveJobIndices_.contains(index)) {
                    continue;
                }
                qInfo() << "[EncodeSession][Job] configuration"
                        << "index=" << index
                        << "name=" << job.jobName
                        << "composition=" << job.compositionId.toString()
                        << "output=" << job.outputPath
                        << "format=" << job.outputFormat
                        << "codec=" << job.codec
                        << "profile=" << job.codecProfile
                        << "encoderBackend=" << job.encoderBackend
                        << "renderBackend=" << job.renderBackend
                        << "resolution=" << job.resolutionWidth << "x"
                        << job.resolutionHeight
                        << "fps=" << job.frameRate
                        << "bitrateKbps=" << job.bitrate
                        << "frames=" << job.startFrame << "-" << job.endFrame
                        << "integratedAudio=" << job.integratedRenderEnabled
                        << "audioSource=" << job.audioSourcePath
                        << "audioCodec=" << job.audioCodec;
            }
        }

        void finishEncodeSessionCapture(const QString& endReason) {
            if (!encodeSessionActive_) {
                return;
            }
            encodeSessionActive_ = false;
            qInfo() << "[EncodeSession] end" << "reason=" << endReason;
            const QDateTime finishedAt = QDateTime::currentDateTime();
            const auto allLogs = ArtifactCore::Logger::instance()->getLogs();
            std::vector<ArtifactCore::LogMessage> logs;
            logs.reserve(allLogs.size());
            QStringList failureEvidence;
            for (const auto& log : allLogs) {
                if (log.timestamp < encodeSessionStartedAt_ ||
                    log.timestamp > finishedAt) {
                    continue;
                }
                logs.push_back(log);
                const bool severe = log.level == ArtifactCore::LogLevel::Error ||
                                    log.level == ArtifactCore::LogLevel::Fatal;
                const bool encodingRelated =
                    log.message.contains(QStringLiteral("[Encode"), Qt::CaseInsensitive) ||
                    log.message.contains(QStringLiteral("[Render"), Qt::CaseInsensitive) ||
                    log.message.contains(QStringLiteral("[FFmpeg"), Qt::CaseInsensitive) ||
                    log.message.contains(QStringLiteral("encoder"), Qt::CaseInsensitive) ||
                    log.message.contains(QStringLiteral("mux"), Qt::CaseInsensitive);
                const bool diagnosticWarning =
                    log.level == ArtifactCore::LogLevel::Warning &&
                    encodingRelated &&
                    (log.message.contains(QStringLiteral("fail"), Qt::CaseInsensitive) ||
                     log.message.contains(QStringLiteral("error"), Qt::CaseInsensitive) ||
                     log.message.contains(QStringLiteral("timeout"), Qt::CaseInsensitive));
                if (severe || diagnosticWarning) {
                    failureEvidence.push_back(log.message);
                }
            }

            QString appData =
                QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            if (appData.isEmpty()) {
                appData = QDir::homePath();
            }
            QDir outputDir(
                QDir(appData).filePath(QStringLiteral("Logs/EncodeSessions")));
            if (!outputDir.mkpath(QStringLiteral("."))) {
                qWarning() << "[EncodeSession] failed to create log directory"
                           << outputDir.absolutePath();
                return;
            }
            const QFileInfoList oldLogs = outputDir.entryInfoList(
                {QStringLiteral("encode_session_*.log")},
                QDir::Files, QDir::Time);
            const QDateTime retentionCutoff = finishedAt.addDays(-7);
            for (int index = 0; index < oldLogs.size(); ++index) {
                if (index >= 99 || oldLogs[index].lastModified() < retentionCutoff) {
                    QFile::remove(oldLogs[index].absoluteFilePath());
                }
            }

            QSaveFile file(outputDir.filePath(
                QStringLiteral("encode_session_%1.log")
                    .arg(encodeSessionStartedAt_.toString(
                        QStringLiteral("yyyyMMdd_HHmmss_zzz")))));
            if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
                qWarning() << "[EncodeSession] failed to open log" << file.fileName();
                return;
            }

            QString output;
            output += QStringLiteral("Artifact render/encode diagnostic session\n");
            output += QStringLiteral("Started: %1\nFinished: %2\nDuration: %3 ms\nEnd reason: %4\n")
                .arg(encodeSessionStartedAt_.toString(Qt::ISODateWithMs),
                     finishedAt.toString(Qt::ISODateWithMs))
                .arg(encodeSessionStartedAt_.msecsTo(finishedAt))
                .arg(endReason);
            output += QStringLiteral("\n=== Job results ===\n");
            int completed = 0;
            int failed = 0;
            const auto statusName = [](ArtifactRenderJob::Status status) {
                switch (status) {
                case ArtifactRenderJob::Status::Pending: return QStringLiteral("pending");
                case ArtifactRenderJob::Status::Rendering: return QStringLiteral("rendering");
                case ArtifactRenderJob::Status::Completed: return QStringLiteral("completed");
                case ArtifactRenderJob::Status::Failed: return QStringLiteral("failed");
                case ArtifactRenderJob::Status::Canceled: return QStringLiteral("cancelled");
                }
                return QStringLiteral("unknown");
            };
            for (int index = 0; index < queueManager.jobCount(); ++index) {
                const auto job = queueManager.getJob(index);
                if (selectiveRun_ && !selectiveJobIndices_.contains(index)) {
                    continue;
                }
                completed += job.status == ArtifactRenderJob::Status::Completed ? 1 : 0;
                failed += job.status == ArtifactRenderJob::Status::Failed ? 1 : 0;
                output += QStringLiteral(
                    "Job %1: status=%2 progress=%3 output=%4 format=%5 codec=%6 "
                    "encoderBackend=%7 renderBackend=%8 error=%9\n")
                    .arg(index)
                    .arg(statusName(job.status))
                    .arg(job.progress)
                    .arg(job.outputPath, job.outputFormat, job.codec,
                         job.encoderBackend, job.renderBackend,
                         job.errorMessage);
            }
            output += QStringLiteral("Completed: %1  Failed: %2\n")
                .arg(completed).arg(failed);
            output += QStringLiteral("\n=== Automatic diagnosis ===\n");
            if (!failureEvidence.isEmpty()) {
                output += failureEvidence.join(QLatin1Char('\n'));
                output += QLatin1Char('\n');
            } else if (endReason != QStringLiteral("completed")) {
                output += QStringLiteral(
                    "Encoding did not complete normally. Inspect the final stage and "
                    "job status records below.\n");
            } else {
                output += QStringLiteral(
                    "No explicit encoder failure was captured.\n");
            }
            output += QStringLiteral("\n=== Session log ===\n");
            for (const auto& log : logs) {
                const char* level = "INFO";
                switch (log.level) {
                case ArtifactCore::LogLevel::Debug: level = "DEBUG"; break;
                case ArtifactCore::LogLevel::Info: level = "INFO"; break;
                case ArtifactCore::LogLevel::Warning: level = "WARNING"; break;
                case ArtifactCore::LogLevel::Error: level = "ERROR"; break;
                case ArtifactCore::LogLevel::Fatal: level = "FATAL"; break;
                }
                output += QStringLiteral("[%1][%2] %3")
                    .arg(log.timestamp.toString(
                             QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                         QString::fromLatin1(level), log.message);
                if (!log.context.isEmpty()) {
                    output += QStringLiteral(" (%1)").arg(log.context);
                }
                output += QLatin1Char('\n');
            }
            if (file.write(output.toUtf8()) < 0 || !file.commit()) {
                qWarning() << "[EncodeSession] failed to save log" << file.fileName();
                return;
            }
            qInfo() << "[EncodeSession] log saved" << file.fileName();
        }

        // Live preview
        QImage lastPreviewFrame_;
        int lastPreviewFrameNumber_ = 0;
        int lastPreviewJobIndex_ = -1;
        std::atomic<bool> previewUpdatePending_{false};
        std::mutex previewMutex_;
        // XPU P3: progress-preview time-decimation stamp (consumer thread only).
        std::chrono::steady_clock::time_point lastPreviewPublishTime_{};

        std::unique_ptr<ArtifactIRenderer> gpuRenderer_;
        RenderPipeline gpuRevealPipeline_;
        MotionBlurPass gpuMotionBlurPass_;
        std::unique_ptr<ArtifactCore::LayerBlendPipeline> gpuMattePipeline_;
        int gpuRendererWidth_ = 0;
        int gpuRendererHeight_ = 0;
        bool gpuRendererFloatOutput_ = false;

        // A composition seek mutates the composition, its layers, and shared physics
        // state. Frame workers may prepare/encode concurrently, but they must never
        // render the same mutable snapshot concurrently. Keep this guard at the
        // render boundary so new dispatch paths cannot reintroduce that race.
        std::mutex compositionFrameStateMutex_;

        // Render backend selection
        enum class RenderBackend { Auto, CPU, GPU };
        RenderBackend renderBackend_ = RenderBackend::Auto;

        struct GpuMatteResourceSlot {
            void* colorTarget = nullptr;
            void* depthTarget = nullptr;
            void* computeTarget = nullptr;
            void* computeTarget2 = nullptr;
        };

        struct GpuMatteResourcePool {
            explicit GpuMatteResourcePool(ArtifactIRenderer* rendererValue)
                : renderer(rendererValue) {
                resourceSlots.reserve(8);
            }

            ~GpuMatteResourcePool() {
                reset();
            }

            GpuMatteResourcePool(const GpuMatteResourcePool&) = delete;
            GpuMatteResourcePool& operator=(const GpuMatteResourcePool&) = delete;

            void beginFrame(const QSize& requestedSize) {
                cursor = 0;
                if (size != requestedSize) {
                    reset();
                    size = requestedSize;
                }
            }

            size_t mark() const noexcept { return cursor; }

            void rewind(const size_t savedCursor) noexcept {
                cursor = std::min(savedCursor, resourceSlots.size());
            }

            GpuMatteResourceSlot* acquire(bool requireComputeTarget) {
                if (!renderer || size.isEmpty()) {
                    return nullptr;
                }
                if (cursor == resourceSlots.size()) {
                    resourceSlots.emplace_back();
                }
                auto& slot = resourceSlots[cursor++];
                if (!slot.colorTarget) {
                    slot.colorTarget = renderer->createOffscreenTexture(
                        size.width(), size.height());
                }
                if (!slot.depthTarget) {
                    slot.depthTarget = renderer->createOffscreenDepthTexture(
                        size.width(), size.height());
                }
                if (requireComputeTarget && !slot.computeTarget) {
                    slot.computeTarget = renderer->createOffscreenComputeTexture(
                        size.width(), size.height());
                }
                if (requireComputeTarget && !slot.computeTarget2) {
                    slot.computeTarget2 = renderer->createOffscreenComputeTexture(
                        size.width(), size.height());
                }
                if (!slot.colorTarget || !slot.depthTarget ||
                    (requireComputeTarget &&
                     (!slot.computeTarget || !slot.computeTarget2))) {
                    release(slot);
                    return nullptr;
                }
                return &slot;
            }

        private:
            void release(GpuMatteResourceSlot& slot) {
                if (renderer) {
                    renderer->destroyOffscreenTexture(slot.colorTarget);
                    renderer->destroyOffscreenTexture(slot.depthTarget);
                    renderer->destroyOffscreenTexture(slot.computeTarget);
                    renderer->destroyOffscreenTexture(slot.computeTarget2);
                }
                slot = {};
            }

            void reset() {
                for (auto& slot : resourceSlots) {
                    release(slot);
                }
                resourceSlots.clear();
                cursor = 0;
                size = {};
            }

            ArtifactIRenderer* renderer = nullptr;
            QSize size;
            std::vector<GpuMatteResourceSlot> resourceSlots;
            size_t cursor = 0;
        };

        // Tile render mode (Phase 6: Tiled ROI Engine)
        ArtifactRenderQueueService::TileRenderMode tileRenderMode_ = ArtifactRenderQueueService::TileRenderMode::FullFrame;
        int tileSize_ = 256;

        // M-RD-13 Phase 1: Frame Snapshot Contract
        struct FrameRenderSnapshot {
            int frameNumber = 0;
            int jobIndex = 0;
            ArtifactCompositionPtr composition;
            QString compositionId;
            bool compositionIsIsolated = false;
            bool useRigid2DBake = false;
            bool highPrecisionBeautyOutput = false;
            ArtifactRenderJob job;
            // Freeze application-wide shutter controls at job dispatch so all
            // sequential and MFR frames in this export share one exposure.
            MotionBlurSettings timelineMotionBlur;
            bool useGpuBackend = false;
            bool isVideo = false;
            bool isHtmlPlayer = false;
            QString outputPath;
            QDir outputDir;
            QFileInfo outputInfo;
            IVideoEncodeBackend* videoBackend = nullptr;
            QHash<QString, LayerSurfaceCacheEntry>* gpuSurfaceCache = nullptr;
            GPUTextureCacheManager* gpuTextureCacheManager = nullptr;
            GpuMatteResourcePool* gpuMatteResourcePool = nullptr;
            RenderPipeline* gpuRevealPipeline = nullptr;
            MotionBlurPass* gpuMotionBlurPass = nullptr;
            QStringList* htmlFrameFiles = nullptr;
        };

        struct FrameRenderOutput {
            QImage beauty;
            ArtifactCore::ImageF32x4_RGBA beautyFloat;
            ArtifactCore::MultiChannelImage channels;
            ArtifactCore::DeepImageBuffer deep;
            // Ranked Cryptomatte sidecars produced by the 2D AOV pass (and
            // merged with GPU 3D IDs). Written by the exporter alongside the
            // flat channels; null when cryptomatte was not requested.
            ArtifactCore::SharedPtr<const ArtifactCore::Image::Cryptomatte::CryptoImage> cryptomatteObject;
            ArtifactCore::SharedPtr<const ArtifactCore::Image::Cryptomatte::CryptoImage> cryptomatteMaterial;

            bool isValid(bool requireChannels, bool requireDeep) const {
                if (requireDeep) return !deep.isEmpty();
                return requireChannels
                    ? !channels.isEmpty()
                    : (!beautyFloat.isEmpty() || !beauty.isNull());
            }

            int width(bool requireChannels, bool requireDeep) const {
                if (requireDeep) return deep.width();
                return requireChannels ? channels.width()
                    : (!beautyFloat.isEmpty() ? beautyFloat.width() : beauty.width());
            }

            int height(bool requireChannels, bool requireDeep) const {
                if (requireDeep) return deep.height();
                return requireChannels ? channels.height()
                    : (!beautyFloat.isEmpty() ? beautyFloat.height() : beauty.height());
            }

            size_t approximateMemoryBytes(bool requireChannels,
                                          bool requireDeep) const {
                const size_t channelMultiplier = (requireChannels || requireDeep)
                    ? std::max<size_t>(1, channels.channelCount()) : 1;
                const size_t bytesPerPixel = beautyFloat.isEmpty() ? 4 : 16;
                return static_cast<size_t>(width(requireChannels, requireDeep)) *
                    static_cast<size_t>(height(requireChannels, requireDeep)) *
                    bytesPerPixel * channelMultiplier;
            }
        };

        bool renderSingleFrame(const FrameRenderSnapshot& snap, FrameRenderOutput& output, QString& failureReason);
        bool renderSingleFrameNoLock(
            ArtifactIRenderer* renderer,
            std::unique_ptr<ArtifactCore::LayerBlendPipeline>* mattePipelineSlot,
            int rendererWidth,
            int rendererHeight,
            const FrameRenderSnapshot& snap,
            FrameRenderOutput& output,
            QString& failureReason);

        struct GpuFinalWorker {
            GpuFinalWorker() = default;
            GpuFinalWorker(const GpuFinalWorker&) = delete;
            GpuFinalWorker& operator=(const GpuFinalWorker&) = delete;
            GpuFinalWorker(GpuFinalWorker&&) = delete;
            GpuFinalWorker& operator=(GpuFinalWorker&&) = delete;
            std::unique_ptr<ArtifactIRenderer> renderer;
            ArtifactCompositionPtr composition;
            ArtifactCompositionPtr cpuFallbackComposition;
            QHash<QString, LayerSurfaceCacheEntry> surfaceCache;
            std::unique_ptr<GPUTextureCacheManager> textureCache;
            std::unique_ptr<ArtifactCore::LayerBlendPipeline> mattePipeline;
            std::unique_ptr<GpuMatteResourcePool> matteResourcePool;
            RenderPipeline revealPipeline;
            MotionBlurPass motionBlurPass;
            int rendererWidth = 0;
            int rendererHeight = 0;
            int adapterId = -1;
            QString backend;
            std::atomic<int> renderedFrames{0};
            std::atomic<qint64> renderedTimeNs{0};
        };

        // XPU: formal name for the hetero compute foundation
        // (CPU groups + dGPU full workers + iGPU assist/full workers).
        // P1 owns policy/plan construction; P2 consumes its GpuFull nodes
        // through the existing isolated GpuFinalWorker path.
        struct XpuNodeDesc {
            enum class Kind { CpuGroup, GpuFull, GpuAssist } kind = Kind::GpuFull;
            QString id;
            int maxInFlight = 1;
            quint64 memoryBudgetBytes = 0;
            int adapterId = -1;
            QString backend;
            QString adapterType;
            int autoScore = 0;
            bool selected = false;
        };
        using HeteroNodeDesc = XpuNodeDesc; // legacy alias

        struct XpuGpuWorkerFrameCount {
            QString backend;
            int adapterId = -1;
            int frames = 0;
            double renderMs = 0.0;
            double averageFrameMs = 0.0;
        };

        static QString xpuNodeKindName(XpuNodeDesc::Kind kind)
        {
            switch (kind) {
            case XpuNodeDesc::Kind::CpuGroup:
                return QStringLiteral("cpu-group");
            case XpuNodeDesc::Kind::GpuAssist:
                return QStringLiteral("gpu-assist");
            case XpuNodeDesc::Kind::GpuFull:
            default:
                return QStringLiteral("gpu-full");
            }
        }

        // Canonical spec string. ARTIFACT_XPU is the formal name;
        // ARTIFACT_HETERO remains a legacy alias. Unset = current behavior.
        static QVariant xpuStartupOverride(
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
                            << "is set in the environment but"
                            << configKey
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

        static std::optional<bool> parseXpuBool(const QVariant& value)
        {
            const QString text = value.toString().trimmed().toLower();
            if (text == QLatin1String("1") || text == QLatin1String("on") ||
                text == QLatin1String("true") || text == QLatin1String("yes")) {
                return true;
            }
            if (text == QLatin1String("0") || text == QLatin1String("off") ||
                text == QLatin1String("false") || text == QLatin1String("no")) {
                return false;
            }
            return std::nullopt;
        }

        static QString xpuSpecString()
        {
            static const QVariant setting = xpuStartupOverride(
                "ARTIFACT_XPU", "RenderQueue/XpuSpec", "ARTIFACT_HETERO");
            return setting.toString().trimmed();
        }

        static int xpuEncoderThreadsForMixedBudget(int hardwareThreads)
        {
            static const QVariant setting = xpuStartupOverride(
                "ARTIFACT_XPU_ENCODER_THREADS",
                "RenderQueue/XpuEncoderThreads", nullptr, false);
            bool ok = false;
            const int configured = setting.toInt(&ok);
            const int requested = ok ? std::clamp(configured, 0, 64) : 0;
            const int usableThreads = std::max(1, hardwareThreads - 3);
            return requested > 0
                ? std::min(requested, usableThreads)
                : 1;
        }

        // iGPU role selection: "off" / "assist" / "full".
        // Default is "full" to match the implemented 2026-09-21 behavior
        // (Integrated participates as an independent final worker).
        // "assist" is opt-in, reserved for P4 consumer offload.
        QString xpuIgpuRole() const
        {
            const QString spec = xpuSpecString().toLower();
            if (spec.contains(QStringLiteral("igpu=off"))) {
                return QStringLiteral("off");
            }
            if (spec.contains(QStringLiteral("igpu=assist"))) {
                return QStringLiteral("assist");
            }
            if (spec.contains(QStringLiteral("igpu=full"))) {
                return QStringLiteral("full");
            }
            return QStringLiteral("full");
        }

        std::vector<XpuNodeDesc> buildXpuPlan() const
        {
            std::vector<XpuNodeDesc> plan;
            XpuNodeDesc cpu;
            cpu.kind = XpuNodeDesc::Kind::CpuGroup;
            cpu.id = QStringLiteral("cpu:0");
            cpu.maxInFlight = std::max(1, maxInFlightFrames_);
            cpu.memoryBudgetBytes = 0; // bounded by outputBuffer limits
            plan.push_back(cpu);

            const QString igpuRole = xpuIgpuRole();
            std::vector<GpuAdapterCandidate> candidates;
            const auto activeDevice = gpuRenderer_
                ? gpuRenderer_->device()
                : Diligent::RefCntAutoPtr<Diligent::IRenderDevice>{};
            QString activeBackend;
            if (activeDevice) {
                switch (activeDevice->GetDeviceInfo().Type) {
                    case Diligent::RENDER_DEVICE_TYPE_D3D12:
                        activeBackend = QStringLiteral("d3d12");
                        break;
                    case Diligent::RENDER_DEVICE_TYPE_VULKAN:
                        activeBackend = QStringLiteral("vulkan");
                        break;
                    default:
                        break;
                }
            }
            if (activeDevice && activeDevice->GetDeviceInfo().Type ==
                                    Diligent::RENDER_DEVICE_TYPE_VULKAN) {
                // Diligent's Vulkan factory uses process-global function
                // pointers and rejects adapter enumeration while a device is
                // alive. The active device already owns the selected adapter
                // snapshot, so use it for this diagnostic plan instead of
                // probing the Vulkan factory again.
                const auto& adapter = activeDevice->GetAdapterInfo();
                GpuAdapterCandidate candidate;
                candidate.name = QString::fromLatin1(adapter.Description).trimmed();
                candidate.backend = QStringLiteral("vulkan");
                candidate.vendorId = adapter.VendorId;
                candidate.deviceId = adapter.DeviceId;
                candidate.localMemoryBytes = adapter.Memory.LocalMemory;
                candidate.unifiedMemoryBytes = adapter.Memory.UnifiedMemory;
                candidate.selected = true;
                switch (adapter.Type) {
                    case Diligent::ADAPTER_TYPE_DISCRETE:
                        candidate.type = QStringLiteral("Discrete");
                        break;
                    case Diligent::ADAPTER_TYPE_INTEGRATED:
                        candidate.type = QStringLiteral("Integrated");
                        break;
                    case Diligent::ADAPTER_TYPE_SOFTWARE:
                        candidate.type = QStringLiteral("Software");
                        break;
                    case Diligent::ADAPTER_TYPE_UNKNOWN:
                    default:
                        candidate.type = QStringLiteral("Unknown");
                        break;
                }
                candidates.push_back(std::move(candidate));
                // Preserve the active Vulkan adapter without probing its
                // single-instance factory, while still discovering D3D12
                // devices that can run as independent XPU workers.
                DiligentDeviceManager probe;
                auto d3d12Candidates = probe.availableAdapters(
                    QStringLiteral("vulkan"));
                for (auto& d3d12Candidate : d3d12Candidates) {
                    candidates.push_back(std::move(d3d12Candidate));
                }
            } else {
                DiligentDeviceManager probe;
                candidates = probe.availableAdapters();
            }
            for (const auto& candidate : candidates) {
                const bool crossBackendD3D12Worker =
                    activeBackend == QLatin1String("vulkan") &&
                    candidate.backend.compare(
                        QStringLiteral("d3d12"), Qt::CaseInsensitive) == 0;
                if (crossBackendD3D12Worker && activeDevice) {
                    const auto& activeAdapter = activeDevice->GetAdapterInfo();
                    const QString activeName = QString::fromLatin1(
                        activeAdapter.Description).trimmed();
                    const bool samePciIdentity = activeAdapter.VendorId != 0 &&
                        activeAdapter.DeviceId != 0 &&
                        candidate.vendorId == activeAdapter.VendorId &&
                        candidate.deviceId == activeAdapter.DeviceId;
                    QString activeAdapterType;
                    if (activeAdapter.Type ==
                        Diligent::ADAPTER_TYPE_INTEGRATED) {
                        activeAdapterType = QStringLiteral("Integrated");
                    } else if (activeAdapter.Type ==
                               Diligent::ADAPTER_TYPE_DISCRETE) {
                        activeAdapterType = QStringLiteral("Discrete");
                    }
                    const bool sameDescription =
                        candidate.name == activeName &&
                        candidate.type.compare(
                            activeAdapterType, Qt::CaseInsensitive) == 0 &&
                        !activeAdapterType.isEmpty();
                    if (samePciIdentity || sameDescription) {
                        // One physical GPU can appear once per API. Do not
                        // schedule the active Vulkan adapter again via D3D12.
                        continue;
                    }
                }
                if (!activeBackend.isEmpty() &&
                    candidate.backend.compare(
                        activeBackend, Qt::CaseInsensitive) != 0 &&
                    !crossBackendD3D12Worker) {
                    continue;
                }
                if (candidate.type.compare(
                        QStringLiteral("Software"), Qt::CaseInsensitive) == 0) {
                    continue;
                }
                const bool isDiscrete = candidate.type.compare(
                    QStringLiteral("Discrete"), Qt::CaseInsensitive) == 0;
                const bool isIntegrated = candidate.type.compare(
                    QStringLiteral("Integrated"), Qt::CaseInsensitive) == 0;
                XpuNodeDesc node;
                node.adapterId = static_cast<int>(candidate.adapterId);
                node.backend = candidate.backend;
                node.adapterType = candidate.type;
                node.autoScore = candidate.autoScore;
                node.selected = candidate.selected;
                if (activeDevice && !activeBackend.isEmpty() &&
                    candidate.backend.compare(
                        activeBackend, Qt::CaseInsensitive) == 0) {
                    const auto& activeAdapter = activeDevice->GetAdapterInfo();
                    node.selected = node.selected ||
                        (candidate.vendorId == activeAdapter.VendorId &&
                         candidate.deviceId == activeAdapter.DeviceId &&
                         candidate.name == QString::fromLatin1(
                             activeAdapter.Description).trimmed());
                }
                node.maxInFlight = 1; // one immediate context per worker
                node.memoryBudgetBytes = candidate.localMemoryBytes != 0
                    ? static_cast<quint64>(candidate.localMemoryBytes)
                    : static_cast<quint64>(candidate.unifiedMemoryBytes);
                if (isDiscrete) {
                    node.kind = XpuNodeDesc::Kind::GpuFull;
                    node.id = QStringLiteral("gpu:%1:%2")
                        .arg(node.backend)
                        .arg(node.adapterId);
                } else if (isIntegrated) {
                    if (!shouldIncludeIntegratedGpuWorkers()) {
                        continue;
                    }
                    node.kind = (igpuRole == QLatin1String("assist"))
                        ? XpuNodeDesc::Kind::GpuAssist
                        : XpuNodeDesc::Kind::GpuFull;
                    node.id = QStringLiteral("igpu:%1:%2")
                        .arg(node.backend)
                        .arg(node.adapterId);
                } else {
                    continue;
                }
                plan.push_back(node);
            }
            return plan;
        }

        static QString xpuPlanDebugState(const std::vector<XpuNodeDesc>& plan)
        {
            if (plan.empty()) {
                return QStringLiteral("xpuPlan nodes=0");
            }
            QStringList parts;
            parts.reserve(static_cast<qsizetype>(plan.size()));
            for (const auto& node : plan) {
                parts.push_back(
                    QStringLiteral("id=%1 kind=%2 backend=%3 adapter=%4 selected=%5 score=%6 budgetMiB=%7 inFlight=%8")
                        .arg(node.id)
                        .arg(xpuNodeKindName(node.kind))
                        .arg(node.backend.isEmpty() ? QStringLiteral("<none>") : node.backend)
                        .arg(node.adapterId)
                        .arg(node.selected)
                        .arg(node.autoScore)
                        .arg(node.memoryBudgetBytes / (1024ull * 1024ull))
                        .arg(node.maxInFlight));
            }
            return QStringLiteral("xpuPlan nodes=%1 [%2]")
                .arg(static_cast<qulonglong>(plan.size()))
                .arg(parts.join(QStringLiteral(" | ")));
        }

        // P2: XPU mixed (CPU+GPU) frame-parallel dispatch, opt-in only.
        // ARTIFACT_XPU=mixed=on (ARTIFACT_HETERO alias accepted).
        // Unset = current behavior (no mixed workers).
        bool xpuMixedRequested() const
        {
            return xpuSpecString().toLower().contains(
                QStringLiteral("mixed=on"));
        }

        void processFramesForJob(
            ArtifactRenderQueueService* service,
            int jobIndex,
            const ArtifactRenderJob& job,
            const ArtifactCompositionPtr& compositionForRender,
            bool useGpuBackend,
            bool isVideo,
            bool highPrecisionBeautyOutput,
            bool isHtmlPlayer,
            const QString& videoRenderPath,
            const QDir& outDir,
            const QFileInfo& outInfo,
            IVideoEncodeBackend* videoBackend,
            QHash<QString, LayerSurfaceCacheEntry>& gpuSurfaceCache,
            GPUTextureCacheManager* gpuTextureCacheManager,
            QStringList& htmlFrameFiles,
            int startF,
            int endF,
            int totalFrames,
            const QString& ext,
            std::atomic<bool>& success,
            QString& failureReason);

        // Render Farm configuration
        int farmWorkerCount_ = 0;          // 0 = use CPU count default
        bool farmEnabled_ = true;          // use farm for multi-frame CPU jobs
        bool farmAllowRemote_ = false;     // accept remote workers (Phase 4)
        unsigned short farmRpcPort_ = 0;   // 0 = default (9876)
        ArtifactCore::RetryPolicy farmRetryPolicy_;

        // M-RD-13 Phase 2: Multi-Frame Scheduler
        // Non-XPU paths retain the legacy default of four workers. XPU mixed
        // dispatch computes a hardware/memory bounded limit unless overridden.
        static int resolveMaxInFlightFrames()
        {
            bool ok = false;
            const int value = xpuMaxInFlightSetting().toInt(&ok);
            if (!ok) {
                return 4;
            }
            return std::clamp(value, 1, 64);
        }
        static bool hasExplicitMaxInFlightFrames()
        {
            return xpuMaxInFlightSetting().isValid();
        }
        static QVariant xpuMaxInFlightSetting()
        {
            static const QVariant setting = xpuStartupOverride(
                "ARTIFACT_XPU_MAX_IN_FLIGHT",
                "RenderQueue/XpuMaxInFlight");
            return setting;
        }
        int maxInFlightFrames_ = resolveMaxInFlightFrames();

        // XPU P3: 進捗 preview の時間間引き (ms)。出力には影響しない。
        // 0=間引きなし（従来動作）。既定 250。
        static int xpuPreviewMinIntervalMs()
        {
            static const int value = [] {
                bool ok = false;
                const QVariant setting = xpuStartupOverride(
                    "ARTIFACT_XPU_PREVIEW_MIN_INTERVAL_MS",
                    "RenderQueue/XpuPreviewMinIntervalMs");
                const int configured = setting.toInt(&ok);
                return ok ? std::clamp(configured, 0, 60000) : 250;
            }();
            return value;
        }

        // XPU P3: 連番書込の非同期化（出力不変・順序不問・bounded）。
        // 既定 on（消費者ループの bounded drain と最後の join で失敗を伝播）。
        // 同期書込に戻すには ARTIFACT_XPU_ASYNC_SEQUENCE=off（0/false/no も可）
        // または ARTIFACT_XPU=asyncseq=off。manager 指定時も bounded future を使う。
        static bool xpuAsyncSequenceEnabled()
        {
            const QString direct = xpuAsyncSequenceSetting()
                .toString().trimmed().toLower();
            if (direct == QLatin1String("off") || direct == QLatin1String("0") ||
                direct == QLatin1String("false") || direct == QLatin1String("no")) {
                return false;
            }
            if (direct == QLatin1String("1") || direct == QLatin1String("on") ||
                direct == QLatin1String("true") || direct == QLatin1String("yes") ||
                direct == QLatin1String("manager")) {
                return true;
            }
            const QString spec = xpuSpecString().toLower();
            return !spec.contains(QStringLiteral("asyncseq=off"));
        }

        static bool xpuAsyncSequenceUseManager()
        {
            const QString direct = xpuAsyncSequenceSetting()
                .toString().trimmed().toLower();
            if (direct == QLatin1String("manager")) {
                return true;
            }
            return xpuSpecString().toLower().contains(
                QStringLiteral("asyncseq=manager"));
        }

        static QVariant xpuAsyncSequenceSetting()
        {
            static const QVariant setting = xpuStartupOverride(
                "ARTIFACT_XPU_ASYNC_SEQUENCE",
                "RenderQueue/XpuAsyncSequence");
            return setting;
        }

        // XPU P5: parity hash（出力不変・opt-in）。逐次 vs ヘテロの同一性検証用。
        // 既定 off。ARTIFACT_XPU_PARITY_HASH=on または ARTIFACT_XPU=parity=on。
        static bool xpuParityHashEnabled()
        {
            static const QVariant direct = xpuStartupOverride(
                "ARTIFACT_XPU_PARITY_HASH", "RenderQueue/XpuParityHash");
            if (direct.isValid()) {
                return parseXpuBool(direct).value_or(false);
            }
            return xpuSpecString().toLower().contains(
                QStringLiteral("parity=on"));
        }

        // XPU P3: bounded video encode lookahead (opt-in, output-invariant).
        // Omit the per-frame async task that is awaited immediately in the same
        // iteration; the encode handoff below uses one dedicated thread instead.
        static bool xpuPipelineEnabled()
        {
            static const QVariant direct = xpuStartupOverride(
                "ARTIFACT_XPU_PIPELINE", "RenderQueue/XpuPipeline");
            if (direct.isValid()) {
                return parseXpuBool(direct).value_or(false);
            }
            return xpuSpecString().toLower().contains(
                QStringLiteral("pipeline=on"));
        }

        // XPU P3: bounded, order-preserving video encode lookahead.
        // The consumer hands a finished frame to one dedicated encode thread and
        // continues with the next frame, so RGBA conversion, sws scaling and
        // encoding overlap the consumer's preview/progress work and the next
        // frame handoff. Submission order stays identical to the sequential path
        // and the queue depth is fixed, so memory does not grow with the range.
        // Only backends that do not own thread-affine Qt objects may be used;
        // see IVideoEncodeBackend::encodeOnWorkerThread().
        class XpuVideoEncodePipeline {
        public:
            XpuVideoEncodePipeline(IVideoEncodeBackend* backend, int depth)
                : backend_(backend),
                  capacity_(static_cast<size_t>(
                      std::clamp(depth, 1, kMaxSlots)))
            {
                worker_ = std::thread([this]() { run(); });
            }

            ~XpuVideoEncodePipeline()
            {
                abort();
            }

            XpuVideoEncodePipeline(const XpuVideoEncodePipeline&) = delete;
            XpuVideoEncodePipeline& operator=(const XpuVideoEncodePipeline&) = delete;

            // Blocks while the bounded queue is full. Returns false once the
            // encode thread has reported a failure; no frame is accepted then.
            bool submit(QImage&& image, int frame)
            {
                std::unique_lock<std::mutex> lock(mutex_);
                spaceCv_.wait(lock, [this]() {
                    return failed_.load(std::memory_order_relaxed) ||
                           stopping_ || queued_ < capacity_;
                });
                if (failed_.load(std::memory_order_relaxed) || stopping_) {
                    return false;
                }
                Slot& slot = slots_[tail_];
                slot.image = std::move(image);
                slot.frame = frame;
                tail_ = (tail_ + 1) % capacity_;
                ++queued_;
                dataCv_.notify_one();
                return true;
            }

            // Drains every queued frame in order and joins the encode thread.
            // Returns false and fills failureReason when an encode failed.
            bool finish(QString* failureReason)
            {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    stopping_ = true;
                }
                dataCv_.notify_all();
                if (worker_.joinable()) {
                    worker_.join();
                }
                if (!failed_.load(std::memory_order_relaxed)) {
                    return true;
                }
                if (failureReason) {
                    std::lock_guard<std::mutex> lock(failureMutex_);
                    *failureReason = failure_;
                }
                return false;
            }

            // Records the reason the encode thread stopped, for the consumer's
            // early-exit path (abort() discards the queue but keeps the reason).
            QString failureMessage() const
            {
                std::lock_guard<std::mutex> lock(failureMutex_);
                return failure_;
            }

            // Discards queued frames and joins; used on cancel or when the
            // consumer already failed, so no extra encoding work is done.
            void abort()
            {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    stopping_ = true;
                    aborting_ = true;
                    for (Slot& slot : slots_) {
                        slot.image = QImage();
                        slot.frame = 0;
                    }
                    head_ = 0;
                    tail_ = 0;
                    queued_ = 0;
                }
                dataCv_.notify_all();
                spaceCv_.notify_all();
                if (worker_.joinable()) {
                    worker_.join();
                }
            }

        private:
            static constexpr int kMaxSlots = 4;

            struct Slot {
                QImage image;
                int frame = 0;
            };

            void run()
            {
                for (;;) {
                    QImage image;
                    int frame = 0;
                    {
                        std::unique_lock<std::mutex> lock(mutex_);
                        dataCv_.wait(lock, [this]() {
                            return queued_ > 0 || stopping_;
                        });
                        if (aborting_ || queued_ == 0) {
                            return;
                        }
                        Slot& slot = slots_[head_];
                        image = std::move(slot.image);
                        frame = slot.frame;
                        slot.image = QImage();
                        head_ = (head_ + 1) % capacity_;
                        --queued_;
                    }
                    spaceCv_.notify_one();

                    QString message;
                    bool encoded = false;
                    try {
                        encoded = backend_ && backend_->addFrame(
                            image, frame, &message);
                    } catch (...) {
                        message = QStringLiteral(
                            "Video encode threw (frame %1)").arg(frame);
                    }
                    if (encoded) {
                        continue;
                    }
                    {
                        std::lock_guard<std::mutex> lock(failureMutex_);
                        if (!failed_.exchange(true, std::memory_order_relaxed)) {
                            failure_ = message.trimmed().isEmpty()
                                ? QStringLiteral(
                                      "Video encoder rejected frame %1").arg(frame)
                                : message;
                        }
                    }
                    spaceCv_.notify_all();
                    return;
                }
            }

            IVideoEncodeBackend* backend_ = nullptr;
            std::array<Slot, kMaxSlots> slots_{};
            size_t capacity_ = 1;
            size_t head_ = 0;
            size_t tail_ = 0;
            size_t queued_ = 0;
            std::mutex mutex_;
            mutable std::mutex failureMutex_;
            std::condition_variable dataCv_;
            std::condition_variable spaceCv_;
            std::thread worker_;
            std::atomic<bool> failed_{false};
            bool stopping_ = false;
            bool aborting_ = false;
            QString failure_;
        };

        // XPU P5: bench JSON（出力不変・opt-in）。ARTIFACT_XPU_BENCH=on で
        // temp/ArtifactStudio/xpu-bench/ に job summary を JSON で残す。
        static bool xpuBenchEnabled()
        {
            static const QVariant direct = xpuStartupOverride(
                "ARTIFACT_XPU_BENCH", "RenderQueue/XpuBench");
            if (direct.isValid()) {
                return parseXpuBool(direct).value_or(false);
            }
            return xpuSpecString().toLower().contains(
                QStringLiteral("bench=on"));
        }

        static void writeXpuBenchRecord(
            int jobIndex, const ArtifactRenderJob& job,
            int totalFrames, int frameWorkerLimit, qint64 wallMs,
            double gpuMs, double cpuMs, double gpuAvgMs,
            double cpuAvgMs, double weightGpu, double weightCpu,
            int gpuFrames, int cpuFrames, int cpuFallbackFrames,
            int gpuFallbackFrames, int primaryGpuAdapterId,
            int primaryGpuFrames, double primaryGpuMs,
            double primaryGpuAvgMs,
            bool mixed, bool asyncSeq, bool useGpuBackend,
            bool videoPipelineActive,
            size_t parityCombined, bool parityOn,
            const QString& primaryGpuBackend,
            const std::vector<XpuGpuWorkerFrameCount>& gpuWorkerFrameCounts,
            const std::vector<XpuNodeDesc>& plan)
        {
            const QString tempRoot = QStandardPaths::writableLocation(
                QStandardPaths::TempLocation);
            const QDir benchDir(QDir(tempRoot).filePath(
                QStringLiteral("ArtifactStudio/xpu-bench")));
            if (!benchDir.exists() && !benchDir.mkpath(QStringLiteral("."))) {
                return;
            }
            const QString stamp = QDateTime::currentDateTimeUtc().toString(
                QStringLiteral("yyyyMMdd_HHmmss_zzz"));
            const QString fileName = QStringLiteral("xpu_job%1_%2.json")
                .arg(jobIndex).arg(stamp);
            QJsonObject obj;
            obj.insert(QStringLiteral("jobIndex"), jobIndex);
            obj.insert(QStringLiteral("compositionId"), job.compositionId.toString());
            obj.insert(QStringLiteral("compositionName"), job.compositionName);
            obj.insert(QStringLiteral("outputPath"), job.outputPath);
            obj.insert(QStringLiteral("totalFrames"), totalFrames);
            obj.insert(QStringLiteral("frameWorkerLimit"), frameWorkerLimit);
            obj.insert(QStringLiteral("wallMs"), static_cast<qint64>(wallMs));
            obj.insert(QStringLiteral("gpuMs"), gpuMs);
            obj.insert(QStringLiteral("cpuMs"), cpuMs);
            obj.insert(QStringLiteral("gpuAvgMs"), gpuAvgMs);
            obj.insert(QStringLiteral("cpuAvgMs"), cpuAvgMs);
            obj.insert(QStringLiteral("weightGpu"), weightGpu);
            obj.insert(QStringLiteral("weightCpu"), weightCpu);
            obj.insert(QStringLiteral("gpuFrames"), gpuFrames);
            obj.insert(QStringLiteral("xpuCpuFrames"), cpuFrames);
            obj.insert(QStringLiteral("xpuCpuFallbackFrames"), cpuFallbackFrames);
            obj.insert(QStringLiteral("xpuGpuFallbackFrames"), gpuFallbackFrames);
            obj.insert(QStringLiteral("primaryGpuBackend"), primaryGpuBackend);
            obj.insert(QStringLiteral("primaryGpuAdapterId"), primaryGpuAdapterId);
            obj.insert(QStringLiteral("primaryGpuFrames"), primaryGpuFrames);
            obj.insert(QStringLiteral("primaryGpuMs"), primaryGpuMs);
            obj.insert(QStringLiteral("primaryGpuAvgMs"), primaryGpuAvgMs);
            obj.insert(QStringLiteral("mixed"), mixed);
            obj.insert(QStringLiteral("asyncSeq"), asyncSeq);
            obj.insert(QStringLiteral("videoPipeline"),
                       videoPipelineActive ? QStringLiteral("lookahead")
                                          : QStringLiteral("off"));
            obj.insert(QStringLiteral("backend"), useGpuBackend ? QStringLiteral("gpu") : QStringLiteral("cpu"));
            obj.insert(QStringLiteral("parity"), parityOn
                ? QString::number(parityCombined, 16) : QStringLiteral("off"));
            obj.insert(QStringLiteral("timestamp"), stamp);
            QJsonArray gpuWorkers;
            for (const auto& workerFrameCount : gpuWorkerFrameCounts) {
                QJsonObject worker;
                worker.insert(QStringLiteral("backend"),
                              workerFrameCount.backend);
                worker.insert(QStringLiteral("adapterId"),
                              workerFrameCount.adapterId);
                worker.insert(QStringLiteral("frames"),
                              workerFrameCount.frames);
                worker.insert(QStringLiteral("renderMs"),
                              workerFrameCount.renderMs);
                worker.insert(QStringLiteral("averageFrameMs"),
                              workerFrameCount.averageFrameMs);
                gpuWorkers.push_back(worker);
            }
            obj.insert(QStringLiteral("gpuWorkerFrames"), gpuWorkers);
            QJsonArray planArr;
            for (const auto& node : plan) {
                QJsonObject n;
                n.insert(QStringLiteral("id"), node.id);
                n.insert(QStringLiteral("kind"), xpuNodeKindName(node.kind));
                n.insert(QStringLiteral("backend"), node.backend);
                n.insert(QStringLiteral("adapter"), node.adapterId);
                n.insert(QStringLiteral("selected"), node.selected);
                n.insert(QStringLiteral("score"), node.autoScore);
                n.insert(QStringLiteral("budgetMiB"),
                    static_cast<qint64>(node.memoryBudgetBytes / (1024ULL * 1024ULL)));
                n.insert(QStringLiteral("inFlight"), node.maxInFlight);
                planArr.push_back(n);
            }
            obj.insert(QStringLiteral("xpuPlan"), planArr);
            const QString path = benchDir.filePath(fileName);
            QFile f(path);
            if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
                f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
                f.close();
                qInfo() << "[RenderQueue] XPU bench record" << path;
            }
        }

        static size_t xpuImageParityHash(const QImage& image)
        {
            if (image.isNull()) {
                return 0;
            }
            size_t h = 1469598103934665603ULL;
            h ^= static_cast<size_t>(image.width());
            h *= 1099511628211ULL;
            h ^= static_cast<size_t>(image.height());
            h *= 1099511628211ULL;
            h ^= static_cast<size_t>(image.format());
            h *= 1099511628211ULL;
            const QImage conv = image.format() == QImage::Format_RGBA8888
                ? image : image.convertToFormat(QImage::Format_RGBA8888);
            const uchar* bits = conv.constBits();
            const size_t bytes = static_cast<size_t>(conv.sizeInBytes());
            // Sample every 16 bytes to keep consumer overhead bounded
            // while still catching CPU/GPU pixel diffs. Tail byte included.
            for (size_t i = 0; i < bytes; i += 16) {
                h ^= static_cast<size_t>(bits[i]);
                h *= 1099511628211ULL;
            }
            if (bytes > 0) {
                h ^= static_cast<size_t>(bits[bytes - 1]);
                h *= 1099511628211ULL;
            }
            return h;
        }

        static size_t xpuImageParityHash(
            const ArtifactCore::ImageF32x4_RGBA& image)
        {
            if (image.isEmpty()) {
                return 0;
            }
            size_t h = 1469598103934665603ULL;
            h ^= static_cast<size_t>(image.width());
            h *= 1099511628211ULL;
            h ^= static_cast<size_t>(image.height());
            h *= 1099511628211ULL;
            h ^= 32u;
            h *= 1099511628211ULL;
            const float* rgba = image.rgba32fData();
            if (!rgba) {
                return 0;
            }
            const auto* bytes = reinterpret_cast<const unsigned char*>(
                rgba);
            const size_t byteCount = static_cast<size_t>(image.width()) *
                static_cast<size_t>(image.height()) * 4u * sizeof(float);
            for (size_t i = 0; i < byteCount; i += 16) {
                h ^= static_cast<size_t>(bytes[i]);
                h *= 1099511628211ULL;
            }
            if (byteCount > 0) {
                h ^= static_cast<size_t>(bytes[byteCount - 1]);
                h *= 1099511628211ULL;
            }
            return h;
        }

        static size_t xpuCombineParityHash(size_t combined, size_t frameHash)
        {
            return combined ^ (frameHash + 0x9e3779b97f4a7c15ULL +
                               (combined << 6) + (combined >> 2));
        }

        // M-RD-13 Phase 3: Cache and Memory Boundaries
        int maxOutputBufferFrames_ = 8;
        size_t maxOutputBufferMemoryBytes_ = 512 * 1024 * 1024; // 512 MB

        // Session Ledger (1-4 Recovery / Diagnostics)
        ArtifactCore::SessionLedger sessionLedger_;

        static RenderBackend parseRenderBackend(const QString& backend)
        {
            const QString value = normalizeRenderBackend(backend);
            if (value == QLatin1String("gpu")) {
                return RenderBackend::GPU;
            }
            if (value == QLatin1String("cpu")) {
                return RenderBackend::CPU;
            }
            return RenderBackend::Auto;
        }

        static QString renderBackendName(RenderBackend backend)
        {
            switch (backend) {
            case RenderBackend::CPU:
                return QStringLiteral("cpu");
            case RenderBackend::GPU:
                return QStringLiteral("gpu");
            case RenderBackend::Auto:
            default:
                return QStringLiteral("auto");
            }
        }

        RenderBackend effectiveRenderBackendForJob(const ArtifactRenderJob& job) const
        {
            const RenderBackend jobBackend = parseRenderBackend(job.renderBackend);
            if (jobBackend != RenderBackend::Auto) {
                return jobBackend;
            }
            return renderBackend_;
        }

        bool usesExternalRenderer(const ArtifactRenderJob& job) const
        {
            return normalizeRenderBackend(job.renderBackend) == QStringLiteral("external");
        }

        QString resolveExternalRendererExecutablePath() const
        {
            const QString exeName =
#if defined(Q_OS_WIN)
                QStringLiteral("artifact-renderer.exe");
#else
                QStringLiteral("artifact-renderer");
#endif
            const QString appDir = QCoreApplication::applicationDirPath();
            const QString currentDir = QDir::currentPath();
            const QStringList candidates = {
                QDir(appDir).filePath(exeName),
                QDir(appDir).filePath(QStringLiteral("../") + exeName),
                QDir(currentDir).filePath(exeName),
                QDir(currentDir).filePath(QStringLiteral("bin/") + exeName)
            };
            for (const QString& candidate : candidates) {
                const QFileInfo info(candidate);
                if (info.exists() && info.isFile()) {
                    return info.absoluteFilePath();
                }
            }
            return exeName;
        }

        QString externalRenderWorkDir(const ArtifactRenderJob& job, int index) const
        {
            QString tempRoot = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
            if (tempRoot.trimmed().isEmpty()) {
                tempRoot = QDir::tempPath();
            }
            const QString safeId = job.compositionId.toString().trimmed().isEmpty()
                ? QStringLiteral("composition")
                : job.compositionId.toString();
            const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
            return QDir(tempRoot).filePath(
                QStringLiteral("ArtifactStudio/external-render/%1_%2_%3")
                    .arg(index)
                    .arg(safeId)
                    .arg(stamp));
        }

        static bool writeJsonDocumentFile(const QString& path, const QJsonObject& object, QString* errorMessage)
        {
            QDir dir(QFileInfo(path).absolutePath());
            if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral("Failed to create external renderer job directory: %1").arg(dir.absolutePath());
                }
                return false;
            }

            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral("Failed to write external renderer job file: %1").arg(path);
                }
                return false;
            }
            file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
            if (!file.commit()) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral("Failed to commit external renderer job file: %1").arg(path);
                }
                return false;
            }
            return true;
        }

        QJsonObject buildExternalRendererJobJson(
            const ArtifactRenderJob& job,
            const QString& workDir,
            QString* summaryPath,
            QString* eventLogPath,
            QString* cancelPath) const
        {
            const QString resolvedSummaryPath = QDir(workDir).filePath(QStringLiteral("summary.json"));
            const QString resolvedEventLogPath = QDir(workDir).filePath(QStringLiteral("events.jsonl"));
            const QString resolvedCancelPath = QDir(workDir).filePath(QStringLiteral("cancel"));
            if (summaryPath) *summaryPath = resolvedSummaryPath;
            if (eventLogPath) *eventLogPath = resolvedEventLogPath;
            if (cancelPath) *cancelPath = resolvedCancelPath;

            QJsonObject composition;
            composition.insert(QStringLiteral("id"), job.compositionId.toString());
            composition.insert(QStringLiteral("name"), job.compositionName);
            composition.insert(QStringLiteral("frameStart"), job.startFrame);
            composition.insert(QStringLiteral("frameEnd"), std::max(job.startFrame + 1, job.endFrame));
            composition.insert(QStringLiteral("fps"), job.frameRate > 0.0 ? job.frameRate : 30.0);

            QJsonObject output;
            output.insert(QStringLiteral("path"), job.outputPath);
            const QString externalFormat = Artifact::deriveContainerFromJob(job);
            output.insert(QStringLiteral("format"), externalFormat.isEmpty()
                ? QStringLiteral("png") : externalFormat);
            output.insert(QStringLiteral("width"), std::max(16, job.resolutionWidth));
            output.insert(QStringLiteral("height"), std::max(16, job.resolutionHeight));

            QJsonObject quality;
            quality.insert(QStringLiteral("preset"), QStringLiteral("draft"));
            const bool cyclesBackend = job.renderBackend.trimmed().compare(
                QStringLiteral("external-cycles"), Qt::CaseInsensitive) == 0;
            quality.insert(QStringLiteral("backend"), cyclesBackend
                ? QStringLiteral("cycles") : QStringLiteral("diagnostic"));

            auto collectCompositionSnapshot = [&](const ArtifactCompositionPtr& composition,
                                                  auto&& self,
                                                  std::vector<QString>& visitedIds) -> QJsonObject {
                if (!composition) {
                    return {};
                }

                const QString compositionId = composition->id().toString();
                if (std::find(visitedIds.begin(), visitedIds.end(), compositionId) != visitedIds.end()) {
                    return {};
                }
                visitedIds.push_back(compositionId);

                QJsonObject snapshotObject = composition->toJson().object();
                QJsonArray externalLayers;
                for (const auto& layer : composition->allLayerRef()) {
                    if (!layer) {
                        continue;
                    }
                    QJsonObject layerObject = layer->toJson();
                    if (const auto camera = ArtifactCore::dynamicPointerCast<ArtifactCameraLayer>(layer)) {
                        layerObject.insert(QStringLiteral("type"), static_cast<int>(LayerType::Camera));
                    } else if (const auto light = ArtifactCore::dynamicPointerCast<ArtifactLightLayer>(layer)) {
                        const auto lightColor = light->color();
                        layerObject.insert(QStringLiteral("type"), static_cast<int>(LayerType::Light));
                        layerObject.insert(QStringLiteral("light.type"), static_cast<int>(light->lightType()));
                        layerObject.insert(QStringLiteral("light.color"), QJsonObject{
                            {QStringLiteral("r"), lightColor.r()},
                            {QStringLiteral("g"), lightColor.g()},
                            {QStringLiteral("b"), lightColor.b()},
                            {QStringLiteral("a"), lightColor.a()}});
                        layerObject.insert(QStringLiteral("light.intensity"),
                                           light->intensity().value);
                        layerObject.insert(QStringLiteral("light.range"), light->range().value);
                        layerObject.insert(QStringLiteral("light.areaWidth"), light->areaWidth().value);
                        layerObject.insert(QStringLiteral("light.areaHeight"), light->areaHeight().value);
                        layerObject.insert(QStringLiteral("light.areaShape"), static_cast<int>(light->areaShape()));
                        layerObject.insert(QStringLiteral("light.coneAngle"), light->coneAngle().value);
                        layerObject.insert(QStringLiteral("light.coneFeather"), light->coneFeather().value);
                        layerObject.insert(QStringLiteral("light.castsShadows"), light->castsShadows());
                    }
                    externalLayers.append(layerObject);
                }
                snapshotObject.insert(QStringLiteral("layers"), externalLayers);
                const QJsonObject componentBake =
                    composition->exportLayerComponentSimulationBake();
                if (!componentBake.isEmpty()) {
                    snapshotObject.insert(
                        QStringLiteral("layerComponentSimulationBake"),
                        componentBake);
                }
                QJsonArray nestedCompositions;
                const auto layers = composition->allLayerRef();
                for (const auto& layer : layers) {
                    const auto precompLayer = ArtifactCore::dynamicPointerCast<ArtifactCompositionLayer>(layer);
                    if (!precompLayer) {
                        continue;
                    }

                    const auto childComposition = precompLayer->sourceComposition();
                    if (!childComposition) {
                        continue;
                    }

                    const QJsonObject childSnapshot = self(childComposition, self, visitedIds);
                    if (!childSnapshot.isEmpty()) {
                        nestedCompositions.append(childSnapshot);
                    }
                }

                snapshotObject.insert(QStringLiteral("compositions"), nestedCompositions);
                return snapshotObject;
            };

            QJsonObject compositionSnapshot;
            if (const ArtifactCompositionPtr composition = resolveComposition(job)) {
                std::vector<QString> visitedIds;
                compositionSnapshot = collectCompositionSnapshot(composition, collectCompositionSnapshot, visitedIds);
            }

            QJsonObject snapshot;
            snapshot.insert(QStringLiteral("composition"), compositionSnapshot);
            snapshot.insert(QStringLiteral("layers"), compositionSnapshot.value(QStringLiteral("layers")).toArray());
            snapshot.insert(QStringLiteral("effects"), QJsonArray{});
            snapshot.insert(QStringLiteral("assets"), QJsonArray{});

            QJsonObject diagnostics;
            diagnostics.insert(QStringLiteral("logLevel"), QStringLiteral("info"));
            diagnostics.insert(QStringLiteral("saveCrashTrace"), true);
            diagnostics.insert(QStringLiteral("cacheMode"), QStringLiteral("resume"));
            diagnostics.insert(QStringLiteral("retryCount"), 1);
            diagnostics.insert(QStringLiteral("cancelFile"), resolvedCancelPath);
            diagnostics.insert(QStringLiteral("summaryFile"), resolvedSummaryPath);
            diagnostics.insert(QStringLiteral("eventLogFile"), resolvedEventLogPath);
            diagnostics.insert(QStringLiteral("jobFile"), QDir(workDir).filePath(QStringLiteral("job.json")));

            QJsonObject root;
            root.insert(QStringLiteral("version"), 1);
            root.insert(QStringLiteral("jobId"), QStringLiteral("render-queue-%1-%2").arg(job.compositionId.toString()).arg(job.startFrame));
            root.insert(QStringLiteral("mode"), QStringLiteral("offline"));
            root.insert(QStringLiteral("composition"), composition);
            root.insert(QStringLiteral("output"), output);
            root.insert(QStringLiteral("quality"), quality);
            root.insert(QStringLiteral("snapshot"), snapshot);
            root.insert(QStringLiteral("diagnostics"), diagnostics);
            return root;
        }

        void applyExternalRendererEvent(int index, const QJsonObject& event)
        {
            const QString eventName = event.value(QStringLiteral("event")).toString();
            if (eventName == QStringLiteral("renderProgress")) {
                const int progress = std::clamp(event.value(QStringLiteral("progress")).toInt(0), 0, 100);
                if (owner_) {
                    QMetaObject::invokeMethod(owner_, [this, index, progress]() {
                        queueManager.setJobProgress(index, progress);
                    }, Qt::QueuedConnection);
                }
            } else if (eventName == QStringLiteral("renderCompleted")) {
                if (owner_) {
                    QMetaObject::invokeMethod(owner_, [this, index]() {
                        queueManager.setJobProgress(index, 100);
                    }, Qt::QueuedConnection);
                }
            }
        }

        void consumeExternalRendererJsonLines(int index, QByteArray* buffer)
        {
            if (!buffer) {
                return;
            }
            for (;;) {
                const int newline = buffer->indexOf('\n');
                if (newline < 0) {
                    break;
                }
                const QByteArray line = buffer->left(newline).trimmed();
                buffer->remove(0, newline + 1);
                if (line.isEmpty()) {
                    continue;
                }
                QJsonParseError parseError;
                const QJsonDocument doc = QJsonDocument::fromJson(line, &parseError);
                if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
                    applyExternalRendererEvent(index, doc.object());
                }
            }
        }

        bool encodeSequenceToVideo(const ArtifactRenderJob& job, const QString& sequenceDir, const QString& finalOutputPath, QString* failureReason)
        {
            const QString ffmpegPath = resolveFfmpegExePath();
            if (ffmpegPath.isEmpty() || ffmpegPath == QStringLiteral("ffmpeg.exe")) {
                if (failureReason) {
                    *failureReason = QStringLiteral("FFmpeg executable not found. Please ensure FFmpeg is installed and in the PATH.");
                }
                return false;
            }

            const QString fpsStr = QString::number(job.frameRate > 0.0 ? job.frameRate : 30.0, 'f', 2);
            const QString inputPattern = QDir(sequenceDir).filePath(
                QStringLiteral("%1_%2%3d.png")
                    .arg(job.compositionId.toString())
                    .arg(QLatin1Char('%'))
                    .arg(std::clamp(job.framePadding, 1, 10)));
            
            QStringList args;
            args << QStringLiteral("-n")
                 << QStringLiteral("-framerate") << fpsStr
                 << QStringLiteral("-i") << inputPattern;

            SequenceVideoOutputOptions outputOptions;
            QStringList outputArguments;
            if (!sequenceVideoOutputOptionsForJob(
                    job, &outputOptions, &outputArguments, failureReason)) {
                return false;
            }

            const QFileInfo destinationInfo(finalOutputPath);
            const QString outputSuffix = destinationInfo.suffix();
            QString temporaryFileName = destinationInfo.completeBaseName() +
                QStringLiteral(".partial-") +
                QUuid::createUuid().toString(QUuid::WithoutBraces);
            if (!outputSuffix.isEmpty()) {
                temporaryFileName += QLatin1Char('.') + outputSuffix;
            }
            const QString temporaryOutputPath =
                destinationInfo.dir().filePath(temporaryFileName);
            args.append(outputArguments);
            args << temporaryOutputPath;

            QProcess process;
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(ffmpegPath, args);
            if (!process.waitForStarted(5000)) {
                QFile::remove(temporaryOutputPath);
                if (failureReason) {
                    *failureReason = QStringLiteral("Failed to start FFmpeg for video encoding.");
                }
                return false;
            }

            if (!process.waitForFinished(-1)) {
                process.kill();
                process.waitForFinished(5000);
                QFile::remove(temporaryOutputPath);
                if (failureReason) {
                    *failureReason = QStringLiteral("FFmpeg encoding timed out or was interrupted.");
                }
                return false;
            }

            if (process.exitCode() != 0) {
                QFile::remove(temporaryOutputPath);
                if (failureReason) {
                    *failureReason = QStringLiteral("FFmpeg encoding failed: %1").arg(QString::fromUtf8(process.readAllStandardOutput()).trimmed());
                }
                return false;
            }

            const QFileInfo temporaryInfo(temporaryOutputPath);
            if (!temporaryInfo.isFile() || temporaryInfo.size() <= 0) {
                QFile::remove(temporaryOutputPath);
                if (failureReason) {
                    *failureReason = QStringLiteral(
                        "FFmpeg reported success without producing a non-empty video file.");
                }
                return false;
            }

            QString backupOutputPath;
            if (QFileInfo::exists(finalOutputPath)) {
                if (job.autoVersionOutput) {
                    QFile::remove(temporaryOutputPath);
                    if (failureReason) {
                        *failureReason = QStringLiteral(
                            "The output path became occupied while encoding; the existing file was preserved.");
                    }
                    return false;
                }
                if (!QFileInfo(finalOutputPath).isFile()) {
                    QFile::remove(temporaryOutputPath);
                    if (failureReason) {
                        *failureReason = QStringLiteral(
                            "The output path exists but is not a regular file.");
                    }
                    return false;
                }
                backupOutputPath = finalOutputPath + QStringLiteral(".backup-") +
                    QUuid::createUuid().toString(QUuid::WithoutBraces);
                QFile existingOutput(finalOutputPath);
                if (!existingOutput.rename(backupOutputPath)) {
                    QFile::remove(temporaryOutputPath);
                    if (failureReason) {
                        *failureReason = QStringLiteral(
                            "Could not preserve the existing output before replacement.");
                    }
                    return false;
                }
            }

            QFile temporaryOutput(temporaryOutputPath);
            if (!temporaryOutput.rename(finalOutputPath)) {
                QString restoreFailure;
                if (!backupOutputPath.isEmpty()) {
                    QFile backupOutput(backupOutputPath);
                    if (!backupOutput.rename(finalOutputPath)) {
                        restoreFailure = QStringLiteral(
                            " The previous output remains at %1.").arg(backupOutputPath);
                    }
                }
                QFile::remove(temporaryOutputPath);
                if (failureReason) {
                    *failureReason = QStringLiteral(
                        "Could not move the completed encode to its output path.%1")
                        .arg(restoreFailure);
                }
                return false;
            }
            if (!backupOutputPath.isEmpty()) {
                QFile::remove(backupOutputPath);
            }

            return true;
        }


        bool runExternalRendererJob(const ArtifactRenderJob& job, int index, QString* failureReason)
        {
            const QString format = Artifact::deriveContainerFromJob(job);
            const bool isImageSequence = (format == QStringLiteral("png") || format == QStringLiteral("exr") || 
                                          format == QStringLiteral("tiff") || format == QStringLiteral("jpeg") || 
                                          format == QStringLiteral("bmp"));

            QString tempSequenceDir;
            QString workDir;
            QString summaryPath;
            QString eventLogPath;
            QString cancelPath;
            QJsonObject jobJson;

            if (!isImageSequence) {
                tempSequenceDir = externalRenderWorkDir(job, index);
                QDir().mkpath(tempSequenceDir);
                
                ArtifactRenderJob tempJob = job;
                tempJob.outputPath = tempSequenceDir;
                tempJob.outputFormat = QStringLiteral("png");
                
                jobJson = buildExternalRendererJobJson(tempJob, tempSequenceDir, &summaryPath, &eventLogPath, &cancelPath);
                workDir = tempSequenceDir;
            } else {
                workDir = externalRenderWorkDir(job, index);
                jobJson = buildExternalRendererJobJson(job, workDir, &summaryPath, &eventLogPath, &cancelPath);
            }
            const QString jobPath = QDir(workDir).filePath(QStringLiteral("job.json"));
            if (!writeJsonDocumentFile(jobPath, jobJson, failureReason)) {
                if (!tempSequenceDir.isEmpty()) {
                    QDir(tempSequenceDir).removeRecursively();
                }
                return false;
            }

            QProcess process;
            process.setProcessChannelMode(QProcess::SeparateChannels);
            QStringList args;
            args << QStringLiteral("--job") << jobPath;

            const QString executable = resolveExternalRendererExecutablePath();
            process.start(executable, args);
            if (!process.waitForStarted(10000)) {
                if (failureReason) {
                    *failureReason = QStringLiteral("Failed to start external renderer: %1").arg(executable);
                }
                if (!tempSequenceDir.isEmpty()) {
                    QDir(tempSequenceDir).removeRecursively();
                }
                return false;
            }

            QByteArray stdoutBuffer;
            QByteArray stderrBuffer;
            auto consumeOutput = [&]() {
                stdoutBuffer.append(process.readAllStandardOutput());
                stderrBuffer.append(process.readAllStandardError());
                consumeExternalRendererJsonLines(index, &stdoutBuffer);
                consumeExternalRendererJsonLines(index, &stderrBuffer);
            };

            while (!process.waitForFinished(100)) {
                consumeOutput();
                if (shutdownRequested_.load(std::memory_order_acquire) ||
                    queueManager.getJob(index).status != ArtifactRenderJob::Status::Rendering) {
                    QFile cancelFile(cancelPath);
                    if (cancelFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                        cancelFile.write("cancel\n");
                    }
                    if (!process.waitForFinished(3000)) {
                        process.terminate();
                        if (!process.waitForFinished(3000)) {
                            process.kill();
                            process.waitForFinished(3000);
                        }
                    }
                    if (failureReason) {
                        *failureReason = QStringLiteral("External rendering cancelled");
                    }
                    if (!tempSequenceDir.isEmpty()) {
                        QDir(tempSequenceDir).removeRecursively();
                    }
                    return false;
                }
            }
            consumeOutput();
            consumeExternalRendererJsonLines(index, &stdoutBuffer);
            consumeExternalRendererJsonLines(index, &stderrBuffer);

            if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
                if (failureReason) {
                    const QString stderrText = QString::fromUtf8(stderrBuffer).trimmed();
                    *failureReason = stderrText.isEmpty()
                        ? QStringLiteral("External renderer failed with exit code %1").arg(process.exitCode())
                        : stderrText;
                }
                if (!tempSequenceDir.isEmpty()) {
                    QDir(tempSequenceDir).removeRecursively();
                }
                return false;
            }

            QFile summaryFile(summaryPath);
            constexpr qint64 kMaxExternalRendererSummaryBytes = 16LL * 1024LL * 1024LL;
            if (summaryFile.size() > 0 &&
                summaryFile.size() <= kMaxExternalRendererSummaryBytes &&
                summaryFile.open(QIODevice::ReadOnly)) {
                QJsonParseError parseError;
                const QJsonDocument summaryDoc = QJsonDocument::fromJson(summaryFile.readAll(), &parseError);
                if (parseError.error == QJsonParseError::NoError && summaryDoc.isObject()) {
                    applyExternalRendererEvent(index, summaryDoc.object());
                }
            }

            
            if (!isImageSequence) {
                // All queue start paths resolve the destination before rendering.
                // Keep that path stable here; re-versioning after the external
                // render would make the recorded job path disagree with its output.
                const QString videoTarget = job.outputPath.trimmed();
                if (!encodeSequenceToVideo(job, tempSequenceDir, videoTarget, failureReason)) {
                    QDir(tempSequenceDir).removeRecursively();
                    return false;
                }
                QDir(tempSequenceDir).removeRecursively();
            }

            return true;
        }

        bool ensureGpuRendererInitialized(
            int width, int height, bool highPrecisionBeautyOutput,
            QString* failureReason)
        {
            if (!gpuRenderer_) {
                gpuRenderer_ = std::make_unique<ArtifactIRenderer>();
            }
            if (gpuRenderer_->isInitialized() &&
                gpuRendererWidth_ == width &&
                gpuRendererHeight_ == height &&
                gpuRendererFloatOutput_ == highPrecisionBeautyOutput) {
                return true;
            }
            if (gpuRenderer_->isInitialized()) {
                gpuMattePipeline_.reset();
                gpuRenderer_->destroy();
            }
            gpuRenderer_->initializeHeadless(
                width, height,
                highPrecisionBeautyOutput
                    ? ArtifactIRenderer::HeadlessOutputPrecision::LinearFloat32
                    : ArtifactIRenderer::HeadlessOutputPrecision::Sdr8);
            if (!gpuRenderer_->isInitialized()) {
                if (failureReason) {
                    *failureReason = QStringLiteral("Failed to initialize GPU renderer");
                }
                gpuRenderer_->destroy();
                return false;
            }
            gpuRendererWidth_ = width;
            gpuRendererHeight_ = height;
            gpuRendererFloatOutput_ = highPrecisionBeautyOutput;
            return true;
        }

        bool shouldIncludeIntegratedGpuWorkers() const
        {
            // Canonical: ARTIFACT_XPU_INCLUDE_INTEGRATED. Legacy alias:
            // ARTIFACT_MULTI_GPU_INCLUDE_INTEGRATED. Only igpu=full may enter
            // final-frame workers; igpu=assist is a reservation for consumer
            // offload and must not be dispatched as a full renderer.
            if (xpuIgpuRole() != QLatin1String("full")) {
                return false;
            }
            const auto parsed = parseXpuBool(xpuIncludeIntegratedSetting());
            return !parsed.has_value() || *parsed;
        }

        static QVariant xpuIncludeIntegratedSetting()
        {
            static const QVariant setting = xpuStartupOverride(
                "ARTIFACT_XPU_INCLUDE_INTEGRATED",
                "RenderQueue/XpuIncludeIntegrated",
                "ARTIFACT_MULTI_GPU_INCLUDE_INTEGRATED");
            return setting;
        }

        std::vector<int> resolveFrameParallelD3D12AdapterIds(
            const std::vector<XpuNodeDesc>& plan,
            size_t requiredFrameBytes = 0) const
        {
            std::vector<int> adapterIds;
            // Preserve the active renderer's adapter when the shared worker
            // budget can admit only a subset of the available devices.
            for (int selectionPass = 0; selectionPass < 2; ++selectionPass) {
                const bool selectedPass = selectionPass == 0;
                for (const auto& node : plan) {
                    if (node.selected != selectedPass ||
                        node.kind != XpuNodeDesc::Kind::GpuFull ||
                        node.backend.compare(
                            QStringLiteral("d3d12"), Qt::CaseInsensitive) != 0) {
                        continue;
                    }
                    // The selected adapter is already hosting the primary
                    // renderer. Additional adapters need enough known
                    // local/unified memory for one bounded frame.
                    if (requiredFrameBytes > 0 && !node.selected &&
                        node.memoryBudgetBytes > 0 &&
                        node.memoryBudgetBytes < requiredFrameBytes) {
                        qWarning() << "[RenderQueue] XPU adapter skipped by frame memory budget"
                                   << "adapterId=" << node.adapterId
                                   << "budgetBytes=" << node.memoryBudgetBytes
                                   << "requiredBytes=" << requiredFrameBytes;
                        continue;
                    }
                    adapterIds.push_back(node.adapterId);
                }
            }
            return adapterIds;
        }

        static bool xpuPlanHasSelectedFullGpu(
            const std::vector<XpuNodeDesc>& plan)
        {
            return std::any_of(plan.begin(), plan.end(), [](const auto& node) {
                return node.selected &&
                    node.kind == XpuNodeDesc::Kind::GpuFull;
            });
        }

        bool ensureWorkerRendererInitialized(
            GpuFinalWorker& worker, int width, int height, int adapterId,
            bool highPrecisionBeautyOutput,
            QString* failureReason)
        {
            // Diligent device creation is serialized; each completed worker
            // then owns its renderer and immediate context exclusively.
            static std::mutex deviceCreationMutex;
            std::lock_guard<std::mutex> creationLock(deviceCreationMutex);
            if (!worker.renderer) {
                worker.renderer = std::make_unique<ArtifactIRenderer>();
            }
            worker.renderer->initializeHeadlessWithAdapter(
                width, height, adapterId,
                highPrecisionBeautyOutput
                    ? ArtifactIRenderer::HeadlessOutputPrecision::LinearFloat32
                    : ArtifactIRenderer::HeadlessOutputPrecision::Sdr8);
            if (!worker.renderer->isInitialized()) {
                if (failureReason) {
                    *failureReason = QStringLiteral(
                        "Failed to initialize GPU worker renderer (adapterId=%1)")
                        .arg(adapterId);
                }
                return false;
            }

            worker.rendererWidth = width;
            worker.rendererHeight = height;
            worker.adapterId = adapterId;
            worker.backend = QStringLiteral("d3d12");
            worker.textureCache = std::make_unique<GPUTextureCacheManager>();
            worker.textureCache->setDevice(
                worker.renderer->device(), worker.renderer->immediateContext());
            // Match the preview cache policy: hidden resources retire gradually
            // instead of staying resident for the whole render job.
            worker.textureCache->setResourceExpirationFrames(600);
            worker.textureCache->setMaxExpiredEvictionsPerFrame(8);
            worker.matteResourcePool =
                std::make_unique<GpuMatteResourcePool>(worker.renderer.get());
            return true;
        }

        bool renderSingleFrameOnWorker(
            GpuFinalWorker& worker, const FrameRenderSnapshot& snapTemplate,
            int frameNumber, FrameRenderOutput& output, QString& failureReason)
        {
            if (!worker.renderer || !worker.renderer->isInitialized() ||
                !worker.composition) {
                failureReason = QStringLiteral(
                    "GPU worker not initialized (frame %1)").arg(frameNumber);
                return false;
            }

            FrameRenderSnapshot snap = snapTemplate;
            snap.frameNumber = frameNumber;
            snap.composition = worker.composition;
            snap.compositionIsIsolated = true;
            snap.gpuSurfaceCache = &worker.surfaceCache;
            snap.gpuTextureCacheManager = worker.textureCache.get();
            snap.gpuMatteResourcePool = worker.matteResourcePool.get();
            snap.gpuRevealPipeline = &worker.revealPipeline;
            snap.gpuMotionBlurPass = &worker.motionBlurPass;
            return renderSingleFrameNoLock(
                worker.renderer.get(), &worker.mattePipeline,
                worker.rendererWidth, worker.rendererHeight,
                snap, output, failureReason);
        }

        QString resolveDummyOutputPath(const ArtifactRenderJob& job, int index) const {
            QString target = job.outputPath.trimmed();
            const QString safeName = job.compositionName.trimmed().isEmpty()
                ? QStringLiteral("Composition")
                : job.compositionName.trimmed();
            const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
            const QString fileName = QStringLiteral("%1_%2_%3.png").arg(safeName).arg(index + 1).arg(stamp);

            if (target.isEmpty()) {
                QString desktop = QStandardPaths::writableLocation(
                    QStandardPaths::DesktopLocation);
                if (desktop.trimmed().isEmpty()) desktop = QDir::homePath();
                return QDir(desktop).filePath(fileName);
            }

            QFileInfo info(target);
            if (info.isDir()) {
                return QDir(info.absoluteFilePath()).filePath(fileName);
            }

            QString dir = info.absolutePath();
            if (dir.isEmpty()) {
                dir = QStandardPaths::writableLocation(
                    QStandardPaths::DesktopLocation);
                if (dir.trimmed().isEmpty()) dir = QDir::homePath();
            }
            QString base = info.completeBaseName();
            if (base.isEmpty()) {
                base = QStringLiteral("render");
            }
            return QDir(dir).filePath(base + QStringLiteral(".png"));
        }

        QImage renderSingleFrameDummy(const ArtifactRenderJob& job, int frameNumber) const {
            const int width = std::max(16, job.resolutionWidth);
            const int height = std::max(16, job.resolutionHeight);
            QImage background(width, height, QImage::Format_ARGB32_Premultiplied);
            background.fill(QColor(24, 26, 30, 255));
            {
                QPainter painter(&background);
                painter.setRenderHint(QPainter::Antialiasing, true);
                painter.fillRect(QRect(0, 0, width, height), QColor(32, 36, 42));
            }

            QImage foreground(width, height, QImage::Format_ARGB32_Premultiplied);
            foreground.fill(Qt::transparent);
            {
                QPainter painter(&foreground);
                painter.setRenderHint(QPainter::Antialiasing, true);
                painter.fillRect(QRect(width / 16, height / 8, width * 7 / 8, height * 3 / 4), QColor(64, 84, 132, 220));
                painter.setPen(QColor(230, 230, 230));
                painter.drawText(QRect(0, 0, width, height / 3),
                                 Qt::AlignCenter,
                                 QStringLiteral("Artifact Dummy Render"));
                painter.drawText(QRect(0, height / 3, width, height / 3),
                                 Qt::AlignCenter,
                                 QStringLiteral("Comp: %1").arg(job.compositionName));
                painter.drawText(QRect(0, (height * 2) / 3, width, height / 3),
                                 Qt::AlignCenter,
                                 QStringLiteral("Frame: %1").arg(frameNumber));
            }

            QImage overlay(width, height, QImage::Format_ARGB32_Premultiplied);
            overlay.fill(Qt::transparent);
            {
                QPainter painter(&overlay);
                painter.setRenderHint(QPainter::Antialiasing, true);
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(255, 190, 90, 180));
                // Animate the ellipse based on frame number
                const int animOffset = (frameNumber * 5) % (width / 2);
                painter.drawEllipse(QRect(width * 3 / 5 - animOffset, height / 8, width / 4, height / 4));
            }

            SoftwareRender::CompositeRequest request;
            request.background = background;
            request.foreground = foreground;
            request.overlay = overlay;
            request.outputSize = QSize(width, height);
            request.backend = SoftwareRender::CompositeBackend::OpenCV;
            request.blendMode = ArtifactCore::BlendMode::Screen;
            request.cvEffect = SoftwareRender::CvEffectMode::None;
            request.overlayOpacity = 0.70f;
            request.overlayOffset = QPointF(job.overlayOffsetX, job.overlayOffsetY);
            request.overlayScale = job.overlayScale;
            request.overlayRotationDeg = job.overlayRotationDeg;
            request.useForeground = true;

            return SoftwareRender::compose(request);
        }

        QColor toQColor(const ArtifactCore::FloatColor& color, const float alphaScale = 1.0f) const
        {
            return QColor::fromRgbF(
                std::clamp(color.r(), 0.0f, 1.0f),
                std::clamp(color.g(), 0.0f, 1.0f),
                std::clamp(color.b(), 0.0f, 1.0f),
                std::clamp(color.a() * alphaScale, 0.0f, 1.0f));
        }

        QPainter::CompositionMode compositionModeForLayer(const ArtifactAbstractLayerPtr& layer) const
        {
            const auto blend = ArtifactCore::toBlendMode(layer ? layer->layerBlendType() : LAYER_BLEND_TYPE::BLEND_NORMAL);
            return SoftwareRender::qPainterCompositionMode(blend);
        }

        QSize safeLayerSize(const ArtifactAbstractLayerPtr& layer, const QSize& fallback = QSize(320, 180)) const
        {
            if (!layer) {
                return fallback;
            }
            if (const auto mpmSandLayer =
                    ArtifactCore::dynamicPointerCast<ArtifactMpmSand2DLayer>(layer)) {
                const QRectF bounds = mpmSandLayer->particleRenderBounds();
                if (bounds.isValid() && !bounds.isEmpty()) {
                    constexpr double kMaximumMpmSurfaceDimension = 4096.0;
                    constexpr double kMaximumMpmSurfacePixels =
                        4.0 * 1024.0 * 1024.0;
                    const double width = bounds.width();
                    const double height = bounds.height();
                    if (!std::isfinite(width) || !std::isfinite(height) ||
                        width <= 0.0 || height <= 0.0) {
                        return QSize(16, 16);
                    }
                    const double areaScale = width >
                            kMaximumMpmSurfacePixels / height
                        ? std::sqrt(kMaximumMpmSurfacePixels / width / height)
                        : 1.0;
                    const double scale = std::min({
                        1.0,
                        kMaximumMpmSurfaceDimension / width,
                        kMaximumMpmSurfaceDimension / height,
                        areaScale});
                    return QSize(
                        std::max(16, static_cast<int>(std::ceil(width * scale))),
                        std::max(16, static_cast<int>(std::ceil(height * scale))));
                }
            }
            // SolidImage は sourceSize() が 0 を返すため localBounds() から取得
            if (ArtifactCore::dynamicPointerCast<ArtifactSolidImageLayer>(layer)) {
                const auto bounds = layer->localBounds();
                if (bounds.isValid() && bounds.width() > 0 && bounds.height() > 0) {
                    return QSize(
                        std::max(16, static_cast<int>(std::ceil(bounds.width()))),
                        std::max(16, static_cast<int>(std::ceil(bounds.height()))));
                }
            }
            const auto source = layer->sourceSize();
            const int w = source.width > 0 ? source.width : fallback.width();
            const int h = source.height > 0 ? source.height : fallback.height();
            return QSize(std::max(16, w), std::max(16, h));
        }

        QImage renderTextLayerSurface(const ArtifactCore::SharedPtr<ArtifactTextLayer>& textLayer, const QSize& size) const
        {
            if (!textLayer) {
                return {};
            }
            (void)size;
            return textLayer->toQImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        }

        QImage renderVideoLayerSurface(const ArtifactCore::SharedPtr<ArtifactVideoLayer>& videoLayer, const QSize& size) const
        {
            if (!videoLayer) {
                return {};
            }
            QImage frame = videoLayer->currentFrameToQImage();
            if (!frame.isNull()) {
                return frame.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            }

            QImage placeholder(size, QImage::Format_ARGB32_Premultiplied);
            placeholder.fill(QColor(28, 32, 38));
            QPainter p(&placeholder);
            p.setPen(QColor(220, 226, 234));
            p.drawText(placeholder.rect(), Qt::AlignCenter, QStringLiteral("Video frame unavailable"));
            return placeholder;
        }

        QImage renderLayerSurface(const ArtifactAbstractLayerPtr& layer,
                                  const QMatrix4x4* cameraView = nullptr,
                                  const QMatrix4x4* cameraProjection = nullptr,
                                  const QSize& compositionSize = {},
                                  QRectF* outLocalBounds = nullptr,
                                  bool* outCompositionSpace = nullptr) const
        {
            if (!layer) {
                return {};
            }
            const QSize layerSize = safeLayerSize(layer);
            if (outLocalBounds) *outLocalBounds = {};
            if (outCompositionSpace) *outCompositionSpace = false;
            // Camera layers supply the projection and have no color surface.
            if (dynamic_cast<const ArtifactCameraLayer*>(layer.get())) return {};
            const auto includeFluidSmoke = [&layer](QImage surface) {
                if (!surface.isNull() && layer->hasFluidSmokeComponent()) {
                    layer->compositeFluidSmokeSoftwareSurface(surface);
                }
                return surface;
            };
            if (const auto imageLayer = ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer)) {
                const QImage image = imageLayer->toQImage();
                if (!image.isNull()) {
                    return includeFluidSmoke(
                        image.convertToFormat(QImage::Format_ARGB32_Premultiplied));
                }
            }

            if (const auto svgLayer = ArtifactCore::dynamicPointerCast<ArtifactSvgLayer>(layer)) {
                const QImage image = svgLayer->toQImage();
                if (!image.isNull()) {
                    return includeFluidSmoke(
                        image.convertToFormat(QImage::Format_ARGB32_Premultiplied));
                }
            }

            if (const auto solidLayer = ArtifactCore::dynamicPointerCast<ArtifactSolidImageLayer>(layer)) {
                QImage image(layerSize, QImage::Format_ARGB32_Premultiplied);
                image.fill(toQColor(solidLayer->color()));
                return includeFluidSmoke(std::move(image));
            }

            if (const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer)) {
                return includeFluidSmoke(renderTextLayerSurface(textLayer, layerSize));
            }

            if (const auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
                return includeFluidSmoke(renderVideoLayerSurface(videoLayer, layerSize));
            }

            if (const auto shapeLayer = ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(layer)) {
                const QImage image = shapeLayer->toQImage();
                if (!image.isNull()) {
                    return includeFluidSmoke(
                        image.convertToFormat(QImage::Format_ARGB32_Premultiplied));
                }
            }

            if (const auto particleLayer =
                    ArtifactCore::dynamicPointerCast<ArtifactParticleLayer>(layer)) {
                const int64_t targetFrame = particleLayer->currentFrame();
                particleLayer->goToFrame(targetFrame);
                QImage surface;
                const bool cacheHit =
                    particleLayer->getCachedFrame(targetFrame, surface) &&
                    surface.size() == layerSize;
                if (!cacheHit) {
                    float fps = 30.0f;
                    if (auto* composition = static_cast<ArtifactAbstractComposition*>(
                            particleLayer->composition())) {
                        fps = std::max(
                            0.001f, composition->frameRate().framerate());
                    }
                    surface = particleLayer->renderFrame(
                        layerSize.width(), layerSize.height(),
                        static_cast<float>(targetFrame) / fps);
                }
                if (!surface.isNull()) {
                    if (outLocalBounds) {
                        *outLocalBounds = QRectF(
                            0.0, 0.0, surface.width(), surface.height());
                    }
                    return includeFluidSmoke(surface.convertToFormat(
                        QImage::Format_ARGB32_Premultiplied));
                }
            }

            // The CPU render queue keeps a deliberately small 3D fallback: fixed or
            // imported meshes are rasterized flat-shaded with the active camera.
            // Material graphs, textures, lighting, and skinning remain GPU-only.
            if (const auto modelLayer = ArtifactCore::dynamicPointerCast<Artifact3DLayer>(layer)) {
                if (cameraView && cameraProjection &&
                    modelLayer->renderMode() == ModelRenderMode::Solid &&
                    !modelLayer->hasTransparentMaterial()) {
                    SoftwareRender::FlatMeshRasterRequest request;
                    request.mesh = &modelLayer->mesh();
                    const double fps = modelLayer->compositionFrameRate();
                    const auto time = ArtifactCore::RationalTime::fromSeconds(
                        modelLayer->currentFrame() / (std::isfinite(fps) && fps > 0.0 ? fps : 30.0));
                    request.modelMatrix = modelLayer->getGlobalTransform4x4At(time);
                    request.viewMatrix = *cameraView;
                    request.projectionMatrix = *cameraProjection;
                    request.outputSize = compositionSize.isValid() ? compositionSize : layerSize;
                    request.baseColor = modelLayer->material().baseColor();
                    request.opacity = 1.0f;
                    const QImage raster = SoftwareRender::rasterizeFlatMesh(request);
                    if (!raster.isNull()) {
                        if (outCompositionSpace) *outCompositionSpace = true;
                        return includeFluidSmoke(raster);
                    }
                }
            }

            if (const auto mpmSandLayer =
                    ArtifactCore::dynamicPointerCast<ArtifactMpmSand2DLayer>(layer)) {
                const QImage surface = mpmSandLayer->getSoftwareRenderSurface(
                    layerSize.width(), layerSize.height(), outLocalBounds);
                if (!surface.isNull()) return includeFluidSmoke(surface);
            }

            QImage fallback = layer->getThumbnail(layerSize.width(), layerSize.height());
            if (!fallback.isNull()) {
                return includeFluidSmoke(
                    fallback.convertToFormat(QImage::Format_ARGB32_Premultiplied));
            }

            return {};
        }

        ArtifactCompositionPtr resolveComposition(const ArtifactRenderJob& job) const
        {
            if (job.compositionId == ArtifactCore::CompositionID::Nil()) {
                return {};
            }
            const auto found = ArtifactProjectManager::getInstance().findComposition(job.compositionId);
            if (!found.success) {
                return {};
            }
            return found.ptr.lock();
        }

        ArtifactCompositionPtr cloneCompositionSnapshot(const ArtifactCompositionPtr& composition) const
        {
            if (!composition) {
                return {};
            }
            // Export before constructing the clone: loading a composition
            // with physics can register a world in PhysicsSystem and clear
            // timeline caches. Keep the source bake before that side effect.
            QJsonObject componentBake =
                composition->exportLayerComponentSimulationBake();
            QJsonObject snapshotObject = composition->toJson().object();
            // Composition-owned rigid worlds are keyed by CompositionID in
            // PhysicsSystem. A render clone that reuses the source ID would
            // replace the live composition's Box2D/3D worlds while it loads.
            // Give each render snapshot its own runtime identity; LayerIDs
            // remain authored identities so the baked body records still
            // match the clone's topology.
            const QString renderCloneId =
                ArtifactCore::CompositionID().toString();
            snapshotObject.insert(QStringLiteral("id"), renderCloneId);
            const QJsonDocument snapshotDoc(snapshotObject);
            auto clone = ArtifactAbstractComposition::fromJson(snapshotDoc);
            if (clone) {
                // Video layers reopen their source asynchronously from fromJson().
                // Render queue snapshots are created on the render worker thread,
                // which does not run a regular Qt event loop. Pump that thread's
                // queued open completions before a frame is rendered, otherwise
                // drawLayerForCompositionView() sees an unloaded layer and emits
                // a valid but black video frame.
                QElapsedTimer videoLoadTimeout;
                videoLoadTimeout.start();
                const auto allVideoLayersLoaded = [&clone]() {
                    for (const auto& layer : clone->allLayerRef()) {
                        const auto videoLayer =
                            ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
                        if (videoLayer && !videoLayer->isLoaded()) {
                            return false;
                        }
                    }
                    return true;
                };
                while (!allVideoLayersLoaded() &&
                       videoLoadTimeout.elapsed() < 15000) {
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
                    QThread::msleep(1);
                }
                if (!allVideoLayersLoaded()) {
                    qWarning() << "[RenderQueue] Timed out opening video sources in render snapshot"
                               << "timeoutMs=" << videoLoadTimeout.elapsed();
                    return {};
                }

                if (!componentBake.isEmpty()) {
                    QJsonObject cloneComponentBake = componentBake;
                    cloneComponentBake.insert(
                        QStringLiteral("compositionId"),
                        clone->id().toString());
                    if (!clone->importLayerComponentSimulationBake(
                            cloneComponentBake)) {
                        // A rejected bake can fail after the clone has begun
                        // restoring component state. Clear that partial state
                        // so the frame job's deterministic replay starts from
                        // the authored simulation baseline.
                        clone->resetLayerComponentSimulation();
                    }
                }
            }
            return clone;
        }

        // XPU P0: clone→renderSingleFrame の pixel 一致を簡易検証（opt-in）。
        // ARTIFACT_XPU_CLONE_CHECK=on で job 先頭フレームのみ software path で比較。
        static bool xpuCloneCheckEnabled()
        {
            static const QVariant direct = xpuStartupOverride(
                "ARTIFACT_XPU_CLONE_CHECK", "RenderQueue/XpuCloneCheck");
            if (direct.isValid()) {
                return parseXpuBool(direct).value_or(false);
            }
            return xpuSpecString().toLower().contains(
                QStringLiteral("clonecheck=on"));
        }

        bool verifyCloneParityForJob(const ArtifactRenderJob& job,
            const ArtifactCompositionPtr& composition, int frameNumber,
            QString* outReason) const
        {
            auto clone = cloneCompositionSnapshot(composition);
            if (!clone || !composition) {
                if (outReason) *outReason = QStringLiteral("clone failed");
                return false;
            }
            // Software path のみで比較（GPU parity は M-IR 領域）。
            const QImage a = renderSingleFrameComposition(job, composition, frameNumber);
            const QImage b = renderSingleFrameComposition(job, clone, frameNumber);
            if (a.isNull() || b.isNull()) {
                if (outReason) *outReason = QStringLiteral("render null");
                return false;
            }
            if (a.size() != b.size() || a.format() != b.format()) {
                if (outReason) *outReason = QStringLiteral("size/format mismatch");
                return false;
            }
            const size_t ha = xpuImageParityHash(a);
            const size_t hb = xpuImageParityHash(b);
            const bool ok = ha == hb;
            if (!ok && outReason) {
                *outReason = QStringLiteral("hash mismatch %1 vs %2")
                    .arg(QString::number(ha, 16), QString::number(hb, 16));
            }
            return ok;
        }

        QImage renderSingleFrameComposition(
            const ArtifactRenderJob& job,
            const ArtifactCompositionPtr& composition, int frameNumber,
            bool useRigid2DBake = false) const
        {
            if (!composition) {
                return renderSingleFrameDummy(job, frameNumber);
            }

            const bool reuseComponentFrame =
                composition->hasAuthoritativeLayerComponentSimulation() &&
                composition->framePosition().framePosition() == frameNumber &&
                composition->hasLayerComponentSimulationSnapshot(frameNumber);
            composition->goToFrame(frameNumber);
            if (!reuseComponentFrame) {
                composition->evaluateLayerComponentSimulation(
                    ArtifactCore::FramePosition(frameNumber), false);
            }
            if (useRigid2DBake &&
                !composition->restoreRigidBody2DBakeFrame(frameNumber)) {
                return {};
            }
            const QSize compSize = composition->effectiveCompositionSize();
            const int compW = std::max(16, compSize.width());
            const int compH = std::max(16, compSize.height());
            // RGBA8888 で直接作成（ARGB→RGBA 変換の問題を回避）
            QImage canvas(QSize(compW, compH), QImage::Format_RGBA8888);
            canvas.fill(toQColor(composition->backgroundColor()));

            QPainter painter(&canvas);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

            const ArtifactCore::FramePosition currentPos(frameNumber);
            static thread_local ArtifactCore::ArtifactArray<
                CompositionTimelineTransitionEvaluation> transitionEvaluations;
            const auto requiredTransitionCapacity = static_cast<std::size_t>(
                composition->timelineTransitionCount());
            if (transitionEvaluations.capacity() < requiredTransitionCapacity) {
                transitionEvaluations.reserve(requiredTransitionCapacity);
            }
            static thread_local ArtifactCore::ArtifactArray<
                CompositionTimelineTransitionDrawStep> transitionDrawSteps;
            const auto requiredDrawStepCapacity =
                static_cast<std::size_t>(composition->allLayerRef().size()) +
                requiredTransitionCapacity;
            if (transitionDrawSteps.capacity() < requiredDrawStepCapacity) {
                transitionDrawSteps.reserve(requiredDrawStepCapacity);
            }
            composition->buildTimelineTransitionDrawPlan(
                frameNumber, transitionEvaluations, transitionDrawSteps);
            const auto& layers = composition->allLayerRef();
            struct TransitionSourceSurface {
                QImage image;
                QRectF localBounds;
                ArtifactAbstractLayer* layer = nullptr;
            };
            std::array<TransitionSourceSurface, 2> transitionSourceSurfaces;
            int capturedTransitionIndex = -1;
            constexpr int transitionTileSize = 256;
            static thread_local cv::Mat transitionLeftTile;
            static thread_local cv::Mat transitionRightTile;
            transitionLeftTile.create(transitionTileSize, transitionTileSize, CV_8UC4);
            transitionRightTile.create(transitionTileSize, transitionTileSize, CV_8UC4);
            const ArtifactCameraLayer* activeCamera = nullptr;
            for (const auto& layer : layers) {
                const auto camera = ArtifactCore::dynamicPointerCast<ArtifactCameraLayer>(layer);
                if (camera && camera->isActiveCamera() &&
                    (!activeCamera || camera->cameraPriority() > activeCamera->cameraPriority())) {
                    activeCamera = camera.get();
                }
            }
            QMatrix4x4 cameraView;
            QMatrix4x4 cameraProjection;
            if (activeCamera) {
                cameraView = activeCamera->viewMatrix();
                cameraProjection = activeCamera->projectionMatrix(
                    static_cast<float>(compW) / static_cast<float>(compH));
            }
            const bool hasSoloLayer = std::any_of(
                layers.begin(), layers.end(), [](const auto& layer) {
                    return layer && layer->isSolo();
                });
            const auto shouldRenderLayer = [&job, hasSoloLayer](const auto& layer) {
                if (!layer) return false;
                const auto layerId = layer->id();
                if (job.layerBlacklist.contains(layerId) ||
                    (job.excludeGuideLayers && layer->isGuide())) return false;
                if (job.excludeAdjustmentLayers && layer->isAdjustmentLayer()) {
                    return false;
                }
                switch (job.layerFilterMode) {
                case ArtifactRenderJob::LayerFilterMode::All:
                    return true;
                case ArtifactRenderJob::LayerFilterMode::Selected:
                    return job.layerWhitelist.contains(layerId);
                case ArtifactRenderJob::LayerFilterMode::Custom:
                    return job.layerWhitelist.isEmpty() ||
                           job.layerWhitelist.contains(layerId);
                case ArtifactRenderJob::LayerFilterMode::Solo:
                    return !hasSoloLayer || layer->isSolo();
                case ArtifactRenderJob::LayerFilterMode::Visible:
                    return layer->isVisible();
                }
                return true;
            };
            QHash<ArtifactCore::Id, QImage> softwareMatteSources;
            for (const auto& layer : layers) {
                if (!layer) {
                    continue;
                }
                for (const auto& matteRef : layer->matteReferences()) {
                    if (!matteRef.enabled || matteRef.sourceLayerId.isNil() ||
                        matteRef.sourceLayerId == layer->id() ||
                        softwareMatteSources.contains(matteRef.sourceLayerId)) {
                        continue;
                    }
                    const auto sourceLayer = composition->layerById(
                        matteRef.sourceLayerId);
                    if (sourceLayer) {
                        if (const auto imageLayer =
                                ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(sourceLayer);
                            imageLayer && !imageLayer->sourcePath().trimmed().isEmpty() &&
                            (imageLayer->sourceAssetId().isNull() ||
                             imageLayer->sourceVersion() == 0)) {
                            continue;
                        }
                        sourceLayer->goToFrame(frameNumber);
                        const QImage source = renderLayerSurface(
                            sourceLayer, activeCamera ? &cameraView : nullptr,
                            activeCamera ? &cameraProjection : nullptr, QSize(compW, compH));
                        if (!source.isNull()) {
                            softwareMatteSources.insert(matteRef.sourceLayerId, source);
                        }
                    } else {
                        const QImage source = resolveProjectRenderInputImage(
                            matteRef.sourceLayerId, frameNumber);
                        if (!source.isNull()) {
                            softwareMatteSources.insert(matteRef.sourceLayerId, source);
                        }
                    }
                }
            }

            for (const auto& drawStep : transitionDrawSteps) {
                if (drawStep.kind ==
                    CompositionTimelineTransitionDrawStep::Kind::TransitionComposite) {
                    if (drawStep.evaluationIndex < 0 ||
                        drawStep.evaluationIndex >=
                            static_cast<qint32>(transitionEvaluations.size()) ||
                        capturedTransitionIndex != drawStep.evaluationIndex) {
                        continue;
                    }
                    const auto& evaluation =
                        transitionEvaluations[drawStep.evaluationIndex];
                    const auto& leftSource = transitionSourceSurfaces[0];
                    const auto& rightSource = transitionSourceSurfaces[1];
                    if (!leftSource.layer || !rightSource.layer) {
                        transitionSourceSurfaces = {};
                        capturedTransitionIndex = -1;
                        continue;
                    }

                    const auto makeSourceToComposition = [](
                        const TransitionSourceSurface& source) {
                        const auto bounds = source.localBounds;
                        const auto& transform = source.layer->getGlobalTransform();
                        const double scaleX = source.image.width() > 0
                            ? bounds.width() / source.image.width() : 1.0;
                        const double scaleY = source.image.height() > 0
                            ? bounds.height() / source.image.height() : 1.0;
                        const cv::Matx23d sourceToComposition(
                            transform.m11() * scaleX,
                            transform.m21() * scaleY,
                            transform.m11() * bounds.x() +
                                transform.m21() * bounds.y() + transform.m31(),
                            transform.m12() * scaleX,
                            transform.m22() * scaleY,
                            transform.m12() * bounds.x() +
                                transform.m22() * bounds.y() + transform.m32());
                        return sourceToComposition;
                    };

                    const auto leftTransform = makeSourceToComposition(leftSource);
                    const auto rightTransform = makeSourceToComposition(rightSource);
                    const auto leftImage = !leftSource.image.isNull() &&
                            leftSource.image.format() == QImage::Format_ARGB32_Premultiplied
                        ? leftSource.image
                        : leftSource.image.convertToFormat(
                              QImage::Format_ARGB32_Premultiplied);
                    const auto rightImage = !rightSource.image.isNull() &&
                            rightSource.image.format() == QImage::Format_ARGB32_Premultiplied
                        ? rightSource.image
                        : rightSource.image.convertToFormat(
                              QImage::Format_ARGB32_Premultiplied);
                    const float progress = evaluation.hardCut
                        ? (evaluation.progress < 0.5 ? 0.0f : 1.0f)
                        : static_cast<float>(evaluation.progress);
                    const auto blendMode = ArtifactCore::toBlendMode(
                        leftSource.layer->layerBlendType());
                    bool compositeSucceeded = true;
                    painter.end();
                    for (int tileY = 0; tileY < compH && compositeSucceeded;
                         tileY += transitionTileSize) {
                        for (int tileX = 0; tileX < compW; tileX += transitionTileSize) {
                            const int tileWidth = std::min(
                                transitionTileSize, compW - tileX);
                            const int tileHeight = std::min(
                                transitionTileSize, compH - tileY);
                            transitionLeftTile.setTo(cv::Scalar(0, 0, 0, 0));
                            transitionRightTile.setTo(cv::Scalar(0, 0, 0, 0));
                            const auto renderTile = [tileX, tileY, tileWidth,
                                                     tileHeight,
                                                     tileSide = transitionTileSize](
                                const QImage& sourceImage,
                                const cv::Matx23d& sourceTransform,
                                cv::Mat& output) {
                                if (sourceImage.isNull()) return;
                                cv::Mat sourceView(
                                    sourceImage.height(), sourceImage.width(),
                                    CV_8UC4,
                                    const_cast<uchar*>(sourceImage.constBits()),
                                    static_cast<std::size_t>(
                                        sourceImage.bytesPerLine()));
                                cv::Matx23d tileTransform = sourceTransform;
                                tileTransform(0, 2) -= tileX;
                                tileTransform(1, 2) -= tileY;
                                cv::warpAffine(
                                    sourceView, output, tileTransform,
                                    cv::Size(tileSide, tileSide), cv::INTER_LINEAR,
                                    cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0, 0));
                            };
                            renderTile(leftImage, leftTransform, transitionLeftTile);
                            renderTile(rightImage, rightTransform, transitionRightTile);
                            compositeSucceeded = SoftwareRender::blendCrossfadeTile(
                                canvas, transitionLeftTile.ptr<std::uint8_t>(),
                                transitionLeftTile.step,
                                transitionRightTile.ptr<std::uint8_t>(),
                                transitionRightTile.step, tileX, tileY,
                                tileWidth, tileHeight, progress,
                                leftSource.layer->opacity(),
                                rightSource.layer->opacity(), blendMode);
                        }
                    }
                    painter.begin(&canvas);
                    painter.setRenderHint(QPainter::Antialiasing, true);
                    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
                    transitionSourceSurfaces = {};
                    capturedTransitionIndex = -1;
                    if (!compositeSucceeded) {
                        // Keep the frame deterministic if a tile contract fails.
                        // The source layers stay omitted rather than being
                        // composited twice at their natural stack positions.
                    }
                    continue;
                }
                if (drawStep.kind != CompositionTimelineTransitionDrawStep::Kind::Layer) {
                    continue;
                }
                if (drawStep.layerIndex < 0 ||
                    drawStep.layerIndex >= layers.size()) {
                    continue;
                }
                const auto& layer = layers[drawStep.layerIndex];
                const bool transitionSourceStep =
                    drawStep.evaluationIndex >= 0 &&
                    drawStep.evaluationIndex <
                        static_cast<qint32>(transitionEvaluations.size());
                if (transitionSourceStep &&
                    capturedTransitionIndex != drawStep.evaluationIndex) {
                    transitionSourceSurfaces = {};
                    capturedTransitionIndex = drawStep.evaluationIndex;
                }
                if (!shouldRenderLayer(layer) || !layer->isVisible() ||
                    !layer->isActiveAt(currentPos)) {
                    continue;
                }

                QRectF surfaceLocalBounds;
                bool surfaceInCompositionSpace = false;
                QImage surface = renderLayerSurface(
                    layer, activeCamera ? &cameraView : nullptr,
                    activeCamera ? &cameraProjection : nullptr, QSize(compW, compH),
                    &surfaceLocalBounds, &surfaceInCompositionSpace);
                if (surface.isNull()) {
                    continue;
                }

                applyRasterizerEffectsAndMasksToSurface(
                    layer.get(), surface, DetailLevel::High);
                auto matteReferences = layer->matteReferences();
                matteReferences.erase(
                    std::remove_if(
                        matteReferences.begin(), matteReferences.end(),
                        [&layer](const LayerMatteReference& ref) {
                            return ref.sourceLayerId == layer->id();
                        }),
                    matteReferences.end());
                surface = applyLayerMatteReferencesToSurface(
                    surface, matteReferences, softwareMatteSources);

                if (transitionSourceStep) {
                    const auto& evaluation =
                        transitionEvaluations[drawStep.evaluationIndex];
                    const int sourceIndex = drawStep.layerIndex ==
                            evaluation.leftLayerStackIndex ? 0 :
                        drawStep.layerIndex == evaluation.rightLayerStackIndex ? 1 : -1;
                    if (sourceIndex >= 0) {
                        transitionSourceSurfaces[sourceIndex].image =
                            std::move(surface);
                        transitionSourceSurfaces[sourceIndex].localBounds =
                            surfaceLocalBounds;
                        transitionSourceSurfaces[sourceIndex].layer = layer.get();
                    }
                    continue;
                }

                const QSize layerSize(surface.size());
                if (!surfaceLocalBounds.isValid() ||
                    surfaceLocalBounds.isEmpty()) {
                    surfaceLocalBounds = QRectF(
                        0.0, 0.0, layerSize.width(), layerSize.height());
                }
                const qreal opacity = std::clamp(
                    static_cast<qreal>(layer->opacity()) *
                        CompositionTimelineTransitionEvaluation::
                            combinedOpacityMultiplierForLayer(
                                transitionEvaluations, layer->idView()),
                    0.0, 1.0);
                const auto blendMode = ArtifactCore::toBlendMode(
                    layer ? layer->layerBlendType() : LAYER_BLEND_TYPE::BLEND_NORMAL);
                if (!SoftwareRender::qPainterSupportsBlendMode(blendMode)) {
                    // QPainter 非対応モードはレイヤーを透明一時キャンバスに描いてから
                    // float ブレンドエンジンへ迂回する (SourceOver 潰れを回避)
                    QImage blendedSurface(compW, compH, QImage::Format_RGBA8888);
                    blendedSurface.fill(Qt::transparent);
                    {
                        QPainter surfacePainter(&blendedSurface);
                        surfacePainter.setRenderHint(QPainter::Antialiasing, true);
                        surfacePainter.setRenderHint(QPainter::SmoothPixmapTransform, true);
                        if (!surfaceInCompositionSpace) {
                            surfacePainter.setTransform(layer->getGlobalTransform(), true);
                        }
                        surfacePainter.setOpacity(1.0);
                        surfacePainter.drawImage(
                            surfaceLocalBounds,
                            surface,
                            QRectF(0.0, 0.0, surface.width(), surface.height()));
                    }
                    // 直接ピクセル編集の間は QPainter をキャンバスから離す
                    painter.end();
                    const bool blended =
                        SoftwareRender::blendSurface(canvas, blendedSurface, static_cast<float>(opacity), blendMode);
                    painter.begin(&canvas);
                    painter.setRenderHint(QPainter::Antialiasing, true);
                    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
                    if (blended) {
                        continue;
                    }
                }
                painter.save();
                painter.setOpacity(opacity);
                painter.setCompositionMode(compositionModeForLayer(layer));
                if (!surfaceInCompositionSpace) {
                    painter.setTransform(layer->getGlobalTransform(), true);
                }
                painter.drawImage(
                    surfaceLocalBounds,
                    surface,
                    QRectF(0.0, 0.0, surface.width(), surface.height()));
                painter.restore();
            }

            QImage finalFrame = canvas;
            if (job.regionMode != ArtifactRenderJob::RegionMode::Full) {
                const QRect requestedCrop(job.cropX, job.cropY, job.cropW, job.cropH);
                const QRect crop = requestedCrop.intersected(canvas.rect());
                if (!crop.isEmpty()) {
                    finalFrame = canvas.copy(crop);
                }
            }

            const bool hasCrop = job.regionMode != ArtifactRenderJob::RegionMode::Full &&
                !finalFrame.isNull() && finalFrame.size() != canvas.size();
            const int baseW = hasCrop ? finalFrame.width() : compW;
            const int baseH = hasCrop ? finalFrame.height() : compH;
            int outW = std::max(16, job.resolutionWidth);
            int outH = std::max(16, job.resolutionHeight);
            switch (job.resolutionPreset) {
            case ArtifactRenderJob::ResolutionPreset::Half:
                outW = std::max(16, baseW / 2);
                outH = std::max(16, baseH / 2);
                break;
            case ArtifactRenderJob::ResolutionPreset::Third:
                outW = std::max(16, baseW / 3);
                outH = std::max(16, baseH / 3);
                break;
            case ArtifactRenderJob::ResolutionPreset::Quarter:
                outW = std::max(16, baseW / 4);
                outH = std::max(16, baseH / 4);
                break;
            case ArtifactRenderJob::ResolutionPreset::Composition:
                outW = baseW;
                outH = baseH;
                break;
            case ArtifactRenderJob::ResolutionPreset::Custom:
                break;
            }
            if (finalFrame.width() != outW || finalFrame.height() != outH) {
                finalFrame = finalFrame.scaled(outW, outH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            }
            applyCompositionFinalEffectsToImage(composition.get(), finalFrame);
            return finalFrame;
        }

        bool renderSingleFrameGPU(const ArtifactRenderJob& job, int index, QString* outputPath, QString* errorMessage) {
            const auto comp = resolveComposition(job);
            if (!comp) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition not found for GPU rendering");
                return false;
            }

            const QSize compSize = comp->effectiveCompositionSize();
            const bool hasCrop = job.regionMode != ArtifactRenderJob::RegionMode::Full &&
                job.cropW > 0 && job.cropH > 0;
                const int baseW = hasCrop ? job.cropW : compSize.width();
                const int baseH = hasCrop ? job.cropH : compSize.height();
            int width = std::max(16, job.resolutionWidth);
            int height = std::max(16, job.resolutionHeight);
            switch (job.resolutionPreset) {
            case ArtifactRenderJob::ResolutionPreset::Composition:
                width = std::max(16, baseW);
                height = std::max(16, baseH);
                break;
            case ArtifactRenderJob::ResolutionPreset::Half:
                width = std::max(16, baseW / 2);
                height = std::max(16, baseH / 2);
                break;
            case ArtifactRenderJob::ResolutionPreset::Third:
                width = std::max(16, baseW / 3);
                height = std::max(16, baseH / 3);
                break;
            case ArtifactRenderJob::ResolutionPreset::Quarter:
                width = std::max(16, baseW / 4);
                height = std::max(16, baseH / 4);
                break;
            case ArtifactRenderJob::ResolutionPreset::Custom:
                break;
            }

            if (!gpuRenderer_) {
                gpuRenderer_ = std::make_unique<ArtifactIRenderer>();
            }
            if (!gpuRenderer_->isInitialized() ||
                gpuRendererWidth_ != width ||
                gpuRendererHeight_ != height ||
                gpuRendererFloatOutput_) {
                if (gpuRenderer_->isInitialized()) {
                    gpuMattePipeline_.reset();
                    gpuRenderer_->destroy();
                }
                gpuRenderer_->initializeHeadless(width, height);
                if (!gpuRenderer_->isInitialized()) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral("Failed to initialize GPU renderer");
                    }
                    return false;
                }
                gpuRendererWidth_ = width;
                gpuRendererHeight_ = height;
                gpuRendererFloatOutput_ = false;
            }

            // コンポジションのフレームを設定
            comp->goToFrame(job.startFrame);

            QHash<QString, LayerSurfaceCacheEntry> surfaceCache;
            GPUTextureCacheManager gpuTextureCacheManager;
            gpuTextureCacheManager.setDevice(
                gpuRenderer_->device(), gpuRenderer_->immediateContext());
            gpuTextureCacheManager.setResourceExpirationFrames(600);
            gpuTextureCacheManager.setMaxExpiredEvictionsPerFrame(8);

            // AOV render targets must be enabled before layers are drawn.
            // In particular, ObjectId and MaterialId are populated during
            // layer rendering and cannot be reconstructed at readback time.
            configureRendererChannelsForRenderQueueJob(*gpuRenderer_, job);
            gpuRenderer_->setClearColor(comp->backgroundColor());
            gpuRenderer_->clear();
            static thread_local ArtifactCore::ArtifactArray<
                CompositionTimelineTransitionEvaluation> legacyGpuEvaluations;
            static thread_local ArtifactCore::ArtifactArray<
                CompositionTimelineTransitionDrawStep> legacyGpuDrawSteps;
            const auto& layers = comp->allLayerRef();
            const auto legacyRequiredCapacity = static_cast<std::size_t>(
                comp->timelineTransitionCount());
            const auto legacyRequiredSteps = legacyRequiredCapacity +
                static_cast<std::size_t>(layers.size());
            if (legacyGpuEvaluations.capacity() < legacyRequiredCapacity) {
                legacyGpuEvaluations.reserve(legacyRequiredCapacity);
            }
            if (legacyGpuDrawSteps.capacity() < legacyRequiredSteps) {
                legacyGpuDrawSteps.reserve(legacyRequiredSteps);
            }
            comp->buildTimelineTransitionDrawPlan(
                job.startFrame, legacyGpuEvaluations, legacyGpuDrawSteps);
            const ArtifactCore::FramePosition currentPos(job.startFrame);
            static thread_local ArtifactCore::ArtifactArray<
                CompositionTimelineTransitionEvaluation> transitionEvaluations;
            const auto requiredTransitionCapacity = static_cast<std::size_t>(
                comp->timelineTransitionCount());
            if (transitionEvaluations.capacity() < requiredTransitionCapacity) {
                transitionEvaluations.reserve(requiredTransitionCapacity);
            }
            comp->evaluateTimelineTransitionsAtFrame(
                job.startFrame, transitionEvaluations);
            const bool hasSoloLayer = std::any_of(
                layers.begin(), layers.end(), [](const auto& layer) {
                    return layer && layer->isSolo();
                });
            const auto shouldRenderLayer = [&job, hasSoloLayer](const auto& layer) {
                if (!layer) return false;
                const auto layerId = layer->id();
                if (job.layerBlacklist.contains(layerId) ||
                    (job.excludeGuideLayers && layer->isGuide()) ||
                    (job.excludeAdjustmentLayers && layer->isAdjustmentLayer())) {
                    return false;
                }
                switch (job.layerFilterMode) {
                case ArtifactRenderJob::LayerFilterMode::All:
                    return true;
                case ArtifactRenderJob::LayerFilterMode::Selected:
                    return job.layerWhitelist.contains(layerId);
                case ArtifactRenderJob::LayerFilterMode::Custom:
                    return job.layerWhitelist.isEmpty() ||
                           job.layerWhitelist.contains(layerId);
                case ArtifactRenderJob::LayerFilterMode::Solo:
                    return !hasSoloLayer || layer->isSolo();
                case ArtifactRenderJob::LayerFilterMode::Visible:
                    return layer->isVisible();
                }
                return true;
            };

            QHash<ArtifactCore::Id, QImage> matteSourceImages;
            for (const auto& layer : layers) {
                if (!layer) {
                    continue;
                }
                for (const auto& matteRef : layer->matteReferences()) {
                    if (!matteRef.enabled || matteRef.sourceLayerId.isNil() ||
                        matteRef.sourceLayerId == layer->id() ||
                        matteSourceImages.contains(matteRef.sourceLayerId)) {
                        continue;
                    }
                    const auto sourceLayer = comp->layerById(matteRef.sourceLayerId);
                    if (sourceLayer) {
                        if (const auto imageLayer =
                                ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(sourceLayer);
                            imageLayer && !imageLayer->sourcePath().trimmed().isEmpty() &&
                            (imageLayer->sourceAssetId().isNull() ||
                             imageLayer->sourceVersion() == 0)) {
                            continue;
                        }
                        sourceLayer->goToFrame(job.startFrame);
                        const QImage source = renderLayerSurface(sourceLayer);
                        if (!source.isNull()) {
                            matteSourceImages.insert(matteRef.sourceLayerId, source);
                        }
                    } else {
                        const QImage source = resolveProjectRenderInputImage(
                            matteRef.sourceLayerId, job.startFrame);
                        if (!source.isNull()) {
                            matteSourceImages.insert(matteRef.sourceLayerId, source);
                        }
                    }
                }
            }

            for (const auto& drawStep : legacyGpuDrawSteps) {
                    if (drawStep.kind != CompositionTimelineTransitionDrawStep::Kind::Layer) {
                        // Reserved for the A/B temporary composite (P2/P3).
                        continue;
                    }
                    if (drawStep.layerIndex < 0 ||
                        drawStep.layerIndex >= layers.size()) {
                        continue;
                    }
                    const auto& layer = layers[drawStep.layerIndex];
                    if (!shouldRenderLayer(layer) || !layer->isVisible() ||
                        !layer->isActiveAt(currentPos)) {
                        continue;
                    }
                    layer->goToFrame(job.startFrame);
                    const bool transitionSource =
                        CompositionTimelineTransitionEvaluation::
                            containsSourceLayer(transitionEvaluations,
                                                layer->idView());
                    const float opacity = transitionSource
                        ? static_cast<float>(layer->opacity()) *
                              static_cast<float>(
                                  CompositionTimelineTransitionEvaluation::
                                      combinedOpacityMultiplierForLayer(
                                          transitionEvaluations,
                                          layer->idView()))
                        : 1.0f;
                    drawLayerForCompositionView(layer.get(), gpuRenderer_.get(), opacity, nullptr,
                                            &surfaceCache, &gpuTextureCacheManager,
                                            job.startFrame, true, DetailLevel::High,
                                            nullptr, &matteSourceImages);
            }
            gpuRenderer_->flush();

            // GPU readback
            ArtifactCore::MultiChannelImage multiFrame;
            QImage frame;
            if (job.multiChannelExportEnabled) {
                multiFrame = gpuRenderer_->readbackToMultiChannelImage();
                if (multiFrame.isEmpty()) {
                    if (errorMessage) *errorMessage = QStringLiteral("Multi-channel GPU readback failed");
                    return false;
                }
            } else {
                auto frameBuffer = gpuRenderer_->readbackToImageF32();
                if (!frameBuffer.isEmpty()) {
                    if (job.regionMode != ArtifactRenderJob::RegionMode::Full) {
                        const QRect fullRect(0, 0, frameBuffer.width(), frameBuffer.height());
                        const QRect crop = QRect(job.cropX, job.cropY, job.cropW, job.cropH)
                                                .intersected(fullRect);
                        if (!crop.isEmpty()) {
                            frameBuffer = frameBuffer.crop(
                                crop.x(), crop.y(), crop.width(), crop.height());
                        }
                    }
                    if (frameBuffer.width() != width || frameBuffer.height() != height) {
                        frameBuffer.resize(width, height);
                    }
                    applyCompositionFinalEffectsToBuffer(comp.get(), frameBuffer);
                    frame = frameBuffer.toQImage();
                } else {
                    frame = gpuRenderer_->readbackToImage(
                        ArtifactCore::SurfaceChannelOrder::BGRA);
                    if (frame.isNull()) {
                        if (errorMessage) *errorMessage = QStringLiteral("GPU readback failed");
                        return false;
                    }
                    if (job.regionMode != ArtifactRenderJob::RegionMode::Full) {
                        const QRect crop = QRect(job.cropX, job.cropY, job.cropW, job.cropH)
                                                .intersected(frame.rect());
                        if (!crop.isEmpty()) frame = frame.copy(crop);
                    }
                    if (frame.width() != width || frame.height() != height) {
                        frame = frame.scaled(width, height, Qt::IgnoreAspectRatio,
                                             Qt::SmoothTransformation);
                    }
                    applyCompositionFinalEffectsToImage(comp.get(), frame);
                }
            }

            // 出力パス決定
            const QString outPath = resolveDummyOutputPath(job, index);
            if (outputPath) *outputPath = outPath;

            QDir outDir(QFileInfo(outPath).absolutePath());
            if (!outDir.exists() && !outDir.mkpath(QStringLiteral("."))) {
                if (errorMessage) *errorMessage = QStringLiteral("Failed to create output directory: %1").arg(outDir.absolutePath());
                return false;
            }

            // 保存 (ImageExporter / OIIO 経由)
            ArtifactCore::ImageExportOptions exportOpts;
            exportOpts.format = QFileInfo(outPath).suffix().toLower();
            if (job.multiChannelExportEnabled) {
                populateCryptomatteDraftAttributes(job, comp, exportOpts);
                // EXR は自動で FLOAT に昇格 (resolveWriteType)
                ArtifactCore::ImageExporter exporter;
                auto exportResult = exporter.writeMultiChannel(multiFrame, outPath, exportOpts);
                if (!exportResult.success) {
                    if (errorMessage) *errorMessage = QStringLiteral("Failed to save multi-channel EXR via ImageExporter: %1 - %2: %3")
                        .arg(outPath).arg(exportResult.errorStage).arg(exportResult.errorMessage);
                    return false;
                }
            } else {
                ArtifactCore::ImageExporter exporter;
                auto exportResult = exporter.write(frame, outPath, exportOpts);
                if (!exportResult.success) {
                    if (errorMessage) *errorMessage = QStringLiteral("Failed to save GPU rendered image via ImageExporter: %1 - %2: %3")
                        .arg(outPath).arg(exportResult.errorStage).arg(exportResult.errorMessage);
                    return false;
                }
            }
            return true;
        }

        void syncCoreQueueModel() {
            auto& coreQueue = ArtifactCore::RendererQueueManager::instance();
            coreQueue.clearRenderQueue();
            const int count = queueManager.jobCount();
            for (int i = 0; i < count; ++i) {
                const auto job = queueManager.getJob(i);
                coreQueue.addJob(job.compositionId, job.compositionName);
            }
        }

        void handleJobAdded(int index) {
            publishServiceEvent(RenderQueueServiceChangedEvent{
                RenderQueueServiceChangeKind::JobAdded, index});
            if (jobAdded) jobAdded(index);
            persistQueueState();
        }

        void handleJobRemoved(int index) {
            publishServiceEvent(RenderQueueServiceChangedEvent{
                RenderQueueServiceChangeKind::JobRemoved, index});
            if (jobRemoved) jobRemoved(index);
            persistQueueState();
        }

        void handleJobUpdated(int index) {
            publishServiceEvent(RenderQueueServiceChangedEvent{
                RenderQueueServiceChangeKind::JobUpdated, index});
            if (jobUpdated) jobUpdated(index);
            persistQueueState();
        }

        void handleJobStatusChanged(int index, ArtifactRenderJob::Status status) {
            if (status == ArtifactRenderJob::Status::Completed &&
                !loadingPersistentQueue_) {
                archiveCompletedJob(index);
                persistCompletedHistoryState();
            }
            publishServiceEvent(RenderQueueServiceChangedEvent{
                RenderQueueServiceChangeKind::JobStatusChanged, index,
                static_cast<int>(status)});
            if (jobStatusChangedForUi) jobStatusChangedForUi(index, static_cast<int>(status));
            if (jobStatusChanged) jobStatusChanged(index, status);
            persistQueueState();
        }

        void archiveCompletedJob(int index) {
            if (!owner_ || index < 0 || index >= queueManager.jobCount()) return;
            ArtifactRenderJob job = queueManager.getJob(index);
            if (job.status != ArtifactRenderJob::Status::Completed) return;

            QJsonObject jobJson = renderQueueJobToJson(job);
            jobJson["status"] = static_cast<int>(ArtifactRenderJob::Status::Completed);
            jobJson["progress"] = 100;
            jobJson["errorMessage"] = QString();
            if (QJsonDocument(jobJson).toJson(QJsonDocument::Compact).size() >
                kMaxCompletedHistoryJobJsonBytes) {
                jobJson = {};
            }

            completedHistory.append(CompletedHistoryEntry{job, jobJson});
            while (completedHistory.size() > kMaxCompletedHistoryEntries) {
                completedHistory.removeFirst();
            }
            markCompletedHistoryChanged();
        }

        void markCompletedHistoryChanged() {
            completedHistoryRevision_ = completedHistoryRevision_ <
                    std::numeric_limits<qint64>::max()
                ? completedHistoryRevision_ + 1
                : 1;
        }

        QJsonArray completedHistoryJson(bool includeJobJson) const {
            QJsonArray result;
            for (const auto& entry : completedHistory) {
                const auto& job = entry.job;
                QJsonObject item{
                    {QStringLiteral("compositionId"), job.compositionId.toString()},
                    {QStringLiteral("jobName"), job.jobName},
                    {QStringLiteral("compositionName"), job.compositionName},
                    {QStringLiteral("outputPath"), job.outputPath},
                    {QStringLiteral("outputFormat"), job.outputFormat},
                    {QStringLiteral("codec"), job.codec},
                    {QStringLiteral("codecProfile"), job.codecProfile},
                    {QStringLiteral("encoderBackend"), job.encoderBackend},
                    {QStringLiteral("bitrate"), job.bitrate},
                    {QStringLiteral("rateControlMode"), job.rateControlMode == ArtifactRenderJob::RateControlMode::Bitrate
                        ? QStringLiteral("bitrate") : QStringLiteral("crf")},
                    {QStringLiteral("crf"), job.crf},
                    {QStringLiteral("resolutionWidth"), job.resolutionWidth},
                    {QStringLiteral("resolutionHeight"), job.resolutionHeight},
                    {QStringLiteral("frameRate"), job.frameRate},
                    {QStringLiteral("bitDepth"), job.bitDepth},
                    {QStringLiteral("alphaState"), Artifact::alphaStateName(job.alphaState)},
                    {QStringLiteral("framePadding"), job.framePadding},
                    {QStringLiteral("audioCodec"), job.audioCodec},
                    {QStringLiteral("audioBitrateKbps"), job.audioBitrateKbps},
                    {QStringLiteral("audioChannelMode"), job.audioChannelMode},
                    {QStringLiteral("audioSampleRate"), job.audioSampleRate},
                    {QStringLiteral("multiChannelExportEnabled"), job.multiChannelExportEnabled},
                    {QStringLiteral("deepExportEnabled"), job.deepExportEnabled},
                    {QStringLiteral("autoVersionOutput"), job.autoVersionOutput},
                    {QStringLiteral("startFrame"), job.startFrame},
                    {QStringLiteral("endFrame"), job.endFrame},
                    {QStringLiteral("progress"), job.progress},
                    {QStringLiteral("errorMessage"), job.errorMessage}
                };
                if (includeJobJson && !entry.jobJson.isEmpty()) {
                    item.insert(QStringLiteral("jobJsonVersion"), 1);
                    item.insert(QStringLiteral("jobJson"), entry.jobJson);
                }
                result.append(item);
            }
            return result;
        }

        void handleJobProgressChanged(int index, int progress) {
            publishServiceEvent(RenderQueueServiceChangedEvent{
                RenderQueueServiceChangeKind::JobProgressChanged, index,
                progress});
            if (jobProgressChanged) jobProgressChanged(index, progress);
        }

        void publishServiceEvent(const RenderQueueServiceChangedEvent &event) {
            if (!owner_) {
                return;
            }
            if (QThread::currentThread() == owner_->thread()) {
                ArtifactCore::globalEventBus().publish(event);
                return;
            }
            QMetaObject::invokeMethod(
                owner_, [event]() {
                    ArtifactCore::globalEventBus().publish(event);
                }, Qt::QueuedConnection);
        }

        // Surfaces a UI-visible log line for otherwise-silent conditions such
        // as a start request arriving while a render is still running.
        void publishLogNotice(const QString& message) {
            if (!owner_) {
                return;
            }
            if (QThread::currentThread() == owner_->thread()) {
                ArtifactCore::globalEventBus().publish(
                    RenderQueueLogEvent{message, -1, true});
                return;
            }
            QMetaObject::invokeMethod(
                owner_, [message]() {
                    ArtifactCore::globalEventBus().publish(
                        RenderQueueLogEvent{message, -1, true});
                }, Qt::QueuedConnection);
        }

        QString persistentQueuePath() const {
            const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            return QDir(base).filePath(QStringLiteral("render-queue.json"));
        }

        QString persistentCompletedHistoryPath() const {
            const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            return QDir(base).filePath(QStringLiteral("render-queue-history.json"));
        }

        bool persistCompletedHistoryState() {
            if (!owner_ || loadingPersistentQueue_) return false;
            const QString path = persistentCompletedHistoryPath();
            const QFileInfo info(path);
            if (!QDir().mkpath(info.absolutePath())) return false;
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
            const QJsonObject root{
                {QStringLiteral("version"), 1},
                {QStringLiteral("historyRevision"), completedHistoryRevision_},
                {QStringLiteral("history"), completedHistoryJson(true)}
            };
            if (file.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) < 0) {
                file.cancelWriting();
                return false;
            }
            return file.commit();
        }

        void persistQueueState() {
            if (!owner_ || loadingPersistentQueue_) return;
            const QString path = persistentQueuePath();
            const QFileInfo info(path);
            if (!QDir().mkpath(info.absolutePath())) return;
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
            const QJsonObject root{
                {QStringLiteral("version"), 1},
                {QStringLiteral("historyRevision"), completedHistoryRevision_},
                {QStringLiteral("jobs"), owner_->toJson()},
                {QStringLiteral("history"), completedHistoryJson(false)}
            };
            file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
            file.commit();
        }

        void restoreCompletedHistory(const QJsonArray& history) {
            completedHistory.clear();
            const qsizetype firstHistoryIndex = std::max<qsizetype>(
                0, history.size() - kMaxCompletedHistoryEntries);
            for (qsizetype index = firstHistoryIndex; index < history.size(); ++index) {
                const auto& value = history.at(index);
                if (!value.isObject()) continue;
                const QJsonObject item = value.toObject();
                if (QJsonDocument(item).toJson(QJsonDocument::Compact).size() >
                    kMaxCompletedHistoryRecordJsonBytes) {
                    continue;
                }

                ArtifactRenderJob archived;
                QJsonObject jobJson;
                const QJsonValue savedJobJson = item.value(QStringLiteral("jobJson"));
                const bool hasValidJobJson =
                    item.value(QStringLiteral("jobJsonVersion")).toInt(0) == 1 &&
                    savedJobJson.isObject() &&
                    isValidCompletedHistoryJobJson(savedJobJson.toObject()) &&
                    QJsonDocument(savedJobJson.toObject())
                            .toJson(QJsonDocument::Compact).size() <=
                        kMaxCompletedHistoryJobJsonBytes;
                if (hasValidJobJson) {
                    jobJson = savedJobJson.toObject();
                    archived = renderQueueJobFromJson(jobJson);
                } else {
                    // Older history records contain only these compatible fields.
                    archived.compositionId = ArtifactCore::CompositionID(
                        item.value(QStringLiteral("compositionId")).toString());
                    archived.jobName = item.value(QStringLiteral("jobName")).toString();
                    archived.compositionName = item.value(QStringLiteral("compositionName")).toString();
                    archived.outputPath = item.value(QStringLiteral("outputPath")).toString();
                    archived.outputFormat = item.value(QStringLiteral("outputFormat")).toString();
                    archived.codec = item.value(QStringLiteral("codec")).toString();
                    archived.codecProfile = item.value(QStringLiteral("codecProfile")).toString();
                    archived.encoderBackend = item.value(QStringLiteral("encoderBackend")).toString(QStringLiteral("auto"));
                    archived.bitrate = std::clamp(item.value(QStringLiteral("bitrate")).toInt(8000), 0, 1000000);
                    archived.rateControlMode =
                        item.value(QStringLiteral("rateControlMode")).toString(QStringLiteral("crf")).compare(
                            QStringLiteral("bitrate"), Qt::CaseInsensitive) == 0
                            ? ArtifactRenderJob::RateControlMode::Bitrate
                            : ArtifactRenderJob::RateControlMode::Crf;
                    archived.crf = std::clamp(item.value(QStringLiteral("crf")).toInt(18), 0, 51);
                    archived.resolutionWidth = std::clamp(item.value(QStringLiteral("resolutionWidth")).toInt(1920), 1, 16384);
                    archived.resolutionHeight = std::clamp(item.value(QStringLiteral("resolutionHeight")).toInt(1080), 1, 16384);
                    const double historyFps = item.value(QStringLiteral("frameRate")).toDouble(30.0);
                    archived.frameRate = std::isfinite(historyFps)
                        ? std::clamp(historyFps, 0.001, 240.0) : 30.0;
                    archived.bitDepth = item.value(QStringLiteral("bitDepth")).toInt(8);
                    bool historyAlphaKnown = false;
                    archived.alphaState = Artifact::alphaStateFromName(
                        item.value(QStringLiteral("alphaState")).toString(QStringLiteral("auto")),
                        &historyAlphaKnown);
                    if (!historyAlphaKnown) {
                        archived.alphaState = ArtifactRenderJob::AlphaState::Auto;
                    }
                    archived.framePadding = std::clamp(item.value(QStringLiteral("framePadding")).toInt(4), 1, 10);
                    archived.audioCodec = item.value(QStringLiteral("audioCodec")).toString(QStringLiteral("aac"));
                    archived.audioBitrateKbps = std::clamp(item.value(QStringLiteral("audioBitrateKbps")).toInt(128), 0, 1000000);
                    archived.audioChannelMode = item.value(QStringLiteral("audioChannelMode")).toString(QStringLiteral("stereo"));
                    archived.audioSampleRate = item.value(QStringLiteral("audioSampleRate")).toInt(48000);
                    archived.multiChannelExportEnabled = item.value(QStringLiteral("multiChannelExportEnabled")).toBool(false);
                    archived.deepExportEnabled = item.value(QStringLiteral("deepExportEnabled")).toBool(false);
                    archived.autoVersionOutput = item.value(QStringLiteral("autoVersionOutput")).toBool(true);
                    archived.startFrame = item.value(QStringLiteral("startFrame")).toInt(archived.startFrame);
                    archived.endFrame = item.value(QStringLiteral("endFrame")).toInt(archived.endFrame);
                    archived.errorMessage = item.value(QStringLiteral("errorMessage")).toString();
                    archived.progress = item.value(QStringLiteral("progress")).toInt(100);
                }
                archived.status = ArtifactRenderJob::Status::Completed;
                if (hasValidJobJson) {
                    jobJson["status"] = static_cast<int>(ArtifactRenderJob::Status::Completed);
                }
                completedHistory.append(CompletedHistoryEntry{archived, jobJson});
            }
        }

        void loadPersistentQueue() {
            const QString path = persistentQueuePath();
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) return;
            QJsonParseError parseError;
            const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isObject()) return;
            const QJsonValue jobs = document.object().value(QStringLiteral("jobs"));
            if (!jobs.isArray()) return;
            loadingPersistentQueue_ = true;
            owner_->fromJson(jobs.toArray());
            const QJsonObject queueRoot = document.object();
            const QJsonValue history = queueRoot.value(QStringLiteral("history"));
            if (history.isArray()) {
                restoreCompletedHistory(history.toArray());
            }
            completedHistoryRevision_ = std::max<qint64>(
                0, queueRoot.value(QStringLiteral("historyRevision")).toVariant().toLongLong());
            bool historySidecarLoaded = false;
            QFile historyFile(persistentCompletedHistoryPath());
            if (historyFile.open(QIODevice::ReadOnly)) {
                QJsonParseError historyParseError;
                const QJsonDocument historyDocument = QJsonDocument::fromJson(
                    historyFile.readAll(), &historyParseError);
                if (historyParseError.error == QJsonParseError::NoError &&
                    historyDocument.isObject()) {
                    const QJsonObject historyRoot = historyDocument.object();
                    const QJsonValue historyValue = historyRoot.value(QStringLiteral("history"));
                    const qint64 sidecarRevision = std::max<qint64>(
                        0, historyRoot.value(QStringLiteral("historyRevision"))
                               .toVariant().toLongLong());
                    if (historyRoot.value(QStringLiteral("version")).toInt(0) == 1 &&
                        historyValue.isArray() &&
                        sidecarRevision >= completedHistoryRevision_) {
                        restoreCompletedHistory(historyValue.toArray());
                        completedHistoryRevision_ = sidecarRevision;
                        historySidecarLoaded = true;
                    }
                }
            }
            loadingPersistentQueue_ = false;
            if (!historySidecarLoaded && history.isArray()) {
                persistCompletedHistoryState();
            }
        }

        ArtifactRenderQueueService* owner_ = nullptr;
        bool loadingPersistentQueue_ = false;
        qint64 completedHistoryRevision_ = 0;
        // シグナル
        std::function<void(int)> jobAdded;
        std::function<void(int)> jobRemoved;
        std::function<void(int)> jobUpdated;
        std::function<void(int, int)> jobStatusChangedForUi;
        std::function<void(int, ArtifactRenderJob::Status)> jobStatusChanged;
        std::function<void(int, int)> jobProgressChanged;
        std::function<void()> allJobsCompleted;
        std::function<void()> allJobsRemoved;
        std::function<void(int, int)> queueReordered;
    };

    W_OBJECT_IMPL(ArtifactRenderQueueService)

    ArtifactRenderQueueService::ArtifactRenderQueueService(QObject* parent /*= nullptr*/)
        : QObject(parent), impl_(new Impl) {
        impl_->owner_ = this;
        auto* as = ArtifactCore::ArtifactAppSettings::instance();
        impl_->farmEnabled_ = as->farmEnabled();
        impl_->farmWorkerCount_ = as->farmWorkerCount();
        impl_->farmRetryPolicy_.maxAttempts = as->farmRetryMaxAttempts();
        impl_->farmRetryPolicy_.initialBackoffMs = as->farmRetryInitialBackoffMs();
        impl_->farmRetryPolicy_.maxBackoffMs = as->farmRetryMaxBackoffMs();
        impl_->farmRpcPort_ = as->farmRpcPort();
        impl_->farmAllowRemote_ = as->farmAllowRemote();
        impl_->loadPersistentQueue();
    }

    ArtifactRenderQueueService::~ArtifactRenderQueueService() {
        impl_->persistQueueState();
        delete impl_;
    }

    ArtifactRenderQueueService* ArtifactRenderQueueService::instance()
    {
        static ArtifactRenderQueueService service;
        return &service;
    }

    void ArtifactRenderQueueService::addRenderQueue() {
        ArtifactCompositionPtr currentComposition;
        currentComposition = ArtifactProjectManager::getInstance().currentComposition();
        if (currentComposition) {
            const auto compositionName = currentComposition->settings().compositionName().toQString();
            addRenderQueueForComposition(currentComposition->id(), compositionName);
            return;
        }

        ArtifactRenderJob job;
        job.compositionId = ArtifactCore::CompositionID::Nil();
        job.compositionName = "New Render Job";
        job.status = ArtifactRenderJob::Status::Pending;
        job.outputPath.clear();
        job.outputFormat = "MP4";
        job.codec = "H.264";
        job.codecProfile.clear();
        job.resolutionWidth = kDefaultWidth;
        job.resolutionHeight = kDefaultHeight;
        job.frameRate = kDefaultFrameRate;
        job.bitrate = kDefaultBitrate;
        job.startFrame = 0;
        job.endFrame = 100;
        job.outputPath = defaultOutputPathForJob(job);

        impl_->queueManager.addJob(job);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::addRenderQueueForComposition(const ArtifactCore::CompositionID& compositionId, const QString& compositionName)
    {
        ArtifactRenderJob job;
        job.compositionId = compositionId;
        job.compositionName = compositionName.trimmed().isEmpty() ? QStringLiteral("Composition") : compositionName.trimmed();
        job.status = ArtifactRenderJob::Status::Pending;
        job.outputPath.clear();
        job.outputFormat = "MP4";
        job.codec = "H.264";
        job.codecProfile.clear();
        job.resolutionWidth = kDefaultWidth;
        job.resolutionHeight = kDefaultHeight;
        job.frameRate = kDefaultFrameRate;
        job.bitrate = 8000;
        job.startFrame = 0;
        job.endFrame = 100;
        job.outputPath = defaultOutputPathForJob(job);

        const auto found = ArtifactProjectManager::getInstance().findComposition(compositionId);
        if (found.success) {
            if (const auto comp = found.ptr.lock()) {
                const auto totalRange = comp->frameRange();
                const auto effectiveRange = effectiveRenderRangeForComposition(comp);
                job.startFrame = std::max(0, effectiveRange.startFrame);
                job.endFrame = std::max(job.startFrame + 1, effectiveRange.endFrame);
                job.frameRate = comp->frameRate().framerate();
                // Carry the composition's TimeCode so the render output gets a tmcd
                // track without the user re-entering it per job.
                job.startTimeCodeFrame = comp->startTimeCode().frame();
                job.dropFrame = comp->frameRate().hasDropframe();
                const QSize size = comp->effectiveCompositionSize();
                if (size.width() > 0 && size.height() > 0) {
                    job.resolutionWidth = size.width();
                    job.resolutionHeight = size.height();
                }
                if (totalRange.duration() <= 0 && effectiveRange.count() <= 0) {
                    job.startFrame = 0;
                    job.endFrame = 100;
                }
                // 音声ありコンポジションは音声統合レンダーをデフォルトで有効化
                if (comp->hasAudio()) {
                    job.integratedRenderEnabled = true;
                }
            }
        }

        impl_->queueManager.addJob(job);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::addRenderQueueWithPreset(
        const ArtifactCore::CompositionID& compositionId,
        const QString& compositionName,
        const QString& presetId)
    {
        ArtifactRenderJob job;
        job.compositionId = compositionId;
        job.compositionName = compositionName.trimmed().isEmpty() ? QStringLiteral("Composition") : compositionName.trimmed();
        job.status = ArtifactRenderJob::Status::Pending;
        job.outputPath.clear();
        job.outputFormat = "MP4";
        job.codec = "H.264";
        job.codecProfile.clear();
        job.resolutionWidth = kDefaultWidth;
        job.resolutionHeight = kDefaultHeight;
        job.frameRate = kDefaultFrameRate;
        job.bitrate = kDefaultBitrate;
        job.startFrame = 0;
        job.endFrame = 100;
        job.outputPath = defaultOutputPathForJob(job);

        // プリセットを適用
        const auto* preset = ArtifactRenderFormatPresetManager::instance().findPresetById(presetId);
        if (preset) {
            job.outputFormat = preset->container;
            job.codec = preset->codec;
            job.codecProfile = preset->codecProfile;
            if (preset->isImageSequence) {
                job.outputPath = defaultOutputPathForJob(job);
            } else if (preset->isAnimatedImage) {
                job.outputPath = defaultOutputPathForJob(job);
            } else {
                job.outputPath = defaultOutputPathForJob(job);
            }
        }
        if (job.outputPath.trimmed().isEmpty()) {
            job.outputPath = defaultOutputPathForJob(job);
        }

        const auto found = ArtifactProjectManager::getInstance().findComposition(compositionId);
        if (found.success) {
            if (const auto comp = found.ptr.lock()) {
                const auto totalRange = comp->frameRange();
                const auto effectiveRange = effectiveRenderRangeForComposition(comp);
                job.startFrame = std::max(0, effectiveRange.startFrame);
                job.endFrame = std::max(job.startFrame + 1, effectiveRange.endFrame);
                job.frameRate = comp->frameRate().framerate();
                // Carry the composition's TimeCode so the render output gets a tmcd
                // track without the user re-entering it per job.
                job.startTimeCodeFrame = comp->startTimeCode().frame();
                job.dropFrame = comp->frameRate().hasDropframe();
                const QSize size = comp->effectiveCompositionSize();
                if (size.width() > 0 && size.height() > 0) {
                    job.resolutionWidth = size.width();
                    job.resolutionHeight = size.height();
                }
                if (totalRange.duration() <= 0 && effectiveRange.count() <= 0) {
                    job.startFrame = 0;
                    job.endFrame = 100;
                }
                // 音声ありコンポジションは音声統合レンダーをデフォルトで有効化
                if (comp->hasAudio()) {
                    job.integratedRenderEnabled = true;
                }
            }
        }

        impl_->queueManager.addJob(job);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::addMultipleRenderQueuesForComposition(
        const ArtifactCore::CompositionID& compositionId,
        const QString& compositionName,
        const QVector<QString>& presetIds)
    {
        for (const auto& presetId : presetIds) {
            addRenderQueueWithPreset(compositionId, compositionName, presetId);
        }
    }

    void ArtifactRenderQueueService::removeRenderQueue() {
        const int count = impl_->queueManager.jobCount();
        if (count <= 0) {
            return;
        }
        impl_->queueManager.removeJob(count - 1);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::removeRenderQueueAt(int index) {
        if (index < 0 || index >= impl_->queueManager.jobCount()) {
            return;
        }
        impl_->queueManager.removeJob(index);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::removeRenderQueuesAt(const QList<int>& indices) {
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount()) {
                uniqueIndices.insert(index);
            }
        }
        for (auto it = uniqueIndices.rbegin(); it != uniqueIndices.rend(); ++it) {
            impl_->queueManager.removeJob(*it);
        }
        if (!uniqueIndices.empty()) impl_->syncCoreQueueModel();
        return static_cast<int>(uniqueIndices.size());
    }

    void ArtifactRenderQueueService::duplicateRenderQueueAt(int index)
    {
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            return;
        }
        const ArtifactRenderJob source = impl_->queueManager.getJob(index);
        ArtifactRenderJob copy = source;
        copy.status = ArtifactRenderJob::Status::Pending;
        copy.progress = 0;
        copy.errorMessage.clear();
        if (!copy.compositionName.trimmed().isEmpty()) {
            copy.compositionName += QStringLiteral(" Copy");
        }

        impl_->queueManager.addJob(copy);
        // 複製ジョブの進捗率 0% を即座に UI に反映
        const int newIndex = impl_->queueManager.jobCount() - 1;
        if (impl_->jobProgressChanged) {
            impl_->jobProgressChanged(newIndex, 0);
        }
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::moveRenderQueue(int fromIndex, int toIndex)
    {
        const int count = impl_->queueManager.jobCount();
        if (fromIndex < 0 || fromIndex >= count || toIndex < 0 || toIndex >= count || fromIndex == toIndex) {
            return;
        }
        impl_->queueManager.moveJob(fromIndex, toIndex);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::startRenderQueueAt(int index)
    {
        startRenderQueuesAt(QList<int>{index});
    }

    int ArtifactRenderQueueService::startRenderQueuesAt(const QList<int>& indices) {
        if (impl_->isRendering_.load(std::memory_order_acquire)) {
            impl_->publishLogNotice(QStringLiteral(
                "Render is already in progress; start request ignored."));
            return 0;
        }
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount()) {
                uniqueIndices.insert(index);
            }
        }

        // A selected job cannot complete while an unfinished dependency is
        // excluded from the run. Include the transitive dependency closure,
        // while leaving already completed jobs untouched.
        bool dependenciesAdded = true;
        while (dependenciesAdded) {
            dependenciesAdded = false;
            for (const int index : std::vector<int>(uniqueIndices.begin(), uniqueIndices.end())) {
                const auto job = impl_->queueManager.getJob(index);
                for (const QString& dependency : job.dependsOn) {
                    for (int candidate = 0;
                         candidate < impl_->queueManager.jobCount(); ++candidate) {
                        const auto dependencyJob = impl_->queueManager.getJob(candidate);
                        if (dependencyJob.jobName != dependency ||
                            dependencyJob.status == ArtifactRenderJob::Status::Completed ||
                            dependencyJob.status == ArtifactRenderJob::Status::Failed ||
                            dependencyJob.status == ArtifactRenderJob::Status::Canceled) {
                            continue;
                        }
                        if (uniqueIndices.insert(candidate).second) {
                            dependenciesAdded = true;
                        }
                        break;
                    }
                }
            }
        }

        // Detect cycles in the pending dependency closure before starting any
        // job.  Otherwise iteration order could start a parent before the
        // cycle is discovered by the worker scheduler.
        std::map<int, int> dependencyVisitState;
        std::vector<int> dependencyPath;
        std::set<int> cyclicIndices;
        const auto findDependencyIndex = [&](const QString& dependencyName) {
            for (int candidate = 0;
                 candidate < impl_->queueManager.jobCount(); ++candidate) {
                if (impl_->queueManager.getJob(candidate).jobName == dependencyName) {
                    return candidate;
                }
            }
            return -1;
        };
        const auto visitDependency = [&](int index, auto&& self) -> void {
            dependencyVisitState[index] = 1;
            dependencyPath.push_back(index);
            const auto job = impl_->queueManager.getJob(index);
            for (const QString& dependencyName : job.dependsOn) {
                const int dependencyIndex = findDependencyIndex(dependencyName);
                if (dependencyIndex < 0 || !uniqueIndices.contains(dependencyIndex) ||
                    impl_->queueManager.getJob(dependencyIndex).status != ArtifactRenderJob::Status::Pending) {
                    continue;
                }
                const int dependencyState = dependencyVisitState[dependencyIndex];
                if (dependencyState == 0) {
                    self(dependencyIndex, self);
                } else if (dependencyState == 1) {
                    const auto cycleStart = std::find(
                        dependencyPath.begin(), dependencyPath.end(), dependencyIndex);
                    if (cycleStart != dependencyPath.end()) {
                        cyclicIndices.insert(cycleStart, dependencyPath.end());
                    }
                }
            }
            dependencyPath.pop_back();
            dependencyVisitState[index] = 2;
        };
        for (const int index : uniqueIndices) {
            if (impl_->queueManager.getJob(index).status == ArtifactRenderJob::Status::Pending &&
                dependencyVisitState[index] == 0) {
                visitDependency(index, visitDependency);
            }
        }

        int started = 0;
        bool changed = false;
        QSet<QString> reservedOutputPaths;
        for (int candidate = 0;
             candidate < impl_->queueManager.jobCount(); ++candidate) {
            const auto queued = impl_->queueManager.getJob(candidate);
            if (queued.status == ArtifactRenderJob::Status::Rendering) {
                const QString key = outputPathReservationKey(queued);
                if (!key.isEmpty()) reservedOutputPaths.insert(key);
            }
        }
        for (const int index : uniqueIndices) {
            const auto currentJob = impl_->queueManager.getJob(index);
            if (currentJob.status != ArtifactRenderJob::Status::Pending) {
                continue;
            }
            if (cyclicIndices.contains(index)) {
                impl_->queueManager.markJobFailed(
                    index, QStringLiteral("Dependency cycle detected"));
                changed = true;
                continue;
            }

            QStringList dependencyErrors;
            for (const QString& dependencyName : currentJob.dependsOn) {
                const int dependencyIndex = findDependencyIndex(dependencyName);
                if (dependencyIndex < 0) {
                    dependencyErrors.append(
                        QStringLiteral("Missing dependency: %1").arg(dependencyName));
                    continue;
                }
                const auto dependencyJob = impl_->queueManager.getJob(dependencyIndex);
                if (dependencyJob.status == ArtifactRenderJob::Status::Failed ||
                    dependencyJob.status == ArtifactRenderJob::Status::Canceled) {
                    dependencyErrors.append(
                        QStringLiteral("Dependency '%1' is %2")
                            .arg(dependencyName)
                            .arg(dependencyJob.status == ArtifactRenderJob::Status::Failed
                                     ? QStringLiteral("failed")
                                     : QStringLiteral("canceled")));
                }
            }
            if (!dependencyErrors.isEmpty()) {
                impl_->queueManager.markJobFailed(
                    index,
                    QStringLiteral("Dependency validation failed: %1")
                        .arg(dependencyErrors.join(QStringLiteral("; "))));
                changed = true;
                continue;
            }

            const auto selectiveJob = impl_->queueManager.getJob(index);
            QString resolvedOutput;
            QString versionError;
            if (!resolveOutputPath(selectiveJob,
                                   selectiveJob.autoVersionOutput,
                                   reservedOutputPaths,
                                   &resolvedOutput,
                                   &versionError)) {
                impl_->queueManager.markJobFailed(
                    index, QStringLiteral("Output path versioning failed: %1")
                               .arg(versionError));
                changed = true;
                continue;
            }
            if (resolvedOutput != selectiveJob.outputPath.trimmed()) {
                impl_->queueManager.setJobOutputPath(index, resolvedOutput);
            }

            const auto preflight = preflightRenderQueueAt(index);
            if (preflight.hasErrors()) {
                impl_->queueManager.markJobFailed(index, summarizePreflightDiagnostics(preflight));
                changed = true;
                continue;
            }
            impl_->queueManager.startRendering(index);
            ArtifactRenderJob resolvedJob = selectiveJob;
            resolvedJob.outputPath = resolvedOutput;
            const QString outputKey = outputPathReservationKey(resolvedJob);
            if (!outputKey.isEmpty()) reservedOutputPaths.insert(outputKey);
            impl_->selectiveJobIndices_.insert(index);
            ++started;
            changed = true;
        }
        if (changed) {
            impl_->selectiveRun_ = started > 0;
            impl_->syncCoreQueueModel();
            if (started > 0) {
                impl_->shutdownRequested_.store(false, std::memory_order_release);
                startAllJobs();
            }
        }
        return started;
    }

    void ArtifactRenderQueueService::pauseRenderQueueAt(int index)
    {
        if (index < 0 || index >= impl_->queueManager.jobCount()) {
            return;
        }
        impl_->queueManager.pauseRendering(index);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::pauseRenderQueuesAt(const QList<int>& indices) {
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount())
                uniqueIndices.insert(index);
        }
        int changed = 0;
        for (const int index : uniqueIndices) {
            if (impl_->queueManager.getJob(index).status == ArtifactRenderJob::Status::Rendering) {
                impl_->queueManager.pauseRendering(index);
                ++changed;
            }
        }
        if (changed > 0) impl_->syncCoreQueueModel();
        return changed;
    }

    int ArtifactRenderQueueService::resumeRenderQueuesAt(const QList<int>& indices) {
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount())
                uniqueIndices.insert(index);
        }
        int changed = 0;
        for (const int index : uniqueIndices) {
            if (impl_->queueManager.getJob(index).status == ArtifactRenderJob::Status::Pending) {
                impl_->queueManager.startRendering(index);
                ++changed;
            }
        }
        if (changed > 0) impl_->syncCoreQueueModel();
        return changed;
    }

    void ArtifactRenderQueueService::cancelRenderQueueAt(int index)
    {
        if (index < 0 || index >= impl_->queueManager.jobCount()) {
            return;
        }
        impl_->queueManager.cancelRendering(index);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::cancelRenderQueuesAt(const QList<int>& indices) {
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount())
                uniqueIndices.insert(index);
        }
        int changed = 0;
        for (const int index : uniqueIndices) {
            const auto status = impl_->queueManager.getJob(index).status;
            if (status == ArtifactRenderJob::Status::Pending
                || status == ArtifactRenderJob::Status::Rendering) {
                impl_->queueManager.cancelRendering(index);
                ++changed;
            }
        }
        if (changed > 0) impl_->syncCoreQueueModel();
        return changed;
    }

    void ArtifactRenderQueueService::removeAllRenderQueues() {
        impl_->queueManager.removeAllJobs();
        impl_->syncCoreQueueModel();
        impl_->persistQueueState();
    }

    void ArtifactRenderQueueService::removeRenderQueuesForComposition(const ArtifactCore::CompositionID& compositionId)
    {
        impl_->queueManager.removeJobsForComposition(compositionId);
        impl_->syncCoreQueueModel();
    }

    bool ArtifactRenderQueueService::hasRenderQueueForComposition(const ArtifactCore::CompositionID& compositionId) const
    {
        return impl_->queueManager.hasJobForComposition(compositionId);
    }

    int ArtifactRenderQueueService::renderQueueCountForComposition(const ArtifactCore::CompositionID& compositionId) const
    {
        return impl_->queueManager.countJobsForComposition(compositionId);
    }

    ArtifactCore::CompositionID ArtifactRenderQueueService::jobCompositionIdAt(int index) const
    {
        return impl_->queueManager.jobCompositionIdAt(index);
    }

    QString ArtifactRenderQueueService::jobCompositionNameAt(int index) const
    {
        return impl_->queueManager.jobCompositionNameAt(index);
    }

    QString ArtifactRenderQueueService::jobNameAt(int index) const
    {
        return impl_->queueManager.jobNameAt(index);
    }

    void ArtifactRenderQueueService::setJobNameAt(int index, const QString& name)
    {
        impl_->queueManager.setJobName(index, name.trimmed());
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobPriorityAt(int index) const {
        return impl_->queueManager.jobPriorityAt(index);
    }

    void ArtifactRenderQueueService::setJobPriorityAt(int index, int priority) {
        impl_->queueManager.setJobPriority(index, priority);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::setJobPriorityForIndices(
        const QList<int>& indices, int priority) {
        int changed = 0;
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index < 0 || index >= impl_->queueManager.jobCount()
                || !uniqueIndices.insert(index).second) continue;
            impl_->queueManager.setJobPriority(index, priority);
            ++changed;
        }
        if (changed > 0) impl_->syncCoreQueueModel();
        return changed;
    }

    int ArtifactRenderQueueService::jobTimeoutMsAt(int index) const {
        return impl_->queueManager.jobTimeoutMsAt(index);
    }

    void ArtifactRenderQueueService::setJobTimeoutMsAt(int index, int timeoutMs) {
        impl_->queueManager.setJobTimeoutMs(index, timeoutMs);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobFrameTimeoutMsAt(int index) const {
        return impl_->queueManager.jobFrameTimeoutMsAt(index);
    }

    void ArtifactRenderQueueService::setJobFrameTimeoutMsAt(int index, int timeoutMs) {
        impl_->queueManager.setJobFrameTimeoutMs(index, timeoutMs);
        impl_->syncCoreQueueModel();
    }

    QStringList ArtifactRenderQueueService::jobDependenciesAt(int index) const {
        return impl_->queueManager.jobDependenciesAt(index);
    }

    void ArtifactRenderQueueService::setJobDependenciesAt(
        int index, const QStringList& dependencies) {
        impl_->queueManager.setJobDependencies(index, dependencies);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobWorkerPoolAt(int index) const {
        return impl_->queueManager.jobWorkerPoolAt(index);
    }

    void ArtifactRenderQueueService::setJobWorkerPoolAt(
        int index, const QString& pool) {
        impl_->queueManager.setJobWorkerPool(index, pool);
        impl_->syncCoreQueueModel();
    }

    QJsonObject ArtifactRenderQueueService::jobWorkerRequirementsAt(int index) const {
        return impl_->queueManager.jobWorkerRequirementsAt(index);
    }

    void ArtifactRenderQueueService::setJobWorkerRequirementsAt(
        int index, const QJsonObject& requirements) {
        impl_->queueManager.setJobWorkerRequirements(index, requirements);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobStatusAt(int index) const
    {
        return impl_->queueManager.jobStatusAt(index);
    }

    int ArtifactRenderQueueService::jobProgressAt(int index) const
    {
        return impl_->queueManager.jobProgressAt(index);
    }

    QString ArtifactRenderQueueService::jobOutputPathAt(int index) const
    {
        return impl_->queueManager.jobOutputPathAt(index);
    }

    void ArtifactRenderQueueService::setJobOutputPathAt(int index, const QString& outputPath)
    {
        impl_->queueManager.setJobOutputPath(index, outputPath.trimmed());
        impl_->syncCoreQueueModel();
    }

    bool ArtifactRenderQueueService::jobIntegratedRenderEnabledAt(int index) const
    {
        return impl_->queueManager.jobIntegratedRenderEnabledAt(index);
    }

    void ArtifactRenderQueueService::setJobIntegratedRenderEnabledAt(int index, bool enabled)
    {
        impl_->queueManager.setJobIntegratedRenderEnabled(index, enabled);
        impl_->syncCoreQueueModel();
    }

    bool ArtifactRenderQueueService::jobMultiChannelEnabledAt(int index) const
    {
        return impl_->queueManager.jobMultiChannelEnabledAt(index);
    }

    void ArtifactRenderQueueService::setJobMultiChannelEnabledAt(int index, bool enabled)
    {
        impl_->queueManager.setJobMultiChannelEnabled(index, enabled);
        impl_->syncCoreQueueModel();
    }

    QStringList ArtifactRenderQueueService::jobMultiChannelChannelsAt(int index) const
    {
        return impl_->queueManager.jobMultiChannelChannelsAt(index);
    }

    void ArtifactRenderQueueService::setJobMultiChannelChannelsAt(int index, const QStringList& channels)
    {
        impl_->queueManager.setJobMultiChannelChannels(index, channels);
        impl_->syncCoreQueueModel();
    }

    bool ArtifactRenderQueueService::jobDeepExportEnabledAt(int index) const
    {
        return impl_->queueManager.jobDeepExportEnabledAt(index);
    }

    void ArtifactRenderQueueService::setJobDeepExportEnabledAt(int index, bool enabled)
    {
        impl_->queueManager.setJobDeepExportEnabled(index, enabled);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobFramePaddingAt(int index) const
    {
        return impl_->queueManager.jobFramePaddingAt(index);
    }

    void ArtifactRenderQueueService::setJobFramePaddingAt(int index, int padding)
    {
        impl_->queueManager.setJobFramePadding(index, padding);
        impl_->syncCoreQueueModel();
    }

    long long ArtifactRenderQueueService::jobStartTimeCodeFrameAt(int index) const
    {
        return impl_->queueManager.jobStartTimeCodeFrameAt(index);
    }

    bool ArtifactRenderQueueService::jobDropFrameAt(int index) const
    {
        return impl_->queueManager.jobDropFrameAt(index);
    }

    void ArtifactRenderQueueService::setJobTimeCodeAt(int index, long long startTimeCodeFrame, bool dropFrame)
    {
        impl_->queueManager.setJobTimeCode(index, startTimeCodeFrame, dropFrame);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobBitDepthAt(int index) const
    {
        return impl_->queueManager.jobBitDepthAt(index);
    }

    void ArtifactRenderQueueService::setJobBitDepthAt(int index, int bitDepth)
    {
        impl_->queueManager.setJobBitDepth(index, bitDepth);
        impl_->syncCoreQueueModel();
    }

    ArtifactRenderJob::RateControlMode ArtifactRenderQueueService::jobRateControlModeAt(int index) const
    {
        return impl_->queueManager.jobRateControlModeAt(index);
    }

    void ArtifactRenderQueueService::setJobRateControlModeAt(int index, ArtifactRenderJob::RateControlMode mode)
    {
        impl_->queueManager.setJobRateControlMode(index, mode);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobCrfAt(int index) const
    {
        return impl_->queueManager.jobCrfAt(index);
    }

    void ArtifactRenderQueueService::setJobCrfAt(int index, int crf)
    {
        impl_->queueManager.setJobCrf(index, crf);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobExrCompressionAt(int index) const
    {
        return impl_->queueManager.jobExrCompressionAt(index);
    }

    void ArtifactRenderQueueService::setJobExrCompressionAt(int index, const QString& compression)
    {
        impl_->queueManager.setJobExrCompression(index, compression);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobAlphaStateAt(int index) const
    {
        return impl_->queueManager.jobAlphaStateAt(index);
    }

    void ArtifactRenderQueueService::setJobAlphaStateAt(int index, const QString& state)
    {
        impl_->queueManager.setJobAlphaState(index, state);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobAudioSourcePathAt(int index) const
    {
        return impl_->queueManager.jobAudioSourcePathAt(index);
    }

    void ArtifactRenderQueueService::setJobAudioSourcePathAt(int index, const QString& path)
    {
        impl_->queueManager.setJobAudioSourcePath(index, path);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobAudioCodecAt(int index) const
    {
        return impl_->queueManager.jobAudioCodecAt(index);
    }

    void ArtifactRenderQueueService::setJobAudioCodecAt(int index, const QString& codec)
    {
        impl_->queueManager.setJobAudioCodec(index, codec);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobAudioBitrateKbpsAt(int index) const
    {
        return impl_->queueManager.jobAudioBitrateKbpsAt(index);
    }

    void ArtifactRenderQueueService::setJobAudioBitrateKbpsAt(int index, int bitrateKbps)
    {
        impl_->queueManager.setJobAudioBitrateKbps(index, bitrateKbps);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobAudioChannelModeAt(int index) const
    {
        return impl_->queueManager.jobAudioChannelModeAt(index);
    }

    void ArtifactRenderQueueService::setJobAudioChannelModeAt(int index, const QString& mode)
    {
        impl_->queueManager.setJobAudioChannelMode(index, mode);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobAudioSampleRateAt(int index) const
    {
        return impl_->queueManager.jobAudioSampleRateAt(index);
    }

    void ArtifactRenderQueueService::setJobAudioSampleRateAt(int index, int sampleRate)
    {
        impl_->queueManager.setJobAudioSampleRate(index, sampleRate);
        impl_->syncCoreQueueModel();
    }

    bool ArtifactRenderQueueService::jobFrameRangeAt(int index, int* startFrame, int* endFrame) const
    {
        return impl_->queueManager.jobFrameRangeAt(index, startFrame, endFrame);
    }

    void ArtifactRenderQueueService::setJobFrameRangeAt(int index, int startFrame, int endFrame)
    {
        impl_->queueManager.setJobFrameRange(index, startFrame, endFrame);
        impl_->syncCoreQueueModel();
    }

    QVariantMap ArtifactRenderQueueService::jobSelectiveSettingsAt(int index) const
    {
        if (index < 0 || index >= impl_->queueManager.jobCount()) return {};
        const auto job = impl_->queueManager.getJob(index);
        QVariantMap settings;
        settings.insert(QStringLiteral("frameRangeMode"),
                        static_cast<int>(job.frameRangeMode));
        QVariantList selectedRanges;
        for (const auto& range : job.selectedFrameRanges) {
            QVariantMap rangeValue;
            rangeValue.insert(QStringLiteral("start"), range.first);
            rangeValue.insert(QStringLiteral("end"), range.second);
            selectedRanges.append(rangeValue);
        }
        settings.insert(QStringLiteral("selectedFrameRanges"), selectedRanges);
        settings.insert(QStringLiteral("regionMode"),
                        static_cast<int>(job.regionMode));
        settings.insert(QStringLiteral("cropX"), job.cropX);
        settings.insert(QStringLiteral("cropY"), job.cropY);
        settings.insert(QStringLiteral("cropW"), job.cropW);
        settings.insert(QStringLiteral("cropH"), job.cropH);
        settings.insert(QStringLiteral("layerFilterMode"),
                        static_cast<int>(job.layerFilterMode));
        auto idsToStrings = [](const QList<ArtifactCore::LayerID>& ids) {
            QStringList values;
            for (const auto& id : ids) values.append(id.toString());
            return values;
        };
        settings.insert(QStringLiteral("layerWhitelist"), idsToStrings(job.layerWhitelist));
        settings.insert(QStringLiteral("layerBlacklist"), idsToStrings(job.layerBlacklist));
        settings.insert(QStringLiteral("excludeGuideLayers"), job.excludeGuideLayers);
        settings.insert(QStringLiteral("excludeAdjustmentLayers"), job.excludeAdjustmentLayers);
        settings.insert(QStringLiteral("splitPasses"), job.splitPasses);
        settings.insert(QStringLiteral("resolutionPreset"),
                        static_cast<int>(job.resolutionPreset));
        QVariantList passes;
        for (const auto& pass : job.renderPasses) {
            QVariantMap value;
            value.insert(QStringLiteral("name"), pass.name);
            value.insert(QStringLiteral("layerFilter"), static_cast<int>(pass.layerFilter));
            value.insert(QStringLiteral("layerIds"), idsToStrings(pass.layerIds));
            value.insert(QStringLiteral("enabled"), pass.enabled);
            value.insert(QStringLiteral("overrideChannels"), pass.overrideChannels);
            value.insert(QStringLiteral("channels"), pass.channels);
            value.insert(QStringLiteral("overrideDeepExport"), pass.overrideDeepExport);
            value.insert(QStringLiteral("deepExport"), pass.deepExport);
            passes.append(value);
        }
        settings.insert(QStringLiteral("renderPasses"), passes);
        return settings;
    }

    bool ArtifactRenderQueueService::setJobSelectiveSettingsAt(
        int index, const QVariantMap& settings)
    {
        if (index < 0 || index >= impl_->queueManager.jobCount()) return false;
        auto job = impl_->queueManager.getJob(index);
        const auto boundedEnum = [](int value, int maximum, int fallback) {
            return value >= 0 && value <= maximum ? value : fallback;
        };
        job.frameRangeMode = static_cast<ArtifactRenderJob::FrameRangeMode>(
            boundedEnum(settings.value(QStringLiteral("frameRangeMode"),
                                      static_cast<int>(job.frameRangeMode)).toInt(),
                        static_cast<int>(ArtifactRenderJob::FrameRangeMode::SingleFrame),
                        static_cast<int>(ArtifactRenderJob::FrameRangeMode::Composition)));
        if (settings.contains(QStringLiteral("selectedFrameRanges"))) {
            job.selectedFrameRanges.clear();
            for (const auto& raw : settings.value(QStringLiteral("selectedFrameRanges")).toList()) {
                const QVariantMap range = raw.toMap();
                const int start = range.value(QStringLiteral("start"), -1).toInt();
                const int end = range.value(QStringLiteral("end"), -1).toInt();
                if (start >= 0 && end > start) {
                    job.selectedFrameRanges.append(qMakePair(start, end));
                }
            }
        }
        job.regionMode = static_cast<ArtifactRenderJob::RegionMode>(
            boundedEnum(settings.value(QStringLiteral("regionMode"),
                                      static_cast<int>(job.regionMode)).toInt(),
                        static_cast<int>(ArtifactRenderJob::RegionMode::CustomCrop),
                        static_cast<int>(ArtifactRenderJob::RegionMode::Full)));
        job.cropX = settings.value(QStringLiteral("cropX"), job.cropX).toInt();
        job.cropY = settings.value(QStringLiteral("cropY"), job.cropY).toInt();
        job.cropW = std::max(0, settings.value(QStringLiteral("cropW"), job.cropW).toInt());
        job.cropH = std::max(0, settings.value(QStringLiteral("cropH"), job.cropH).toInt());
        job.layerFilterMode = static_cast<ArtifactRenderJob::LayerFilterMode>(
            boundedEnum(settings.value(QStringLiteral("layerFilterMode"),
                                      static_cast<int>(job.layerFilterMode)).toInt(),
                        static_cast<int>(ArtifactRenderJob::LayerFilterMode::Custom),
                        static_cast<int>(ArtifactRenderJob::LayerFilterMode::All)));
        const auto stringsToIds = [](const QVariant& value) {
            QList<ArtifactCore::LayerID> ids;
            for (const auto& text : value.toStringList()) {
                if (!text.trimmed().isEmpty()) ids.append(ArtifactCore::LayerID(text));
            }
            return ids;
        };
        if (settings.contains(QStringLiteral("layerWhitelist"))) {
            job.layerWhitelist = stringsToIds(settings.value(QStringLiteral("layerWhitelist")));
        }
        if (settings.contains(QStringLiteral("layerBlacklist"))) {
            job.layerBlacklist = stringsToIds(settings.value(QStringLiteral("layerBlacklist")));
        }
        job.excludeGuideLayers = settings.value(QStringLiteral("excludeGuideLayers"),
                                                job.excludeGuideLayers).toBool();
        job.excludeAdjustmentLayers = settings.value(QStringLiteral("excludeAdjustmentLayers"),
                                                      job.excludeAdjustmentLayers).toBool();
        job.splitPasses = settings.value(QStringLiteral("splitPasses"), job.splitPasses).toBool();
        job.resolutionPreset = static_cast<ArtifactRenderJob::ResolutionPreset>(
            boundedEnum(settings.value(QStringLiteral("resolutionPreset"),
                                      static_cast<int>(job.resolutionPreset)).toInt(),
                        static_cast<int>(ArtifactRenderJob::ResolutionPreset::Quarter),
                        static_cast<int>(ArtifactRenderJob::ResolutionPreset::Composition)));
        if (settings.contains(QStringLiteral("renderPasses"))) {
            job.renderPasses.clear();
            qsizetype passCount = 0;
            for (const auto& raw : settings.value(QStringLiteral("renderPasses")).toList()) {
                if (passCount++ >= 256) break;
                const QVariantMap value = raw.toMap();
                ArtifactRenderJob::RenderPassConfig pass;
                pass.name = value.value(QStringLiteral("name")).toString().trimmed();
                pass.layerFilter = static_cast<ArtifactRenderJob::LayerFilterMode>(
                    boundedEnum(value.value(QStringLiteral("layerFilter"), 0).toInt(),
                                static_cast<int>(ArtifactRenderJob::LayerFilterMode::Custom), 0));
                pass.layerIds = stringsToIds(value.value(QStringLiteral("layerIds")));
                pass.enabled = value.value(QStringLiteral("enabled"), true).toBool();
                pass.overrideChannels = value.value(QStringLiteral("overrideChannels"), false).toBool();
                qsizetype channelCount = 0;
                for (const auto& channel : value.value(QStringLiteral("channels")).toStringList()) {
                    if (channelCount++ >= 128) break;
                    pass.channels.append(channel);
                }
                pass.overrideDeepExport = value.value(QStringLiteral("overrideDeepExport"), false).toBool();
                pass.deepExport = value.value(QStringLiteral("deepExport"), false).toBool();
                if (!pass.name.isEmpty()) job.renderPasses.append(pass);
            }
        }

        impl_->queueManager.updateJob(index, job);
        impl_->syncCoreQueueModel();
        return true;
    }

    void ArtifactRenderQueueService::Impl::expandEnabledRenderPasses() {
            const int count = queueManager.jobCount();
            QList<ArtifactRenderJob> expanded;
            expanded.reserve(count);
            const auto passOutputPath = [](const QString& path, const QString& passName) {
                const QFileInfo info(path);
                QString safeName = passName.trimmed();
                safeName.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]+")),
                                 QStringLiteral("_"));
                if (safeName.isEmpty()) safeName = QStringLiteral("pass");
                const QString base = info.completeBaseName().isEmpty()
                    ? QStringLiteral("render") : info.completeBaseName();
                const QString suffix = info.suffix();
                const QString fileName = base + QStringLiteral("_") + safeName +
                    (suffix.isEmpty() ? QString() : QStringLiteral(".") + suffix);
                return info.dir().filePath(fileName);
            };

            QSet<QString> occupiedOutputPaths;
            for (int i = 0; i < count; ++i) {
                const ArtifactRenderJob existingJob = queueManager.getJob(i);
                if (!existingJob.splitPasses || existingJob.renderPasses.isEmpty()) {
                    const QString output = existingJob.outputPath.trimmed();
                    if (!output.isEmpty()) {
                        occupiedOutputPaths.insert(output.toCaseFolded());
                    }
                }
            }
            for (int i = 0; i < count; ++i) {
                const ArtifactRenderJob job = queueManager.getJob(i);
                QList<ArtifactRenderJob::RenderPassConfig> passes;
                for (const auto& pass : job.renderPasses) {
                    if (pass.enabled) passes.append(pass);
                }
                if (!job.splitPasses || passes.isEmpty()) {
                    expanded.append(job);
                    continue;
                }
                for (const auto& pass : passes) {
                    ArtifactRenderJob passJob = job;
                    const QString basePassPath = passOutputPath(job.outputPath, pass.name);
                    QString passPath = basePassPath;
                    int collisionIndex = 2;
                    while (occupiedOutputPaths.contains(passPath.toCaseFolded())) {
                        const QFileInfo pathInfo(basePassPath);
                        const QString stem = pathInfo.completeBaseName();
                        const QString suffix = pathInfo.suffix();
                        passPath = pathInfo.dir().filePath(
                            QStringLiteral("%1_%2%3")
                                .arg(stem)
                                .arg(collisionIndex++)
                                .arg(suffix.isEmpty()
                                         ? QString()
                                         : QStringLiteral(".") + suffix));
                    }
                    occupiedOutputPaths.insert(passPath.toCaseFolded());
                    passJob.jobName = (job.jobName.trimmed().isEmpty()
                        ? job.compositionName : job.jobName) +
                        QStringLiteral(" / ") + pass.name;
                    passJob.outputPath = passPath;
                    passJob.splitPasses = false;
                    passJob.renderPasses.clear();
                    passJob.layerFilterMode = pass.layerFilter;
                    passJob.layerWhitelist = pass.layerIds;
                    if (pass.overrideChannels) {
                        passJob.multiChannelExportEnabled = !pass.channels.isEmpty();
                        passJob.multiChannelExportChannels = pass.channels;
                    }
                    if (pass.overrideDeepExport) {
                        passJob.deepExportEnabled = pass.deepExport;
                        // Deep EXR implies the Beauty/RGBA/Depth AOVs, same as
                        // the job-level setter.
                        if (pass.deepExport) {
                            passJob.multiChannelExportEnabled = true;
                        }
                    }
                    passJob.status = ArtifactRenderJob::Status::Pending;
                    passJob.progress = 0;
                    expanded.append(passJob);
                }
            }

            if (expanded.size() == count) return;
            queueManager.removeAllJobs();
            for (const auto& job : expanded) queueManager.addJob(job);
        }

    void ArtifactRenderQueueService::Impl::expandSelectedFrameRanges() {
            const int count = queueManager.jobCount();
            QList<ArtifactRenderJob> expanded;
            expanded.reserve(count);
            bool replacedSelectedRanges = false;
            const auto rangeOutputPath = [](const QString& path, int start, int end) {
                const QFileInfo info(path);
                const QString base = info.completeBaseName().isEmpty()
                    ? QStringLiteral("render") : info.completeBaseName();
                const QString suffix = info.suffix();
                const QString fileName = QStringLiteral("%1_f%2-%3%4")
                    .arg(base).arg(start).arg(end)
                    .arg(suffix.isEmpty() ? QString() : QStringLiteral(".") + suffix);
                return info.dir().filePath(fileName);
            };

            for (int i = 0; i < count; ++i) {
                const ArtifactRenderJob job = queueManager.getJob(i);
                if (job.frameRangeMode != ArtifactRenderJob::FrameRangeMode::SelectedFrames ||
                    job.selectedFrameRanges.isEmpty()) {
                    expanded.append(job);
                    continue;
                }
                QList<QPair<int, int>> normalizedRanges;
                for (const auto& range : job.selectedFrameRanges) {
                    // Composition timelines may legitimately start before
                    // frame zero. Validate the half-open interval itself and
                    // let the composition range clamp it later.
                    if (range.second <= range.first) continue;
                    normalizedRanges.append(range);
                }
                std::sort(normalizedRanges.begin(), normalizedRanges.end(),
                          [](const auto& left, const auto& right) {
                              return left.first < right.first;
                          });
                QList<QPair<int, int>> mergedRanges;
                for (const auto& range : normalizedRanges) {
                    if (!mergedRanges.isEmpty() &&
                        range.first <= mergedRanges.last().second) {
                        mergedRanges.last().second = std::max(
                            mergedRanges.last().second, range.second);
                    } else {
                        mergedRanges.append(range);
                    }
                }
                int appendedRanges = 0;
                for (const auto& range : mergedRanges) {
                    ArtifactRenderJob rangeJob = job;
                    rangeJob.frameRangeMode = ArtifactRenderJob::FrameRangeMode::Custom;
                    rangeJob.selectedFrameRanges.clear();
                    rangeJob.startFrame = range.first;
                    rangeJob.endFrame = range.second;
                    rangeJob.outputPath = rangeOutputPath(job.outputPath,
                                                           range.first, range.second);
                    rangeJob.jobName = (job.jobName.trimmed().isEmpty()
                        ? job.compositionName : job.jobName) +
                        QStringLiteral(" / Frames %1-%2").arg(range.first).arg(range.second);
                    rangeJob.status = ArtifactRenderJob::Status::Pending;
                    rangeJob.progress = 0;
                    expanded.append(rangeJob);
                    ++appendedRanges;
                    replacedSelectedRanges = true;
                }
                if (appendedRanges == 0) {
                    expanded.append(job);
                }
            }

            if (!replacedSelectedRanges) return;
            queueManager.removeAllJobs();
            for (const auto& job : expanded) queueManager.addJob(job);
        }
    bool ArtifactRenderQueueService::jobOutputSettingsAt(
        int index,
        QString* outputFormat,
        QString* codec,
        QString* codecProfile,
        int* width,
        int* height,
        double* fps,
        int* bitrateKbps) const
    {
        return impl_->queueManager.jobOutputSettingsAt(index, outputFormat, codec, codecProfile, width, height, fps, bitrateKbps);
    }

    bool ArtifactRenderQueueService::jobOutputSettingsAt(
        int index,
        QString* outputFormat,
        QString* codec,
        int* width,
        int* height,
        double* fps,
        int* bitrateKbps) const
    {
        QString codecProfile;
        return jobOutputSettingsAt(index, outputFormat, codec, &codecProfile, width, height, fps, bitrateKbps);
    }

    void ArtifactRenderQueueService::setJobOutputSettingsAt(
        int index,
        const QString& outputFormat,
        const QString& codec,
        const QString& codecProfile,
        int width,
        int height,
        double fps,
        int bitrateKbps)
    {
        impl_->queueManager.setJobOutputSettings(index, outputFormat, codec, codecProfile, width, height, fps, bitrateKbps);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::setJobOutputSettingsAt(
        int index,
        const QString& outputFormat,
        const QString& codec,
        int width,
        int height,
        double fps,
        int bitrateKbps)
    {
        setJobOutputSettingsAt(index, outputFormat, codec, QString(), width, height, fps, bitrateKbps);
    }

    QString ArtifactRenderQueueService::jobEncoderBackendAt(int index) const
    {
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            return QStringLiteral("auto");
        }
        return normalizeVideoEncodeBackendName(impl_->queueManager.getJob(index).encoderBackend);
    }

    void ArtifactRenderQueueService::setJobEncoderBackendAt(int index, const QString& backend)
    {
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            return;
        }
        auto job = impl_->queueManager.getJob(index);
        job.encoderBackend = normalizeVideoEncodeBackendName(backend);
        impl_->queueManager.updateJob(index, job);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobRenderBackendAt(int index) const
    {
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            return QStringLiteral("auto");
        }
        const QString backend = impl_->queueManager.getJob(index).renderBackend;
        return backend.trimmed().compare(QStringLiteral("external-cycles"), Qt::CaseInsensitive) == 0
            ? QStringLiteral("external-cycles") : normalizeRenderBackend(backend);
    }

    void ArtifactRenderQueueService::setJobRenderBackendAt(int index, const QString& backend)
    {
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            return;
        }
        auto job = impl_->queueManager.getJob(index);
        job.renderBackend = backend.trimmed().compare(
            QStringLiteral("external-cycles"), Qt::CaseInsensitive) == 0
            ? QStringLiteral("external-cycles")
            : normalizeRenderBackend(backend);
        impl_->queueManager.updateJob(index, job);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobErrorMessageAt(int index) const
    {
        return impl_->queueManager.jobErrorMessageAt(index);
    }

    ArtifactCore::DiagnosticResult ArtifactRenderQueueService::preflightRenderQueueAt(int index) const
    {
        ArtifactCore::DiagnosticResult result;
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render queue job index is out of range"),
                QStringLiteral("The requested job index %1 is outside the current queue size of %2.")
                    .arg(index)
                    .arg(count),
                QStringLiteral("Select a valid render queue job")));
            return result;
        }

        const auto job = impl_->queueManager.getJob(index);
        const QString compId = job.compositionId.toString();
        const QString jobName = job.jobName.trimmed().isEmpty() ? job.compositionName.trimmed() : job.jobName.trimmed();

        const QString outputPath = job.outputPath.trimmed();
        if (outputPath.isEmpty()) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render output path is empty"),
                QStringLiteral("Job '%1' does not have an output path.").arg(jobName),
                QStringLiteral("Set an output file path"),
                compId));
        } else {
            const QFileInfo outputInfo(outputPath);
            if (!outputInfo.dir().exists()) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::File,
                    QStringLiteral("Render output directory does not exist"),
                    QStringLiteral("The output directory '%1' is missing.").arg(outputInfo.absolutePath()),
                    QStringLiteral("Choose an existing output directory"),
                    compId));
            } else if (!QFileInfo(outputInfo.absolutePath()).isWritable()) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::File,
                    QStringLiteral("Render output directory is not writable"),
                    QStringLiteral("The output directory '%1' is not writable.")
                        .arg(outputInfo.absolutePath()),
                    QStringLiteral("Choose a writable output directory"),
                    compId));
            }
            if (outputInfo.exists() && outputInfo.isFile()) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::File,
                    QStringLiteral("Render output already exists"),
                    QStringLiteral("Rendering may overwrite the existing file '%1'.")
                        .arg(outputInfo.absoluteFilePath()),
                    QStringLiteral("Choose another path or enable versioning"),
                    compId));
            }
        }

        const QString outputFormat = Artifact::deriveContainerFromJob(job);
        const bool externalRendererConfigured = !qEnvironmentVariable(
            "ARTIFACT_RENDERER_EXECUTABLE").trimmed().isEmpty();
        const bool supportedFormat = isImageSequenceContainer(outputFormat)
            || isVideoContainer(outputFormat)
            || isAudioContainer(outputFormat)
            || outputFormat == QStringLiteral("svg");
        if (!supportedFormat && !externalRendererConfigured) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Unsupported render output format"),
                QStringLiteral("Job '%1' resolves to unsupported output format '%2'.")
                    .arg(jobName, outputFormat),
                QStringLiteral("Choose a supported image sequence or video format"),
                compId));
        }
        if (job.deepExportEnabled && outputFormat != QStringLiteral("exr")) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Deep export requires EXR"),
                QStringLiteral("Job '%1' requests Deep EXR but resolves to '%2'.")
                    .arg(jobName, outputFormat),
                QStringLiteral("Choose an EXR image-sequence output"),
                compId));
        }

        const QString normalizedCodec = normalizeCodecName(job.codec);
        const bool supportedCodec = normalizedCodec == QStringLiteral("h264")
            || normalizedCodec == QStringLiteral("h265")
            || normalizedCodec == QStringLiteral("prores")
            || normalizedCodec == QStringLiteral("mjpeg")
            || normalizedCodec == QStringLiteral("png")
            || normalizedCodec == QStringLiteral("gif")
            || normalizedCodec == QStringLiteral("apng")
            || normalizedCodec == QStringLiteral("webp")
            || normalizedCodec == QStringLiteral("vp9");
        const bool supportedAudioCodec = normalizedCodec == QStringLiteral("pcm_s16le") ||
            normalizedCodec == QStringLiteral("pcm_s24le") ||
            normalizedCodec == QStringLiteral("aac") ||
            normalizedCodec == QStringLiteral("mp3") ||
            normalizedCodec == QStringLiteral("flac") ||
            normalizedCodec == QStringLiteral("vorbis") ||
            normalizedCodec == QStringLiteral("opus");
        // 画像連番はコーデック名をコンテナ名から自動設定するため、
        // コーデック一覧での検証は動画・音声ジョブに限定する。
        const bool imageSequenceOutput =
            isImageSequenceContainer(outputFormat) ||
            outputFormat == QStringLiteral("svg");
        const bool codecAllowed = imageSequenceOutput || supportedCodec ||
            supportedAudioCodec;
        if (!codecAllowed && !externalRendererConfigured) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Unsupported render codec"),
                QStringLiteral("Job '%1' specifies unsupported codec '%2'.")
                    .arg(jobName, job.codec),
                QStringLiteral("Choose a supported codec"),
                compId));
        }
        // Alpha contract preflight: an explicit alpha request must survive the
        // chosen container/codec pair, otherwise the encoder silently drops it.
        const auto effectiveAlphaState = Artifact::effectiveAlphaStateForJob(job);
        const QString alphaStateLabel = Artifact::alphaStateName(effectiveAlphaState);
        if (job.alphaState != ArtifactRenderJob::AlphaState::Auto &&
            effectiveAlphaState == ArtifactRenderJob::AlphaState::AlphaOnly) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Alpha-only export is not supported"),
                QStringLiteral("Job '%1' requests alpha-only output, but the current encoder pipeline can only write RGB or RGB+Alpha.")
                    .arg(jobName),
                QStringLiteral("Choose opaque, straight or premultiplied alpha"),
                compId));
        }
        const bool alphaVideoJob =
            isVideoContainer(outputFormat) &&
            job.alphaState != ArtifactRenderJob::AlphaState::Auto &&
            Artifact::alphaStateCarriesAlpha(effectiveAlphaState);
        if (alphaVideoJob) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Info,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Alpha-capable encoder selected"),
                QStringLiteral("Job '%1' requests '%2' alpha; hardware/GPU backends are replaced by the software pipe encoder because they cannot carry alpha. The 'native' backend now applies the alpha pixel format directly.")
                    .arg(jobName, alphaStateLabel),
                QStringLiteral("Choose 'pipe' or 'native' as the encoder backend to make this explicit"),
                compId));
        }
        if (Artifact::alphaStateCarriesAlpha(effectiveAlphaState) &&
            isVideoContainer(outputFormat) &&
            !Artifact::outputFormatCarriesAlpha(job)) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Warning,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Alpha channel will be dropped"),
                QStringLiteral("Job '%1' requests '%2' alpha, but codec '%3' in a '%4' container cannot carry it.")
                    .arg(jobName, alphaStateLabel, normalizedCodec, outputFormat),
                QStringLiteral("Use WebM/VP9, MOV/ProRes 4444, WebP or a PNG sequence to keep transparency"),
                compId));
        }
        if (effectiveAlphaState == ArtifactRenderJob::AlphaState::Premultiplied) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Warning,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Premultiplied alpha needs an explicit boundary conversion"),
                QStringLiteral("Job '%1' requests premultiplied alpha; most video encoders expect straight alpha and may show bright edges.")
                    .arg(jobName),
                QStringLiteral("Use straight alpha for video output, or keep premultiplied material as an EXR sequence"),
                compId));
        }

        if (isAudioContainer(outputFormat) &&
            audioCodecForContainer(outputFormat).isEmpty() &&
            normalizedCodec != QStringLiteral("pcm_s16le") &&
            normalizedCodec != QStringLiteral("pcm_s24le") &&
            !externalRendererConfigured) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("WAV output requires a PCM audio codec"),
                QStringLiteral("Audio-only WAV jobs cannot use video codec '%1'.")
                    .arg(job.codec),
                QStringLiteral("Choose PCM 16-bit or PCM 24-bit"),
                compId));
        }

        // Warn when a depth that the chosen container cannot store was requested,
        // so the user is not surprised by an 8-bit file after asking for 32-bit.
        if (job.bitDepth != 8) {
            const QString ext = QFileInfo(outputSequenceExtension(job)).suffix().toLower();
            const bool dpxDepth = ext == QStringLiteral("dpx") &&
                (job.bitDepth == 10 || job.bitDepth == 12 ||
                 job.bitDepth == 16 || job.bitDepth == 32);
            const bool floatOrHalfDepth =
                (job.bitDepth == 16 || job.bitDepth == 32) &&
                (ext == QStringLiteral("exr") || ext == QStringLiteral("tiff") ||
                 ext == QStringLiteral("tif"));
            const bool supportsDepth = dpxDepth || floatOrHalfDepth;
            if (!supportsDepth) {
                const QString depthAction =
                    job.bitDepth == 10 || job.bitDepth == 12
                        ? QStringLiteral("Use DPX for 10/12-bit output")
                        : QStringLiteral("Use DPX, EXR, or TIFF for high bit-depth output");
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Output format ignores the requested bit depth"),
                    QStringLiteral("The '%1' format cannot store %2-bit samples; the file will be written at 8-bit.")
                        .arg(ext.isEmpty() ? QStringLiteral("selected") : ext)
                        .arg(job.bitDepth),
                    depthAction,
                    compId));
            } else if (!job.multiChannelExportEnabled && !job.deepExportEnabled) {
                // The container can store the depth, but the single-channel render
                // path reads back an RGBA8 target (RenderConfig::MainRTVFormat), so
                // the samples are already 8-bit before the writer sees them. Say so
                // instead of promising precision the pipeline does not produce.
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Render target is 8-bit"),
                    QStringLiteral("This job requests %1-bit output, but the single-channel render target is RGBA8: the file carries 8-bit precision even though it is written in a %1-bit container.").arg(job.bitDepth),
                    QStringLiteral("Enable multi-channel AOV or Deep EXR export for higher-precision samples"),
                    compId));
            }
        }

        if (isVideoContainer(outputFormat) && !externalRendererConfigured &&
            normalizeCodecName(job.codec) == QStringLiteral("h265") &&
            job.codecProfile.trimmed().compare(
                QStringLiteral("main10"), Qt::CaseInsensitive) == 0) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Info,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("HEVC Main10 precision depends on the render path"),
                QStringLiteral("The GPU/native path can pass linear float frames to the 10-bit encoder. Software rendering and the explicit FFmpeg pipe backend still provide 8-bit SDR frames; Main10 does not by itself produce HDR."),
                QStringLiteral("Use the GPU render path with the native encoder to preserve float precision through Main10 encoding."),
                compId));
        }

        if (job.resolutionWidth <= 0 || job.resolutionHeight <= 0) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render resolution is invalid"),
                QStringLiteral("The job resolution is %1x%2.").arg(job.resolutionWidth).arg(job.resolutionHeight),
                QStringLiteral("Set a valid render resolution"),
                compId));
        }

        if (job.frameRate <= 0.0) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render frame rate is invalid"),
                QStringLiteral("The job frame rate must be greater than 0."),
                QStringLiteral("Set a valid frame rate"),
                compId));
        }

        // SingleFrame derives its [start,end) from the composition at render
        // time (processFramesForJob), so the queued range is legitimately empty.
        // Only explicit range modes must supply a non-empty stored range.
        if (job.frameRangeMode != ArtifactRenderJob::FrameRangeMode::SingleFrame &&
            job.startFrame >= job.endFrame) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render frame range is empty"),
                QStringLiteral("Start frame %1 must be smaller than end frame %2.")
                    .arg(job.startFrame)
                    .arg(job.endFrame),
                QStringLiteral("Adjust the frame range"),
                compId));
        }

        if (job.outputFormat.trimmed().isEmpty()) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Warning,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render output format is not set"),
                QStringLiteral("The job relies on the file extension or default container."),
                QStringLiteral("Choose an explicit output format"),
                compId));
        }

        ArtifactCompositionPtr composition;
        if (!composition) {
            const auto found = ArtifactProjectManager::getInstance().findComposition(job.compositionId);
            composition = found.ptr.lock();
        }

        if (!composition) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Reference,
                QStringLiteral("Render composition could not be found"),
                QStringLiteral("The queue job references composition '%1', but it is no longer available.")
                    .arg(job.compositionName),
                QStringLiteral("Relink the job to an existing composition"),
                compId));
            return result;
        }

        const QSize compositionSize = composition->effectiveCompositionSize();
        if (job.regionMode != ArtifactRenderJob::RegionMode::Full) {
            if (job.cropW <= 0 || job.cropH <= 0) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Render crop region is empty"),
                    QStringLiteral("ROI/custom crop must have a positive width and height."),
                    QStringLiteral("Set a valid crop rectangle"), compId));
            } else {
                const QRect compositionRect(QPoint(0, 0), compositionSize);
                const QRect cropRect(job.cropX, job.cropY, job.cropW, job.cropH);
                const QRect clippedCrop = cropRect.intersected(compositionRect);
                if (clippedCrop.isEmpty()) {
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Error,
                        ArtifactCore::DiagnosticCategory::Configuration,
                        QStringLiteral("Render crop does not intersect composition"),
                        QStringLiteral("Crop %1,%2 %3x%4 lies completely outside composition bounds %5x%6.")
                            .arg(job.cropX).arg(job.cropY).arg(job.cropW).arg(job.cropH)
                            .arg(compositionSize.width()).arg(compositionSize.height()),
                        QStringLiteral("Move the crop rectangle inside the composition"),
                        compId));
                } else if (!compositionRect.contains(cropRect)) {
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Warning,
                        ArtifactCore::DiagnosticCategory::Configuration,
                        QStringLiteral("Render crop extends outside composition"),
                        QStringLiteral("Crop %1,%2 %3x%4 is clipped to composition bounds %5x%6.")
                            .arg(job.cropX).arg(job.cropY).arg(job.cropW).arg(job.cropH)
                            .arg(compositionSize.width()).arg(compositionSize.height()),
                        QStringLiteral("Adjust the crop rectangle to the composition bounds"),
                        compId));
                }
            }
        }

        if (job.frameRangeMode == ArtifactRenderJob::FrameRangeMode::SelectedFrames) {
            int validRangeCount = 0;
            for (const auto& range : job.selectedFrameRanges) {
                if (range.first >= 0 && range.second > range.first) {
                    ++validRangeCount;
                }
            }
            if (validRangeCount == 0) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Selected frame ranges are empty"),
                    QStringLiteral("SelectedFrames mode requires at least one valid [start,end) range."),
                    QStringLiteral("Add a valid selected frame range or choose another range mode"),
                    compId));
            }
        }

        if (job.layerFilterMode == ArtifactRenderJob::LayerFilterMode::Selected &&
            job.layerWhitelist.isEmpty()) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Selected layer filter is empty"),
                QStringLiteral("Selected mode requires at least one layer ID."),
                QStringLiteral("Select at least one layer or choose All/Custom"),
                compId));
        }

        if (job.splitPasses) {
            int enabledPassCount = 0;
            QStringList seenPassNames;
            for (const auto& pass : job.renderPasses) {
                if (pass.enabled && !pass.name.trimmed().isEmpty()) {
                    ++enabledPassCount;
                    const QString trimmedName = pass.name.trimmed();
                    if (seenPassNames.contains(trimmedName, Qt::CaseInsensitive)) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::Configuration,
                            QStringLiteral("Duplicate render pass name"),
                            QStringLiteral("Pass '%1' appears more than once; output paths would collide.")
                                .arg(trimmedName),
                            QStringLiteral("Give every enabled pass a unique name"),
                            compId));
                    }
                    seenPassNames.append(trimmedName);
                    if (pass.layerFilter == ArtifactRenderJob::LayerFilterMode::Selected &&
                        pass.layerIds.isEmpty()) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::Configuration,
                            QStringLiteral("Selected render pass has no layers"),
                            QStringLiteral("Pass '%1' uses Selected filtering but has no layer IDs.")
                                .arg(pass.name),
                            QStringLiteral("Add layer IDs to the pass or choose another filter"),
                            compId));
                    }
                    if (pass.overrideChannels) {
                        if (pass.channels.isEmpty()) {
                            result.addDiagnostic(makePreflightDiagnostic(
                                ArtifactCore::DiagnosticSeverity::Warning,
                                ArtifactCore::DiagnosticCategory::Configuration,
                                QStringLiteral("Empty channel override on render pass"),
                                QStringLiteral("Pass '%1' overrides channels but lists none; "
                                               "it will inherit no AOVs.")
                                    .arg(trimmedName),
                                QStringLiteral("Add channels or clear the channel override"),
                                compId));
                        } else {
                            for (const auto& channelKey : pass.channels) {
                                if (!rendererChannelFromKey(channelKey).has_value()) {
                                    result.addDiagnostic(makePreflightDiagnostic(
                                        ArtifactCore::DiagnosticSeverity::Error,
                                        ArtifactCore::DiagnosticCategory::Configuration,
                                        QStringLiteral("Unknown render pass channel"),
                                        QStringLiteral("Pass '%1' requests unknown channel '%2'.")
                                            .arg(trimmedName, channelKey),
                                        QStringLiteral("Use a channel key from the renderer channel list"),
                                        compId));
                                    break;
                                }
                            }
                        }
                    }
                    if (pass.overrideDeepExport && pass.deepExport &&
                        outputFormat != QStringLiteral("exr")) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::Configuration,
                            QStringLiteral("Deep render pass requires EXR"),
                            QStringLiteral("Pass '%1' requests Deep EXR but the job resolves to '%2'.")
                                .arg(trimmedName, outputFormat),
                            QStringLiteral("Choose an EXR image-sequence output"),
                            compId));
                    }
                }
            }
            if (enabledPassCount == 0) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Render pass split has no enabled passes"),
                    QStringLiteral("splitPasses is enabled but no named pass is enabled."),
                    QStringLiteral("Enable at least one named render pass or disable pass splitting"),
                    compId));
            }
        }

        if (job.integratedRenderEnabled) {
            const QString audioPath = job.audioSourcePath.trimmed();
            const bool hasExternalAudioSource = !audioPath.isEmpty() && QFileInfo(audioPath).isFile();
            const bool hasCompositionAudio = composition->hasAudio();
            const QString format = job.outputFormat.trimmed().toLower();
            const QString audioCodec = job.audioCodec.trimmed().toLower();
            QStringList compatibleAudioCodecs;
            if (format == QStringLiteral("mp4")) {
                compatibleAudioCodecs = {QStringLiteral("aac")};
            } else if (format == QStringLiteral("mov")) {
                compatibleAudioCodecs = {QStringLiteral("aac"), QStringLiteral("pcm_s24le")};
            } else if (format == QStringLiteral("webm")) {
                compatibleAudioCodecs = {QStringLiteral("opus"), QStringLiteral("vorbis")};
            } else if (format == QStringLiteral("mkv")) {
                compatibleAudioCodecs = {QStringLiteral("aac"), QStringLiteral("opus"), QStringLiteral("flac")};
            } else if (format == QStringLiteral("avi")) {
                compatibleAudioCodecs = {QStringLiteral("pcm_s24le"), QStringLiteral("mp3")};
            }

            if (compatibleAudioCodecs.isEmpty()) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Selected container cannot include audio"),
                    QStringLiteral("The %1 output does not support integrated audio in the current render path.")
                        .arg(job.outputFormat),
                    QStringLiteral("Disable integrated audio or choose MP4, MOV, WebM, MKV, or AVI"),
                    compId));
            } else if (!compatibleAudioCodecs.contains(audioCodec)) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Audio codec is incompatible with the container"),
                    QStringLiteral("%1 audio is not supported in the %2 container.")
                        .arg(job.audioCodec, job.outputFormat),
                    QStringLiteral("Choose a compatible audio codec in Render Output Settings"),
                    compId));
            }

            const QString channelMode = job.audioChannelMode.trimmed().toLower();
            if (channelMode != QStringLiteral("source")
                && channelMode != QStringLiteral("mono")
                && channelMode != QStringLiteral("stereo")
                && channelMode != QStringLiteral("5.1")
                && channelMode != QStringLiteral("7.1")
                && channelMode != QStringLiteral("7.1.4")) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Audio channel mode is invalid"),
                    QStringLiteral("Unknown audio channel mode: %1").arg(job.audioChannelMode),
                    QStringLiteral("Choose Source, Mono, Stereo, 5.1, 7.1, or 7.1.4"),
                    compId));
            }
            if (job.audioSampleRate != 0 && job.audioSampleRate != 48000
                && job.audioSampleRate != 96000) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Audio sample rate is invalid"),
                    QStringLiteral("Unsupported sample rate: %1 Hz").arg(job.audioSampleRate),
                    QStringLiteral("Choose Source, 48 kHz, or 96 kHz"),
                    compId));
            }
            if (audioCodec == QStringLiteral("opus")
                && job.audioSampleRate != 48000) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Opus output requires 48 kHz"),
                    QStringLiteral("The current Opus render path requires an explicit 48 kHz sample rate."),
                    QStringLiteral("Set the audio sample rate to 48 kHz"),
                    compId));
            }

            if (!hasExternalAudioSource && !hasCompositionAudio) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Integrated audio is enabled but no audio source is available"),
                    QStringLiteral("The job is marked for integrated audio, but neither the composition nor an external file provides audio."),
                    QStringLiteral("Attach an audio source or disable integrated audio"),
                    compId));
            }

            if (!audioPath.isEmpty() && !hasExternalAudioSource) {
                auto diag = ArtifactCore::ProjectDiagnostic::createMissingFile(audioPath, QString());
                diag.setSourceCompId(compId);
                result.addDiagnostic(diag);
            }

            if (hasCompositionAudio) {
                ArtifactCore::AudioSpectrum analyzer;
                QString measurementError;
                const int measurementRate = job.audioSampleRate > 0
                    ? job.audioSampleRate : 48000;
                if (!measureCompositionAudioForPreflight(
                        composition, job.startFrame, job.endFrame,
                        measurementRate, analyzer, &measurementError)) {
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Warning,
                        ArtifactCore::DiagnosticCategory::Audio,
                        QStringLiteral("Audio loudness preflight was unavailable"),
                        measurementError,
                        QStringLiteral("Check the composition audio range and source assets"),
                        compId));
                } else if (const auto measurement = analyzer.measurement();
                           measurement.exceedsTruePeak()) {
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Warning,
                        ArtifactCore::DiagnosticCategory::Audio,
                        QStringLiteral("Audio true peak is close to full scale"),
                        QStringLiteral("Measured true peak is %1 dBTP (%2); the current preflight warning threshold is -1.0 dBTP.")
                            .arg(QString::number(measurement.truePeakDb, 'f', 1))
                            .arg(measurement.isApproximate ? QStringLiteral("approximate meter")
                                                            : QStringLiteral("meter")),
                        QStringLiteral("Lower the master level or add a true-peak limiter before export"),
                        compId));
                }
            }
        }

        if (isAudioContainer(outputFormat) && !job.integratedRenderEnabled) {
            const QString audioPath = job.audioSourcePath.trimmed();
            // The native path copies a WAV source verbatim; compressed targets
            // transcode from a WAV mix, so only a WAV source is usable there too.
            const bool hasExternalWav = QFileInfo(audioPath).isFile() &&
                QFileInfo(audioPath).suffix().compare(QStringLiteral("wav"),
                                                       Qt::CaseInsensitive) == 0;
            if (!composition->hasAudio() && !hasExternalWav) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Audio-only output has no source"),
                    QStringLiteral("Provide composition audio or an existing WAV source file."),
                    QStringLiteral("Attach audio or set a valid WAV source path"),
                    compId));
            }
            if (!audioPath.isEmpty() && !hasExternalWav && !composition->hasAudio()) {
                auto diag = ArtifactCore::ProjectDiagnostic::createMissingFile(audioPath, QString());
                diag.setSourceCompId(compId);
                result.addDiagnostic(diag);
            }
        }

        appendMissingAssetDiagnostics(composition, compId, result);
        appendMatteReferenceDiagnostics(composition, compId, result);
        appendCompositionMismatchWarnings(job, composition, compId, result);
        appendTemplateLockDiagnostics(composition, compId, result);
        appendUnsupportedAovWarnings(job, compId, result);

        // Alpha edge check on one sampled frame. Render a detached composition
        // snapshot so preflight never moves the live composition's playhead.
        if (Artifact::alphaStateCarriesAlpha(effectiveAlphaState) &&
            effectiveAlphaState != ArtifactRenderJob::AlphaState::AlphaOnly &&
            !isAudioContainer(outputFormat)) {
            const QJsonDocument snapshot = composition->toJson();
            auto probeComposition = ArtifactAbstractComposition::fromJson(snapshot);
            if (probeComposition) {
                const int probeFrame =
                    job.frameRangeMode == ArtifactRenderJob::FrameRangeMode::SingleFrame
                        ? job.startFrame
                        : job.startFrame + (job.endFrame - job.startFrame) / 2;
                const QImage probeImage =
                    impl_->renderSingleFrameComposition(job, probeComposition, probeFrame);
                if (!probeImage.isNull()) {
                    const AlphaEdgeStats stats = inspectAlphaEdges(probeImage, 2);
                    if (stats.sampledPixels > 0 &&
                        stats.hiddenColorPixels * 1000 >= stats.sampledPixels * 5) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Warning,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Transparent pixels carry hidden color"),
                            QStringLiteral("Job '%1' has fully transparent pixels with non-black RGB; resampling can bleed that hidden color into the matte edge.")
                                .arg(jobName),
                            QStringLiteral("Clear RGB under fully transparent areas or pre-multiply the source"),
                            compId));
                    }
                    const bool looksStraight = stats.edgePixels > 0 &&
                        stats.brighterThanAlpha > stats.darkerThanAlpha * 2 &&
                        stats.brighterThanAlpha * 4 >= stats.edgePixels;
                    const bool looksPremultiplied = stats.edgePixels > 0 &&
                        stats.darkerThanAlpha > stats.brighterThanAlpha * 2 &&
                        stats.darkerThanAlpha * 4 >= stats.edgePixels;
                    if (effectiveAlphaState == ArtifactRenderJob::AlphaState::Straight &&
                        looksPremultiplied) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Warning,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Frame looks premultiplied but straight alpha was requested"),
                            QStringLiteral("Job '%1' requests straight alpha, yet most partial-coverage pixels have RGB below alpha; expect dark fringes.")
                                .arg(jobName),
                            QStringLiteral("Use premultiplied alpha or unpremultiply at the export boundary"),
                            compId));
                    }
                    if (effectiveAlphaState == ArtifactRenderJob::AlphaState::Premultiplied &&
                        looksStraight) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Warning,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Frame looks straight but premultiplied alpha was requested"),
                            QStringLiteral("Job '%1' requests premultiplied alpha, yet most partial-coverage pixels have RGB above alpha; expect bright fringes.")
                                .arg(jobName),
                            QStringLiteral("Use straight alpha or premultiply at the export boundary"),
                            compId));
                    }
                }
            }
        }
        return result;
    }

    ArtifactCore::DiagnosticResult ArtifactRenderQueueService::preflightAllRenderQueues() const
    {
        ArtifactCore::DiagnosticResult result;
        QSet<QString> seenMatteDiagnostics;
        const int count = impl_->queueManager.jobCount();
        for (int i = 0; i < count; ++i) {
            const auto jobResult = preflightRenderQueueAt(i);
            for (const auto& diagnostic : jobResult.diagnostics()) {
                const auto category = diagnostic.getCategory();
                const bool isMatteDiagnostic =
                    category == ArtifactCore::DiagnosticCategory::Matte ||
                    category == ArtifactCore::DiagnosticCategory::CircularDep;
                if (!isMatteDiagnostic) {
                    result.addDiagnostic(diagnostic);
                    continue;
                }

                const auto encodeKeyField = [](const QString& value) {
                    return QString::number(value.size()) + QStringLiteral(":") + value;
                };
                const QString key =
                    encodeKeyField(QString::number(static_cast<int>(diagnostic.getSeverity()))) +
                    encodeKeyField(QString::number(static_cast<int>(category))) +
                    encodeKeyField(diagnostic.getSourceCompId()) +
                    encodeKeyField(diagnostic.getSourceLayerId()) +
                    encodeKeyField(diagnostic.getMessage());
                if (seenMatteDiagnostics.contains(key)) {
                    continue;
                }
                seenMatteDiagnostics.insert(key);
                result.addDiagnostic(diagnostic);
            }
        }
        return result;
    }

    QString ArtifactRenderQueueService::formatPreflightSummary(const ArtifactCore::DiagnosticResult& result)
    {
        return QStringLiteral("Preflight: %1E / %2W")
            .arg(result.getErrorCount())
            .arg(result.getWarningCount());
    }

    QStringList ArtifactRenderQueueService::formatPreflightDetails(const ArtifactCore::DiagnosticResult& result)
    {
        return buildPreflightDetails(result);
    }

    bool ArtifactRenderQueueService::jobOverlayTransformAt(int index, float* offsetX, float* offsetY, float* scale, float* rotationDeg) const
    {
        return impl_->queueManager.jobOverlayTransformAt(index, offsetX, offsetY, scale, rotationDeg);
    }

    void ArtifactRenderQueueService::setJobOverlayTransform(int index, float offsetX, float offsetY, float scale, float rotationDeg)
    {
        impl_->queueManager.setJobOverlayTransform(index, offsetX, offsetY, scale, rotationDeg);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::resetJobForRerun(int index)
    {
        impl_->queueManager.resetJobForRerun(index);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::resetCompletedAndFailedJobsForRerun()
    {
        const int changed = impl_->queueManager.resetCompletedAndFailedJobsForRerun();
        if (changed > 0) {
            impl_->syncCoreQueueModel();
        }
        return changed;
    }

    int ArtifactRenderQueueService::resetRenderQueuesAt(const QList<int>& indices) {
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount())
                uniqueIndices.insert(index);
        }
        int changed = 0;
        for (const int index : uniqueIndices) {
            const auto status = impl_->queueManager.getJob(index).status;
            if (status == ArtifactRenderJob::Status::Completed
                || status == ArtifactRenderJob::Status::Failed) {
                if (impl_->queueManager.resetJobForRerun(index)) ++changed;
            }
        }
        if (changed > 0) impl_->syncCoreQueueModel();
        return changed;
    }

    QList<ArtifactRenderQueueService::FailedFrameInfo> ArtifactRenderQueueService::detectFailedFrames(int jobIndex) const
    {
        const int count = impl_->queueManager.jobCount();
        if (jobIndex < 0 || jobIndex >= count) {
            return {};
        }
        
        const auto job = impl_->queueManager.getJob(jobIndex);
        ArtifactRenderQueueManager::FailedFrameDetector detector;
        const auto failedFrames = detector.detectFailedFrames(jobIndex, job);
        
        // 変換
        QList<FailedFrameInfo> result;
        for (const auto& ff : failedFrames) {
            result.append(FailedFrameInfo{ff.jobId, ff.frameNumber, ff.errorMessage, ff.timestamp});
        }
        return result;
    }

    int ArtifactRenderQueueService::rerenderFailedFrames(int jobIndex, const QList<int>& frameNumbers)
    {
        const int count = impl_->queueManager.jobCount();
        if (jobIndex < 0 || jobIndex >= count || frameNumbers.isEmpty()) {
            return 0;
        }

        auto job = impl_->queueManager.getJob(jobIndex);
        QList<int> frames;
        for (const int frame : frameNumbers) {
            if (frame >= job.startFrame && frame < job.endFrame && !frames.contains(frame)) {
                frames.append(frame);
            }
        }
        if (frames.isEmpty()) return 0;
        std::sort(frames.begin(), frames.end());

        QList<QPair<int, int>> ranges;
        int rangeStart = frames.front();
        int rangeEnd = rangeStart + 1;
        for (int i = 1; i < frames.size(); ++i) {
            if (frames[i] <= rangeEnd) {
                rangeEnd = frames[i] + 1;
            } else {
                ranges.append(qMakePair(rangeStart, rangeEnd));
                rangeStart = frames[i];
                rangeEnd = rangeStart + 1;
            }
        }
        ranges.append(qMakePair(rangeStart, rangeEnd));

        job.frameRangeMode = ArtifactRenderJob::FrameRangeMode::SelectedFrames;
        job.selectedFrameRanges = ranges;
        job.status = ArtifactRenderJob::Status::Pending;
        job.progress = 0;
        job.errorMessage.clear();
        impl_->queueManager.updateJob(jobIndex, job);
        impl_->syncCoreQueueModel();

        return frames.size();
    }

    int ArtifactRenderQueueService::rerenderAllDetectedFailedFrames(int jobIndex)
    {
        const auto failedFrames = detectFailedFrames(jobIndex);
        if (failedFrames.isEmpty()) {
            return 0;
        }

        QList<int> frameNumbers;
        frameNumbers.reserve(failedFrames.size());
        for (const auto& failed : failedFrames) {
            frameNumbers.append(failed.frameNumber);
        }
        return rerenderFailedFrames(jobIndex, frameNumbers);
    }

    bool ArtifactRenderQueueService::Impl::renderSingleFrame(const FrameRenderSnapshot& snap, FrameRenderOutput& output, QString& failureReason) {
        if (!snap.composition) {
            failureReason = QStringLiteral("Null composition in frame snapshot");
            return false;
        }

        // A worker-owned snapshot contains its own frame, layer, and simulation
        // state. Shared GPU renderer state still uses the serialized path.
        std::unique_lock<std::mutex> frameStateLock(
            compositionFrameStateMutex_, std::defer_lock);
        if (!snap.compositionIsIsolated || snap.useGpuBackend) {
            frameStateLock.lock();
        }

        return renderSingleFrameNoLock(
            gpuRenderer_.get(), &gpuMattePipeline_, gpuRendererWidth_,
            gpuRendererHeight_, snap, output, failureReason);
    }

    bool ArtifactRenderQueueService::Impl::renderSingleFrameNoLock(
        ArtifactIRenderer* renderer,
        std::unique_ptr<ArtifactCore::LayerBlendPipeline>* mattePipelineSlot,
        int rendererWidth,
        int rendererHeight,
        const FrameRenderSnapshot& snap,
        FrameRenderOutput& output,
        QString& failureReason) {
        if (!snap.composition) {
            failureReason = QStringLiteral("Null composition in frame snapshot");
            return false;
        }
        const bool hasReveal = std::any_of(snap.composition->allLayerRef().begin(),
            snap.composition->allLayerRef().end(), [&snap](const auto& layer) {
                return layer && layer->revealEnabled() && layer->isVisible() &&
                    layer->isActiveAt(ArtifactCore::FramePosition(snap.frameNumber)) && layer->shouldIncludeInFinalRender();
            });
        if (hasReveal && !snap.useGpuBackend) {
            failureReason = QStringLiteral("Reveal requires the GPU render backend");
            return false;
        }
        if (snap.useGpuBackend && (!renderer || !mattePipelineSlot)) {
            failureReason = QStringLiteral("Invalid GPU renderer state in frame snapshot");
            return false;
        }

        registerRenderQueueContextSnapshot(
            snap.job, snap.compositionId, snap.composition, snap.frameNumber);

        if (snap.useGpuBackend) {
            const auto compSize = snap.composition->effectiveCompositionSize();
            const TileRenderMode tileMode = tileRenderMode_;
            const int tileSz = tileSize_;
            if (tileMode == TileRenderMode::Tiled) {
                TileGrid grid(compSize.width(), compSize.height(), tileSz);
                qInfo() << "[RenderQueue] Tile path active: grid="
                        << grid.gridWidth << "x" << grid.gridHeight
                        << " tileSize=" << tileSz;
            }
            configureRendererChannelsForRenderQueueJob(*renderer, snap.job);
            if (snap.gpuTextureCacheManager) {
                // ライブビューと同じフレーム契約に合わせる。beginFrame が来ないと
                // one-shot の upload 消化がジョブ初回しか回らず、以降のキャッシュ
                // ミスが直接 upload フォールバックに偏向する。
                snap.gpuTextureCacheManager->beginFrame(
                    static_cast<quint64>(snap.frameNumber));
            }
            renderer->setClearColor(snap.composition->backgroundColor());
            renderer->clear();
            const bool reuseComponentFrame =
                snap.composition->hasAuthoritativeLayerComponentSimulation() &&
                snap.composition->framePosition().framePosition() ==
                    snap.frameNumber &&
                snap.composition->hasLayerComponentSimulationSnapshot(
                    snap.frameNumber);
            snap.composition->goToFrame(snap.frameNumber);
            if (!reuseComponentFrame) {
                snap.composition->evaluateLayerComponentSimulation(
                    ArtifactCore::FramePosition(snap.frameNumber), false);
            }
            static thread_local ArtifactCore::ArtifactArray<
                CompositionTimelineTransitionEvaluation> gpuTransitionEvaluations;
            static thread_local ArtifactCore::ArtifactArray<
                CompositionTimelineTransitionDrawStep> gpuTransitionDrawSteps;
            const auto& gpuLayers = snap.composition->allLayerRef();
            const auto gpuRequiredCapacity = static_cast<std::size_t>(
                snap.composition->timelineTransitionCount());
            const auto gpuRequiredSteps = gpuRequiredCapacity +
                static_cast<std::size_t>(gpuLayers.size());
            if (gpuTransitionEvaluations.capacity() < gpuRequiredCapacity) {
                gpuTransitionEvaluations.reserve(gpuRequiredCapacity);
            }
            if (gpuTransitionDrawSteps.capacity() < gpuRequiredSteps) {
                gpuTransitionDrawSteps.reserve(gpuRequiredSteps);
            }
            snap.composition->buildTimelineTransitionDrawPlan(
                snap.frameNumber, gpuTransitionEvaluations, gpuTransitionDrawSteps);
            if (!gpuTransitionEvaluations.isEmpty()) {
                bool hasTransitionSourceMatte = false;
                for (const auto& evaluation : gpuTransitionEvaluations) {
                    for (const qint32 sourceIndex : {
                             evaluation.leftLayerStackIndex,
                             evaluation.rightLayerStackIndex}) {
                        if (sourceIndex >= 0 && sourceIndex < gpuLayers.size() &&
                            gpuLayers[sourceIndex]) {
                            const auto references =
                                gpuLayers[sourceIndex]->matteReferences();
                            hasTransitionSourceMatte = hasTransitionSourceMatte ||
                                std::any_of(
                                    references.begin(), references.end(),
                                    [](const LayerMatteReference& reference) {
                                        return reference.enabled &&
                                            !reference.sourceLayerId.isNil();
                                    });
                        }
                    }
                }
                if (snap.job.multiChannelExportEnabled ||
                    snap.job.deepExportEnabled || hasReveal ||
                    hasTransitionSourceMatte) {
                    failureReason = QStringLiteral(
                        "GPU final transition compositing currently requires "
                        "Beauty output without AOV/Deep, Reveal, or source mattes");
                    return false;
                }
            }
            const bool hasTimelineTransitions =
                !gpuTransitionEvaluations.isEmpty();
            const ArtifactCore::FramePosition gpuPos(snap.frameNumber);
            const bool hasSoloGpuLayer = std::any_of(
                gpuLayers.begin(), gpuLayers.end(), [](const auto& layer) {
                    return layer && layer->isSolo();
                });
            const auto shouldRenderGpuLayer = [&snap, hasSoloGpuLayer](const auto& layer) {
                if (!layer) return false;
                const auto layerId = layer->id();
                if (snap.job.layerBlacklist.contains(layerId) ||
                    (snap.job.excludeGuideLayers && layer->isGuide()) ||
                    (snap.job.excludeAdjustmentLayers && layer->isAdjustmentLayer())) {
                    return false;
                }
                switch (snap.job.layerFilterMode) {
                case ArtifactRenderJob::LayerFilterMode::All:
                    return true;
                case ArtifactRenderJob::LayerFilterMode::Selected:
                    return snap.job.layerWhitelist.contains(layerId);
                case ArtifactRenderJob::LayerFilterMode::Custom:
                    return snap.job.layerWhitelist.isEmpty() ||
                           snap.job.layerWhitelist.contains(layerId);
                case ArtifactRenderJob::LayerFilterMode::Solo:
                    return !hasSoloGpuLayer || layer->isSolo();
                case ArtifactRenderJob::LayerFilterMode::Visible:
                    return layer->isVisible();
                }
                return true;
            };
            auto& revealPipeline = snap.gpuRevealPipeline ? *snap.gpuRevealPipeline : gpuRevealPipeline_;
            const bool timelineMotionBlurRequested =
                snap.timelineMotionBlur.enabled;
            ArtifactCameraLayer* activeCamera = nullptr;
            for (const auto& layer : gpuLayers) {
                const auto camera = ArtifactCore::dynamicPointerCast<ArtifactCameraLayer>(layer);
                if (camera && camera->isVisible() &&
                    camera->isActiveAt(gpuPos) && camera->isActiveCamera() &&
                    (!activeCamera || camera->cameraPriority() > activeCamera->cameraPriority())) {
                    activeCamera = camera.get();
                }
            }
            const bool cameraMotionBlurRequested = activeCamera &&
                activeCamera->motionBlur() && activeCamera->blurAmount().value > 0.0f;
            // Deep samples describe per-surface depth and cannot be reconstructed
            // from a flattened, motion-blurred beauty image. Keep their beauty
            // and depth contract unmodified.
            const bool beautyMotionBlurRequested = !snap.job.deepExportEnabled &&
                (timelineMotionBlurRequested || cameraMotionBlurRequested);
            const bool velocityChannelRequested =
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::VelocityX) ||
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::VelocityY);
            const bool velocityTargetRequested =
                beautyMotionBlurRequested || velocityChannelRequested;
            // Remaining mesh AOVs follow the same request pattern as velocity:
            // the renderer channel enables (set from the job) drive allocation.
            const bool emissionChannelRequested =
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::Emission);
            const bool normalChannelRequested =
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::NormalX) ||
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::NormalY) ||
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::NormalZ);
            const bool objectIdChannelRequested =
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::ObjectId);
            const bool materialIdChannelRequested =
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::MaterialId);
            const bool albedoChannelRequested =
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::AlbedoR) ||
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::AlbedoG) ||
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::AlbedoB);
            const bool positionChannelRequested =
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::PositionX) ||
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::PositionY) ||
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::PositionZ);
            const bool uvChannelRequested =
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::U) ||
                renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::V);
            const bool auxAovRequested = emissionChannelRequested || normalChannelRequested ||
                objectIdChannelRequested || materialIdChannelRequested ||
                albedoChannelRequested || positionChannelRequested || uvChannelRequested;
            bool has3DCamera = false;
            QMatrix4x4 cameraView;
            QMatrix4x4 cameraProjection;
            QMatrix4x4 previousCameraView;
            QMatrix4x4 previousCameraProjection;
            if (activeCamera && activeCamera->isVisible() &&
                activeCamera->isActiveAt(gpuPos)) {
                const QSize compositionSize =
                    snap.composition->effectiveCompositionSize();
                const float aspect = std::max(
                    0.001f, static_cast<float>(compositionSize.width()) /
                                std::max(1.0f, static_cast<float>(compositionSize.height())));
                const double fps = snap.composition->frameRate().framerate() > 0.0
                    ? snap.composition->frameRate().framerate() : 30.0;
                const double frameDelta = 1.0 / fps;
                const double currentTime =
                    static_cast<double>(snap.frameNumber) / fps;
                activeCamera->advanceShake(currentTime, frameDelta);
                cameraView = activeCamera->viewMatrix();
                cameraProjection = activeCamera->projectionMatrix(aspect);
                previousCameraView = cameraView;
                previousCameraProjection = cameraProjection;
                if (snap.frameNumber > 0 &&
                    (beautyMotionBlurRequested || velocityChannelRequested)) {
                    snap.composition->goToFrame(snap.frameNumber - 1);
                    activeCamera->advanceShake(currentTime - frameDelta, 0.0);
                    previousCameraView = activeCamera->viewMatrix();
                    previousCameraProjection = activeCamera->projectionMatrix(aspect);
                    snap.composition->goToFrame(snap.frameNumber);
                    activeCamera->advanceShake(currentTime, 0.0);
                }
                if (activeCamera->stereoMode() != StereoMode::Mono) {
                    const auto stereo = ArtifactCore::StereoCamera::fromHmd(
                        cameraView.inverted(), activeCamera->ipd(),
                        activeCamera->nearClipPlane(), activeCamera->farClipPlane());
                    const auto previousStereo = ArtifactCore::StereoCamera::fromHmd(
                        previousCameraView.inverted(), activeCamera->ipd(),
                        activeCamera->nearClipPlane(), activeCamera->farClipPlane());
                    cameraView = stereo.leftEyeView;
                    previousCameraView = previousStereo.leftEyeView;
                }
                has3DCamera = true;
            }
            if (snap.useRigid2DBake &&
                !snap.composition->restoreRigidBody2DBakeFrame(
                    snap.frameNumber)) {
                failureReason = QStringLiteral(
                    "Persisted 2D rigid-body Bake frame could not be restored");
                return false;
            }
            const auto localFog = snap.composition->localFog();
            const Artifact3DLayer* fogModel = nullptr;
            if (has3DCamera && localFog.enabled && localFog.density > 0.f &&
                snap.composition->timelineTransitionCount() == 0 && !hasReveal &&
                !snap.job.multiChannelExportEnabled && !snap.job.deepExportEnabled) {
                for (const auto& layer : gpuLayers) {
                    if (!shouldRenderGpuLayer(layer) || !layer->isVisible() ||
                        !layer->isActiveAt(gpuPos) ||
                        dynamic_cast<const ArtifactCameraLayer*>(layer.get()) ||
                        dynamic_cast<const ArtifactLightLayer*>(layer.get()))
                        continue;
                    const auto* model = dynamic_cast<const Artifact3DLayer*>(layer.get());
                    if (fogModel || !model || model->hasTransparentMaterial() ||
                        layer->opacity() < 0.9999f || layer->maskCount() != 0 ||
                        layer->layerBlendType() != ArtifactCore::LAYER_BLEND_TYPE::BLEND_NORMAL) {
                        fogModel = nullptr;
                        break;
                    }
                    fogModel = model;
                }
            }
            const bool requiresChannels = snap.job.multiChannelExportEnabled ||
                snap.job.deepExportEnabled;
            const auto* appSettings = ArtifactCore::ArtifactAppSettings::instance();
            const bool applyExportFxaa = !requiresChannels && snap.gpuRevealPipeline &&
                appSettings && appSettings->compositionAntiAliasingMode() == 1 &&
                std::any_of(gpuLayers.begin(), gpuLayers.end(), [](const auto& layer) {
                    return layer && layer->isVisible() && layer->is3D();
                });
            const bool meshOnlyAovRequested = emissionChannelRequested ||
                normalChannelRequested || albedoChannelRequested ||
                positionChannelRequested || uvChannelRequested;
            if (auxAovRequested && meshOnlyAovRequested &&
                snap.job.multiChannelExportEnabled && !snap.job.deepExportEnabled) {
                bool hasRenderableMeshLayer = false;
                for (const auto& layer : gpuLayers) {
                    if (!shouldRenderGpuLayer(layer) || !layer->isVisible() ||
                        !layer->isActiveAt(gpuPos) || !layer->is3D() ||
                        dynamic_cast<ArtifactLightLayer*>(layer.get())) {
                        continue;
                    }
                    hasRenderableMeshLayer = true;
                    break;
                }
                if (!hasRenderableMeshLayer) {
                    failureReason = QStringLiteral(
                        "Normal, Albedo, Emission, Position and UV AOVs require "
                        "a renderable 3D layer; none is active in this composition. "
                        "ObjectId, MaterialId and Velocity are generated for 2D layers.");
                    return false;
                }
            }
            if (hasReveal || velocityTargetRequested || auxAovRequested ||
                hasTimelineTransitions || fogModel || applyExportFxaa) {
                const auto context = renderer->immediateContext();
                RenderPipeline::AuxiliaryTargetRequest auxiliaryTargets;
                auxiliaryTargets.velocity = velocityTargetRequested;
                auxiliaryTargets.motionBlurScratch =
                    beautyMotionBlurRequested;
                auxiliaryTargets.timelineTransition =
                    hasTimelineTransitions;
                auxiliaryTargets.emission = emissionChannelRequested;
                auxiliaryTargets.normal = normalChannelRequested;
                auxiliaryTargets.objectId = objectIdChannelRequested;
                auxiliaryTargets.materialId = materialIdChannelRequested;
                auxiliaryTargets.albedo = albedoChannelRequested;
                auxiliaryTargets.position = positionChannelRequested;
                auxiliaryTargets.uv = uvChannelRequested;
                if (!context || !revealPipeline.initialize(renderer->device(),
                    static_cast<Diligent::Uint32>(rendererWidth), static_cast<Diligent::Uint32>(rendererHeight),
                    Diligent::TEX_FORMAT_RGBA16_FLOAT, auxiliaryTargets) ||
                    (hasReveal && !revealPipeline.prepareReveal(context.RawPtr())) ||
                    (applyExportFxaa && !revealPipeline.prepareFastApproximateAntiAliasing(context.RawPtr())) ||
                    (fogModel && !renderer->prepareLocalFog())) {
                    failureReason = hasReveal
                        ? QStringLiteral("Reveal GPU resources could not be prepared")
                        : fogModel ? QStringLiteral("Local fog GPU resources could not be prepared")
                                   : applyExportFxaa ? QStringLiteral("Render Queue FXAA resources could not be prepared")
                                                     : auxAovRequested ? QStringLiteral("AOV resources could not be prepared")
                                                                       : QStringLiteral("Motion blur velocity resources could not be prepared");
                    return false;
                }
                if (hasReveal) {
                    revealPipeline.prepareRevealMaps(context.RawPtr(), gpuLayers);
                }
                if (velocityTargetRequested && revealPipeline.hasVelocityTarget()) {
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::VelocityX,
                        revealPipeline.velocitySRV());
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::VelocityY,
                        revealPipeline.velocitySRV());
                }
                // Remaining AOVs bind the same way the viewport does: every
                // component channel shares its single auxiliary SRV, and a
                // requested-but-unallocated target stays unbound so the
                // missing-channel validation below fails explicitly.
                if (emissionChannelRequested && revealPipeline.hasEmissionTarget()) {
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::Emission,
                        revealPipeline.emissionSRV());
                }
                if (normalChannelRequested && revealPipeline.hasNormalTarget()) {
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::NormalX,
                        revealPipeline.normalSRV());
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::NormalY,
                        revealPipeline.normalSRV());
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::NormalZ,
                        revealPipeline.normalSRV());
                }
                if (objectIdChannelRequested && revealPipeline.hasObjectIdTarget()) {
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::ObjectId,
                        revealPipeline.objectIdSRV());
                }
                if (materialIdChannelRequested && revealPipeline.hasMaterialIdTarget()) {
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::MaterialId,
                        revealPipeline.materialIdSRV());
                }
                if (albedoChannelRequested && revealPipeline.hasAlbedoTarget()) {
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::AlbedoR,
                        revealPipeline.albedoSRV());
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::AlbedoG,
                        revealPipeline.albedoSRV());
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::AlbedoB,
                        revealPipeline.albedoSRV());
                }
                if (positionChannelRequested && revealPipeline.hasPositionTarget()) {
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::PositionX,
                        revealPipeline.positionSRV());
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::PositionY,
                        revealPipeline.positionSRV());
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::PositionZ,
                        revealPipeline.positionSRV());
                }
                if (uvChannelRequested && revealPipeline.hasUvTarget()) {
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::U,
                        revealPipeline.uvSRV());
                    renderer->setAuxiliaryChannelSource(
                        ArtifactIRenderer::ChannelType::V,
                        revealPipeline.uvSRV());
                }
            }
            QHash<ArtifactCore::Id, QImage> matteSourceImages;
            static thread_local ArtifactCore::ArtifactArray<
                CompositionTimelineTransitionEvaluation> transitionEvaluations;
            const auto requiredTransitionCapacity = static_cast<std::size_t>(
                snap.composition->timelineTransitionCount());
            if (transitionEvaluations.capacity() < requiredTransitionCapacity) {
                transitionEvaluations.reserve(requiredTransitionCapacity);
            }
            snap.composition->evaluateTimelineTransitionsAtFrame(
                snap.frameNumber, transitionEvaluations);
            // Scene lighting for the offline pass. The viewport resolves the
            // same values through ArtifactLightLayer::toSceneLight(), so a
            // light layer now affects the exported image instead of being
            // skipped as a non-drawable layer.
            // std::vector is the existing setSceneLights() boundary contract;
            // the capacity guard keeps the per-frame path reallocation free.
            static thread_local std::vector<ArtifactLightLayer*> queueLightLayers;
            static thread_local std::vector<ArtifactCore::Light> queueSceneLights;
            static thread_local std::vector<ArtifactCore::Light> queueFilteredLights;
            queueLightLayers.clear();
            queueSceneLights.clear();
            queueFilteredLights.clear();
            if (queueLightLayers.capacity() < gpuLayers.size()) {
                queueLightLayers.reserve(gpuLayers.size());
            }
            if (queueSceneLights.capacity() < gpuLayers.size()) {
                queueSceneLights.reserve(gpuLayers.size());
            }
            if (queueFilteredLights.capacity() < gpuLayers.size()) {
                queueFilteredLights.reserve(gpuLayers.size());
            }
            for (const auto& layer : gpuLayers) {
                // Match the viewport: scene lights are resolved from every
                // visible, active light layer. Layer filter / solo must not
                // unlight a soloed model, so those gates stay out of this pass.
                if (!layer || !layer->isVisible() || !layer->isActiveAt(gpuPos)) {
                    continue;
                }
                auto* lightLayer = dynamic_cast<ArtifactLightLayer*>(layer.get());
                if (!lightLayer) {
                    continue;
                }
                lightLayer->goToFrame(snap.frameNumber);
                queueLightLayers.push_back(lightLayer);
                queueSceneLights.push_back(lightLayer->toSceneLight());
            }
            if (queueSceneLights.size() > kQueueMaxSceneLights) {
                static bool reportedLightOverflow = false;
                if (!reportedLightOverflow) {
                    reportedLightOverflow = true;
                    qWarning().noquote() << QStringLiteral(
                        "[RenderQueue] %1 light layers are active but the forward "
                        "path supports %2; the extra %3 are ignored.")
                        .arg(static_cast<qulonglong>(queueSceneLights.size()))
                        .arg(static_cast<qulonglong>(kQueueMaxSceneLights))
                        .arg(static_cast<qulonglong>(
                            queueSceneLights.size() - kQueueMaxSceneLights));
                }
            }
            renderer->setSceneLights(queueSceneLights);

            // Shadow casters stay viewport-only for now. The engine's shadow
            // pass is a separate prepass over registered casters and the
            // exported frames would need that two-pass ordering wired here;
            // the lights themselves still illuminate through setSceneLights().
            renderer->beginShadowMapFrame(QMatrix4x4{}, nullptr);

            const auto drawQueueGpuLayer = [&](
                ArtifactAbstractLayer* layer,
                const QHash<ArtifactCore::Id, QImage>* matteImages,
                bool applyTransitionOpacity) {
                if (!layer) return;
                if (has3DCamera) {
                    renderer->set3DCameraMatrices(cameraView, cameraProjection);
                    renderer->setPrevious3DCameraMatrices(
                        previousCameraView, previousCameraProjection);
                }
                if (auto* lightLayer = dynamic_cast<ArtifactLightLayer*>(layer)) {
                    // A light layer contributes only its additive glow sprite
                    // to the export; the gizmo stays viewport-only.
                    lightLayer->drawFinalRenderGlow(renderer);
                    if (has3DCamera) renderer->reset3DCameraMatrices();
                    return;
                }
                auto* modelLayer = dynamic_cast<Artifact3DLayer*>(layer);
                if (modelLayer) {
                    // Light linking is resolved per layer, exactly like the
                    // viewport pass, so Include/Exclude lists keep working.
                    queueFilteredLights.clear();
                    if (modelLayer->affectedByLights()) {
                        for (size_t lightIndex = 0;
                             lightIndex < queueLightLayers.size(); ++lightIndex) {
                            if (queueLightLayers[lightIndex]->affectsLayer(modelLayer)) {
                                queueFilteredLights.push_back(
                                    queueSceneLights[lightIndex]);
                            }
                        }
                    }
                    renderer->setSceneLights(queueFilteredLights);
                }
                const bool transitionSource = applyTransitionOpacity &&
                    CompositionTimelineTransitionEvaluation::containsSourceLayer(
                        transitionEvaluations, layer->idView());
                const float opacity = transitionSource
                    ? static_cast<float>(layer->opacity()) *
                          static_cast<float>(
                              CompositionTimelineTransitionEvaluation::
                                  combinedOpacityMultiplierForLayer(
                                      transitionEvaluations, layer->idView()))
                    : 1.0f;
                drawLayerForCompositionView(
                    layer, renderer, opacity, nullptr,
                    snap.gpuSurfaceCache, snap.gpuTextureCacheManager,
                    snap.frameNumber, true, DetailLevel::High, nullptr,
                    matteImages);
                if (modelLayer) renderer->setSceneLights(queueSceneLights);
                if (has3DCamera) renderer->reset3DCameraMatrices();
            };
            for (const auto& drawStep : gpuTransitionDrawSteps) {
                if (drawStep.kind != CompositionTimelineTransitionDrawStep::Kind::Layer) {
                    // Reserved for the A/B temporary composite (P2/P3).
                    continue;
                }
                if (drawStep.layerIndex < 0 ||
                    drawStep.layerIndex >= gpuLayers.size()) {
                    continue;
                }
                const auto& layer = gpuLayers[drawStep.layerIndex];
                if (!layer) {
                    continue;
                }
                for (const auto& matteRef : layer->matteReferences()) {
                    if (!matteRef.enabled || matteRef.sourceLayerId.isNil() ||
                        matteRef.sourceLayerId == layer->id() ||
                        matteSourceImages.contains(matteRef.sourceLayerId)) {
                        continue;
                    }
                    const auto sourceLayer = snap.composition->layerById(
                        matteRef.sourceLayerId);
                    if (sourceLayer) {
                        if (const auto imageLayer =
                                ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(sourceLayer);
                            imageLayer && !imageLayer->sourcePath().trimmed().isEmpty() &&
                            (imageLayer->sourceAssetId().isNull() ||
                             imageLayer->sourceVersion() == 0)) {
                            continue;
                        }
                        sourceLayer->goToFrame(snap.frameNumber);
                        const QImage source = renderLayerSurface(sourceLayer);
                        if (!source.isNull()) {
                            matteSourceImages.insert(matteRef.sourceLayerId, source);
                        }
                    } else {
                        const QImage source = resolveProjectRenderInputImage(
                            matteRef.sourceLayerId, snap.frameNumber);
                        if (!source.isNull()) {
                            matteSourceImages.insert(matteRef.sourceLayerId, source);
                        }
                    }
                }
            }

            QHash<ArtifactCore::Id, Diligent::ITextureView*> matteSourceGpuViews;
            if (!*mattePipelineSlot || !(*mattePipelineSlot)->ready()) {
                *mattePipelineSlot = renderer->createLayerBlendPipeline();
                if (*mattePipelineSlot &&
                    (!(*mattePipelineSlot)->initialize() ||
                     !(*mattePipelineSlot)->ready())) {
                    mattePipelineSlot->reset();
                }
            }
            auto* gpuMattePipeline = mattePipelineSlot->get();
            const bool gpuMattePipelineReady = gpuMattePipeline != nullptr;

            const auto shaderModeFor = [](const LayerMatteReference& ref) {
                return ref.toGpuModeIndex();
            };
            const auto shaderBlendModeFor = [](const LayerMatteReference& ref) {
                return ref.toGpuBlendIndex();
            };
            // MatteTrack inputs must match the active GPU render target. The
            // effective composition size can differ when a render preset or
            // crop selects a smaller output surface.
            const QSize gpuMatteSize(
                std::max(1, rendererWidth),
                std::max(1, rendererHeight));
            if (snap.gpuMatteResourcePool) {
                snap.gpuMatteResourcePool->beginFrame(gpuMatteSize);
            }

            if (gpuMattePipelineReady && gpuMatteSize.width() > 0 &&
                gpuMatteSize.height() > 0) {
                for (const auto& layer : gpuLayers) {
                    if (!layer || !layer->isVisible() ||
                        !layer->isActiveAt(gpuPos)) {
                        continue;
                    }
                    // Light layers have no drawable surface; their matte inputs
                    // would only re-run the glow into a scratch target.
                    if (dynamic_cast<ArtifactLightLayer*>(layer.get())) {
                        continue;
                    }
                    for (const auto& matteRef : layer->matteReferences()) {
                        if (!matteRef.enabled || matteRef.sourceLayerId.isNil() ||
                            matteRef.sourceLayerId == layer->id() ||
                            matteRef.fitMode != MatteFitMode::Stretch ||
                            matteSourceGpuViews.contains(matteRef.sourceLayerId)) {
                            continue;
                        }
                        const auto sourceLayer = snap.composition->layerById(
                            matteRef.sourceLayerId);
                        const auto sourceMattes = sourceLayer
                            ? sourceLayer->matteReferences()
                            : std::vector<LayerMatteReference>{};
                        if (!sourceLayer || sourceLayer->is3D() ||
                            sourceLayer->isAdjustmentLayer() ||
                            !sourceLayer->shouldIncludeInFinalRender() ||
                            !sourceLayer->isVisible() ||
                            !sourceLayer->isActiveAt(gpuPos) ||
                            (sourceLayer->parentLayer() &&
                             sourceLayer->parentLayer()->isGroupLayer()) ||
                            std::any_of(sourceMattes.cbegin(),
                                        sourceMattes.cend(),
                                        [](const LayerMatteReference& ref) {
                                            return ref.enabled && !ref.sourceLayerId.isNil();
                                        })) {
                            continue;
                        }

                        auto* sourceResources = snap.gpuMatteResourcePool
                            ? snap.gpuMatteResourcePool->acquire(false)
                            : nullptr;
                        void* sourceTarget = sourceResources
                            ? sourceResources->colorTarget : nullptr;
                        void* sourceDepth = sourceResources
                            ? sourceResources->depthTarget : nullptr;
                        auto* sourceSRV = renderer->offscreenTextureShaderResourceView(
                            sourceTarget);
                        if (!sourceTarget || !sourceDepth || !sourceSRV) {
                            continue;
                        }
                        renderer->pushRenderTarget(sourceTarget, sourceDepth);
                        renderer->setClearColor(FloatColor{0.0f, 0.0f, 0.0f, 0.0f});
                        renderer->clear();
                        sourceLayer->goToFrame(snap.frameNumber);
                        drawQueueGpuLayer(sourceLayer.get(), nullptr, false);
                        renderer->flush();
                        renderer->popRenderTarget();
                        matteSourceGpuViews.insert(matteRef.sourceLayerId, sourceSRV);
                    }
                }
            }

            auto* mainRenderTarget = renderer->layerRenderTargetView();
            if (hasTimelineTransitions && !mainRenderTarget) {
                failureReason = QStringLiteral(
                    "GPU render target is unavailable for timeline transitions");
                return false;
            }
            std::array<Diligent::ITextureView*, 2> transitionSourceViews{};
            std::array<float, 2> transitionSourceOpacities{1.0f, 1.0f};
            size_t transitionResourceMark = 0;
            for (const auto& drawStep : gpuTransitionDrawSteps) {
                if (drawStep.kind ==
                    CompositionTimelineTransitionDrawStep::Kind::TransitionComposite) {
                    if (drawStep.evaluationIndex < 0 ||
                        drawStep.evaluationIndex >= static_cast<qint32>(
                            gpuTransitionEvaluations.size())) {
                        continue;
                    }
                    const auto& evaluation =
                        gpuTransitionEvaluations[drawStep.evaluationIndex];
                    const int leftIndex = evaluation.leftLayerStackIndex;
                    if (leftIndex < 0 || leftIndex >= gpuLayers.size() ||
                        !gpuLayers[leftIndex]) {
                        transitionSourceViews = {};
                        continue;
                    }
                    if (!revealPipeline.hasTimelineTransitionTargets() ||
                        !gpuMattePipelineReady ||
                        !revealPipeline.transitionLeftUAV() ||
                        !revealPipeline.transitionRightUAV() ||
                        !revealPipeline.transitionLeftSRV() ||
                        !revealPipeline.transitionRightSRV() ||
                        !revealPipeline.transitionOutputUAV() ||
                        !revealPipeline.transitionOutputSRV() ||
                        !revealPipeline.accumSRV() ||
                        !revealPipeline.tempUAV()) {
                        failureReason = QStringLiteral(
                            "GPU timeline transition targets are unavailable");
                        return false;
                    }
                    if (!transitionSourceViews[0] ||
                        !transitionSourceViews[1]) {
                        if (snap.gpuMatteResourcePool) {
                            snap.gpuMatteResourcePool->rewind(
                                transitionResourceMark);
                        }
                        continue;
                    }

                    const float progress = evaluation.hardCut
                        ? (evaluation.progress < 0.5 ? 0.0f : 1.0f)
                        : static_cast<float>(evaluation.progress);
                    ArtifactCore::ComputeRegion transitionRegion;
                    transitionRegion.width = static_cast<Diligent::Uint32>(
                        rendererWidth);
                    transitionRegion.height = static_cast<Diligent::Uint32>(
                        rendererHeight);
                    renderer->flush();
                    renderer->unbindColorTargetsForCompute();
                    if (!renderer->convertLayerToFloat(
                            gpuMattePipeline, transitionSourceViews[0],
                            revealPipeline.transitionLeftUAV(),
                            static_cast<Diligent::Uint32>(rendererWidth),
                            static_cast<Diligent::Uint32>(rendererHeight)) ||
                        !renderer->convertLayerToFloat(
                            gpuMattePipeline, transitionSourceViews[1],
                            revealPipeline.transitionRightUAV(),
                            static_cast<Diligent::Uint32>(rendererWidth),
                            static_cast<Diligent::Uint32>(rendererHeight)) ||
                        !renderer->crossfadeLayers(
                            gpuMattePipeline,
                            revealPipeline.transitionLeftSRV(),
                            revealPipeline.transitionRightSRV(),
                            revealPipeline.transitionOutputUAV(), progress,
                            transitionRegion,
                            transitionSourceOpacities[0],
                            transitionSourceOpacities[1])) {
                        failureReason = QStringLiteral(
                            "GPU timeline transition crossfade dispatch failed");
                        return false;
                    }

                    auto* destinationSRV = renderer->layerTextureView();
                    if (!destinationSRV) {
                        failureReason = QStringLiteral(
                            "GPU timeline transition destination is not sampleable");
                        return false;
                    }
                    const auto topLeft = renderer->viewportToCanvas({0.0f, 0.0f});
                    const auto bottomRight = renderer->viewportToCanvas(
                        {static_cast<float>(rendererWidth),
                         static_cast<float>(rendererHeight)});
                    if (!renderer->convertLayerToFloat(
                            gpuMattePipeline, destinationSRV,
                            revealPipeline.accumUAV(),
                            static_cast<Diligent::Uint32>(rendererWidth),
                            static_cast<Diligent::Uint32>(rendererHeight)) ||
                        !renderer->blendLayers(
                            gpuMattePipeline,
                            revealPipeline.transitionOutputSRV(),
                            revealPipeline.accumSRV(),
                            revealPipeline.tempUAV(),
                            ArtifactCore::toBlendMode(
                                gpuLayers[leftIndex]->layerBlendType()),
                            1.0f, transitionRegion)) {
                        renderer->setOverrideRTV(mainRenderTarget);
                        failureReason = QStringLiteral(
                            "GPU timeline transition stack blend failed");
                        return false;
                    }
                    revealPipeline.swapAccumAndTemp();

                    renderer->setOverrideRTV(mainRenderTarget);
                    renderer->clearRenderTarget(
                        mainRenderTarget,
                        FloatColor{0.0f, 0.0f, 0.0f, 0.0f});
                    renderer->drawSprite(
                        topLeft.x, topLeft.y, bottomRight.x - topLeft.x,
                        bottomRight.y - topLeft.y,
                        revealPipeline.accumSRV(), 1.0f);
                    renderer->flush();
                    if (snap.gpuMatteResourcePool) {
                        snap.gpuMatteResourcePool->rewind(
                            transitionResourceMark);
                    }
                    transitionSourceViews = {};
                    continue;
                }
                if (drawStep.kind !=
                        CompositionTimelineTransitionDrawStep::Kind::Layer ||
                    drawStep.layerIndex < 0 ||
                    drawStep.layerIndex >= gpuLayers.size()) {
                    continue;
                }
                const auto& layer = gpuLayers[drawStep.layerIndex];
                if (!shouldRenderGpuLayer(layer) || !layer->isVisible() ||
                    !layer->isActiveAt(gpuPos)) continue;
                layer->goToFrame(snap.frameNumber);
                const bool transitionSourceStep =
                    drawStep.evaluationIndex >= 0 &&
                    drawStep.evaluationIndex < static_cast<qint32>(
                        gpuTransitionEvaluations.size());
                if (transitionSourceStep) {
                    const auto& evaluation =
                        gpuTransitionEvaluations[drawStep.evaluationIndex];
                    const bool isLeft = drawStep.layerIndex ==
                        evaluation.leftLayerStackIndex;
                    const bool isRight = drawStep.layerIndex ==
                        evaluation.rightLayerStackIndex;
                    if (!isLeft && !isRight) {
                        continue;
                    }
                    if (!revealPipeline.hasTimelineTransitionTargets()) {
                        failureReason = QStringLiteral(
                            "GPU timeline transition targets were not initialized");
                        return false;
                    }
                    if (isLeft) {
                        transitionSourceViews = {};
                        transitionSourceOpacities = {1.0f, 1.0f};
                        transitionResourceMark = snap.gpuMatteResourcePool
                            ? snap.gpuMatteResourcePool->mark() : 0;
                    }
                    auto* sourceResources = snap.gpuMatteResourcePool
                        ? snap.gpuMatteResourcePool->acquire(false)
                        : nullptr;
                    void* sourceTarget = sourceResources
                        ? sourceResources->colorTarget : nullptr;
                    void* sourceDepth = sourceResources
                        ? sourceResources->depthTarget : nullptr;
                    auto* sourceSRV = renderer->offscreenTextureShaderResourceView(
                        sourceTarget);
                    if (!sourceTarget || !sourceDepth || !sourceSRV) {
                        failureReason = QStringLiteral(
                            "GPU timeline transition source target is unavailable");
                        return false;
                    }
                    renderer->flush();
                    renderer->pushRenderTarget(sourceTarget, sourceDepth);
                    renderer->setClearColor(
                        FloatColor{0.0f, 0.0f, 0.0f, 0.0f});
                    renderer->clear();
                    drawQueueGpuLayer(layer.get(), nullptr, false);
                    renderer->flush();
                    renderer->popRenderTarget();
                    const int sourceIndex = isLeft ? 0 : 1;
                    transitionSourceViews[sourceIndex] = sourceSRV;
                    transitionSourceOpacities[sourceIndex] = layer->opacity();
                    continue;
                }
                std::vector<LayerMatteReference> gpuMatteRefs;
                const auto matteReferences = layer->matteReferences();
                gpuMatteRefs.reserve(matteReferences.size());
                bool hasUnsupportedMatte = false;
                for (const auto& ref : matteReferences) {
                    if (!ref.enabled || ref.sourceLayerId.isNil() ||
                        ref.sourceLayerId == layer->id()) {
                        continue;
                    }
                    if (!gpuMattePipelineReady || layer->is3D() ||
                        ref.fitMode != MatteFitMode::Stretch ||
                        !matteSourceGpuViews.contains(ref.sourceLayerId)) {
                        hasUnsupportedMatte = true;
                        break;
                    }
                    gpuMatteRefs.push_back(ref);
                }
                if (hasUnsupportedMatte ||
                    (!gpuMatteRefs.empty() && layer->revealEnabled())) {
                    failureReason = QStringLiteral(
                        "GPU track matte cannot process this layer; retrying with CPU render: %1")
                        .arg(layer->layerName());
                    return false;
                }
                if (!gpuMatteRefs.empty()) {
                    auto* layerResources = snap.gpuMatteResourcePool
                        ? snap.gpuMatteResourcePool->acquire(true)
                        : nullptr;
                    void* layerTarget = layerResources
                        ? layerResources->colorTarget : nullptr;
                    void* layerDepth = layerResources
                        ? layerResources->depthTarget : nullptr;
                    void* outputTarget = layerResources
                        ? layerResources->computeTarget : nullptr;
                    void* outputTarget2 = layerResources
                        ? layerResources->computeTarget2 : nullptr;
                    auto* layerSRV = renderer->offscreenTextureShaderResourceView(layerTarget);
                    std::array<Diligent::ITextureView*, 2> maskSRVs = {
                        renderer->offscreenTextureShaderResourceView(outputTarget),
                        renderer->offscreenTextureShaderResourceView(outputTarget2)};
                    std::array<Diligent::ITextureView*, 2> maskUAVs = {
                        renderer->offscreenTextureUnorderedAccessView(outputTarget),
                        renderer->offscreenTextureUnorderedAccessView(outputTarget2)};
                    if (!layerTarget || !layerDepth || !outputTarget ||
                        !outputTarget2 || !layerSRV || !maskSRVs[0] ||
                        !maskSRVs[1] || !maskUAVs[0] || !maskUAVs[1]) {
                        failureReason = QStringLiteral(
                            "GPU track matte scratch resources are unavailable: %1")
                            .arg(layer->layerName());
                        return false;
                    }
                    {
                        renderer->pushRenderTarget(layerTarget, layerDepth);
                        renderer->setClearColor(FloatColor{0.0f, 0.0f, 0.0f, 0.0f});
                        renderer->clear();
                        drawQueueGpuLayer(layer.get(), nullptr, false);
                        renderer->flush();
                        renderer->popRenderTarget();

                        Diligent::ITextureView* currentMask = nullptr;
                        size_t outputIndex = 0;
                        bool matteDispatchSucceeded = true;
                        for (size_t first = 0; first < gpuMatteRefs.size();
                             first += 3) {
                            const size_t count = std::min<size_t>(
                                3, gpuMatteRefs.size() - first);
                            std::array<Diligent::ITextureView*, 3> matteViews{};
                            ArtifactCore::MatteTrackParams params;
                            params.matteCount = static_cast<unsigned int>(count);
                            for (size_t slot = 0; slot < count; ++slot) {
                                const auto& ref = gpuMatteRefs[first + slot];
                                matteViews[slot] = matteSourceGpuViews.value(
                                    ref.sourceLayerId);
                                const auto mode = shaderModeFor(ref);
                                const auto blendMode = shaderBlendModeFor(ref);
                                const float opacity = std::clamp(ref.opacity, 0.0f, 1.0f);
                                if (slot == 0) {
                                    params.matteMode0 = mode;
                                    params.matteBlendMode0 = blendMode;
                                    params.matteOpacity0 = opacity;
                                } else if (slot == 1) {
                                    params.matteMode1 = mode;
                                    params.matteBlendMode1 = blendMode;
                                    params.matteOpacity1 = opacity;
                                } else {
                                    params.matteMode2 = mode;
                                    params.matteBlendMode2 = blendMode;
                                    params.matteOpacity2 = opacity;
                                }
                            }
                            params.lumaMode = 0;
                            matteDispatchSucceeded = renderer->applyTrackMatte(
                                gpuMattePipeline, layerSRV, matteViews[0],
                                count > 1 ? matteViews[1] : nullptr,
                                count > 2 ? matteViews[2] : nullptr,
                                maskUAVs[outputIndex], params,
                                static_cast<Diligent::Uint32>(gpuMatteSize.width()),
                                static_cast<Diligent::Uint32>(gpuMatteSize.height()),
                                currentMask, true);
                            if (!matteDispatchSucceeded) {
                                break;
                            }
                            currentMask = maskSRVs[outputIndex];
                            outputIndex = 1u - outputIndex;
                        }
                        ArtifactCore::MatteTrackParams applyParams;
                        applyParams.matteCount = 0;
                        applyParams.lumaMode = 0;
                        matteDispatchSucceeded = matteDispatchSucceeded &&
                            renderer->applyTrackMatte(
                                gpuMattePipeline, layerSRV,
                                nullptr, nullptr, nullptr, maskUAVs[outputIndex],
                                applyParams,
                                static_cast<Diligent::Uint32>(gpuMatteSize.width()),
                                static_cast<Diligent::Uint32>(gpuMatteSize.height()),
                                currentMask, false);
                        if (matteDispatchSucceeded) {
                            renderer->drawSprite(
                                0.0f, 0.0f, static_cast<float>(gpuMatteSize.width()),
                                static_cast<float>(gpuMatteSize.height()),
                                maskSRVs[outputIndex], 1.0f);
                            renderer->flush();
                            continue;
                        }
                    }
                    failureReason = QStringLiteral(
                        "GPU track matte dispatch failed; retrying with CPU render: %1")
                        .arg(layer->layerName());
                    return false;
                }
                if (layer->revealEnabled()) {
                    layer->goToFrame(snap.frameNumber);
                    const auto settings = layer->revealSettings();
                    const auto map = layer->revealMapView();
                    auto* mapSRV = settings.pattern >= 3 ? revealPipeline.revealMapSRV(layer.get()) : nullptr;
                    if (map.failed || (settings.pattern >= 3 && !mapSRV)) {
                        failureReason = QStringLiteral("Reveal map is unavailable or the map cache is full: %1").arg(layer->layerName());
                        return false;
                    }
                    renderer->flush();
                    renderer->pushRenderTarget(revealPipeline.layerRTV(), nullptr);
                    renderer->setClearColor(FloatColor{0,0,0,0}); renderer->clear();
                    drawQueueGpuLayer(layer.get(), &matteSourceImages, true);
                    renderer->flush(); renderer->popRenderTarget();
                    renderer->unbindColorTargetsForCompute();
                    const QRectF bounds = layer->localBounds();
                    bool invertible = false;
                    const QTransform inverse = layer->getGlobalTransform().inverted(&invertible);
                    if (!invertible || bounds.width() <= 0 || bounds.height() <= 0) {
                        failureReason = QStringLiteral("Invalid Reveal layer bounds or transform"); return false;
                    }
                    const auto localUV = [&](float x, float y) {
                        const auto canvas = renderer->viewportToCanvas({x,y});
                        const QPointF local = inverse.map(QPointF(canvas.x,canvas.y));
                        return QPointF((local.x()-bounds.left())/bounds.width(), (local.y()-bounds.top())/bounds.height());
                    };
                    const QPointF origin = localUV(0,0), dx = localUV(1,0)-origin, dy = localUV(0,1)-origin;
                    GpuSpatialEffectNode node; node.kind = GpuSpatialEffectKind::Reveal;
                    node.parameters = {static_cast<float>(dx.x()),static_cast<float>(dy.x()),static_cast<float>(origin.x()),static_cast<float>(bounds.width()/bounds.height()),
                        static_cast<float>(dx.y()),static_cast<float>(dy.y()),static_cast<float>(origin.y()),1.0f,
                        settings.progress,settings.softness,static_cast<float>(settings.pattern),settings.angle*0.017453292519943295f,
                        settings.centerX,settings.centerY,static_cast<float>(settings.seed),settings.reverse ? 1.0f : 0.0f};

                    for (const float parameter : node.parameters) {
                        if (!std::isfinite(parameter)) { failureReason = QStringLiteral("Invalid Reveal coordinate mapping"); return false; }
                    }
                    const auto context = renderer->immediateContext();
                    if (!gpuMattePipeline || !renderer->convertLayerToFloat(gpuMattePipeline,
                        revealPipeline.layerSRV(), revealPipeline.layerFloatUAV(), rendererWidth, rendererHeight) ||
                        !revealPipeline.applySpatialEffect(context.RawPtr(), revealPipeline.layerFloatSRV(),
                            revealPipeline.tempUAV(), revealPipeline.layerFloatUAV(), node,
                            nullptr, false, mapSRV)) {
                        failureReason = QStringLiteral("Reveal GPU dispatch failed"); return false;
                    }
                    const auto topLeft = renderer->viewportToCanvas({0,0});
                    const auto bottomRight = renderer->viewportToCanvas({static_cast<float>(rendererWidth),static_cast<float>(rendererHeight)});
                    renderer->drawSprite(topLeft.x,topLeft.y,bottomRight.x-topLeft.x,bottomRight.y-topLeft.y,
                        revealPipeline.layerFloatSRV(),1.0f);
                    renderer->flush();
                    continue;
                }
                if (layer.get() == fogModel) {
                    auto* depthDSV = renderer->liveDepthStencilView();
                    auto* depthSRV = renderer->liveDepthShaderResourceView();
                    auto* compositionSRV = renderer->layerTextureView();
                    if (!depthDSV || !depthSRV || !revealPipeline.accumRTV() ||
                        !revealPipeline.tempUAV() || !compositionSRV) {
                        failureReason = QStringLiteral("Local fog HDR or depth target is unavailable");
                        return false;
                    }
                    renderer->flush();
                    QMatrix4x4 lightViewProjection;
                    ArtifactCore::Light shadowLight;
                    bool hasFogShadow = false;
                    if (localFog.useSceneLight) {
                        for (const auto& candidate : gpuLayers) {
                            const auto* light = dynamic_cast<const ArtifactLightLayer*>(
                                candidate.get());
                            if (!light || !light->isVisible() ||
                                !light->isActiveAt(gpuPos) || !light->castsShadows())
                                continue;
                            const bool spot = light->lightType() == LightType::Spot;
                            if (!spot && light->lightType() != LightType::Parallel)
                                continue;
                            const auto transform = light->getGlobalTransform4x4();
                            const auto position = transform.map(QVector3D{});
                            auto direction = transform.mapVector(QVector3D(0, 0, 1));
                            if (direction.lengthSquared() <= 1.0e-6f)
                                direction = QVector3D(0, 0, 1);
                            if (!buildSceneShadowProjection(
                                    lightViewProjection, position, direction, spot,
                                    light->coneAngle().value, light->coneLength().value))
                                continue;
                            const auto color = light->color();
                            shadowLight.setType(spot ? ArtifactCore::LightType::Spot
                                                     : ArtifactCore::LightType::Directional);
                            shadowLight.setColor({color.r(), color.g(), color.b()});
                            shadowLight.setIntensity(std::max(0.f, light->intensity().value / 100.f));
                            shadowLight.setCastsShadows(true);
                            hasFogShadow = true;
                            break;
                        }
                    }
                    renderer->beginShadowMapFrame(
                        lightViewProjection, hasFogShadow ? &shadowLight : nullptr, hasFogShadow);
                    renderer->pushRenderTarget(revealPipeline.accumRTV(), depthDSV);
                    renderer->flush();
                    renderer->unbindColorTargetsForCompute();
                    if (!renderer->convertLayerToFloat(gpuMattePipeline,
                            compositionSRV, revealPipeline.accumUAV(),
                            static_cast<Diligent::Uint32>(rendererWidth),
                            static_cast<Diligent::Uint32>(rendererHeight))) {
                        failureReason = QStringLiteral("Local fog background copy failed");
                        return false;
                    }
                    renderer->clearDepthRenderTarget(depthDSV, 1.f);
                    drawQueueGpuLayer(layer.get(), &matteSourceImages,
                                      hasTimelineTransitions);
                    renderer->flush();
                    renderer->popRenderTarget();
                    if (hasFogShadow)
                        renderer->renderShadowMapFrame();
                    const double fps = snap.composition->frameRate().framerate();
                    const float time = static_cast<float>(
                        snap.frameNumber / (fps > 0.0 ? fps : 30.0));
                    // revealPipeline.accum is the canonical BGRA image buffer.
                    const bool fogDispatched = renderer->applySceneLocalFog(
                            revealPipeline.accumSRV(), depthSRV, revealPipeline.tempUAV(),
                            cameraView, cameraProjection, localFog.minimum,
                            localFog.maximum, localFog.tint, localFog.density,
                            localFog.windSpeed, time, hasFogShadow,
                            ArtifactCore::SurfaceChannelOrder::BGRA, true);
                    renderer->beginShadowMapFrame(QMatrix4x4{}, nullptr);
                    if (!fogDispatched) {
                        failureReason = QStringLiteral("Local fog GPU dispatch failed");
                        return false;
                    }
                    renderer->setOverrideRTV(mainRenderTarget);
                    const auto topLeft = renderer->viewportToCanvas({0.f, 0.f});
                    const auto bottomRight = renderer->viewportToCanvas(
                        {static_cast<float>(rendererWidth), static_cast<float>(rendererHeight)});
                    renderer->drawSprite(topLeft.x, topLeft.y, bottomRight.x - topLeft.x,
                        bottomRight.y - topLeft.y, revealPipeline.tempSRV(), 1.f);
                    renderer->flush();
                    continue;
                }
                drawQueueGpuLayer(layer.get(), &matteSourceImages,
                                  hasTimelineTransitions);
            }
            renderer->flush();
            if (velocityTargetRequested) {
                auto* velocityRTV = revealPipeline.velocityRTV();
                auto* depthDSV = renderer->liveDepthStencilView();
                if (!revealPipeline.hasVelocityTarget() || !velocityRTV ||
                    !depthDSV) {
                    failureReason = QStringLiteral(
                        "Motion blur velocity or depth target is unavailable");
                    return false;
                }
                renderer->clearRenderTarget(
                    velocityRTV, FloatColor{0.5f, 0.5f, 0.5f, 0.0f});
                for (const auto& layer : gpuLayers) {
                    if (!shouldRenderGpuLayer(layer) || !layer->isVisible() ||
                        !layer->isActiveAt(gpuPos) || !layer->is3D() ||
                        // Light layers own scene lighting, not motion. Drawing
                        // them here would stamp the gizmo/glow into velocity.
                        dynamic_cast<ArtifactLightLayer*>(layer.get())) {
                        continue;
                    }
                    layer->goToFrame(snap.frameNumber);
                    if (has3DCamera) {
                        renderer->set3DCameraMatrices(cameraView, cameraProjection);
                        renderer->setPrevious3DCameraMatrices(
                            previousCameraView, previousCameraProjection);
                    }
                    renderer->setOverrideRTV(velocityRTV);
                    renderer->setOverrideDSV(depthDSV);
                    renderer->setMeshVelocityOnlyPass(true);
                    layer->draw(renderer);
                    renderer->setMeshVelocityOnlyPass(false);
                    renderer->setOverrideDSV(nullptr);
                    renderer->setOverrideRTV(nullptr);
                    if (has3DCamera) {
                        renderer->reset3DCameraMatrices();
                    }
                }
                renderer->flush();
            }
            // Remaining mesh AOVs, produced exactly like velocity above: one
            // sequential redraw per 3D layer into each requested auxiliary
            // target with the matching mesh-only pass flag. 2D layers have no
            // mesh G-buffer; their ObjectId/Velocity/MaterialId are generated
            // by the CPU pass after readback instead of being fabricated here.
            if (auxAovRequested) {
                auto* const auxDepthDSV = renderer->liveDepthStencilView();
                enum class AuxPassKind { Emission, Normal, Albedo, Position, Uv, ObjectId, MaterialId };
                struct AuxProducer {
                    bool requested = false;
                    bool hasTarget = false;
                    Diligent::ITextureView* rtv = nullptr;
                    FloatColor clearColor{0.0f, 0.0f, 0.0f, 0.0f};
                    AuxPassKind kind = AuxPassKind::Emission;
                    const char* name = "";
                };
                const AuxProducer producers[] = {
                    {emissionChannelRequested, revealPipeline.hasEmissionTarget(),
                     revealPipeline.emissionRTV(), FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
                     AuxPassKind::Emission, "Emission"},
                    {normalChannelRequested, revealPipeline.hasNormalTarget(),
                     revealPipeline.normalRTV(), FloatColor{0.5f, 0.5f, 1.0f, 0.0f},
                     AuxPassKind::Normal, "Normal"},
                    {albedoChannelRequested, revealPipeline.hasAlbedoTarget(),
                     revealPipeline.albedoRTV(), FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
                     AuxPassKind::Albedo, "Albedo"},
                    {positionChannelRequested, revealPipeline.hasPositionTarget(),
                     revealPipeline.positionRTV(), FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
                     AuxPassKind::Position, "Position"},
                    {uvChannelRequested, revealPipeline.hasUvTarget(),
                     revealPipeline.uvRTV(), FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
                     AuxPassKind::Uv, "UV"},
                    {objectIdChannelRequested, revealPipeline.hasObjectIdTarget(),
                     revealPipeline.objectIdRTV(), FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
                     AuxPassKind::ObjectId, "ObjectId"},
                    {materialIdChannelRequested, revealPipeline.hasMaterialIdTarget(),
                     revealPipeline.materialIdRTV(), FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
                     AuxPassKind::MaterialId, "MaterialId"},
                };
                for (const auto& producer : producers) {
                    if (!producer.requested) {
                        continue;
                    }
                    if (!producer.hasTarget || !producer.rtv || !auxDepthDSV) {
                        failureReason = QStringLiteral(
                            "%1 AOV target is unavailable").arg(QLatin1String(producer.name));
                        return false;
                    }
                    renderer->clearRenderTarget(producer.rtv, producer.clearColor);
                    for (const auto& layer : gpuLayers) {
                        if (!shouldRenderGpuLayer(layer) || !layer->isVisible() ||
                            !layer->isActiveAt(gpuPos) || !layer->is3D() ||
                            dynamic_cast<ArtifactLightLayer*>(layer.get())) {
                            continue;
                        }
                        layer->goToFrame(snap.frameNumber);
                        if (has3DCamera) {
                            renderer->set3DCameraMatrices(cameraView, cameraProjection);
                        }
                        renderer->setOverrideRTV(producer.rtv);
                        renderer->setOverrideDSV(auxDepthDSV);
                        switch (producer.kind) {
                        case AuxPassKind::Emission:
                            renderer->setMeshEmissionOnlyPass(true);
                            break;
                        case AuxPassKind::Normal:
                            renderer->setMeshNormalOnlyPass(true);
                            break;
                        case AuxPassKind::Albedo:
                            renderer->setMeshAlbedoOnlyPass(true);
                            break;
                        case AuxPassKind::Position:
                            renderer->setMeshPositionOnlyPass(true);
                            break;
                        case AuxPassKind::Uv:
                            renderer->setMeshUvOnlyPass(true);
                            break;
                        case AuxPassKind::ObjectId:
                            renderer->setMeshIdPass(
                                ArtifactIRenderer::ChannelType::ObjectId,
                                ArtifactCore::Image::Cryptomatte::CryptoSample::nameToFloat(
                                    layer->id().toString()));
                            break;
                        case AuxPassKind::MaterialId: {
                            QString materialKey =
                                layer->layerName() + QStringLiteral("|material");
                            if (auto* modelLayer =
                                    dynamic_cast<Artifact3DLayer*>(layer.get())) {
                                materialKey = modelLayer->materialSignature();
                            }
                            renderer->setMeshIdPass(
                                ArtifactIRenderer::ChannelType::MaterialId,
                                ArtifactCore::Image::Cryptomatte::CryptoSample::nameToFloat(materialKey));
                            break;
                        }
                        }
                        layer->draw(renderer);
                        switch (producer.kind) {
                        case AuxPassKind::Emission:
                            renderer->setMeshEmissionOnlyPass(false);
                            break;
                        case AuxPassKind::Normal:
                            renderer->setMeshNormalOnlyPass(false);
                            break;
                        case AuxPassKind::Albedo:
                            renderer->setMeshAlbedoOnlyPass(false);
                            break;
                        case AuxPassKind::Position:
                            renderer->setMeshPositionOnlyPass(false);
                            break;
                        case AuxPassKind::Uv:
                            renderer->setMeshUvOnlyPass(false);
                            break;
                        case AuxPassKind::ObjectId:
                        case AuxPassKind::MaterialId:
                            renderer->setMeshIdPass(ArtifactIRenderer::ChannelType::Custom, 0.0f);
                            break;
                        }
                        renderer->setOverrideDSV(nullptr);
                        renderer->setOverrideRTV(nullptr);
                        if (has3DCamera) {
                            renderer->reset3DCameraMatrices();
                        }
                    }
                }
                renderer->flush();
            }
            if (beautyMotionBlurRequested) {
                MotionBlurPass* motionBlurPass = snap.gpuMotionBlurPass
                    ? snap.gpuMotionBlurPass : &gpuMotionBlurPass_;
                auto context = renderer->immediateContext();
                auto* colorSRV = renderer->layerTextureView();
                auto* velocitySRV = revealPipeline.velocitySRV();
                auto* depthSRV = renderer->liveDepthShaderResourceView();
                if (!motionBlurPass || !context || !colorSRV || !velocitySRV ||
                    !depthSRV ||
                    !motionBlurPass->initialize(renderer->device(), context.RawPtr())) {
                    failureReason = QStringLiteral(
                        "Motion blur GPU resources could not be prepared");
                    return false;
                }

                MotionBlurSettings timelineSettings;
                timelineSettings = snap.timelineMotionBlur;

                MotionBlurSettings cameraSettings;
                cameraSettings.enabled = cameraMotionBlurRequested;
                cameraSettings.shutterAngle = cameraMotionBlurRequested
                    ? 360.0f * std::clamp(
                          activeCamera->blurAmount().value / 100.0f, 0.0f, 1.0f)
                    : 180.0f;
                cameraSettings.shutterPhase = 0.0f;
                cameraSettings.sampleCount = 8;
                cameraSettings.shutterShape = timelineSettings.shutterShape;
                cameraSettings.trapezoidPlateau =
                    timelineSettings.trapezoidPlateau;

                renderer->unbindColorTargetsForCompute();
                bool applied = false;
                Diligent::ITextureView* blurredSRV = nullptr;
                if (timelineMotionBlurRequested) {
                    applied = motionBlurPass->applyWithCandidates(
                        context.RawPtr(), colorSRV, velocitySRV, depthSRV,
                        revealPipeline.tempUAV(),
                        revealPipeline.motionBlurScratchSRV(0),
                        revealPipeline.motionBlurScratchUAV(0),
                        revealPipeline.motionBlurScratchSRV(1),
                        revealPipeline.motionBlurScratchUAV(1),
                        static_cast<unsigned>(rendererWidth),
                        static_cast<unsigned>(rendererHeight), timelineSettings);
                    if (!applied) {
                        failureReason = QStringLiteral(
                            "Timeline motion blur GPU dispatch failed");
                        return false;
                    }
                    blurredSRV = revealPipeline.tempSRV();
                }
                if (cameraMotionBlurRequested) {
                    applied = motionBlurPass->applyWithCandidates(
                        context.RawPtr(),
                        timelineMotionBlurRequested ? blurredSRV : colorSRV,
                        velocitySRV, depthSRV,
                        timelineMotionBlurRequested
                            ? revealPipeline.accumUAV()
                            : revealPipeline.tempUAV(),
                        revealPipeline.motionBlurScratchSRV(0),
                        revealPipeline.motionBlurScratchUAV(0),
                        revealPipeline.motionBlurScratchSRV(1),
                        revealPipeline.motionBlurScratchUAV(1),
                        static_cast<unsigned>(rendererWidth),
                        static_cast<unsigned>(rendererHeight), cameraSettings);
                    if (!applied) {
                        failureReason = QStringLiteral(
                            "Camera motion blur GPU dispatch failed");
                        return false;
                    }
                    blurredSRV = timelineMotionBlurRequested
                        ? revealPipeline.accumSRV() : revealPipeline.tempSRV();
                }
                if (!applied || !blurredSRV) {
                    failureReason = QStringLiteral(
                        "Motion blur GPU dispatch produced no output");
                    return false;
                }

                renderer->clearRenderTarget(FloatColor{0.0f, 0.0f, 0.0f, 0.0f});
                const auto topLeft = renderer->viewportToCanvas({0.0f, 0.0f});
                const auto bottomRight = renderer->viewportToCanvas(
                    {static_cast<float>(rendererWidth),
                     static_cast<float>(rendererHeight)});
                renderer->drawSprite(
                    topLeft.x, topLeft.y, bottomRight.x - topLeft.x,
                    bottomRight.y - topLeft.y, blurredSRV, 1.0f);
                renderer->flush();
            }
            if (applyExportFxaa) {
                auto* sourceColor = renderer->layerTextureView();
                auto* destinationColor =
                    snap.gpuRevealPipeline->tempUAV();
                const auto context = renderer->immediateContext();
                renderer->flush();
                renderer->unbindColorTargetsForCompute();
                if (!sourceColor || !destinationColor || !context ||
                    !snap.gpuRevealPipeline
                         ->applyFastApproximateAntiAliasing(
                             context.RawPtr(), sourceColor,
                             destinationColor)) {
                    failureReason = QStringLiteral(
                        "Render Queue FXAA dispatch failed");
                    return false;
                }
                renderer->setOverrideRTV(mainRenderTarget);
                renderer->clearRenderTarget(
                    FloatColor{0.0f, 0.0f, 0.0f, 0.0f});
                const auto topLeft = renderer->viewportToCanvas({0.0f, 0.0f});
                const auto bottomRight = renderer->viewportToCanvas(
                    {static_cast<float>(rendererWidth),
                     static_cast<float>(rendererHeight)});
                renderer->drawSprite(
                    topLeft.x, topLeft.y, bottomRight.x - topLeft.x,
                    bottomRight.y - topLeft.y,
                    snap.gpuRevealPipeline->tempSRV(), 1.0f);
                renderer->flush();
            }
            if (requiresChannels) {
                output.channels = renderer->readbackToMultiChannelImage();
                // 2D AOV pass (export cold path only): the mesh producers above
                // cover 3D layers. 2D layers have no G-buffer, so their
                // ObjectId/MaterialId/Velocity are generated here from measured
                // solo-layer coverage instead of being fabricated. 3D layers
                // also pass through this loop at their stack position so their
                // coverage attenuates the 2D contributions behind them:
                //  - a layer's contribution is its solo alpha over transparent
                //    black, attenuated by the accumulated coverage of layers
                //    in front of it (painter's algorithm, front-to-back);
                //  - ObjectId/MaterialId hold the dominant (largest
                //    contribution) layer's encoded ID, and Velocity that
                //    layer's transform displacement in decoded NDC-delta
                //    units (2*dx/w, 2*dy/h), matching the 3D velocity
                //    metadata (ndc_delta_xy);
                //  - GPU-produced 3D values win where present; this pass only
                //    fills zero/background pixels (mixed-comp rule).
                // The same ranked top-2 contributions feed the Cryptomatte
                // sidecars. Buffers are full-frame float arrays freed at the
                // end of the pass; this runs only on explicit AOV export.
                const bool want2dObjectId = snap.job.multiChannelExportEnabled &&
                    requestedMultiChannelContains(snap.job, QStringLiteral("ObjectId"));
                const bool want2dMaterialId = snap.job.multiChannelExportEnabled &&
                    requestedMultiChannelContains(snap.job, QStringLiteral("MaterialId"));
                const bool want2dVelocity = snap.job.multiChannelExportEnabled &&
                    (requestedMultiChannelContains(snap.job, QStringLiteral("Velocity.X")) ||
                     requestedMultiChannelContains(snap.job, QStringLiteral("Velocity.Y")));
                if ((want2dObjectId || want2dMaterialId || want2dVelocity) &&
                    rendererWidth > 0 && rendererHeight > 0) {
                    // All drawable layers participate in front-to-back
                    // coverage attenuation at their stack position, including
                    // 3D layers, so a 2D layer behind a 3D object does not
                    // claim the object's pixels. Only Velocity stays 3D/GPU
                    // owned; 2D entries additionally carry a frame delta.
                    struct Layer2dEntry {
                        ArtifactAbstractLayer* layer = nullptr;
                        bool is3d = false;
                        float objectId = 0.0f;
                        float materialId = 0.0f;
                        QString objectName;
                        QString materialName;
                        QTransform frameDelta; // prev * curr^-1 (identity if singular)
                    };
                    std::vector<Layer2dEntry> layers2d;
                    const qint64 prevFrame =
                        snap.frameNumber > 0 ? snap.frameNumber - 1 : snap.frameNumber;
                    // Front-to-back: allLayerRef is draw order (bottom first).
                    for (qsizetype li = static_cast<qsizetype>(gpuLayers.size()) - 1; li >= 0; --li) {
                        const auto& layer = gpuLayers[static_cast<std::size_t>(li)];
                        if (!shouldRenderGpuLayer(layer) || !layer->isVisible() ||
                            !layer->isActiveAt(gpuPos) ||
                            layer->isGroupLayer() || layer->isAdjustmentLayer() ||
                            layer->isNullLayer() ||
                            dynamic_cast<ArtifactLightLayer*>(layer.get()) ||
                            dynamic_cast<ArtifactCameraLayer*>(layer.get())) {
                            continue;
                        }
                        Layer2dEntry entry;
                        entry.layer = layer.get();
                        entry.is3d = layer->is3D();
                        entry.objectName = layer->id().toString();
                        entry.objectId =
                            ArtifactCore::Image::Cryptomatte::CryptoSample::nameToFloat(entry.objectName);
                        entry.materialName = layer->layerName() + QStringLiteral("|material");
                        if (auto* modelLayer = dynamic_cast<Artifact3DLayer*>(layer.get())) {
                            entry.materialName = modelLayer->materialSignature();
                        }
                        entry.materialId =
                            ArtifactCore::Image::Cryptomatte::CryptoSample::nameToFloat(entry.materialName);
                        if (!entry.is3d) {
                            const QTransform currentGlobal = layer->getGlobalTransformAt(snap.frameNumber);
                            const QTransform previousGlobal = layer->getGlobalTransformAt(prevFrame);
                            bool invertible = false;
                            const QTransform currentInverse = currentGlobal.inverted(&invertible);
                            entry.frameDelta = invertible ? (previousGlobal * currentInverse) : QTransform();
                        }
                        layers2d.push_back(std::move(entry));
                    }
                    if (!layers2d.empty()) {
                        auto* scratchSlot = snap.gpuMatteResourcePool
                            ? snap.gpuMatteResourcePool->acquire(false)
                            : nullptr;
                        void* scratchTarget = scratchSlot ? scratchSlot->colorTarget : nullptr;
                        void* scratchDepth = scratchSlot ? scratchSlot->depthTarget : nullptr;
                        auto* scratchSRV = scratchTarget
                            ? renderer->offscreenTextureShaderResourceView(scratchTarget)
                            : nullptr;
                        if (!scratchTarget || !scratchDepth || !scratchSRV) {
                            failureReason = QStringLiteral(
                                "2D AOV scratch target is unavailable");
                            return false;
                        }
                        const std::size_t pixelCount =
                            static_cast<std::size_t>(rendererWidth) *
                            static_cast<std::size_t>(rendererHeight);
                        std::vector<float> remaining(pixelCount, 1.0f);
                        std::vector<float> bestCoverage(pixelCount, 0.0f);
                        std::vector<float> velocityValuesX(
                            want2dVelocity ? pixelCount : 0, 0.0f);
                        std::vector<float> velocityValuesY(
                            want2dVelocity ? pixelCount : 0, 0.0f);
                        struct RankedTop2 {
                            float id0 = 0.0f;
                            float coverage0 = 0.0f;
                            float id1 = 0.0f;
                            float coverage1 = 0.0f;
                        };
                        std::vector<RankedTop2> rankedObject(
                            want2dObjectId ? pixelCount : 0);
                        std::vector<RankedTop2> rankedMaterial(
                            want2dMaterialId ? pixelCount : 0);
                        const auto mergeRanked = [](RankedTop2& rank, float id, float coverage) {
                            if (id == 0.0f || coverage <= 0.0f) return;
                            if (id == rank.id0) {
                                rank.coverage0 = std::min(1.0f, rank.coverage0 + coverage);
                                return;
                            }
                            if (id == rank.id1) {
                                rank.coverage1 = std::min(1.0f, rank.coverage1 + coverage);
                                if (rank.coverage1 > rank.coverage0) {
                                    std::swap(rank.id0, rank.id1);
                                    std::swap(rank.coverage0, rank.coverage1);
                                }
                                return;
                            }
                            if (coverage > rank.coverage0) {
                                rank.id1 = rank.id0;
                                rank.coverage1 = rank.coverage0;
                                rank.id0 = id;
                                rank.coverage0 = coverage;
                            } else if (coverage > rank.coverage1) {
                                rank.id1 = id;
                                rank.coverage1 = coverage;
                            }
                        };
                        for (const auto& entry : layers2d) {
                            renderer->pushRenderTarget(scratchTarget, scratchDepth);
                            renderer->setClearColor(FloatColor{0.0f, 0.0f, 0.0f, 0.0f});
                            renderer->clear();
                            entry.layer->goToFrame(snap.frameNumber);
                            drawQueueGpuLayer(entry.layer, &matteSourceImages, false);
                            renderer->flush();
                            const QImage solo = renderer->readbackTextureViewToImage(scratchSRV);
                            renderer->popRenderTarget();
                            if (solo.width() != rendererWidth ||
                                solo.height() != rendererHeight || !solo.hasAlphaChannel()) {
                                failureReason = QStringLiteral(
                                    "2D AOV solo-layer readback size mismatch");
                                return false;
                            }
                            const auto* bits = solo.constBits();
                            const qsizetype stride = solo.bytesPerLine();
                            for (int y = 0; y < rendererHeight; ++y) {
                                const auto* row = bits + static_cast<std::size_t>(y) * stride;
                                const std::size_t rowBase =
                                    static_cast<std::size_t>(y) *
                                    static_cast<std::size_t>(rendererWidth);
                                for (int x = 0; x < rendererWidth; ++x) {
                                    const float alpha =
                                        static_cast<float>(row[x * 4 + 3]) / 255.0f;
                                    if (alpha <= 0.0f) continue;
                                    const std::size_t i = rowBase + static_cast<std::size_t>(x);
                                    const float contribution = alpha * remaining[i];
                                    if (contribution <= 0.0f) continue;
                                    if (want2dObjectId) {
                                        mergeRanked(rankedObject[i], entry.objectId, contribution);
                                    }
                                    if (want2dMaterialId) {
                                        mergeRanked(rankedMaterial[i], entry.materialId, contribution);
                                    }
                                    if (want2dVelocity && !entry.is3d &&
                                        contribution > bestCoverage[i]) {
                                        bestCoverage[i] = contribution;
                                        const QPointF point(x + 0.5, y + 0.5);
                                        const QPointF previous = entry.frameDelta.map(point);
                                        velocityValuesX[i] = static_cast<float>(
                                            2.0 * (point.x() - previous.x()) / rendererWidth);
                                        velocityValuesY[i] = static_cast<float>(
                                            2.0 * (point.y() - previous.y()) / rendererHeight);
                                    }
                                    remaining[i] *= (1.0f - alpha);
                                }
                            }
                        }
                        const auto channelDataOrNull =
                            [&](ArtifactCore::ChannelType type) -> float* {
                            auto channel = output.channels.getChannel(type);
                            return (channel && channel->data() &&
                                    channel->size() == pixelCount)
                                ? channel->data()
                                : nullptr;
                        };
                        if (want2dVelocity) {
                            if (!output.channels.hasChannel(ArtifactCore::ChannelType::VelocityX)) {
                                output.channels.addChannel(ArtifactCore::ChannelType::VelocityX);
                            }
                            if (!output.channels.hasChannel(ArtifactCore::ChannelType::VelocityY)) {
                                output.channels.addChannel(ArtifactCore::ChannelType::VelocityY);
                            }
                            float* velX = channelDataOrNull(ArtifactCore::ChannelType::VelocityX);
                            float* velY = channelDataOrNull(ArtifactCore::ChannelType::VelocityY);
                            if (velX && velY) {
                                for (std::size_t i = 0; i < pixelCount; ++i) {
                                    if (velX[i] == 0.0f && velY[i] == 0.0f &&
                                        bestCoverage[i] > 0.0f) {
                                        velX[i] = velocityValuesX[i];
                                        velY[i] = velocityValuesY[i];
                                    }
                                }
                            }
                        }
                        const auto fillIdChannel = [&](ArtifactCore::ChannelType type,
                                                       const std::vector<RankedTop2>& ranked) {
                            if (!output.channels.hasChannel(type)) {
                                output.channels.addChannel(type);
                            }
                            float* dst = channelDataOrNull(type);
                            if (!dst) return;
                            for (std::size_t i = 0; i < pixelCount; ++i) {
                                if (dst[i] == 0.0f && ranked[i].coverage0 > 0.0f) {
                                    dst[i] = ranked[i].id0;
                                }
                            }
                        };
                        if (want2dObjectId) {
                            fillIdChannel(ArtifactCore::ChannelType::ObjectId, rankedObject);
                        }
                        if (want2dMaterialId) {
                            fillIdChannel(ArtifactCore::ChannelType::MaterialId, rankedMaterial);
                        }
                        // Cryptomatte sidecars from the ranked contributions.
                        // 3D pixels (GPU ID present, no 2D contribution) become
                        // a single ranked sample with beauty-alpha coverage;
                        // deeper 3D ranks are not available on this path.
                        const float* gpuObjectIds =
                            want2dObjectId
                                ? channelDataOrNull(ArtifactCore::ChannelType::ObjectId)
                                : nullptr;
                        const float* gpuMaterialIds =
                            want2dMaterialId
                                ? channelDataOrNull(ArtifactCore::ChannelType::MaterialId)
                                : nullptr;
                        const float* beautyAlpha =
                            channelDataOrNull(ArtifactCore::ChannelType::Alpha);
                        const auto buildCryptomatteImage =
                            [&](const std::vector<RankedTop2>& ranked, const float* gpuIds,
                                bool material) {
                            std::vector<float> id0(pixelCount, 0.0f);
                            std::vector<float> cov0(pixelCount, 0.0f);
                            std::vector<float> id1(pixelCount, 0.0f);
                            std::vector<float> cov1(pixelCount, 0.0f);
                            bool anyContent = false;
                            for (std::size_t i = 0; i < pixelCount; ++i) {
                                id0[i] = ranked[i].id0;
                                cov0[i] = ranked[i].coverage0;
                                id1[i] = ranked[i].id1;
                                cov1[i] = ranked[i].coverage1;
                                if (cov0[i] > 0.0f) anyContent = true;
                                if (cov0[i] == 0.0f && gpuIds && gpuIds[i] != 0.0f) {
                                    id0[i] = gpuIds[i];
                                    cov0[i] = beautyAlpha
                                        ? std::clamp(beautyAlpha[i], 0.0f, 1.0f)
                                        : 1.0f;
                                    anyContent = true;
                                }
                            }
                            if (!anyContent) return ArtifactCore::SharedPtr<const ArtifactCore::Image::Cryptomatte::CryptoImage>();
                            ArtifactCore::Image::Cryptomatte::CryptoImage image;
                            image.fromRankedBuffers(id0, cov0, id1, cov1,
                                                    rendererWidth, rendererHeight);
                            // Register every layer (same naming rules as
                            // buildCryptomatteManifestJson) so the sidecar
                            // manifest matches the header attributes.
                            for (const auto& layer : gpuLayers) {
                                if (!layer) continue;
                                if (material) {
                                    QString materialKey =
                                        layer->layerName() + QStringLiteral("|material");
                                    if (auto* modelLayer =
                                            dynamic_cast<Artifact3DLayer*>(layer.get())) {
                                        materialKey = modelLayer->materialSignature();
                                    }
                                    image.manifest().addEntry(materialKey);
                                } else {
                                    image.manifest().addEntry(layer->id().toString());
                                }
                            }
                            return ArtifactCore::SharedPtr<const ArtifactCore::Image::Cryptomatte::CryptoImage>(
                                std::make_shared<const ArtifactCore::Image::Cryptomatte::CryptoImage>(
                                    std::move(image)));
                        };
                        if (want2dObjectId) {
                            output.cryptomatteObject =
                                buildCryptomatteImage(rankedObject, gpuObjectIds, false);
                        }
                        if (want2dMaterialId) {
                            output.cryptomatteMaterial =
                                buildCryptomatteImage(rankedMaterial, gpuMaterialIds, true);
                        }
                    }
                }
                const QStringList missing = missingRequestedMultiChannelChannels(
                    snap.job, output.channels);
                if (!missing.isEmpty()) {
                    failureReason = QStringLiteral("Requested AOV channels were not generated: %1")
                        .arg(missing.join(QStringLiteral(", ")));
                    return false;
                }
                if (snap.job.deepExportEnabled) {
                    output.deep = deepImageFromResolvedChannels(output.channels);
                    if (output.deep.isEmpty()) {
                        failureReason = QStringLiteral(
                            "Deep EXR requires populated Beauty RGBA and Depth AOVs");
                        return false;
                    }
                }
            } else {
                // Preserve the established F32 path whenever the composition
                // owns effects. The common no-effect path can read RGBA8
                // directly and avoid a full-size float buffer plus conversion.
                const bool hasCompositionEffects =
                    snap.composition->effectCount() > 0;
                if (snap.highPrecisionBeautyOutput) {
                    auto beautyBuffer = renderer->readbackToImageF32();
                    if (beautyBuffer.isEmpty()) {
                        failureReason = QStringLiteral(
                            "Float render target readback failed for the 10-bit video job");
                        return false;
                    }
                    if (snap.job.regionMode != ArtifactRenderJob::RegionMode::Full) {
                        const QRect fullRect(0, 0, beautyBuffer.width(),
                                             beautyBuffer.height());
                        const QRect crop = QRect(snap.job.cropX, snap.job.cropY,
                                                 snap.job.cropW, snap.job.cropH)
                                               .intersected(fullRect);
                        if (!crop.isEmpty()) {
                            beautyBuffer = beautyBuffer.crop(
                                crop.x(), crop.y(), crop.width(), crop.height());
                        }
                    }
                    if (hasCompositionEffects) {
                        applyCompositionFinalEffectsToBuffer(
                            snap.composition.get(), beautyBuffer);
                    }
                    output.beautyFloat = std::move(beautyBuffer);
                } else if (!hasCompositionEffects) {
                    output.beauty = renderer->readbackToImage();
                    if (snap.job.regionMode != ArtifactRenderJob::RegionMode::Full) {
                        const QRect fullRect(0, 0, output.beauty.width(),
                                             output.beauty.height());
                        const QRect crop = QRect(snap.job.cropX, snap.job.cropY,
                                                 snap.job.cropW, snap.job.cropH)
                                               .intersected(fullRect);
                        if (!crop.isEmpty()) {
                            output.beauty = output.beauty.copy(crop);
                        }
                    }
                } else {
                    auto beautyBuffer = renderer->readbackToImageF32();
                    if (!beautyBuffer.isEmpty()) {
                        if (snap.job.regionMode != ArtifactRenderJob::RegionMode::Full) {
                            const QRect fullRect(0, 0, beautyBuffer.width(),
                                                 beautyBuffer.height());
                            const QRect crop = QRect(snap.job.cropX, snap.job.cropY,
                                                     snap.job.cropW, snap.job.cropH)
                                                   .intersected(fullRect);
                            if (!crop.isEmpty()) {
                                beautyBuffer = beautyBuffer.crop(
                                    crop.x(), crop.y(), crop.width(), crop.height());
                            }
                        }
                        applyCompositionFinalEffectsToBuffer(
                            snap.composition.get(), beautyBuffer);
                        output.beauty = beautyBuffer.toQImage();
                    } else {
                        output.beauty = renderer->readbackToImage();
                        if (snap.job.regionMode != ArtifactRenderJob::RegionMode::Full) {
                            const QRect crop = QRect(snap.job.cropX, snap.job.cropY,
                                                     snap.job.cropW, snap.job.cropH)
                                                   .intersected(output.beauty.rect());
                            if (!crop.isEmpty()) {
                                output.beauty = output.beauty.copy(crop);
                            }
                        }
                        applyCompositionFinalEffectsToImage(
                            snap.composition.get(), output.beauty);
                    }
                }
            }
        } else {
            if (snap.job.multiChannelExportEnabled || snap.job.deepExportEnabled) {
                failureReason = QStringLiteral("Multi-channel output requires the GPU render backend");
                return false;
            }
            if (snap.highPrecisionBeautyOutput) {
                failureReason = QStringLiteral(
                    "HEVC Main10 float output requires the GPU render backend");
                return false;
            }
            output.beauty = renderSingleFrameComposition(
                snap.job, snap.composition, snap.frameNumber,
                snap.useRigid2DBake);
        }

        if (!output.isValid(snap.job.multiChannelExportEnabled, snap.job.deepExportEnabled)) {
            failureReason = (snap.job.multiChannelExportEnabled || snap.job.deepExportEnabled)
                ? QStringLiteral("Rendered multi-channel or deep frame is empty")
                : QStringLiteral("Rendered frame is null");
            return false;
        }

        return true;
    }

    void ArtifactRenderQueueService::Impl::processFramesForJob(
        ArtifactRenderQueueService* service,
        int jobIndex,
        const ArtifactRenderJob& job,
        const ArtifactCompositionPtr& compositionForRender,
        bool useGpuBackend,
        bool isVideo,
        bool highPrecisionBeautyOutput,
        bool isHtmlPlayer,
        const QString& videoRenderPath,
        const QDir& outDir,
        const QFileInfo& outInfo,
        IVideoEncodeBackend* videoBackend,
        QHash<QString, LayerSurfaceCacheEntry>& gpuSurfaceCache,
        GPUTextureCacheManager* gpuTextureCacheManager,
        QStringList& htmlFrameFiles,
        int startF,
        int endF,
        int totalFrames,
        const QString& ext,
        std::atomic<bool>& success,
        QString& failureReason) {
        const bool usesSmokeSimulation = compositionForRender &&
            std::any_of(compositionForRender->allLayerRef().begin(),
                        compositionForRender->allLayerRef().end(),
                        [](const auto& layer) {
                            return layer && layer->hasFluidSmokeComponent();
                        });
        const bool usesRigidBodySimulation = compositionForRender &&
            compositionForRender->usesRigidBodySimulation();
        const bool useRigid2DBake = compositionForRender &&
            endF > startF && usesRigidBodySimulation &&
            !usesSmokeSimulation &&
            compositionForRender->hasCompleteRigidBody2DBake(
                startF, static_cast<int64_t>(endF) - 1);
        const bool usesComponentSimulation = compositionForRender &&
            (compositionForRender->usesLayerComponentSimulation() ||
             usesSmokeSimulation || usesRigidBodySimulation);
        if (usesComponentSimulation) {
            // The queue clone owns an isolated deterministic simulation
            // session. Warm it from the composition start so sub-range renders
            // reproduce the same state as a full-range render.
            const int64_t warmupStart =
                compositionForRender->frameRange().start();
            const int64_t warmupTarget = static_cast<int64_t>(startF) - 1;
            int64_t replayFrame = warmupStart;
            bool seededFromBake = false;
            bool seededAtRenderStart = false;
            // The persisted component bake does not contain PhysicsSystem's
            // rigid-world snapshots. A component-only checkpoint therefore
            // cannot seed rigid simulation; replay from the composition start
            // so sub-range renders match a full-range render.
            if (usesSmokeSimulation) {
                // Smoke solver buffers are not part of the persisted component
                // bake. Start from a known empty state and replay sequentially
                // so a frame-range job does not depend on an old viewport or
                // queue session's in-memory solver state.
                for (const auto& layer : compositionForRender->allLayerRef()) {
                    if (layer && layer->hasFluidSmokeComponent()) {
                        layer->resetFluidSmokeSimulation();
                    }
                }
                compositionForRender->resetLayerComponentSimulation();
            } else if (useRigid2DBake) {
                // Every requested frame has a persisted body snapshot. The
                // renderer reapplies each exact frame pose after timeline
                // evaluation, so no partial solver-state continuation occurs.
                seededAtRenderStart = true;
            } else if (warmupTarget >= warmupStart &&
                       !usesRigidBodySimulation) {
                const auto checkpoint = compositionForRender
                    ->layerComponentSimulationSnapshotAtOrBefore(warmupTarget);
                if (checkpoint && *checkpoint >= warmupStart) {
                    if (compositionForRender->framePosition().framePosition() !=
                        *checkpoint) {
                        compositionForRender->goToFrame(*checkpoint);
                        compositionForRender->evaluateLayerComponentSimulation(
                            ArtifactCore::FramePosition(*checkpoint), false);
                    }
                    replayFrame = *checkpoint + 1;
                    seededFromBake = true;
                }
            }
            if (!usesRigidBodySimulation && !seededFromBake &&
                compositionForRender->hasLayerComponentSimulationSnapshot(
                    startF)) {
                if (compositionForRender->framePosition().framePosition() !=
                    startF) {
                    compositionForRender->goToFrame(startF);
                    compositionForRender->evaluateLayerComponentSimulation(
                        ArtifactCore::FramePosition(startF), false);
                }
                seededAtRenderStart = true;
            }
            if (!seededFromBake && !seededAtRenderStart) {
                compositionForRender->resetLayerComponentSimulation();
                replayFrame = warmupStart;
            }
            if (!seededAtRenderStart) {
                for (int64_t frame = replayFrame; frame < startF; ++frame) {
                    compositionForRender->goToFrame(frame);
                    compositionForRender->evaluateLayerComponentSimulation(
                        ArtifactCore::FramePosition(frame), false);
                }
            }
        }
        // XPU P0: clone parity check (opt-in, cold path, output-invariant).
        if (xpuCloneCheckEnabled() && compositionForRender && !compositionForRender->usesLayerComponentSimulation()) {
            QString cloneReason;
            const bool cloneOk = verifyCloneParityForJob(
                job, compositionForRender, startF, &cloneReason);
            qInfo() << "[RenderQueue] XPU clone check"
                     << "job=" << jobIndex
                     << "frame=" << startF
                     << "ok=" << cloneOk
                     << "reason=" << cloneReason;
        }

        // XPU P5: job wall-time and per-backend frame counters (cold path only).
        QElapsedTimer xpuWallTimer;
        xpuWallTimer.start();
        std::atomic<int> xpuCpuFrames{0};
        std::atomic<int> xpuGpuFrames{0};
        std::atomic<int> xpuCpuFallbackFrames{0};
        std::atomic<int> xpuGpuFallbackFrames{0};
        std::atomic<int> xpuPrimaryGpuFrames{0};
        std::atomic<qint64> xpuPrimaryGpuTimeNs{0};
        std::atomic<qint64> xpuCpuTimeNs{0};
        std::atomic<qint64> xpuGpuTimeNs{0};

        // CPU MFR workers and multi-GPU workers each receive an independent
        // composition snapshot. The legacy single-GPU path remains serialized.
        bool useMfr = !useGpuBackend && !usesComponentSimulation &&
            totalFrames > 1;
        int numWorkers = useMfr
            ? std::max(1, std::min(maxInFlightFrames_, totalFrames))
            : 1;
        std::vector<ArtifactCompositionPtr> workerCompositions;
        if (useMfr) {
            workerCompositions.reserve(static_cast<size_t>(numWorkers));
            for (int workerIndex = 0; workerIndex < numWorkers; ++workerIndex) {
                auto snapshot = cloneCompositionSnapshot(compositionForRender);
                if (!snapshot) {
                    workerCompositions.clear();
                    useMfr = false;
                    numWorkers = 1;
                    break;
                }
                workerCompositions.push_back(std::move(snapshot));
            }
        }

        GpuMatteResourcePool gpuMatteResourcePool(gpuRenderer_.get());
        FrameRenderSnapshot baseSnap;
        baseSnap.jobIndex = jobIndex;
        baseSnap.composition = compositionForRender;
        baseSnap.compositionId = job.compositionId.toString();
        baseSnap.job = job;
        baseSnap.useRigid2DBake = useRigid2DBake;
        baseSnap.highPrecisionBeautyOutput = highPrecisionBeautyOutput;
        if (const auto appSettings =
                ArtifactCore::ArtifactAppSettings::instance()) {
            baseSnap.timelineMotionBlur.enabled =
                appSettings->timelineMotionBlurActive();
            baseSnap.timelineMotionBlur.shutterAngle = static_cast<float>(
                appSettings->timelineMotionBlurShutterAngle());
            baseSnap.timelineMotionBlur.shutterPhase = static_cast<float>(
                appSettings->timelineMotionBlurShutterPhase() / 360.0);
            baseSnap.timelineMotionBlur.sampleCount = static_cast<unsigned>(
                appSettings->timelineMotionBlurSampleCount());
            baseSnap.timelineMotionBlur.shutterShape =
                static_cast<MotionBlurShutterShape>(
                    appSettings->timelineMotionBlurShutterShape());
            baseSnap.timelineMotionBlur.trapezoidPlateau = static_cast<float>(
                appSettings->timelineMotionBlurTrapezoidPlateau());
        }
        baseSnap.useGpuBackend = useGpuBackend;
        baseSnap.isVideo = isVideo;
        baseSnap.isHtmlPlayer = isHtmlPlayer;
        baseSnap.outputPath = videoRenderPath;
        baseSnap.outputDir = outDir;
        baseSnap.outputInfo = outInfo;
        baseSnap.videoBackend = videoBackend;
        baseSnap.gpuSurfaceCache = &gpuSurfaceCache;
        baseSnap.gpuTextureCacheManager = gpuTextureCacheManager;
        baseSnap.gpuRevealPipeline = useGpuBackend ? &gpuRevealPipeline_ : nullptr;
        baseSnap.gpuMotionBlurPass = useGpuBackend ? &gpuMotionBlurPass_ : nullptr;
        baseSnap.gpuMatteResourcePool = useGpuBackend
            ? &gpuMatteResourcePool : nullptr;
        baseSnap.htmlFrameFiles = &htmlFrameFiles;

        const bool revealGpuOnly = std::any_of(
            compositionForRender->allLayerRef().begin(),
            compositionForRender->allLayerRef().end(),
            [](const auto& layer) { return layer && layer->revealEnabled(); });
        const bool xpuMixedRequestedForJob = xpuMixedRequested();
        const bool xpuMixedEligibleForJob = xpuMixedRequestedForJob &&
            useGpuBackend && !revealGpuOnly && !usesComponentSimulation &&
            tileRenderMode_ != TileRenderMode::Tiled &&
            !isHtmlPlayer && !job.multiChannelExportEnabled &&
            !job.deepExportEnabled && !highPrecisionBeautyOutput;
#if defined(ARTIFACT_RENDER_QUEUE_ENABLE_TEST_HOOKS)
        int xpuInjectedGpuFailureFrame = -1;
        if (xpuMixedEligibleForJob) {
            bool validFrame = false;
            const int requestedFrame =
                qgetenv("ARTIFACT_XPU_TEST_FAIL_GPU_FRAME")
                    .toInt(&validFrame);
            if (validFrame && requestedFrame >= startF &&
                requestedFrame < endF) {
                xpuInjectedGpuFailureFrame = requestedFrame;
                qWarning() << "[RenderQueue] XPU test failure injection enabled"
                           << "lane=gpu" << "frame="
                           << xpuInjectedGpuFailureFrame;
            }
        }
#endif
        if (xpuMixedRequestedForJob) {
            QStringList xpuMixedUnavailableReasons;
            if (!useGpuBackend) {
                xpuMixedUnavailableReasons.push_back(
                    QStringLiteral("cpu-render-backend-selected"));
            }
            if (revealGpuOnly) {
                xpuMixedUnavailableReasons.push_back(
                    QStringLiteral("gpu-only-reveal-layer"));
            }
            if (usesComponentSimulation) {
                xpuMixedUnavailableReasons.push_back(
                    QStringLiteral("component-simulation"));
            }
            if (tileRenderMode_ == TileRenderMode::Tiled) {
                xpuMixedUnavailableReasons.push_back(
                    QStringLiteral("tiled-render"));
            }
            if (isHtmlPlayer) {
                xpuMixedUnavailableReasons.push_back(
                    QStringLiteral("html-output"));
            }
            if (job.multiChannelExportEnabled) {
                xpuMixedUnavailableReasons.push_back(
                    QStringLiteral("multi-channel-export"));
            }
            if (job.deepExportEnabled) {
                xpuMixedUnavailableReasons.push_back(
                    QStringLiteral("deep-export"));
            }
            if (!xpuMixedUnavailableReasons.isEmpty()) {
                qWarning() << "[RenderQueue] XPU mixed dispatch unavailable for job"
                           << "job=" << jobIndex
                           << "reasons="
                           << xpuMixedUnavailableReasons.join(
                                  QLatin1Char(','));
            }
        }

        // One job-scoped plan drives GPU selection, CPU/GPU capacity, logs,
        // and final summary so reported capabilities match dispatch.
        auto xpuPlan = buildXpuPlan();
        if (xpuIgpuRole() == QLatin1String("assist")) {
            qWarning() << "[RenderQueue] XPU iGPU assist requested, but no GPU "
                          "assist operation is connected; the integrated GPU "
                          "will remain idle. Use igpu=full for frame rendering.";
        }
        const bool xpuSequenceWriterCanRunAsync =
            xpuAsyncSequenceEnabled() && !isVideo && !isHtmlPlayer &&
            ext != QStringLiteral("svg") &&
            !job.multiChannelExportEnabled && !job.deepExportEnabled;
        int xpuHardwareThreadCount = 0;
        int xpuTbbConcurrency = 0;
        int xpuHostThreadLimit = -1;
        int xpuReservedServiceThreads = 0;
        int xpuReservedEncoderThreads = 0;
        int xpuReservedWriterThreads = 0;
        int xpuWorkerFrameLimit = maxInFlightFrames_;
        const size_t xpuFrameWidth = static_cast<size_t>(
            std::max(1, gpuRendererWidth_));
        const size_t xpuFrameHeight = static_cast<size_t>(
            std::max(1, gpuRendererHeight_));
        const size_t xpuMaxSize = std::numeric_limits<size_t>::max();
        const size_t xpuFramePixels = xpuFrameWidth >
                xpuMaxSize / xpuFrameHeight
            ? xpuMaxSize
            : xpuFrameWidth * xpuFrameHeight;
        const size_t xpuFrameWorkingBytes = xpuFramePixels > xpuMaxSize / 16
            ? xpuMaxSize
            : xpuFramePixels * 16;
        if (xpuMixedEligibleForJob) {
            // Respect the processor set available to this process (affinity,
            // container/job limits where the OS exposes them), not just the
            // machine-wide hardware thread count.
            xpuHardwareThreadCount = std::max(
                1, QThread::idealThreadCount());
            // Initialize the single Core.Parallel arena from the effective
            // processor set before XPU CPU lanes enter it. The first
            // initialization wins; later jobs reuse the same arena.
            xpuTbbConcurrency = ArtifactCore::Parallel::InitializeSharedArena(
                xpuHardwareThreadCount);
            // CPU render lanes and asynchronous sequence writers share the
            // host. Reserve the writer slots before choosing the frame-lane
            // limit; on small hosts, keep writes synchronous instead of
            // oversubscribing the CPU with a separate async thread.
            if (xpuSequenceWriterCanRunAsync) {
                xpuReservedWriterThreads = xpuHardwareThreadCount >= 12 ? 2
                    : xpuHardwareThreadCount >= 6 ? 1 : 0;
                if (xpuReservedWriterThreads == 0) {
                    qInfo() << "[RenderQueue] XPU async sequence disabled by "
                               "shared CPU budget"
                            << "hardwareThreads=" << xpuHardwareThreadCount;
                }
            }
            if (isVideo) {
                xpuReservedEncoderThreads =
                    xpuEncoderThreadsForMixedBudget(xpuHardwareThreadCount);
            }
            xpuReservedServiceThreads = std::min(
                2, std::max(0, xpuHardwareThreadCount - 1 -
                                   xpuReservedWriterThreads -
                                   xpuReservedEncoderThreads));
            xpuHostThreadLimit = std::max(
                1, xpuHardwareThreadCount - xpuReservedServiceThreads -
                       xpuReservedWriterThreads -
                       xpuReservedEncoderThreads);
            xpuHostThreadLimit = std::min(
                xpuHostThreadLimit, std::max(1, xpuTbbConcurrency));
            const int automaticLimit = std::clamp(
                xpuHostThreadLimit,
                1, 64);
            const int requestedLimit = std::min(
                hasExplicitMaxInFlightFrames()
                    ? maxInFlightFrames_ : automaticLimit,
                xpuHostThreadLimit);

            // Reserve a conservative 16 bytes per pixel per active frame for
            // ImageF32x4 working data. The output-buffer budget also bounds
            // the number of active XPU frame workers, not just queued outputs.
            const size_t memoryLimit64 = std::max<size_t>(
                1, maxOutputBufferMemoryBytes_ /
                       std::max<size_t>(1, xpuFrameWorkingBytes));
            const int memoryLimit = static_cast<int>(
                std::min<size_t>(64, memoryLimit64));
            xpuWorkerFrameLimit = std::clamp(
                std::min(requestedLimit, memoryLimit), 1, 64);

            for (auto& node : xpuPlan) {
                if (node.kind == XpuNodeDesc::Kind::CpuGroup) {
                    node.maxInFlight = xpuWorkerFrameLimit;
                    break;
                }
            }
        }
        std::vector<std::unique_ptr<GpuFinalWorker>> multiGpuWorkers;
        bool useMultiGpu = false;
        const bool primaryRendererIsPlannedFullGpu =
            xpuPlanHasSelectedFullGpu(xpuPlan);
        const bool mainRendererUsesD3D12 =
            useGpuBackend && gpuRenderer_ && gpuRenderer_->device() &&
            gpuRenderer_->device()->GetDeviceInfo().Type ==
                Diligent::RENDER_DEVICE_TYPE_D3D12;
        const bool mainRendererUsesVulkan =
            useGpuBackend && gpuRenderer_ && gpuRenderer_->device() &&
            gpuRenderer_->device()->GetDeviceInfo().Type ==
                Diligent::RENDER_DEVICE_TYPE_VULKAN;
        const bool useCrossBackendD3D12Workers =
            xpuMixedEligibleForJob && mainRendererUsesVulkan;
        if ((mainRendererUsesD3D12 || useCrossBackendD3D12Workers) &&
            !usesComponentSimulation && totalFrames > 1) {
            const auto adapterIds =
                resolveFrameParallelD3D12AdapterIds(
                    xpuPlan,
                    xpuMixedEligibleForJob ? xpuFrameWorkingBytes : 0);
            const bool needsDedicatedGpuWorkers = useCrossBackendD3D12Workers
                ? !adapterIds.empty() && xpuWorkerFrameLimit > 2
                : adapterIds.size() >= 2 ||
                    (!primaryRendererIsPlannedFullGpu && !adapterIds.empty());
            if (needsDedicatedGpuWorkers) {
                const int reservedFrameLanes = useCrossBackendD3D12Workers
                    ? 2 // active Vulkan renderer + at least one CPU lane
                    : (xpuMixedEligibleForJob ? 1 : 0);
                const int gpuWorkerLimit = std::max(
                    0, xpuWorkerFrameLimit - reservedFrameLanes);
                const int remainingFrames = std::max(
                    0, totalFrames - (useCrossBackendD3D12Workers ? 2 : 0));
                const int requestedWorkers = std::min(
                    {static_cast<int>(adapterIds.size()), remainingFrames,
                     gpuWorkerLimit});
                multiGpuWorkers.reserve(static_cast<size_t>(requestedWorkers));
                for (int workerIndex = 0;
                     workerIndex < requestedWorkers; ++workerIndex) {
                    auto worker = std::make_unique<GpuFinalWorker>();
                    worker->composition =
                        cloneCompositionSnapshot(compositionForRender);
                    if (!worker->composition) {
                        qWarning() << "[RenderQueue] XPU GPU worker snapshot failed; skipping adapter"
                                   << adapterIds[static_cast<size_t>(workerIndex)];
                        continue;
                    }
                    if (xpuMixedEligibleForJob) {
                        worker->cpuFallbackComposition =
                            cloneCompositionSnapshot(compositionForRender);
                        if (!worker->cpuFallbackComposition) {
                            qWarning() << "[RenderQueue] XPU GPU worker CPU fallback snapshot unavailable"
                                       << "adapterId="
                                       << adapterIds[static_cast<size_t>(workerIndex)];
                        }
                    }
                    QString workerError;
                    const int adapterId =
                        adapterIds[static_cast<size_t>(workerIndex)];
                    if (!ensureWorkerRendererInitialized(
                            *worker, gpuRendererWidth_, gpuRendererHeight_,
                            adapterId, highPrecisionBeautyOutput,
                            &workerError)) {
                        qWarning() << "[RenderQueue] GPU worker init failed; skipping adapter"
                                   << "worker=" << workerIndex
                                   << "adapterId=" << adapterId
                                   << "reason=" << workerError;
                        continue;
                    }
                    multiGpuWorkers.push_back(std::move(worker));
                }
                const size_t minimumWorkerCount =
                    !useCrossBackendD3D12Workers &&
                        adapterIds.size() >= 2 && !xpuMixedEligibleForJob
                        ? 2 : 1;
                if (multiGpuWorkers.size() >= minimumWorkerCount) {
                    useMultiGpu = true;
                    numWorkers = static_cast<int>(multiGpuWorkers.size());
                    qInfo() << "[RenderQueue] XPU GPU full workers active"
                             << "workers=" << numWorkers
                             << "frameWorkerLimit=" << xpuWorkerFrameLimit
                             << "includeIntegrated="
                             << shouldIncludeIntegratedGpuWorkers();
                } else {
                    multiGpuWorkers.clear();
                }
            }
        }

        // P2: XPU mixed dispatch. CPU workers render frames through the
        // software path with isolated snapshots (same contract as MFR:
        // isolated + !useGpuBackend runs lock-free in renderSingleFrame);
        // GPU workers keep the existing GPU path. Opt-in only
        // (ARTIFACT_XPU=mixed=on); this also allows a single active GPU
        // (including Vulkan) to overlap with CPU frame workers. D3D12
        // multi-GPU workers remain the GPU lane when available.
        // compositionFrameStateMutex_ is retained (MFR Phase 0 pending).
        std::vector<ArtifactCompositionPtr> xpuMixedCpuCompositions;
        ArtifactCompositionPtr xpuPrimaryGpuCpuFallbackComposition;
        bool useXpuMixed = false;
        // D3D12 multi-adapter jobs dispatch every GPU through a dedicated
        // worker. A Vulkan-primary XPU job keeps the existing Vulkan renderer
        // as lane zero and can add independent D3D12 worker lanes after it.
        const bool xpuPrimaryGpuFrameLane = useGpuBackend &&
            primaryRendererIsPlannedFullGpu &&
            (!useMultiGpu || mainRendererUsesVulkan);
        const int xpuGpuWorkerCount =
            static_cast<int>(multiGpuWorkers.size()) +
            (xpuPrimaryGpuFrameLane ? 1 : 0);
        const bool xpuCpuOnlyFallback = useGpuBackend &&
            !primaryRendererIsPlannedFullGpu && !useMultiGpu;
        if (xpuMixedEligibleForJob &&
            (xpuGpuWorkerCount > 0 || xpuCpuOnlyFallback) &&
            totalFrames > xpuGpuWorkerCount &&
            xpuWorkerFrameLimit > xpuGpuWorkerCount) {
            const int mixedCpuWorkers = std::min(
                xpuWorkerFrameLimit - xpuGpuWorkerCount,
                totalFrames - xpuGpuWorkerCount);
            xpuMixedCpuCompositions.reserve(
                static_cast<size_t>(mixedCpuWorkers));
            for (int cpuIndex = 0; cpuIndex < mixedCpuWorkers; ++cpuIndex) {
                auto snapshot = cloneCompositionSnapshot(compositionForRender);
                if (!snapshot) {
                    qWarning() << "[RenderQueue] XPU CPU worker snapshot failed;"
                                  " retaining available CPU workers"
                               << "requested=" << mixedCpuWorkers
                               << "available=" << xpuMixedCpuCompositions.size();
                    break;
                }
                xpuMixedCpuCompositions.push_back(std::move(snapshot));
            }
            if (!xpuMixedCpuCompositions.empty()) {
                useXpuMixed = true;
                numWorkers = xpuGpuWorkerCount +
                    static_cast<int>(xpuMixedCpuCompositions.size());
                qInfo() << "[RenderQueue] XPU mixed active"
                         << "gpuWorkers=" << xpuGpuWorkerCount
                         << "cpuWorkers=" << xpuMixedCpuCompositions.size()
                         << "totalWorkers=" << numWorkers
                         << "frameWorkerLimit=" << xpuWorkerFrameLimit
                         << "cpuScheduler=sharedTbbArena"
                         << "tbbConcurrency=" << xpuTbbConcurrency;
            } else {
                xpuMixedCpuCompositions.clear();
            }
        }
        if (!useXpuMixed && useCrossBackendD3D12Workers && useMultiGpu) {
            // If snapshot allocation prevents CPU participation, retain all
            // D3D12 lanes together with the existing Vulkan primary lane.
            numWorkers = xpuGpuWorkerCount;
        }
        for (auto& node : xpuPlan) {
            if (node.kind == XpuNodeDesc::Kind::GpuFull) {
                const bool activeWorker = std::any_of(
                    multiGpuWorkers.begin(), multiGpuWorkers.end(),
                    [&node](const auto& worker) {
                        return worker && worker->adapterId == node.adapterId &&
                            node.backend.compare(
                                QStringLiteral("d3d12"),
                                Qt::CaseInsensitive) == 0;
                    });
                const bool activePrimary = xpuPrimaryGpuFrameLane &&
                    node.selected;
                node.maxInFlight = activeWorker || activePrimary ? 1 : 0;
            } else if (node.kind == XpuNodeDesc::Kind::GpuAssist) {
                // The current assist branch only dispatches CPU work; do not
                // report an active GPU slot before device offload exists.
                node.maxInFlight = 0;
            } else if (node.kind == XpuNodeDesc::Kind::CpuGroup) {
                node.maxInFlight = useXpuMixed
                    ? static_cast<int>(xpuMixedCpuCompositions.size())
                    : (!useGpuBackend ? numWorkers : 0);
            }
        }
        if (xpuMixedRequestedForJob || useMultiGpu) {
            qInfo() << "[RenderQueue] XPU active plan"
                     << xpuPlanDebugState(xpuPlan);
        }
        if (xpuMixedEligibleForJob && xpuPrimaryGpuFrameLane) {
            xpuPrimaryGpuCpuFallbackComposition =
                cloneCompositionSnapshot(compositionForRender);
            if (!xpuPrimaryGpuCpuFallbackComposition) {
                qWarning() << "[RenderQueue] XPU primary GPU CPU fallback snapshot unavailable";
            }
        }

        std::atomic<int> framesRendered{0};
        std::mutex outputBufferMutex;
        std::condition_variable outputBufferCv;
        std::condition_variable bufferSpaceCv;
        std::vector<std::pair<int, FrameRenderOutput>> outputBuffer;
        outputBuffer.reserve(static_cast<size_t>(
            std::max(1, maxOutputBufferFrames_ + numWorkers)));
        std::atomic<size_t> outputBufferMemory{0};
        std::atomic<int> nextFrameToRender{startF};
        std::atomic<bool> anyWorkerFailed{false};
        // 消費者ループが早期終了（エンコード失敗・キャンセル等）した際に、
        // 出力バッファ満杯で待機しているプロデューサを解放するためのフラグ。
        std::atomic<bool> producerCancel{false};
        QStringList workerFailureReasons;
        const auto selectedPrimaryGpuNode = std::find_if(
            xpuPlan.begin(), xpuPlan.end(), [](const auto& node) {
                return node.selected &&
                    node.kind == XpuNodeDesc::Kind::GpuFull;
            });

        // Shared: render a single frame, return true on success.
        // Does NOT set anyWorkerFailed — caller (renderFrame) owns retry/failure logic.
        auto renderOneFrame = [&](int f,
                                   const ArtifactCompositionPtr& workerComposition,
                                   bool compositionIsIsolated,
                                   GpuFinalWorker* gpuWorker = nullptr,
                                   bool forceCpuPath = false,
                                   const ArtifactCompositionPtr& cpuFallbackComposition = {}) -> bool {
            if (shutdownRequested_.load(std::memory_order_acquire) ||
                producerCancel.load(std::memory_order_acquire))
                return false;

            {
                std::unique_lock<std::mutex> lock(outputBufferMutex);
                // The consumer's next frame must be allowed through even if
                // later frames filled the buffer first. This permits at most
                // one additional completed output (that frame), while keeping
                // all other producers under the configured item/byte limits.
                while (!shutdownRequested_.load(std::memory_order_acquire) &&
                       !producerCancel.load(std::memory_order_acquire) &&
                       f != nextFrameToRender.load(
                                std::memory_order_acquire) &&
                       (static_cast<int>(outputBuffer.size()) >= maxOutputBufferFrames_ ||
                        outputBufferMemory.load(std::memory_order_relaxed) >=
                            maxOutputBufferMemoryBytes_)) {
                    bufferSpaceCv.wait_for(lock, std::chrono::milliseconds(50));
                }
            }
            if (shutdownRequested_.load(std::memory_order_acquire) ||
                producerCancel.load(std::memory_order_acquire))
                return false;

            FrameRenderSnapshot snap = baseSnap;
            snap.frameNumber = f;
            snap.composition = workerComposition;
            snap.compositionIsIsolated = compositionIsIsolated;
            if (forceCpuPath) {
                // XPU mixed CPU worker: software path with isolated state.
                // Multi-channel/deep export is gated off before dispatch.
                snap.useGpuBackend = false;
            }
            FrameRenderOutput frameOutput;
            QString frameError;
            bool usedCpuFallback = false;
            bool usedGpuFallback = false;
            qint64 cpuFallbackElapsedNs = 0;
            qint64 gpuFallbackElapsedNs = 0;
            bool ok = false;
            QElapsedTimer xpuFrameTimer;
            xpuFrameTimer.start();
            qCDebug(renderQueueFrameLog)
                << "[EncodeSession][Frame] render begin"
                << "job=" << jobIndex
                << "frame=" << f
                << "renderBackend="
                << (gpuWorker ? "gpu-multi" :
                    (forceCpuPath ? "xpu-cpu" :
                     (useGpuBackend ? "gpu" : "cpu")));
            if (gpuWorker) {
                qCDebug(renderQueueFrameLog)
                    << "[EncodeSession][Frame] GPU worker adapter"
                    << "job=" << jobIndex
                    << "frame=" << f
                    << "adapterId=" << gpuWorker->adapterId;
            }
#if defined(ARTIFACT_RENDER_QUEUE_ENABLE_TEST_HOOKS)
            const bool injectGpuFailure =
                xpuMixedEligibleForJob && !forceCpuPath &&
                xpuInjectedGpuFailureFrame == f &&
                (gpuWorker || useGpuBackend);
            if (injectGpuFailure) {
                frameError = QStringLiteral(
                    "Injected XPU GPU worker failure for contract test");
                qWarning() << "[RenderQueue] XPU test failure injection fired"
                           << "lane=gpu" << "frame=" << f;
            } else
#endif
            try {
                // Keep the job-local surface cache alive across frames. Its
                // signatures already include animated effect, crop, sequence,
                // video, shape, and other frame-dependent identities; entries
                // with changed content are replaced under the serialized GPU
                // render boundary. This retains QHash and image-buffer capacity
                // while preserving the existing signature validation.
                ok = gpuWorker
                    ? renderSingleFrameOnWorker(
                          *gpuWorker, snap, f, frameOutput, frameError)
                    : renderSingleFrame(snap, frameOutput, frameError);
            } catch (const std::exception& e) {
                frameError = QString::fromUtf8(e.what());
            } catch (...) {
                frameError = QStringLiteral("Unknown exception during frame render");
            }
            if (!ok && !forceCpuPath && xpuMixedEligibleForJob &&
                !shutdownRequested_.load(std::memory_order_acquire) &&
                !producerCancel.load(std::memory_order_acquire) &&
                cpuFallbackComposition) {
                const QString gpuFailure = frameError;
                FrameRenderSnapshot cpuSnap = snap;
                cpuSnap.composition = cpuFallbackComposition;
                cpuSnap.compositionIsIsolated = true;
                cpuSnap.useGpuBackend = false;
                cpuSnap.gpuSurfaceCache = nullptr;
                cpuSnap.gpuTextureCacheManager = nullptr;
                cpuSnap.gpuMatteResourcePool = nullptr;
                cpuSnap.gpuRevealPipeline = nullptr;
                FrameRenderOutput cpuOutput;
                QString cpuError;
                QElapsedTimer cpuFallbackTimer;
                cpuFallbackTimer.start();
                try {
                    ok = renderSingleFrame(cpuSnap, cpuOutput, cpuError);
                } catch (const std::exception& e) {
                    cpuError = QString::fromUtf8(e.what());
                } catch (...) {
                    cpuError = QStringLiteral(
                        "Unknown exception during CPU fallback");
                }
                if (ok) {
                    frameOutput = std::move(cpuOutput);
                    usedCpuFallback = true;
                    cpuFallbackElapsedNs = cpuFallbackTimer.nsecsElapsed();
                    frameError.clear();
                    qCWarning(renderQueueFrameLog)
                        << "[EncodeSession][Frame] GPU render used CPU fallback"
                        << "job=" << jobIndex
                        << "frame=" << f
                        << "adapterId=" << (gpuWorker ? gpuWorker->adapterId : -1)
                        << "gpuReason=" << gpuFailure;
                } else {
                    frameError = QStringLiteral(
                        "GPU render failed (%1); CPU fallback failed (%2)")
                        .arg(gpuFailure, cpuError);
                }
            }
            const bool primaryGpuIsDifferentAdapter = gpuWorker &&
                selectedPrimaryGpuNode != xpuPlan.end() &&
                (selectedPrimaryGpuNode->adapterId != gpuWorker->adapterId ||
                 selectedPrimaryGpuNode->backend.compare(
                     gpuWorker->backend, Qt::CaseInsensitive) != 0);
            if (!ok && gpuWorker && xpuMixedEligibleForJob &&
                useGpuBackend && primaryRendererIsPlannedFullGpu &&
                primaryGpuIsDifferentAdapter &&
                !shutdownRequested_.load(std::memory_order_acquire) &&
                !producerCancel.load(std::memory_order_acquire)) {
                const QString workerFailure = frameError;
                FrameRenderSnapshot primaryGpuSnap = snap;
                primaryGpuSnap.composition = workerComposition;
                primaryGpuSnap.compositionIsIsolated = true;
                primaryGpuSnap.useGpuBackend = true;
                FrameRenderOutput primaryGpuOutput;
                QString primaryGpuError;
                QElapsedTimer primaryGpuFallbackTimer;
                primaryGpuFallbackTimer.start();
                try {
                    // The primary renderer owns a separate device/context and
                    // renderSingleFrame serializes access to that shared lane.
                    ok = renderSingleFrame(primaryGpuSnap, primaryGpuOutput,
                                           primaryGpuError);
                } catch (const std::exception& e) {
                    primaryGpuError = QString::fromUtf8(e.what());
                } catch (...) {
                    primaryGpuError = QStringLiteral(
                        "Unknown exception during primary GPU fallback");
                }
                if (ok) {
                    frameOutput = std::move(primaryGpuOutput);
                    usedGpuFallback = true;
                    gpuFallbackElapsedNs =
                        primaryGpuFallbackTimer.nsecsElapsed();
                    frameError.clear();
                    qCWarning(renderQueueFrameLog)
                        << "[EncodeSession][Frame] GPU worker used primary GPU fallback"
                        << "job=" << jobIndex
                        << "frame=" << f
                        << "workerBackend=" << gpuWorker->backend
                        << "workerAdapterId=" << gpuWorker->adapterId
                        << "workerReason=" << workerFailure;
                } else {
                    frameError = QStringLiteral(
                        "%1; primary GPU fallback failed (%2)")
                        .arg(workerFailure, primaryGpuError);
                }
            }
            if (!ok && forceCpuPath && xpuMixedEligibleForJob &&
                useGpuBackend && primaryRendererIsPlannedFullGpu &&
                !shutdownRequested_.load(std::memory_order_acquire) &&
                !producerCancel.load(std::memory_order_acquire)) {
                const QString cpuFailure = frameError;
                FrameRenderSnapshot gpuSnap = snap;
                gpuSnap.composition = workerComposition;
                gpuSnap.compositionIsIsolated = true;
                gpuSnap.useGpuBackend = true;
                FrameRenderOutput gpuOutput;
                QString gpuError;
                QElapsedTimer gpuFallbackTimer;
                gpuFallbackTimer.start();
                try {
                    // renderSingleFrame serializes access to the shared primary
                    // device/context while retaining this CPU lane's snapshot.
                    ok = renderSingleFrame(gpuSnap, gpuOutput, gpuError);
                } catch (const std::exception& e) {
                    gpuError = QString::fromUtf8(e.what());
                } catch (...) {
                    gpuError = QStringLiteral(
                        "Unknown exception during GPU fallback");
                }
                if (ok) {
                    frameOutput = std::move(gpuOutput);
                    usedGpuFallback = true;
                    gpuFallbackElapsedNs = gpuFallbackTimer.nsecsElapsed();
                    frameError.clear();
                    qCWarning(renderQueueFrameLog)
                        << "[EncodeSession][Frame] CPU render used GPU fallback"
                        << "job=" << jobIndex
                        << "frame=" << f
                        << "cpuReason=" << cpuFailure;
                } else {
                    frameError = QStringLiteral(
                        "CPU render failed (%1); GPU fallback failed (%2)")
                        .arg(cpuFailure, gpuError);
                }
            }
            qCDebug(renderQueueFrameLog)
                << "[EncodeSession][Frame] render end"
                << "job=" << jobIndex
                << "frame=" << f
                << "renderBackend=" << (usedCpuFallback
                    ? "xpu-cpu-fallback"
                    : (usedGpuFallback ? "xpu-gpu-fallback"
                    : (gpuWorker ? "gpu-multi"
                       : (forceCpuPath ? "xpu-cpu"
                          : (useGpuBackend ? "gpu" : "cpu")))))
                << "success=" << ok
                << "reason=" << frameError
                << "elapsedMs=" << xpuFrameTimer.elapsed();

            {
                std::lock_guard<std::mutex> lock(outputBufferMutex);
                if (ok) {
                    const qint64 elapsedNs = xpuFrameTimer.nsecsElapsed();
                    if ((forceCpuPath && !usedGpuFallback) ||
                        (!useGpuBackend && !gpuWorker) ||
                        usedCpuFallback) {
                        xpuCpuFrames.fetch_add(1, std::memory_order_relaxed);
                        xpuCpuTimeNs.fetch_add(
                            usedCpuFallback ? cpuFallbackElapsedNs : elapsedNs,
                            std::memory_order_relaxed);
                        if (usedCpuFallback) {
                            xpuCpuFallbackFrames.fetch_add(
                                1, std::memory_order_relaxed);
                        }
                    } else if (usedGpuFallback || gpuWorker || useGpuBackend) {
                        xpuGpuFrames.fetch_add(1, std::memory_order_relaxed);
                        xpuGpuTimeNs.fetch_add(
                            usedGpuFallback ? gpuFallbackElapsedNs : elapsedNs,
                            std::memory_order_relaxed);
                        if (usedGpuFallback) {
                            xpuGpuFallbackFrames.fetch_add(
                                1, std::memory_order_relaxed);
                        }
                        if (gpuWorker && !usedGpuFallback) {
                            gpuWorker->renderedFrames.fetch_add(
                                1, std::memory_order_relaxed);
                            gpuWorker->renderedTimeNs.fetch_add(
                                elapsedNs, std::memory_order_relaxed);
                        } else if (useGpuBackend) {
                            xpuPrimaryGpuFrames.fetch_add(
                                1, std::memory_order_relaxed);
                            xpuPrimaryGpuTimeNs.fetch_add(
                                usedGpuFallback
                                    ? gpuFallbackElapsedNs : elapsedNs,
                                std::memory_order_relaxed);
                        }
                    }
                    const size_t frameBytes = frameOutput.approximateMemoryBytes(
                        snap.job.multiChannelExportEnabled,
                        snap.job.deepExportEnabled);
                    const size_t deepBytes = snap.job.deepExportEnabled
                        ? frameOutput.deep.approximateMemoryBytes() : 0;
                    outputBufferMemory.fetch_add(frameBytes + deepBytes,
                                                 std::memory_order_relaxed);
                }
                // Always write to the bounded buffer so the consumer can
                // proceed. Reuse its reserved storage instead of allocating a
                // tree node for every completed frame.
                auto bufferedFrame = std::find_if(
                    outputBuffer.begin(), outputBuffer.end(),
                    [f](const auto& entry) { return entry.first == f; });
                if (bufferedFrame != outputBuffer.end()) {
                    bufferedFrame->second = ok
                        ? std::move(frameOutput) : FrameRenderOutput{};
                } else {
                    outputBuffer.emplace_back(
                        f, ok ? std::move(frameOutput) : FrameRenderOutput{});
                }
                if (!ok && !anyWorkerFailed.load(std::memory_order_relaxed)) {
                    // First failure for this frame — log it
                    workerFailureReasons.push_back(
                        QStringLiteral("Frame %1: %2").arg(f).arg(frameError));
                    qWarning() << "[EncodeSession][Frame] render failed"
                                << "job=" << jobIndex
                                << "frame=" << f
                                << "renderBackend="
                                << (usedCpuFallback ? "xpu-cpu-fallback" :
                                    (usedGpuFallback ? "xpu-gpu-fallback" :
                                    (gpuWorker ? "gpu-multi" :
                                     (forceCpuPath ? "xpu-cpu" :
                                      (useGpuBackend ? "gpu" : "cpu")))))
                                << "reason=" << frameError;
                    ArtifactCore::Logger::instance()->flushFile();
                }
            }
            outputBufferCv.notify_one();
            return ok;
        };

        // Determine whether to use the farm path
        // The farm callback cannot retain one snapshot per worker yet.  Keep it
        // disabled until farm worker state has the same ownership contract.
        const bool useFarm = false;

        // Checkpoint-aware start frame (farm path only)
        int consumerStartF = startF;

        // Record render start in session ledger (both farm and legacy paths)
        sessionLedger_.recordRenderStarted(jobIndex, job.compositionName);

        // Farm diagnostics: keep in scope for the consumer loop and async callbacks
        ArtifactCore::LogCollector farmLog;
        ArtifactCore::ProgressAggregator farmProgress;

        // Legacy: raw thread pool for frame-at-a-time dispatch
        std::vector<std::thread> renderWorkers;
        renderWorkers.reserve(static_cast<size_t>(numWorkers));
        // XPU lanes use completion-driven pulling: each lane claims its next
        // frame only after finishing the current one. Faster devices therefore
        // naturally receive more frames without stale per-device weights.
        // Seed one frame per active lane first so startup order cannot starve
        // a GPU before the shared counter is opened to work stealing.
        const bool seedXpuFramePerWorker = useXpuMixed || useMultiGpu;
        std::atomic<int> nextFrameCounter{
            startF + (seedXpuFramePerWorker ? numWorkers : 0)};

        if (useFarm) {
            auto& farmMaster = ArtifactCore::RenderFarmMaster::instance();
            int wc = farmWorkerCount_ > 0 ? farmWorkerCount_ : numWorkers;
            farmMaster.setWorkerCount(wc);
            // Enable checkpoint every 30 frames for crash recovery
            farmMaster.setCheckpointPolicy(
                { ArtifactCore::CheckpointPolicy::Mode::EveryNFrames, 30 });

            // Persistent log directory (temp root, same as checkpoint default)
            const QString farmLogDir = QDir::tempPath() + QStringLiteral("/ArtifactStudio/farm/logs");
            farmLog.setLogDirectory(farmLogDir);
            farmLog.logInfo(QStringLiteral("service"),
                QStringLiteral("Farm job start: comp=%1 range=[%2,%3] workers=%4")
                    .arg(job.compositionName).arg(startF).arg(endF).arg(wc));

            // Set checkpoint store base path to match log location
            const QString farmCheckpointDir = QDir::tempPath() + QStringLiteral("/ArtifactStudio/farm/checkpoints");
            if (auto* cs = farmMaster.checkpointStore()) {
                cs->setBasePath(farmCheckpointDir);
            }

            // Deterministic job ID for checkpoint recovery
            const QString farmJobId = QStringLiteral("queue-%1-%2-to-%3")
                .arg(job.compositionId.toString())
                .arg(startF).arg(endF);

            // Check for existing checkpoint and adjust start
            if (auto* cs = farmMaster.checkpointStore()) {
                auto cp = cs->load(farmJobId);
                if (cp && cp->completedUpToFrame > consumerStartF) {
                    consumerStartF = cp->completedUpToFrame;
                    int restored = consumerStartF - startF;
                    farmLog.logInfo(QStringLiteral("service"),
                        QStringLiteral("Checkpoint restore: skipping %1 frames").arg(restored));
                }
                if (consumerStartF >= endF) {
                    farmLog.logInfo(QStringLiteral("service"),
                        QStringLiteral("Job already complete per checkpoint"));
                }
            }
            nextFrameToRender.store(consumerStartF,
                                    std::memory_order_release);

            // Route progress from farm back to queue manager
            std::atomic<bool> farmCompleted{false};
            farmMaster.setOnProgress([&](const ArtifactCore::RenderJobProgress& p) {
                int pct = p.totalFrames > 0 ? (p.completedFrames * 100 / p.totalFrames) : 0;
                QMetaObject::invokeMethod(service, [this, jobIndex, pct]() {
                    queueManager.setJobProgress(jobIndex, pct);
                }, Qt::QueuedConnection);
            });

            farmMaster.setOnCompleted([&](const ArtifactCore::RenderJobResult& r) {
                farmCompleted = true;
                if (!r.success && r.failedFrames > 0) {
                    anyWorkerFailed.store(true, std::memory_order_relaxed);
                    QString reason = QStringLiteral("Farm completed with %1 failed frames").arg(r.failedFrames);
                    workerFailureReasons.push_back(reason);
                    auto diagnostic = ArtifactCore::makeDiagnosticEvent(
                        ArtifactCore::CoreDiagnosticSeverity::Error,
                        "render.farm_failed",
                        reason.toStdString(),
                        "RenderQueue",
                        "farmJob",
                        farmJobId.toStdString());
                    ArtifactCore::DiagnosticRecorder::instance().record(std::move(diagnostic));
                    farmLog.logError(QStringLiteral("master"),
                        QStringLiteral("Farm job failed: %1 errors").arg(r.failedFrames));
                    sessionLedger_.recordRenderFailed(jobIndex, reason);
                } else {
                    sessionLedger_.recordRenderCompleted(jobIndex, job.outputPath);
                }
                farmLog.logInfo(QStringLiteral("master"),
                    QStringLiteral("Farm job done: %1 rendered, %2 failed, %3 held")
                        .arg(r.renderedFrames).arg(r.failedFrames).arg(r.failures.heldCount()));
                farmLog.flush();
            });

            // Per-worker aggregator for diagnostics
            farmProgress.registerWorker(QStringLiteral("master"), true, totalFrames);

            ArtifactCore::RenderJobRequest farmReq;
            farmReq.jobId = farmJobId;
            farmReq.priority = job.priority;
            farmReq.jobTimeoutMs = job.jobTimeoutMs;
            farmReq.frameTimeoutMs = job.frameTimeoutMs;
            farmReq.requiredCapabilities = job.workerRequirements;
            if (!job.workerPool.trimmed().isEmpty()) {
                farmReq.requiredCapabilities[QStringLiteral("pool")] = job.workerPool.trimmed();
            }
            farmReq.compositionId = job.compositionId;
            farmReq.compositionName = job.compositionName;
            farmReq.range.startFrame = startF;   // full range; master internally skips via checkpoint
            farmReq.range.endFrame = endF;
            farmReq.range.step = 1;
            const QString remoteRenderer = qEnvironmentVariable(
                "ARTIFACT_RENDERER_EXECUTABLE").trimmed();
            if (!remoteRenderer.isEmpty()) {
                const QString payloadDir = QDir(QDir::tempPath()).filePath(
                    QStringLiteral("ArtifactStudio/farm/remote/%1").arg(farmJobId));
                QDir().mkpath(payloadDir);
                QString summaryPath;
                QString eventLogPath;
                QString cancelPath;
                farmReq.renderPayload = buildExternalRendererJobJson(
                    job, payloadDir, &summaryPath, &eventLogPath, &cancelPath);
                farmReq.rendererExecutable = remoteRenderer;
            }
            farmReq.renderFrame = [&](int frame) {
                // Inline retry loop: each attempt calls renderOneFrame which writes to
                // outputBuffer and signals the consumer. On failure we wait with
                // exponential backoff before retrying. After max attempts the frame
                // is permanently failed.
                static const int kFarmMaxRetries = 3;
                farmLog.logDebug(QStringLiteral("worker"),
                    QStringLiteral("Frame %1 start").arg(frame), frame);
                for (int attempt = 0; attempt < kFarmMaxRetries; ++attempt) {
                    if (shutdownRequested_ || anyWorkerFailed) break;

                    if (attempt > 0) {
                        int backoff = std::min(2000 * (1 << (attempt - 1)), 30000);
                        farmLog.logWarning(QStringLiteral("worker"),
                            QStringLiteral("Frame %1 retry %2/%3 (backoff=%4ms)")
                                .arg(frame).arg(attempt + 1).arg(kFarmMaxRetries).arg(backoff),
                            frame);
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(backoff));
                    }

                    if (renderOneFrame(frame, compositionForRender, false)) {
                        // Success
                        farmProgress.reportFrameCompleted(
                            QStringLiteral("master"), frame);
                        farmLog.logDebug(QStringLiteral("worker"),
                            QStringLiteral("Frame %1 done").arg(frame), frame);
                        return true;
                    }
                }
                // All retries exhausted: permanent failure
                anyWorkerFailed.store(true, std::memory_order_relaxed);
                farmLog.logError(QStringLiteral("worker"),
                    QStringLiteral("Frame %1 failed after %2 attempts")
                        .arg(frame).arg(kFarmMaxRetries), frame);
                return false;
            };

            // Apply retry policy from service config
            farmMaster.setRetryPolicy(farmRetryPolicy_);

            // Skip submit if already complete
            if (consumerStartF < endF) {
                farmLog.logInfo(QStringLiteral("service"),
                    QStringLiteral("Submitting farm job range=[%1,%2]")
                        .arg(consumerStartF).arg(endF));
                farmMaster.submitJob(farmReq);
            } else {
                farmLog.logInfo(QStringLiteral("service"),
                    QStringLiteral("Skipping submit: job already complete"));
                farmCompleted = true;
            }
        } else {
            // Local workers pull frames from one counter. CPU MFR and
            // multi-GPU workers own isolated composition state.
            auto renderWorker = [&](int workerIndex) {
                const int dedicatedGpuWorkerIndex = workerIndex -
                    (xpuPrimaryGpuFrameLane ? 1 : 0);
                GpuFinalWorker* gpuWorker = useMultiGpu &&
                    dedicatedGpuWorkerIndex >= 0 &&
                    dedicatedGpuWorkerIndex <
                        static_cast<int>(multiGpuWorkers.size())
                    ? multiGpuWorkers[static_cast<size_t>(
                          dedicatedGpuWorkerIndex)].get()
                    : nullptr;
                const bool hasCpuIsolatedComposition =
                    useMfr && workerIndex >= 0 &&
                    workerIndex < static_cast<int>(workerCompositions.size());
                // XPU mixed CPU workers follow the GPU workers. For a single
                // GPU, worker 0 owns the existing renderer path; remaining
                // workers use isolated CPU snapshots. Total threads stay
                // within maxInFlightFrames_ (GPU first).
                const int mixedCpuIndex = workerIndex -
                    xpuGpuWorkerCount;
                const bool isPrimaryGpuWorker = useXpuMixed &&
                    xpuPrimaryGpuFrameLane && workerIndex == 0;
                const bool hasXpuMixedCpuComposition =
                    useXpuMixed && gpuWorker == nullptr &&
                    !isPrimaryGpuWorker &&
                    !hasCpuIsolatedComposition && mixedCpuIndex >= 0 &&
                    mixedCpuIndex <
                        static_cast<int>(xpuMixedCpuCompositions.size());
                const ArtifactCompositionPtr& workerComposition =
                    gpuWorker
                        ? gpuWorker->composition
                        : hasCpuIsolatedComposition
                        ? workerCompositions[static_cast<size_t>(workerIndex)]
                        : hasXpuMixedCpuComposition
                        ? xpuMixedCpuCompositions[static_cast<size_t>(mixedCpuIndex)]
                        : compositionForRender;
                const ArtifactCompositionPtr& cpuFallbackComposition =
                    gpuWorker
                        ? gpuWorker->cpuFallbackComposition
                        : isPrimaryGpuWorker
                        ? xpuPrimaryGpuCpuFallbackComposition
                        : ArtifactCompositionPtr{};
                // Give every XPU lane one distinct frame before allowing fast
                // workers to steal the remainder. Without this seed, a CPU
                // lane can claim the whole range before a GPU thread is
                // scheduled, leaving an active GPU in the plan doing no work.
                int f = seedXpuFramePerWorker
                    ? startF + workerIndex
                    : nextFrameCounter.fetch_add(
                          1, std::memory_order_relaxed);
                while (!anyWorkerFailed.load(std::memory_order_relaxed) &&
                       !producerCancel.load(std::memory_order_acquire)) {
                    if (f >= endF) break;
                    if (shutdownRequested_.load(std::memory_order_acquire)) {
                        anyWorkerFailed.store(true, std::memory_order_relaxed);
                        break;
                    }
                    renderOneFrame(
                        f, workerComposition,
                        gpuWorker != nullptr || hasCpuIsolatedComposition ||
                            hasXpuMixedCpuComposition,
                        gpuWorker, hasXpuMixedCpuComposition,
                        cpuFallbackComposition);
                    f = nextFrameCounter.fetch_add(
                        1, std::memory_order_relaxed);
                }
            };

            auto renderWorkerSafely = [&](int workerIndex) {
                try {
                    if (useXpuMixed && workerIndex >= xpuGpuWorkerCount) {
                        ArtifactCore::Parallel::ExecuteInSharedArena(
                            [&]() { renderWorker(workerIndex); });
                    } else {
                        renderWorker(workerIndex);
                    }
                } catch (const std::exception& error) {
                    anyWorkerFailed.store(true, std::memory_order_release);
                    {
                        std::lock_guard<std::mutex> lock(outputBufferMutex);
                        workerFailureReasons.push_back(
                            QStringLiteral("Render worker threw: %1")
                                .arg(QString::fromUtf8(error.what())));
                    }
                    outputBufferCv.notify_all();
                    bufferSpaceCv.notify_all();
                } catch (...) {
                    anyWorkerFailed.store(true, std::memory_order_release);
                    {
                        std::lock_guard<std::mutex> lock(outputBufferMutex);
                        workerFailureReasons.push_back(
                            QStringLiteral("Render worker threw an unknown exception"));
                    }
                    outputBufferCv.notify_all();
                    bufferSpaceCv.notify_all();
                }
            };

            for (int w = 0; w < numWorkers; ++w) {
                renderWorkers.emplace_back(renderWorkerSafely, w);
            }
        }

        // XPU P3: bounded async for image-sequence writes (既定 on, output-invariant).
        const bool xpuAsyncSequence = xpuSequenceWriterCanRunAsync &&
            (!xpuMixedEligibleForJob || xpuReservedWriterThreads > 0);
        // AsyncImageWriterManager currently owns a hardware_concurrency-sized
        // pool and exposes no bounded enqueue/backpressure API. Keep this
        // render-queue pipeline on its bounded futures path instead.
        const bool xpuManagerRequested =
            xpuAsyncSequenceUseManager() && xpuAsyncSequence;
        if (xpuManagerRequested) {
            qWarning() << "[RenderQueue] XPU async sequence manager requested; "
                          "using bounded writer futures because manager queue "
                          "does not expose a capacity limit";
        }
        std::vector<std::pair<int, std::future<ArtifactCore::ImageExportResult>>> xpuPendingSequenceWrites;
        const int xpuMaxPendingSequenceWrites = xpuAsyncSequence
            ? (xpuMixedEligibleForJob
                   ? std::min(xpuReservedWriterThreads,
                              std::clamp(xpuWorkerFrameLimit / 4, 1, 2))
                   : std::clamp(xpuWorkerFrameLimit / 4, 1, 2))
            : 1;
        // XPU P5: parity hash accumulator (consumer thread only, opt-in).
        const bool xpuDoParity = xpuParityHashEnabled();
        const int xpuPreviewIntervalMs = xpuPreviewMinIntervalMs();
        size_t xpuParityCombined = 0;
        if (xpuAsyncSequence) {
            xpuPendingSequenceWrites.reserve(
                static_cast<size_t>(xpuMaxPendingSequenceWrites));
            qInfo() << "[RenderQueue] XPU async sequence active"
                     << "maxPending=" << xpuMaxPendingSequenceWrites;
        }
        auto xpuDrainOneAsyncWrite = [&](bool waitForAny) -> bool {
            if (xpuPendingSequenceWrites.empty()) {
                return true;
            }
            if (!waitForAny &&
                static_cast<int>(xpuPendingSequenceWrites.size()) <
                    xpuMaxPendingSequenceWrites) {
                return true;
            }
            auto pending = std::move(xpuPendingSequenceWrites.front());
            xpuPendingSequenceWrites.erase(xpuPendingSequenceWrites.begin());
            ArtifactCore::ImageExportResult result;
            try {
                result = pending.second.get();
            } catch (...) {
                result.success = false;
                result.errorMessage = QStringLiteral("Async sequence write threw");
            }
            if (!result.success) {
                success.store(false, std::memory_order_relaxed);
                failureReason = QStringLiteral(
                    "Failed to save image sequence frame %1: %2")
                    .arg(pending.first).arg(result.errorMessage);
                return false;
            }
            return true;
        };

        // Consumer loop (shared by both paths; start may be checkpoint-adjusted)
        // XPU P3: bounded encode lookahead (opt-in). Only backends that do not
        // own thread-affine Qt objects may encode on the dedicated worker; the
        // ffmpeg.exe pipe backend keeps the synchronous path because QProcess
        // belongs to the thread that created it.
        const bool xpuPipelineRequested = isVideo && xpuPipelineEnabled();
        std::unique_ptr<XpuVideoEncodePipeline> xpuEncodePipeline;
        if (xpuPipelineRequested) {
            if (!videoBackend) {
                qWarning() << "[RenderQueue] XPU video pipeline requested without "
                              "an encoder backend; using the synchronous path";
            } else if (highPrecisionBeautyOutput &&
                       videoBackend->supportsFloatFrames()) {
                qInfo() << "[RenderQueue] Float-frame encode stays on the direct path"
                        << "job=" << jobIndex;
            } else if (!videoBackend->encodeOnWorkerThread()) {
                qWarning() << "[RenderQueue] XPU video pipeline requested but the "
                              "selected encoder backend is thread-affine; using "
                              "synchronous encode";
            } else {
                constexpr int kXpuPipelineDepth = 2;
                xpuEncodePipeline = std::make_unique<XpuVideoEncodePipeline>(
                    videoBackend, kXpuPipelineDepth);
                qInfo() << "[RenderQueue] XPU video pipeline active"
                        << "job=" << jobIndex
                        << "depth=" << kXpuPipelineDepth;
            }
        }
        for (int f = consumerStartF; f < endF; ++f) {
            FrameRenderOutput frameOutput;
            {
                std::unique_lock<std::mutex> lock(outputBufferMutex);
                auto findBufferedFrame = [&]() {
                    return std::find_if(
                        outputBuffer.begin(), outputBuffer.end(),
                        [f](const auto& entry) { return entry.first == f; });
                };
                while (findBufferedFrame() == outputBuffer.end() &&
                       !anyWorkerFailed.load() &&
                       !shutdownRequested_.load(std::memory_order_acquire)) {
                    outputBufferCv.wait_for(lock, std::chrono::milliseconds(50));
                }
                if (!success.load(std::memory_order_relaxed)) {
                    break;
                }
                if (shutdownRequested_.load(std::memory_order_acquire)) {
                    success.store(false, std::memory_order_relaxed);
                    failureReason = QStringLiteral("Rendering cancelled (shutdown)");
                    break;
                }
                const auto currentJobStatus = queueManager.getJob(jobIndex).status;
                if (currentJobStatus != ArtifactRenderJob::Status::Rendering) {
                    success.store(false, std::memory_order_relaxed);
                    break;
                }
                auto it = findBufferedFrame();
                if (it == outputBuffer.end()) {
                    success.store(false, std::memory_order_relaxed);
                    failureReason = QStringLiteral("Frame %1: missing output").arg(f);
                    break;
                }
                frameOutput = std::move(it->second);
                outputBuffer.erase(it);
                const size_t frameBytes = frameOutput.approximateMemoryBytes(
                    job.multiChannelExportEnabled, job.deepExportEnabled);
                const size_t deepBytes = job.deepExportEnabled
                    ? frameOutput.deep.approximateMemoryBytes() : 0;
                outputBufferMemory.fetch_sub(frameBytes + deepBytes,
                                             std::memory_order_relaxed);
                nextFrameToRender.store(f + 1, std::memory_order_release);
            }
            bufferSpaceCv.notify_all();

            if (!frameOutput.isValid(job.multiChannelExportEnabled, job.deepExportEnabled)) {
                if (useFarm) {
                    // Farm path: retries might be in progress.
                    // Poll for up to ~60s total for the retried frame to arrive.
                    auto& farmMaster = ArtifactCore::RenderFarmMaster::instance();
                    bool resolved = false;
                    for (int w = 0; w < 120 && farmMaster.isBusy() && !shutdownRequested_; ++w) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(500));
                        std::lock_guard<std::mutex> lock(outputBufferMutex);
                        auto it = std::find_if(
                            outputBuffer.begin(), outputBuffer.end(),
                            [f](const auto& entry) { return entry.first == f; });
                        if (it != outputBuffer.end()) {
                            frameOutput = std::move(it->second);
                            outputBuffer.erase(it);
                            if (frameOutput.isValid(job.multiChannelExportEnabled,
                                                    job.deepExportEnabled)) {
                                resolved = true;
                                break;
                            }
                        }
                    }
                    if (!resolved) {
                        farmLog.logError(QStringLiteral("consumer"),
                            QStringLiteral("Frame %1 null after retries, giving up").arg(f), f);
                        success.store(false, std::memory_order_relaxed);
                        failureReason = QStringLiteral("Frame %1: render failed after retries").arg(f);
                        break;
                    }
                    // If resolved, fall through to process the image
                } else {
                    // Legacy path: single-shot, no retries
                    success.store(false, std::memory_order_relaxed);
                    const QString frameFailurePrefix =
                        QStringLiteral("Frame %1:").arg(f);
                    {
                        std::lock_guard<std::mutex> lock(outputBufferMutex);
                        const auto failure = std::find_if(
                            workerFailureReasons.cbegin(),
                            workerFailureReasons.cend(),
                            [&frameFailurePrefix](const QString& reason) {
                                return reason.startsWith(frameFailurePrefix);
                            });
                        failureReason = failure != workerFailureReasons.cend()
                            ? *failure
                            : QStringLiteral(
                                "Rendered frame is null (frame %1)").arg(f);
                    }
                    break;
                }
            }

            const bool hasFloatBeauty = !frameOutput.beautyFloat.isEmpty();
            QImage qimg = hasFloatBeauty
                ? QImage() : std::move(frameOutput.beauty);
            if (xpuDoParity) {
                const size_t fh = hasFloatBeauty
                    ? xpuImageParityHash(frameOutput.beautyFloat)
                    : xpuImageParityHash(qimg);
                xpuParityCombined = xpuCombineParityHash(xpuParityCombined, fh);
            }
            const bool isFinalFrame = f + 1 >= endF;
            // XPU P3: time-decimated progress preview (output-invariant).
            // Final frame always publishes; otherwise gate by elapsed time.
            bool timeOk = isFinalFrame;
            if (!timeOk) {
                if (xpuPreviewIntervalMs <= 0) {
                    timeOk = true;
                } else {
                    const auto now = std::chrono::steady_clock::now();
                    if (lastPreviewPublishTime_ == std::chrono::steady_clock::time_point{}) {
                        timeOk = true;
                    } else {
                        const auto elapsed =
                            std::chrono::duration_cast<std::chrono::milliseconds>(
                                now - lastPreviewPublishTime_).count();
                        timeOk = elapsed >= xpuPreviewIntervalMs;
                    }
                }
            }
            const bool shouldPublishPreview = timeOk &&
                (isFinalFrame ||
                 !previewUpdatePending_.exchange(true, std::memory_order_acq_rel));
            if (shouldPublishPreview) {
                lastPreviewPublishTime_ = std::chrono::steady_clock::now();
                previewUpdatePending_.store(true, std::memory_order_release);
                QImage previewSource = hasFloatBeauty
                    ? frameOutput.beautyFloat.toQImage() : qimg;
                QImage previewImage = job.multiChannelExportEnabled
                    ? makeMultiChannelPreview(frameOutput.channels, QSize(320, 180))
                    : previewSource.scaled(320, 180, Qt::KeepAspectRatio,
                                           Qt::SmoothTransformation);
                if (!job.multiChannelExportEnabled &&
                    !hasFloatBeauty && previewImage.size() == qimg.size() &&
                    previewImage.constBits() == qimg.constBits()) {
                    // Keep the preview's sRGB pixels independent so the
                    // encoder can rewrite the source frame in place below.
                    previewImage = previewImage.copy();
                }

                {
                    ArtifactCore::TraceLockScope traceLock(QStringLiteral("ArtifactRenderQueueService::previewMutex_"));
                    std::lock_guard<std::mutex> lock(previewMutex_);
                    lastPreviewFrame_ = std::move(previewImage);
                    lastPreviewFrameNumber_ = f;
                    lastPreviewJobIndex_ = jobIndex;
                }

                QMetaObject::invokeMethod(service, [service, jobIndex, f]() {
                    if (!service || !service->impl_) {
                        return;
                    }
                    service->impl_->publishServiceEvent(
                        RenderQueueServiceChangedEvent{
                            RenderQueueServiceChangeKind::PreviewFrameReady,
                            jobIndex, f});
                }, Qt::QueuedConnection);
            }

            if (isVideo && !hasFloatBeauty &&
                Artifact::videoOutputUsesYuv(job)) {
                if (!convertSrgbFrameToBt709InPlace(qimg)) {
                    success.store(false, std::memory_order_relaxed);
                    failureReason = QStringLiteral(
                        "Failed to convert the rendered sRGB frame to BT.709 YUV input");
                    break;
                }
            }
            if (isVideo) {
                const QSize encodeSize = hasFloatBeauty
                    ? QSize(frameOutput.beautyFloat.width(),
                            frameOutput.beautyFloat.height())
                    : qimg.size();
                const int encodeFormat = hasFloatBeauty
                    ? -1 : static_cast<int>(qimg.format());
                const char* encodePipelineLabel = xpuEncodePipeline
                    ? "lookahead" : "off";
                qCDebug(renderQueueFrameLog)
                    << "[EncodeSession][Frame] encode begin"
                    << "job=" << jobIndex
                    << "frame=" << f
                    << "size=" << encodeSize
                    << "pipeline=" << encodePipelineLabel;
                bool encodeOk = true;
                if (xpuEncodePipeline) {
                    // Handoff only. The encode thread reports the failure in
                    // finish(); submit() returns false once it has failed.
                    encodeOk = xpuEncodePipeline->submit(std::move(qimg), f);
                } else {
                    encodeOk = hasFloatBeauty
                        ? videoBackend->addFloatFrame(
                              frameOutput.beautyFloat, f, &failureReason)
                        : videoBackend->addFrame(qimg, f, &failureReason);
                }
                if (qEnvironmentVariableIsSet(
                        "ARTIFACT_UI_TEST_TEXT_ANIMATION_VIDEO")) {
                    const QString reportPath = qEnvironmentVariable(
                        "ARTIFACT_UI_TEST_TEXT_ANIMATION_VIDEO_FRAME_LOG").trimmed();
                    if (!reportPath.isEmpty()) {
                        QFile frameLog(reportPath);
                        if (frameLog.open(QIODevice::WriteOnly | QIODevice::Append)) {
                            frameLog.write(QByteArray::number(f) + '\n');
                        }
                    }
                }
                if (!encodeOk) {
                    if (xpuEncodePipeline) {
                        const QString pipelineError =
                            xpuEncodePipeline->failureMessage();
                        if (!pipelineError.trimmed().isEmpty()) {
                            failureReason = pipelineError;
                        }
                    }
                    qWarning() << "[EncodeSession][Frame] encoder rejected frame"
                               << "job=" << jobIndex
                               << "frame=" << f
                               << "size=" << encodeSize
                               << "format=" << encodeFormat
                               << "pipeline=" << encodePipelineLabel
                               << "reason=" << failureReason;
                    ArtifactCore::Logger::instance()->flushFile();
                    success.store(false, std::memory_order_relaxed);
                    break;
                }
                qCDebug(renderQueueFrameLog)
                    << "[EncodeSession][Frame] encode end"
                    << "job=" << jobIndex
                    << "frame=" << f;
            } else if (isHtmlPlayer) {
                const QString frameExt = QStringLiteral("png");
                QString baseName = outInfo.completeBaseName();
                if (baseName.isEmpty()) {
                    baseName = QStringLiteral("render");
                }
                const QString framePath = sequenceFramePath(
                    job.outputPath, f, job.framePadding, frameExt);
                ArtifactCore::ImageExporter exporter;
                ArtifactCore::ImageExportOptions imgOpts;
                imgOpts.format = frameExt;
                const auto result = exporter.write(qimg, framePath, imgOpts);
                if (!result.success) {
                    success.store(false, std::memory_order_relaxed);
                    failureReason = QStringLiteral("Failed to save HTML export frame: %1").arg(result.errorMessage);
                    break;
                }
                htmlFrameFiles.push_back(QFileInfo(framePath).fileName());
            } else if (ext == QStringLiteral("svg")) {
                const QString fp = sequenceFramePath(
                    job.outputPath, f, job.framePadding, QStringLiteral("svg"));

                // Vector export: convert visible shape layers into core
                // ShapeLayers and emit real path geometry via SvgFrameExporter
                // instead of the previous black-rect placeholder.
                std::vector<ArtifactCore::ShapeLayer> coreSvgLayers;
                QString shapeLayersSvg;
                if (compositionForRender) {
                    for (const auto& layerPtr : compositionForRender->allLayerRef()) {
                        const auto* shapeLayer = dynamic_cast<const ArtifactShapeLayer*>(layerPtr.get());
                        if (!shapeLayer || !shapeLayer->isVisible() ||
                            !shapeLayer->isActiveAt(ArtifactCore::FramePosition(f))) {
                            continue;
                        }
                        coreSvgLayers.push_back(shapeLayer->toCoreShapeLayer());
                        const auto& coreLayer = coreSvgLayers.back();
                        if (!coreLayer.isVisible() || coreLayer.shapeCount() == 0) {
                            continue;
                        }
                        const QTransform globalTransform = shapeLayer->getGlobalTransformAt(f);
                        const QString layerSvg =
                            ArtifactCore::SvgFrameExporter::exportLayerToSvg(coreLayer, globalTransform);
                        if (!layerSvg.isEmpty()) {
                            shapeLayersSvg += QStringLiteral("<!-- Layer: %1 -->\n")
                                                  .arg(coreLayer.name().toHtmlEscaped());
                            shapeLayersSvg += layerSvg;
                        }
                    }
                }

                QFile sf(fp);
                if (sf.open(QIODevice::WriteOnly | QIODevice::Text)) {
                    QTextStream so(&sf);
                    so << QStringLiteral(
                        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%1\" height=\"%2\""
                        " viewBox=\"0 0 %1 %2\">\n")
                          .arg(job.resolutionWidth)
                          .arg(job.resolutionHeight);
                    so << QStringLiteral("<!-- Frame %1 -->\n").arg(f);
                    so << shapeLayersSvg;
                    so << QStringLiteral("</svg>\n");
                    sf.close();
                }
            } else {
                const QString frameExt = outputSequenceExtension(job);
                const QString framePath = sequenceFramePath(
                    job.outputPath, f, job.framePadding, frameExt);
                ArtifactCore::ImageExporter exporter;
                ArtifactCore::ImageExportOptions imgOpts;
                imgOpts.format = frameExt;
                // Honour the job's requested bit depth. DPX uses integer UINT16
                // samples for 10/12/16-bit output; EXR/TIFF use HALF/FLOAT.
                imgOpts.dataType = bitDepthToTypeDesc(job.bitDepth, frameExt);
                if (frameExt.compare(QStringLiteral("dpx"), Qt::CaseInsensitive) == 0 &&
                    (job.bitDepth == 10 || job.bitDepth == 12 || job.bitDepth == 16)) {
                    imgOpts.bitsPerSample = job.bitDepth;
                }
                if (job.multiChannelExportEnabled) {
                    imgOpts.colorSpace = QStringLiteral("Linear");
                    imgOpts.compression = job.exrCompression.trimmed().isEmpty()
                        ? QStringLiteral("zip")
                        : job.exrCompression.trimmed().toLower();
                    imgOpts.creator = QStringLiteral("ArtifactStudio");
                    imgOpts.stringAttributes.insert(
                        QStringLiteral("artifact/aov/normal_space"),
                        QStringLiteral("view"));
                    imgOpts.stringAttributes.insert(
                        QStringLiteral("artifact/aov/velocity_encoding"),
                        QStringLiteral("ndc_delta_xy"));
                    imgOpts.stringAttributes.insert(
                        QStringLiteral("artifact/aov/depth_encoding"),
                        QStringLiteral("device_depth_0_1"));
                    imgOpts.stringAttributes.insert(
                        QStringLiteral("artifact/frame"), QString::number(f));
                    imgOpts.stringAttributes.insert(
                        QStringLiteral("artifact/frame_rate"),
                        QString::number(job.frameRate, 'g', 12));
                    // Header attributes (legacy artifact.cryptomatte.* plus the
                    // standard cryptomatte/<key>/* set) are populated here from
                    // the full layer manifest; the exporter additionally writes
                    // the same standard attributes from the ranked sidecar
                    // images on frameOutput. The CPU pass registers the same
                    // all-layer manifest entries so both stay identical.
                    populateCryptomatteDraftAttributes(job, compositionForRender, imgOpts);
                }
                if (job.deepExportEnabled) {
                    ArtifactCore::OpenExr deepWriter;
                    if (!deepWriter.writeDeepRGBA32F(framePath, frameOutput.deep,
                                                     QStringLiteral("zip"))) {
                        success.store(false, std::memory_order_relaxed);
                        failureReason = QStringLiteral(
                            "Failed to save Deep EXR image sequence frame");
                        break;
                    }
                } else {
                    // XPU P3: bounded async for the common single-channel path.
                    // Multi-channel/deep remain synchronous to keep the contract simple.
                    const bool canAsync = xpuAsyncSequence &&
                        !job.multiChannelExportEnabled && !job.deepExportEnabled;
                    if (canAsync) {
                        // Keep only a small, fixed number of writer tasks so
                        // they cannot grow with the render worker limit.
                        if (!xpuDrainOneAsyncWrite(false)) {
                            break;
                        }
                        QImage asyncImg = qimg; // detach for thread
                        const QString asyncPath = framePath;
                        const QString asyncFmt = frameExt;
                        ArtifactCore::ImageExportOptions asyncOpts = imgOpts;
                        auto fut = std::async(std::launch::async,
                            [asyncImg, asyncPath, asyncFmt, asyncOpts]() mutable {
                                ArtifactCore::ImageExporter e;
                                return e.write(asyncImg, asyncPath, asyncOpts);
                            });
                        xpuPendingSequenceWrites.emplace_back(
                            f, std::move(fut));
                    } else {
                        const auto result = job.multiChannelExportEnabled
                            ? exporter.writeMultiChannel(frameOutput.channels, framePath, imgOpts,
                                                         frameOutput.cryptomatteObject.get(),
                                                         frameOutput.cryptomatteMaterial.get())
                            : exporter.write(qimg, framePath, imgOpts);
                        if (!result.success) {
                            success.store(false, std::memory_order_relaxed);
                            failureReason = QStringLiteral("Failed to save image sequence frame: %1")
                                .arg(result.errorMessage);
                            break;
                        }
                    }
                }
                if (!success.load(std::memory_order_relaxed)) {
                    success.store(false, std::memory_order_relaxed);
                    break;
                }
            }

            // Drain async sequence writes before reporting progress for this frame
            // is not required; they run bounded in background. Final drain
            // happens after the consumer loop, but surface early failures eagerly.
            if (xpuAsyncSequence && !xpuPendingSequenceWrites.empty()) {
                const bool shouldDrain = success.load(std::memory_order_relaxed) &&
                    (f + 1 >= endF ||
                     static_cast<int>(xpuPendingSequenceWrites.size()) >=
                         xpuMaxPendingSequenceWrites);
                if (shouldDrain) {
                    if (!xpuDrainOneAsyncWrite(true)) {
                        break;
                    }
                }
            }

            ++framesRendered;
            // Include restored frames in progress calculation
            int restoredOffset = consumerStartF - startF;
            int totalRendered = restoredOffset + framesRendered.load();
            const int pct = static_cast<int>((static_cast<float>(totalRendered) / totalFrames) * 100);
            QMetaObject::invokeMethod(service, [this, jobIndex, pct]() {
                queueManager.setJobProgress(jobIndex, pct);
            }, Qt::QueuedConnection);
        }

        // XPU P3: stop the encode lookahead before producers are released.
        // A successful run drains every queued frame in order; an early exit
        // (cancel/encoder/consumer failure) discards them instead of encoding
        // frames the job no longer needs.
        if (xpuEncodePipeline) {
            if (success.load(std::memory_order_relaxed)) {
                QString pipelineFailure;
                if (!xpuEncodePipeline->finish(&pipelineFailure)) {
                    success.store(false, std::memory_order_relaxed);
                    failureReason = pipelineFailure;
                }
            } else {
                xpuEncodePipeline->abort();
            }
        }

        // 消費者ループが早期終了（エンコード失敗・キャンセル等）した場合、
        // 出力バッファ満杯で待機しているプロデューサを解放する。これが無いと
        // worker.join() が返らず、ジョブが進行しないまま shutdown まで固まる。
        producerCancel.store(true, std::memory_order_release);
        bufferSpaceCv.notify_all();
        outputBufferCv.notify_all();

        // XPU P3: final drain for async sequence writes (output-invariant join).
        if (xpuAsyncSequence) {
            for (auto& pending : xpuPendingSequenceWrites) {
                ArtifactCore::ImageExportResult result;
                try {
                    result = pending.second.get();
                } catch (...) {
                    result.success = false;
                    result.errorMessage = QStringLiteral("Async sequence write threw");
                }
                if (!result.success && success.load(std::memory_order_relaxed)) {
                    success.store(false, std::memory_order_relaxed);
                    failureReason = QStringLiteral(
                        "Failed to save image sequence frame %1: %2")
                        .arg(pending.first).arg(result.errorMessage);
                }
            }
            xpuPendingSequenceWrites.clear();
        }

        // Teardown: join legacy workers / cancel farm
        if (useFarm) {
            auto& farmMaster = ArtifactCore::RenderFarmMaster::instance();
            if (anyWorkerFailed.load(std::memory_order_relaxed) ||
                shutdownRequested_.load(std::memory_order_acquire)) {
                farmMaster.cancelAll();
            }
            // Let farm master finish post-processing (checkpoint, etc.)
            while (farmMaster.isBusy()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        } else {
            for (auto& worker : renderWorkers) {
                if (worker.joinable()) {
                    worker.join();
                }
            }
        }

        if (anyWorkerFailed.load(std::memory_order_relaxed) && success.load()) {
            success.store(false, std::memory_order_relaxed);
            failureReason = workerFailureReasons.isEmpty()
                ? QStringLiteral("Render worker failed")
                : workerFailureReasons.first();
        }

        // Record render completion or failure in session ledger
        if (success.load()) {
            sessionLedger_.recordRenderCompleted(jobIndex, job.outputPath);
        } else if (!shutdownRequested_ &&
                   !workerFailureReasons.isEmpty()) {
            sessionLedger_.recordRenderFailed(jobIndex, failureReason);
        }
        // XPU P5: job summary for bench/parity harness (cold path, output-invariant).
        // P4 throughput: per-backend elapsedMs for autotune weight.
        {
            const qint64 wallMs = xpuWallTimer.elapsed();
            const int cpuN = xpuCpuFrames.load(std::memory_order_relaxed);
            const int gpuN = xpuGpuFrames.load(std::memory_order_relaxed);
            const int cpuFallbackN = xpuCpuFallbackFrames.load(
                std::memory_order_relaxed);
            const int gpuFallbackN = xpuGpuFallbackFrames.load(
                std::memory_order_relaxed);
            const int primaryGpuN = xpuPrimaryGpuFrames.load(
                std::memory_order_relaxed);
            const double primaryGpuMs = static_cast<double>(
                xpuPrimaryGpuTimeNs.load(std::memory_order_relaxed)) /
                1000000.0;
            const double primaryGpuAvgMs = primaryGpuN > 0
                ? static_cast<double>(primaryGpuMs) / primaryGpuN : 0.0;
            int primaryGpuAdapterId = -1;
            QString primaryGpuBackend;
            const auto primaryGpuNode = std::find_if(
                xpuPlan.begin(), xpuPlan.end(), [](const auto& node) {
                    return node.selected &&
                        node.kind == XpuNodeDesc::Kind::GpuFull;
                });
            if (primaryGpuNode != xpuPlan.end()) {
                primaryGpuAdapterId = primaryGpuNode->adapterId;
                primaryGpuBackend = primaryGpuNode->backend;
            }
            const double cpuMs = static_cast<double>(
                xpuCpuTimeNs.load(std::memory_order_relaxed)) / 1000000.0;
            const double gpuMs = static_cast<double>(
                xpuGpuTimeNs.load(std::memory_order_relaxed)) / 1000000.0;
            const double cpuAvg = cpuN > 0 ? cpuMs / cpuN : 0.0;
            const double gpuAvg = gpuN > 0 ? gpuMs / gpuN : 0.0;
            const double weightCpu = (cpuAvg > 0 && gpuAvg > 0) ? gpuAvg / cpuAvg : 1.0;
            const double weightGpu = 1.0;
            std::vector<XpuGpuWorkerFrameCount> gpuWorkerFrameCounts;
            gpuWorkerFrameCounts.reserve(
                multiGpuWorkers.size());
            QStringList gpuWorkerFrameSummary;
            gpuWorkerFrameSummary.reserve(
                static_cast<qsizetype>(multiGpuWorkers.size()));
            for (const auto& worker : multiGpuWorkers) {
                if (!worker) {
                    continue;
                }
                const int workerFrames = worker->renderedFrames.load(
                    std::memory_order_relaxed);
                const double workerRenderMs = static_cast<double>(
                    worker->renderedTimeNs.load(std::memory_order_relaxed)) /
                    1000000.0;
                const double workerAverageFrameMs = workerFrames > 0
                    ? static_cast<double>(workerRenderMs) / workerFrames
                    : 0.0;
                gpuWorkerFrameCounts.push_back({
                    worker->backend, worker->adapterId, workerFrames,
                    workerRenderMs, workerAverageFrameMs});
                gpuWorkerFrameSummary.push_back(
                    QStringLiteral(
                        "backend=%1 adapter=%2 frames=%3 ms=%4 avgMs=%5")
                        .arg(worker->backend)
                        .arg(worker->adapterId)
                        .arg(workerFrames)
                        .arg(workerRenderMs, 0, 'f', 3)
                        .arg(workerAverageFrameMs, 0, 'f', 3));
            }
            qInfo() << "[RenderQueue] XPU job summary"
                     << "job=" << jobIndex
                     << "frames=" << totalFrames
                     << "frameWorkerLimit=" << xpuWorkerFrameLimit
                     << "hardwareThreads=" << xpuHardwareThreadCount
                     << "tbbConcurrency=" << xpuTbbConcurrency
                     << "hostThreadLimit=" << xpuHostThreadLimit
                     << "reservedServiceThreads="
                     << xpuReservedServiceThreads
                     << "reservedEncoderThreads="
                     << xpuReservedEncoderThreads
                     << "reservedWriterThreads="
                     << xpuReservedWriterThreads
                     << "writerMaxPending="
                     << xpuMaxPendingSequenceWrites
                     << "wallMs=" << wallMs
                     << "gpuFrames=" << gpuN
                     << "xpuCpuFrames=" << cpuN
                     << "xpuCpuFallbackFrames=" << cpuFallbackN
                     << "xpuGpuFallbackFrames=" << gpuFallbackN
                     << "primaryGpuBackend=" << primaryGpuBackend
                     << "primaryGpuAdapterId=" << primaryGpuAdapterId
                     << "primaryGpuFrames=" << primaryGpuN
                     << "primaryGpuMs=" << primaryGpuMs
                     << "primaryGpuAvgMs=" << primaryGpuAvgMs
                     << "gpuMs=" << gpuMs
                     << "cpuMs=" << cpuMs
                     << "gpuAvgMs=" << gpuAvg
                     << "cpuAvgMs=" << cpuAvg
                     << "weightGpu=" << weightGpu
                     << "weightCpu=" << weightCpu
                     << "gpuWorkerFrames="
                     << gpuWorkerFrameSummary.join(QLatin1Char(';'))
                     << "mixed=" << useXpuMixed
                     << "cpuScheduler="
                     << (useXpuMixed ? "sharedTbbArena" : "none")
                     << "asyncSeq=" << xpuAsyncSequence
                     << "videoPipeline="
                     << (xpuEncodePipeline ? "lookahead" : "off")
                     << "backend=" << (useGpuBackend ? "gpu" : "cpu")
                     << "parity=" << (xpuDoParity
                         ? QString::number(xpuParityCombined, 16)
                         : QStringLiteral("off"))
                     << xpuPlanDebugState(xpuPlan);
            if (xpuBenchEnabled()) {
                writeXpuBenchRecord(jobIndex, job, totalFrames,
                    xpuWorkerFrameLimit, wallMs,
                    gpuMs, cpuMs, gpuAvg, cpuAvg, weightGpu, weightCpu,
                    gpuN, cpuN, cpuFallbackN, gpuFallbackN,
                    primaryGpuAdapterId, primaryGpuN,
                    primaryGpuMs, primaryGpuAvgMs,
                    useXpuMixed, xpuAsyncSequence, useGpuBackend,
                    xpuEncodePipeline != nullptr,
                    xpuParityCombined, xpuDoParity, primaryGpuBackend,
                    gpuWorkerFrameCounts, xpuPlan);
            }
        }
        ArtifactCore::Logger::instance()->flushFile();
    }

    void ArtifactRenderQueueService::startAllJobs() {
        if (impl_->isRendering_.exchange(true, std::memory_order_acq_rel)) {
            impl_->publishLogNotice(QStringLiteral(
                "Render is already in progress; start request ignored."));
            return;
        }
        impl_->shutdownRequested_.store(false, std::memory_order_release);

        if (!impl_->selectiveRun_) {
            impl_->expandSelectedFrameRanges();
            impl_->expandEnabledRenderPasses();
        }

        // Promote only the jobs participating in this run.  A selective run
        // must leave unrelated Pending jobs untouched for a later launch.
        if (impl_->selectiveRun_) {
            for (const int index : impl_->selectiveJobIndices_) {
                impl_->queueManager.startRendering(index);
            }
        } else {
            impl_->queueManager.startAllJobs();
        }
        impl_->syncCoreQueueModel();

        // 既存のワーカースレッドがあれば待機
        if (impl_->workerThread_.joinable()) {
            impl_->workerThread_.join();
        }
        impl_->beginEncodeSessionCapture();

        // UI スレッドをブロックしないよう、ワーカースレッドで実行
        impl_->workerThread_ = std::thread([this]() {
            try {
                const int count = impl_->queueManager.jobCount();
                auto anyFailure = ArtifactCore::makeShared<std::atomic_bool>(false);
                std::unordered_set<int> completedJobs;
                std::unordered_set<int> failedJobs;
                std::vector<int> jobOrder;
                jobOrder.reserve(count);
                std::vector<bool> emitted(static_cast<size_t>(count), false);
                for (int orderIndex = 0; orderIndex < count; ++orderIndex) {
                    int selected = -1;
                    for (int candidate = 0; candidate < count; ++candidate) {
                        if (emitted[static_cast<size_t>(candidate)]) continue;
                        const auto candidateJob = impl_->queueManager.getJob(candidate);
                        bool prerequisitesEmitted = true;
                        for (const QString& dependency : candidateJob.dependsOn) {
                            for (int prerequisite = 0; prerequisite < count; ++prerequisite) {
                                if (!emitted[static_cast<size_t>(prerequisite)] &&
                                    impl_->queueManager.getJob(prerequisite).jobName == dependency) {
                                    prerequisitesEmitted = false;
                                    break;
                                }
                            }
                            if (!prerequisitesEmitted) break;
                        }
                        if (!prerequisitesEmitted) continue;
                        if (selected < 0 || candidateJob.priority >
                                impl_->queueManager.getJob(selected).priority) {
                            selected = candidate;
                        }
                    }
                    if (selected < 0) {
                        for (int candidate = 0; candidate < count; ++candidate) {
                            if (!emitted[static_cast<size_t>(candidate)]) {
                                selected = candidate;
                                break;
                            }
                        }
                    }
                    if (selected < 0) break;
                    emitted[static_cast<size_t>(selected)] = true;
                    jobOrder.push_back(selected);
                }
                for (const int i : jobOrder) {
                if (impl_->shutdownRequested_.load(std::memory_order_acquire)) break;

                const auto job = impl_->queueManager.getJob(i);
                if (impl_->selectiveRun_ &&
                    !impl_->selectiveJobIndices_.contains(i)) {
                    continue;
                }
                if (job.status != ArtifactRenderJob::Status::Rendering &&
                    job.status != ArtifactRenderJob::Status::Pending) {
                    continue;
                }

                bool dependenciesReady = true;
                bool dependencyFailed = false;
                QString dependencyFailureReason;
                for (const QString& dependency : job.dependsOn) {
                    bool completed = false;
                    bool found = false;
                    for (int candidate = 0; candidate < count; ++candidate) {
                        const auto dependencyJob = impl_->queueManager.getJob(candidate);
                        if (dependencyJob.jobName == dependency) {
                            found = true;
                            if (completedJobs.contains(candidate)
                                || dependencyJob.status == ArtifactRenderJob::Status::Completed) {
                                completed = true;
                            } else if (failedJobs.contains(candidate)
                                       || dependencyJob.status == ArtifactRenderJob::Status::Failed
                                       || dependencyJob.status == ArtifactRenderJob::Status::Canceled) {
                                dependencyFailed = true;
                                dependencyFailureReason = QStringLiteral(
                                    "Dependency '%1' did not complete").arg(dependency);
                            }
                            break;
                        }
                    }
                    if (!found) {
                        dependencyFailed = true;
                        dependencyFailureReason = QStringLiteral(
                            "Dependency '%1' was not found").arg(dependency);
                    }
                    if (!completed) {
                        dependenciesReady = false;
                        break;
                    }
                }
                if (dependencyFailed) {
                    QMetaObject::invokeMethod(this, [this, i, dependencyFailureReason, anyFailure]() {
                        anyFailure->store(true, std::memory_order_release);
                        impl_->queueManager.markJobFailed(i, dependencyFailureReason);
                    }, Qt::QueuedConnection);
                    continue;
                }
                if (!dependenciesReady) {
                    QMetaObject::invokeMethod(this, [this, i]() {
                        impl_->queueManager.setJobStatus(i, ArtifactRenderJob::Status::Pending);
                    }, Qt::QueuedConnection);
                    continue;
                }

                const auto preflight = preflightRenderQueueAt(i);
                if (preflight.hasErrors()) {
                    const QString reason = summarizePreflightDiagnostics(preflight);
                    QMetaObject::invokeMethod(this, [this, i, reason, anyFailure]() {
                        anyFailure->store(true, std::memory_order_release);
                        impl_->queueManager.markJobFailed(i, reason);
                    }, Qt::QueuedConnection);
                    continue;
                }

                QMetaObject::invokeMethod(this, [this, i]() {
                    impl_->queueManager.setJobStatus(i, ArtifactRenderJob::Status::Rendering);
                    impl_->queueManager.setJobProgress(i, 0);
                }, Qt::QueuedConnection);

                // 出力設定
                const QString outputPath = job.outputPath.trimmed();
                const QFileInfo outInfo(outputPath);
                QDir outDir = outInfo.dir();
                if (!outDir.exists()) outDir.mkpath(".");

                const QString ext = outInfo.suffix().toLower();
                const QString format = Artifact::deriveContainerFromJob(job);
                const bool isVideo = !isImageSequenceContainer(format) &&
                    (isVideoContainer(format) ||
                     ext == QStringLiteral("mp4") || ext == QStringLiteral("mov") ||
                     ext == QStringLiteral("avi") || ext == QStringLiteral("mkv") ||
                     ext == QStringLiteral("webm") || ext == QStringLiteral("wmv") ||
                     ext == QStringLiteral("gif") || ext == QStringLiteral("apng") ||
                     ext == QStringLiteral("webp"));
                const bool isHtmlPlayer = ext == QStringLiteral("html") ||
                    format == QStringLiteral("html") ||
                    job.codec.trimmed().toLower() == QStringLiteral("css");

                int startF = job.startFrame;
                int endF = job.endFrame;
                if (const auto rangeComposition = impl_->resolveComposition(job)) {
                    switch (job.frameRangeMode) {
                    case ArtifactRenderJob::FrameRangeMode::Composition: {
                        const auto range = rangeComposition->frameRange();
                        startF = static_cast<int>(range.startPosition().framePosition());
                        endF = static_cast<int>(range.endPosition().framePosition());
                        break;
                    }
                    case ArtifactRenderJob::FrameRangeMode::WorkArea: {
                        const auto range = rangeComposition->workAreaRange();
                        startF = static_cast<int>(range.startPosition().framePosition());
                        endF = static_cast<int>(range.endPosition().framePosition());
                        break;
                    }
                    case ArtifactRenderJob::FrameRangeMode::SingleFrame:
                        startF = static_cast<int>(rangeComposition->framePosition().framePosition());
                        endF = startF + 1;
                        break;
                    case ArtifactRenderJob::FrameRangeMode::Custom:
                    case ArtifactRenderJob::FrameRangeMode::SelectedFrames:
                        // SelectedFrames currently uses the persisted custom range;
                        // the timeline selection bridge can replace it later without
                        // changing the queue worker contract.
                        break;
                    }
                    const auto range = rangeComposition->frameRange();
                    const int rangeStart = static_cast<int>(
                        range.startPosition().framePosition());
                    const int rangeEnd = static_cast<int>(
                        range.endPosition().framePosition());
                    startF = std::clamp(startF, rangeStart, rangeEnd);
                    // Keep SingleFrame valid even when the current frame is
                    // the range's last frame (where the exclusive end can
                    // equal startF). Other modes retain their requested end.
                    const int minimumEnd = startF + 1;
                    const int maximumEnd = std::max(minimumEnd, rangeEnd);
                    endF = std::clamp(endF, minimumEnd, maximumEnd);
                }
                const int totalFrames = std::max(1, endF - startF);
                if (qEnvironmentVariableIsSet(
                        "ARTIFACT_UI_TEST_TEXT_ANIMATION_VIDEO")) {
                    qWarning() << "[TextAnimationVideoFixture] resolved render range"
                               << "job=" << i << "mode="
                               << static_cast<int>(job.frameRangeMode)
                               << "stored=" << job.startFrame << job.endFrame
                               << "resolved=" << startF << endF
                               << "total=" << totalFrames;
                    const QString reportPath = qEnvironmentVariable(
                        "ARTIFACT_UI_TEST_TEXT_ANIMATION_VIDEO_RANGE_REPORT").trimmed();
                    if (!reportPath.isEmpty()) {
                        QSaveFile reportFile(reportPath);
                        if (reportFile.open(QIODevice::WriteOnly)) {
                            const QJsonObject report{
                                {QStringLiteral("jobIndex"), i},
                                {QStringLiteral("mode"), static_cast<int>(job.frameRangeMode)},
                                {QStringLiteral("storedStart"), job.startFrame},
                                {QStringLiteral("storedEnd"), job.endFrame},
                                {QStringLiteral("resolvedStart"), startF},
                                {QStringLiteral("resolvedEnd"), endF},
                                {QStringLiteral("totalFrames"), totalFrames},
                            };
                            reportFile.write(QJsonDocument(report).toJson());
                            reportFile.commit();
                        }
                    }
                }
                ArtifactRenderJob effectiveJob = job;
                effectiveJob.startFrame = startF;
                effectiveJob.endFrame = endF;
                effectiveJob.frameRangeMode = ArtifactRenderJob::FrameRangeMode::Custom;

                const QString normalizedFormat = format.trimmed().toLower();
                if (isAudioContainer(normalizedFormat)) {
                    const auto audioComposition = impl_->resolveComposition(effectiveJob);
                    const QString targetAudioCodec =
                        audioCodecForContainer(normalizedFormat);
                    // Compressed containers are produced from a WAV mix, so the
                    // intermediate always goes through the native writer.
                    const bool needsTranscode = !targetAudioCodec.isEmpty();
                    const int audioBitDepth =
                        normalizeCodecName(effectiveJob.codec) ==
                            QStringLiteral("pcm_s24le") ? 24 : 16;
                    QString audioError;
                    bool audioSuccess = false;
                    QString wavPath = outputPath;
                    if (needsTranscode) {
                        wavPath = deriveAudioOnlyTempPath(outputPath);
                    }
                    if (audioComposition && audioComposition->hasAudio()) {
                        audioSuccess = exportCompositionAudioToWav(
                            audioComposition, startF, endF, wavPath, &audioError,
                            audioBitDepth);
                    } else {
                        const QString sourcePath = effectiveJob.audioSourcePath.trimmed();
                        const QFileInfo sourceInfo(sourcePath);
                        if (sourceInfo.isFile() && sourceInfo.suffix().compare(
                                QStringLiteral("wav"), Qt::CaseInsensitive) == 0) {
                            const QFileInfo destinationInfo(wavPath);
                            if (sourceInfo.absoluteFilePath() == destinationInfo.absoluteFilePath()) {
                                audioSuccess = true;
                            } else {
                                QFile::remove(wavPath);
                                audioSuccess = QFile::copy(sourcePath, wavPath);
                            }
                            if (!audioSuccess) {
                                audioError = QStringLiteral("Failed to copy WAV audio source");
                            }
                        } else {
                            audioError = QStringLiteral("No composition audio or WAV source is available");
                        }
                    }
                    if (audioSuccess && needsTranscode) {
                        const int transcodeBitrate =
                            effectiveJob.audioBitrateKbps > 0
                                ? effectiveJob.audioBitrateKbps * 1000
                                : 192000;
                        audioSuccess = ArtifactCore::FFmpegAudioEncoder::encodeAudio(
                            wavPath, outputPath, targetAudioCodec,
                            transcodeBitrate, effectiveJob.audioSampleRate);
                        if (!audioSuccess) {
                            audioError = QStringLiteral("Failed to encode %1 output")
                                             .arg(normalizedFormat);
                        }
                        QFile::remove(wavPath);
                    }
                    if (audioSuccess) {
                        completedJobs.insert(i);
                    } else {
                        failedJobs.insert(i);
                    }
                    QMetaObject::invokeMethod(this, [this, i, audioSuccess, audioError, anyFailure]() {
                        if (audioSuccess) {
                            impl_->queueManager.setJobProgress(i, 100);
                            impl_->queueManager.setJobCompleted(i);
                        } else {
                            anyFailure->store(true, std::memory_order_release);
                            impl_->queueManager.markJobFailed(
                                i, audioError.isEmpty()
                                    ? QStringLiteral("Audio export failed") : audioError);
                        }
                    }, Qt::QueuedConnection);
                    continue;
                }

                std::atomic<bool> success = true;
                std::atomic<int> framesRendered = 0;
                QString failureReason;
                QStringList htmlFrameFiles;
                if (isHtmlPlayer) {
                    htmlFrameFiles.reserve(totalFrames);
                }

                if (impl_->usesExternalRenderer(job)) {
                    const bool externalSuccess = impl_->runExternalRendererJob(
                        effectiveJob, i, &failureReason);
                    if (externalSuccess) {
                        completedJobs.insert(i);
                    } else {
                        failedJobs.insert(i);
                    }
                    QMetaObject::invokeMethod(this, [this, i, externalSuccess, failureReason, anyFailure]() {
                        if (externalSuccess) {
                            impl_->queueManager.setJobProgress(i, 100);
                            impl_->queueManager.setJobCompleted(i);
                        } else if (impl_->queueManager.getJob(i).status == ArtifactRenderJob::Status::Canceled) {
                            impl_->queueManager.setJobProgress(i, 0);
                        } else {
                            const QString reason = failureReason.trimmed().isEmpty()
                                ? QStringLiteral("External renderer failed")
                                : failureReason;
                            anyFailure->store(true, std::memory_order_release);
                            impl_->queueManager.markJobFailed(i, reason);
                        }
                    }, Qt::QueuedConnection);
                    continue;
                }

                const ArtifactCompositionPtr composition = impl_->resolveComposition(job);
                const ArtifactCompositionPtr renderComposition = impl_->cloneCompositionSnapshot(composition);
                const ArtifactCompositionPtr* compositionForRender =
                    renderComposition ? &renderComposition : &composition;
                if (!(*compositionForRender)) {
                    success.store(false, std::memory_order_relaxed);
                    failureReason = QStringLiteral("Failed to build render snapshot");
                }
                const bool hasCompositionAudio = (*compositionForRender) && (*compositionForRender)->hasAudio();
                const bool hasExternalAudioSource = QFileInfo(job.audioSourcePath.trimmed()).isFile();
                const bool wantsIntegratedRender = job.integratedRenderEnabled && (hasCompositionAudio || hasExternalAudioSource);
                const QString videoTargetPath = wantsIntegratedRender
                    ? deriveIntegratedVideoTempPath(outputPath)
                    : outputPath;
                const QString videoRenderPath = isVideo
                    ? deriveStagedVideoOutputPath(videoTargetPath)
                    : videoTargetPath;
                const QString muxOutputPath = wantsIntegratedRender
                    ? deriveStagedVideoOutputPath(outputPath)
                    : QString();
                const QString audioTempPath = hasCompositionAudio
                    ? deriveIntegratedAudioTempPath(outputPath)
                    : QString();
                QString audioSourcePathForMux;
                bool removeAudioTempFile = false;
                std::unique_ptr<IVideoEncodeBackend> videoBackend;
                if (isVideo) {
                    QString backendName;
                    ArtifactRenderJob backendJob = effectiveJob;
                    backendJob.outputPath = videoRenderPath;
                    videoBackend = createVideoEncodeBackend(backendJob, &backendName, &failureReason);
                    if (!videoBackend) {
                        qWarning() << "[RenderService] Failed to initialize video backend"
                                   << "job=" << i
                       << "backend=" << backendName
                       << "error=" << failureReason;
                        success.store(false, std::memory_order_relaxed);
                    } else {
                        qInfo() << "[RenderService] Video backend selected"
                                << "job=" << i
                                << "requested=" << job.encoderBackend
                                << "selected=" << backendName;
                    }
                }

                const auto requestedBackend = impl_->effectiveRenderBackendForJob(job);
                const auto effectiveOutputSize = [&job, &compositionForRender]() {
                    const QSize compositionSize = compositionForRender
                        ? (*compositionForRender)->effectiveCompositionSize()
                        : QSize(job.resolutionWidth, job.resolutionHeight);
                    const bool hasCrop = job.regionMode != ArtifactRenderJob::RegionMode::Full &&
                        job.cropW > 0 && job.cropH > 0;
                    const QRect compositionRect(QPoint(0, 0), compositionSize);
                    const QRect cropRect = QRect(job.cropX, job.cropY, job.cropW, job.cropH)
                        .intersected(compositionRect);
                    const int baseW = hasCrop && !cropRect.isEmpty()
                        ? cropRect.width() : compositionSize.width();
                    const int baseH = hasCrop && !cropRect.isEmpty()
                        ? cropRect.height() : compositionSize.height();
                    switch (job.resolutionPreset) {
                    case ArtifactRenderJob::ResolutionPreset::Composition:
                        return QSize(std::max(16, baseW), std::max(16, baseH));
                    case ArtifactRenderJob::ResolutionPreset::Half:
                        return QSize(std::max(16, baseW / 2),
                                     std::max(16, baseH / 2));
                    case ArtifactRenderJob::ResolutionPreset::Third:
                        return QSize(std::max(16, baseW / 3),
                                     std::max(16, baseH / 3));
                    case ArtifactRenderJob::ResolutionPreset::Quarter:
                        return QSize(std::max(16, baseW / 4),
                                     std::max(16, baseH / 4));
                    case ArtifactRenderJob::ResolutionPreset::Custom:
                        return QSize(std::max(16, job.resolutionWidth),
                                     std::max(16, job.resolutionHeight));
                    }
                    return QSize(std::max(16, job.resolutionWidth),
                                 std::max(16, job.resolutionHeight));
                };
                const QSize effectiveSize = effectiveOutputSize();
                // Propagate the resolved frame size so the video backend and
                // HTML player declare the same dimensions as the rendered PNGs.
                effectiveJob.resolutionWidth = effectiveSize.width();
                effectiveJob.resolutionHeight = effectiveSize.height();
                const bool requiresGeneratorGpu =
                    (*compositionForRender) &&
                    std::any_of(
                        (*compositionForRender)->allLayerRef().begin(),
                        (*compositionForRender)->allLayerRef().end(),
                        [](const ArtifactAbstractLayerPtr& layer) {
                            return layer &&
                                (layer->revealEnabled() || dynamic_cast<ArtifactProcedural3DLayer*>(layer.get()) != nullptr ||
                                 dynamic_cast<ArtifactFormParticleLayer*>(layer.get()) != nullptr);
                        });
                bool useGpuBackend = false;
                const bool isHevcMain10Video = isVideo &&
                    normalizeCodecName(job.codec) == QStringLiteral("h265") &&
                    job.codecProfile.trimmed().compare(
                        QStringLiteral("main10"), Qt::CaseInsensitive) == 0;
                const bool requestsFloatBeautyOutput = isHevcMain10Video &&
                    videoBackend && videoBackend->supportsFloatFrames();
                bool highPrecisionBeautyOutput = false;
                const auto initializeGpuRendererForJob =
                    [&](QString* rendererFailureReason) {
                    if (requestsFloatBeautyOutput) {
                        QString floatTargetFailure;
                        if (impl_->ensureGpuRendererInitialized(
                                effectiveSize.width(), effectiveSize.height(),
                                true, &floatTargetFailure)) {
                            highPrecisionBeautyOutput = true;
                            return true;
                        }
                        qWarning() << "[RenderQueue] Float32 output target unavailable;"
                                      " retrying with the SDR target"
                                   << "job=" << i
                                   << "reason=" << floatTargetFailure;
                    }
                    if (impl_->ensureGpuRendererInitialized(
                            effectiveSize.width(), effectiveSize.height(),
                            false, rendererFailureReason)) {
                        highPrecisionBeautyOutput = false;
                        return true;
                    }
                    return false;
                };
                if (success.load(std::memory_order_relaxed)) {
                    if (requestedBackend == Impl::RenderBackend::GPU ||
                        requiresGeneratorGpu) {
                        const char* requestedLabel = "gpu";
                        QString gpuFailureReason;
                        if (initializeGpuRendererForJob(&gpuFailureReason)) {
                            useGpuBackend = true;
                        } else {
                            if (requiresGeneratorGpu) {
                                success.store(false, std::memory_order_relaxed);
                                failureReason = QStringLiteral(
                                    "Reveal, Procedural 3D and Form layers require the GPU render path: %1")
                                                    .arg(gpuFailureReason);
                            } else {
                                qWarning() << "[RenderQueue] GPU backend unavailable, falling back to CPU"
                                           << "job=" << i
                                           << "requested=" << requestedLabel
                                           << "reason=" << gpuFailureReason;
                            }
                        }
                    } else if (requestedBackend == Impl::RenderBackend::Auto) {
                        QString gpuProbeReason;
                        if (initializeGpuRendererForJob(&gpuProbeReason)) {
                            useGpuBackend = true;
                        } else {
                            qInfo() << "[RenderQueue] Auto backend resolved to CPU"
                                    << "job=" << i
                                    << "reason=" << gpuProbeReason;
                        }
                    }
                }
                if (isHevcMain10Video && !highPrecisionBeautyOutput) {
                    qWarning() << "[RenderQueue] HEVC Main10 will encode 8-bit SDR render frames"
                               << "job=" << i
                               << "renderBackend=" << job.renderBackend
                               << "encoderBackend=" << job.encoderBackend;
                }

                QHash<QString, LayerSurfaceCacheEntry> gpuSurfaceCache;
                std::unique_ptr<GPUTextureCacheManager> gpuTextureCacheManager;
                if (useGpuBackend && success.load(std::memory_order_relaxed)) {
                    gpuTextureCacheManager = std::make_unique<GPUTextureCacheManager>();
                    gpuTextureCacheManager->setDevice(
                        impl_->gpuRenderer_->device(),
                        impl_->gpuRenderer_->immediateContext());
                }

                if (wantsIntegratedRender && hasCompositionAudio) {
                    QString audioError;
                    if (!exportCompositionAudioToWav(*compositionForRender, startF, endF, audioTempPath, &audioError)) {
                        qWarning() << "[RenderQueue] Failed to export composition audio:" << audioError;
                        if (hasExternalAudioSource) {
                            audioSourcePathForMux = job.audioSourcePath.trimmed();
                        } else {
                            success.store(false, std::memory_order_relaxed);
                            failureReason = audioError;
                        }
                    } else {
                        audioSourcePathForMux = audioTempPath;
                        removeAudioTempFile = true;
                    }
                } else if (wantsIntegratedRender && hasExternalAudioSource) {
                    audioSourcePathForMux = job.audioSourcePath.trimmed();
                }

                impl_->processFramesForJob(
                    this,
                    i,
                    job,
                    *compositionForRender,
                    useGpuBackend,
                    isVideo,
                    highPrecisionBeautyOutput,
                    isHtmlPlayer,
                    videoRenderPath,
                    outDir,
                    outInfo,
                    videoBackend.get(),
                    gpuSurfaceCache,
                    gpuTextureCacheManager.get(),
                    htmlFrameFiles,
                    startF,
                    endF,
                    totalFrames,
                    ext,
                    success,
                    failureReason);

                // 終了処理
                if (videoBackend) {
                    QString finalizeError;
                    if (!videoBackend->close(&finalizeError) &&
                        success.load(std::memory_order_relaxed)) {
                        success.store(false, std::memory_order_relaxed);
                        failureReason = finalizeError.trimmed().isEmpty()
                            ? QStringLiteral("Video encoder finalization failed")
                            : finalizeError;
                    }
                }

                if (success.load(std::memory_order_relaxed) && isHtmlPlayer) {
                    const double htmlDuration =
                        std::max(1.0, static_cast<double>(htmlFrameFiles.size()) /
                                           std::max(1.0, job.frameRate));
                    const QString html = ArtifactCore::HtmlPlayerWriter::generateFrameSequencePlayer(
                        job.compositionName,
                        QSize(effectiveJob.resolutionWidth,
                              effectiveJob.resolutionHeight),
                        htmlFrameFiles,
                        htmlDuration);
                    QFile htmlFile(outputPath);
                    if (!htmlFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
                        success.store(false, std::memory_order_relaxed);
                        failureReason = QStringLiteral("Failed to write HTML export file");
                    } else {
                        QTextStream stream(&htmlFile);
                        stream << html;
                        htmlFile.close();
                    }
                }

                if (success.load(std::memory_order_relaxed) && wantsIntegratedRender && !audioSourcePathForMux.isEmpty()) {
                    const QString audioCodec = job.audioCodec.trimmed().isEmpty()
                        ? QStringLiteral("aac")
                        : job.audioCodec.trimmed();
                    const int audioBitrate = std::max(32, job.audioBitrateKbps) * 1000;
                    const int outputAudioChannels =
                        job.audioChannelMode == QStringLiteral("mono") ? 1
                        : job.audioChannelMode == QStringLiteral("stereo") ? 2
                        : job.audioChannelMode == QStringLiteral("5.1") ? 6
                        : job.audioChannelMode == QStringLiteral("7.1") ? 8
                        : job.audioChannelMode == QStringLiteral("7.1.4") ? 12
                        : 0;
                    if (!ArtifactCore::FFmpegAudioEncoder::muxAudioWithVideo(
                            videoRenderPath,
                            audioSourcePathForMux,
                            muxOutputPath,
                            audioCodec,
                            audioBitrate,
                            outputAudioChannels,
                            job.audioSampleRate)) {
                        success.store(false, std::memory_order_relaxed);
                        ArtifactCore::FFmpegAudioEncoder audioDiagnostics;
                        const QString muxError = audioDiagnostics.lastError();
                        failureReason = muxError.trimmed().isEmpty()
                            ? QStringLiteral("Audio mux failed")
                            : QStringLiteral("Audio mux failed: %1").arg(muxError);
                        qWarning() << "[EncodeSession][AudioMux] failed"
                                   << "video=" << videoRenderPath
                                   << "audio=" << audioSourcePathForMux
                                   << "output=" << outputPath
                                   << "codec=" << audioCodec
                                   << "channels=" << outputAudioChannels
                                   << "sampleRate=" << job.audioSampleRate
                                   << "reason=" << failureReason;
                    } else {
                        QString promotionError;
                        if (!promoteStagedVideoOutput(
                                muxOutputPath,
                                outputPath,
                                job.autoVersionOutput,
                                &promotionError)) {
                            success.store(false, std::memory_order_relaxed);
                            failureReason = promotionError;
                            qWarning() << "[EncodeSession][AudioMux] could not promote completed output"
                                       << "staged=" << muxOutputPath
                                       << "output=" << outputPath
                                       << "reason=" << failureReason;
                        } else {
                            removeStagedVideoOutput(videoRenderPath, "after-mux-promotion");
                        }
                    }
                }

                if (success.load(std::memory_order_relaxed) && isVideo &&
                    !(wantsIntegratedRender && !audioSourcePathForMux.isEmpty())) {
                    QString promotionError;
                    if (!promoteStagedVideoOutput(
                            videoRenderPath,
                            outputPath,
                            job.autoVersionOutput,
                            &promotionError)) {
                        success.store(false, std::memory_order_relaxed);
                        failureReason = promotionError;
                        qWarning() << "[RenderQueue] could not promote completed video"
                                   << "staged=" << videoRenderPath
                                   << "output=" << outputPath
                                   << "reason=" << failureReason;
                    }
                }

                if (!success.load(std::memory_order_relaxed)) {
                    if (isVideo) {
                        removeStagedVideoOutput(videoRenderPath, "failed-job-cleanup");
                    }
                    if (!muxOutputPath.isEmpty()) {
                        removeStagedVideoOutput(muxOutputPath, "failed-mux-cleanup");
                    }
                }

                if (removeAudioTempFile) {
                    QFile::remove(audioTempPath);
                }

                QMetaObject::invokeMethod(this, [this, i, success_val = success.load(), failureReason, anyFailure]() {
                    if (success_val) {
                        qInfo() << "[EncodeSession][Job] completed"
                                << "index=" << i;
                        impl_->queueManager.setJobProgress(i, 100);
                        impl_->queueManager.setJobCompleted(i);
                    } else {
                        const QString reason = failureReason.trimmed().isEmpty()
                            ? QStringLiteral("Render interrupted or failed")
                            : failureReason;
                        qWarning() << "[EncodeSession][Job] failed"
                                   << "index=" << i
                                   << "reason=" << reason;
                        anyFailure->store(true, std::memory_order_release);
                        impl_->queueManager.markJobFailed(i, reason);
                    }
                }, Qt::QueuedConnection);
                if (success.load(std::memory_order_relaxed)) {
                    completedJobs.insert(i);
                } else {
                    failedJobs.insert(i);
                }
            }

            QMetaObject::invokeMethod(this, [this, anyFailure]() {
                impl_->isRendering_.store(false, std::memory_order_release);
                impl_->finishEncodeSessionCapture(
                    anyFailure->load(std::memory_order_acquire)
                        ? QStringLiteral("completed-with-failures")
                        : (impl_->shutdownRequested_.load(std::memory_order_acquire)
                               ? QStringLiteral("cancelled")
                               : QStringLiteral("completed")));
                impl_->selectiveJobIndices_.clear();
                impl_->selectiveRun_ = false;
                if (impl_->allJobsCompleted) impl_->allJobsCompleted();
                impl_->publishServiceEvent(RenderQueueServiceChangedEvent{
                    RenderQueueServiceChangeKind::AllJobsCompleted});
            }, Qt::QueuedConnection);

            } catch (const std::exception& ex) {
                qCritical() << "[RenderService] Worker thread exception:" << ex.what();
                const QString exceptionText = QString::fromUtf8(ex.what());
                QMetaObject::invokeMethod(this, [this, exceptionText]() {
                    impl_->isRendering_.store(false, std::memory_order_release);
                    impl_->finishEncodeSessionCapture(
                        QStringLiteral("worker-exception: %1").arg(exceptionText));
                }, Qt::QueuedConnection);
            } catch (...) {
                qCritical() << "[RenderService] Worker thread unknown exception";
                QMetaObject::invokeMethod(this, [this]() {
                    impl_->isRendering_.store(false, std::memory_order_release);
                    impl_->finishEncodeSessionCapture(
                        QStringLiteral("worker-unknown-exception"));
                }, Qt::QueuedConnection);
            }
        });

        ArtifactCore::RendererQueueManager::instance().startRendering();
    }

    void ArtifactRenderQueueService::pauseAllJobs() {
        impl_->queueManager.pauseAllJobs();
        impl_->shutdownRequested_.store(true, std::memory_order_release);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::cancelAllJobs() {
        impl_->queueManager.cancelAllJobs();
        impl_->shutdownRequested_.store(true, std::memory_order_release);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobCount() const {
        return impl_->queueManager.jobCount();
    }

    int ArtifactRenderQueueService::getTotalProgress() const {
        return impl_->queueManager.getTotalProgress();
    }

    // シグナルセッターメソッド
    void ArtifactRenderQueueService::setJobAddedCallback(std::function<void(int)> callback) {
        impl_->jobAdded = callback;
    }

    void ArtifactRenderQueueService::setJobRemovedCallback(std::function<void(int)> callback) {
        impl_->jobRemoved = callback;
    }

    void ArtifactRenderQueueService::setJobUpdatedCallback(std::function<void(int)> callback) {
        impl_->jobUpdated = callback;
    }

    void ArtifactRenderQueueService::setJobProgressChangedCallback(std::function<void(int, int)> callback) {
        impl_->jobProgressChanged = callback;
    }

    void ArtifactRenderQueueService::setJobStatusChangedCallback(std::function<void(int, int)> callback) {
        impl_->jobStatusChangedForUi = callback;
    }

    void ArtifactRenderQueueService::setAllJobsCompletedCallback(std::function<void()> callback) {
        impl_->allJobsCompleted = callback;
    }

    void ArtifactRenderQueueService::setAllJobsRemovedCallback(std::function<void()> callback) {
        impl_->allJobsRemoved = callback;
    }

    void ArtifactRenderQueueService::setQueueReorderedCallback(std::function<void(int, int)> callback) {
        impl_->queueReordered = callback;
    }

    QJsonArray ArtifactRenderQueueService::toJson() const {
        QJsonArray arr;
        const int count = impl_->queueManager.jobCount();
        for (int i = 0; i < count; ++i) {
            arr.append(renderQueueJobToJson(impl_->queueManager.getJob(i)));
        }
        return arr;
    }

    QJsonArray ArtifactRenderQueueService::completedJobHistory() const {
        return impl_->completedHistoryJson(true);
    }

    bool ArtifactRenderQueueService::exportQueueJson(const QString& filePath) const {
        const QString path = filePath.trimmed();
        if (path.isEmpty()) return false;
        const QFileInfo info(path);
        if (!QDir().mkpath(info.absolutePath())) return false;
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
        const QJsonObject root{
            {QStringLiteral("version"), 1},
            {QStringLiteral("jobs"), toJson()},
            {QStringLiteral("history"), completedJobHistory()}
        };
        if (file.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) < 0) {
            file.cancelWriting();
            return false;
        }
        return file.commit();
    }

    bool ArtifactRenderQueueService::importQueueJson(const QString& filePath) {
        const QString path = filePath.trimmed();
        if (path.isEmpty()) return false;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return false;
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) return false;
        const QJsonValue jobs = document.object().value(QStringLiteral("jobs"));
        if (!jobs.isArray()) return false;
        fromJson(jobs.toArray());
        const QJsonValue history = document.object().value(QStringLiteral("history"));
        if (history.isArray()) {
            impl_->restoreCompletedHistory(history.toArray());
            impl_->markCompletedHistoryChanged();
        }
        impl_->persistCompletedHistoryState();
        impl_->persistQueueState();
        return true;
    }

    void ArtifactRenderQueueService::clearCompletedJobHistory() {
        impl_->completedHistory.clear();
        impl_->markCompletedHistoryChanged();
        impl_->persistCompletedHistoryState();
        impl_->persistQueueState();
    }

    bool ArtifactRenderQueueService::requeueCompletedHistoryAt(int historyIndex) {
        if (historyIndex < 0 || historyIndex >= impl_->completedHistory.size()) return false;
        ArtifactRenderJob job = impl_->completedHistory.at(historyIndex).job;
        job.status = ArtifactRenderJob::Status::Pending;
        job.progress = 0;
        job.errorMessage.clear();
        const QString baseName = job.jobName.trimmed().isEmpty()
            ? job.compositionName.trimmed() : job.jobName.trimmed();
        job.jobName = baseName + QStringLiteral(" / Requeue");
        impl_->queueManager.addJob(job);
        impl_->syncCoreQueueModel();
        return true;
    }

    void ArtifactRenderQueueService::fromJson(const QJsonArray& arr) {
        impl_->queueManager.removeAllJobs();
        constexpr qsizetype kMaxRestoredJobs = 10000;
        qsizetype restoredJobs = 0;
        for (const auto& value : arr) {
            if (restoredJobs >= kMaxRestoredJobs) break;
            if (!value.isObject()) continue;

            ArtifactRenderJob job = renderQueueJobFromJson(value.toObject());
            // A process cannot safely restore an in-flight render thread. Queue
            // imports also restart completed/failed jobs in a pending state.
            job.status = ArtifactRenderJob::Status::Pending;
            job.progress = 0;
            impl_->queueManager.addJob(job);
            ++restoredJobs;
        }
    }

    void ArtifactRenderQueueService::clearQueueForLoad() {
        impl_->queueManager.removeAllJobs();
    }

    int ArtifactRenderQueueService::addAllCompositions()
    {
        auto& pm = ArtifactProjectManager::getInstance();
        const auto items = pm.projectItems();
        int added = 0;
        QString desktop = QStandardPaths::writableLocation(
            QStandardPaths::DesktopLocation);
        if (desktop.trimmed().isEmpty()) desktop = QDir::homePath();
        const QString timestamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));

        for (const auto* item : items) {
            if (!item || item->type() != eProjectItemType::Composition) continue;
            const auto* compItem = static_cast<const CompositionItem*>(item);
            if (compItem->compositionId == ArtifactCore::CompositionID::Nil()) continue;

            const auto found = pm.findComposition(compItem->compositionId);
            if (!found.success) continue;
            auto comp = found.ptr.lock();
            if (!comp) continue;

            const auto& settings = comp->settings();
            ArtifactRenderJob job;
            job.compositionId = compItem->compositionId;
            job.compositionName = item->name.toQString();
            job.outputFormat = QStringLiteral("MP4");
            job.codec = QStringLiteral("H.264");
            job.codecProfile = QStringLiteral("high");
            job.encoderBackend = QStringLiteral("auto");
            job.renderBackend = QStringLiteral("auto");
            job.resolutionWidth = settings.compositionSize().width();
            job.resolutionHeight = settings.compositionSize().height();
            job.frameRate = comp->frameRate().framerate();
            job.bitrate = 8000;
            const auto range = effectiveRenderRangeForComposition(comp);
            job.startFrame = std::max(0, range.startFrame);
            job.endFrame = std::max(job.startFrame + 1, range.endFrame);

            const QString safeName = item->name.toQString().trimmed().isEmpty()
                ? QStringLiteral("Composition_%1").arg(added + 1)
                : item->name.toQString().trimmed();
            job.outputPath = QDir(desktop).filePath(
                QStringLiteral("%1_%2.mp4").arg(safeName, timestamp));

            impl_->queueManager.addJob(job);
            ++added;
        }
        return added;
    }

    int ArtifactRenderQueueService::addCompositions(const QList<ArtifactCore::CompositionID>& compIds)
    {
        auto& pm = ArtifactProjectManager::getInstance();
        int added = 0;
        QString desktop = QStandardPaths::writableLocation(
            QStandardPaths::DesktopLocation);
        if (desktop.trimmed().isEmpty()) desktop = QDir::homePath();
        const QString timestamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));

        for (const auto& compId : compIds) {
            if (compId == ArtifactCore::CompositionID::Nil()) continue;
            const auto found = pm.findComposition(compId);
            if (!found.success) continue;
            auto comp = found.ptr.lock();
            if (!comp) continue;

            const auto& settings = comp->settings();
            ArtifactRenderJob job;
            job.compositionId = compId;
            job.compositionName = comp->settings().compositionName().toQString();
            job.outputFormat = QStringLiteral("MP4");
            job.codec = QStringLiteral("H.264");
            job.codecProfile = QStringLiteral("high");
            job.encoderBackend = QStringLiteral("auto");
            job.renderBackend = QStringLiteral("auto");
            job.resolutionWidth = settings.compositionSize().width();
            job.resolutionHeight = settings.compositionSize().height();
            job.frameRate = comp->frameRate().framerate();
            job.bitrate = 8000;
            const auto range = effectiveRenderRangeForComposition(comp);
            job.startFrame = std::max(0, range.startFrame);
            job.endFrame = std::max(job.startFrame + 1, range.endFrame);

            const QString safeName = job.compositionName.trimmed().isEmpty()
                ? QStringLiteral("Composition_%1").arg(added + 1)
                : job.compositionName.trimmed();
            job.outputPath = QDir(desktop).filePath(
                QStringLiteral("%1_%2.mp4").arg(safeName, timestamp));

            impl_->queueManager.addJob(job);
            ++added;
        }
        return added;
    }

    QImage ArtifactRenderQueueService::lastRenderedFrame() const {
        ArtifactCore::TraceLockScope traceLock(QStringLiteral("ArtifactRenderQueueService::previewMutex_"));
        std::lock_guard<std::mutex> lock(impl_->previewMutex_);
        impl_->previewUpdatePending_.store(false, std::memory_order_release);
        return impl_->lastPreviewFrame_;
    }

    int ArtifactRenderQueueService::lastRenderedFrameNumber() const {
        ArtifactCore::TraceLockScope traceLock(QStringLiteral("ArtifactRenderQueueService::previewMutex_"));
        std::lock_guard<std::mutex> lock(impl_->previewMutex_);
        return impl_->lastPreviewFrameNumber_;
    }

    int ArtifactRenderQueueService::lastRenderedJobIndex() const {
        ArtifactCore::TraceLockScope traceLock(QStringLiteral("ArtifactRenderQueueService::previewMutex_"));
        std::lock_guard<std::mutex> lock(impl_->previewMutex_);
        return impl_->lastPreviewJobIndex_;
    }

    void ArtifactRenderQueueService::setRenderBackend(RenderBackend backend) {
        impl_->renderBackend_ = static_cast<Impl::RenderBackend>(backend);
    }

    ArtifactRenderQueueService::RenderBackend ArtifactRenderQueueService::renderBackend() const {
        return static_cast<RenderBackend>(impl_->renderBackend_);
    }

    void ArtifactRenderQueueService::setTileRenderMode(TileRenderMode mode) {
        impl_->tileRenderMode_ = mode;
    }

    ArtifactRenderQueueService::TileRenderMode ArtifactRenderQueueService::tileRenderMode() const {
        return impl_->tileRenderMode_;
    }

    void ArtifactRenderQueueService::setTileSize(int pixels) {
        impl_->tileSize_ = std::max(64, pixels);
    }

    int ArtifactRenderQueueService::tileSize() const {
        return impl_->tileSize_;
    }

    ArtifactCore::FrameDebugSnapshot ArtifactRenderQueueService::frameDebugSnapshot() const {
        struct TraceScopeGuard {
            ArtifactCore::TraceScopeRecord scope;
            QElapsedTimer timer;
            TraceScopeGuard() {
                scope.name = QStringLiteral("ArtifactRenderQueueService::frameDebugSnapshot");
                scope.domain = ArtifactCore::TraceDomain::Event;
                timer.start();
            }
            ~TraceScopeGuard() {
                scope.endNs = timer.nsecsElapsed();
                if (scope.endNs <= scope.startNs) {
                    scope.endNs = scope.startNs + 1;
                }
                ArtifactCore::TraceRecorder::instance().recordScope(scope);
            }
        } traceGuard;

        ArtifactCore::FrameDebugSnapshot snapshot;
        snapshot.frame = ArtifactCore::FramePosition(lastRenderedFrameNumber());
        snapshot.timestampMs = static_cast<std::int64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count());
        snapshot.compositionName = QStringLiteral("<render-queue>");
        snapshot.selectedLayerName = QStringLiteral("<none>");
        snapshot.renderLastFrameMs = 0.0;
        snapshot.renderAverageFrameMs = 0.0;
        snapshot.renderBackend = [this]() {
            switch (renderBackend()) {
            case RenderBackend::CPU: return QStringLiteral("cpu");
            case RenderBackend::GPU: return QStringLiteral("gpu");
            case RenderBackend::Auto:
            default: return QStringLiteral("auto");
            }
        }();
        snapshot.playbackState = QStringLiteral("stopped");
        snapshot.compareMode = ArtifactCore::FrameDebugCompareMode::Disabled;

        const int totalJobs = jobCount();
        for (int i = 0; i < totalJobs; ++i) {
            const QString status = jobStatusAt(i);
            if (status.contains(QStringLiteral("fail"), Qt::CaseInsensitive) ||
                status.contains(QStringLiteral("error"), Qt::CaseInsensitive)) {
                snapshot.failed = true;
                snapshot.failureReason = jobErrorMessageAt(i);
                break;
            }
        }
        ArtifactCore::TraceRecorder::instance().recordFrameDebugSnapshot(snapshot);
        return snapshot;
    }

    const ArtifactCore::SessionLedger& ArtifactRenderQueueService::sessionLedger() const {
        return impl_->sessionLedger_;
    }

    ArtifactCore::SessionLedger& ArtifactRenderQueueService::sessionLedger() {
        return impl_->sessionLedger_;
    }

    void ArtifactRenderQueueService::setFarmWorkerCount(int count) {
        impl_->farmWorkerCount_ = std::max(0, count);
        ArtifactCore::ArtifactAppSettings::instance()->setFarmWorkerCount(impl_->farmWorkerCount_);
    }

    int ArtifactRenderQueueService::farmWorkerCount() const {
        return impl_->farmWorkerCount_;
    }

    void ArtifactRenderQueueService::setFarmEnabled(bool enabled) {
        impl_->farmEnabled_ = enabled;
        ArtifactCore::ArtifactAppSettings::instance()->setFarmEnabled(impl_->farmEnabled_);
    }

    bool ArtifactRenderQueueService::farmEnabled() const {
        return impl_->farmEnabled_;
    }

    void ArtifactRenderQueueService::setFarmRetryPolicy(const ArtifactCore::RetryPolicy& policy) {
        impl_->farmRetryPolicy_ = policy;
        auto* as = ArtifactCore::ArtifactAppSettings::instance();
        as->setFarmRetryMaxAttempts(impl_->farmRetryPolicy_.maxAttempts);
        as->setFarmRetryInitialBackoffMs(impl_->farmRetryPolicy_.initialBackoffMs);
        as->setFarmRetryMaxBackoffMs(impl_->farmRetryPolicy_.maxBackoffMs);
    }

    ArtifactCore::RetryPolicy ArtifactRenderQueueService::farmRetryPolicy() const {
        return impl_->farmRetryPolicy_;
    }

    // -- Phase 4: RPC Server --

    void ArtifactRenderQueueService::startFarmRpcServer(unsigned short port) {
        impl_->farmRpcPort_ = port;
        ArtifactCore::ArtifactAppSettings::instance()->setFarmRpcPort(port);
        ArtifactCore::RenderFarmMaster::instance().startRpcServer(port);
    }

    void ArtifactRenderQueueService::stopFarmRpcServer() {
        ArtifactCore::RenderFarmMaster::instance().stopRpcServer();
    }

    bool ArtifactRenderQueueService::isFarmRpcServerRunning() const {
        return ArtifactCore::RenderFarmMaster::instance().isRpcServerRunning();
    }

    QJsonObject ArtifactRenderQueueService::farmProgressSnapshot() const {
        const auto progress = ArtifactCore::RenderFarmMaster::instance().overallProgress();
        return QJsonObject{
            {QStringLiteral("completedFrames"), progress.completedFrames.load()},
            {QStringLiteral("failedFrames"), progress.failedFrames.load()},
            {QStringLiteral("totalFrames"), progress.totalFrames},
            {QStringLiteral("elapsedMs"), progress.elapsedMs},
            {QStringLiteral("estimatedRemainingMs"), progress.estimatedRemainingMs}
        };
    }

    void ArtifactRenderQueueService::setFarmRpcAuthToken(const QString& token) {
        ArtifactCore::RenderFarmMaster::instance().setRpcAuthToken(token.trimmed());
    }

    bool ArtifactRenderQueueService::setFarmRpcTlsCertificateFiles(
        const QString& certificateFile, const QString& privateKeyFile) {
        return ArtifactCore::RenderFarmMaster::instance().setRpcTlsCertificateFiles(
            certificateFile, privateKeyFile);
    }

    bool ArtifactRenderQueueService::setFarmWorkerMaintenance(
        const QString& workerId, bool maintenance) {
        return ArtifactCore::RenderFarmMaster::instance().setRemoteWorkerMaintenance(
            workerId.trimmed(), maintenance);
    }

    bool ArtifactRenderQueueService::startFarmHttpApi(unsigned short port) {
        return ArtifactCore::RenderFarmMaster::instance().startHttpApi(port);
    }

    void ArtifactRenderQueueService::stopFarmHttpApi() {
        ArtifactCore::RenderFarmMaster::instance().stopHttpApi();
    }

    bool ArtifactRenderQueueService::isFarmHttpApiRunning() const {
        return ArtifactCore::RenderFarmMaster::instance().isHttpApiRunning();
    }

    unsigned short ArtifactRenderQueueService::farmHttpApiPort() const {
        return ArtifactCore::RenderFarmMaster::instance().httpApiPort();
    }

    void ArtifactRenderQueueService::setFarmAllowRemoteWorkers(bool allow) {
        impl_->farmAllowRemote_ = allow;
        ArtifactCore::ArtifactAppSettings::instance()->setFarmAllowRemote(allow);
        ArtifactCore::RenderFarmMaster::instance().setAllowRemoteWorkers(allow);
    }

    bool ArtifactRenderQueueService::farmAllowRemoteWorkers() const {
        return impl_->farmAllowRemote_;
    }

    QJsonArray ArtifactRenderQueueService::farmWorkerSnapshot() const {
        return ArtifactCore::RenderFarmMaster::instance().remoteWorkerSnapshot();
    }

}
