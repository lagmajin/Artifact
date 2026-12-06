module;
#include <algorithm>
#include <cmath>

#include <QImage>
#include <QRgb>
#include <QSize>

module Artifact.Render.CompositionViewColorSurface;

import Artifact.Composition.Abstract;
import Color.Float;
import Color.TransferFunction;
import Graphics.SurfaceColorContract;

namespace Artifact {

ArtifactCore::SurfaceColorDescriptor qImageCvMatSurfaceDescriptor(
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

QImage normalizeQImageForCvEffectBoundary(const QImage& image)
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

QImage makeVersionedSolidGradientImage(
    const QSize& size, const ArtifactCore::FloatColor& startColor,
    const ArtifactCore::FloatColor& endColor, int fillType, float angleDegrees,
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

} // namespace Artifact
