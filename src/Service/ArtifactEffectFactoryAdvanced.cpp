module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.Rasterizer.AnisotropicFlowBlur;
import Artifact.Effect.Rasterizer.VectorFlowGlitch;
import Artifact.Effect.Glow.PhysicalHalation;
import Artifact.Effect.Rasterizer.ReactionDiffusionBlur;
import Artifact.Effect.Glow.LuminescenceCaustics;
import Artifact.Effect.Rasterizer.ApertureShapeBlur;
import Artifact.Effect.Generate.SimpleRain;
import Artifact.Effect.Rasterizer.ChromaticRelief;
import Artifact.Effect.Rasterizer.FilmDamage;
import Artifact.Effect.Rasterizer.VHSTape;
import Artifact.Effect.Rasterizer.Vignette;
import Artifact.Effect.Rasterizer.Stripes;
import Artifact.Effect.Rasterizer.Voronoi;
import Artifact.Effect.Rasterizer.Bricks;
import Artifact.Effect.Rasterizer.HexGrid;
import Artifact.Effect.Rasterizer.Edge;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createAdvanced(const QString& effectId) {
  if (effectId == QStringLiteral("anisotropic_flow_blur") ||
      effectId == QStringLiteral("effect.blur.anisotropicflow")) {
   auto effect = std::make_unique<AnisotropicFlowBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Anisotropic Flow Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("vector_flow_glitch") ||
      effectId == QStringLiteral("effect.stylize.vectorflowglitch")) {
   auto effect = std::make_unique<VectorFlowGlitchEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Vector Flow Glitch"));
   return effect;
  }
  if (effectId == QStringLiteral("physical_halation") ||
      effectId == QStringLiteral("effect.glow.physicalhalation")) {
   auto effect = std::make_unique<PhysicalHalationEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Physical Halation"));
   return effect;
  }
  if (effectId == QStringLiteral("reaction_diffusion_blur") ||
      effectId == QStringLiteral("effect.blur.reactiondiffusion")) {
   auto effect = std::make_unique<ReactionDiffusionBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Reaction Diffusion Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("luminescence_caustics") ||
      effectId == QStringLiteral("effect.glow.luminescencecaustics")) {
   auto effect = std::make_unique<LuminescenceCausticsEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Luminescence Caustics"));
   return effect;
  }
  if (effectId == QStringLiteral("aperture_shape_blur") ||
      effectId == QStringLiteral("effect.blur.apertureshape")) {
   auto effect = std::make_unique<ApertureShapeBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Aperture Shape Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("simple_rain") ||
      effectId == QStringLiteral("effect.generate.simplerain")) {
   auto effect = std::make_unique<SimpleRainEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Simple Rain"));
   return effect;
  }
  if (effectId == QStringLiteral("chromatic_relief") ||
      effectId == QStringLiteral("effect.stylize.chromaticrelief")) {
   auto effect = std::make_unique<ChromaticReliefEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Chromatic Relief"));
   return effect;
  }
  if (effectId == QStringLiteral("film_damage") ||
      effectId == QStringLiteral("effect.stylize.filmdamage")) {
   auto effect = std::make_unique<FilmDamageEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Film Damage"));
   return effect;
  }
  if (effectId == QStringLiteral("vhs_tape") ||
      effectId == QStringLiteral("effect.stylize.vhstape")) {
   auto effect = std::make_unique<VHSTapeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("VHS Tape"));
   return effect;
  }
  if (effectId == QStringLiteral("vignette")) {
   auto effect = std::make_unique<VignetteEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Vignette"));
   return effect;
  }
  if (effectId == QStringLiteral("stripes")) {
   auto effect = std::make_unique<StripesEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Stripes"));
   return effect;
  }
  if (effectId == QStringLiteral("voronoi")) {
   auto effect = std::make_unique<VoronoiEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Voronoi"));
   return effect;
  }
  if (effectId == QStringLiteral("bricks")) {
   auto effect = std::make_unique<BricksEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Bricks"));
   return effect;
  }
  if (effectId == QStringLiteral("hex_grid")) {
   auto effect = std::make_unique<HexGridEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Hex Grid"));
   return effect;
  }
  if (effectId == QStringLiteral("edge")) {
   auto effect = std::make_unique<EdgeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Edge"));
   return effect;
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
