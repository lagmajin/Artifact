module;

#include <DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>

#define NOMINMAX
#define QT_NO_KEYWORDS

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include <QByteArray>
#include <QColor>
#include <QDebug>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QIODevice>
#include <QLoggingCategory>
#include <QMatrix4x4>
#include <QPointF>
#include <QRgb>
#include <QRect>
#include <QRectF>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTransform>
#include <QUuid>
#include <QVariant>
#include <QVector3D>
#include <QVector4D>
#include <QtGlobal>
#include <opencv2/core.hpp>

#include <Layer/ArtifactSolidGradientUtil.hpp>

module Artifact.Widgets.CompositionRenderController;
import :PointwisePreviewCache;
import :LayerDrawingHelpers;
import Memory.SharedPtr;
import Utils.Id;
import Video.VideoFrame;
import Frame.Position;
import Image.ImageF32x4_RGBA;
import Image.UploadConversion;
import Artifact.Render.GPUTextureCacheManager;
import Artifact.Render.IRenderer;
import Artifact.Layer.Abstract;
import Artifact.Layer.MpmSand2D;
import Artifact.Layer.Video;
import Artifact.Layer.Text;
import Artifact.Layer.CloneEffectSupport;
import Artifact.Layer.Composition;
import Artifact.Layer.ParametricComposition;
import :RasterEffects;

namespace Artifact {

bool drawVideoLayerBlock(LayerDrawingParams& params) {
  auto& layer = params.layer;
  auto& renderer = params.renderer;
  auto& localRect = params.localRect;
  auto& globalTransform4x4 = params.globalTransform4x4;
  auto& opacityOverride = params.opacityOverride;
  auto& cacheFrameNumber = params.cacheFrameNumber;
  auto& gpuTextureCacheManager = params.gpuTextureCacheManager;
  auto& videoDebugOut = params.videoDebugOut;
  auto& lod = params.lod;
  auto& deferRasterizerEffectsToGpu = params.deferRasterizerEffectsToGpu;
  auto& precompGpuResolver = params.precompGpuResolver;
  auto applySurfaceAndDraw = [&](QImage surface, const QRectF& rect,
                                 bool allowSurfaceCache) {
    return applySurfaceAndDrawForLayer(params, surface, rect, allowSurfaceCache);
  };
  if (auto *videoLayer = dynamic_cast<ArtifactVideoLayer *>(layer)) {

    static const bool profileVideoLayerRendering = [] {
      return qEnvironmentVariableIsSet(
                 "ARTIFACT_VIDEO_PREVIEW_PROFILE_UPLOAD") &&
             qEnvironmentVariable("ARTIFACT_VIDEO_PREVIEW_PROFILE_UPLOAD") !=
                 QStringLiteral("0");
    }();
    static int videoLayerProfileSamples = 0;
    const bool profileThisVideoLayer =
        profileVideoLayerRendering && videoLayerProfileSamples++ < 24;

    const bool hasRasterizer = layerHasRasterizerEffectsOrMasks(layer);
    const bool hasBuffer = videoLayer->hasCurrentFrameBuffer();

    const bool currentFrameReady =

        videoLayer->isFrameUploadCached(layer->currentFrame());

    const bool loaded = videoLayer->isLoaded();

    const bool active =

        layer->isActiveAt(FramePosition(static_cast<int>(layer->currentFrame())));

    if (profileThisVideoLayer) {
      std::fprintf(stderr,
                   "[VideoPreviewLayerProfile] enter frame=%lld ready=%d "
                   "rasterizer=%d hasBuffer=%d loaded=%d\n",
                   static_cast<long long>(layer->currentFrame()),
                   currentFrameReady ? 1 : 0, hasRasterizer ? 1 : 0,
                   hasBuffer ? 1 : 0, loaded ? 1 : 0);
      std::fflush(stderr);
      qWarning().noquote()
          << "[VideoPreviewLayerProfile] enter frame=" << layer->currentFrame()
          << "frameReady=" << currentFrameReady << "rasterizer="
          << hasRasterizer << "hasBuffer=" << hasBuffer << "loaded=" << loaded;
    }

    const FramePosition ip = layer->inPoint();

    const FramePosition op = layer->outPoint();

    const qint64 directGpuFrameNumber =
        cacheFrameNumber != std::numeric_limits<int64_t>::min()
            ? cacheFrameNumber : layer->currentFrame();
    void* sharedD3D12Device =
        (!hasRasterizer && gpuTextureCacheManager)
            ? gpuTextureCacheManager->nativeD3D12Device() : nullptr;
    const bool useDirectD3D12Video =
        sharedD3D12Device &&
        videoLayer->streamInfo().codecName.compare(
            QStringLiteral("h264"), Qt::CaseInsensitive) == 0;
    if (useDirectD3D12Video) {
      QString gpuOwnerId = layer->id().toString();
      const QString gpuCacheSignature = QStringLiteral("video-gpu:v%1:f%2")
                                            .arg(videoLayer->sourceVersion())
                                            .arg(directGpuFrameNumber);
      GPUTextureCacheHandle gpuHandle = gpuTextureCacheManager->findExisting(
          gpuOwnerId, gpuCacheSignature, Diligent::TEX_FORMAT_RGBA16_FLOAT);
      GPUTextureBindingRecord gpuBinding =
          gpuTextureCacheManager->bindingRecord(gpuHandle);
      if (!gpuBinding.isValid()) {
        const ArtifactCore::GpuVideoFrame gpuFrame =
            videoLayer->decodeFrameToGpuFrame(directGpuFrameNumber,
                                               sharedD3D12Device);
        if (gpuFrame.isValid()) {
          gpuHandle = gpuTextureCacheManager->acquireOrCreate(
              gpuOwnerId, gpuCacheSignature, gpuFrame);
          gpuBinding = gpuTextureCacheManager->bindingRecord(gpuHandle);
        }
      }
      if (gpuBinding.isValid()) {
        if (profileThisVideoLayer) {
          qWarning().noquote()
              << "[VideoPreviewLayerProfile] branch=d3d12-gpu frame="
              << directGpuFrameNumber;
        }
        if (videoDebugOut) {
          *videoDebugOut = QStringLiteral(
              "[Video] branch=d3d12-gpu frame=%1 size=%2x%3")
                               .arg(directGpuFrameNumber)
                               .arg(videoLayer->streamInfo().width)
                               .arg(videoLayer->streamInfo().height);
        }
        videoLayer->markFrameRenderQueued(directGpuFrameNumber);
        const float baseOpacity =
            opacityOverride >= 0.0f ? opacityOverride : layer->opacity();
        drawWithClonerEffect(
            layer, globalTransform4x4,
            [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
              renderer->drawSpriteTransformed(
                  static_cast<float>(localRect.x()),
                  static_cast<float>(localRect.y()),
                  static_cast<float>(localRect.width()),
                  static_cast<float>(localRect.height()), instanceTransform,
                  gpuBinding.srv, baseOpacity * instanceWeight);
            });
        return true;
      }
    }

    if (!hasRasterizer && currentFrameReady) {

      QElapsedTimer videoBufferTimer;
      if (profileThisVideoLayer) videoBufferTimer.start();

      const auto sharedBuffer =
          videoLayer->cachedFrameImageBufferShared(layer->currentFrame());
      const auto preparedUpload =
          videoLayer->cachedFrameUploadBufferShared(layer->currentFrame());
      ArtifactCore::ImageF32x4_RGBA bufferFallback;
      if (!sharedBuffer) {
        bufferFallback =
            videoLayer->cachedFrameImageBuffer(layer->currentFrame());
      }
      const ArtifactCore::ImageF32x4_RGBA& buffer =
          sharedBuffer ? *sharedBuffer : bufferFallback;

      const qint64 videoBufferReadMs = profileThisVideoLayer
          ? videoBufferTimer.elapsed()
          : 0;

      if (buffer.isEmpty()) {

        qCDebug(compositionViewLog)

            << "[VideoLayerT] cached frame marker without frame payload"

            << videoLayer->decodeState()

            << "timelineFrame=" << layer->currentFrame();

      } else {

        const float baseOpacity =

            (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());

        if (videoDebugOut) {

          *videoDebugOut = QStringLiteral(

                               "[Video] branch=buffer loaded=%1 hasBuffer=%2 "

                               "rasterizer=%3 active=%4 frameReady=%5 "

                               "range=[%6,%7] curFrame=%8")

                               .arg(loaded)

                               .arg(hasBuffer)

                               .arg(hasRasterizer)

                               .arg(active)

                               .arg(currentFrameReady)

                               .arg(ip.framePosition())

                               .arg(op.framePosition())

                               .arg(layer->currentFrame());

          *videoDebugOut += QStringLiteral(" ") + videoLayer->decodeState();

        }

        videoLayer->markFrameRenderQueued(layer->currentFrame());
        QElapsedTimer videoDrawTimer;
        if (profileThisVideoLayer) videoDrawTimer.start();
        // Resolve/upload before the Cloner producer queues its dispatch packet.
        // An overwrite barrier may submit the owner queue and reset dispatch
        // packet indices; doing it here keeps the current dispatch and sprites
        // together in one ordered batch.
        Diligent::RefCntAutoPtr<Diligent::ITextureView> videoTexture(
            renderer->textureForVideoFrame(
                buffer, QUuid(layer->id().toString()),
                static_cast<qint64>(layer->currentFrame()),
                preparedUpload.get()));
        if (!videoTexture) {
            videoTexture = renderer->textureForImage(buffer);
        }
        drawWithClonerEffect(

            layer, globalTransform4x4,

            [&](const QMatrix4x4 &instanceTransform, float instanceWeight) {
                renderer->drawSpriteTransformed(
                    static_cast<float>(localRect.x()),
                    static_cast<float>(localRect.y()),
                    static_cast<float>(localRect.width()),
                    static_cast<float>(localRect.height()), instanceTransform,
                    videoTexture.RawPtr(), baseOpacity * instanceWeight);

            });

        if (profileThisVideoLayer) {
          std::fprintf(
              stderr,
              "[VideoPreviewLayerProfile] branch=cached frame=%lld "
              "cacheReadMs=%lld drawSubmitMs=%lld size=%dx%d\n",
              static_cast<long long>(layer->currentFrame()),
              static_cast<long long>(videoBufferReadMs),
              static_cast<long long>(videoDrawTimer.elapsed()), buffer.width(),
              buffer.height());
          std::fflush(stderr);
          qWarning().noquote()
              << "[VideoPreviewLayerProfile] branch=cached frame="
              << layer->currentFrame() << "cacheReadMs=" << videoBufferReadMs
              << "drawSubmitMs=" << videoDrawTimer.elapsed()
              << "size=" << buffer.width() << 'x' << buffer.height();
        }

        return true;

      }

    }



    ArtifactCore::ImageF32x4_RGBA frameBuffer;
    ArtifactCore::SharedPtr<const ArtifactCore::ImageF32x4_RGBA>
        cachedFallbackFrame;
    ArtifactCore::SharedPtr<const ArtifactCore::ImageUploadBuffer>
        cachedFallbackUpload;
    qint64 fallbackFrameContentKey = layer->currentFrame();
    bool hasFallbackFrame = false;
    const auto isCurrentVideoSize = [videoLayer](
        const ArtifactCore::ImageF32x4_RGBA& candidate) {
      const auto& stream = videoLayer->streamInfo();
      return !candidate.isEmpty() &&
             (stream.width <= 0 || stream.height <= 0 ||
              (candidate.width() == stream.width &&
               candidate.height() == stream.height));
    };

    QElapsedTimer videoFallbackTimer;
    if (profileThisVideoLayer) videoFallbackTimer.start();

    QImage frame;

    bool usedSyncFallback = false;

    bool usedBufferFallback = false;

    QString reason;

    if (loaded) {

      cachedFallbackFrame =
          videoLayer->cachedFrameImageBufferShared(layer->currentFrame());

      if (cachedFallbackFrame &&
          !isCurrentVideoSize(*cachedFallbackFrame)) {
        cachedFallbackFrame.reset();
      }

      hasFallbackFrame = static_cast<bool>(cachedFallbackFrame);

      usedBufferFallback = hasFallbackFrame;

      if (!currentFrameReady) {
        for (int offset = 1; offset <= 4; ++offset) {
          const qint64 candidateFrame =
              static_cast<qint64>(layer->currentFrame()) - offset;
          if (candidateFrame < 0) {
            break;
          }
          auto candidateImage =
              videoLayer->cachedFrameImageBufferShared(candidateFrame);
          auto candidateUpload =
              videoLayer->cachedFrameUploadBufferShared(candidateFrame);
          if (!candidateImage || !candidateUpload ||
              !isCurrentVideoSize(*candidateImage) ||
              candidateUpload->width != candidateImage->width() ||
              candidateUpload->height != candidateImage->height()) {
            continue;
          }
          cachedFallbackFrame = std::move(candidateImage);
          cachedFallbackUpload = std::move(candidateUpload);
          fallbackFrameContentKey = candidateFrame;
          hasFallbackFrame = true;
          usedBufferFallback = true;
          break;
        }
      }

    } else {

      reason = QStringLiteral("notLoaded");

    }

    if (!hasFallbackFrame && loaded && hasBuffer) {

      // Rendering must never wait for a decoder. This starts or observes the

      // asynchronous request and retains the last good frame until the exact

      // frame reaches the RAM cache.

      frameBuffer = videoLayer->currentFrameImageBuffer();

      hasFallbackFrame = isCurrentVideoSize(frameBuffer);

      usedBufferFallback = hasFallbackFrame;

    }

    const ArtifactCore::ImageF32x4_RGBA& fallbackFrame =
        cachedFallbackFrame ? *cachedFallbackFrame : frameBuffer;

    const qint64 videoFallbackReadMs = profileThisVideoLayer
        ? videoFallbackTimer.elapsed()
        : 0;

    if (videoDebugOut) {

      if (reason.isEmpty()) {

        if (!loaded) {

          reason = QStringLiteral("notLoaded");

        } else if (usedSyncFallback) {

          reason = QStringLiteral("syncDecode");

        } else if (usedBufferFallback) {

          reason = currentFrameReady ? QStringLiteral("bufferFallback")

                                     : QStringLiteral("repeatLastGood");

        } else if (!hasFallbackFrame) {

          reason = hasBuffer ? QStringLiteral("decodeNull")

                             : QStringLiteral("noBuffer");

        } else {

          reason = QStringLiteral("ok");

        }

      }

      *videoDebugOut = QStringLiteral(

                          "[Video] branch=decode loaded=%1 hasBuffer=%2 "

                          "rasterizer=%3 active=%4 frameReady=%5 "

                          "syncFallback=%6 bufferFallback=%7 reason=%8 "

                          "range=[%9,%10] curFrame=%11")

                          .arg(loaded)

                          .arg(hasBuffer)

                          .arg(hasRasterizer)

                          .arg(active)

                          .arg(currentFrameReady)

                          .arg(usedSyncFallback)

                          .arg(usedBufferFallback)

                          .arg(reason)

                          .arg(ip.framePosition())

                          .arg(op.framePosition())

                          .arg(layer->currentFrame());

      *videoDebugOut += QStringLiteral(" ") + videoLayer->decodeState();

    }

    if (hasFallbackFrame && !hasRasterizer &&

        !layerHasEnabledMatteReferences(layer)) {

      const float baseOpacity =

          (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());

      videoLayer->markFrameRenderQueued(

          layer->currentFrame(), !currentFrameReady);

      Diligent::ITextureView* fallbackVideoTexture = nullptr;
      if (cachedFallbackUpload) {
        fallbackVideoTexture = renderer->textureForVideoFrame(
            fallbackFrame, QUuid(layer->id().toString()),
            fallbackFrameContentKey, cachedFallbackUpload.get());
      }

      QElapsedTimer videoFallbackDrawTimer;
      if (profileThisVideoLayer) videoFallbackDrawTimer.start();

      drawWithClonerEffect(

          layer, globalTransform4x4,

          [&](const QMatrix4x4 &instanceTransform, float instanceWeight) {

            if (fallbackVideoTexture) {
              renderer->drawSpriteTransformed(
                  static_cast<float>(localRect.x()),
                  static_cast<float>(localRect.y()),
                  static_cast<float>(localRect.width()),
                  static_cast<float>(localRect.height()), instanceTransform,
                  fallbackVideoTexture, baseOpacity * instanceWeight);
            } else {
              renderer->drawSpriteTransformed(
                  static_cast<float>(localRect.x()),
                  static_cast<float>(localRect.y()),
                  static_cast<float>(localRect.width()),
                  static_cast<float>(localRect.height()), instanceTransform,
                  fallbackFrame, baseOpacity * instanceWeight);
            }

          });

      if (profileThisVideoLayer) {
        std::fprintf(
            stderr,
            "[VideoPreviewLayerProfile] branch=fallback frame=%lld ready=%d "
            "rasterizer=%d cacheReadMs=%lld drawSubmitMs=%lld size=%dx%d\n",
            static_cast<long long>(layer->currentFrame()),
            currentFrameReady ? 1 : 0, hasRasterizer ? 1 : 0,
            static_cast<long long>(videoFallbackReadMs),
            static_cast<long long>(videoFallbackDrawTimer.elapsed()),
            fallbackFrame.width(), fallbackFrame.height());
        std::fflush(stderr);
        qWarning().noquote()
            << "[VideoPreviewLayerProfile] branch=fallback frame="
            << layer->currentFrame() << "frameReady=" << currentFrameReady
            << "rasterizer=" << hasRasterizer
            << "cacheReadMs=" << videoFallbackReadMs
            << "drawSubmitMs=" << videoFallbackDrawTimer.elapsed()
            << "size=" << fallbackFrame.width() << 'x' << fallbackFrame.height();
      }

      return true;

    }

    if (hasFallbackFrame) {

      frame = fallbackFrame.toQImage();

    }

    if (!frame.isNull()) {

      videoLayer->markFrameRenderQueued(

          layer->currentFrame(), !currentFrameReady);

      applySurfaceAndDraw(frame, localRect, true);

      return true;

    }



    qCDebug(compositionViewLog)

        << "[VideoLayerT] drawLayerForCompositionView: no drawable frame"

        << videoLayer->decodeState()

        << "timelineFrame=" << cacheFrameNumber

        << "usedSyncFallback=" << usedSyncFallback

        << "hasCurrentFrameBuffer=" << videoLayer->hasCurrentFrameBuffer();

  }
  return false;
}

bool drawTextLayerBlock(LayerDrawingParams& params) {
  auto& layer = params.layer;
  auto& renderer = params.renderer;
  auto& localRect = params.localRect;
  auto& globalTransform4x4 = params.globalTransform4x4;
  auto& opacityOverride = params.opacityOverride;
  auto& cacheFrameNumber = params.cacheFrameNumber;
  auto& gpuTextureCacheManager = params.gpuTextureCacheManager;
  auto& videoDebugOut = params.videoDebugOut;
  auto& lod = params.lod;
  auto& deferRasterizerEffectsToGpu = params.deferRasterizerEffectsToGpu;
  auto& precompGpuResolver = params.precompGpuResolver;
  auto applySurfaceAndDraw = [&](QImage surface, const QRectF& rect,
                                 bool allowSurfaceCache) {
    return applySurfaceAndDrawForLayer(params, surface, rect, allowSurfaceCache);
  };
  if (auto *textLayer = dynamic_cast<ArtifactTextLayer *>(layer)) {
    // Prefer the layer's glyph-atlas path when the controller does not need to
    // flatten the layer for a raster-only operation. The former surface-first
    // branch called hasCurrentFrameBuffer() unconditionally, which forced
    // QPainter rasterization before ArtifactTextLayer::draw() could emit GPU
    // glyph packets.
    const bool canUseDirectGpuText =
        !layerHasRasterizerEffectsOrMasks(layer) && !layer->hasModifiers() &&
        !layerHasEnabledMatteReferences(layer) &&
        std::abs(opacityOverride - layer->opacity()) <= 0.0001f;
    if (canUseDirectGpuText) {
      textLayer->draw(renderer);
      return true;
    }

    if (textLayer->hasCurrentFrameBuffer()) {
      const auto &sourceBuffer = textLayer->currentFrameBuffer();
      const float baseOpacity =
          (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());
      const auto drawTextBuffer =
          [&](const ArtifactCore::ImageF32x4_RGBA &buffer,
              bool stableSource) {
            Diligent::ITextureView* sourceTexture = stableSource
                ? renderer->textureForImage(
                      buffer, QUuid(layer->id().toString()), textLayer->contentRevision(),
                      static_cast<qint64>(layer->currentFrame()))
                : nullptr;
            drawWithClonerEffect(
                layer, globalTransform4x4,
                [&](const QMatrix4x4 &instanceTransform,
                    float instanceWeight) {
                  if (sourceTexture) {
                    renderer->drawSpriteTransformed(
                        static_cast<float>(localRect.x()),
                        static_cast<float>(localRect.y()),
                        static_cast<float>(localRect.width()),
                        static_cast<float>(localRect.height()), instanceTransform,
                        sourceTexture, baseOpacity * instanceWeight);
                  } else {
                    renderer->drawSpriteTransformed(
                        static_cast<float>(localRect.x()),
                        static_cast<float>(localRect.y()),
                        static_cast<float>(localRect.width()),
                        static_cast<float>(localRect.height()), instanceTransform,
                        buffer, baseOpacity * instanceWeight);
                  }
                });
          };

      if (layerHasRasterizerEffectsOrMasks(layer)) {
        ArtifactCore::ImageF32x4_RGBA buffer = sourceBuffer.DeepCopy();
        applyRasterizerEffectsAndMasksToSurface(layer, buffer, lod);
        drawTextBuffer(buffer, false);
      } else {
        drawTextBuffer(sourceBuffer, true);
      }

      return true;

    }

    const QImage textImage = textLayer->toQImage();

    if (!textImage.isNull()) {

      applySurfaceAndDraw(textImage, localRect, true);

    }

    return true;

  }
  return false;
}

bool drawCompositionLayerBlock(LayerDrawingParams& params) {
  auto& layer = params.layer;
  auto& renderer = params.renderer;
  auto& localRect = params.localRect;
  auto& globalTransform4x4 = params.globalTransform4x4;
  auto& opacityOverride = params.opacityOverride;
  auto& cacheFrameNumber = params.cacheFrameNumber;
  auto& gpuTextureCacheManager = params.gpuTextureCacheManager;
  auto& videoDebugOut = params.videoDebugOut;
  auto& lod = params.lod;
  auto& deferRasterizerEffectsToGpu = params.deferRasterizerEffectsToGpu;
  auto& precompGpuResolver = params.precompGpuResolver;
  auto applySurfaceAndDraw = [&](QImage surface, const QRectF& rect,
                                 bool allowSurfaceCache) {
    return applySurfaceAndDrawForLayer(params, surface, rect, allowSurfaceCache);
  };
  if (auto *compLayer = dynamic_cast<ArtifactCompositionLayer *>(layer);
      compLayer || dynamic_cast<ArtifactParametricCompositionLayer *>(layer)) {

    auto *parametricLayer = dynamic_cast<ArtifactParametricCompositionLayer *>(layer);

    if (auto childComp = compLayer
            ? compLayer->sourceComposition()
            : parametricLayer->sourceComposition()) {

      const QSize childSize = childComp->settings().compositionSize();

      // Master Properties are instance overrides. Apply them only while this
      // precomp instance is sampled, then restore the shared child composition
      // so sibling instances cannot leak values into one another.
      const int64_t childFrame =
          cacheFrameNumber == std::numeric_limits<int64_t>::min()
              ? childComp->framePosition().framePosition()
              : static_cast<int64_t>(std::llround(
                    layer->getSourceFrameAtCompFrame(cacheFrameNumber)));
      if (layer->is3D() && precompGpuResolver) {
        if (auto* childSRV = (*precompGpuResolver)(layer, childFrame,
                                                   childSize)) {
          renderer->draw3DTexturedCard(localRect, layer->getGlobalTransform4x4(),
                                       childSRV,
                                       opacityOverride >= 0.0f
                                           ? opacityOverride
                                           : layer->opacity());
          return true;
        }
      }
      const FramePosition childRestoreFrame = childComp->framePosition();
      if (childRestoreFrame.framePosition() != childFrame) {
        childComp->goToFrame(childFrame);
      }
      // Resolve authored animation/expression state first. The instance scope
      // is then the final value layer for this sample, including recursively
      // exposed Master Properties on nested precomp layers.
      const bool overrideScopeActive = compLayer
          ? compLayer->beginExposedPropertyOverrideScope()
          : parametricLayer->beginInputBindingScope();
      QImage childImage = childComp->getThumbnailAtFrame(
          childFrame, childSize.width(), childSize.height());
      if (overrideScopeActive) {
        if (compLayer) compLayer->endExposedPropertyOverrideScope();
        else parametricLayer->endInputBindingScope();
      }
      if (childRestoreFrame.framePosition() != childFrame) {
        childComp->goToFrame(childRestoreFrame.framePosition());
      }



      if (!childImage.isNull()) {

        applySurfaceAndDraw(childImage, localRect,

                            layerHasRasterizerEffectsOrMasks(layer));
      }

    }

    return true;

  }
  return false;
}

bool drawMpmSandLayerBlock(LayerDrawingParams& params) {
  auto& layer = params.layer;
  auto& renderer = params.renderer;
  auto& localRect = params.localRect;
  auto& globalTransform4x4 = params.globalTransform4x4;
  auto& opacityOverride = params.opacityOverride;
  auto& cacheFrameNumber = params.cacheFrameNumber;
  auto& gpuTextureCacheManager = params.gpuTextureCacheManager;
  auto& videoDebugOut = params.videoDebugOut;
  auto& lod = params.lod;
  auto& deferRasterizerEffectsToGpu = params.deferRasterizerEffectsToGpu;
  auto& precompGpuResolver = params.precompGpuResolver;
  auto applySurfaceAndDraw = [&](QImage surface, const QRectF& rect,
                                 bool allowSurfaceCache) {
    return applySurfaceAndDrawForLayer(params, surface, rect, allowSurfaceCache);
  };
  if (auto* mpmSandLayer =
          dynamic_cast<ArtifactMpmSand2DLayer*>(layer)) {
    const int64_t targetFrame =
        (cacheFrameNumber != std::numeric_limits<int64_t>::min())
            ? cacheFrameNumber
            : layer->currentFrame();
    mpmSandLayer->goToFrame(targetFrame);

    const bool hasRasterizerWork =
        layerHasRasterizerEffectsOrMasks(layer);
    const bool canDeferRasterizerWorkToGpu =
        deferRasterizerEffectsToGpu && !layer->hasMasks();
    if (!hasRasterizerWork || canDeferRasterizerWorkToGpu) {
      // The composition GPU pipeline owns the intermediate target and applies
      // supported raster effects/mattes before blending. Keep the granular
      // density surface on that GPU path instead of reading it back to CPU.
      const float drawOpacity = opacityOverride >= 0.0f
          ? opacityOverride
          : layer->opacity();
      mpmSandLayer->draw(renderer, drawOpacity);
      return true;
    }

    // Unsupported CPU effects and layer masks use the established software
    // surface boundary. Bound the transient image by the same limits as the
    // Render Queue path while preserving the particle-expanded local bounds.
    const QRectF renderBounds = mpmSandLayer->particleRenderBounds();
    if (!renderBounds.isValid() || renderBounds.isEmpty()) return true;
    constexpr double kMaximumMpmSurfaceDimension = 4096.0;
    constexpr double kMaximumMpmSurfacePixels = 4.0 * 1024.0 * 1024.0;
    const double layerWidth = localRect.width();
    const double layerHeight = localRect.height();
    if (!std::isfinite(layerWidth) || !std::isfinite(layerHeight) ||
        layerWidth <= 0.0 || layerHeight <= 0.0) {
      return true;
    }
    const double lodScale = lod == DetailLevel::Low
        ? 0.5
        : lod == DetailLevel::Medium ? 0.75 : 1.0;
    const double pixelScale = lodScale * std::min(
        {kMaximumMpmSurfaceDimension / layerWidth,
         kMaximumMpmSurfaceDimension / layerHeight,
         std::sqrt(kMaximumMpmSurfacePixels / layerWidth / layerHeight)});
    if (!std::isfinite(pixelScale) || pixelScale <= 0.0) return true;
    const QSize surfaceSize(
        static_cast<int>(std::clamp(
            std::floor(layerWidth * pixelScale), 1.0,
            kMaximumMpmSurfaceDimension)),
        static_cast<int>(std::clamp(
            std::floor(layerHeight * pixelScale), 1.0,
            kMaximumMpmSurfaceDimension)));
    QRectF surfaceBounds;
    QImage surface = mpmSandLayer->getSoftwareRenderSurface(
        surfaceSize.width(), surfaceSize.height(), &surfaceBounds, true);
    if (!surface.isNull()) {
      applySurfaceAndDraw(surface, surfaceBounds, false);
    }
    return true;
  }
  return false;
}

} // namespace Artifact
