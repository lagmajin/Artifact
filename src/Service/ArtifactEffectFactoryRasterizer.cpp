module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.Rasterizer.Sharpen;
import Artifact.Effect.Rasterizer.FindEdges;
import Artifact.Effect.Rasterizer.RadialBlur;
import Artifact.Effect.Rasterizer.AddNoise;
import NoiseEffect;
import Artifact.Effect.Rasterizer.RadialShadow;
import Artifact.Effect.Rasterizer.OpticsCompensation;
import Artifact.Effect.Rasterizer.Mosaic;
import Artifact.Effect.AutoMosaic;
import Artifact.Effect.CornerPin;
import Artifact.Effect.Rasterizer.TurbulentDisplace;
import Artifact.Effect.BurnAway;
import Artifact.Effect.Rasterizer.Bevel;
import Artifact.Effect.Rasterizer.LinearWipe;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createRasterizer(const QString& effectId) {
  if (effectId == QStringLiteral("sharpen")) {
   auto effect = std::make_unique<SharpenEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Sharpen"));
   return effect;
  }
  if (effectId == QStringLiteral("find_edges")) {
   auto effect = std::make_unique<FindEdgesEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Find Edges"));
   return effect;
  }
  if (effectId == QStringLiteral("radial_blur")) {
   auto effect = std::make_unique<RadialBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Radial Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("add_noise")) {
   auto effect = std::make_unique<AddNoiseEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Add Noise"));
   return effect;
  }
  if (effectId == QStringLiteral("noise")) {
   auto effect = std::make_unique<NoiseEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Noise"));
   return effect;
  }
  if (effectId == QStringLiteral("radial_shadow")) {
   auto effect = std::make_unique<RadialShadowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Radial Shadow"));
   return effect;
  }
  if (effectId == QStringLiteral("optics_compensation")) {
   auto effect = std::make_unique<OpticsCompensationEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Optics Compensation"));
   return effect;
  }
  if (effectId == QStringLiteral("mosaic")) {
   auto effect = std::make_unique<MosaicEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Mosaic"));
   return effect;
  }
  if (effectId == QStringLiteral("auto_mosaic") ||
      effectId == QStringLiteral("Effect.AutoMosaic")) {
   auto effect = std::make_unique<AutoMosaicEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Auto Mosaic"));
   return effect;
  }
  if (effectId == QStringLiteral("builtin.corner_pin") ||
      effectId == QStringLiteral("corner_pin")) {
   auto effect = std::make_unique<ArtifactCornerPinEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Corner Pin"));
   return effect;
  }
  if (effectId == QStringLiteral("builtin.pixelate") ||
      effectId == QStringLiteral("pixelate")) {
   auto effect = std::make_unique<MosaicEffect>();
   effect->setEffectID(UniString::fromQString(QStringLiteral("builtin.pixelate")));
   effect->setDisplayName(QStringLiteral("Pixelate"));
   return effect;
  }

  if (effectId == QStringLiteral("turbulent_displace")) {
   auto effect = std::make_unique<TurbulentDisplaceEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Turbulent Displace"));
   return effect;
  }
  if (effectId == QStringLiteral("burn_away")) {
   auto effect = std::make_unique<BurnAwayEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Burn Away"));
   return effect;
  }
  if (effectId == QStringLiteral("bevel")) {
   auto effect = std::make_unique<BevelEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Bevel"));
   return effect;
  }
  if (effectId == QStringLiteral("linear_wipe")) {
   auto effect = std::make_unique<LinearWipeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Linear Wipe"));
   return effect;
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
