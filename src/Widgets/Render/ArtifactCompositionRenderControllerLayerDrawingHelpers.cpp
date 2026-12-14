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
import :LayerDrawingHelpers;
import Artifact.Render.GPUTextureCacheManager;
import Artifact.Render.CompositionViewDrawing;
import Artifact.Layer.CloneEffectSupport;
import :PointwisePreviewCache;
import Color.Float;
import Layer.Blend;
import Memory.SharedPtr;
import Time.Rational;
import Utils.Id;
import Core.Light;
import Frame.Position;
import Image.ImageF32x4_RGBA;
import Animation.Transform3D;
import Artifact.Layer.InitParams;
import Artifact.Render.IRenderer;
import Artifact.Layer.Abstract;
import Artifact.Layer.Light;
import Artifact.Render.CompositionMatteSurface;
import Artifact.Layer.Svg;
import Artifact.Layer.Video;
import Artifact.Layers.Model3D;
import Artifact.Layer.Text;
import Artifact.Layer.Image;
import Artifact.Layers.SolidImage;
import Artifact.Layer.Shape;
import Artifact.Composition.Abstract;
import :RasterEffects;

namespace Artifact {

bool layerHasRasterizerEffectsOrMasks(ArtifactAbstractLayer* targetLayer) {
  if (!targetLayer) {
    return false;
  }
  if (targetLayer->hasMasks()) {
    return true;
  }
  return targetLayer->hasEnabledRasterizerEffect();
}

bool layerHasEnabledMatteReferences(ArtifactAbstractLayer* targetLayer) {
  return targetLayer && targetLayer->hasEnabledExternalMatteReference();
}

int layerActiveMatteReferenceCount(ArtifactAbstractLayer* targetLayer) {
  return targetLayer ? targetLayer->enabledExternalMatteReferenceCount() : 0;
}

bool solid3DCardColor(ArtifactAbstractLayer* layer, FloatColor& color) {
  if (!layer || !layer->is3D() || layer->isAdjustmentLayer() ||
      layer->layerBlendType() !=
          ArtifactCore::LAYER_BLEND_TYPE::BLEND_NORMAL ||
      layerHasRasterizerEffectsOrMasks(layer) || layer->hasModifiers() ||
      layerHasEnabledMatteReferences(layer)) {
    return false;
  }

  if (auto* solidImage = dynamic_cast<ArtifactSolidImageLayer*>(layer)) {
    if (solidImage->fillType() != ArtifactSolidFillType::Solid) {
      return false;
    }
    color = solidImage->color();
    return true;
  }
  return false;
}

bool isOpaqueSolid3DCard(ArtifactAbstractLayer* layer) {
  FloatColor color;
  return solid3DCardColor(layer, color) && color.a() >= 0.9999f;
}


bool directShape3DCard(ArtifactAbstractLayer* layer,
                       DirectShape3DCard& card) {
  if (!layer || !layer->is3D() || layer->isAdjustmentLayer() ||
      layer->layerBlendType() !=
          ArtifactCore::LAYER_BLEND_TYPE::BLEND_NORMAL ||
      layerHasRasterizerEffectsOrMasks(layer) || layer->hasModifiers() ||
      layerHasEnabledMatteReferences(layer)) {
    return false;
  }
  auto* shapeLayer = dynamic_cast<ArtifactShapeLayer*>(layer);
  if (!shapeLayer) {
    return false;
  }
  const auto appendPoints = [](const std::vector<QPointF>& source,
                               std::vector<Detail::float2>& destination) {
    destination.clear();
    destination.reserve(source.size());
    for (const auto& point : source) {
      destination.push_back({static_cast<float>(point.x()),
                             static_cast<float>(point.y())});
    }
  };
  appendPoints(shapeLayer->direct3DCardFillPoints(), card.fillPoints);
  appendPoints(shapeLayer->direct3DCardStrokePoints(), card.strokePoints);
  card.fillColor = shapeLayer->direct3DCardFillColor();
  card.strokeColor = shapeLayer->direct3DCardStrokeColor();
  card.strokeWidth = shapeLayer->strokeWidth();
  card.strokeClosed = shapeLayer->direct3DCardStrokeClosed();
  return card.fillPoints.size() >= 3 || card.strokePoints.size() >= 2;
}

std::vector<Detail::float2> makeDirectShapeStrokeQuad(
    const Detail::float2& start, const Detail::float2& end, float width) {
  const float dx = end.x - start.x;
  const float dy = end.y - start.y;
  const float length = std::sqrt(dx * dx + dy * dy);
  if (length <= 0.0001f || width <= 0.0f) {
    return {};
  }
  const float halfWidth = width * 0.5f;
  const float nx = -dy / length * halfWidth;
  const float ny = dx / length * halfWidth;
  return {{start.x + nx, start.y + ny}, {end.x + nx, end.y + ny},
          {end.x - nx, end.y - ny}, {start.x - nx, start.y - ny}};
}

const ArtifactCore::ImageF32x4_RGBA* textured3DCardBuffer(
    ArtifactAbstractLayer* layer, QString* sourceKind) {
  if (!layer || !layer->is3D() || layer->isAdjustmentLayer() ||
      layer->layerBlendType() !=
          ArtifactCore::LAYER_BLEND_TYPE::BLEND_NORMAL ||
      layerHasRasterizerEffectsOrMasks(layer) || layer->hasModifiers() ||
      layerHasEnabledMatteReferences(layer)) {
    return nullptr;
  }
  if (auto* imageLayer = dynamic_cast<ArtifactImageLayer*>(layer);
      imageLayer && !imageLayer->hasDepthMap() &&
          !imageLayer->sourceCropEnabled() &&
          imageLayer->hasCurrentFrameBuffer()) {
    if (sourceKind) *sourceKind = QStringLiteral("image");
    return &imageLayer->currentFrameBuffer();
  }
  if (auto* svgLayer = dynamic_cast<ArtifactSvgLayer*>(layer);
      svgLayer && svgLayer->isLoaded() && svgLayer->hasCurrentFrameBuffer()) {
    if (sourceKind) *sourceKind = QStringLiteral("svg");
    return &svgLayer->currentFrameBuffer();
  }
  if (auto* textLayer = dynamic_cast<ArtifactTextLayer*>(layer);
      textLayer && textLayer->hasCurrentFrameBuffer()) {
    if (sourceKind) *sourceKind = QStringLiteral("text");
    return &textLayer->currentFrameBuffer();
  }
  return nullptr;
}

ArtifactVideoLayer* readyVideo3DCardLayer(ArtifactAbstractLayer* layer,
                                          int64_t timelineFrame) {
  if (!layer || !layer->is3D() || layer->isAdjustmentLayer() ||
      layer->layerBlendType() !=
          ArtifactCore::LAYER_BLEND_TYPE::BLEND_NORMAL ||
      layerHasRasterizerEffectsOrMasks(layer) || layer->hasModifiers() ||
      layerHasEnabledMatteReferences(layer)) {
    return nullptr;
  }
  auto* videoLayer = dynamic_cast<ArtifactVideoLayer*>(layer);
  return videoLayer && videoLayer->isLoaded() &&
                 videoLayer->isFrameCached(timelineFrame)
             ? videoLayer
             : nullptr;
}

QColor toQColor(const FloatColor &color) {

  return QColor::fromRgbF(color.r(), color.g(), color.b(), color.a());

}

ArtifactCore::Light makeSceneLightFromLayer(const ArtifactLightLayer* layer,

                                            const RationalTime& time)

{

  // The renderer-neutral conversion lives on the layer so the viewport and

  // the offline Render Queue produce identical light values. `time` stays in

  // the signature for existing call sites; animated values read currentFrame().

  static_cast<void>(time);

  return layer ? layer->toSceneLight() : ArtifactCore::Light{};

}




// Mirrors MeshRenderer::Impl::MaxSceneLights (ArtifactCore). Kept as a literal
// because the constant is private to that class; the shader hardcodes the same
// 8 in `min(SceneLightingMeta.x, 8u)`.

// Dedupes the overflow warning to one line per distinct dropped count so a
// long timeline does not flood the log, while still surfacing the change when
// the user adds or removes lights.
void reportSceneLightOverflow(size_t lightCount, size_t maxLights) {

  static thread_local size_t lastReported = 0;

  if (lastReported == lightCount) {

    return;

  }

  lastReported = lightCount;

  qWarning().noquote() << QStringLiteral(

      "[SceneLighting] %1 light layers are active but the forward path supports "

      "%2. The extra %3 are ignored; the layers last in order are the ones "

      "dropped.")

                               .arg(lightCount)

                               .arg(maxLights)

                               .arg(lightCount - maxLights);

}



bool lightAppliesToLayer(const ArtifactLightLayer* light,

                         const ArtifactAbstractLayer* targetLayer)

{

  // Link-mode parsing lives on the layer so the viewport and offline paths

  // cannot drift.

  return light && light->affectsLayer(targetLayer);

}



std::vector<ArtifactCore::Light> filterSceneLightsForLayer(

    const ArtifactAbstractLayer* targetLayer,

    const std::vector<SceneLightEntry>& sceneLights)

{

  std::vector<ArtifactCore::Light> filtered;

  if (!targetLayer) {

    return filtered;

  }



  const auto* modelLayer = dynamic_cast<const Artifact3DLayer*>(targetLayer);

  if (modelLayer && !modelLayer->affectedByLights()) {

    return filtered;

  }



  filtered.reserve(sceneLights.size());

  for (const auto& entry : sceneLights) {

    if (!entry.source || !entry.source->isVisible()) {

      continue;

    }

    if (lightAppliesToLayer(entry.source, targetLayer)) {

      filtered.push_back(entry.light);

    }

  }

  return filtered;

}



QString buildLayerSurfaceCacheKey(ArtifactAbstractLayer *layer,

                                  const QImage &surface, int64_t frameNumber,

                                  quint64 surfaceGeneration) {

  if (!layer) {

    return QString();

  }



  QString key = layer->id().toString();

  key +=

      QStringLiteral("|size=%1x%2").arg(surface.width()).arg(surface.height());

  const auto *composition =
      static_cast<ArtifactAbstractComposition *>(layer->composition());
  const int64_t layerFrame = layer->currentFrame();
  const int64_t compositionFrame = composition
      ? composition->framePosition().framePosition()
      : layerFrame;
  key += QStringLiteral("|colorPipeline=%1")
             .arg(composition
                      ? composition->colorPipelineVersion()
                      : ArtifactAbstractComposition::CanonicalColorPipelineVersion);

  key += QStringLiteral("|generation=%1").arg(surfaceGeneration);
  key += QStringLiteral("|maskRevision=%1").arg(layer->maskRevision());
  if (layer->hasCachedAnimatedPropertiesWithPrefix(QStringLiteral("mask."))) {
    key += QStringLiteral("|maskFrame=%1:%2:%3")
               .arg(frameNumber)
               .arg(layerFrame)
               .arg(compositionFrame);
  }
  key += QStringLiteral("|effectRevision=%1").arg(layer->effectRevision());
  // Source-time-aware cache key: timeline frame alone collides when a remap
  // or stop-motion sample resolves to a different/held source frame.
  if (layer->hasSourceTimeMapping()) {
   if (frameNumber != std::numeric_limits<int64_t>::min()) {
    const double mappedSource = layer->getSourceFrameAtCompFrame(frameNumber);
    key += QStringLiteral("|sourceTime=%1:%2:%3:%4:%5")
               .arg(mappedSource, 0, 'g', 17)
               .arg(static_cast<int>(layer->timeRemapFrameBlendMode()))
               .arg(layer->timeRemapFrameBlendAmount(), 0, 'g', 9)
               .arg(layer->isStopMotionSamplingEnabled() ? 1 : 0)
               .arg(layer->stopMotionSamplingFrameRate(), 0, 'g', 17);
   } else {
    key += QStringLiteral("|sourceTime=noframe:%1:%2:%3:%4")
               .arg(static_cast<int>(layer->timeRemapFrameBlendMode()))
               .arg(layer->timeRemapFrameBlendAmount(), 0, 'g', 9)
               .arg(layer->isStopMotionSamplingEnabled() ? 1 : 0)
               .arg(layer->stopMotionSamplingFrameRate(), 0, 'g', 17);
   }
  }
  // Do not use QImage::cacheKey() as a generic layer identity here. Solid and
  // gradient layers create a fresh temporary QImage on every draw, even when
  // their content is unchanged, which would force a surface/GPU-cache miss on
  // every frame. Image/SVG/sequence identities are encoded by their typed
  // cache-key branches below (source version and, for animated effects,
  // frame number).
  // Layer opacity is applied at draw time (see baseOpacity below), after the
  // processed surface is recovered from cache. Keep it out of this identity so
  // opacity-only edits can reuse the rasterized surface and only re-composite.

  if (layer->hasAnimatedEffectProperties() ||
      (layer->effectEnvelope().enabled && layer->effectCount() > 0)) {
    key += QStringLiteral("|effectFrame=%1:%2:%3")
               .arg(frameNumber)
               .arg(layerFrame)
               .arg(compositionFrame);
  }



  const auto rgbaKey = [](float r, float g, float b, float a) {
    return QStringLiteral("%1,%2,%3,%4")
        .arg(r, 0, 'g', 9)
        .arg(g, 0, 'g', 9)
        .arg(b, 0, 'g', 9)
        .arg(a, 0, 'g', 9);
  };
  const auto hasAnimatedGradient = [](ArtifactAbstractLayer *target) {
    return target && target->hasCachedAnimatedPropertiesWithPrefix(
                         QStringLiteral("solid.gradient"));
  };

  if (auto *solidImage = dynamic_cast<ArtifactSolidImageLayer *>(layer)) {
    const QRectF bounds = solidImage->localBounds();
    key += QStringLiteral(
               "|solidImage|color=%1|fill=%2|g0=%3|g1=%4|ang=%5|rev=%6|cx=%7|cy=%8|scale=%9|off=%10|bounds=%11x%12")
               .arg(rgbaKey(solidImage->color().r(), solidImage->color().g(),
                            solidImage->color().b(), solidImage->color().a()))
               .arg(static_cast<int>(solidImage->fillType()))
               .arg(rgbaKey(solidImage->gradientStartColor().r(),
                            solidImage->gradientStartColor().g(),
                            solidImage->gradientStartColor().b(),
                            solidImage->gradientStartColor().a()))
               .arg(rgbaKey(solidImage->gradientEndColor().r(),
                            solidImage->gradientEndColor().g(),
                            solidImage->gradientEndColor().b(),
                            solidImage->gradientEndColor().a()))
               .arg(solidImage->gradientAngleDegrees(), 0, 'g', 9)
               .arg(solidImage->gradientReverse() ? 1 : 0)
               .arg(solidImage->gradientCenterX(), 0, 'g', 9)
               .arg(solidImage->gradientCenterY(), 0, 'g', 9)
               .arg(solidImage->gradientScale(), 0, 'g', 9)
               .arg(solidImage->gradientOffset(), 0, 'g', 9)
               .arg(bounds.width(), 0, 'g', 17)
               .arg(bounds.height(), 0, 'g', 17);
    if (hasAnimatedGradient(solidImage)) {
      key += QStringLiteral("|gradientFrame=%1:%2:%3")
                 .arg(frameNumber)
                 .arg(layerFrame)
                 .arg(compositionFrame);
    }
    return key;
  }

  if (auto *imageLayer = dynamic_cast<ArtifactImageLayer *>(layer)) {

    key += QStringLiteral(
               "|image|src=%1|rev=%2|fit=%3|size=%4x%5|cs=%6|tf=%7|crop=%8|seq=%9|content=%10")

               .arg(imageLayer->sourcePath())

               .arg(imageLayer->sourceVersion())

               .arg(imageLayer->fitToLayer() ? 1 : 0)

               .arg(surface.width())

               .arg(surface.height())

               .arg(imageLayer->inputColorSpace())

               .arg(imageLayer->inputTransferFunction())
               .arg(imageLayer->sourceCropRevision())
               .arg(imageLayer->isImageSequence()
                        ? imageLayer->sequenceCachedFrameIndex()
                        : -1)
               .arg(imageLayer->isImageSequence()
                        ? imageLayer->sequenceCachedFrameContentKey()
                        : 0);

    const bool animatedSourceCrop =
        imageLayer->hasCachedAnimatedPropertiesWithPrefix(
            QStringLiteral("sourceCrop."));
    if (animatedSourceCrop) {
      key += QStringLiteral("|cropFrame=%1:%2:%3")
                 .arg(frameNumber)
                 .arg(layerFrame)
                 .arg(compositionFrame);
    }

    return key;

  }



  if (auto *shapeLayer = dynamic_cast<ArtifactShapeLayer *>(layer)) {
    const bool animated = shapeLayer->hasPathKeyframes() ||
        shapeLayer->hasCachedAnimatedPropertiesWithPrefix(
            QStringLiteral("shape."));
    key += QStringLiteral("|shape|w=%1|h=%2|type=%3")
               .arg(shapeLayer->shapeWidth())
               .arg(shapeLayer->shapeHeight())
               .arg(static_cast<int>(shapeLayer->shapeType()));
    if (animated) {
      key += QStringLiteral("|frame=%1:%2:%3")
                 .arg(frameNumber)
                 .arg(layerFrame)
                 .arg(compositionFrame);
    }
    key += QStringLiteral("|shapeRevision=%1")
               .arg(shapeLayer->contentRevision());
    return key;
  }

  if (auto *svgLayer = dynamic_cast<ArtifactSvgLayer *>(layer)) {

    key += QStringLiteral("|svg|src=%1|rev=%2|fit=%3|size=%4x%5")

               .arg(svgLayer->sourcePath())

               .arg(svgLayer->sourceVersion())

               .arg(svgLayer->fitToLayer() ? 1 : 0)

               .arg(surface.width())

               .arg(surface.height());

    return key;

  }



  if (auto *videoLayer = dynamic_cast<ArtifactVideoLayer *>(layer)) {

    static const bool profileVideoLayerRendering =
        qEnvironmentVariableIsSet("ARTIFACT_VIDEO_PREVIEW_PROFILE_UPLOAD") &&
        qEnvironmentVariable("ARTIFACT_VIDEO_PREVIEW_PROFILE_UPLOAD") !=
            QStringLiteral("0");

    key += QStringLiteral("|video|src=%1|rev=%2|frame=%3|proxy=%4|size=%5x%6")

               .arg(videoLayer->sourcePath())

               .arg(videoLayer->sourceVersion())

               .arg(QStringLiteral("%1:%2:%3")
                        .arg(frameNumber)
                        .arg(layerFrame)
                        .arg(compositionFrame))

               .arg(static_cast<int>(videoLayer->proxyQuality()))

               .arg(surface.width())

               .arg(surface.height());

    return key;

  }



  if (auto *textLayer = dynamic_cast<ArtifactTextLayer *>(layer)) {
    key += QStringLiteral("|text|rev=%1")
               .arg(textLayer->contentRevision());
    // Source text, ordinary text properties, and animator stacks can alter
    // the resolved glyph surface without an authoring mutation.
    if (textLayer->hasSourceTextKeyframes() ||
        textLayer->hasAnimatedTextProperties() ||
        textLayer->animatorCount() > 0) {
      key += QStringLiteral("|textFrame=%1:%2:%3")
                 .arg(frameNumber)
                 .arg(layerFrame)
                 .arg(compositionFrame);
    }

    return key;

  }



  // Precomposition surfaces depend on the referenced composition's revision,
  // sampled child frame, and instance overrides. Until all of those inputs
  // have a stable cache identity, leave unsupported layer types uncached.
  return QString();

}

// Renderer-owned, bounded GPU results for spatially constant pointwise inputs.
// No global device state: a backend/context replacement invalidates all entries.




// Conservative view-frustum rejection for model layers. Side planes plus the
// behind-camera case are enough for viewport culling and avoid depending on
// whether the projection uses [-1,1] or [0,1] depth, or on reversed-Z.
// Skinned and blend-shape meshes are classified after the caller has advanced
// the pose, so the mesh bounds already describe the vertices that will draw.

static BoxFrustumClass classifyBoxFrustum(const QMatrix4x4& mvp,
                                          const QVector3D& minB,
                                          const QVector3D& maxB) {
  const std::array<QVector3D, 8> corners{{
      {minB.x(), minB.y(), minB.z()},
      {maxB.x(), minB.y(), minB.z()},
      {minB.x(), maxB.y(), minB.z()},
      {maxB.x(), maxB.y(), minB.z()},
      {minB.x(), minB.y(), maxB.z()},
      {maxB.x(), minB.y(), maxB.z()},
      {minB.x(), maxB.y(), maxB.z()},
      {maxB.x(), maxB.y(), maxB.z()}}};

  bool allOutsideLeft = true;
  bool allOutsideRight = true;
  bool allOutsideTop = true;
  bool allOutsideBottom = true;
  bool allBehindCamera = true;
  for (const QVector3D& corner : corners) {
    const QVector4D clip = mvp * QVector4D(corner, 1.0f);
    const float w = clip.w();
    if (!std::isfinite(w) || !std::isfinite(clip.x()) ||
        !std::isfinite(clip.y())) {
      return BoxFrustumClass::Unknown;
    }
    allBehindCamera &= w <= 0.0f;
    if (w <= 0.0f) {
      allOutsideLeft = false;
      allOutsideRight = false;
      allOutsideTop = false;
      allOutsideBottom = false;
      continue;
    }
    allOutsideLeft &= clip.x() < -w;
    allOutsideRight &= clip.x() > w;
    allOutsideTop &= clip.y() > w;
    allOutsideBottom &= clip.y() < -w;
  }
  if (allBehindCamera || allOutsideLeft || allOutsideRight ||
      allOutsideTop || allOutsideBottom) {
    return BoxFrustumClass::Outside;
  }
  return BoxFrustumClass::Intersects;
}

ModelLayerFrustumCullingDecision classifyModelLayerFrustum(
    const Artifact3DLayer& layer, const QMatrix4x4& view,
    const QMatrix4x4& proj) {
  ModelLayerFrustumCullingDecision decision;
  const auto& mesh = layer.mesh();
  if (mesh.vertexCount() <= 0) {
    return decision;
  }
  const QVector3D minB = mesh.boundingBoxMin();
  const QVector3D maxB = mesh.boundingBoxMax();
  if (!std::isfinite(minB.x()) || !std::isfinite(minB.y()) ||
      !std::isfinite(minB.z()) || !std::isfinite(maxB.x()) ||
      !std::isfinite(maxB.y()) || !std::isfinite(maxB.z())) {
    return decision;
  }
  if (minB.x() > maxB.x() || minB.y() > maxB.y() || minB.z() > maxB.z()) {
    return decision;
  }

  // Artifact3DLayer::draw() applies only this layer's own transform (the
  // parent chain is not composed into the model matrix) and samples it at the
  // layer's current frame, not the global composition frame. Rebuild the same
  // matrix so culling matches animated/time-remapped layers.
  const double compositionFps = std::isfinite(layer.compositionFrameRate()) &&
                                        layer.compositionFrameRate() > 0.0
                                    ? layer.compositionFrameRate()
                                    : 30.0;
  const RationalTime modelTime(layer.currentFrame(), compositionFps);
  const auto transformSnapshot = layer.transform3D().snapshotAt(modelTime);
  QMatrix4x4 modelMatrix;
  modelMatrix.setToIdentity();
  modelMatrix.translate(transformSnapshot.positionX,
                        transformSnapshot.positionY,
                        transformSnapshot.positionZ);
  modelMatrix.rotate(transformSnapshot.rotationX, 1.0f, 0.0f, 0.0f);
  modelMatrix.rotate(transformSnapshot.rotationY, 0.0f, 1.0f, 0.0f);
  modelMatrix.rotate(transformSnapshot.rotationZ, 0.0f, 0.0f, 1.0f);
  modelMatrix.scale(transformSnapshot.scaleX, transformSnapshot.scaleY,
                    transformSnapshot.scaleZ);
  modelMatrix.translate(-transformSnapshot.anchorX, -transformSnapshot.anchorY,
                        -transformSnapshot.anchorZ);
  const QMatrix4x4 baseMvp = proj * view * modelMatrix;
  // The combined mesh bounds cover the single-instance paths (including the
  // single-instance-per-material-slot import case).
  BoxFrustumClass baseClass = classifyBoxFrustum(baseMvp, minB, maxB);
  if (baseClass == BoxFrustumClass::Unknown) {
    return decision;
  }
  bool anyInstanceIntersects = baseClass == BoxFrustumClass::Intersects;
  if (!anyInstanceIntersects) {
    // Multi-primitive sources concatenate their geometry into mesh() and place
    // each material span with a hierarchy-local transform. Test the combined
    // bounds under every transform that the draw path can apply; keeping the
    // layer if any box intersects stays conservative for both instance modes.
    for (const QMatrix4x4& local : layer.meshLocalTransforms()) {
      const BoxFrustumClass instanceClass = classifyBoxFrustum(
          baseMvp * local, minB, maxB);
      if (instanceClass != BoxFrustumClass::Outside) {
        anyInstanceIntersects = true;
        break;
      }
    }
  }

  decision.tested = true;
  decision.culled = !anyInstanceIntersects;
  return decision;
}


// Extracted from the applySurfaceAndDraw lambda in
// ArtifactCompositionRenderControllerLayerDrawing.cpp so the
// lambda body does not consume this translation unit's budget.
bool applySurfaceAndDrawForLayer(LayerDrawingParams& params, QImage surface,
                                 const QRectF& rect, bool allowSurfaceCache) {
  auto& layer = params.layer;
  auto& renderer = params.renderer;
  auto& matteSourceResolver = params.matteSourceResolver;
  auto& surfaceCache = params.surfaceCache;
  auto& surfaceCacheDiagnosticsEnabled = params.surfaceCacheDiagnosticsEnabled;
  auto& surfaceCacheHitCounts = params.surfaceCacheHitCounts;
  auto& surfaceCacheMissCounts = params.surfaceCacheMissCounts;
  auto& surfaceCacheBuildCounts = params.surfaceCacheBuildCounts;
  auto& gpuTextureCacheManager = params.gpuTextureCacheManager;
  auto& cacheFrameNumber = params.cacheFrameNumber;
  auto& surfaceGeneration = params.surfaceGeneration;
  auto& lod = params.lod;
  auto& interactiveDraft = params.interactiveDraft;
  auto& deferRasterizerEffectsToGpu = params.deferRasterizerEffectsToGpu;
  auto& opacityOverride = params.opacityOverride;
  auto& globalTransform4x4 = params.globalTransform4x4;


    if (surface.isNull()) {

      return false;

    }



    const float overscanPixels = layerOverscanPixels(layer);
    const QRectF outputRect = overscanPixels > 0.0f
        ? rect.adjusted(-overscanPixels, -overscanPixels, overscanPixels, overscanPixels)
        : rect;

    QHash<ArtifactCore::Id, QImage> resolvedMatteSources;

    QString matteSourceSignature;

    if (matteSourceResolver && layerHasEnabledMatteReferences(layer)) {

      for (const auto &ref : layer->matteReferences()) {

        if (!ref.enabled || ref.sourceLayerId.isNil() ||
            ref.sourceLayerId == layer->id()) {

          continue;

        }

        QImage source = (*matteSourceResolver)(ref.sourceLayerId);

        if (source.isNull()) {

          matteSourceSignature +=

              QStringLiteral("|matte=%1:null").arg(ref.sourceLayerId.toString());

          continue;

        }

        matteSourceSignature +=

            QStringLiteral("|matte=%1:%2:%3x%4:type=%5:blend=%6:fit=%7:opacity=%8:invert=%9")

                .arg(ref.sourceLayerId.toString())

                .arg(static_cast<qulonglong>(source.cacheKey()))

                .arg(source.width())

                .arg(source.height())
                .arg(static_cast<int>(ref.type))
                .arg(static_cast<int>(ref.blendMode))
                .arg(static_cast<int>(ref.fitMode))
                .arg(ref.opacity, 0, 'g', 9)
                .arg(ref.invert ? 1 : 0);

        resolvedMatteSources.insert(ref.sourceLayerId, std::move(source));

      }

    }



    const QString ownerId = layer->id().toString();

    const float effectResolutionScale = interactiveDraft
        ? 0.25f
        : lod == DetailLevel::Low
              ? 0.25f
              : lod == DetailLevel::Medium ? 0.5f : 1.0f;
    QString cacheSignature = buildLayerSurfaceCacheKey(
        layer, surface, cacheFrameNumber, surfaceGeneration);
    if (!cacheSignature.isEmpty()) {
      cacheSignature += QStringLiteral("|interactiveDraft=%1")
                            .arg(interactiveDraft ? 1 : 0);

      cacheSignature += QStringLiteral("|effectScale=%1")
                            .arg(effectResolutionScale, 0, 'f', 2);

      cacheSignature += QStringLiteral("|gpuPointwise=%1")
                            .arg(deferRasterizerEffectsToGpu ? 1 : 0);

      cacheSignature += QStringLiteral("|overscan=%1")
                            .arg(overscanPixels, 0, 'f', 3);

      cacheSignature += matteSourceSignature;
    }

    QString gpuOwnerId = ownerId;
    QString gpuCacheSignature = cacheSignature;
    if (!allowSurfaceCache && matteSourceSignature.isEmpty()) {
      if (auto* imageLayer = dynamic_cast<ArtifactImageLayer*>(layer);
          imageLayer && imageLayer->canShareSourceGpuTexture()) {
        const auto version = imageLayer->sourceVersion();
        if (version > 0) {
          gpuOwnerId = QStringLiteral("asset:%1").arg(
              imageLayer->sourceAssetId().toString(QUuid::WithoutBraces));
          gpuCacheSignature =
              QStringLiteral("image-f32:v%1|cs=%2|tf=%3")
                  .arg(version)
                  .arg(imageLayer->inputColorSpace())
                  .arg(imageLayer->inputTransferFunction());
        }
      }
    }

    auto applyResolvedMattes = [&](QImage& targetSurface) {
      if (targetSurface.isNull() || resolvedMatteSources.isEmpty()) {
        return;
      }

      const std::function<QImage(const ArtifactCore::Id&)> cachedResolver =
          [&resolvedMatteSources](const ArtifactCore::Id& id) {
            return resolvedMatteSources.value(id);
          };

      applyLayerMatteToSurface(layer, targetSurface, cachedResolver);
    };

    auto applyResolvedMattesF32 = [&](ArtifactCore::ImageF32x4_RGBA& targetSurface) {
      if (targetSurface.isEmpty() || resolvedMatteSources.isEmpty()) {
        return;
      }

      const std::function<QImage(const ArtifactCore::Id&)> cachedResolver =
          [&resolvedMatteSources](const ArtifactCore::Id& id) {
            return resolvedMatteSources.value(id);
          };
      applyLayerMatteToSurface(layer, targetSurface, cachedResolver);
    };

    const QString cacheSlotKey =

        ownerId + (interactiveDraft ? QStringLiteral("|draft")

                                    : QStringLiteral("|full"));

    LayerSurfaceCacheEntry *cacheEntry = nullptr;
    ArtifactCore::SharedPtr<ArtifactCore::ImageF32x4_RGBA> directProcessedBuffer;



    const bool useSurfaceCache = surfaceCache && !cacheSignature.isEmpty();



    if (useSurfaceCache) {

      auto cacheIt = surfaceCache->find(cacheSlotKey);

      if (cacheIt != surfaceCache->end() && cacheIt->ownerId == ownerId &&

          cacheIt->cacheSignature == cacheSignature &&

          (!cacheIt->processedSurface.isNull() || cacheIt->processedBuffer)) {

        if (surfaceCacheDiagnosticsEnabled && *surfaceCacheDiagnosticsEnabled &&
            surfaceCacheHitCounts) {
          ++(*surfaceCacheHitCounts)[cacheSlotKey];
        }
        cacheEntry = &(*cacheIt);
        directProcessedBuffer = cacheEntry->processedBuffer;

        if (!cacheIt->processedSurface.isNull()) {

          surface = cacheIt->processedSurface;

        }

      } else {

        if (surfaceCacheDiagnosticsEnabled && *surfaceCacheDiagnosticsEnabled &&
            surfaceCacheMissCounts) {
          ++(*surfaceCacheMissCounts)[cacheSlotKey];
        }
        ArtifactCore::SharedPtr<ArtifactCore::ImageF32x4_RGBA> processedBuffer;

        if (allowSurfaceCache) {

          ArtifactCore::ImageF32x4_RGBA processed;

          // Downsampling already controls preview cost. Skipping the rasterizer
          // here makes Blur and Gaussian Blur disappear in Draft/interactive views.
          if (buildRasterizedSurfaceBuffer(
                  layer, surface, &processed, interactiveDraft,
                  effectResolutionScale, deferRasterizerEffectsToGpu)) {

            processedBuffer =
                ArtifactCore::makeShared<ArtifactCore::ImageF32x4_RGBA>(processed);
            directProcessedBuffer = processedBuffer;

          }

        }

        if (processedBuffer && !resolvedMatteSources.isEmpty()) {
          applyResolvedMattesF32(*processedBuffer);
          directProcessedBuffer = processedBuffer;
        } else {
          applyResolvedMattes(surface);
        }



        LayerSurfaceCacheEntry entry;

        entry.ownerId = ownerId;

        entry.cacheSignature = cacheSignature;

        entry.processedBuffer = processedBuffer;

        entry.processedSurface = processedBuffer ? QImage{} : surface;

        entry.frameNumber = cacheFrameNumber;

        if (gpuTextureCacheManager &&

            layerUsesGpuTextureCacheForCompositionView(layer)) {

          if (entry.processedBuffer) {

            entry.gpuTextureHandle = gpuTextureCacheManager->acquireOrCreate(

                gpuOwnerId, gpuCacheSignature, *entry.processedBuffer);

          } else {

            entry.gpuTextureHandle = gpuTextureCacheManager->acquireOrCreate(

                gpuOwnerId, gpuCacheSignature, surface);

          }

        }

        (*surfaceCache)[cacheSlotKey] = entry;
        if (surfaceCacheDiagnosticsEnabled && *surfaceCacheDiagnosticsEnabled &&
            surfaceCacheBuildCounts) {
          ++(*surfaceCacheBuildCounts)[cacheSlotKey];
        }

        cacheEntry = &(*surfaceCache)[cacheSlotKey];
        directProcessedBuffer = cacheEntry->processedBuffer;

      }

    } else if (allowSurfaceCache) {

      ArtifactCore::ImageF32x4_RGBA processed;

      if (buildRasterizedSurfaceBuffer(
              layer, surface, &processed, interactiveDraft,
              effectResolutionScale, deferRasterizerEffectsToGpu) &&

          !processed.isEmpty()) {
        directProcessedBuffer =
            ArtifactCore::makeShared<ArtifactCore::ImageF32x4_RGBA>(processed);

      }

      if (directProcessedBuffer && !resolvedMatteSources.isEmpty()) {
        applyResolvedMattesF32(*directProcessedBuffer);
      } else if (!directProcessedBuffer) {
        applyResolvedMattes(surface);
      }

    }



    const float baseOpacity =

        (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());

    drawWithClonerEffect(

        layer, globalTransform4x4,

        [&](const QMatrix4x4 &instanceTransform, float instanceWeight) {

          const float finalOpacity = baseOpacity * instanceWeight;



          if (gpuTextureCacheManager && cacheEntry &&

              layerUsesGpuTextureCacheForCompositionView(layer)) {

            if (!gpuTextureCacheManager->isValid(

                    cacheEntry->gpuTextureHandle)) {

              const QImage &uploadSurface =

                  cacheEntry->processedSurface.isNull()

                      ? surface

                      : cacheEntry->processedSurface;

              if (cacheEntry->processedBuffer) {

                cacheEntry->gpuTextureHandle =

                    gpuTextureCacheManager->acquireOrCreate(

                        gpuOwnerId, gpuCacheSignature,

                        *cacheEntry->processedBuffer);

              } else {

                cacheEntry->gpuTextureHandle =

                    gpuTextureCacheManager->acquireOrCreate(

                        gpuOwnerId, gpuCacheSignature, uploadSurface);

              }

            }

            const auto binding = gpuTextureCacheManager->bindingRecord(

                cacheEntry->gpuTextureHandle);

            if (binding.isValid()) {

              renderer->drawSpriteTransformed(

                  static_cast<float>(outputRect.x()), static_cast<float>(outputRect.y()),

                  static_cast<float>(outputRect.width()),

                  static_cast<float>(outputRect.height()), instanceTransform, binding.srv,

                  finalOpacity);

              return;

            }

            directProcessedBuffer = cacheEntry->processedBuffer;

          }



          if (directProcessedBuffer && !directProcessedBuffer->isEmpty()) {
            renderer->drawSpriteTransformed(
                static_cast<float>(outputRect.x()), static_cast<float>(outputRect.y()),
                static_cast<float>(outputRect.width()),
                static_cast<float>(outputRect.height()), instanceTransform,
                *directProcessedBuffer, finalOpacity);
          } else {
            renderer->drawSpriteTransformed(
                static_cast<float>(outputRect.x()), static_cast<float>(outputRect.y()),
                static_cast<float>(outputRect.width()),
                static_cast<float>(outputRect.height()), instanceTransform, surface,
                finalOpacity);
          }

        });

    return true;

}

} // namespace Artifact
