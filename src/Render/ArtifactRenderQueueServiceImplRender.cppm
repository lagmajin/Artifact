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

module Artifact.Render.Queue.Service.Impl;

import Memory.SharedPtr;
import IO.ImageExporter;
import Core.ArtifactArray;
import Frame.Position;
import Render.Queue.Manager;
import Time.Rational;
import Event.Bus;
import Artifact.Event.Effects.Types;




import Artifact.Render.Queue.Job;
import Artifact.Project.Manager;
import Artifact.Render.SoftwareCompositor;
import Artifact.Render.IRenderer;
import Artifact.Render.CompositionViewDrawing;
import Artifact.Render.GPUTextureCacheManager;
import Encoder.FFmpegEncoder;
import Image.ExportOptions;
import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Artifact.Layer.Matte;
import Artifact.Layer.Image;
import Artifact.Layer.Text;
import Artifact.Layer.Video;
import Artifact.Layers.SolidImage;
import Artifact.Layer.MpmSand2D;
import Artifact.Layer.Camera;
import Layer.Blend;
import Memory.SharedPtr;

namespace Artifact {
QImage ArtifactRenderQueueServiceImpl::renderSingleFrameDummy(const ArtifactRenderJob& job,  int frameNumber) const {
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

QColor ArtifactRenderQueueServiceImpl::toQColor(const ArtifactCore::FloatColor& color,  const float alphaScale) const {
            return QColor::fromRgbF(
                std::clamp(color.r(), 0.0f, 1.0f),
                std::clamp(color.g(), 0.0f, 1.0f),
                std::clamp(color.b(), 0.0f, 1.0f),
                std::clamp(color.a() * alphaScale, 0.0f, 1.0f));
}

QPainter::CompositionMode ArtifactRenderQueueServiceImpl::compositionModeForLayer(const ArtifactAbstractLayerPtr& layer) const {
            const auto blend = ArtifactCore::toBlendMode(layer ? layer->layerBlendType() : LAYER_BLEND_TYPE::BLEND_NORMAL);
            return SoftwareRender::qPainterCompositionMode(blend);
}

QSize ArtifactRenderQueueServiceImpl::safeLayerSize(const ArtifactAbstractLayerPtr& layer,  const QSize& fallback) const {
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

QImage ArtifactRenderQueueServiceImpl::renderTextLayerSurface(const ArtifactCore::SharedPtr<ArtifactTextLayer>& textLayer,  const QSize& size) const {
            if (!textLayer) {
                return {};
            }
            (void)size;
            return textLayer->toQImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

QImage ArtifactRenderQueueServiceImpl::renderVideoLayerSurface(const ArtifactCore::SharedPtr<ArtifactVideoLayer>& videoLayer,  const QSize& size) const {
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

QImage ArtifactRenderQueueServiceImpl::renderLayerSurface(const ArtifactAbstractLayerPtr& layer,  const QMatrix4x4* cameraView,  const QMatrix4x4* cameraProjection,  const QSize& compositionSize,  QRectF* outLocalBounds,  bool* outCompositionSpace) const {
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

ArtifactCompositionPtr ArtifactRenderQueueServiceImpl::resolveComposition(const ArtifactRenderJob& job) const {
            if (job.compositionId == ArtifactCore::CompositionID::Nil()) {
                return {};
            }
            const auto found = ArtifactProjectManager::getInstance().findComposition(job.compositionId);
            if (!found.success) {
                return {};
            }
            return found.ptr.lock();
}

ArtifactCompositionPtr ArtifactRenderQueueServiceImpl::cloneCompositionSnapshot(const ArtifactCompositionPtr& composition) const {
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

bool ArtifactRenderQueueServiceImpl::xpuCloneCheckEnabled() {
            static const QVariant direct = xpuStartupOverride(
                "ARTIFACT_XPU_CLONE_CHECK", "RenderQueue/XpuCloneCheck");
            if (direct.isValid()) {
                return parseXpuBool(direct).value_or(false);
            }
            return xpuSpecString().toLower().contains(
                QStringLiteral("clonecheck=on"));
}

bool ArtifactRenderQueueServiceImpl::verifyCloneParityForJob(const ArtifactRenderJob& job,  const ArtifactCompositionPtr& composition,  int frameNumber,  QString* outReason) const {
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

QImage ArtifactRenderQueueServiceImpl::renderSingleFrameComposition( const ArtifactRenderJob& job,  const ArtifactCompositionPtr& composition,  int frameNumber,  bool useRigid2DBake) const {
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

bool ArtifactRenderQueueServiceImpl::renderSingleFrameGPU(const ArtifactRenderJob& job,  int index,  QString* outputPath,  QString* errorMessage) {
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

void ArtifactRenderQueueServiceImpl::syncCoreQueueModel() {
            auto& coreQueue = ArtifactCore::RendererQueueManager::instance();
            coreQueue.clearRenderQueue();
            const int count = queueManager.jobCount();
            for (int i = 0; i < count; ++i) {
                const auto job = queueManager.getJob(i);
                coreQueue.addJob(job.compositionId, job.compositionName);
            }
}

void ArtifactRenderQueueServiceImpl::handleJobAdded(int index) {
            publishServiceEvent(RenderQueueServiceChangedEvent{
                RenderQueueServiceChangeKind::JobAdded, index});
            if (jobAdded) jobAdded(index);
            persistQueueState();
}

void ArtifactRenderQueueServiceImpl::handleJobRemoved(int index) {
            publishServiceEvent(RenderQueueServiceChangedEvent{
                RenderQueueServiceChangeKind::JobRemoved, index});
            if (jobRemoved) jobRemoved(index);
            persistQueueState();
}

void ArtifactRenderQueueServiceImpl::handleJobUpdated(int index) {
            publishServiceEvent(RenderQueueServiceChangedEvent{
                RenderQueueServiceChangeKind::JobUpdated, index});
            if (jobUpdated) jobUpdated(index);
            persistQueueState();
}

void ArtifactRenderQueueServiceImpl::handleJobStatusChanged(int index,  ArtifactRenderJob::Status status) {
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

void ArtifactRenderQueueServiceImpl::archiveCompletedJob(int index) {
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

void ArtifactRenderQueueServiceImpl::markCompletedHistoryChanged() {
            completedHistoryRevision_ = completedHistoryRevision_ <
                    std::numeric_limits<qint64>::max()
                ? completedHistoryRevision_ + 1
                : 1;
}

QJsonArray ArtifactRenderQueueServiceImpl::completedHistoryJson(bool includeJobJson) const {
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

void ArtifactRenderQueueServiceImpl::handleJobProgressChanged(int index,  int progress) {
            publishServiceEvent(RenderQueueServiceChangedEvent{
                RenderQueueServiceChangeKind::JobProgressChanged, index,
                progress});
            if (jobProgressChanged) jobProgressChanged(index, progress);
}

void ArtifactRenderQueueServiceImpl::publishServiceEvent(const RenderQueueServiceChangedEvent &event) {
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

void ArtifactRenderQueueServiceImpl::publishLogNotice(const QString& message) {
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

QString ArtifactRenderQueueServiceImpl::persistentQueuePath() const {
            const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            return QDir(base).filePath(QStringLiteral("render-queue.json"));
}

QString ArtifactRenderQueueServiceImpl::persistentCompletedHistoryPath() const {
            const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            return QDir(base).filePath(QStringLiteral("render-queue-history.json"));
}

bool ArtifactRenderQueueServiceImpl::persistCompletedHistoryState() {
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

void ArtifactRenderQueueServiceImpl::persistQueueState() {
            if (!owner_ || loadingPersistentQueue_) return;
            const QString path = persistentQueuePath();
            const QFileInfo info(path);
            if (!QDir().mkpath(info.absolutePath())) return;
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
            const QJsonObject root{
                {QStringLiteral("version"), 1},
                {QStringLiteral("historyRevision"), completedHistoryRevision_},
                {QStringLiteral("jobs"), renderQueueServiceToJson(owner_)},
                {QStringLiteral("history"), completedHistoryJson(false)}
            };
            file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
            file.commit();
}

void ArtifactRenderQueueServiceImpl::restoreCompletedHistory(const QJsonArray& history) {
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

void ArtifactRenderQueueServiceImpl::loadPersistentQueue() {
            const QString path = persistentQueuePath();
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) return;
            QJsonParseError parseError;
            const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isObject()) return;
            const QJsonValue jobs = document.object().value(QStringLiteral("jobs"));
            if (!jobs.isArray()) return;
            loadingPersistentQueue_ = true;
            renderQueueServiceFromJson(owner_, jobs.toArray());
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
} // namespace Artifact
