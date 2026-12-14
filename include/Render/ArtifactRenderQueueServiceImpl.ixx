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


export module Artifact.Render.Queue.Service.Impl;

import Core.Diagnostics.ProjectDiagnostic;

import Utils.Id;
import Artifact.Render.Pipeline;
import Graphics.LayerBlendPipeline;
import Image.ImageF32x4_RGBA;
import Color.Float;
import Artifact.Layer.Abstract;

import Memory.SharedPtr;
import Artifact.Event.Effects.Types;




import Artifact.Render.Queue.Encoder;
import Artifact.Render.Queue.Job;
import Image.Cryptomatte.Image;
import Image.DeepImageBuffer;
import Artifact.Render.SoftwareCompositor;
import Artifact.Render.IRenderer;
import Artifact.Render.CompositionViewDrawing;
import Artifact.Render.GPUTextureCacheManager;
import Core.Diagnostics.SessionLedger;
import Encoder.FFmpegEncoder;
import Image.ExportOptions;
import Artifact.Composition.Abstract;
import Artifact.Render.MotionBlurPass;
import Artifact.Layer.Image;
import Artifact.Layer.Composition;
import Artifact.Layer.Svg;
import Artifact.Layer.Text;
import Artifact.Layer.Video;
import Artifact.Layers.SolidImage;
import Artifact.Layer.Shape;
import Artifact.Layer.Particle;
import Artifact.Layers.Model3D;
import Artifact.Layer.MpmSand2D;
import Artifact.Layer.Camera;
import Core.Camera;
import Artifact.Layer.Light;
import Core.Light;
import Render.Farm.Types;
import Memory.SharedPtr;

export namespace Artifact {

    using ArtifactCompositionPtr = ArtifactCore::SharedPtr<ArtifactAbstractComposition>;

        using RendererChannel = ArtifactIRenderer::ChannelType;

enum class TileRenderMode { FullFrame, Tiled };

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

    struct OutputFramePatternMarker {
        int position = -1;
        int length = 0;
    };

    QImage resolveProjectRenderInputImage(const ArtifactCore::Id& projectItemId, const std::int64_t frameNumber);
    QString resolveFfmpegExePath();
    QString rendererChannelKey(RendererChannel channel);
    std::optional<RendererChannel> rendererChannelFromKey(const QString& key);
    QStringList missingRequestedMultiChannelChannels( const ArtifactRenderJob& job, const ArtifactCore::MultiChannelImage& image);
    ArtifactCore::DeepImageBuffer deepImageFromResolvedChannels( const ArtifactCore::MultiChannelImage& image);
    QStringList defaultMultiChannelExportChannelKeys();
    QStringList sanitizeMultiChannelExportChannelKeys(const QStringList& requestedChannels);
    bool requestedMultiChannelContains(const ArtifactRenderJob& job, const QString& channelName);
    void populateCryptomatteDraftAttributes( const ArtifactRenderJob& job, const ArtifactCompositionPtr& composition, ArtifactCore::ImageExportOptions& options);
    void configureRendererChannelsForRenderQueueJob( ArtifactIRenderer& renderer, const ArtifactRenderJob& job);
    OutputFramePatternMarker firstOutputFramePatternMarker( const QString& fileName);
    QString sequenceFramePath(const QString& outputPath, int frameNumber, int framePadding, const QString& frameExtension);
    QString outputSequenceReservationKey(const QString& outputPath, const QString& frameExtension);
    bool outputPathExists(const QString& outputPath, bool imageSequence, const QString& frameExtension);
    QString outputPathReservationKey(const QString& outputPath);
    bool isImageSequenceOutput(const ArtifactRenderJob& job);
    QString outputSequenceExtension(const ArtifactRenderJob& job);
    QString outputPathReservationKey(const ArtifactRenderJob& job);
    QString outputVersionBaseName(const QString& fileName, int patternPosition = -1);
    int firstOutputVersion(const QString& fileName, int patternPosition = -1);
    QString versionedOutputCandidate(const QString& outputPath, qint64 version, bool imageSequence);
    bool resolveOutputPath(const ArtifactRenderJob& job, bool autoVersionOutput, const QSet<QString>& reservedOutputs, QString* resolvedPath, QString* errorMessage);
    QJsonObject renderQueueJobToJson(const ArtifactRenderJob& job);
    ArtifactRenderJob renderQueueJobFromJson(const QJsonObject& obj);
    bool isValidCompletedHistoryJobJson(const QJsonObject& jobJson);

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
        void addJob(const ArtifactRenderJob& job);

        void removeJob(int index);

        void removeAllJobs();

        void moveJob(int fromIndex, int toIndex);

        void startRendering(int index);

        void pauseRendering(int index);

        void cancelRendering(int index);

        void startAllJobs();

        void setJobStatus(int index, ArtifactRenderJob::Status status);

        void setJobProgress(int index, int progress);

        void setJobCompleted(int index);

        void markJobFailed(int index, const QString& message);

        void setJobOutputPath(int index, const QString& outputPath);

        bool jobFrameRangeAt(int index, int* startFrame, int* endFrame) const;

        void setJobFrameRange(int index, int startFrame, int endFrame);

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

        bool jobIntegratedRenderEnabledAt(int index) const;

        void setJobIntegratedRenderEnabled(int index, bool enabled);

        bool jobMultiChannelEnabledAt(int index) const;

        void setJobMultiChannelEnabled(int index, bool enabled);

        QStringList jobMultiChannelChannelsAt(int index) const;

        void setJobMultiChannelChannels(int index, const QStringList& channels);

        bool jobDeepExportEnabledAt(int index) const;

        void setJobDeepExportEnabled(int index, bool enabled);

        int jobFramePaddingAt(int index) const;

        void setJobFramePadding(int index, int padding);

        long long jobStartTimeCodeFrameAt(int index) const;

        bool jobDropFrameAt(int index) const;

        void setJobTimeCode(int index, long long startTimeCodeFrame, bool dropFrame);

        int jobBitDepthAt(int index) const;

        void setJobBitDepth(int index, int bitDepth);

        QString jobExrCompressionAt(int index) const;

        void setJobExrCompression(int index, const QString& compression);

        ArtifactRenderJob::RateControlMode jobRateControlModeAt(int index) const;

        void setJobRateControlMode(int index, ArtifactRenderJob::RateControlMode mode);

        int jobCrfAt(int index) const;

        void setJobCrf(int index, int crf);

        QString jobAlphaStateAt(int index) const;

        void setJobAlphaState(int index, const QString& state);

        QString jobAudioSourcePathAt(int index) const;

        void setJobAudioSourcePath(int index, const QString& path);

        QString jobAudioCodecAt(int index) const;

        void setJobAudioCodec(int index, const QString& codec);

        int jobAudioBitrateKbpsAt(int index) const;

        void setJobAudioBitrateKbps(int index, int bitrateKbps);

        QString jobAudioChannelModeAt(int index) const;

        void setJobAudioChannelMode(int index, const QString& mode);

        int jobAudioSampleRateAt(int index) const;

        void setJobAudioSampleRate(int index, int sampleRate);

        void updateJob(int index, const ArtifactRenderJob& job);

        void pauseAllJobs();

        void cancelAllJobs();

        ArtifactRenderJob getJob(int index) const;

        QString jobCompositionNameAt(int index) const;

        QString jobNameAt(int index) const;

        void setJobName(int index, const QString& name);

        int jobPriorityAt(int index) const;

        void setJobPriority(int index, int priority);

        int jobTimeoutMsAt(int index) const;

        void setJobTimeoutMs(int index, int timeoutMs);

        int jobFrameTimeoutMsAt(int index) const;

        void setJobFrameTimeoutMs(int index, int timeoutMs);

        QStringList jobDependenciesAt(int index) const;

        QString jobWorkerPoolAt(int index) const;

        void setJobWorkerPool(int index, const QString& pool);

        QJsonObject jobWorkerRequirementsAt(int index) const;

        void setJobWorkerRequirements(int index, const QJsonObject& requirements);

        void setJobDependencies(int index, const QStringList& dependencies);

        QString jobStatusAt(int index) const;

        QString jobOutputPathAt(int index) const;

        int jobProgressAt(int index) const;

        QString jobErrorMessageAt(int index) const;

        bool jobOverlayTransformAt(int index, float* offsetX, float* offsetY, float* scale, float* rotationDeg) const;

        void setJobOverlayTransform(int index, float offsetX, float offsetY, float scale, float rotationDeg);

        bool resetJobForRerun(int index);

        int resetCompletedAndFailedJobsForRerun();

        int countJobsForComposition(const ArtifactCore::CompositionID& compositionId) const;

        bool hasJobForComposition(const ArtifactCore::CompositionID& compositionId) const;

        ArtifactCore::CompositionID jobCompositionIdAt(int index) const;

        void removeJobsForComposition(const ArtifactCore::CompositionID& compositionId);

        int jobCount() const;

        int getTotalProgress() const;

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

    QJsonArray renderQueueServiceToJson(QObject* owner);

    constexpr qsizetype kMaxCompletedHistoryEntries = 64;
    constexpr qsizetype kMaxCompletedHistoryJobJsonBytes = 262144;
    constexpr qsizetype kMaxCompletedHistoryRecordJsonBytes = 589824;

void renderQueueServiceFromJson(QObject* owner, const QJsonArray& jobs);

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


    class ArtifactRenderQueueServiceImpl final {
    public:
        ArtifactRenderQueueServiceImpl();

        ~ArtifactRenderQueueServiceImpl();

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

        void beginEncodeSessionCapture();

        void finishEncodeSessionCapture(const QString& endReason);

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
        TileRenderMode tileRenderMode_ = TileRenderMode::FullFrame;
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
            std::optional<ArtifactCore::ImageF32x4_RGBA> beautyFloat;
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
                    : (beautyFloat.has_value() || !beauty.isNull());
            }

            int width(bool requireChannels, bool requireDeep) const {
                if (requireDeep) return deep.width();
                return requireChannels ? channels.width()
                    : (beautyFloat ? beautyFloat->width() : beauty.width());
            }

            int height(bool requireChannels, bool requireDeep) const {
                if (requireDeep) return deep.height();
                return requireChannels ? channels.height()
                    : (beautyFloat ? beautyFloat->height() : beauty.height());
            }

            size_t approximateMemoryBytes(bool requireChannels,
                                          bool requireDeep) const {
                const size_t channelMultiplier = (requireChannels || requireDeep)
                    ? std::max<size_t>(1, channels.channelCount()) : 1;
                const size_t bytesPerPixel = beautyFloat ? 16 : 4;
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

        static QString xpuNodeKindName(XpuNodeDesc::Kind kind);

        // Canonical spec string. ARTIFACT_XPU is the formal name;
        // ARTIFACT_HETERO remains a legacy alias. Unset = current behavior.
        static QVariant xpuStartupOverride( const char* environmentName, const char* configKey, const char* legacyEnvironmentName = nullptr, bool reportConflict = true);

        static std::optional<bool> parseXpuBool(const QVariant& value);

        static QString xpuSpecString();

        static int xpuEncoderThreadsForMixedBudget(int hardwareThreads);

        // iGPU role selection: "off" / "assist" / "full".
        // Default is "full" to match the implemented 2026-09-21 behavior
        // (Integrated participates as an independent final worker).
        // "assist" is opt-in, reserved for P4 consumer offload.
        QString xpuIgpuRole() const;

        std::vector<XpuNodeDesc> buildXpuPlan() const;

        static QString xpuPlanDebugState(const std::vector<XpuNodeDesc>& plan);

        // P2: XPU mixed (CPU+GPU) frame-parallel dispatch, opt-in only.
        // ARTIFACT_XPU=mixed=on (ARTIFACT_HETERO alias accepted).
        // Unset = current behavior (no mixed workers).
        bool xpuMixedRequested() const;

        void processFramesForJob(
            QObject* service,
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
        static int resolveMaxInFlightFrames();
        static bool hasExplicitMaxInFlightFrames();
        static QVariant xpuMaxInFlightSetting();
        int maxInFlightFrames_ = resolveMaxInFlightFrames();

        // XPU P3: 進捗 preview の時間間引き (ms)。出力には影響しない。
        // 0=間引きなし（従来動作）。既定 250。
        static int xpuPreviewMinIntervalMs();

        // XPU P3: 連番書込の非同期化（出力不変・順序不問・bounded）。
        // 既定 on（消費者ループの bounded drain と最後の join で失敗を伝播）。
        // 同期書込に戻すには ARTIFACT_XPU_ASYNC_SEQUENCE=off（0/false/no も可）
        // または ARTIFACT_XPU=asyncseq=off。manager 指定時も bounded future を使う。
        static bool xpuAsyncSequenceEnabled();

        static bool xpuAsyncSequenceUseManager();

        static QVariant xpuAsyncSequenceSetting();

        // XPU P5: parity hash（出力不変・opt-in）。逐次 vs ヘテロの同一性検証用。
        // 既定 off。ARTIFACT_XPU_PARITY_HASH=on または ARTIFACT_XPU=parity=on。
        static bool xpuParityHashEnabled();

        // XPU P3: bounded video encode lookahead (opt-in, output-invariant).
        // Omit the per-frame async task that is awaited immediately in the same
        // iteration; the encode handoff below uses one dedicated thread instead.
        static bool xpuPipelineEnabled();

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
        static bool xpuBenchEnabled();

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

        static size_t xpuImageParityHash(const QImage& image);

        static size_t xpuImageParityHash( const ArtifactCore::ImageF32x4_RGBA& image);

        static size_t xpuCombineParityHash(size_t combined, size_t frameHash);

        // M-RD-13 Phase 3: Cache and Memory Boundaries
        int maxOutputBufferFrames_ = 8;
        size_t maxOutputBufferMemoryBytes_ = 512 * 1024 * 1024; // 512 MB

        // Session Ledger (1-4 Recovery / Diagnostics)
        ArtifactCore::SessionLedger sessionLedger_;

        static RenderBackend parseRenderBackend(const QString& backend);

        static QString renderBackendName(RenderBackend backend);

        RenderBackend effectiveRenderBackendForJob(const ArtifactRenderJob& job) const;

        bool usesExternalRenderer(const ArtifactRenderJob& job) const;

        QString resolveExternalRendererExecutablePath() const;

        QString externalRenderWorkDir(const ArtifactRenderJob& job, int index) const;

        static bool writeJsonDocumentFile(const QString& path, const QJsonObject& object, QString* errorMessage);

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

        void applyExternalRendererEvent(int index, const QJsonObject& event);

        void consumeExternalRendererJsonLines(int index, QByteArray* buffer);

        bool encodeSequenceToVideo(const ArtifactRenderJob& job, const QString& sequenceDir, const QString& finalOutputPath, QString* failureReason);


        bool runExternalRendererJob(const ArtifactRenderJob& job, int index, QString* failureReason);

        bool ensureGpuRendererInitialized( int width, int height, bool highPrecisionBeautyOutput, QString* failureReason);

        bool shouldIncludeIntegratedGpuWorkers() const;

        static QVariant xpuIncludeIntegratedSetting();

        std::vector<int> resolveFrameParallelD3D12AdapterIds( const std::vector<XpuNodeDesc>& plan, size_t requiredFrameBytes = 0) const;

        static bool xpuPlanHasSelectedFullGpu( const std::vector<XpuNodeDesc>& plan);

        bool ensureWorkerRendererInitialized( GpuFinalWorker& worker, int width, int height, int adapterId, bool highPrecisionBeautyOutput, QString* failureReason);

        bool renderSingleFrameOnWorker( GpuFinalWorker& worker, const FrameRenderSnapshot& snapTemplate, int frameNumber, FrameRenderOutput& output, QString& failureReason);

        QString resolveDummyOutputPath(const ArtifactRenderJob& job, int index) const;

        QImage renderSingleFrameDummy(const ArtifactRenderJob& job, int frameNumber) const;

        QColor toQColor(const ArtifactCore::FloatColor& color, const float alphaScale = 1.0f) const;

        QPainter::CompositionMode compositionModeForLayer(const ArtifactAbstractLayerPtr& layer) const;

        QSize safeLayerSize(const ArtifactAbstractLayerPtr& layer, const QSize& fallback = QSize(320, 180)) const;

        QImage renderTextLayerSurface(const ArtifactCore::SharedPtr<ArtifactTextLayer>& textLayer, const QSize& size) const;

        QImage renderVideoLayerSurface(const ArtifactCore::SharedPtr<ArtifactVideoLayer>& videoLayer, const QSize& size) const;

        QImage renderLayerSurface(const ArtifactAbstractLayerPtr& layer, const QMatrix4x4* cameraView = nullptr, const QMatrix4x4* cameraProjection = nullptr, const QSize& compositionSize = {}, QRectF* outLocalBounds = nullptr, bool* outCompositionSpace = nullptr) const;
        ArtifactCompositionPtr resolveComposition(const ArtifactRenderJob& job) const;

        ArtifactCompositionPtr cloneCompositionSnapshot(const ArtifactCompositionPtr& composition) const;

        // XPU P0: clone→renderSingleFrame の pixel 一致を簡易検証（opt-in）。
        // ARTIFACT_XPU_CLONE_CHECK=on で job 先頭フレームのみ software path で比較。
        static bool xpuCloneCheckEnabled();

        bool verifyCloneParityForJob(const ArtifactRenderJob& job, const ArtifactCompositionPtr& composition, int frameNumber, QString* outReason) const;

        QImage renderSingleFrameComposition( const ArtifactRenderJob& job, const ArtifactCompositionPtr& composition, int frameNumber, bool useRigid2DBake = false) const;

        bool renderSingleFrameGPU(const ArtifactRenderJob& job, int index, QString* outputPath, QString* errorMessage);

        void syncCoreQueueModel();

        void handleJobAdded(int index);

        void handleJobRemoved(int index);

        void handleJobUpdated(int index);

        void handleJobStatusChanged(int index, ArtifactRenderJob::Status status);

        void archiveCompletedJob(int index);

        void markCompletedHistoryChanged();

        QJsonArray completedHistoryJson(bool includeJobJson) const;

        void handleJobProgressChanged(int index, int progress);

        void publishServiceEvent(const RenderQueueServiceChangedEvent &event);

        // Surfaces a UI-visible log line for otherwise-silent conditions such
        // as a start request arriving while a render is still running.
        void publishLogNotice(const QString& message);

        QString persistentQueuePath() const;

        QString persistentCompletedHistoryPath() const;

        bool persistCompletedHistoryState();

        void persistQueueState();

        void restoreCompletedHistory(const QJsonArray& history);

        void loadPersistentQueue();

        QObject* owner_ = nullptr;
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

} // namespace Artifact
