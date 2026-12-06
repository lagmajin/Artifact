module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.Distort.DisplacementMap;
import Artifact.Effect.Distort.ImageMorph;
import Artifact.Effect.Rasterizer.ScreenShake;
import Artifact.Effect.Distort.TimeDisplacement;
import Artifact.Effect.Generate.RadioWaves;
import Artifact.Effect.Liquify;
import Artifact.Effect.Kaleidoscope;
import Artifact.Effect.Dithering;
import Artifact.Effect.Kuwahara;
import Artifact.Effect.SurfaceFX;
import Artifact.Effect.Rasterizer.Edge;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createDistortion(const QString& effectId) {
  if (effectId == QStringLiteral("displacement_map") ||
      effectId == QStringLiteral("effect.distort.displacementmap")) {
   auto effect = std::make_unique<DisplacementMapEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Displacement Map"));
   return effect;
  }
  if (effectId == QStringLiteral("image_morph") ||
      effectId == QStringLiteral("effect.distort.imagemorph")) {
   auto effect = std::make_unique<ImageMorphEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Image Morph"));
   return effect;
  }
  if (effectId == QStringLiteral("screen_shake") ||
      effectId == QStringLiteral("effect.distort.screenshake")) {
   auto effect = std::make_unique<ScreenShakeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Screen Shake"));
   return effect;
  }
  if (effectId == QStringLiteral("rim_light") ||
      effectId == QStringLiteral("effect.stylize.rimlight")) {
   auto effect = std::make_unique<RimLightEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Rim Light / Edge Light"));
   return effect;
  }
  if (effectId == QStringLiteral("time_displacement") ||
      effectId == QStringLiteral("effect.distort.timedisplacement")) {
   auto effect = std::make_unique<TimeDisplacementEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Time Displacement"));
   return effect;
  }
  if (effectId == QStringLiteral("radio_waves") ||
      effectId == QStringLiteral("effect.generate.radiowaves")) {
   auto effect = std::make_unique<RadioWavesEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Radio Waves"));
   return effect;
  }
  if (effectId == QStringLiteral("liquify") ||
      effectId == QStringLiteral("effect.distort.liquify")) {
   auto effect = std::make_unique<LiquifyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Liquify"));
   return effect;
  }
  if (effectId == QStringLiteral("kaleidoscope") ||
      effectId == QStringLiteral("effect.stylize.kaleidoscope")) {
   auto effect = std::make_unique<KaleidoscopeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Kaleidoscope"));
   return effect;
  }

  if (effectId == QStringLiteral("dithering") ||
      effectId == QStringLiteral("effect.stylize.dithering")) {
   auto effect = std::make_unique<DitheringEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Dithering"));
   return effect;
  }
  if (effectId == QStringLiteral("kuwahara") ||
      effectId == QStringLiteral("effect.stylize.kuwahara")) {
   auto effect = std::make_unique<KuwaharaEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Kuwahara"));
   return effect;
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
