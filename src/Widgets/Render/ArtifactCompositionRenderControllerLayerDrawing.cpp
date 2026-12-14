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

module Artifact.Widgets.CompositionRenderController:LayerDrawing;
import Artifact.Widgets.CompositionRenderController;
import :PointwisePreviewCache;
import :LayerDrawingHelpers;
import Color.Float;
import Memory.SharedPtr;
import Utils.Id;
import Core.Light;
import Artifact.Render.GPUTextureCacheManager;
import Property.Abstract;
import Artifact.Render.IRenderer;
import Artifact.Layer.Abstract;
import Artifact.Layer.Light;
import Artifact.Render.CompositionMatteSurface;
import Artifact.Layers.Model3D;
import Artifact.Layer.Image;
import Artifact.Composition.Abstract;
import Artifact.Render.CompositionViewDrawing;
import :RasterEffects;

namespace Artifact {

// Helper declarations and types: see :LayerDrawingHelpers interface partition.

static Diligent::ITextureView* resolveProjectorTexture(
    ArtifactAbstractLayer* sourceLayer, int64_t frame,
    GPUTextureCacheManager* cacheManager);
static QMatrix4x4 resolveProjectorViewMatrix(
    ArtifactAbstractLayer* sourceLayer);
static QMatrix4x4 resolveProjectorProjMatrix(
    ArtifactAbstractLayer* sourceLayer);


void drawLayerForCompositionView(

    ArtifactAbstractLayer *layer, ArtifactIRenderer *renderer,

    float opacityOverride = -1.0f, QString *videoDebugOut = nullptr,

    QHash<QString, LayerSurfaceCacheEntry> *surfaceCache = nullptr,

    bool *surfaceCacheDiagnosticsEnabled = nullptr,

    QHash<QString, quint64> *surfaceCacheHitCounts = nullptr,

    QHash<QString, quint64> *surfaceCacheMissCounts = nullptr,

    QHash<QString, quint64> *surfaceCacheBuildCounts = nullptr,

    GPUTextureCacheManager *gpuTextureCacheManager = nullptr,

    int64_t cacheFrameNumber = std::numeric_limits<int64_t>::min(),

    bool useGpuPath = false, const DetailLevel lod = DetailLevel::High,

    const QMatrix4x4 *cameraView = nullptr,

    const QMatrix4x4 *cameraProj = nullptr,
    const QMatrix4x4 *previousCameraView = nullptr,
    const QMatrix4x4 *previousCameraProj = nullptr,
    const std::function<QImage(const ArtifactCore::Id &)> *matteSourceResolver = nullptr,

    const std::vector<SceneLightEntry> *sceneLights = nullptr,

    bool interactiveDraft = false, bool applyViewportCameraTo2D = false,
    quint64 surfaceGeneration = 1,
    const std::function<Diligent::ITextureView*(ArtifactAbstractLayer*,
                                                int64_t, const QSize&)>*
        precompGpuResolver = nullptr,
    bool deferRasterizerEffectsToGpu = false,
    SolidPointwisePreviewCache* solidPointwiseCache = nullptr,
    CompositionRenderController::ViewportCullingStats* cullingStats = nullptr) {

  if (!layer || !renderer) {

    qCDebug(compositionViewLog)

        << "[CompositionView] drawLayerForCompositionView: invalid "

           "layer/renderer";

    return;

  }



  if (const auto parent = layer->parentLayer();

      parent && parent->isGroupLayer()) {

    return;

  }



  // Light layers contribute scene lighting, not beauty pixels. Their draw()
  // emits editor controls and belongs to the viewport overlay pass.
  if (dynamic_cast<ArtifactLightLayer*>(layer)) return;

  const QRectF localRect = layer->localBounds();

  if (!localRect.isValid() || localRect.width() <= 0.0 ||

      localRect.height() <= 0.0) {

    qCDebug(compositionViewLog)

        << "[CompositionView] skip layer: invalid local bounds"

        << "id=" << layer->id().toString() << "rect=" << localRect;

    return;

  }



  const QTransform globalTransform = layer->getGlobalTransform();

  const QMatrix4x4 globalTransform4x4 = layer->getGlobalTransform4x4();

  if (useGpuPath && solidPointwiseCache && !applyViewportCameraTo2D &&
      (!sceneLights || sceneLights->empty())) {
    if (auto* srv = static_cast<Diligent::ITextureView*>(
            solidPointwiseCache->resolve(layer, renderer, localRect))) {
      const float opacity = opacityOverride >= 0.0f ? opacityOverride : layer->opacity();
      renderer->drawSpriteTransformed(
          static_cast<float>(localRect.x()), static_cast<float>(localRect.y()),
          static_cast<float>(localRect.width()), static_cast<float>(localRect.height()),
          globalTransform4x4, srv, opacity);
      return;
    }
  }


  // Keep a queued 3D overlay bound to the camera that produced it. The scope
  // centralizes the required set -> draw -> optional flush -> reset order.
  struct Scoped3DLayerCamera final {
    ArtifactIRenderer *renderer = nullptr;
    bool active = false;
    bool flushOnExit = false;

    Scoped3DLayerCamera(ArtifactIRenderer *target,
                        const QMatrix4x4 *view,
                        const QMatrix4x4 *projection,
                        bool flush = false)
        : renderer(target),
          active(target && view && projection),
          flushOnExit(flush) {
      if (active) {
        renderer->set3DCameraMatrices(*view, *projection);
      }
    }

    Scoped3DLayerCamera(const Scoped3DLayerCamera &) = delete;
    Scoped3DLayerCamera &operator=(const Scoped3DLayerCamera &) = delete;

    void setPrevious(const QMatrix4x4 *view, const QMatrix4x4 *projection) {
      if (active && view && projection) {
        renderer->setPrevious3DCameraMatrices(*view, *projection);
      }
    }

    ~Scoped3DLayerCamera() {
      if (!renderer) {
        return;
      }
      if (flushOnExit) {
        renderer->flushGizmo3D();
      }
      if (active) {
        renderer->reset3DCameraMatrices();
      }
    }
  };

  FloatColor cardColor;

  if (solid3DCardColor(layer, cardColor)) {

    const float cardOpacity =

        opacityOverride >= 0.0f ? opacityOverride : layer->opacity();

    const bool writeDepth = cardOpacity * cardColor.a() >= 0.9999f;

    Scoped3DLayerCamera layerCamera(renderer, cameraView, cameraProj);
    renderer->draw3DCard(localRect, globalTransform4x4, cardColor,
                         cardOpacity, writeDepth);

    return;

  }

  DirectShape3DCard shapeCard;

  if (directShape3DCard(layer, shapeCard)) {

    const float cardOpacity =

        opacityOverride >= 0.0f ? opacityOverride : layer->opacity();

    const bool fillWriteDepth =

        cardOpacity * shapeCard.fillColor.a() >= 0.9999f;

    const bool strokeWriteDepth =

        cardOpacity * shapeCard.strokeColor.a() >= 0.9999f;

    Scoped3DLayerCamera layerCamera(renderer, cameraView, cameraProj);

    if (shapeCard.fillPoints.size() >= 3) {

      renderer->draw3DShape(shapeCard.fillPoints, globalTransform4x4,

                            shapeCard.fillColor, cardOpacity,

                            fillWriteDepth);

    }

    if (shapeCard.strokePoints.size() >= 2 &&

        shapeCard.strokeWidth > 0.0f) {

      const size_t strokeSegmentCount =

          shapeCard.strokeClosed ? shapeCard.strokePoints.size()

                                 : shapeCard.strokePoints.size() - 1;

      for (size_t segment = 0; segment < strokeSegmentCount; ++segment) {

        const auto& start = shapeCard.strokePoints[segment];

        const auto& end = shapeCard.strokePoints[

            (segment + 1) % shapeCard.strokePoints.size()];

        const auto quad = makeDirectShapeStrokeQuad(

            start, end, shapeCard.strokeWidth);

        if (quad.size() == 4) {

          renderer->draw3DShape(quad, globalTransform4x4,

                                shapeCard.strokeColor, cardOpacity,

                                strokeWriteDepth);

        }

      }

    }

    return;

  }

  QString texturedCardKind;

  if (const auto* cardBuffer =

          textured3DCardBuffer(layer, &texturedCardKind);

      cardBuffer && gpuTextureCacheManager) {

    QString textureOwner = layer->id().toString();

    QString textureKey = QStringLiteral("3d-card:%1:g%2:f%3")

                             .arg(texturedCardKind)

                             .arg(surfaceGeneration)

                             .arg(cacheFrameNumber);

    if (auto* imageCard = dynamic_cast<ArtifactImageLayer*>(layer);

        imageCard && imageCard->canShareSourceGpuTexture() &&

        !imageCard->sourceAssetId().isNull() &&

        imageCard->sourceVersion() > 0) {

      textureOwner = QStringLiteral("asset:%1").arg(

          imageCard->sourceAssetId().toString(QUuid::WithoutBraces));

      textureKey = QStringLiteral("image-f32:v%1|cs=%2|tf=%3|3d-card")

                       .arg(imageCard->sourceVersion())

                       .arg(imageCard->inputColorSpace())

                       .arg(imageCard->inputTransferFunction());

    }

    const auto handle = gpuTextureCacheManager->acquireOrCreate(

        textureOwner, textureKey, *cardBuffer);

    const auto binding = gpuTextureCacheManager->bindingRecord(handle);

    if (binding.isValid()) {

      const float cardOpacity =

          opacityOverride >= 0.0f ? opacityOverride : layer->opacity();

      Scoped3DLayerCamera layerCamera(renderer, cameraView, cameraProj);
      if (layer->projectionEnabled() && !layer->projectionSourceLayerId().isEmpty()) {
        if (auto* composition = static_cast<ArtifactAbstractComposition*>(
                layer->composition())) {
          const auto sourceLayer = composition->layerById(
              ArtifactCore::LayerID(layer->projectionSourceLayerId()));
          if (sourceLayer) {
            if (auto* projectorSRV = resolveProjectorTexture(
                    sourceLayer.get(), cacheFrameNumber, gpuTextureCacheManager)) {
              renderer->setProjectorSource(projectorSRV);
              renderer->setProjectorMatrices(
                  resolveProjectorViewMatrix(sourceLayer.get()),
                  resolveProjectorProjMatrix(sourceLayer.get()));
              renderer->setProjectorEnabled(true);
            }
          }
        }
      }
      renderer->draw3DTexturedCard(localRect, globalTransform4x4,
                                   binding.srv, cardOpacity);
      if (layer->projectionEnabled()) {
        renderer->resetProjector();
      }
      return;

    }

  }

  if (auto* videoCard = readyVideo3DCardLayer(layer, cacheFrameNumber);

      videoCard && gpuTextureCacheManager) {

    const auto frameBuffer =

        videoCard->cachedFrameImageBuffer(cacheFrameNumber);

    if (!frameBuffer.isEmpty()) {

      const QString textureOwner = layer->id().toString();

      const QString textureKey = QStringLiteral("3d-card:video:s%1:g%2")

                                     .arg(videoCard->currentSourceFrameValue())

                                     .arg(surfaceGeneration);

      const auto handle = gpuTextureCacheManager->acquireOrCreate(

          textureOwner, textureKey, frameBuffer);

      const auto binding = gpuTextureCacheManager->bindingRecord(handle);

      if (binding.isValid()) {

        const float cardOpacity =

            opacityOverride >= 0.0f ? opacityOverride : layer->opacity();

        videoCard->markFrameRenderQueued(cacheFrameNumber);

        // This is an existing video-card path; use the same local camera
        // lifetime as the other immediate 3D cards without changing decoding.
        Scoped3DLayerCamera layerCamera(renderer, cameraView, cameraProj);
        renderer->draw3DTexturedCard(localRect, globalTransform4x4,
                                     binding.srv, cardOpacity);

        return;

      }

    }

  }



  // Handle 3D layers separately

  if (layer->is3D()) {

    std::vector<ArtifactCore::Light> filteredLights;

    auto *modelLayer = dynamic_cast<Artifact3DLayer *>(layer);

    // drawMesh() also registers/re-activates the mesh in the ray tracing scene.
    // Skipping a culled layer would leave stale or missing BLAS/TLAS instances,
    // so keep the full draw path whenever ray tracing owns that state.
    const bool rayTracingSceneTracking =
        renderer && renderer->rayTracingManager() &&
        renderer->rayTracingManager()->isSupported();

    if (modelLayer && cameraView && cameraProj && !rayTracingSceneTracking) {
      // draw() would advance the skin pose; do it first so the bounds used for
      // culling match the vertices that would be drawn.
      modelLayer->evaluateSkinAnimation();
      const auto culling =
          classifyModelLayerFrustum(*modelLayer, *cameraView, *cameraProj);
      if (culling.tested) {
        if (cullingStats) {
          ++cullingStats->tested3DLayers;
          if (culling.culled) {
            ++cullingStats->culled3DLayers;
          } else {
            ++cullingStats->drawn3DLayers;
          }
        }
        if (culling.culled) {
          return;
        }
      }
    }

    if (modelLayer && sceneLights) {

      filteredLights = filterSceneLightsForLayer(modelLayer, *sceneLights);

      renderer->setSceneLights(filteredLights);

    }

    const bool isLightLayer =
        dynamic_cast<ArtifactLightLayer *>(layer) != nullptr;
    {
      Scoped3DLayerCamera layerCamera(
          renderer, cameraView, cameraProj, isLightLayer);
      layerCamera.setPrevious(previousCameraView, previousCameraProj);
      layer->draw(renderer);
    }

    if (modelLayer && sceneLights) {

      std::vector<ArtifactCore::Light> restoreLights;

      restoreLights.reserve(sceneLights->size());

      for (const auto &entry : *sceneLights) {

        restoreLights.push_back(entry.light);

      }

      renderer->setSceneLights(restoreLights);

    }

    return;

  }

  struct External2DMatrixScope {
    ArtifactIRenderer *renderer = nullptr;
    bool active = false;

    ~External2DMatrixScope() {
      if (renderer && active) {
        renderer->setUseExternalMatrices(false);
      }
    }
  } external2DMatrixScope{
      renderer, applyViewportCameraTo2D && cameraView && cameraProj};

  if (external2DMatrixScope.active) {
    renderer->setViewMatrix(*cameraView);
    renderer->setProjectionMatrix(*cameraProj);
    renderer->setUseExternalMatrices(true);
  }

  LayerDrawingParams params;
  params.layer = layer;
  params.renderer = renderer;
  params.opacityOverride = opacityOverride;
  params.videoDebugOut = videoDebugOut;
  params.surfaceCache = surfaceCache;
  params.surfaceCacheDiagnosticsEnabled = surfaceCacheDiagnosticsEnabled;
  params.surfaceCacheHitCounts = surfaceCacheHitCounts;
  params.surfaceCacheMissCounts = surfaceCacheMissCounts;
  params.surfaceCacheBuildCounts = surfaceCacheBuildCounts;
  params.gpuTextureCacheManager = gpuTextureCacheManager;
  params.cacheFrameNumber = cacheFrameNumber;
  params.useGpuPath = useGpuPath;
  params.lod = lod;
  params.cameraView = cameraView;
  params.cameraProj = cameraProj;
  params.previousCameraView = previousCameraView;
  params.previousCameraProj = previousCameraProj;
  params.matteSourceResolver = matteSourceResolver;
  params.sceneLights = sceneLights;
  params.interactiveDraft = interactiveDraft;
  params.applyViewportCameraTo2D = applyViewportCameraTo2D;
  params.surfaceGeneration = surfaceGeneration;
  params.precompGpuResolver = precompGpuResolver;
  params.deferRasterizerEffectsToGpu = deferRasterizerEffectsToGpu;
  params.solidPointwiseCache = solidPointwiseCache;
  params.cullingStats = cullingStats;
  params.localRect = localRect;
  params.globalTransform = globalTransform;
  params.globalTransform4x4 = globalTransform4x4;
  auto applySurfaceAndDraw = [&](QImage surface, const QRectF& rect,
                                 bool allowSurfaceCache) {
    return applySurfaceAndDrawForLayer(params, surface, rect, allowSurfaceCache);
  };



  if (drawSolidImageLayerBlock(params)) {
    return;
  }



  if (drawImageLayerBlock(params)) {
    return;
  }

  if (drawShapeLayerBlock(params)) {
    return;
  }



  if (drawSvgLayerBlock(params)) {
    return;
  }



  if (drawVideoLayerBlock(params)) {
    return;
  }



  if (drawTextLayerBlock(params)) {
    return;
  }



  if (drawCompositionLayerBlock(params)) {
    return;
  }



  if (drawMpmSandLayerBlock(params)) {
    return;
  }

  if (layer->isParticleLayer()) {

    layer->draw(renderer);

    return;

  }



  // Fallback for layer types without a direct surface accessor.

  qCDebug(compositionViewLog) << "[CompositionView] fallback layer draw"

                              << "id=" << layer->id().toString()

                              << "type=" << layer->type_index().name();

  layer->draw(renderer);

}



// Project3D-style camera projection helper: resolves the authored source
// layer's GPU texture SRV. Returns nullptr if no GPU texture is available.
static Diligent::ITextureView* resolveProjectorTexture(
    ArtifactAbstractLayer* sourceLayer,
    int64_t /*frame*/,
    GPUTextureCacheManager* cacheManager)
{
  if (!sourceLayer || !cacheManager) {
    return nullptr;
  }
  if (auto* imageLayer = dynamic_cast<ArtifactImageLayer*>(sourceLayer);
      imageLayer && imageLayer->canShareSourceGpuTexture()) {
    const QString textureKey = QStringLiteral("projection-src:%1")
        .arg(imageLayer->sourceVersion());
    const auto handle = cacheManager->acquireOrCreate(
        sourceLayer->id().toString(), textureKey,
        imageLayer->currentFrameBuffer());
    if (cacheManager->isValid(handle)) {
      return cacheManager->bindingRecord(handle).srv;
    }
  }
  return nullptr;
}

// Project3D-style camera projection helpers. Source layers override the
// camera via "projection.camera.view"/"proj" property blobs (64-byte
// float16 row-major); otherwise the caller falls back to the render camera.
static QMatrix4x4 resolveProjectorViewMatrix(ArtifactAbstractLayer* sourceLayer)
{
  if (sourceLayer) {
    const auto property = sourceLayer->getProperty(
        QStringLiteral("projection.camera.view"));
    const QByteArray blob = property ? property->getValue().toByteArray()
                                     : QByteArray{};
    if (!blob.isEmpty()) {
      QMatrix4x4 m;
      std::memcpy(m.data(), blob.constData(),
                  std::min<int>(sizeof(float) * 16, blob.size()));
      return m;
    }
  }
  return QMatrix4x4();
}

static QMatrix4x4 resolveProjectorProjMatrix(ArtifactAbstractLayer* sourceLayer)
{
  if (sourceLayer) {
    const auto property = sourceLayer->getProperty(
        QStringLiteral("projection.camera.proj"));
    const QByteArray blob = property ? property->getValue().toByteArray()
                                     : QByteArray{};
    if (!blob.isEmpty()) {
      QMatrix4x4 m;
      std::memcpy(m.data(), blob.constData(),
                  std::min<int>(sizeof(float) * 16, blob.size()));
      return m;
    }
  }
  return QMatrix4x4();
}

} // namespace Artifact
