module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.Glow;
import Artifact.Effect.Glow.EdgeBloom;
import Artifact.Effect.Glow.ChromaticGlow;
import Artifact.Effect.Glow.ReactiveGlow;
import Artifact.Effect.Glow.LiquidGlow;
import Artifact.Effect.Glow.ResidualGlow;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createGlow(const QString& effectId) {
  if (effectId == QStringLiteral("glow")) {
   auto effect = std::make_unique<GlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Glow"));
   return effect;
  }
  if (effectId == QStringLiteral("still_light_leak") ||
      effectId == QStringLiteral("light_leak")) {
   auto effect = std::make_unique<StillLightLeakEffect>();
   effect->setEffectID(UniString::fromQString(QStringLiteral("still_light_leak")));
   effect->setDisplayName(QStringLiteral("Still Light Leak"));
   return effect;
  }
  if (effectId == QStringLiteral("edge_bloom") ||
      effectId == QStringLiteral("effect.glow.edgebloom")) {
   auto effect = std::make_unique<EdgeBloomEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Edge Bloom"));
   return effect;
  }
  if (effectId == QStringLiteral("chromatic_glow") ||
      effectId == QStringLiteral("effect.glow.chromatic")) {
   auto effect = std::make_unique<ChromaticGlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Chromatic Glow"));
   return effect;
  }
  if (effectId == QStringLiteral("reactive_glow") ||
      effectId == QStringLiteral("effect.glow.reactive")) {
   auto effect = std::make_unique<ReactiveGlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Reactive Glow"));
   return effect;
  }
  if (effectId == QStringLiteral("liquid_glow") ||
      effectId == QStringLiteral("effect.glow.liquid")) {
   auto effect = std::make_unique<LiquidGlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Liquid Glow"));
   return effect;
  }
  if (effectId == QStringLiteral("residual_glow") ||
      effectId == QStringLiteral("effect.glow.residual")) {
   auto effect = std::make_unique<ResidualGlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Residual Glow"));
   return effect;
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
