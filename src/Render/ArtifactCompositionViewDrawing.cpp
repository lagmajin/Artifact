module;
#include <utility>
#include <array>

#include <QColor>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMutex>
#include <QMutexLocker>
#include <QMatrix4x4>
#include <QRectF>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QSet>
#include <QTransform>
#include <QUuid>


#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <opencv2/opencv.hpp>

//#include <QImage>

export module Artifact.Render.CompositionViewDrawing;

import Artifact.Layer.CloneEffectSupport;

import Artifact.Render.IRenderer;
import Artifact.Render.Context;
import Artifact.Render.CompositionMatteSurface;
import Artifact.Render.GPUTextureCacheManager;
import Artifact.Layer.Abstract;
import Artifact.Layer.Matte;
import Artifact.Layer.Image;
import Artifact.Layer.Svg;
import Artifact.Layer.Video;
import Asset.Manager;
import Video.VideoFrame;
import Artifact.Layer.Text;
import Artifact.Layer.Shape;
import Artifact.Layer.Solid2D;
import Artifact.Layers.SolidImage;
import Artifact.Layer.Particle;
import Artifact.Layer.MpmSand2D;
import Artifact.Layer.FormParticle;
import Artifact.Render.OffscreenComposition;
import Artifact.Layer.Composition;
import Artifact.Layer.ParametricComposition;
import Artifact.Layer.AdjustableLayer;
import Artifact.Effect.Abstract;
import Artifact.Effect.Context;
import Artifact.Mask.LayerMask;
import Artifact.Composition.Abstract;
import Memory.SharedPtr;
import Layer.Matte;
import Image.ImageF32x4_RGBA;
import Image.ImageF32x4RGBAWithCache;
import Graphics.SurfaceColorContract;
import Core.Light;
import CvUtils;
import Color.Float;
import FloatRGBA;
import Frame.Position;
import Utils.Id;
import Core.Parallel;

namespace Artifact {

export struct LayerSurfaceCacheEntry
{
  QString ownerId;
  QString cacheSignature;
  QImage processedSurface;
  ArtifactCore::SharedPtr<ArtifactCore::ImageF32x4_RGBA> processedBuffer;
  GPUTextureCacheHandle gpuTextureHandle;
  int64_t frameNumber = std::numeric_limits<int64_t>::min();
};

export struct StaticLayerGpuCacheEntry
{
  QString ownerId;
  QString cacheSignature;
  QImage processedSurface;
  ArtifactCore::SharedPtr<ArtifactCore::ImageF32x4_RGBA> processedBuffer;
  // No manager-bound texture handle is stored here. This cache is
  // process-global and shared by concurrent draw threads (live viewport +
  // offline queue) and different GPUTextureCacheManager instances; a handle
  // can only be interpreted by the instance that issued it, so binding is
  // redone per frame via acquireOrCreate (the manager's own texture cache
  // turns that into a cheap hit).
  int64_t lastFrameNumber = std::numeric_limits<int64_t>::min();
  size_t byteSize = 0;
};

export struct StaticLayerGpuCacheDiagnostics
{
  quint64 hitCount = 0;
  quint64 missCount = 0;
  int entryCount = 0;
  size_t totalBytes = 0;
};

export StaticLayerGpuCacheDiagnostics staticLayerGpuCacheDiagnostics();
export void clearStaticLayerGpuCache();
export void clearStaticLayerGpuCache(GPUTextureCacheManager* gpuTextureCacheManager);

export bool layerHasCpuRasterizerWork(ArtifactAbstractLayer* layer);
export bool layerUsesSurfaceUploadForCompositionView(ArtifactAbstractLayer* layer);
export bool layerUsesGpuTextureCacheForCompositionView(ArtifactAbstractLayer* layer);
export bool layerUsesStaticLayerGpuCacheForCompositionView(ArtifactAbstractLayer* layer);
export bool applyCompositionFinalEffectsToImage(ArtifactAbstractComposition* composition,
                                                QImage& image,
                                                DetailLevel lod = DetailLevel::High);
export bool applyCompositionFinalEffectsToBuffer(
    ArtifactAbstractComposition* composition,
    ArtifactCore::ImageF32x4_RGBA& buffer);
export void applyRasterizerEffectsAndMasksToSurface(
    ArtifactAbstractLayer* targetLayer, QImage& surface, DetailLevel lod);
export void applyRasterizerEffectsAndMasksToSurface(
    ArtifactAbstractLayer* targetLayer,
    ArtifactCore::ImageF32x4_RGBA& surface, DetailLevel lod);
export void drawLayerForCompositionView(ArtifactAbstractLayer* layer,
                                        ArtifactIRenderer *renderer,
                                        float opacityOverride = -1.0f,
                                        QString* videoDebugOut = nullptr,
                                        QHash<QString, LayerSurfaceCacheEntry>* surfaceCache = nullptr,
                                        GPUTextureCacheManager* gpuTextureCacheManager = nullptr,
                                        int64_t cacheFrameNumber = std::numeric_limits<int64_t>::min(),
                                        bool offlineRender = false,
                                        DetailLevel lod = DetailLevel::High,
                                        const std::vector<ArtifactCore::Light>* sceneLights = nullptr,
                                        const QHash<ArtifactCore::Id, QImage>* matteSourceImages = nullptr);
export using GpuClonerGridInstanceDrawCallback = void (*)(
    void*, const QMatrix4x4&, float, const ClonerGridPlacementRange&,
    std::uint32_t);
export bool drawGpuClonerGridInstances(
    const ArtifactAbstractLayer* layer, ArtifactIRenderer* renderer,
    const QMatrix4x4& baseTransform,
    GpuClonerGridInstanceDrawCallback drawCallback, void* drawContext);

export ArtifactCore::SurfaceColorDescriptor qImageCvMatSurfaceDescriptor(
    const QImage& image)
{
  if (image.format() == QImage::Format_ARGB32_Premultiplied) {
    return ArtifactCore::SurfaceColorDescriptor::legacyOpenCvBgra32Float(
        ArtifactCore::TransferFunction::sRGB,
        ArtifactCore::SurfaceAlphaMode::Premultiplied);
  }
  if (image.format() == QImage::Format_RGB32) {
    return ArtifactCore::SurfaceColorDescriptor::legacyOpenCvBgra32Float(
        ArtifactCore::TransferFunction::sRGB,
        ArtifactCore::SurfaceAlphaMode::Opaque);
  }
  if (image.format() == QImage::Format_ARGB32) {
    return ArtifactCore::SurfaceColorDescriptor::legacyOpenCvBgra32Float(
        ArtifactCore::TransferFunction::sRGB,
        ArtifactCore::SurfaceAlphaMode::Straight);
  }
  return ArtifactCore::SurfaceColorDescriptor::unknown();
}

export QImage normalizeQImageForCvEffectBoundary(const QImage& image)
{
  switch (image.format()) {
  case QImage::Format_ARGB32_Premultiplied:
  case QImage::Format_ARGB32:
  case QImage::Format_RGB32:
    return image;
  default:
    // CvUtils has format-specific 1/3-channel paths. Effects require one
    // explicit four-channel BGRA boundary instead of inferring that layout.
    return image.convertToFormat(image.hasAlphaChannel()
                                     ? QImage::Format_ARGB32
                                     : QImage::Format_RGB32);
  }
}

export QImage makeVersionedSolidGradientImage(
    const QSize& size, const FloatColor& startColor,
    const FloatColor& endColor, int fillType, float angleDegrees,
    bool reverse, float centerX, float centerY, float scale, float offset,
    int colorPipelineVersion)
{
  if (size.width() <= 0 || size.height() <= 0) {
    return QImage();
  }

  QImage image(size, QImage::Format_ARGB32_Premultiplied);
  const float width = static_cast<float>(size.width());
  const float height = static_cast<float>(size.height());
  const float aspect = std::max(width / std::max(height, 1.0f), 0.0001f);
  const float safeAngle = std::isfinite(angleDegrees) ? angleDegrees : 90.0f;
  const float safeCenterX = std::isfinite(centerX) ? centerX : 0.5f;
  const float safeCenterY = std::isfinite(centerY) ? centerY : 0.5f;
  const float safeScale = std::isfinite(scale) ? std::max(scale, 0.0001f)
                                                : 1.0f;
  const float safeOffset = std::isfinite(offset) ? offset : 0.0f;
  const float normalizedAngle = std::fmod(safeAngle, 360.0f);
  const auto safeColorChannel = [](float value, float fallback) {
    return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : fallback;
  };
  const float safeStartR = safeColorChannel(startColor.r(), 0.0f);
  const float safeStartG = safeColorChannel(startColor.g(), 0.0f);
  const float safeStartB = safeColorChannel(startColor.b(), 0.0f);
  const float safeStartA = safeColorChannel(startColor.a(), 1.0f);
  const float safeEndR = safeColorChannel(endColor.r(), 0.0f);
  const float safeEndG = safeColorChannel(endColor.g(), 0.0f);
  const float safeEndB = safeColorChannel(endColor.b(), 0.0f);
  const float safeEndA = safeColorChannel(endColor.a(), 1.0f);
  const float radians = normalizedAngle * 3.14159265358979323846f / 180.0f;
  const float directionX = std::cos(radians);
  const float directionY = -std::sin(radians);
  const bool linearColorInterpolation =
      colorPipelineVersion >=
      ArtifactAbstractComposition::CanonicalColorPipelineVersion;

  const auto decode = [](float value) {
    return ArtifactCore::ColorTransferFunction::srgbToLinear(
        std::clamp(value, 0.0f, 1.0f));
  };
  const float startLinear[3] = {
      safeStartA <= 1.0e-6f ? 0.0f : decode(safeStartR),
      safeStartA <= 1.0e-6f ? 0.0f : decode(safeStartG),
      safeStartA <= 1.0e-6f ? 0.0f : decode(safeStartB)};
  const float endLinear[3] = {
      safeEndA <= 1.0e-6f ? 0.0f : decode(safeEndR),
      safeEndA <= 1.0e-6f ? 0.0f : decode(safeEndG),
      safeEndA <= 1.0e-6f ? 0.0f : decode(safeEndB)};

  const auto spreadGradient = [fillType](float value) {
    if (!std::isfinite(value)) {
      return std::isnan(value) ? 0.5f : (value > 0.0f ? 1.0f : 0.0f);
    }
    if (fillType == 4) {
      return value - std::floor(value);
    }
    if (fillType == 5) {
      const float period = value - std::floor(value * 0.5f) * 2.0f;
      return period <= 1.0f ? period : 2.0f - period;
    }
    return std::clamp(value, 0.0f, 1.0f);
  };

  auto* imageBits = image.bits();
  const int imageStride = image.bytesPerLine();
  const auto renderGradientRows = [&](int yBegin, int yEnd) {
    for (int y = yBegin; y < yEnd; ++y) {
      auto* row = reinterpret_cast<QRgb*>(imageBits + y * imageStride);
      const float v = (static_cast<float>(y) + 0.5f) / height;
      for (int x = 0; x < size.width(); ++x) {
        const float u = (static_cast<float>(x) + 0.5f) / width;
        const float localX = (u - safeCenterX) * aspect;
        const float localY = v - safeCenterY;
        float t = 0.0f;
        if (fillType == 2) {
          const float radius =
              std::max(0.0001f,
                       0.5f * std::sqrt(aspect * aspect + 1.0f) * safeScale);
          t = std::sqrt(localX * localX + localY * localY) / radius;
        } else if (fillType == 3) {
          t = std::atan2(v - safeCenterY, u - safeCenterX) /
                  (2.0f * 3.14159265358979323846f) +
              0.5f + normalizedAngle / 360.0f;
        } else {
          const float halfSpan =
              std::max(0.0001f,
                       0.5f * std::sqrt(aspect * aspect + 1.0f) * safeScale);
          t = (localX * directionX + localY * directionY) /
                  (2.0f * halfSpan) +
              0.5f + safeOffset;
        }
        t = spreadGradient(t);
        if (reverse) {
          t = 1.0f - t;
        }

        const float alpha = std::clamp(
            safeStartA + (safeEndA - safeStartA) * t, 0.0f, 1.0f);
        float encoded[3]{};
        for (int channel = 0; channel < 3; ++channel) {
          if (linearColorInterpolation) {
            const float linear = startLinear[channel] +
                                 (endLinear[channel] - startLinear[channel]) * t;
            encoded[channel] =
                ArtifactCore::ColorTransferFunction::linearToSRGB(linear);
          } else {
            const float start = channel == 0 ? safeStartR
                                : channel == 1 ? safeStartG
                                               : safeStartB;
            const float end = channel == 0 ? safeEndR
                              : channel == 1 ? safeEndG
                                             : safeEndB;
            encoded[channel] = start + (end - start) * t;
          }
          encoded[channel] = std::clamp(encoded[channel], 0.0f, 1.0f) * alpha;
        }
        const int red = static_cast<int>(encoded[0] * 255.0f + 0.5f);
        const int green = static_cast<int>(encoded[1] * 255.0f + 0.5f);
        const int blue = static_cast<int>(encoded[2] * 255.0f + 0.5f);
        const int alphaByte = static_cast<int>(alpha * 255.0f + 0.5f);
        row[x] = qRgba(red, green, blue, alphaByte);
      }
    }
  };

  renderGradientRows(0, size.height());
  return image;
}

namespace {

struct ClonerGridDrawContext {
  ArtifactIRenderer *renderer = nullptr;
  ClonerGridPlacementRange range{};
  QString generatorType;
  QJsonObject settings;
  float modifierTranslationX = 0.0f;
  float modifierTranslationY = 0.0f;
  float modifierTranslationZ = 0.0f;
  float modifierRotationDegrees = 0.0f;
  float modifierScaleX = 1.0f;
  float modifierScaleY = 1.0f;
  bool dispatchAttempted = false;
};

bool composeClonerTransformStackWithModifier(
    const QJsonObject &settings, float modifierTranslationX,
    float modifierTranslationY, float modifierTranslationZ,
    float modifierRotationDegrees, float modifierScaleX,
    float modifierScaleY, float &translationX, float &translationY,
    float &translationZ, float &rotationDegrees, float &scaleX, float &scaleY)
{
  float stackOffsetX = 0.0f;
  float stackOffsetY = 0.0f;
  float stackOffsetZ = 0.0f;
  float stackRotationDegrees = 0.0f;
  float stackScaleX = 1.0f;
  float stackScaleY = 1.0f;
  if (!gpuCompatibleTransformStack(
          settings, stackOffsetX, stackOffsetY, stackOffsetZ,
          stackRotationDegrees, stackScaleX, stackScaleY)) {
    return false;
  }
  const float angleRadians = stackRotationDegrees * 0.017453292519943295f;
  const float cosineAngle = std::cos(angleRadians);
  const float sineAngle = std::sin(angleRadians);
  translationX = stackOffsetX +
                 modifierTranslationX * stackScaleX * cosineAngle -
                 modifierTranslationY * stackScaleY * sineAngle;
  translationY = stackOffsetY +
                 modifierTranslationX * stackScaleX * sineAngle +
                 modifierTranslationY * stackScaleY * cosineAngle;
  translationZ = stackOffsetZ + modifierTranslationZ;
  rotationDegrees = stackRotationDegrees + modifierRotationDegrees;
  scaleX = stackScaleX * modifierScaleX;
  scaleY = stackScaleY * modifierScaleY;
  return std::isfinite(translationX) && std::isfinite(translationY) &&
         std::isfinite(translationZ) && std::isfinite(rotationDegrees) &&
         std::isfinite(scaleX) && std::isfinite(scaleY);
}

bool gpuGridPlacementMatchesCpuInstance(
    const QMatrix4x4 &baseTransform, const QMatrix4x4 &instanceTransform,
    float weight, int cloneIndex, const QString &generatorType,
    const QJsonObject &settings, float modifierTranslationX,
    float modifierTranslationY, float modifierTranslationZ,
    float modifierRotationDegrees, float modifierScaleX,
    float modifierScaleY)
{
  if (settings.isEmpty() || !std::isfinite(weight) ||
      weight < 0.0f || weight > 1.0f ||
      !std::isfinite(modifierScaleX) || !std::isfinite(modifierScaleY)) {
    return false;
  }
  if (cloneIndex < -1) {
    return false;
  }
  if (cloneIndex == -1) {
    for (int i = 0; i < 16; ++i) {
      const float baseValue = baseTransform.constData()[i];
      const float instanceValue = instanceTransform.constData()[i];
      if (!std::isfinite(baseValue) || !std::isfinite(instanceValue) ||
          std::abs(baseValue - instanceValue) > 1.0e-4f) {
        return false;
      }
    }
    return true;
  }

  if (generatorType == QStringLiteral("artifact.generator.cloner.linear")) {
    const int count = std::max(
        1, settings.value(QStringLiteral("count")).toInt(3));
    const float rotationStep = static_cast<float>(settings.value(
        QStringLiteral("rotationStep")).toDouble(0.0));
    const float opacityDecay = static_cast<float>(settings.value(
        QStringLiteral("opacityDecay")).toDouble(0.0));
    const float expectedWeight = std::clamp(
        1.0f - opacityDecay * static_cast<float>(cloneIndex), 0.0f, 1.0f);
    if (cloneIndex >= count || !std::isfinite(rotationStep) ||
        !std::isfinite(opacityDecay) || opacityDecay < 0.0f ||
        opacityDecay > 1.0f ||
        std::abs(weight - expectedWeight) > 1.0e-5f ||
        settings.value(QStringLiteral("legacyMode")).toInt(0) == 3) {
      return false;
    }
    QMatrix4x4 offset;
    offset.setToIdentity();
    offset.translate(
        static_cast<float>(settings.value(QStringLiteral("offsetX")).toDouble(160.0)) *
            static_cast<float>(cloneIndex + 1),
        static_cast<float>(settings.value(QStringLiteral("offsetY")).toDouble(48.0)) *
            static_cast<float>(cloneIndex + 1),
        static_cast<float>(settings.value(QStringLiteral("offsetZ")).toDouble(0.0)) *
            static_cast<float>(cloneIndex + 1));
    if (rotationStep != 0.0f) {
      offset.rotate(rotationStep * static_cast<float>(cloneIndex + 1),
                    0.0f, 0.0f, 1.0f);
    }
    float stackOffsetX = 0.0f;
    float stackOffsetY = 0.0f;
    float stackOffsetZ = 0.0f;
    float stackRotationDegrees = 0.0f;
    float stackScaleX = 1.0f;
    float stackScaleY = 1.0f;
    if (!gpuCompatibleTransformStack(
            settings, stackOffsetX, stackOffsetY, stackOffsetZ,
            stackRotationDegrees, stackScaleX, stackScaleY)) {
      return false;
    }
    offset.translate(stackOffsetX, stackOffsetY, stackOffsetZ);
    if (stackRotationDegrees != 0.0f) {
      offset.rotate(stackRotationDegrees, 0.0f, 0.0f, 1.0f);
    }
    offset.scale(stackScaleX, stackScaleY, 1.0f);
    offset.translate(modifierTranslationX, modifierTranslationY,
                     modifierTranslationZ);
    if (modifierRotationDegrees != 0.0f) {
      offset.rotate(modifierRotationDegrees, 0.0f, 0.0f, 1.0f);
    }
    offset.scale(modifierScaleX, modifierScaleY, 1.0f);
    const QMatrix4x4 expected = baseTransform * offset;
    float combinedTranslationX = 0.0f;
    float combinedTranslationY = 0.0f;
    float combinedTranslationZ = 0.0f;
    float combinedRotationDegrees = 0.0f;
    float combinedScaleX = 1.0f;
    float combinedScaleY = 1.0f;
    if (!composeClonerTransformStackWithModifier(
            settings, modifierTranslationX, modifierTranslationY,
            modifierTranslationZ, modifierRotationDegrees, modifierScaleX,
            modifierScaleY,
            combinedTranslationX, combinedTranslationY,
            combinedTranslationZ, combinedRotationDegrees, combinedScaleX,
            combinedScaleY)) {
      return false;
    }
    QMatrix4x4 gpuExpected = baseTransform;
    gpuExpected.translate(
        static_cast<float>(settings.value(QStringLiteral("offsetX")).toDouble(160.0)) *
            static_cast<float>(cloneIndex + 1),
        static_cast<float>(settings.value(QStringLiteral("offsetY")).toDouble(48.0)) *
            static_cast<float>(cloneIndex + 1),
        static_cast<float>(settings.value(QStringLiteral("offsetZ")).toDouble(0.0)) *
            static_cast<float>(cloneIndex + 1));
    if (rotationStep != 0.0f) {
      gpuExpected.rotate(rotationStep * static_cast<float>(cloneIndex + 1),
                         0.0f, 0.0f, 1.0f);
    }
    gpuExpected.translate(combinedTranslationX, combinedTranslationY,
                          combinedTranslationZ);
    if (combinedRotationDegrees != 0.0f) {
      gpuExpected.rotate(combinedRotationDegrees, 0.0f, 0.0f, 1.0f);
    }
    gpuExpected.scale(combinedScaleX, combinedScaleY, 1.0f);
    for (int i = 0; i < 16; ++i) {
      const float a = expected.constData()[i];
      const float b = instanceTransform.constData()[i];
      const float gpuValue = gpuExpected.constData()[i];
      if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(gpuValue) ||
          std::abs(a - b) > 1.0e-4f * std::max(1.0f, std::abs(a)) ||
          std::abs(gpuValue - b) >
              1.0e-4f * std::max(1.0f, std::abs(b))) {
        return false;
      }
    }
    return true;
  }

  if (generatorType == QStringLiteral("artifact.generator.cloner.radial")) {
    const int count = std::max(
        1, settings.value(QStringLiteral("radialCount")).toInt(8));
    if (cloneIndex >= count) {
      return false;
    }
    const float opacityDecay = static_cast<float>(settings.value(
        QStringLiteral("opacityDecay")).toDouble(0.0));
    const float expectedWeight = std::clamp(
        1.0f - opacityDecay * static_cast<float>(cloneIndex), 0.0f, 1.0f);
    if (!std::isfinite(opacityDecay) || opacityDecay < 0.0f ||
        opacityDecay > 1.0f || std::abs(weight - expectedWeight) > 1.0e-5f) {
      return false;
    }
    const float radius = static_cast<float>(
        settings.value(QStringLiteral("radius")).toDouble(160.0));
    const float startAngle = static_cast<float>(
        settings.value(QStringLiteral("startAngle")).toDouble(0.0));
    const float endAngle = static_cast<float>(
        settings.value(QStringLiteral("endAngle")).toDouble(360.0));
    const float placementAngle = startAngle +
        (count > 1 ? (endAngle - startAngle) /
                        static_cast<float>(count - 1) * cloneIndex
                   : 0.0f);
    const float radians = placementAngle * 3.1415926535f / 180.0f;
    QMatrix4x4 offset;
    offset.setToIdentity();
    offset.translate(std::cos(radians) * radius,
                     std::sin(radians) * radius, 0.0f);
    const float rotationStep = static_cast<float>(settings.value(
        QStringLiteral("rotationStep")).toDouble(0.0));
    offset.rotate(placementAngle + rotationStep * cloneIndex,
                  0.0f, 0.0f, 1.0f);
    float stackOffsetX = 0.0f;
    float stackOffsetY = 0.0f;
    float stackOffsetZ = 0.0f;
    float stackRotationDegrees = 0.0f;
    float stackScaleX = 1.0f;
    float stackScaleY = 1.0f;
    if (!gpuCompatibleTransformStack(
            settings, stackOffsetX, stackOffsetY, stackOffsetZ,
            stackRotationDegrees, stackScaleX, stackScaleY)) {
      return false;
    }
    offset.translate(stackOffsetX, stackOffsetY, stackOffsetZ);
    if (stackRotationDegrees != 0.0f) {
      offset.rotate(stackRotationDegrees, 0.0f, 0.0f, 1.0f);
    }
    offset.scale(stackScaleX, stackScaleY, 1.0f);
    offset.translate(modifierTranslationX, modifierTranslationY,
                     modifierTranslationZ);
    if (modifierRotationDegrees != 0.0f) {
      offset.rotate(modifierRotationDegrees, 0.0f, 0.0f, 1.0f);
    }
    offset.scale(modifierScaleX, modifierScaleY, 1.0f);
    const QMatrix4x4 expected = baseTransform * offset;
    float combinedTranslationX = 0.0f;
    float combinedTranslationY = 0.0f;
    float combinedTranslationZ = 0.0f;
    float combinedRotationDegrees = 0.0f;
    float combinedScaleX = 1.0f;
    float combinedScaleY = 1.0f;
    if (!composeClonerTransformStackWithModifier(
            settings, modifierTranslationX, modifierTranslationY,
            modifierTranslationZ, modifierRotationDegrees, modifierScaleX,
            modifierScaleY,
            combinedTranslationX, combinedTranslationY,
            combinedTranslationZ, combinedRotationDegrees, combinedScaleX,
            combinedScaleY)) {
      return false;
    }
    QMatrix4x4 gpuExpected = baseTransform;
    gpuExpected.translate(std::cos(radians) * radius,
                          std::sin(radians) * radius, 0.0f);
    gpuExpected.rotate(placementAngle + rotationStep * cloneIndex,
                       0.0f, 0.0f, 1.0f);
    gpuExpected.translate(combinedTranslationX, combinedTranslationY,
                          combinedTranslationZ);
    if (combinedRotationDegrees != 0.0f) {
      gpuExpected.rotate(combinedRotationDegrees, 0.0f, 0.0f, 1.0f);
    }
    gpuExpected.scale(combinedScaleX, combinedScaleY, 1.0f);
    for (int i = 0; i < 16; ++i) {
      const float a = expected.constData()[i];
      const float b = instanceTransform.constData()[i];
      const float gpuValue = gpuExpected.constData()[i];
      if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(gpuValue) ||
          std::abs(a - b) > 1.0e-4f * std::max(1.0f, std::abs(a)) ||
          std::abs(gpuValue - b) >
              1.0e-4f * std::max(1.0f, std::abs(b))) {
        return false;
      }
    }
    return true;
  }

  const int columns = std::max(1, settings.value(QStringLiteral("columns")).toInt(3));
  const int rows = std::max(1, settings.value(QStringLiteral("rows")).toInt(3));
  const int depth = std::max(1, settings.value(QStringLiteral("depth")).toInt(1));
  const std::uint64_t candidateCount =
      static_cast<std::uint64_t>(columns) *
      static_cast<std::uint64_t>(rows) *
      static_cast<std::uint64_t>(depth);
  if (static_cast<std::uint64_t>(cloneIndex) >= candidateCount) {
    return false;
  }
  const float opacityDecay = static_cast<float>(
      settings.value(QStringLiteral("opacityDecay")).toDouble(0.0));
  const float expectedWeight = std::clamp(
      1.0f - opacityDecay * static_cast<float>(cloneIndex), 0.0f, 1.0f);
  if (!std::isfinite(opacityDecay) || opacityDecay < 0.0f ||
      opacityDecay > 1.0f || std::abs(weight - expectedWeight) > 1.0e-5f) {
    return false;
  }
  const float spacingX = static_cast<float>(
      settings.value(QStringLiteral("spacingX")).toDouble(160.0));
  const float spacingY = static_cast<float>(
      settings.value(QStringLiteral("spacingY")).toDouble(48.0));
  const float spacingZ = static_cast<float>(
      settings.value(QStringLiteral("spacingZ")).toDouble(0.0));
  const int x = cloneIndex % columns;
  const int y = (cloneIndex / columns) % rows;
  const int z = cloneIndex / (columns * rows);
  QMatrix4x4 offset;
  offset.setToIdentity();
  offset.translate(-((columns - 1) * spacingX) * 0.5f + spacingX * x,
                   -((rows - 1) * spacingY) * 0.5f + spacingY * y,
                   -((depth - 1) * spacingZ) * 0.5f + spacingZ * z);
  const auto transformStack =
      settings.value(QStringLiteral("transformStack")).toArray();
  for (const auto &value : transformStack) {
    if (!value.isObject()) {
      continue;
    }
    const auto transform = value.toObject();
    if (!transform.value(QStringLiteral("enabled")).toBool(true)) {
      continue;
    }
    offset.translate(
        static_cast<float>(transform.value(QStringLiteral("positionX")).toDouble()),
        static_cast<float>(transform.value(QStringLiteral("positionY")).toDouble()),
        static_cast<float>(transform.value(QStringLiteral("positionZ")).toDouble()));
    const float rotationZ = static_cast<float>(
        transform.value(QStringLiteral("rotationZ")).toDouble());
    if (rotationZ != 0.0f) {
      offset.rotate(rotationZ, 0.0f, 0.0f, 1.0f);
    }
    offset.scale(
        static_cast<float>(transform.value(QStringLiteral("scaleX")).toDouble(1.0)),
        static_cast<float>(transform.value(QStringLiteral("scaleY")).toDouble(1.0)),
        1.0f);
  }
  offset.translate(modifierTranslationX, modifierTranslationY,
                   modifierTranslationZ);
  if (modifierRotationDegrees != 0.0f) {
    offset.rotate(modifierRotationDegrees, 0.0f, 0.0f, 1.0f);
  }
  offset.scale(modifierScaleX, modifierScaleY, 1.0f);
  const QMatrix4x4 expected = baseTransform * offset;
  QMatrix4x4 gpuExpected = baseTransform;
  if (cloneIndex >= 0) {
    float stackOffsetX = 0.0f;
    float stackOffsetY = 0.0f;
    float stackOffsetZ = 0.0f;
    float stackRotationDegrees = 0.0f;
    float stackScaleX = 1.0f;
    float stackScaleY = 1.0f;
    if (!gpuCompatibleTransformStack(
            settings, stackOffsetX, stackOffsetY, stackOffsetZ,
            stackRotationDegrees, stackScaleX, stackScaleY)) {
      return false;
    }
    gpuExpected.translate(stackOffsetX, stackOffsetY, stackOffsetZ);
    gpuExpected.translate(-((columns - 1) * spacingX) * 0.5f + spacingX * x,
                          -((rows - 1) * spacingY) * 0.5f + spacingY * y,
                          -((depth - 1) * spacingZ) * 0.5f + spacingZ * z);
    if (stackRotationDegrees != 0.0f) {
      gpuExpected.rotate(stackRotationDegrees, 0.0f, 0.0f, 1.0f);
    }
    gpuExpected.scale(stackScaleX, stackScaleY, 1.0f);
    gpuExpected.translate(modifierTranslationX, modifierTranslationY,
                          modifierTranslationZ);
    if (modifierRotationDegrees != 0.0f) {
      gpuExpected.rotate(modifierRotationDegrees, 0.0f, 0.0f, 1.0f);
    }
    gpuExpected.scale(modifierScaleX, modifierScaleY, 1.0f);
  }
  for (int i = 0; i < 16; ++i) {
    const float a = expected.constData()[i];
    const float b = instanceTransform.constData()[i];
    const float gpuValue = gpuExpected.constData()[i];
    if (!std::isfinite(a) || !std::isfinite(b) ||
        !std::isfinite(gpuValue) ||
        std::abs(a - b) > 1.0e-4f * std::max(1.0f, std::abs(a)) ||
        std::abs(gpuValue - b) >
            1.0e-4f * std::max(1.0f, std::abs(b))) {
      return false;
    }
  }
  return true;
}

void dispatchClonerGridPlacementObserver(
    void *context, const QString &generatorType, const QJsonObject &settings,
    float modifierTranslationX, float modifierTranslationY,
    float modifierTranslationZ, float modifierRotationDegrees,
    float modifierScaleX, float modifierScaleY)
{
  auto *drawContext = static_cast<ClonerGridDrawContext *>(context);
  if (!drawContext || !drawContext->renderer) {
    return;
  }
  drawContext->generatorType = generatorType;
  drawContext->settings = settings;
  drawContext->modifierTranslationX = modifierTranslationX;
  drawContext->modifierTranslationY = modifierTranslationY;
  drawContext->modifierTranslationZ = modifierTranslationZ;
  drawContext->modifierRotationDegrees = modifierRotationDegrees;
  drawContext->modifierScaleX = modifierScaleX;
  drawContext->modifierScaleY = modifierScaleY;
}

void ensureClonerGridPlacementDispatched(ClonerGridDrawContext &drawContext)
{
  if (drawContext.dispatchAttempted) {
    return;
  }
  drawContext.dispatchAttempted = true;
  if (!drawContext.renderer || drawContext.settings.isEmpty()) {
    return;
  }
  const auto &settings = drawContext.settings;
  if (drawContext.generatorType ==
      QStringLiteral("artifact.generator.cloner.linear")) {
    const auto count = std::max(
        1, settings.value(QStringLiteral("count")).toInt(3));
    const float offsetX = static_cast<float>(
        settings.value(QStringLiteral("offsetX")).toDouble(160.0));
    const float offsetY = static_cast<float>(
        settings.value(QStringLiteral("offsetY")).toDouble(48.0));
    const float offsetZ = static_cast<float>(
        settings.value(QStringLiteral("offsetZ")).toDouble(0.0));
    const float rotationStep = static_cast<float>(settings.value(
        QStringLiteral("rotationStep")).toDouble(0.0));
    const float opacityDecay = static_cast<float>(settings.value(
        QStringLiteral("opacityDecay")).toDouble(0.0));
    const double finalRotationStep =
        static_cast<double>(rotationStep) * static_cast<double>(count);
    float placementTranslationX = 0.0f;
    float placementTranslationY = 0.0f;
    float placementTranslationZ = 0.0f;
    float placementModifierRotation = 0.0f;
    float placementScaleX = 1.0f;
    float placementScaleY = 1.0f;
    if (!composeClonerTransformStackWithModifier(
            settings, drawContext.modifierTranslationX,
            drawContext.modifierTranslationY,
            drawContext.modifierTranslationZ,
            drawContext.modifierRotationDegrees,
            drawContext.modifierScaleX, drawContext.modifierScaleY,
            placementTranslationX,
            placementTranslationY, placementTranslationZ,
            placementModifierRotation, placementScaleX,
            placementScaleY)) {
      return;
    }
    if (!std::isfinite(rotationStep) || !std::isfinite(opacityDecay) ||
        opacityDecay < 0.0f || opacityDecay > 1.0f ||
        !std::isfinite(finalRotationStep) ||
        std::abs(finalRotationStep) >
            static_cast<double>(std::numeric_limits<float>::max()) ||
        settings.value(QStringLiteral("legacyMode")).toInt(0) == 3 ||
        (offsetX == 0.0f && offsetY == 0.0f && offsetZ == 0.0f &&
         rotationStep == 0.0f && placementTranslationX == 0.0f &&
         placementTranslationY == 0.0f && placementTranslationZ == 0.0f &&
         placementModifierRotation == 0.0f &&
         placementScaleX == 1.0f && placementScaleY == 1.0f)) {
      return;
    }
    ClonerGridPlacementRange outputRange{};
    if (drawContext.renderer->dispatchClonerGridPlacement(
            static_cast<std::uint32_t>(count), 0, 0, offsetX, offsetY,
            offsetZ, rotationStep, placementTranslationX,
            placementTranslationY, placementTranslationZ,
            placementModifierRotation,
            placementScaleX, placementScaleY,
            outputRange)) {
      drawContext.range = outputRange;
    }
    return;
  }
  if (drawContext.generatorType ==
      QStringLiteral("artifact.generator.cloner.radial")) {
    const auto count = std::max(
        1, settings.value(QStringLiteral("radialCount")).toInt(8));
    const float radius = static_cast<float>(
        settings.value(QStringLiteral("radius")).toDouble(160.0));
    const float startAngle = static_cast<float>(
        settings.value(QStringLiteral("startAngle")).toDouble(0.0));
    const float endAngle = static_cast<float>(
        settings.value(QStringLiteral("endAngle")).toDouble(360.0));
    const float rotationStep = static_cast<float>(
        settings.value(QStringLiteral("rotationStep")).toDouble(0.0));
    const float opacityDecay = static_cast<float>(
        settings.value(QStringLiteral("opacityDecay")).toDouble(0.0));
    if (!std::isfinite(opacityDecay) || opacityDecay < 0.0f ||
        opacityDecay > 1.0f || !std::isfinite(radius) ||
        !std::isfinite(startAngle) || !std::isfinite(endAngle) ||
        !std::isfinite(rotationStep)) {
      return;
    }
    float placementTranslationX = 0.0f;
    float placementTranslationY = 0.0f;
    float placementTranslationZ = 0.0f;
    float placementModifierRotation = 0.0f;
    float placementScaleX = 1.0f;
    float placementScaleY = 1.0f;
    if (!composeClonerTransformStackWithModifier(
            settings, drawContext.modifierTranslationX,
            drawContext.modifierTranslationY,
            drawContext.modifierTranslationZ,
            drawContext.modifierRotationDegrees,
            drawContext.modifierScaleX, drawContext.modifierScaleY,
            placementTranslationX,
            placementTranslationY, placementTranslationZ,
            placementModifierRotation, placementScaleX,
            placementScaleY)) {
      return;
    }
    ClonerGridPlacementRange outputRange{};
    if (drawContext.renderer->dispatchClonerGridPlacement(
            static_cast<std::uint32_t>(count), 0, 1, radius, startAngle,
            endAngle, rotationStep, placementTranslationX,
            placementTranslationY, placementTranslationZ,
            placementModifierRotation,
            placementScaleX, placementScaleY,
            outputRange)) {
      drawContext.range = outputRange;
    }
    return;
  }
  const auto columns = std::max(1, settings.value(QStringLiteral("columns")).toInt(3));
  const auto rows = std::max(1, settings.value(QStringLiteral("rows")).toInt(3));
  const auto depth = std::max(1, settings.value(QStringLiteral("depth")).toInt(1));
  const float spacingX = static_cast<float>(settings.value(QStringLiteral("spacingX")).toDouble(160.0));
  const float spacingY = static_cast<float>(settings.value(QStringLiteral("spacingY")).toDouble(48.0));
  const float spacingZ = static_cast<float>(settings.value(QStringLiteral("spacingZ")).toDouble(0.0));
  const bool hasGridExtent =
      (columns > 1 && spacingX != 0.0f) ||
      (rows > 1 && spacingY != 0.0f) ||
      (depth > 1 && spacingZ != 0.0f);
  const bool hasPlainModifierTransform =
      drawContext.modifierTranslationX != 0.0f ||
      drawContext.modifierTranslationY != 0.0f ||
      drawContext.modifierTranslationZ != 0.0f ||
      drawContext.modifierRotationDegrees != 0.0f ||
      drawContext.modifierScaleX != 1.0f ||
      drawContext.modifierScaleY != 1.0f;
  float stackOffsetX = 0.0f;
  float stackOffsetY = 0.0f;
  float stackOffsetZ = 0.0f;
  float stackRotationDegrees = 0.0f;
  float stackScaleX = 1.0f;
  float stackScaleY = 1.0f;
  if (!gpuCompatibleTransformStack(
          settings, stackOffsetX, stackOffsetY, stackOffsetZ,
          stackRotationDegrees, stackScaleX, stackScaleY)) {
    return;
  }
  const bool hasStackTransform = stackOffsetX != 0.0f ||
      stackOffsetY != 0.0f || stackOffsetZ != 0.0f ||
      stackRotationDegrees != 0.0f || stackScaleX != 1.0f ||
      stackScaleY != 1.0f;
  if (!hasGridExtent && !hasPlainModifierTransform && !hasStackTransform) {
    return;
  }
  ClonerGridPlacementRange outputRange{};
  const float modifierTranslationX =
      stackScaleX * drawContext.modifierTranslationX;
  const float modifierTranslationY =
      stackScaleY * drawContext.modifierTranslationY;
  const float modifierScaleX = stackScaleX * drawContext.modifierScaleX;
  const float modifierScaleY = stackScaleY * drawContext.modifierScaleY;
  if (drawContext.renderer->dispatchClonerGridPlacement(
      static_cast<std::uint32_t>(columns), static_cast<std::uint32_t>(rows),
      static_cast<std::uint32_t>(depth), spacingX, spacingY, spacingZ,
      stackRotationDegrees, modifierTranslationX,
      modifierTranslationY, drawContext.modifierTranslationZ,
      drawContext.modifierRotationDegrees,
      modifierScaleX, modifierScaleY,
      outputRange)) {
    outputRange.rotationAware = stackRotationDegrees != 0.0f ||
        drawContext.modifierRotationDegrees != 0.0f ||
        modifierScaleX != 1.0f || modifierScaleY != 1.0f;
    drawContext.range = outputRange;
  }
}

int layerColorPipelineVersion(ArtifactAbstractLayer* layer)
{
  const auto* composition = layer
      ? static_cast<ArtifactAbstractComposition*>(layer->composition())
      : nullptr;
  return composition
      ? composition->colorPipelineVersion()
      : ArtifactAbstractComposition::CanonicalColorPipelineVersion;
}

QHash<QString, StaticLayerGpuCacheEntry> &staticLayerGpuCache()
{
  static QHash<QString, StaticLayerGpuCacheEntry> cache;
  return cache;
}

struct StaticLayerGpuCacheCounters {
  quint64 hitCount = 0;
  quint64 missCount = 0;
  size_t totalByteSize = 0;
};

StaticLayerGpuCacheCounters& staticLayerGpuCacheCounters()
{
  static StaticLayerGpuCacheCounters counters;
  return counters;
}

QMutex& staticLayerGpuCacheMutex()
{
  static QMutex mutex;
  return mutex;
}

void trimStaticLayerGpuCache()
{
  QMutexLocker lock(&staticLayerGpuCacheMutex());
  constexpr int kMaxEntries = 128;
  constexpr size_t kMaxBytes = 512ull * 1024ull * 1024ull;
  auto& cache = staticLayerGpuCache();
  auto& counters = staticLayerGpuCacheCounters();
  size_t totalBytes = counters.totalByteSize;
  while (cache.size() > kMaxEntries || totalBytes > kMaxBytes) {
    auto oldest = cache.end();
    for (auto it = cache.begin(); it != cache.end(); ++it) {
      if (oldest == cache.end() ||
          it->lastFrameNumber < oldest->lastFrameNumber) {
        oldest = it;
      }
    }
    if (oldest == cache.end()) {
      break;
    }
    totalBytes = totalBytes > oldest->byteSize
        ? totalBytes - oldest->byteSize
        : 0;
    cache.erase(oldest);
  }
  counters.totalByteSize = totalBytes;
}

EffectContext makeLayerEffectContext(ArtifactAbstractLayer* layer,
                                     const QRectF& roi = QRectF())
{
  EffectContext ctx;
  ctx.roi = roi;
  // These surface helpers are used for offscreen rasterization and final
  // output. Effects must keep their configured quality in this path.
  ctx.isInteractive = false;
  ctx.layerFrame = layer ? layer->currentFrame() : 0;
  if (auto* composition =
          layer ? dynamic_cast<ArtifactAbstractComposition*>(
                      layer->compositionObject())
                : nullptr) {
    ctx.compositionFrame = composition->framePosition().framePosition();
    ctx.frameRate = std::max(
        1.0f, static_cast<float>(composition->frameRate().framerate()));
  } else {
    ctx.compositionFrame = ctx.layerFrame;
    ctx.frameRate = 30.0;
  }
  ctx.timeSeconds = ctx.frameRate > 0.0
                        ? static_cast<double>(ctx.compositionFrame) / ctx.frameRate
                        : 0.0;
  if (layer) {
    ctx.effectStrength = layer->effectEnvelope()
        .sample(ctx.layerFrame).effectStrength;
  }
  ctx.sampler = nullptr;

  return ctx;
}

EffectContext makeCompositionEffectContext(ArtifactAbstractComposition* composition,
                                           const QRectF& roi = QRectF())
{
  EffectContext ctx;
  ctx.roi = roi;
  // Composition effects evaluated by the offscreen final-effect path use
  // their full quality settings.
  ctx.isInteractive = false;
  ctx.compositionFrame =
      composition ? composition->framePosition().framePosition() : 0;
  ctx.layerFrame = ctx.compositionFrame;
  ctx.frameRate = composition
                      ? std::max(
                            1.0f,
                            static_cast<float>(composition->frameRate().framerate()))
                      : 30.0;
  ctx.timeSeconds = ctx.frameRate > 0.0
                        ? static_cast<double>(ctx.compositionFrame) / ctx.frameRate
                        : 0.0;
  ctx.sampler = nullptr;
  return ctx;
}

float lodScale(DetailLevel lod)
{
  switch (lod) {
  case DetailLevel::Low:
    return 0.5f;
  case DetailLevel::Medium:
    return 0.75f;
  case DetailLevel::High:
  default:
    return 1.0f;
  }
}

void registerCompositionViewContextSnapshot(ArtifactAbstractLayer* layer,
                                            bool offlineRender,
                                            DetailLevel lod)
{
  if (!layer) {
    return;
  }
  const auto sourceSize = layer->sourceSize();
  const int sourceWidth = std::max(1, sourceSize.width);
  const int sourceHeight = std::max(1, sourceSize.height);
  auto ctx = offlineRender
      ? createFinalExportContext(layer->currentFrame(),
                                 QSize(sourceWidth, sourceHeight),
                                 QSizeF(sourceWidth, sourceHeight),
                                 RenderROI(0.0f,
                                           0.0f,
                                           static_cast<float>(sourceWidth),
                                           static_cast<float>(sourceHeight)),
                                 lodScale(lod))
      : createEditorPreviewContext(layer->currentFrame(),
                                   QSize(sourceWidth, sourceHeight),
                                   QSizeF(sourceWidth, sourceHeight),
                                   RenderROI(0.0f,
                                             0.0f,
                                             static_cast<float>(sourceWidth),
                                             static_cast<float>(sourceHeight)),
                                   lodScale(lod));

  const QString key = RenderContextRegistry::instance().makeKey(
      offlineRender ? RenderPurpose::FinalExport : RenderPurpose::EditorPreview,
      layer->id().toString(),
      layer->currentFrame(),
      ctx->resolutionScale);
  auto snapshot = createRenderContextSnapshot(*ctx,
                                              offlineRender ? RenderPurpose::FinalExport : RenderPurpose::EditorPreview,
                                              key);
  RenderContextRegistry::instance().registerSnapshot(snapshot);
}

QColor toQColor(const FloatColor& color)
{
  return QColor::fromRgbF(color.r(), color.g(), color.b(), color.a());
}

QColor toQColor(const FloatRGBA& color)
{
  return QColor::fromRgbF(color.r(), color.g(), color.b(), color.a());
}

QString rgbaKey(float r, float g, float b, float a)
{
  return QStringLiteral("%1,%2,%3,%4")
      .arg(r, 0, 'g', 9)
      .arg(g, 0, 'g', 9)
      .arg(b, 0, 'g', 9)
      .arg(a, 0, 'g', 9);
}

QImage downsampleForLOD(const QImage& image, DetailLevel lod)
{
  if (image.isNull() || lod == DetailLevel::High) {
    return image;
  }

  const float scale = lodScale(lod);
  const int targetW = std::max(1, static_cast<int>(std::round(image.width() * scale)));
  const int targetH = std::max(1, static_cast<int>(std::round(image.height() * scale)));
  if (targetW == image.width() && targetH == image.height()) {
    return image;
  }

  return image.scaled(targetW, targetH, Qt::IgnoreAspectRatio, Qt::FastTransformation);
}

ArtifactCore::ImageF32x4_RGBA downsampleForLOD(const ArtifactCore::ImageF32x4_RGBA& image,
                                               DetailLevel lod)
{
  if (image.isEmpty() || lod == DetailLevel::High) {
    return image;
  }

  const float scale = lodScale(lod);
  const int targetW =
      std::max(1, static_cast<int>(std::round(image.width() * scale)));
  const int targetH =
      std::max(1, static_cast<int>(std::round(image.height() * scale)));
  if (targetW == image.width() && targetH == image.height()) {
    return image;
  }

  cv::Mat resized;
  cv::resize(image.toCVMat(),
             resized,
             cv::Size(targetW, targetH),
             0.0,
             0.0,
             cv::INTER_LINEAR);

  ArtifactCore::ImageF32x4_RGBA result;
  result.setFromCVMat(resized, image.colorDescriptor());
  return result;
}

QString buildLayerSurfaceCacheKey(ArtifactAbstractLayer* layer,
                                  const QSize& surfaceSize,
                                  int64_t frameNumber)
{
  if (!layer) {
    return QString();
  }

  QString key = layer->id().toString();
  key += QStringLiteral("|size=%1x%2")
             .arg(surfaceSize.width())
             .arg(surfaceSize.height());
  const auto* composition =
      static_cast<ArtifactAbstractComposition*>(layer->composition());
  const int64_t layerFrame = layer->currentFrame();
  const int64_t compositionFrame = composition
      ? composition->framePosition().framePosition()
      : layerFrame;
  key += QStringLiteral("|colorPipeline=%1")
             .arg(composition
                      ? composition->colorPipelineVersion()
                      : ArtifactAbstractComposition::CanonicalColorPipelineVersion);
  key += QStringLiteral("|maskRevision=%1").arg(layer->maskRevision());
  if (layer->hasCachedAnimatedPropertiesWithPrefix(QStringLiteral("mask."))) {
    key += QStringLiteral("|maskFrame=%1:%2:%3")
               .arg(frameNumber)
               .arg(layerFrame)
               .arg(compositionFrame);
  }
  key += QStringLiteral("|effectRevision=%1").arg(layer->effectRevision());
  // Layer opacity is applied at draw time (see baseOpacity below), after the
  // processed surface is recovered from cache. Keep it out of this identity so
  // an opacity-only edit can reuse the rasterized surface and only re-composite.

  if (layer->hasAnimatedEffectProperties() ||
      (layer->effectEnvelope().enabled && layer->effectCount() > 0)) {
    key += QStringLiteral("|effectFrame=%1:%2:%3")
               .arg(frameNumber)
               .arg(layerFrame)
               .arg(compositionFrame);
  }
  if (layer->hasSourceTimeMapping()) {
    const double sourceFrame = layer->getSourceFrameAtCompFrame(frameNumber);
    key += QStringLiteral("|sourceTime=%1:%2:%3:%4")
               .arg(sourceFrame, 0, 'g', 17)
               .arg(static_cast<int>(layer->timeRemapFrameBlendMode()))
               .arg(layer->isStopMotionSamplingEnabled() ? 1 : 0)
               .arg(layer->stopMotionSamplingFrameRate(), 0, 'g', 17);
  }

  if (auto* solid2D = dynamic_cast<ArtifactSolid2DLayer*>(layer)) {
    const bool gradientAnimated =
        solid2D->hasCachedAnimatedPropertiesWithPrefix(
            QStringLiteral("solid.gradient"));
    const QRectF bounds = solid2D->localBounds();
    key += QStringLiteral("|solid2D|color=%1|fill=%2|g0=%3|g1=%4|ang=%5|rev=%6|cx=%7|cy=%8|scale=%9|off=%10|bounds=%11x%12")
               .arg(rgbaKey(solid2D->color().r(), solid2D->color().g(), solid2D->color().b(), solid2D->color().a()))
               .arg(static_cast<int>(solid2D->fillType()))
               .arg(rgbaKey(solid2D->gradientStartColor().r(), solid2D->gradientStartColor().g(),
                            solid2D->gradientStartColor().b(), solid2D->gradientStartColor().a()))
               .arg(rgbaKey(solid2D->gradientEndColor().r(), solid2D->gradientEndColor().g(),
                            solid2D->gradientEndColor().b(), solid2D->gradientEndColor().a()))
               .arg(solid2D->gradientAngleDegrees(), 0, 'g', 9)
               .arg(solid2D->gradientReverse() ? 1 : 0)
               .arg(solid2D->gradientCenterX(), 0, 'g', 9)
               .arg(solid2D->gradientCenterY(), 0, 'g', 9)
               .arg(solid2D->gradientScale(), 0, 'g', 9)
               .arg(solid2D->gradientOffset(), 0, 'g', 9)
               .arg(bounds.width(), 0, 'g', 17)
               .arg(bounds.height(), 0, 'g', 17);
    if (gradientAnimated) {
      key += QStringLiteral("|gradientFrame=%1:%2:%3")
                 .arg(frameNumber)
                 .arg(layerFrame)
                 .arg(compositionFrame);
    }
    return key;
  }

  if (auto* solidImage = dynamic_cast<ArtifactSolidImageLayer*>(layer)) {
    const bool gradientAnimated =
        solidImage->hasCachedAnimatedPropertiesWithPrefix(
            QStringLiteral("solid.gradient"));
    const QRectF bounds = solidImage->localBounds();
    key += QStringLiteral("|solidImage|color=%1|fill=%2|g0=%3|g1=%4|ang=%5|rev=%6|cx=%7|cy=%8|scale=%9|off=%10|bounds=%11x%12")
               .arg(rgbaKey(solidImage->color().r(), solidImage->color().g(), solidImage->color().b(), solidImage->color().a()))
               .arg(static_cast<int>(solidImage->fillType()))
               .arg(rgbaKey(solidImage->gradientStartColor().r(), solidImage->gradientStartColor().g(),
                            solidImage->gradientStartColor().b(), solidImage->gradientStartColor().a()))
               .arg(rgbaKey(solidImage->gradientEndColor().r(), solidImage->gradientEndColor().g(),
                            solidImage->gradientEndColor().b(), solidImage->gradientEndColor().a()))
               .arg(solidImage->gradientAngleDegrees(), 0, 'g', 9)
               .arg(solidImage->gradientReverse() ? 1 : 0)
               .arg(solidImage->gradientCenterX(), 0, 'g', 9)
               .arg(solidImage->gradientCenterY(), 0, 'g', 9)
               .arg(solidImage->gradientScale(), 0, 'g', 9)
               .arg(solidImage->gradientOffset(), 0, 'g', 9)
               .arg(bounds.width(), 0, 'g', 17)
               .arg(bounds.height(), 0, 'g', 17);
    if (gradientAnimated) {
      key += QStringLiteral("|gradientFrame=%1:%2:%3")
                 .arg(frameNumber)
                 .arg(layerFrame)
                 .arg(compositionFrame);
    }
    return key;
  }

  if (auto* imageLayer = dynamic_cast<ArtifactImageLayer*>(layer)) {
    imageLayer->refreshSequenceFrameForCurrentTime();
    imageLayer->refreshAnimatedSourceCrop();
    const bool sourceCropAnimated =
        imageLayer->hasCachedAnimatedPropertiesWithPrefix(
            QStringLiteral("sourceCrop."));
    key += QStringLiteral(
               "|image|src=%1|rev=%2|fit=%3|size=%4x%5|cs=%6|tf=%7|crop=%8|seq=%9|content=%10")
               .arg(imageLayer->sourcePath())
               .arg(imageLayer->sourceVersion())
               .arg(imageLayer->fitToLayer() ? 1 : 0)
               .arg(surfaceSize.width())
               .arg(surfaceSize.height())
               .arg(imageLayer->inputColorSpace())
               .arg(imageLayer->inputTransferFunction())
               .arg(imageLayer->sourceCropRevision())
               .arg(imageLayer->isImageSequence()
                        ? imageLayer->sequenceCachedFrameIndex()
                        : -1)
               .arg(imageLayer->isImageSequence()
                        ? imageLayer->sequenceCachedFrameContentKey()
                        : 0);
    if (sourceCropAnimated) {
      key += QStringLiteral("|cropFrame=%1:%2:%3")
                 .arg(frameNumber)
                 .arg(layerFrame)
                 .arg(compositionFrame);
    }
    return key;
  }

  if (auto* shapeLayer = dynamic_cast<ArtifactShapeLayer*>(layer)) {
    const bool animated = shapeLayer->hasPathKeyframes() ||
        shapeLayer->hasCachedAnimatedPropertiesWithPrefix(
            QStringLiteral("shape."));
    if (animated) {
      key += QStringLiteral("|shape|frame=%1:%2:%3")
                 .arg(frameNumber)
                 .arg(layerFrame)
                 .arg(compositionFrame);
    }
    key += QStringLiteral("|shapeRevision=%1")
               .arg(shapeLayer->contentRevision());
    return key;
  }

  if (auto* svgLayer = dynamic_cast<ArtifactSvgLayer*>(layer)) {
    key += QStringLiteral("|svg|src=%1|rev=%2|fit=%3|size=%4x%5")
               .arg(svgLayer->sourcePath())
               .arg(svgLayer->sourceVersion())
               .arg(svgLayer->fitToLayer() ? 1 : 0)
               .arg(surfaceSize.width())
               .arg(surfaceSize.height());
    return key;
  }

  if (auto* videoLayer = dynamic_cast<ArtifactVideoLayer*>(layer)) {
    key += QStringLiteral("|video|src=%1|rev=%2|frame=%3|proxy=%4|size=%5x%6")
               .arg(videoLayer->sourcePath())
               .arg(videoLayer->sourceVersion())
               .arg(QStringLiteral("%1:%2:%3")
                        .arg(frameNumber)
                        .arg(layerFrame)
                        .arg(compositionFrame))
               .arg(static_cast<int>(videoLayer->proxyQuality()))
               .arg(surfaceSize.width())
               .arg(surfaceSize.height());
    return key;
  }

  if (auto* textLayer = dynamic_cast<ArtifactTextLayer*>(layer)) {
    key += QStringLiteral("|text|rev=%1")
               .arg(textLayer->contentRevision());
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

  if (dynamic_cast<ArtifactParticleLayer*>(layer) ||
      dynamic_cast<ArtifactFormParticleLayer*>(layer)) {
    // Particle layers are time-dependent and can change every frame even when
    // their size stays the same, so we avoid the generic surface cache.
    return QString();
  }

  return QString();
}

bool hasEnabledMatteReferences(ArtifactAbstractLayer* targetLayer)
{
  return targetLayer && targetLayer->hasEnabledExternalMatteReference();
}

bool buildRasterizedSurfaceBuffer(
    ArtifactAbstractLayer* targetLayer,
    const ArtifactCore::ImageF32x4_RGBA& surface,
    ArtifactCore::ImageF32x4_RGBA* outBuffer);

bool buildRasterizedSurfaceBuffer(ArtifactAbstractLayer* targetLayer,
                                  const QImage& surface,
                                  ArtifactCore::ImageF32x4_RGBA* outBuffer)
{
  if (!targetLayer || surface.isNull() || !outBuffer) {
    return false;
  }
  const QImage effectSurface = normalizeQImageForCvEffectBoundary(surface);
  cv::Mat mat = ArtifactCore::CvUtils::qImageToCvMat(effectSurface, true);
  if (mat.type() != CV_32FC4) {
    mat.convertTo(mat, CV_32FC4, 1.0 / 255.0);
  }
  ArtifactCore::ImageF32x4_RGBA input;
  // `mat` owns a freshly converted buffer, so hand it over instead of copying
  // the whole float frame a second time.
  input.setFromCVMatOwned(std::move(mat),
                          qImageCvMatSurfaceDescriptor(effectSurface));
  return buildRasterizedSurfaceBuffer(targetLayer, input, outBuffer);
}

bool buildRasterizedSurfaceBuffer(ArtifactAbstractLayer* targetLayer,
                                  const ArtifactCore::ImageF32x4_RGBA& surface,
                                  ArtifactCore::ImageF32x4_RGBA* outBuffer)
{
  if (!targetLayer || surface.isEmpty() || !outBuffer) {
    return false;
  }

  const bool hasMasks = targetLayer->hasMasks();
  const bool hasMattes = hasEnabledMatteReferences(targetLayer);
  const bool hasRasterizerEffect =
      targetLayer->hasEnabledRasterizerEffect();

  if (!hasRasterizerEffect && !hasMasks && !hasMattes) {
    return false;
  }

  cv::Mat mat = surface.toCVMat();
  ArtifactCore::SurfaceColorDescriptor surfaceDescriptor =
      surface.colorDescriptor();

  if (hasMasks) {
    const QRectF lb = targetLayer->localBounds();
    const float scaleX = static_cast<float>(mat.cols) /
                         std::max(1.0f, static_cast<float>(lb.width()));
    const float scaleY = static_cast<float>(mat.rows) /
                         std::max(1.0f, static_cast<float>(lb.height()));
    const float maskOffsetX = static_cast<float>(-lb.x() * scaleX);
    const float maskOffsetY = static_cast<float>(-lb.y() * scaleY);
    for (int m = 0; m < targetLayer->maskCount(); ++m) {
      LayerMask resolvedMask;
      const LayerMask* maskView =
          targetLayer->resolvedMaskView(m, resolvedMask);
      if (!maskView) continue;
      std::int64_t maskFrame = targetLayer->currentFrame();
      if (auto *maskComposition = static_cast<ArtifactAbstractComposition *>(
              targetLayer->composition())) {
        maskFrame = maskComposition->framePosition().framePosition();
      }
      maskView->applyToImage(mat.cols, mat.rows, &mat, maskOffsetX, maskOffsetY,
                             scaleX, scaleY, maskFrame);
    }
  }

  if (hasRasterizerEffect) {
    auto effects = targetLayer->getEffects();
    ArtifactCore::ImageF32x4RGBAWithCache current(surface);

    const bool isAdjustment = targetLayer->isAdjustmentLayer();

    if (!ArtifactAbstractEffect::isStageOrderValid(effects)) {
      effects = ArtifactAbstractEffect::sortedByStage(effects);
    }
    for (const auto& effect : effects) {
      if (!effect || !effect->isEnabled() ||
          effect->pipelineStage() != EffectPipelineStage::Rasterizer) {
        continue;
      }
      if (QLoggingCategory::defaultCategory()->isDebugEnabled()) {
        const EffectROIHint hint = effect->roiHint();
        if (isAdjustment && !hint.requiresFullFrame) {
          qDebug()
              << "[Rasterizer][AdjLayer] effect"
              << effect->displayName().toQString()
              << "treated as full-frame due to adjustment layer";
        } else if (!hint.isEmpty()) {
          qDebug()
              << "[Rasterizer] effect" << effect->displayName().toQString()
              << "roiHint: kind=" << static_cast<int>(hint.kind)
              << "expansionPx=" << hint.expansionPixels
              << "fullFrame=" << hint.requiresFullFrame;
        }
      }

      ArtifactCore::ImageF32x4RGBAWithCache next;
      effect->setContext(makeLayerEffectContext(
          targetLayer,
          QRectF(0.0, 0.0, static_cast<qreal>(current.width()),
                 static_cast<qreal>(current.height()))));
      effect->applyToCpuSurface(current, next);
      current.swap(next);
    }

    mat = current.image().toCVMat();
    surfaceDescriptor = current.image().colorDescriptor();
  }

  outBuffer->setFromCVMat(mat, surfaceDescriptor);
  return true;
}

void applyRasterizerEffectsAndMasksToSurfaceImpl(
    ArtifactAbstractLayer* targetLayer, QImage& surface, DetailLevel lod)
{
  // Feature 1: Effect LOD Integration
  // Downsample surface based on LOD before applying effects to reduce cost.
  const QImage processedSurface = downsampleForLOD(surface, lod);
  if (processedSurface.isNull()) return;

  ArtifactCore::ImageF32x4_RGBA buffer;
  if (buildRasterizedSurfaceBuffer(targetLayer, processedSurface, &buffer)) {
    surface = buffer.toQImage();
  }
}

void applyRasterizerEffectsAndMasksToSurfaceImpl(
    ArtifactAbstractLayer* targetLayer,
    ArtifactCore::ImageF32x4_RGBA& surface,
    DetailLevel lod)
{
  ArtifactCore::ImageF32x4_RGBA processedSurface = downsampleForLOD(surface, lod);
  if (processedSurface.isEmpty()) {
    return;
  }

  ArtifactCore::ImageF32x4_RGBA buffer;
  if (buildRasterizedSurfaceBuffer(targetLayer, processedSurface, &buffer)) {
    surface = std::move(buffer);
  } else {
    surface = std::move(processedSurface);
  }
}

bool hasRasterizerEffectsOrMasks(ArtifactAbstractLayer* targetLayer)
{
  if (!targetLayer) {
    return false;
  }
  if (targetLayer->hasMasks()) {
    return true;
  }
  return targetLayer->hasEnabledRasterizerEffect();
}

QImage applyMatteStackToSurface(
    const QImage& surface,
    const ArtifactCore::MatteStack& matteStack,
    const std::vector<QImage>& sourceImages)
{
  if (matteStack.isEmpty() || surface.isNull()) {
    return surface;
  }

  const int w = surface.width();
  const int h = surface.height();
  if (w <= 0 || h <= 0) {
    return surface;
  }

  const size_t pixelCount = static_cast<size_t>(w) * h;
  std::vector<float> combinedMask(pixelCount, 0.0f);
  // Scratch reused across matte nodes. The first enabled node writes straight
  // into combinedMask, later nodes fill this buffer and combine into it, so a
  // stack of N mattes no longer allocates N full-size masks per frame.
  std::vector<float> matteMask(pixelCount, 0.0f);

  const auto& nodes = matteStack.nodes();
  int sourceIndex = 0;
  bool hasCurrent = false;

  for (const auto& node : nodes) {
    if (!node.isEnabled() || node.sourceLayerId().isNil()) {
        continue;
    }
    if (sourceIndex >= static_cast<int>(sourceImages.size())) {
      break;
    }

    const QImage& srcImg = sourceImages[sourceIndex];
    ++sourceIndex;

    if (srcImg.isNull()) {
      continue;
    }

    const int srcW = srcImg.width();
    const int srcH = srcImg.height();
    if (srcW <= 0 || srcH <= 0) {
      continue;
    }

    const QImage sourceImage =
        srcImg.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    std::vector<float>& maskTarget = hasCurrent ? matteMask : combinedMask;
    const auto* sourceBits = sourceImage.constBits();
    const int sourceStride = sourceImage.bytesPerLine();
    const bool useLuminance =
        ArtifactCore::MatteModeUtils::isLuminance(node.mode());
    const bool invertMask = ArtifactCore::MatteModeUtils::isInverted(node.mode());
    ArtifactCore::Parallel::ForPixels(0, h, w, h, [&](int y) {
        for (int x = 0; x < w; ++x) {
          const int sx = std::min(x * srcW / w, srcW - 1);
          const int sy = std::min(y * srcH / h, srcH - 1);
          const QRgb pixel = reinterpret_cast<const QRgb*>(
              sourceBits + sy * sourceStride)[sx];

          float v = 0.0f;
          if (useLuminance) {
            v = (qRed(pixel) * 0.299f + qGreen(pixel) * 0.587f + qBlue(pixel) * 0.114f) / 255.0f;
          } else {
            v = qAlpha(pixel) / 255.0f;
          }

          if (invertMask) {
            v = 1.0f - v;
          }
          maskTarget[static_cast<size_t>(y) * w + x] = std::clamp(v, 0.0f, 1.0f);
        }
    });

    if (!hasCurrent) {
      hasCurrent = true;
      continue;
    }

    const ArtifactCore::MatteStackMode stackMode = matteStack.stackMode();
    ArtifactCore::Parallel::ForSize(0, pixelCount, pixelCount,
                                    [&](size_t i) {
        switch (stackMode) {
        case ArtifactCore::MatteStackMode::Add:
          combinedMask[i] = std::min(1.0f, combinedMask[i] + matteMask[i]);
          break;
        case ArtifactCore::MatteStackMode::Common:
          combinedMask[i] = std::min(combinedMask[i], matteMask[i]);
          break;
        case ArtifactCore::MatteStackMode::Subtract:
          combinedMask[i] = std::max(0.0f, combinedMask[i] - matteMask[i]);
          break;
        case ArtifactCore::MatteStackMode::Difference:
          combinedMask[i] = std::abs(combinedMask[i] - matteMask[i]);
          break;
        }
    });
  }

  QImage result = surface.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  auto* resultBits = result.bits();
  const int resultStride = result.bytesPerLine();
  ArtifactCore::Parallel::ForPixels(0, h, w, h, [&](int y) {
      auto* resultRow = reinterpret_cast<QRgb*>(resultBits + y * resultStride);
      for (int x = 0; x < w; ++x) {
        const size_t idx = static_cast<size_t>(y) * w + x;
        QRgb pixel = resultRow[x];
        const float mask = combinedMask[idx];
        int a = static_cast<int>(qAlpha(pixel) * mask);
        const int r = static_cast<int>(qRed(pixel) * mask);
        const int g = static_cast<int>(qGreen(pixel) * mask);
        const int b = static_cast<int>(qBlue(pixel) * mask);
        resultRow[x] = qRgba(std::clamp(r, 0, 255),
                             std::clamp(g, 0, 255),
                             std::clamp(b, 0, 255),
                             std::clamp(a, 0, 255));
      }
  });
  return result;
}

static QImage applyLayerMatteReferencesToSurfaceImpl(
    const QImage& surface,
    const std::vector<LayerMatteReference>& references,
    const QHash<ArtifactCore::Id, QImage>& sourceImages,
    QString* diagnosticOut,
    ArtifactCore::Id excludedSourceLayerId = {})
{
  if (surface.isNull() || references.empty()) {
    return surface;
  }
  const int width = surface.width();
  const int height = surface.height();
  if (width <= 0 || height <= 0) {
    return surface;
  }

  // Keep the software path aligned with the GPU path: an incomplete matte
  // stack must not partially mask the layer with only the sources that happen
  // to be available in this frame.
  QStringList missingSourceIds;
  for (const auto& ref : references) {
    if (!ref.enabled || ref.sourceLayerId.isNil() ||
        ref.sourceLayerId == excludedSourceLayerId) {
      continue;
    }
    // fitMatteSourceToTarget only fails for a null source or a non-positive
    // target size, both already excluded here. Resizing just to validate would
    // repeat the full-frame scale that the build loop below performs.
    const auto sourceIt = sourceImages.constFind(ref.sourceLayerId);
    if (sourceIt == sourceImages.constEnd() || sourceIt.value().isNull()) {
      const QString sourceId = ref.sourceLayerId.toString();
      if (!sourceId.isEmpty() && !missingSourceIds.contains(sourceId)) {
        missingSourceIds.append(sourceId);
      }
    }
  }
  if (!missingSourceIds.isEmpty()) {
    missingSourceIds.sort();
    static QMutex diagnosticMutex;
    static QSet<QString> reportedMissingSources;
    const QString diagnosticKey = missingSourceIds.join(QStringLiteral(","));
    bool reportDiagnostic = false;
    {
      QMutexLocker lock(&diagnosticMutex);
      if (!reportedMissingSources.contains(diagnosticKey)) {
        if (reportedMissingSources.size() >= 512) {
          reportedMissingSources.clear();
        }
        reportedMissingSources.insert(diagnosticKey);
        reportDiagnostic = true;
      }
    }
    if (reportDiagnostic) {
      qWarning() << "[CompositionView][MatteDiagnostics] incomplete matte stack;"
                 << "missingSources=" << diagnosticKey;
    }
    if (diagnosticOut) {
      if (!diagnosticOut->isEmpty()) {
        diagnosticOut->append(QLatin1Char(' '));
      }
      diagnosticOut->append(
          QStringLiteral("[Matte] missingSources=%1").arg(diagnosticKey));
    }
    return surface;
  }

  std::vector<float> combined(static_cast<size_t>(width) * height, 0.0f);
  bool hasCombined = false;
  bool hasSource = false;
  for (const auto& ref : references) {
    if (!ref.enabled || ref.sourceLayerId.isNil() ||
        ref.sourceLayerId == excludedSourceLayerId) {
      continue;
    }
    const auto sourceIt = sourceImages.constFind(ref.sourceLayerId);
    if (sourceIt == sourceImages.constEnd() || sourceIt.value().isNull()) {
      continue;
    }
    // Keep the source in straight-alpha RGBA while extracting Luma.  The GPU
    // matte shader reads RGB independently from alpha; premultiplying here
    // would make translucent colored matte pixels dimmer on the CPU path.
    const QImage fitted = fitMatteSourceToTarget(
        sourceIt.value(), QSize(width, height), ref.fitMode);
    if (fitted.isNull()) {
      continue;
    }
    const bool useLuma = ref.type == MatteType::Luma ||
                         ref.type == MatteType::InverseLuma;
    const float opacity = std::clamp(ref.opacity, 0.0f, 1.0f);
    ArtifactCore::Parallel::ForPixels(0, height, width, height, [&](int y) {
      const auto* row = fitted.constScanLine(y);
      for (int x = 0; x < width; ++x) {
        const auto* pixel = row + x * 4;
        float value = useLuma
            ? (0.299f * pixel[0] + 0.587f * pixel[1] +
               0.114f * pixel[2]) / 255.0f
            : pixel[3] / 255.0f;
        if (ref.invert) {
          value = 1.0f - value;
        }
        value = std::clamp(value * opacity, 0.0f, 1.0f);
        const size_t index = static_cast<size_t>(y) * width + x;
        if (!hasCombined) {
          combined[index] = value;
        } else {
          switch (ref.blendMode) {
          case MatteBlendMode::Add:
            combined[index] = std::min(1.0f, combined[index] + value);
            break;
          case MatteBlendMode::Subtract:
            combined[index] = std::max(0.0f, combined[index] - value);
            break;
          case MatteBlendMode::Intersect:
            combined[index] = std::min(combined[index], value);
            break;
          case MatteBlendMode::Difference:
            combined[index] = std::abs(combined[index] - value);
            break;
          }
        }
      }
    });
    hasCombined = true;
    hasSource = true;
  }
  if (!hasSource) {
    return surface;
  }

  QImage result = surface.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  auto* resultBits = result.bits();
  const int resultStride = result.bytesPerLine();
  ArtifactCore::Parallel::ForPixels(0, height, width, height, [&](int y) {
    auto* row = reinterpret_cast<QRgb*>(resultBits + y * resultStride);
    for (int x = 0; x < width; ++x) {
      const float factor = combined[static_cast<size_t>(y) * width + x];
      const QRgb pixel = row[x];
      row[x] = qRgba(
          std::clamp(static_cast<int>(qRed(pixel) * factor + 0.5f), 0, 255),
          std::clamp(static_cast<int>(qGreen(pixel) * factor + 0.5f), 0, 255),
          std::clamp(static_cast<int>(qBlue(pixel) * factor + 0.5f), 0, 255),
          std::clamp(static_cast<int>(qAlpha(pixel) * factor + 0.5f), 0, 255));
    }
  });
  return result;
}

} // namespace

bool drawGpuClonerGridInstances(
    const ArtifactAbstractLayer* layer, ArtifactIRenderer* renderer,
    const QMatrix4x4& baseTransform,
    GpuClonerGridInstanceDrawCallback drawCallback, void* drawContext)
{
  if (!layer || !renderer || !drawCallback ||
      !renderer->clonerGridPlacementGpuReady()) {
    return false;
  }

  ClonerGridDrawContext placementContext{renderer, {}};
  const auto indexedDraw = [&](const QMatrix4x4& instanceTransform,
                               float instanceWeight, int cloneIndex) {
    ensureClonerGridPlacementDispatched(placementContext);
    auto placementRange = placementContext.range;
    std::uint32_t placementIndex = 0;
    const bool transformMatches = placementRange.buffer &&
        gpuGridPlacementMatchesCpuInstance(
            baseTransform, instanceTransform, instanceWeight, cloneIndex,
            placementContext.generatorType, placementContext.settings,
            placementContext.modifierTranslationX,
            placementContext.modifierTranslationY,
            placementContext.modifierTranslationZ,
            placementContext.modifierRotationDegrees,
            placementContext.modifierScaleX,
            placementContext.modifierScaleY);
    if (transformMatches) {
      placementIndex =
          placementRange.firstIndex +
          (cloneIndex < 0 ? 0u : static_cast<std::uint32_t>(cloneIndex) + 1u);
    } else {
      placementRange = {};
    }
    drawCallback(drawContext, instanceTransform, instanceWeight,
                 placementRange, placementIndex);
  };

  return drawWithGpuEligibleClonerGridIndexed(
      layer, baseTransform, indexedDraw, &dispatchClonerGridPlacementObserver,
      &placementContext);
}

export QImage applyLayerMatteReferencesToSurface(
    const QImage& surface,
    const std::vector<LayerMatteReference>& references,
    const QHash<ArtifactCore::Id, QImage>& sourceImages,
    QString* diagnosticOut = nullptr)
{
  return applyLayerMatteReferencesToSurfaceImpl(surface, references,
                                                sourceImages, diagnosticOut);
}

StaticLayerGpuCacheDiagnostics staticLayerGpuCacheDiagnostics()
{
  QMutexLocker lock(&staticLayerGpuCacheMutex());
  StaticLayerGpuCacheDiagnostics diagnostics;
  const auto& cache = staticLayerGpuCache();
  const auto& counters = staticLayerGpuCacheCounters();
  diagnostics.hitCount = counters.hitCount;
  diagnostics.missCount = counters.missCount;
  diagnostics.entryCount = cache.size();
  diagnostics.totalBytes = counters.totalByteSize;
  return diagnostics;
}

void clearStaticLayerGpuCache()
{
  clearStaticLayerGpuCache(nullptr);
}

void clearStaticLayerGpuCache(GPUTextureCacheManager* /*gpuTextureCacheManager*/)
{
  // Static entries no longer hold manager-bound textures (see the struct
  // definition), so clearing the content is the whole job. The parameter is
  // kept for the exported signature.
  QMutexLocker lock(&staticLayerGpuCacheMutex());
  staticLayerGpuCache().clear();
  staticLayerGpuCacheCounters() = {};
}

void applyRasterizerEffectsAndMasksToSurface(
    ArtifactAbstractLayer* targetLayer, QImage& surface, DetailLevel lod)
{
  applyRasterizerEffectsAndMasksToSurfaceImpl(targetLayer, surface, lod);
}

void applyRasterizerEffectsAndMasksToSurface(
    ArtifactAbstractLayer* targetLayer,
    ArtifactCore::ImageF32x4_RGBA& surface, DetailLevel lod)
{
  applyRasterizerEffectsAndMasksToSurfaceImpl(targetLayer, surface, lod);
}

bool layerHasCpuRasterizerWork(ArtifactAbstractLayer* layer)
{
  return hasRasterizerEffectsOrMasks(layer);
}

bool layerUsesSurfaceUploadForCompositionView(ArtifactAbstractLayer* layer)
{
  if (!layer) {
    return false;
  }
  if (hasRasterizerEffectsOrMasks(layer)) {
    return true;
  }
  return dynamic_cast<ArtifactImageLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactSvgLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactVideoLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactTextLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactSolid2DLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactSolidImageLayer*>(layer) != nullptr;
}

bool layerUsesGpuTextureCacheForCompositionView(ArtifactAbstractLayer* layer)
{
  if (!layer) {
    return false;
  }

  return dynamic_cast<ArtifactImageLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactSvgLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactVideoLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactTextLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactSolid2DLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactSolidImageLayer*>(layer) != nullptr;
}

bool layerUsesStaticLayerGpuCacheForCompositionView(ArtifactAbstractLayer* layer)
{
  if (!layer || !layer->usesLayerCache()) {
    return false;
  }

  if (auto* imageLayer = dynamic_cast<ArtifactImageLayer*>(layer);
      imageLayer && imageLayer->isImageSequence()) {
    // A sequence changes its source frame as the playhead advances.  Keep it
    // on the frame-aware surface path instead of retaining a static texture
    // across timeline frames.
    return false;
  }

  if (dynamic_cast<ArtifactVideoLayer*>(layer) != nullptr ||
      dynamic_cast<ArtifactParticleLayer*>(layer) != nullptr ||
      dynamic_cast<ArtifactFormParticleLayer*>(layer) != nullptr ||
      dynamic_cast<ArtifactCompositionLayer*>(layer) != nullptr) {
    return false;
  }

  return dynamic_cast<ArtifactImageLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactSvgLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactTextLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactSolid2DLayer*>(layer) != nullptr ||
         dynamic_cast<ArtifactSolidImageLayer*>(layer) != nullptr;
}

static bool applyCompositionFinalEffectsToBufferWithEffects(
    ArtifactAbstractComposition* composition,
    ArtifactCore::ImageF32x4_RGBA& buffer,
    std::vector<SharedPtr<ArtifactAbstractEffect>>& effects)
{
  if (!composition || buffer.isEmpty()) {
    return false;
  }

  if (!ArtifactAbstractEffect::isStageOrderValid(effects)) {
    effects = ArtifactAbstractEffect::sortedByStage(effects);
  }
  ArtifactCore::ImageF32x4RGBAWithCache current(buffer);

  for (const auto& effect : effects) {
    if (!effect || !effect->isEnabled() ||
        effect->pipelineStage() != EffectPipelineStage::Rasterizer) {
      continue;
    }
    ArtifactCore::ImageF32x4RGBAWithCache next;
    effect->setContext(makeCompositionEffectContext(
        composition,
        QRectF(0.0, 0.0, static_cast<qreal>(current.width()),
               static_cast<qreal>(current.height()))));
    effect->applyToCpuSurface(current, next);
    current.swap(next);
  }

  buffer = current.image();
  return true;
}

bool applyCompositionFinalEffectsToBuffer(
    ArtifactAbstractComposition* composition,
    ArtifactCore::ImageF32x4_RGBA& buffer)
{
  if (!composition || buffer.isEmpty() ||
      !composition->hasEnabledRasterizerEffect()) {
    return false;
  }

  auto effects = composition->getEffects();
  return applyCompositionFinalEffectsToBufferWithEffects(
      composition, buffer, effects);
}

bool applyCompositionFinalEffectsToImage(ArtifactAbstractComposition* composition,
                                         QImage& image,
                                         DetailLevel lod)
{
  if (!composition || image.isNull() ||
      !composition->hasEnabledRasterizerEffect()) {
    return false;
  }

  auto effects = composition->getEffects();

  const QImage processedImage = downsampleForLOD(image, lod);
  if (processedImage.isNull()) {
    return false;
  }

  const QImage effectImage = normalizeQImageForCvEffectBoundary(processedImage);
  cv::Mat mat = ArtifactCore::CvUtils::qImageToCvMat(effectImage, true);
  if (mat.type() != CV_32FC4) {
    mat.convertTo(mat, CV_32FC4, 1.0 / 255.0);
  }

  ArtifactCore::ImageF32x4_RGBA buffer;
  // The conversion buffer is owned by `mat`, so avoid a second full-frame copy.
  buffer.setFromCVMatOwned(std::move(mat),
                           qImageCvMatSurfaceDescriptor(effectImage));
  if (!applyCompositionFinalEffectsToBufferWithEffects(
          composition, buffer, effects)) {
    return false;
  }

  image = buffer.toQImage();
  return true;
}

// GPU particle surfaces for effect/mask pipelines: one persistent offscreen
// renderer per layer. Entries are only ever touched under the mutex below,
// so concurrent viewport/offline draw threads serialize on the (fast) GPU
// surface pass instead of racing on device resources.
struct ParticleGpuSurfaceHelper {
  const void* device = nullptr;
  std::shared_ptr<OffscreenCompositionRenderer> renderer;
};

QImage renderParticleSurfaceGPU(ArtifactIRenderer* renderer,
                                ArtifactParticleLayer* layer,
                                int64_t targetFrame,
                                const QSize& surfaceSize,
                                const QTransform& surfaceMap)
{
  if (!renderer || !layer || surfaceSize.width() <= 0 ||
      surfaceSize.height() <= 0) {
    return {};
  }
  const auto deviceHolder = renderer->device();
  const void* deviceKey = deviceHolder.RawPtr();
  if (!deviceKey) {
    return {};
  }
  static QMutex mutex;
  static QHash<QString, ParticleGpuSurfaceHelper> helpers;
  QMutexLocker lock(&mutex);
  const QString ownerKey = layer->id().toString();
  // Helpers own a renderer plus render-target textures. Evict one entry that is
  // not the current layer instead of clearing the table, which used to force a
  // full device-resource rebuild for every helper on the next frame.
  if (helpers.size() > 16) {
    for (auto evict = helpers.begin(); evict != helpers.end(); ++evict) {
      if (evict.key() != ownerKey) {
        helpers.erase(evict);
        break;
      }
    }
  }
  auto it = helpers.find(ownerKey);
  if (it == helpers.end() || it->device != deviceKey || !it->renderer) {
    // Construction compiles device resources once; reuse amortizes it.
    // Stale-device entries release their device reference here.
    ParticleGpuSurfaceHelper entry;
    entry.device = deviceKey;
    entry.renderer = std::make_shared<OffscreenCompositionRenderer>(
        deviceHolder, renderer->immediateContext(),
        static_cast<Diligent::Uint32>(surfaceSize.width()),
        static_cast<Diligent::Uint32>(surfaceSize.height()));
    it = helpers.insert(ownerKey, std::move(entry));
  }
  return it->renderer->renderParticleSurfaceToQImage(
      FramePosition(targetFrame), layer, surfaceSize, surfaceMap);
}

// Nested precomp compositions are rendered into their own target at the mapped
// child frame instead of reusing a frame-independent layer thumbnail (which has
// no transform and no time). One offscreen renderer is cached per precomp layer
// so the target survives across frames.
struct PrecompGpuRenderHelper {
  const void* device = nullptr;
  QSize size;
  std::shared_ptr<OffscreenCompositionRenderer> renderer;
};

QImage renderPrecompCompositionGPU(ArtifactIRenderer* renderer,
                                   const QString& cacheKey,
                                   ArtifactAbstractComposition* composition,
                                   int64_t frameNumber,
                                   const QSize& size)
{
  if (!renderer || !composition || cacheKey.isEmpty() ||
      size.width() <= 0 || size.height() <= 0) {
    return {};
  }
  const auto deviceHolder = renderer->device();
  const void* deviceKey = deviceHolder.RawPtr();
  if (!deviceKey) {
    return {};
  }
  static QMutex mutex;
  static QHash<QString, PrecompGpuRenderHelper> helpers;
  QMutexLocker lock(&mutex);
  // Same eviction policy as the particle helpers: drop one entry that is not
  // the one being requested rather than tearing down every cached renderer.
  if (helpers.size() > 16) {
    for (auto evict = helpers.begin(); evict != helpers.end(); ++evict) {
      if (evict.key() != cacheKey) {
        helpers.erase(evict);
        break;
      }
    }
  }
  auto it = helpers.find(cacheKey);
  if (it == helpers.end() || it->device != deviceKey || it->size != size) {
    PrecompGpuRenderHelper entry;
    entry.device = deviceKey;
    entry.size = size;
    entry.renderer = std::make_shared<OffscreenCompositionRenderer>(
        deviceHolder, renderer->immediateContext(),
        static_cast<Diligent::Uint32>(size.width()),
        static_cast<Diligent::Uint32>(size.height()));
    it = helpers.insert(cacheKey, std::move(entry));
  }
  return it->renderer->renderToQImage(FramePosition(frameNumber), composition);
}

static void drawLayerForCompositionViewImpl(
    ArtifactAbstractLayer* layer, ArtifactIRenderer* renderer,
    float opacityOverride, QString* videoDebugOut,
    QHash<QString, LayerSurfaceCacheEntry>* surfaceCache,
    GPUTextureCacheManager* gpuTextureCacheManager,
    int64_t cacheFrameNumber, bool offlineRender, DetailLevel lod,
    const std::vector<ArtifactCore::Light>* sceneLights,
    const QHash<ArtifactCore::Id, QImage>* matteSourceImages,
    bool* outLayerDrawHandlesOverlay)
{
  if (outLayerDrawHandlesOverlay) *outLayerDrawHandlesOverlay = false;
  if (!layer || !renderer) {
    return;
  }

  ClonerGridDrawContext clonerGridDrawContext{renderer, {}};
  const auto placementObserver =
      (!offlineRender && renderer->clonerGridPlacementGpuReady())
          ? &dispatchClonerGridPlacementObserver
          : nullptr;
  void *placementObserverContext =
      placementObserver ? &clonerGridDrawContext : nullptr;
  const auto drawWithPlacementObserver =
      [](const ArtifactAbstractLayer *cloneLayer,
         const QMatrix4x4 &transform,
         const std::function<void(const QMatrix4x4 &, float)> &drawFn) {
         drawWithClonerEffect(cloneLayer, transform, drawFn);
      };
  const auto drawWithPlacementObserverIndexed =
      [placementObserver, placementObserverContext](
          const ArtifactAbstractLayer *cloneLayer,
          const QMatrix4x4 &transform,
          const std::function<void(const QMatrix4x4 &, float, int)> &drawFn) {
        if (placementObserverContext) {
          auto *drawContext =
              static_cast<ClonerGridDrawContext *>(placementObserverContext);
          drawContext->range = {};
          drawContext->generatorType = {};
          drawContext->settings = {};
          drawContext->dispatchAttempted = false;
        }
        const auto indexedDrawFn = [&](const QMatrix4x4 &instanceTransform,
                                       float weight, int cloneIndex) {
          drawFn(instanceTransform, weight, cloneIndex);
        };
         if (drawWithGpuEligibleClonerGridIndexed(
                cloneLayer, transform, indexedDrawFn, placementObserver,
                placementObserverContext)) {
          return;
        }
         drawWithClonerEffectIndexed(cloneLayer, transform, indexedDrawFn,
                                      placementObserver,
                                      placementObserverContext);
      };

  if (offlineRender && !layer->shouldIncludeInFinalRender()) {
    return;
  }

  const bool layerCacheEnabled = layer->usesLayerCache();

  const QRectF localRect = layer->localBounds();
  if (!localRect.isValid() || localRect.width() <= 0.0 ||
      localRect.height() <= 0.0) {
    qDebug() << "[drawLayerForCompositionView] skip layer: invalid local bounds"
             << "id=" << layer->id().toString() << "rect=" << localRect
             << "sourceSize=" << layer->sourceSize().width << "x" << layer->sourceSize().height;
    return;
  }

  registerCompositionViewContextSnapshot(layer, offlineRender, lod);

  const QMatrix4x4 globalTransform4x4 = layer->getGlobalTransform4x4();

  auto applySurfaceAndDraw = [&](
      QImage surface, const QRectF& rect, bool allowSurfaceCache,
      const std::vector<LayerMatteReference>* providedMatteReferences = nullptr,
      bool skipLodDownsample = false,
      ArtifactImageLayer* depthMeshLayer = nullptr) {
    if (surface.isNull()) {
      return false;
    }

    const auto targetLayerId = layer->id();
    bool hasResolvedMattes = false;
    if (matteSourceImages) {
      if (providedMatteReferences) {
        hasResolvedMattes = std::any_of(
            providedMatteReferences->cbegin(), providedMatteReferences->cend(),
            [targetLayerId](const LayerMatteReference& ref) {
              return ref.enabled && !ref.sourceLayerId.isNil() &&
                     ref.sourceLayerId != targetLayerId;
            });
      } else {
        hasResolvedMattes = layer->hasEnabledExternalMatteReference();
      }
    }
    if (hasResolvedMattes) {
      if (providedMatteReferences) {
        surface = applyLayerMatteReferencesToSurfaceImpl(
            surface, *providedMatteReferences, *matteSourceImages,
            videoDebugOut, targetLayerId);
      } else {
        const auto ownedMatteReferences = layer->matteReferences();
        surface = applyLayerMatteReferencesToSurfaceImpl(
            surface, ownedMatteReferences, *matteSourceImages, videoDebugOut,
            targetLayerId);
      }
    }

    // The deterministic non-3D scene-light lift is baked into the cached
    // surface instead of being re-applied on every frame.  That keeps the GPU
    // texture cache usable for lit layers and removes an O(W*H) CPU pass from
    // each frame that reuses a cached surface.
    const float sceneLightLift =
        (sceneLights && !sceneLights->empty() && !layer->is3D())
            ? std::min(0.18f, 0.03f * static_cast<float>(sceneLights->size()))
            : 0.0f;
    const bool usesGpuTextureCache =
        !hasResolvedMattes && layerCacheEnabled && gpuTextureCacheManager &&
        layerUsesGpuTextureCacheForCompositionView(layer);
    const bool usesStaticGpuCache = !hasResolvedMattes &&
        layerUsesStaticLayerGpuCacheForCompositionView(layer);
    const bool usesSurfaceCache = !hasResolvedMattes &&
        surfaceCache && (allowSurfaceCache || usesGpuTextureCache ||
                         usesStaticGpuCache);
    const QString ownerId = usesSurfaceCache || usesStaticGpuCache
                                ? layer->id().toString()
                                : QString{};
    QString cacheSignature = usesSurfaceCache || usesStaticGpuCache
                                       ? buildLayerSurfaceCacheKey(
                                       layer, surface.size(), cacheFrameNumber)
                                 : QString{};
    // The lift is baked into the cached surface, so it stays part of the
    // surface/GPU cache identity.
    if (!cacheSignature.isEmpty() && sceneLightLift > 0.0f) {
      cacheSignature +=
          QStringLiteral("|scene-light-lift=%1").arg(sceneLightLift, 0, 'f', 6);
    }
    QString gpuOwnerId = ownerId;
    QString gpuCacheSignature = cacheSignature;
    // A lit layer carries a layer-specific lift, so it must not alias the
    // shared source asset texture.
    if (!allowSurfaceCache && sceneLightLift <= 0.0f) {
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
    LayerSurfaceCacheEntry* cacheEntry = nullptr;
    // The process-global static cache is shared by concurrent draw threads
    // (live viewport + offline queue): nothing from it outlives the locked
    // window — content is copied out, and no manager-bound handle is stored.
    bool staticCacheHitOrInserted = false;
    ArtifactCore::SharedPtr<ArtifactCore::ImageF32x4_RGBA> directProcessedBuffer;

    // Bake the scene-light lift into the content that is stored in the caches.
    // Cache hits then reuse the lifted surface/buffer, so the lift is no longer
    // recomputed for every frame.
    bool sceneLightLiftBaked = false;
    bool staticCacheInserted = false;
    const auto bakeSceneLightLift = [&]() {
      if (sceneLightLiftBaked || sceneLightLift <= 0.0f) {
        return;
      }
      sceneLightLiftBaked = true;
      if (directProcessedBuffer && !directProcessedBuffer->isEmpty()) {
        // The lift is channel-order invariant. Edit canonical BGRA backing
        // directly so cached pixels keep their order without a full-frame swap.
        float* pixels = directProcessedBuffer->rgba32fData();
        const int width = directProcessedBuffer->width();
        const int height = directProcessedBuffer->height();
        if (!pixels || width <= 0 || height <= 0) {
          return;
        }
        for (int y = 0; y < height; ++y) {
          float* row = pixels + static_cast<std::size_t>(y) *
                                    static_cast<std::size_t>(width) * 4u;
          for (int x = 0; x < width; ++x) {
            float* pixel = row + static_cast<std::size_t>(x) * 4u;
            for (int channel = 0; channel < 3; ++channel) {
              pixel[channel] = std::clamp(
                  pixel[channel] + (1.0f - pixel[channel]) * sceneLightLift,
                  0.0f, 1.0f);
            }
          }
        }
        return;
      }
      if (surface.isNull()) {
        return;
      }
      QImage lit = surface.convertToFormat(QImage::Format_ARGB32_Premultiplied);
      auto* litBits = lit.bits();
      const int litStride = lit.bytesPerLine();
      for (int y = 0; y < lit.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(litBits + y * litStride);
        for (int x = 0; x < lit.width(); ++x) {
          const int r = qRed(row[x]);
          const int g = qGreen(row[x]);
          const int b = qBlue(row[x]);
          const int a = qAlpha(row[x]);
          row[x] = qRgba(
              std::clamp(static_cast<int>(r + (255 - r) * sceneLightLift), 0, 255),
              std::clamp(static_cast<int>(g + (255 - g) * sceneLightLift), 0, 255),
              std::clamp(static_cast<int>(b + (255 - b) * sceneLightLift), 0, 255),
              a);
        }
      }
      surface = std::move(lit);
    };

    if (usesStaticGpuCache &&
        !cacheSignature.isEmpty()) {
      QMutexLocker staticCacheLock(&staticLayerGpuCacheMutex());
      auto &staticCache = staticLayerGpuCache();
      auto it = staticCache.find(ownerId);
      if (it != staticCache.end() && it->ownerId == ownerId &&
          it->cacheSignature == cacheSignature) {
        auto &entry = *it;
        ++staticLayerGpuCacheCounters().hitCount;
        entry.lastFrameNumber = cacheFrameNumber;
        directProcessedBuffer = entry.processedBuffer;
        // Cached content already carries the lift for this cache identity.
        sceneLightLiftBaked = true;
        if (!entry.processedSurface.isNull()) {
          surface = entry.processedSurface;
        }
        staticCacheHitOrInserted = true;
      } else {
        ++staticLayerGpuCacheCounters().missCount;
      }
    }

    if (usesSurfaceCache && !cacheSignature.isEmpty()) {
      auto cacheIt = surfaceCache->find(ownerId);
      if (cacheIt != surfaceCache->end() &&
          cacheIt->ownerId == ownerId &&
          cacheIt->cacheSignature == cacheSignature &&
          (!cacheIt->processedSurface.isNull() ||
           cacheIt->processedBuffer ||
           (usesGpuTextureCache &&
            gpuTextureCacheManager->isValid(cacheIt->gpuTextureHandle)))) {
        cacheEntry = &(*cacheIt);
        directProcessedBuffer = cacheEntry->processedBuffer;
        // Cached content already carries the lift for this cache identity.
        sceneLightLiftBaked = true;
        if (!cacheEntry->processedSurface.isNull()) {
          surface = cacheEntry->processedSurface;
        }
      } else {
        ArtifactCore::SharedPtr<ArtifactCore::ImageF32x4_RGBA> processedBuffer;
        if (allowSurfaceCache) {
          ArtifactCore::ImageF32x4_RGBA processed;
          if (buildRasterizedSurfaceBuffer(layer, surface, &processed)) {
            processedBuffer = ArtifactCore::makeShared<ArtifactCore::ImageF32x4_RGBA>(
                std::move(processed));
          }
        }
        directProcessedBuffer = processedBuffer;
        // The content was rebuilt for this frame, so it still needs the lift.
        sceneLightLiftBaked = false;
        bakeSceneLightLift();

        LayerSurfaceCacheEntry entry;
        entry.ownerId = ownerId;
        entry.cacheSignature = cacheSignature;
        entry.processedBuffer = processedBuffer;
        entry.processedSurface = processedBuffer ? QImage{} : surface;
        entry.frameNumber = cacheFrameNumber;
        if (usesGpuTextureCache) {
          if (entry.processedBuffer) {
            entry.gpuTextureHandle = gpuTextureCacheManager->acquireOrCreate(gpuOwnerId, gpuCacheSignature, *entry.processedBuffer);
          } else {
            entry.gpuTextureHandle = gpuTextureCacheManager->acquireOrCreate(gpuOwnerId, gpuCacheSignature, surface);
          }
        }
        (*surfaceCache)[ownerId] = entry;
        cacheEntry = &(*surfaceCache)[ownerId];
      }
    } else if (allowSurfaceCache) {
      const QImage processedSurface = skipLodDownsample
                                          ? surface
                                          : downsampleForLOD(surface, lod);
      ArtifactCore::ImageF32x4_RGBA processed;
      if (!processedSurface.isNull() &&
          buildRasterizedSurfaceBuffer(layer, processedSurface, &processed)) {
        directProcessedBuffer =
            ArtifactCore::makeShared<ArtifactCore::ImageF32x4_RGBA>(
                std::move(processed));
      } else if (!processedSurface.isNull()) {
        surface = processedSurface;
      }
    }

    // No cache supplied this frame's content, so apply the lift once here.
    bakeSceneLightLift();

    if (usesStaticGpuCache && !staticCacheHitOrInserted &&
        !cacheSignature.isEmpty()) {
      // Build content outside the lock; the map touch is one window.
      ArtifactCore::SharedPtr<ArtifactCore::ImageF32x4_RGBA> staticInsertBuffer =
          directProcessedBuffer;
      if (!staticInsertBuffer && allowSurfaceCache) {
        ArtifactCore::ImageF32x4_RGBA processed;
        if (buildRasterizedSurfaceBuffer(layer, surface, &processed)) {
          staticInsertBuffer = ArtifactCore::makeShared<ArtifactCore::ImageF32x4_RGBA>(
              std::move(processed));
        }
      }
      const QImage staticInsertSurface =
          staticInsertBuffer ? QImage{} : surface;
      const size_t staticInsertBytes =
          staticInsertBuffer
              ? staticInsertBuffer->totalPixels() * 4 * sizeof(float)
              : static_cast<size_t>(surface.bytesPerLine()) *
                    static_cast<size_t>(std::max(0, surface.height()));
      {
        QMutexLocker staticCacheLock(&staticLayerGpuCacheMutex());
        auto &staticCache = staticLayerGpuCache();
        const auto existing = staticCache.find(ownerId);
        if (existing != staticCache.end()) {
          auto& totalBytes = staticLayerGpuCacheCounters().totalByteSize;
          totalBytes = totalBytes > existing->byteSize
              ? totalBytes - existing->byteSize
              : 0;
        }
        StaticLayerGpuCacheEntry entry;
        entry.ownerId = ownerId;
        entry.cacheSignature = cacheSignature;
        entry.lastFrameNumber = cacheFrameNumber;
        entry.processedBuffer = staticInsertBuffer;
        entry.processedSurface = staticInsertSurface;
        entry.byteSize = staticInsertBytes;
        staticCache[ownerId] = std::move(entry);
        staticLayerGpuCacheCounters().totalByteSize += staticInsertBytes;
      }
      directProcessedBuffer = staticInsertBuffer;
      staticCacheHitOrInserted = true;
      staticCacheInserted = true;
    }

    if (depthMeshLayer) {
      Diligent::ITextureView* depthColorView = nullptr;
      if (usesGpuTextureCache && gpuTextureCacheManager) {
        GPUTextureCacheHandle textureHandle = cacheEntry
            ? cacheEntry->gpuTextureHandle
            : GPUTextureCacheHandle{};
        if (!gpuTextureCacheManager->isValid(textureHandle)) {
          if (directProcessedBuffer && !directProcessedBuffer->isEmpty()) {
            textureHandle = gpuTextureCacheManager->acquireOrCreate(
                gpuOwnerId, gpuCacheSignature, *directProcessedBuffer);
          } else if (!surface.isNull()) {
            textureHandle = gpuTextureCacheManager->acquireOrCreate(
                gpuOwnerId, gpuCacheSignature, surface);
          }
          if (cacheEntry) {
            cacheEntry->gpuTextureHandle = textureHandle;
          }
        }
        const auto binding =
            gpuTextureCacheManager->bindingRecord(textureHandle);
        if (binding.isValid()) {
          depthColorView = binding.srv;
        }
      }
      if (!depthColorView && directProcessedBuffer &&
          !directProcessedBuffer->isEmpty()) {
        depthColorView = renderer->textureForImage(*directProcessedBuffer);
      } else if (!depthColorView && !surface.isNull()) {
        depthColorView = renderer->textureForImage(surface);
      }
      if (depthColorView) {
        const float depthOpacity = opacityOverride >= 0.0f &&
                opacityOverride < 1.0f
            ? opacityOverride
            : layer->opacity();
        depthMeshLayer->draw(renderer, depthOpacity, depthColorView);
        if (staticCacheInserted) {
          trimStaticLayerGpuCache();
        }
        return true;
      }
    }

    // The scene-light lift is baked where this frame's content is
    // materialized above, so the previous per-frame full-image pass is gone.

    const float baseOpacity = (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());
    drawWithPlacementObserverIndexed(layer, globalTransform4x4,
      [&](const QMatrix4x4& instanceTransform, float instanceWeight,
          int cloneIndex) {
        const float finalOpacity = baseOpacity * instanceWeight;

        if (usesGpuTextureCache) {
          // The static cache is process-global and shared across manager
          // lifetimes, so it stores no handle: bind fresh for this manager
          // every frame (the manager's texture cache keeps that cheap). The
          // context-owned surface cache keeps its handle (unchanged).
          GPUTextureCacheHandle textureHandle{};
          if (staticCacheHitOrInserted) {
            if (directProcessedBuffer && !directProcessedBuffer->isEmpty()) {
              textureHandle = gpuTextureCacheManager->acquireOrCreate(
                  gpuOwnerId, gpuCacheSignature, *directProcessedBuffer);
            } else if (!surface.isNull()) {
              textureHandle = gpuTextureCacheManager->acquireOrCreate(
                  gpuOwnerId, gpuCacheSignature, surface);
            }
          } else if (cacheEntry) {
            textureHandle = cacheEntry->gpuTextureHandle;
            if (!gpuTextureCacheManager->isValid(textureHandle)) {
              if (cacheEntry->processedBuffer) {
                textureHandle = gpuTextureCacheManager->acquireOrCreate(
                    gpuOwnerId, gpuCacheSignature, *cacheEntry->processedBuffer);
              } else {
                const QImage& uploadSurface =
                    !cacheEntry->processedSurface.isNull()
                        ? cacheEntry->processedSurface
                        : surface;
                if (!uploadSurface.isNull()) {
                  textureHandle = gpuTextureCacheManager->acquireOrCreate(
                      gpuOwnerId, gpuCacheSignature, uploadSurface);
                }
              }
              cacheEntry->gpuTextureHandle = textureHandle;
            }
          }
          const auto binding = gpuTextureCacheManager->bindingRecord(textureHandle);
          if (binding.isValid()) {
            if (placementObserver && !hasResolvedMattes && !layer->is3D() &&
                instanceWeight == 1.0f) {
              ensureClonerGridPlacementDispatched(clonerGridDrawContext);
            }
            const auto& placementRange = clonerGridDrawContext.range;
            float stackOffsetX = 0.0f;
            float stackOffsetY = 0.0f;
            float stackOffsetZ = 0.0f;
            float stackRotationDegrees = 0.0f;
            float stackScaleX = 1.0f;
            float stackScaleY = 1.0f;
            const bool isGridPlacement =
                clonerGridDrawContext.generatorType ==
                    QStringLiteral("artifact.generator.cloner.grid") ||
                clonerGridDrawContext.generatorType ==
                    QStringLiteral("artifact.generator.cloner.matrix");
            const bool compatiblePlacementTransformStack =
                gpuCompatibleTransformStack(
                    clonerGridDrawContext.settings, stackOffsetX,
                    stackOffsetY, stackOffsetZ, stackRotationDegrees,
                    stackScaleX, stackScaleY);
            const bool useGpuPlacement =
                !hasResolvedMattes && !layer->is3D() && placementObserver &&
                compatiblePlacementTransformStack &&
                placementRange.buffer &&
                gpuGridPlacementMatchesCpuInstance(
                    globalTransform4x4, instanceTransform, instanceWeight,
                    cloneIndex, clonerGridDrawContext.generatorType,
                    clonerGridDrawContext.settings,
                    clonerGridDrawContext.modifierTranslationX,
                    clonerGridDrawContext.modifierTranslationY,
                    clonerGridDrawContext.modifierTranslationZ,
                    clonerGridDrawContext.modifierRotationDegrees,
                    clonerGridDrawContext.modifierScaleX,
                    clonerGridDrawContext.modifierScaleY);
            if (useGpuPlacement) {
              const std::uint32_t placementIndex =
                  placementRange.firstIndex +
                  (cloneIndex < 0 ? 0u
                                  : static_cast<std::uint32_t>(cloneIndex) + 1u);
              QMatrix4x4 placementBaseTransform = globalTransform4x4;
              if (isGridPlacement && cloneIndex >= 0) {
                placementBaseTransform.translate(
                    stackOffsetX, stackOffsetY, stackOffsetZ);
              }
              if (renderer->drawSpriteTransformedClonerGrid(
                      static_cast<float>(rect.x()),
                      static_cast<float>(rect.y()),
                      static_cast<float>(rect.width()),
                      static_cast<float>(rect.height()), placementBaseTransform,
                      instanceTransform, binding.srv, finalOpacity, placementRange,
                      placementIndex)) {
                return;
              }
            }
            renderer->drawSpriteTransformed(static_cast<float>(rect.x()),
                                 static_cast<float>(rect.y()),
                                 static_cast<float>(rect.width()),
                                 static_cast<float>(rect.height()),
                                 instanceTransform,
                                 binding.srv,
                                 finalOpacity);
            return;
          }
        }

        if (directProcessedBuffer && !directProcessedBuffer->isEmpty()) {
          renderer->drawSpriteTransformed(static_cast<float>(rect.x()),
                               static_cast<float>(rect.y()),
                               static_cast<float>(rect.width()),
                               static_cast<float>(rect.height()),
                               instanceTransform,
                               *directProcessedBuffer,
                               finalOpacity);
        } else {
          renderer->drawSpriteTransformed(static_cast<float>(rect.x()),
                               static_cast<float>(rect.y()),
                               static_cast<float>(rect.width()),
                               static_cast<float>(rect.height()),
                               instanceTransform,
                               surface,
                               finalOpacity);
        }
      });
    if (staticCacheInserted) {
      trimStaticLayerGpuCache();
    }
    return true;
  };

  auto tryDrawCachedRasterizedSurface = [&](
      const QSize& sourceSize, bool downsampleForPreview,
      bool hasExternalMatteReference) {
    if (sourceSize.width() <= 0 || sourceSize.height() <= 0) {
      return false;
    }

    const bool hasResolvedMattes =
        matteSourceImages && hasExternalMatteReference;
    if (hasResolvedMattes) {
      return false;
    }

    const bool useStaticCache =
        layerUsesStaticLayerGpuCacheForCompositionView(layer);
    const bool useGpuTextureCache = layerCacheEnabled && gpuTextureCacheManager &&
        layerUsesGpuTextureCacheForCompositionView(layer);
    const bool useSurfaceCache = surfaceCache &&
        (hasRasterizerEffectsOrMasks(layer) || useGpuTextureCache ||
         useStaticCache);
    // This lookup cannot succeed without an entry-owning cache. Avoid the
    // signature's formatting/property queries when there is nothing to query.
    // Image source/crop refresh has already run in the caller's image branch.
    if (!useStaticCache && !useSurfaceCache) {
      return false;
    }

    QSize surfaceSize = sourceSize;
    if (downsampleForPreview && lod != DetailLevel::High) {
      const float scale = lodScale(lod);
      surfaceSize.setWidth(std::max(
          1, static_cast<int>(std::round(surfaceSize.width() * scale))));
      surfaceSize.setHeight(std::max(
          1, static_cast<int>(std::round(surfaceSize.height() * scale))));
    }

    QString cacheSignature =
        buildLayerSurfaceCacheKey(layer, surfaceSize, cacheFrameNumber);
    if (cacheSignature.isEmpty()) {
      return false;
    }
    const float sceneLightLift =
        (sceneLights && !sceneLights->empty() && !layer->is3D())
            ? std::min(0.18f, 0.03f * static_cast<float>(sceneLights->size()))
            : 0.0f;
    if (sceneLightLift > 0.0f) {
      cacheSignature += QStringLiteral("|scene-light-lift=%1")
                            .arg(sceneLightLift, 0, 'f', 6);
    }

    const QString ownerId = layer->id().toString();
    // Same contract as the main draw path: content is copied out inside the
    // locked window, and no manager-bound handle comes from the static cache.
    bool staticContentAvailable = false;
    ArtifactCore::SharedPtr<ArtifactCore::ImageF32x4_RGBA> staticBufferLocal;
    QImage staticSurfaceLocal;
    LayerSurfaceCacheEntry* surfaceEntry = nullptr;
    if (useStaticCache) {
      QMutexLocker staticCacheLock(&staticLayerGpuCacheMutex());
      auto& cache = staticLayerGpuCache();
      const auto it = cache.find(ownerId);
      if (it != cache.end() && it->ownerId == ownerId &&
          it->cacheSignature == cacheSignature) {
        it->lastFrameNumber = cacheFrameNumber;
        ++staticLayerGpuCacheCounters().hitCount;
        staticBufferLocal = it->processedBuffer;
        staticSurfaceLocal = it->processedSurface;
        staticContentAvailable =
            staticBufferLocal || !staticSurfaceLocal.isNull();
      } else {
        ++staticLayerGpuCacheCounters().missCount;
      }
    }
    if (useSurfaceCache) {
      const auto it = surfaceCache->find(ownerId);
      if (it != surfaceCache->end() && it->ownerId == ownerId &&
          it->cacheSignature == cacheSignature) {
        surfaceEntry = &(*it);
      }
    }

    const bool staticSelected = staticContentAvailable;
    ArtifactCore::SharedPtr<ArtifactCore::ImageF32x4_RGBA>* processedBuffer =
        staticSelected ? nullptr
                       : (surfaceEntry ? &surfaceEntry->processedBuffer
                                       : nullptr);
    QImage* processedSurface =
        staticSelected ? nullptr
                       : (surfaceEntry ? &surfaceEntry->processedSurface
                                       : nullptr);
    const bool hasCpuContent =
        staticSelected ||
        (processedBuffer && *processedBuffer &&
         !(*processedBuffer)->isEmpty()) ||
        (processedSurface && !processedSurface->isNull());
    if (!staticSelected && !surfaceEntry) {
      return false;
    }

    GPUTextureBindingRecord binding;
    if (useGpuTextureCache) {
      GPUTextureCacheHandle textureHandle =
          surfaceEntry && !staticSelected ? surfaceEntry->gpuTextureHandle
                                          : GPUTextureCacheHandle{};
      if (!gpuTextureCacheManager->isValid(textureHandle) && hasCpuContent) {
        if (staticSelected) {
          if (staticBufferLocal && !staticBufferLocal->isEmpty()) {
            textureHandle = gpuTextureCacheManager->acquireOrCreate(
                ownerId, cacheSignature, *staticBufferLocal);
          } else if (!staticSurfaceLocal.isNull()) {
            textureHandle = gpuTextureCacheManager->acquireOrCreate(
                ownerId, cacheSignature, staticSurfaceLocal);
          }
        } else {
          if (processedBuffer && *processedBuffer &&
              !(*processedBuffer)->isEmpty()) {
            textureHandle = gpuTextureCacheManager->acquireOrCreate(
                ownerId, cacheSignature, **processedBuffer);
          } else if (processedSurface && !processedSurface->isNull()) {
            textureHandle = gpuTextureCacheManager->acquireOrCreate(
                ownerId, cacheSignature, *processedSurface);
          }
          if (surfaceEntry) {
            surfaceEntry->gpuTextureHandle = textureHandle;
          }
        }
      }
      binding = gpuTextureCacheManager->bindingRecord(textureHandle);
    }
    if (!hasCpuContent && !binding.isValid()) {
      return false;
    }

    const float baseOpacity =
        opacityOverride >= 0.0f ? opacityOverride : layer->opacity();
    drawWithPlacementObserver(layer, globalTransform4x4,
        [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
          const float opacity = baseOpacity * instanceWeight;
          if (binding.isValid()) {
            renderer->drawSpriteTransformed(
                static_cast<float>(localRect.x()),
                static_cast<float>(localRect.y()),
                static_cast<float>(localRect.width()),
                static_cast<float>(localRect.height()), instanceTransform,
                binding.srv, opacity);
          } else if (staticSelected) {
            if (staticBufferLocal && !staticBufferLocal->isEmpty()) {
              renderer->drawSpriteTransformed(
                  static_cast<float>(localRect.x()),
                  static_cast<float>(localRect.y()),
                  static_cast<float>(localRect.width()),
                  static_cast<float>(localRect.height()), instanceTransform,
                  *staticBufferLocal, opacity);
            } else {
              renderer->drawSpriteTransformed(
                  static_cast<float>(localRect.x()),
                  static_cast<float>(localRect.y()),
                  static_cast<float>(localRect.width()),
                  static_cast<float>(localRect.height()), instanceTransform,
                  staticSurfaceLocal, opacity);
            }
          } else if (processedBuffer && *processedBuffer &&
                     !(*processedBuffer)->isEmpty()) {
            renderer->drawSpriteTransformed(
                static_cast<float>(localRect.x()),
                static_cast<float>(localRect.y()),
                static_cast<float>(localRect.width()),
                static_cast<float>(localRect.height()), instanceTransform,
                **processedBuffer, opacity);
          } else {
            renderer->drawSpriteTransformed(
                static_cast<float>(localRect.x()),
                static_cast<float>(localRect.y()),
                static_cast<float>(localRect.width()),
                static_cast<float>(localRect.height()), instanceTransform,
                *processedSurface, opacity);
          }
        });
    return true;
  };

    if (auto* solid2D = dynamic_cast<ArtifactSolid2DLayer*>(layer)) {
    const auto color = solid2D->color();
    if (hasRasterizerEffectsOrMasks(layer)) {
      const QSize surfaceSize(
          std::max(1, static_cast<int>(std::ceil(localRect.width()))),
          std::max(1, static_cast<int>(std::ceil(localRect.height()))));
      QImage surface(surfaceSize, QImage::Format_ARGB32_Premultiplied);
      if (solid2D->fillType() != ArtifactSolidFillType::Solid) {
        surface = makeVersionedSolidGradientImage(
            surfaceSize, solid2D->gradientStartColor(), solid2D->gradientEndColor(),
            static_cast<int>(solid2D->fillType()), solid2D->gradientAngleDegrees(),
            solid2D->gradientReverse(), solid2D->gradientCenterX(), solid2D->gradientCenterY(),
            solid2D->gradientScale(), solid2D->gradientOffset(),
            layerColorPipelineVersion(layer));
      } else {
        surface.fill(toQColor(color));
      }
      applySurfaceAndDraw(surface, localRect, true);
    } else {
      const float baseOpacity =
          (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());
      if (solid2D->fillType() != ArtifactSolidFillType::Solid) {
        drawWithPlacementObserver(
            layer, globalTransform4x4,
            [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
              renderer->drawGradientRectTransformed(
                  static_cast<float>(localRect.x()), static_cast<float>(localRect.y()),
                  static_cast<float>(localRect.width()), static_cast<float>(localRect.height()),
                  instanceTransform, solid2D->gradientStartColor(), solid2D->gradientEndColor(),
                  static_cast<int>(solid2D->fillType()), solid2D->gradientAngleDegrees(),
                  solid2D->gradientReverse(), solid2D->gradientCenterX(), solid2D->gradientCenterY(),
                  solid2D->gradientScale(), solid2D->gradientOffset(),
                  baseOpacity * instanceWeight,
                  layerColorPipelineVersion(layer) >=
                      ArtifactAbstractComposition::CanonicalColorPipelineVersion);
            });
        return;
      }
      drawWithPlacementObserver(
          layer, globalTransform4x4,
          [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
            renderer->drawSolidRectTransformed(
                static_cast<float>(localRect.x()),
                static_cast<float>(localRect.y()),
                static_cast<float>(localRect.width()),
                static_cast<float>(localRect.height()), instanceTransform,
                color, baseOpacity * instanceWeight);
          });
    }
    return;
  }

  if (auto* solidImage = dynamic_cast<ArtifactSolidImageLayer*>(layer)) {
    const auto color = solidImage->color();
    const bool gradientEnabled = solidImage->isGradientEnabled();
    if (hasRasterizerEffectsOrMasks(layer)) {
      QImage surface = gradientEnabled
                           ? makeVersionedSolidGradientImage(
                                 QSize(std::max(1, static_cast<int>(std::ceil(localRect.width()))),
                                       std::max(1, static_cast<int>(std::ceil(localRect.height())))),
                                 solidImage->gradientStartColor(), solidImage->gradientEndColor(),
                                 static_cast<int>(solidImage->fillType()),
                                 solidImage->gradientAngleDegrees(), solidImage->gradientReverse(),
                                 solidImage->gradientCenterX(), solidImage->gradientCenterY(),
                                 solidImage->gradientScale(), solidImage->gradientOffset(),
                                 layerColorPipelineVersion(layer))
                           : QImage(std::max(1, static_cast<int>(std::ceil(localRect.width()))),
                                    std::max(1, static_cast<int>(std::ceil(localRect.height()))),
                                    QImage::Format_ARGB32_Premultiplied);
      if (!gradientEnabled) {
        surface.fill(toQColor(color));
      }
      applySurfaceAndDraw(surface, localRect, true);
    } else if (gradientEnabled) {
      const float baseOpacity =
          (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());
      drawWithPlacementObserver(
          layer, globalTransform4x4,
          [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
            renderer->drawGradientRectTransformed(
                static_cast<float>(localRect.x()), static_cast<float>(localRect.y()),
                static_cast<float>(localRect.width()), static_cast<float>(localRect.height()),
                instanceTransform, solidImage->gradientStartColor(), solidImage->gradientEndColor(),
                static_cast<int>(solidImage->fillType()), solidImage->gradientAngleDegrees(),
                solidImage->gradientReverse(), solidImage->gradientCenterX(), solidImage->gradientCenterY(),
                solidImage->gradientScale(), solidImage->gradientOffset(),
                baseOpacity * instanceWeight,
                layerColorPipelineVersion(layer) >=
                    ArtifactAbstractComposition::CanonicalColorPipelineVersion);
          });
    } else {
      const float baseOpacity =
          (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());
      drawWithPlacementObserver(
          layer, globalTransform4x4,
          [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
            renderer->drawSolidRectTransformed(
                static_cast<float>(localRect.x()),
                static_cast<float>(localRect.y()),
                static_cast<float>(localRect.width()),
                static_cast<float>(localRect.height()), instanceTransform,
                color, baseOpacity * instanceWeight);
          });
    }
    return;
  }

  if (auto* imageLayer = dynamic_cast<ArtifactImageLayer*>(layer)) {
    const bool hasRasterizerWork = hasRasterizerEffectsOrMasks(layer);
    if (imageLayer->hasDepthMap() && !hasRasterizerWork &&
        !layer->hasEnabledExternalMatteReference()) {
      // The generic image branch below draws a flat composition surface. A
      // depth-enabled image must reach its mesh draw path in final rendering.
      // Match normal 3D layers' opacity, while retaining transition fades.
      const float drawOpacity = opacityOverride >= 0.0f &&
              opacityOverride < 1.0f
          ? opacityOverride
          : layer->opacity();
      imageLayer->draw(renderer, drawOpacity);
      return;
    }
    imageLayer->refreshSequenceFrameForCurrentTime();
    imageLayer->refreshAnimatedSourceCrop();
    if (!hasRasterizerWork &&
        !layer->hasEnabledExternalMatteReference() &&
        !imageLayer->sourceCropEnabled() &&
        imageLayer->hasCurrentFrameBuffer()) {
      const ArtifactCore::ImageF32x4_RGBA& buffer = imageLayer->currentFrameBuffer();
      const float baseOpacity = (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());
      GPUTextureBindingRecord cachedBinding;
      // Static file-backed images share the asset texture. Sequence frames
      // bypass that path but are cached per resolved source frame so playback
      // does not re-upload every frame (the manager evicts by budget/LRU).
      const bool sequenceShareable =
          gpuTextureCacheManager && imageLayer->isImageSequence() &&
          imageLayer->sequenceCachedFrameIndex() >= 0;
      if (gpuTextureCacheManager && imageLayer->canShareSourceGpuTexture() &&
          imageLayer->sourceVersion() > 0) {
        const auto sourceAssetId = imageLayer->sourceAssetId();
        const QString ownerId = sourceAssetId.isNull()
            ? layer->id().toString()
            : QStringLiteral("asset:%1").arg(
                  sourceAssetId.toString(QUuid::WithoutBraces));
        const QString cacheKey =
            QStringLiteral("image-f32:v%1|cs=%2|tf=%3")
                .arg(imageLayer->sourceVersion())
                .arg(imageLayer->inputColorSpace())
                .arg(imageLayer->inputTransferFunction());
        const auto handle =
            gpuTextureCacheManager->acquireOrCreate(ownerId, cacheKey, buffer);
        cachedBinding = gpuTextureCacheManager->bindingRecord(handle);
      } else if (sequenceShareable) {
        const QString ownerId = layer->id().toString();
        const QString cacheKey =
            QStringLiteral("seq-f32:f%1|content=%2|cs=%3|tf=%4")
                .arg(imageLayer->sequenceCachedFrameIndex())
                .arg(imageLayer->sequenceCachedFrameContentKey())
                .arg(imageLayer->inputColorSpace())
                .arg(imageLayer->inputTransferFunction());
        const auto handle =
            gpuTextureCacheManager->acquireOrCreate(ownerId, cacheKey, buffer);
        cachedBinding = gpuTextureCacheManager->bindingRecord(handle);
      }
      const bool hasStableSourceIdentity =
          !imageLayer->hasTemporarySourceOverride();
      Diligent::ITextureView* sourceTexture = cachedBinding.isValid()
          ? nullptr
          : renderer->textureForImage(
                buffer,
                hasStableSourceIdentity ? imageLayer->sourceAssetId() : QUuid{},
                hasStableSourceIdentity ? imageLayer->sourceVersion() : 0,
                hasStableSourceIdentity && imageLayer->isImageSequence()
                    ? imageLayer->sequenceCachedFrameContentKey() : 0);
      drawWithPlacementObserver(layer, globalTransform4x4,
        [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
          if (cachedBinding.isValid()) {
            renderer->drawSpriteTransformed(
                static_cast<float>(localRect.x()),
                static_cast<float>(localRect.y()),
                static_cast<float>(localRect.width()),
                static_cast<float>(localRect.height()), instanceTransform,
                cachedBinding.srv, baseOpacity * instanceWeight);
          } else if (sourceTexture) {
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
      return;
    }

    if (hasRasterizerWork && imageLayer->hasCurrentFrameBuffer()) {
      QSize sourceSize;
      if (imageLayer->isImageSequence()) {
        if (imageLayer->sequenceCachedFrameIndex() >= 0) {
          const auto dimensions = imageLayer->sourceSize();
          sourceSize = QSize(dimensions.width, dimensions.height);
        }
      } else {
        const auto& sourceBuffer = imageLayer->currentFrameBuffer();
        if (!sourceBuffer.isEmpty()) {
          sourceSize = QSize(sourceBuffer.width(), sourceBuffer.height());
        }
      }
      if (!imageLayer->hasDepthMap() && tryDrawCachedRasterizedSurface(
              sourceSize, true,
              layer->hasEnabledExternalMatteReference())) {
        return;
      }
      const QImage img = downsampleForLOD(imageLayer->toQImage(), lod);
      if (!img.isNull()) {
        applySurfaceAndDraw(
            img, localRect, true, nullptr, true,
            imageLayer->hasDepthMap() ? imageLayer : nullptr);
      }
      return;
    }

    const QImage img = downsampleForLOD(imageLayer->toQImage(), lod);
    if (!img.isNull()) {
      applySurfaceAndDraw(
          img, localRect, hasRasterizerWork, nullptr, true,
          imageLayer->hasDepthMap() ? imageLayer : nullptr);
      return;
    }
  }

  if (auto* shapeLayer = dynamic_cast<ArtifactShapeLayer*>(layer)) {
    const bool hasRasterizerWork = hasRasterizerEffectsOrMasks(layer);
    if (hasRasterizerWork) {
      QSize sourceSize;
      if (shapeLayer->shapeContentCount() == 0) {
        sourceSize = QSize(shapeLayer->shapeWidth(),
                           shapeLayer->shapeHeight());
      } else {
        const QRectF contentBounds = shapeLayer->localBounds();
        if (contentBounds.isValid() && !contentBounds.isNull() &&
            contentBounds.width() > 0.0 && contentBounds.height() > 0.0) {
          int width = std::clamp(
              static_cast<int>(std::ceil(contentBounds.width())), 1, 16384);
          int height = std::clamp(
              static_cast<int>(std::ceil(contentBounds.height())), 1, 16384);
          constexpr std::uint64_t maxShapeCachePixels =
              64ull * 1024ull * 1024ull;
          const auto pixelCount = static_cast<std::uint64_t>(width) *
                                  static_cast<std::uint64_t>(height);
          if (pixelCount > maxShapeCachePixels) {
            const double scale = std::sqrt(
                static_cast<double>(maxShapeCachePixels) /
                static_cast<double>(pixelCount));
            width = std::max(
                1, static_cast<int>(std::floor(width * scale)));
            height = std::max(
                1, static_cast<int>(std::floor(height * scale)));
          }
          sourceSize = QSize(width, height);
        }
      }
      if (sourceSize.width() > 0 && sourceSize.height() > 0) {
        if (tryDrawCachedRasterizedSurface(
                sourceSize, true,
                layer->hasEnabledExternalMatteReference())) {
          return;
        }
        const QImage shapeImage = downsampleForLOD(
            shapeLayer->toQImage(), lod);
        if (!shapeImage.isNull()) {
          applySurfaceAndDraw(shapeImage, localRect, true, nullptr, true);
          return;
        }
      } else {
        const QImage shapeImage = downsampleForLOD(
            shapeLayer->toQImage(), lod);
        if (!shapeImage.isNull()) {
          applySurfaceAndDraw(shapeImage, localRect, true, nullptr, true);
          return;
        }
      }
    } else {
      if (outLayerDrawHandlesOverlay) *outLayerDrawHandlesOverlay = true;
      shapeLayer->draw(renderer);
      return;
    }
  }

  if (auto* svgLayer = dynamic_cast<ArtifactSvgLayer*>(layer)) {
    if (svgLayer->isLoaded()) {
      const bool hasRasterizerWork = hasRasterizerEffectsOrMasks(layer);
      if (!hasRasterizerWork &&
          svgLayer->hasCurrentFrameBuffer()) {
        const ArtifactCore::ImageF32x4_RGBA& buffer =
            svgLayer->currentFrameBuffer();
        const float baseOpacity =
            (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());
        GPUTextureBindingRecord cachedBinding;
        if (gpuTextureCacheManager && svgLayer->sourceVersion() > 0) {
          const QString ownerId = layer->id().toString();
          const QString cacheKey =
              QStringLiteral("svg-f32:v%1").arg(svgLayer->sourceVersion());
          const auto handle =
              gpuTextureCacheManager->acquireOrCreate(ownerId, cacheKey, buffer);
          cachedBinding = gpuTextureCacheManager->bindingRecord(handle);
        }
        Diligent::ITextureView* sourceTexture = cachedBinding.isValid()
            ? nullptr
            : renderer->textureForImage(buffer);
        drawWithPlacementObserver(layer, globalTransform4x4,
          [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
            if (cachedBinding.isValid()) {
              renderer->drawSpriteTransformed(
                  static_cast<float>(localRect.x()),
                  static_cast<float>(localRect.y()),
                  static_cast<float>(localRect.width()),
                  static_cast<float>(localRect.height()), instanceTransform,
                  cachedBinding.srv, baseOpacity * instanceWeight);
            } else if (sourceTexture) {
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
      } else {
        if (hasRasterizerWork) {
          const auto dimensions = svgLayer->sourceSize();
          const QSize sourceSize(dimensions.width, dimensions.height);
          if (sourceSize.width() > 0 && sourceSize.height() > 0) {
            if (tryDrawCachedRasterizedSurface(
                    sourceSize, false,
                    layer->hasEnabledExternalMatteReference())) {
              return;
            }
            const QImage svgImage = svgLayer->toQImage();
            if (!svgImage.isNull()) {
              applySurfaceAndDraw(svgImage, localRect, true, nullptr, true);
              return;
            }
            if (outLayerDrawHandlesOverlay) *outLayerDrawHandlesOverlay = true;
            svgLayer->draw(renderer);
            return;
          }
        }
        const QImage svgImage = svgLayer->toQImage();
        if (!svgImage.isNull()) {
          applySurfaceAndDraw(svgImage, localRect, hasRasterizerWork,
                              nullptr, true);
        } else {
          if (outLayerDrawHandlesOverlay) *outLayerDrawHandlesOverlay = true;
          svgLayer->draw(renderer);
        }
      }
      return;
    }
  }

  if (auto* videoLayer = dynamic_cast<ArtifactVideoLayer*>(layer)) {
    const bool hasRasterizer = hasRasterizerEffectsOrMasks(layer);
    const bool hasBuffer = videoLayer->hasCurrentFrameBuffer();
    const bool loaded = videoLayer->isLoaded();
    const bool active =
        layer->isActiveAt(FramePosition(static_cast<int>(layer->currentFrame())));
    const FramePosition ip = layer->inPoint();
    const FramePosition op = layer->outPoint();
    const int64_t targetFrame =
        cacheFrameNumber >= 0 ? cacheFrameNumber : layer->currentFrame();
    const double mappedSourceFrame =
        videoLayer->isTimeRemapEnabled()
            ? videoLayer->getSourceFrameAtCompFrame(targetFrame)
            : static_cast<double>(targetFrame);
    const bool requiresBlendedSourceFrame =
        videoLayer->isTimeRemapEnabled() &&
        videoLayer->timeRemapFrameBlendMode() != ArtifactCore::FrameBlendMode::None &&
        std::abs(mappedSourceFrame - std::round(mappedSourceFrame)) >= 0.001;
    void* sharedD3D12Device = (!hasRasterizer && !offlineRender &&
                               !requiresBlendedSourceFrame && gpuTextureCacheManager)
        ? gpuTextureCacheManager->nativeD3D12Device() : nullptr;
    const bool useDirectD3D12Video = sharedD3D12Device &&
        videoLayer->streamInfo().codecName.compare(
            QStringLiteral("h264"), Qt::CaseInsensitive) == 0;
    if (!hasRasterizer && !offlineRender && !requiresBlendedSourceFrame &&
        !useDirectD3D12Video) {
      const ArtifactCore::ImageF32x4_RGBA buffer =
          videoLayer->cachedFrameImageBuffer(targetFrame);
      if (!buffer.isEmpty()) {
        const float baseOpacity =
            (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());
        if (videoDebugOut) {
          *videoDebugOut = QStringLiteral(
                               "[Video] branch=buffer loaded=%1 hasBuffer=%2 "
                               "rasterizer=%3 active=%4 range=[%5,%6] curFrame=%7")
                               .arg(loaded)
                               .arg(hasBuffer)
                               .arg(hasRasterizer)
                               .arg(active)
                               .arg(ip.framePosition())
                               .arg(op.framePosition())
                               .arg(layer->currentFrame());
        }
        drawWithPlacementObserver(layer, globalTransform4x4,
          [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
            renderer->drawSpriteTransformed(static_cast<float>(localRect.x()),
                                 static_cast<float>(localRect.y()),
                                 static_cast<float>(localRect.width()),
                                 static_cast<float>(localRect.height()),
                                 instanceTransform,
                                 buffer,
                                 baseOpacity * instanceWeight);
        });
        return;
      }
    }

    ArtifactCore::ImageF32x4_RGBA frameBuffer;
    bool usedSyncFallback = false;
    bool usedBufferFallback = false;
    QString reason;
    if (useDirectD3D12Video) {
      const ArtifactCore::GpuVideoFrame gpuFrame =
          videoLayer->decodeFrameToGpuFrame(targetFrame, sharedD3D12Device);
      if (gpuFrame.isValid()) {
        QString gpuOwnerId = layer->id().toString();
        QString remapSuffix;
        if (videoLayer->hasSourceTimeMapping()) {
          const double mappedSource = videoLayer->getSourceFrameAtCompFrame(targetFrame);
          remapSuffix = QStringLiteral(":r%1:b%2:s%3:%4")
              .arg(mappedSource, 0, 'f', 3)
              .arg(static_cast<int>(videoLayer->timeRemapFrameBlendMode()))
              .arg(videoLayer->isStopMotionSamplingEnabled() ? 1 : 0)
              .arg(videoLayer->stopMotionSamplingFrameRate(), 0, 'f', 3);
        }
        QString gpuCacheSignature = QStringLiteral("video-gpu:%1%2").arg(targetFrame).arg(remapSuffix);
        const QUuid sourceAssetId = videoLayer->sourceAssetId();
        if (!sourceAssetId.isNull()) {
          const auto sourceVersion = ArtifactCore::AssetManager::instance().sourceVersion(sourceAssetId);
          gpuOwnerId = QStringLiteral("asset:%1").arg(
              sourceAssetId.toString(QUuid::WithoutBraces));
          gpuCacheSignature = QStringLiteral("video-gpu:v%1:f%2%3")
                                  .arg(sourceVersion)
                                  .arg(targetFrame)
                                  .arg(remapSuffix);
        }
        const auto handle = gpuTextureCacheManager->acquireOrCreate(
            gpuOwnerId, gpuCacheSignature, gpuFrame);
        const auto binding = gpuTextureCacheManager->bindingRecord(handle);
        if (binding.isValid()) {
          const float baseOpacity =
              (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());
          if (videoDebugOut) {
            const QSize source = QSize(std::max(0, layer->sourceSize().width),
                                       std::max(0, layer->sourceSize().height));
            *videoDebugOut = QString("[Video] branch=gpu-frame loaded=%1 "
                                     "size=%2x%3 hasBuffer=%4 rasterizer=%5 "
                                     "active=%6 range=[%7,%8] curFrame=%9")
                                 .arg(loaded)
                                 .arg(source.width())
                                 .arg(source.height())
                                 .arg(hasBuffer)
                                 .arg(hasRasterizer)
                                 .arg(active)
                                 .arg(ip.framePosition())
                                 .arg(op.framePosition())
                                 .arg(layer->currentFrame());
          }
          drawWithPlacementObserver(layer, globalTransform4x4,
            [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
              renderer->drawSpriteTransformed(static_cast<float>(localRect.x()),
                                   static_cast<float>(localRect.y()),
                                   static_cast<float>(localRect.width()),
                                   static_cast<float>(localRect.height()),
                                   instanceTransform,
                                   binding.srv,
                                   baseOpacity * instanceWeight);
          });
          return;
        }
      }
    }
    // AE parity: Draft preview forces FrameMix (see TimeRemapEffect::
    // effectiveBlendModeForQuality). lod!=High means preview downsample/zoom-out.
    const bool isDraftOrPreview = !offlineRender && (lod != DetailLevel::High);
    if (loaded) {
      frameBuffer = offlineRender || requiresBlendedSourceFrame
          ? videoLayer->decodeFrameToImageBuffer(static_cast<double>(targetFrame), isDraftOrPreview)
          : videoLayer->cachedFrameImageBuffer(targetFrame);
      usedBufferFallback = !frameBuffer.isEmpty();
    } else {
      reason = QStringLiteral("notLoaded");
    }
    if (frameBuffer.isEmpty() && loaded) {
      frameBuffer = videoLayer->decodeFrameToImageBuffer(static_cast<double>(targetFrame), isDraftOrPreview);
      usedSyncFallback = !frameBuffer.isEmpty();
    }
    if (!frameBuffer.isEmpty()) {
      frameBuffer = downsampleForLOD(frameBuffer, lod);
    }
    if (videoDebugOut) {
      if (reason.isEmpty()) {
        if (!loaded) {
          reason = QStringLiteral("notLoaded");
        } else if (usedSyncFallback) {
          reason = QStringLiteral("syncDecode");
        } else if (usedBufferFallback) {
          reason = QStringLiteral("bufferFallback");
        } else if (frameBuffer.isEmpty()) {
          reason = hasBuffer ? QStringLiteral("decodeNull")
                             : QStringLiteral("noBuffer");
        } else {
          reason = QStringLiteral("ok");
        }
      }
      const QSize source = QSize(std::max(0, layer->sourceSize().width), std::max(0, layer->sourceSize().height));
      *videoDebugOut = QString("[Video] branch=preview loaded=%1 size=%2x%3 "
                               "hasBuffer=%4 rasterizer=%5 active=%6 "
                               "syncFallback=%7 bufferFallback=%8 reason=%9 "
                               "range=[%10,%11] curFrame=%12")
        .arg(loaded)
        .arg(source.width())
        .arg(source.height())
        .arg(hasBuffer)
        .arg(hasRasterizer)
        .arg(active)
        .arg(usedSyncFallback)
        .arg(usedBufferFallback)
        .arg(reason)
        .arg(ip.framePosition())
        .arg(op.framePosition())
        .arg(layer->currentFrame());
    }
    if (!frameBuffer.isEmpty()) {
      if (hasRasterizer) {
        applyRasterizerEffectsAndMasksToSurface(layer, frameBuffer, lod);
      }
      const float baseOpacity =
          (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());
      drawWithPlacementObserver(layer, globalTransform4x4,
        [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
          renderer->drawSpriteTransformed(static_cast<float>(localRect.x()),
                               static_cast<float>(localRect.y()),
                               static_cast<float>(localRect.width()),
                               static_cast<float>(localRect.height()),
                               instanceTransform,
                               frameBuffer,
                               baseOpacity * instanceWeight);
      });
      return;
    }
  }

  if (auto* textLayer = dynamic_cast<ArtifactTextLayer*>(layer)) {
    const bool hasRasterizerWork = hasRasterizerEffectsOrMasks(layer);
    if (!hasRasterizerWork) {
      if (outLayerDrawHandlesOverlay) *outLayerDrawHandlesOverlay = true;
      textLayer->draw(renderer);
      return;
    }

    const bool cacheStaticText = textLayer->animatorCount() == 0 &&
        !textLayer->hasSourceTextKeyframes() &&
        !textLayer->hasAnimatedTextProperties() &&
        (!sceneLights || sceneLights->empty());
    if (cacheStaticText) {
      const auto dimensions = textLayer->sourceSize();
      const QSize sourceSize(dimensions.width, dimensions.height);
      if (tryDrawCachedRasterizedSurface(
              sourceSize, true,
              layer->hasEnabledExternalMatteReference())) {
        return;
      }
    }

    if (textLayer->hasCurrentFrameBuffer()) {
      ArtifactCore::ImageF32x4_RGBA buffer =
          textLayer->currentFrameBuffer().DeepCopy();
      applyRasterizerEffectsAndMasksToSurface(layer, buffer, lod);
      const ArtifactCore::ImageF32x4_RGBA* drawBuffer = &buffer;

      const auto dimensions = textLayer->sourceSize();
      QSize inputSurfaceSize(dimensions.width, dimensions.height);
      if (lod != DetailLevel::High && !inputSurfaceSize.isEmpty()) {
        const float scale = lodScale(lod);
        inputSurfaceSize.setWidth(std::max(
            1, static_cast<int>(std::round(inputSurfaceSize.width() * scale))));
        inputSurfaceSize.setHeight(std::max(
            1, static_cast<int>(std::round(inputSurfaceSize.height() * scale))));
      }
      const bool hasResolvedMattes = cacheStaticText && matteSourceImages &&
          layer->hasEnabledExternalMatteReference();
      const bool canStoreTextCache = cacheStaticText && !hasResolvedMattes &&
          surfaceCache && !inputSurfaceSize.isEmpty() && !buffer.isEmpty();
      if (canStoreTextCache) {
        const QString ownerId = layer->id().toString();
        const QString cacheSignature = buildLayerSurfaceCacheKey(
            layer, inputSurfaceSize, cacheFrameNumber);
        auto processedBuffer =
            ArtifactCore::makeShared<ArtifactCore::ImageF32x4_RGBA>(
                std::move(buffer));
        LayerSurfaceCacheEntry cacheEntry;
        cacheEntry.ownerId = ownerId;
        cacheEntry.cacheSignature = cacheSignature;
        cacheEntry.processedBuffer = processedBuffer;
        cacheEntry.frameNumber = cacheFrameNumber;
        (*surfaceCache)[ownerId] = cacheEntry;

        if (layerUsesStaticLayerGpuCacheForCompositionView(layer)) {
          StaticLayerGpuCacheEntry staticEntry;
          staticEntry.ownerId = ownerId;
          staticEntry.cacheSignature = cacheSignature;
          staticEntry.processedBuffer = processedBuffer;
          staticEntry.lastFrameNumber = cacheFrameNumber;
          staticEntry.byteSize = processedBuffer->totalPixels() * 4u *
                                 sizeof(float);
          {
            QMutexLocker staticCacheLock(&staticLayerGpuCacheMutex());
            auto& staticCache = staticLayerGpuCache();
            const auto existing = staticCache.find(ownerId);
            if (existing != staticCache.end()) {
              auto& totalBytes = staticLayerGpuCacheCounters().totalByteSize;
              totalBytes = totalBytes > existing->byteSize
                  ? totalBytes - existing->byteSize
                  : 0;
            }
            staticLayerGpuCacheCounters().totalByteSize +=
                staticEntry.byteSize;
            ++staticLayerGpuCacheCounters().missCount;
            staticCache[ownerId] = staticEntry;
          }
          trimStaticLayerGpuCache();
        }
        drawBuffer = processedBuffer.get();
      }
      const float baseOpacity =
          (opacityOverride >= 0.0f ? opacityOverride : layer->opacity());
      drawWithPlacementObserver(layer, globalTransform4x4,
        [&](const QMatrix4x4& instanceTransform, float instanceWeight) {
          renderer->drawSpriteTransformed(static_cast<float>(localRect.x()),
                               static_cast<float>(localRect.y()),
                               static_cast<float>(localRect.width()),
                               static_cast<float>(localRect.height()),
                               instanceTransform,
                               *drawBuffer,
                               baseOpacity * instanceWeight);
        });
      return;
    }
    const QImage textImage = textLayer->toQImage();
    if (!textImage.isNull()) {
      applySurfaceAndDraw(textImage, localRect, true);
    }
    return;
  }

  if (auto* parametricLayer = dynamic_cast<ArtifactParametricCompositionLayer*>(layer)) {
    if (auto childComp = parametricLayer->sourceComposition()) {
      const QSize childSize = childComp->settings().compositionSize();
      const int64_t parentFrame =
          (cacheFrameNumber != std::numeric_limits<int64_t>::min())
              ? cacheFrameNumber : layer->currentFrame();
      const int64_t childFrame = static_cast<int64_t>(std::llround(
          layer->getSourceFrameAtCompFrame(parentFrame)));
      const bool scopeStarted = parametricLayer->beginInputBindingScope();
      const QImage childImage = childComp->getThumbnailAtFrame(
          childFrame, childSize.width(), childSize.height());
      if (scopeStarted) {
        parametricLayer->endInputBindingScope();
      }
      if (!childImage.isNull()) {
        applySurfaceAndDraw(childImage, localRect,
                            hasRasterizerEffectsOrMasks(layer));
      }
    }
    return;
  }

  if (auto* compLayer = dynamic_cast<ArtifactCompositionLayer*>(layer)) {
    if (auto childComp = compLayer->sourceComposition()) {
      const QSize childSize = childComp->settings().compositionSize();
      // Map the parent timeline frame into the child composition's local time.
      // When time remap is enabled on the precomp layer this applies the remap
      // curve; otherwise it falls back to the layer's startTime/inPoint offset
      // so the child is sampled at the right moment rather than always frame 0.
      const int64_t parentFrame =
          (cacheFrameNumber != std::numeric_limits<int64_t>::min())
              ? cacheFrameNumber
              : layer->currentFrame();
      const double mappedFrameD =
          compLayer->getSourceFrameAtCompFrame(parentFrame);
      const int64_t childFrame = static_cast<int64_t>(std::llround(mappedFrameD));
      const QString precompId = layer->id().toString();
      QImage childImage;
      if (offlineRender) {
        // Offline/queue rendering has a device, so draw the child composition
        // for real at the mapped frame (transforms, timeline and keyframes).
        childImage = renderPrecompCompositionGPU(
            renderer, precompId, childComp.get(), childFrame, childSize);
      }
      if (childImage.isNull()) {
        // Without a nested target (interactive thumbnail path) keep the
        // previous approximation, but say so once per layer.
        static QMutex precompThumbnailDiagnosticMutex;
        static QSet<QString> reportedPrecompThumbnails;
        bool reportPrecompThumbnail = false;
        {
          QMutexLocker lock(&precompThumbnailDiagnosticMutex);
          if (!reportedPrecompThumbnails.contains(precompId)) {
            if (reportedPrecompThumbnails.size() >= 512) {
              reportedPrecompThumbnails.clear();
            }
            reportedPrecompThumbnails.insert(precompId);
            reportPrecompThumbnail = true;
          }
        }
        if (reportPrecompThumbnail) {
          qWarning() << "[CompositionView][PrecompDiagnostics] child composition"
                     << "sampled through QImage thumbnail; layerId=" << precompId;
        }
        childImage = childComp->getThumbnailAtFrame(
            childFrame, childSize.width(), childSize.height());
      }

      if (!childImage.isNull()) {
        applySurfaceAndDraw(childImage, localRect, hasRasterizerEffectsOrMasks(layer));
      }
    }
    return;
  }

  if (auto* mpmSandLayer = dynamic_cast<ArtifactMpmSand2DLayer*>(layer)) {
    const int64_t targetFrame =
        (cacheFrameNumber != std::numeric_limits<int64_t>::min())
            ? cacheFrameNumber
            : layer->currentFrame();
    mpmSandLayer->goToFrame(targetFrame);
    const bool hasRasterizer = hasRasterizerEffectsOrMasks(layer);
    if (!hasRasterizer) {
      mpmSandLayer->draw(
          renderer, opacityOverride >= 0.0f ? opacityOverride
                                            : layer->opacity());
      return;
    }

    const QRectF renderBounds = mpmSandLayer->particleRenderBounds();
    if (!renderBounds.isValid() || renderBounds.isEmpty()) return;
    constexpr double kMaximumMpmSurfaceDimension = 4096.0;
    constexpr double kMaximumMpmSurfacePixels = 4.0 * 1024.0 * 1024.0;
    const double layerWidth = localRect.width();
    const double layerHeight = localRect.height();
    if (!std::isfinite(layerWidth) || !std::isfinite(layerHeight) ||
        layerWidth <= 0.0 || layerHeight <= 0.0) {
      return;
    }
    const double lodOutputScale = static_cast<double>(lodScale(lod));
    const double pixelScale = lodOutputScale * std::min(
        {kMaximumMpmSurfaceDimension / layerWidth,
         kMaximumMpmSurfaceDimension / layerHeight,
         std::sqrt(kMaximumMpmSurfacePixels / layerWidth / layerHeight)});
    if (!std::isfinite(pixelScale) || pixelScale <= 0.0) return;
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
      applySurfaceAndDraw(surface, surfaceBounds, false, nullptr, true);
    }
    return;
  }

  if (auto* particleLayer = dynamic_cast<ArtifactParticleLayer*>(layer)) {
    const int64_t targetFrame =
        (cacheFrameNumber != std::numeric_limits<int64_t>::min())
            ? cacheFrameNumber
            : layer->currentFrame();
    const bool hasRasterizer = hasRasterizerEffectsOrMasks(layer);
    const QSize surfaceSize(
        std::max(1, static_cast<int>(std::ceil(localRect.width()))),
        std::max(1, static_cast<int>(std::ceil(localRect.height()))));
    if (renderer && renderer->isInitialized()) {
      particleLayer->goToFrame(targetFrame);
      if (!hasRasterizer) {
        if (outLayerDrawHandlesOverlay) *outLayerDrawHandlesOverlay = true;
        particleLayer->draw(renderer);
        return;
      }
      // Rasterizer effects or masks: rasterize the particle surface on the
      // GPU into a layer-local image, then run the unchanged CPU effect/mask
      // pipeline below. Falls through to the CPU raster on GPU failure.
      const QTransform surfaceMap =
          QTransform::fromTranslate(-localRect.x(), -localRect.y());
      QImage gpuSurface = renderParticleSurfaceGPU(
          renderer, particleLayer, targetFrame, surfaceSize, surfaceMap);
      if (!gpuSurface.isNull() && gpuSurface.size() == surfaceSize) {
        particleLayer->setCachedSurface(gpuSurface, targetFrame);
        gpuSurface = downsampleForLOD(gpuSurface, lod);
        if (!gpuSurface.isNull() &&
            gpuSurface.format() != QImage::Format_ARGB32_Premultiplied) {
          gpuSurface =
              gpuSurface.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        }
        if (!gpuSurface.isNull()) {
          applySurfaceAndDraw(gpuSurface, localRect, true, nullptr, true);
          return;
        }
      }
    }

    particleLayer->goToFrame(targetFrame);
    QImage particleSurface;
    const bool cacheHit =
        particleLayer->getCachedFrame(targetFrame, particleSurface) &&
        particleSurface.size() == surfaceSize;
    if (!cacheHit) {
      float fps = 30.0f;
      if (auto* comp =
              static_cast<ArtifactAbstractComposition*>(layer->composition())) {
        fps = comp->frameRate().framerate();
      }
      particleSurface = particleLayer->renderFrame(
          surfaceSize.width(), surfaceSize.height(),
          static_cast<float>(targetFrame) / std::max(0.001f, fps));
    }
    particleSurface = downsampleForLOD(particleSurface, lod);
    if (!particleSurface.isNull() &&
        particleSurface.format() != QImage::Format_ARGB32_Premultiplied) {
      particleSurface =
          particleSurface.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    if (!particleSurface.isNull()) {
      applySurfaceAndDraw(particleSurface, localRect, true, nullptr, true);
      return;
    }
  }

  if (auto* formParticleLayer = dynamic_cast<ArtifactFormParticleLayer*>(layer)) {
    if (renderer && renderer->isInitialized()) {
      if (outLayerDrawHandlesOverlay) *outLayerDrawHandlesOverlay = true;
      formParticleLayer->draw(renderer);
    }
    return;
  }

  if (layer->isAdjustmentLayer()) {
    // 調整レイヤー: 背面の画像をキャプチャしてエフェクトを適用する
    // GPUパスの場合は既に controller 側で background がコピーされている前提。
    // readbackToImage は現在の描画ターゲット（RTV）の内容を QImage として取得する。
    static QMutex adjustmentReadbackDiagnosticMutex;
    static QSet<QString> reportedAdjustmentReadbacks;
    const QString adjustmentId = layer->id().toString();
    bool reportAdjustmentReadback = false;
    {
      QMutexLocker lock(&adjustmentReadbackDiagnosticMutex);
      if (!reportedAdjustmentReadbacks.contains(adjustmentId)) {
        if (reportedAdjustmentReadbacks.size() >= 512) {
          reportedAdjustmentReadbacks.clear();
        }
        reportedAdjustmentReadbacks.insert(adjustmentId);
        reportAdjustmentReadback = true;
      }
    }
    if (reportAdjustmentReadback) {
      qWarning() << "[CompositionView][AdjustmentDiagnostics] GPU target readback"
                 << "via QImage; layerId=" << adjustmentId;
    }
    QImage background = renderer->readbackToImage();
    if (!background.isNull()) {
      applySurfaceAndDraw(background, localRect, true);
    }
    return;
  }

  if (outLayerDrawHandlesOverlay) *outLayerDrawHandlesOverlay = true;
  layer->draw(renderer);
}

void drawLayerForCompositionView(
    ArtifactAbstractLayer* layer, ArtifactIRenderer* renderer,
    float opacityOverride, QString* videoDebugOut,
    QHash<QString, LayerSurfaceCacheEntry>* surfaceCache,
    GPUTextureCacheManager* gpuTextureCacheManager,
    int64_t cacheFrameNumber, bool offlineRender, DetailLevel lod,
    const std::vector<ArtifactCore::Light>* sceneLights,
    const QHash<ArtifactCore::Id, QImage>* matteSourceImages) {
  if (!layer || !renderer ||
      (offlineRender && !layer->shouldIncludeInFinalRender())) {
    return;
  }
  const QRectF localRect = layer->localBounds();
  if (!localRect.isValid() || localRect.width() <= 0.0 ||
      localRect.height() <= 0.0) {
    return;
  }

  bool overlayHandledByLayerDraw = false;
  drawLayerForCompositionViewImpl(
      layer, renderer, opacityOverride, videoDebugOut, surfaceCache,
      gpuTextureCacheManager, cacheFrameNumber, offlineRender, lod,
      sceneLights, matteSourceImages, &overlayHandledByLayerDraw);

  if (overlayHandledByLayerDraw || !layer->hasFluidSmokeComponent()) return;
  const QMatrix4x4 baseTransform = layer->getGlobalTransform4x4();
  const float baseOpacity = opacityOverride >= 0.0f
      ? opacityOverride
      : layer->opacity();
  drawWithClonerEffect(
      layer, baseTransform,
      [layer, renderer, sourceSize = localRect.size(), baseOpacity](
          const QMatrix4x4& instanceTransform, const float instanceWeight) {
        layer->drawFluidSmokeOverlay(
            renderer, instanceTransform, sourceSize,
            baseOpacity * instanceWeight);
      });
}

} // namespace Artifact
