module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.SurfaceFX;
import ShadowHighlightEffect;
import ColorWheelsEffect;
import CurvesEffect;
import BrightnessEffect;
import HueAndSaturation;
import ExposureEffect;
import GrayscaleEffect;
import Artifact.Effect.WhiteBalance;
import PhotoFilterEffect;
import GradientRampEffect;
import FillEffect;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createColorBase(const QString& effectId) {
  if (effectId == QStringLiteral("surfacefx")) {
   return std::make_unique<SurfaceFXEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.shadowhighlight")) {
   return std::make_unique<ShadowHighlightEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.colorwheels")) {
   return std::make_unique<ColorWheelsEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.curves")) {
   return std::make_unique<CurvesEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.brightness")) {
   auto effect = std::make_unique<BrightnessEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Brightness / Contrast"));
   return effect;
  }
  if (effectId == QStringLiteral("effect.colorcorrection.hsl")) {
   auto effect = std::make_unique<HueAndSaturation>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Hue / Saturation"));
   return effect;
  }
  if (effectId == QStringLiteral("effect.colorcorrection.exposure")) {
   auto effect = std::make_unique<ExposureEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Exposure"));
   return effect;
  }
  if (effectId == QStringLiteral("effect.colorcorrection.grayscale")) {
   auto effect = std::make_unique<GrayscaleEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Grayscale"));
   return effect;
  }
  if (effectId == QStringLiteral("brightness")) {
   auto effect = std::make_unique<BrightnessEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Brightness / Contrast"));
   return effect;
  }
  if (effectId == QStringLiteral("hue_saturation")) {
   auto effect = std::make_unique<HueAndSaturation>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Hue / Saturation"));
   return effect;
  }
  if (effectId == QStringLiteral("exposure")) {
   auto effect = std::make_unique<ExposureEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Exposure"));
   return effect;
  }
  if (effectId == QStringLiteral("effect.colorcorrection.tint")) {
   auto effect = std::make_unique<WhiteBalanceEffect>();
   effect->setDisplayName(UniString("Tint"));
   effect->setEffectID(UniString::fromQString(effectId));
   return effect;
  }
  if (effectId == QStringLiteral("effect.colorcorrection.photofilter")) {
   return std::make_unique<PhotoFilterEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.gradientramp")) {
   return std::make_unique<GradientRampEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.fill")) {
   return std::make_unique<FillEffect>();
  }
  if (effectId == QStringLiteral("effect.layerstyle.coloroverlay")) {
   auto effect = std::make_unique<FillEffect>();
   effect->setDisplayName(UniString("Color Overlay"));
   effect->setEffectID(UniString::fromQString(effectId));
   return effect;
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
