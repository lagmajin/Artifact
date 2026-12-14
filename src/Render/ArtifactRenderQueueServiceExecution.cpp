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
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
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

module Artifact.Render.Queue.Service.Impl;

import Memory.SharedPtr;
import Shape.Layer;
import Artifact.Render.Context;
import Render.Farm.Master;
import Render.Farm.Progress;
import Render.Farm.Log;
import Application.AppSettings;
import Core.ArtifactArray;
import Frame.Position;
import Core.Parallel;
import Artifact.Render.Queue.Service;
import Core.Diagnostics.Snapshot;
import Artifact.Event.Effects.Types;
import Artifact.Render.Queue.Encoder;
import Artifact.Render.Queue.Job;
import Core.Diagnostics.Trace;
import Core.Diagnostics.Recorder;
import Diagnostics.Logger;
import Image.Cryptomatte.Pixel;
import Image.Cryptomatte.Image;
import Image.OpenEXR;
import Artifact.Render.IRenderer;
import Artifact.Render.CompositionViewDrawing;
import Artifact.Render.ROI;
import Artifact.Render.GPUTextureCacheManager;
import Graphics.LayerBlendPipeline;
import IO.ImageExporter;
import IO.VectorExport;
import Image.ExportOptions;
import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Artifact.Render.Pipeline;
import Artifact.Render.MotionBlurPass;
import Artifact.Effect.Abstract;
import Artifact.Layer.Matte;
import Artifact.Layer.Image;
import Artifact.Layer.Shape;
import Artifact.Layers.Model3D;
import Artifact.Layer.Camera;
import Core.Camera;
import Artifact.Layer.Light;
import Core.Light;
import Layer.Blend;
import Render.Farm.Types;
import Memory.SharedPtr;

namespace Artifact {

Q_DECLARE_LOGGING_CATEGORY(renderQueueFrameLog)

namespace {

        constexpr std::size_t kQueueMaxSceneLights = 8;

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

} // namespace

namespace {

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

} // namespace

    void ArtifactRenderQueueServiceImpl::expandEnabledRenderPasses() {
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

    void ArtifactRenderQueueServiceImpl::expandSelectedFrameRanges() {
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

    bool ArtifactRenderQueueServiceImpl::renderSingleFrame(const FrameRenderSnapshot& snap, FrameRenderOutput& output, QString& failureReason) {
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

    bool ArtifactRenderQueueServiceImpl::renderSingleFrameNoLock(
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

    void ArtifactRenderQueueServiceImpl::processFramesForJob(
        QObject* serviceObject,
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
        auto* service = static_cast<ArtifactRenderQueueService*>(serviceObject);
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

            const bool hasFloatBeauty = frameOutput.beautyFloat.has_value();
            QImage qimg = hasFloatBeauty
                ? QImage() : std::move(frameOutput.beauty);
            if (xpuDoParity) {
                const size_t fh = hasFloatBeauty
                    ? xpuImageParityHash(*frameOutput.beautyFloat)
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
                    ? frameOutput.beautyFloat->toQImage() : qimg;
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
                    ? QSize(frameOutput.beautyFloat->width(),
                            frameOutput.beautyFloat->height())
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
                              *frameOutput.beautyFloat, f, &failureReason)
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

} // namespace Artifact
