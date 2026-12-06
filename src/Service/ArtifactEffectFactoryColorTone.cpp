module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import GradientRampEffect;
import FillEffect;
import TritoneEffect;
import ColoramaEffect;
import ColorBalanceEffect;
import LevelsEffect;
import ChannelMixerEffect;
import SelectiveColorEffect;
import VibranceEffect;
import PosterizeEffect;
import SurfaceMemoryEffect;
import ThresholdEffect;
import ColorTintEffect;
import LUTEffect;
import BlackAndWhiteEffect;
import InvertEffect;
import CurvesEffect;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createColorTone(const QString& effectId) {
  if (effectId == QStringLiteral("effect.layerstyle.gradientoverlay")) {
   auto effect = std::make_unique<GradientRampEffect>();
   effect->setDisplayName(UniString("Gradient Overlay"));
   effect->setEffectID(UniString::fromQString(effectId));
   return effect;
  }
  if (effectId == QStringLiteral("effect.layerstyle.patternoverlay")) {
   return std::make_unique<PatternOverlayEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.tritone")) {
   return std::make_unique<TritoneEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.colorama")) {
   return std::make_unique<ColoramaEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.colorbalance")) {
   return std::make_unique<ColorBalanceEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.levels")) {
   return std::make_unique<LevelsEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.channelmixer")) {
   return std::make_unique<ChannelMixerEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.selectivecolor")) {
   return std::make_unique<SelectiveColorEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.vibrance") ||
      effectId == QStringLiteral("vibrance")) {
   return std::make_unique<VibranceEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.posterize")) {
   return std::make_unique<PosterizeEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.contour_poster")) {
   return std::make_unique<ExperimentalContourPosterEffect>();
  }
  if (effectId == QStringLiteral("effect.surface.memory")) {
   return std::make_unique<SurfaceMemoryEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.threshold") ||
      effectId == QStringLiteral("threshold")) {
   return std::make_unique<ThresholdEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.colortint") ||
      effectId == QStringLiteral("colortint")) {
   return std::make_unique<ColorTintEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.lut") ||
      effectId == QStringLiteral("lut")) {
   return std::make_unique<LUTEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.blackandwhite") ||
      effectId == QStringLiteral("blackandwhite")) {
   return std::make_unique<BlackAndWhiteEffect>();
  }

  if (effectId == QStringLiteral("builtin.posterize") ||
      effectId == QStringLiteral("posterize")) {
   auto effect = std::make_unique<CurvesEffect>();
   effect->setPreset(5);
   effect->setEffectID(UniString::fromQString(QStringLiteral("builtin.posterize")));
   effect->setDisplayName(QStringLiteral("Posterize"));
   return effect;
  }

  if (effectId == QStringLiteral("invert") ||
      effectId == QStringLiteral("effect.colorcorrection.invert")) {
   auto effect = std::make_unique<InvertEffect>();
   effect->setEffectID(UniString::fromQString(QStringLiteral("effect.colorcorrection.invert")));
   effect->setDisplayName(QStringLiteral("Invert"));
   return effect;
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
