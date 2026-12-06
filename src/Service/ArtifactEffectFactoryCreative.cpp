module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.Creative;
import Artifact.Effect.Glow;
import Artifact.Effect.Rasterizer.Sharpen;
import Artifact.Effect.Rasterizer.ApertureShapeBlur;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createCreative(const QString& effectId) {
  if (effectId == QStringLiteral("inpaint") ||
      effectId == QStringLiteral("effect.keying.inpaint")) {
    auto effect = std::make_unique<ArtifactInpaintEffect>();
    effect->setEffectID(UniString::fromQString(effectId));
    effect->setDisplayName(QStringLiteral("Inpaint / Content-Aware Fill"));
    return effect;
  }

  if (effectId == QStringLiteral("builtin.glitch") ||
      effectId == QStringLiteral("glitch")) {
   auto effect = std::make_unique<ArtifactGlitchEffect>();
   effect->setEffectID(UniString::fromQString(QStringLiteral("builtin.glitch")));
   effect->setDisplayName(QStringLiteral("Glitch"));
   return effect;
  }
  if (effectId == QStringLiteral("builtin.halftone")) {
   auto effect = std::make_unique<ArtifactHalftoneEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Halftone"));
   return effect;
  }
  if (effectId == QStringLiteral("halftone")) {
   auto effect = std::make_unique<ArtifactHalftoneEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Halftone"));
   return effect;
  }
  if (effectId == QStringLiteral("builtin.old_tv") ||
      effectId == QStringLiteral("old_tv")) {
   auto effect = std::make_unique<ArtifactOldTVEffect>();
   effect->setEffectID(UniString::fromQString(QStringLiteral("builtin.old_tv")));
   effect->setDisplayName(QStringLiteral("Old TV"));
   return effect;
  }

  if (effectId == QStringLiteral("builtin.film_grunge")) {
   return std::make_unique<ArtifactFilmGrungeEffect>();
  }
  if (effectId == QStringLiteral("builtin.heatwave")) {
   return std::make_unique<ArtifactHeatwaveEffect>();
  }
  if (effectId == QStringLiteral("builtin.cinematic_lens_flare")) {
   return std::make_unique<ArtifactCinematicLensFlareEffect>();
  }
  if (effectId == QStringLiteral("builtin.volumetric_shine")) {
   return std::make_unique<VolumetricShineEffect>();
  }
  if (effectId == QStringLiteral("builtin.glint_star_filter")) {
   return std::make_unique<GlintStarFilterEffect>();
  }
  if (effectId == QStringLiteral("builtin.magic_sharp")) {
   return std::make_unique<MagicSharpEffect>();
  }
  if (effectId == QStringLiteral("builtin.depth_bokeh")) {
   return std::make_unique<DepthBokehEffect>();
  }
  if (effectId == QStringLiteral("builtin.texturize_motion")) {
   return std::make_unique<ArtifactTexturizeMotionEffect>();
  }
  if (effectId == QStringLiteral("builtin.deband")) {
   return std::make_unique<ArtifactDebandEffect>();
  }
  if (effectId == QStringLiteral("builtin.deblock")) {
   return std::make_unique<ArtifactDeblockEffect>();
  }
  if (effectId == QStringLiteral("builtin.beauty_studio")) {
   return std::make_unique<ArtifactBeautyStudioEffect>();
  }
  if (effectId == QStringLiteral("builtin.energy_zap")) {
   return std::make_unique<ArtifactEnergyZapEffect>();
  }
  if (effectId == QStringLiteral("builtin.light_wrap_pro")) {
   return std::make_unique<ArtifactLightWrapProEffect>();
  }
  if (effectId == QStringLiteral("builtin.match_grain")) {
   return std::make_unique<ArtifactMatchGrainEffect>();
  }
  if (effectId == QStringLiteral("builtin.wire_object_remover")) {
   return std::make_unique<ArtifactWireObjectRemoverEffect>();
  }
  if (effectId == QStringLiteral("builtin.depth_relight")) {
   return std::make_unique<ArtifactDepthRelightEffect>();
  }
  if (effectId == QStringLiteral("builtin.matte_refine")) {
   return std::make_unique<ArtifactMatteRefineEffect>();
  }
  if (effectId == QStringLiteral("builtin.spill_killer_pro")) {
   return std::make_unique<ArtifactSpillKillerProEffect>();
  }
  if (effectId == QStringLiteral("builtin.pixel_dust_fixer")) {
   return std::make_unique<ArtifactPixelDustFixerEffect>();
  }
  if (effectId == QStringLiteral("builtin.reflection_composer")) {
   return std::make_unique<ArtifactReflectionComposerEffect>();
  }
  if (effectId == QStringLiteral("builtin.lens_profile_matcher")) {
   return std::make_unique<ArtifactLensProfileMatcherEffect>();
  }
  if (effectId == QStringLiteral("builtin.atmospheric_depth")) {
   return std::make_unique<ArtifactAtmosphericDepthEffect>();
  }
  if (effectId == QStringLiteral("builtin.edge_color_composite")) {
   return std::make_unique<ArtifactEdgeColorCompositeEffect>();
  }
  if (effectId == QStringLiteral("builtin.edge_echo")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "EdgeEcho", "builtin.edge_echo", "Edge Echo");
  }
  if (effectId == QStringLiteral("builtin.pigment_separation")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "PigmentSeparation", "builtin.pigment_separation", "Pigment Separation");
  }
  if (effectId == QStringLiteral("builtin.light_pressure")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "LightPressure", "builtin.light_pressure", "Light Pressure");
  }
  if (effectId == QStringLiteral("builtin.surface_memory")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "SurfaceMemory", "builtin.surface_memory", "Surface Memory");
  }
  if (effectId == QStringLiteral("builtin.depth_melt")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "DepthMelt", "builtin.depth_melt", "Depth Melt");
  }

  if (effectId == QStringLiteral("mirror") ||
      effectId == QStringLiteral("effect.stylize.mirror")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "Mirror", "mirror", "Mirror");
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
