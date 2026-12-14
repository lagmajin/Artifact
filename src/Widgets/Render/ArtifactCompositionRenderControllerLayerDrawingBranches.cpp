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
import Image.ImageF32x4_RGBA;
import Artifact.Layer.InitParams;
import Artifact.Render.IRenderer;
import Artifact.Layer.Abstract;
import Artifact.Layer.Svg;
import Artifact.Layer.CloneEffectSupport;
import Artifact.Layer.Image;
import Artifact.Layers.SolidImage;
import Artifact.Tool.PuppetTool;
import Artifact.Layer.Shape;
import Artifact.Application.Manager;
import :RasterEffects;

namespace Artifact {

bool drawSolidImageLayerBlock(LayerDrawingParams& params) {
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
  if (auto *solidImage = dynamic_cast<ArtifactSolidImageLayer *>(layer)) {

    const auto color = solidImage->color();

    if (layerHasRasterizerEffectsOrMasks(layer)) {
      const QSize surfaceSize(

          std::max(1, static_cast<int>(std::ceil(localRect.width()))),

          std::max(1, static_cast<int>(std::ceil(localRect.height()))));

      QImage surface(surfaceSize, QImage::Format_ARGB32_Premultiplied);
      if (solidImage->fillType() != ArtifactSolidFillType::Solid) {
        surface = solidImage->toQImage();
      } else {
        surface.fill(toQColor(color));
      }

      applySurfaceAndDraw(surface, localRect, true);

    } else {

      const float baseOpacity =

          (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());

      if (solidImage->fillType() != ArtifactSolidFillType::Solid) {
        drawWithClonerEffect(
            layer, globalTransform4x4,
            [&](const QMatrix4x4 &instanceTransform, float instanceWeight) {
              renderer->drawGradientRectTransformed(
                  static_cast<float>(localRect.x()), static_cast<float>(localRect.y()),
                  static_cast<float>(localRect.width()), static_cast<float>(localRect.height()),
                  instanceTransform, solidImage->gradientStartColor(), solidImage->gradientEndColor(),
                  static_cast<int>(solidImage->fillType()), solidImage->gradientAngleDegrees(),
                  solidImage->gradientReverse(), solidImage->gradientCenterX(), solidImage->gradientCenterY(),
                  solidImage->gradientScale(), solidImage->gradientOffset(), baseOpacity * instanceWeight);
            });
        return true;
      }

      drawWithClonerEffect(

          layer, globalTransform4x4,

          [&](const QMatrix4x4 &instanceTransform, float instanceWeight) {

            renderer->drawSolidRectTransformed(

                static_cast<float>(localRect.x()),

                static_cast<float>(localRect.y()),

                static_cast<float>(localRect.width()),

                static_cast<float>(localRect.height()), instanceTransform,

                color, baseOpacity * instanceWeight);

          });

    }

    return true;

  }
  return false;
}

bool drawImageLayerBlock(LayerDrawingParams& params) {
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
  if (auto *imageLayer = dynamic_cast<ArtifactImageLayer *>(layer)) {

    // A supported rasterizer stack is applied after this layer has been drawn
    // into the reusable GPU layer target. Keep the non-destructive deformer in
    // that path too; CPU-only effects and masks still use the surface fallback.
    const bool canDeformOnGpu = !layer->hasMasks() &&
        (!layerHasRasterizerEffectsOrMasks(layer) ||
         deferRasterizerEffectsToGpu);
    if (canDeformOnGpu &&
        imageLayer->hasCurrentFrameBuffer()) {

      const ArtifactCore::ImageF32x4_RGBA &buffer =

          imageLayer->currentFrameBuffer();

      const float baseOpacity =

          (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());

      auto* application = ArtifactApplicationManager::instance();
      auto* puppetTool = application ? application->puppetTool() : nullptr;
      imageLayer->refreshAnimatedSourceCrop();
      const SourceCropDrawLayout cropLayout =
          imageLayer->sourceCropDrawLayout();
      const QRect sourceRect = cropLayout.sourcePixelRect.intersected(
          QRect(0, 0, buffer.width(), buffer.height()));
      const QRectF drawRect = cropLayout.outputLocalRect.isValid() &&
              cropLayout.outputLocalRect.width() > 0.0 &&
              cropLayout.outputLocalRect.height() > 0.0
          ? cropLayout.outputLocalRect : localRect;
      const QRectF uvRect(
          static_cast<qreal>(sourceRect.x()) / buffer.width(),
          static_cast<qreal>(sourceRect.y()) / buffer.height(),
          static_cast<qreal>(sourceRect.width()) / buffer.width(),
          static_cast<qreal>(sourceRect.height()) / buffer.height());
      const bool hasStableSourceIdentity =
          !imageLayer->hasTemporarySourceOverride();
      Diligent::ITextureView* sourceTexture = renderer->textureForImage(
          buffer,
          hasStableSourceIdentity ? imageLayer->sourceAssetId() : QUuid{},
          hasStableSourceIdentity ? imageLayer->sourceVersion() : 0,
          hasStableSourceIdentity && imageLayer->isImageSequence()
              ? imageLayer->sequenceCachedFrameContentKey() : 0);

      static const QString clonerTestDiagnosticPath = [] {
        const QString outputPath = qEnvironmentVariable(
            "ARTIFACT_UI_TEST_CLONER_RENDER_OUTPUT");
        return outputPath.isEmpty()
            ? QString{}
            : outputPath + QStringLiteral(".route.txt");
      }();
      static bool clonerTestDiagnosticWritten = false;
      bool gpuGridHandled = false;
      int gpuGridDrawCount = 0;
      int gpuGridFallbackCount = 0;
      QStringList clonerWeightTrace;
      if (sourceTexture && !imageLayer->sourceCropEnabled() &&
          cropLayout.localTransform.isIdentity()) {
        struct ClonerSpriteDrawContext {
          ArtifactIRenderer* renderer = nullptr;
          ArtifactImageLayer* imageLayer = nullptr;
          ArtifactPuppetTool* puppetTool = nullptr;
          Diligent::ITextureView* texture = nullptr;
          QRectF rect;
          QRectF uvRect;
          QMatrix4x4 baseTransform;
          float opacity = 1.0f;
          int* gpuGridDrawCount = nullptr;
          int* gpuGridFallbackCount = nullptr;
          QStringList* weightTrace = nullptr;
        };
        ClonerSpriteDrawContext drawContext{
            renderer, imageLayer, puppetTool, sourceTexture, drawRect, uvRect,
            globalTransform4x4 * cropLayout.localTransform, baseOpacity,
            &gpuGridDrawCount, &gpuGridFallbackCount, &clonerWeightTrace};
        const auto drawClonerSprite = [](
            void* opaqueContext, const QMatrix4x4& instanceTransform,
            float instanceWeight,
            const ClonerGridPlacementRange& placementRange,
            std::uint32_t placementIndex) {
          auto* context = static_cast<ClonerSpriteDrawContext*>(opaqueContext);
          if (!context || !context->renderer || !context->imageLayer ||
              !context->texture) {
            return;
          }
          const auto& rect = context->rect;
          if (context->weightTrace && context->weightTrace->size() < 32) {
            context->weightTrace->append(QString::number(instanceWeight, 'f', 3));
          }
          if (context->puppetTool &&
              context->puppetTool->renderDeformedLayer(
                  context->renderer, context->imageLayer, instanceTransform,
                  context->opacity * instanceWeight)) {
            return;
          }
          if (placementRange.buffer &&
              context->renderer->drawSpriteTransformedClonerGrid(
                  static_cast<float>(rect.x()), static_cast<float>(rect.y()),
                  static_cast<float>(rect.width()),
                  static_cast<float>(rect.height()), context->baseTransform,
                  instanceTransform, context->texture,
                  context->opacity * instanceWeight, placementRange,
                  placementIndex)) {
            if (context->gpuGridDrawCount) {
              ++*context->gpuGridDrawCount;
            }
            return;
          }
          if (context->gpuGridFallbackCount) {
            ++*context->gpuGridFallbackCount;
          }
          context->renderer->drawSpriteTransformed(
              static_cast<float>(rect.x()), static_cast<float>(rect.y()),
              static_cast<float>(rect.width()),
              static_cast<float>(rect.height()), instanceTransform,
              context->texture, context->opacity * instanceWeight,
              context->uvRect);
        };
        gpuGridHandled = drawGpuClonerGridInstances(
            layer, renderer, globalTransform4x4 * cropLayout.localTransform,
            drawClonerSprite, &drawContext);
      }
      if (!clonerTestDiagnosticPath.isEmpty() && !clonerWeightTrace.isEmpty()) {
        QSaveFile weightFile(clonerTestDiagnosticPath +
                             QStringLiteral(".weights.txt"));
        if (weightFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
          weightFile.write(clonerWeightTrace.join(QLatin1Char(',' )).toUtf8());
          weightFile.write("\n");
          weightFile.commit();
        }
      }
      if (gpuGridHandled) {
        if (!clonerTestDiagnosticWritten &&
            !clonerTestDiagnosticPath.isEmpty()) {
          clonerTestDiagnosticWritten = true;
          QSaveFile diagnostic(clonerTestDiagnosticPath);
          if (diagnostic.open(QIODevice::WriteOnly | QIODevice::Text)) {
            const QString report =
                QStringLiteral("texture=%1 gpuReady=%2 placementHandled=%3 "
                               "gpuDraws=%4 cpuFallbackDraws=%5 crop=%6 "
                               "puppet=%7\n")
                    .arg(sourceTexture ? 1 : 0)
                    .arg(renderer->clonerGridPlacementGpuReady() ? 1 : 0)
                    .arg(gpuGridHandled ? 1 : 0)
                    .arg(gpuGridDrawCount)
                    .arg(gpuGridFallbackCount)
                    .arg(imageLayer->sourceCropEnabled() ? 1 : 0)
                    .arg(puppetTool ? 1 : 0);
            diagnostic.write(report.toUtf8());
            diagnostic.commit();
          }
        }
        return true;
      }

      drawWithClonerEffect(

          layer, globalTransform4x4,

          [&](const QMatrix4x4 &instanceTransform, float instanceWeight) {
            ++gpuGridFallbackCount;
            if (!clonerTestDiagnosticPath.isEmpty() &&
                clonerWeightTrace.size() < 32) {
              clonerWeightTrace.append(QString::number(instanceWeight, 'f', 3));
            }
            if (puppetTool && puppetTool->renderDeformedLayer(
                    renderer, imageLayer, instanceTransform,
                    baseOpacity * instanceWeight)) {
              return;
            }

            const QMatrix4x4 cropTransform =
                instanceTransform * cropLayout.localTransform;
            if (sourceTexture) {
              renderer->drawSpriteTransformed(
                  static_cast<float>(drawRect.x()),
                  static_cast<float>(drawRect.y()),
                  static_cast<float>(drawRect.width()),
                  static_cast<float>(drawRect.height()), cropTransform,
                  sourceTexture, baseOpacity * instanceWeight, uvRect);
              return;
            }
            renderer->drawSpriteTransformed(
                static_cast<float>(drawRect.x()),
                static_cast<float>(drawRect.y()),
                static_cast<float>(drawRect.width()),
                static_cast<float>(drawRect.height()),
                cropTransform, buffer, baseOpacity * instanceWeight, uvRect);

          });
      if (!clonerTestDiagnosticPath.isEmpty() && !clonerWeightTrace.isEmpty()) {
        QSaveFile weightFile(clonerTestDiagnosticPath +
                             QStringLiteral(".weights.txt"));
        if (weightFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
          weightFile.write(clonerWeightTrace.join(QLatin1Char(',')).toUtf8());
          weightFile.write("\n");
          weightFile.commit();
        }
      }
      if (!clonerTestDiagnosticWritten &&
          !clonerTestDiagnosticPath.isEmpty()) {
        clonerTestDiagnosticWritten = true;
        QSaveFile diagnostic(clonerTestDiagnosticPath);
        if (diagnostic.open(QIODevice::WriteOnly | QIODevice::Text)) {
          const QString report =
              QStringLiteral("texture=%1 gpuReady=%2 placementHandled=%3 "
                             "gpuDraws=%4 cpuFallbackDraws=%5 crop=%6 "
                             "puppet=%7\n")
                  .arg(sourceTexture ? 1 : 0)
                  .arg(renderer->clonerGridPlacementGpuReady() ? 1 : 0)
                  .arg(gpuGridHandled ? 1 : 0)
                  .arg(gpuGridDrawCount)
                  .arg(gpuGridFallbackCount)
                  .arg(imageLayer->sourceCropEnabled() ? 1 : 0)
                  .arg(puppetTool ? 1 : 0);
          diagnostic.write(report.toUtf8());
          diagnostic.commit();
        }
      }

      return true;

    }



    // Rasterizer/mask processing consumes the cropped source surface. Resolve
    // crop keyframes before toQImage() so this path matches the direct draw
    // path and its cache identity below.
    imageLayer->refreshAnimatedSourceCrop();
    const QImage img = imageLayer->toQImage();

    if (!img.isNull()) {

      applySurfaceAndDraw(img, localRect, layerHasRasterizerEffectsOrMasks(layer));
      return true;

    }

  }
  return false;
}

bool drawShapeLayerBlock(LayerDrawingParams& params) {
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
  if (auto *shapeLayer = dynamic_cast<ArtifactShapeLayer *>(layer)) {
    auto* application = ArtifactApplicationManager::instance();
    auto* puppetTool = application ? application->puppetTool() : nullptr;
    const auto prepareDeformer = [](void* context,
                                    ArtifactAbstractLayer* target) {
      return static_cast<ArtifactPuppetTool*>(context)->prepareLayerDeformation(target);
    };
    const auto mapDeformerPoint = [](void* context,
                                     ArtifactAbstractLayer* target,
                                     const QPointF& point) {
      return static_cast<ArtifactPuppetTool*>(context)->mapDeformationPoint(
          target, point);
    };
    // The composition GPU path already renders this layer into the reusable
    // per-layer RTV. When the complete rasterizer stack has a GPU node
    // representation, keep the vector draw on that target and let
    // prepareGpuLayerForBlend() run the pointwise or spatial passes. Falling through
    // to toQImage() here would rasterize with QPainter, convert on CPU, and
    // upload the same frame again.
    if (deferRasterizerEffectsToGpu && !layer->hasMasks()) {
      shapeLayer->draw(renderer, puppetTool, mapDeformerPoint,
                       prepareDeformer);
      return true;
    }
    if (layerHasRasterizerEffectsOrMasks(layer)) {
      const QImage shapeImg = shapeLayer->toQImage();
      if (!shapeImg.isNull()) {
        applySurfaceAndDraw(shapeImg, localRect, true);
        return true;
      }
    } else {
      shapeLayer->draw(renderer, puppetTool, mapDeformerPoint,
                       prepareDeformer);
      return true;
    }
  }
  return false;
}

bool drawSvgLayerBlock(LayerDrawingParams& params) {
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
  if (auto *svgLayer = dynamic_cast<ArtifactSvgLayer *>(layer)) {

    if (svgLayer->isLoaded()) {

      if (!layerHasRasterizerEffectsOrMasks(layer) &&
          svgLayer->hasCurrentFrameBuffer()) {

        const ArtifactCore::ImageF32x4_RGBA &buffer =

            svgLayer->currentFrameBuffer();

        Diligent::ITextureView* sourceTexture = renderer->textureForImage(
            buffer, QUuid(layer->id().toString()), svgLayer->sourceVersion(), 0);

        const float baseOpacity =

            (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());

        drawWithClonerEffect(

            layer, globalTransform4x4,

            [&](const QMatrix4x4 &instanceTransform, float instanceWeight) {

              if (sourceTexture) {
                renderer->drawSpriteTransformed(
                    static_cast<float>(localRect.x()),
                    static_cast<float>(localRect.y()),
                    static_cast<float>(localRect.width()),
                    static_cast<float>(localRect.height()), instanceTransform,
                    sourceTexture, baseOpacity * instanceWeight);
                return;
              }
              renderer->drawSpriteTransformed(

                  static_cast<float>(localRect.x()),

                  static_cast<float>(localRect.y()),

                  static_cast<float>(localRect.width()),

                  static_cast<float>(localRect.height()), instanceTransform,

                  buffer, baseOpacity * instanceWeight);

            });

      } else {

        const QImage svgImage = svgLayer->toQImage();

        if (!svgImage.isNull()) {

          applySurfaceAndDraw(svgImage, localRect,

                              layerHasRasterizerEffectsOrMasks(layer));
        } else {

          svgLayer->draw(renderer);

        }

      }

      return true;

    }

  }
  return false;
}

} // namespace Artifact
