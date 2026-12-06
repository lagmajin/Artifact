module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.Rasterizer.Blur;
import Artifact.Effect.Wave;
import Artifact.Effect.Spherize;
import Artifact.Effect.Rasterizer.Ripple;
import Artifact.Effect.Rasterizer.Magnify;
import Artifact.Effect.Rasterizer.PinchBulge;
import Artifact.Effect.Rasterizer.PolarCoordinates;
import Artifact.Effect.DirectionalGlow;
import Artifact.Effect.LiftGammaGain;
import Artifact.Effect.LensDistortion;
import Artifact.Effect.Transform.Bend;
import Artifact.Effect.Transform.Twist;
import Artifact.Effect.Render.PBRMaterial;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createTransform(const QString& effectId) {
  if (effectId == QStringLiteral("blur")) {
   auto effect = std::make_unique<BlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("wave")) {
   auto effect = std::make_unique<WaveEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Wave"));
   return effect;
  }
  if (effectId == QStringLiteral("spherize")) {
   auto effect = std::make_unique<SpherizeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Spherize"));
   return effect;
  }
  if (effectId == QStringLiteral("ripple")) {
   auto effect = std::make_unique<RippleEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Ripple"));
   return effect;
  }
  if (effectId == QStringLiteral("magnify")) {
   auto effect = std::make_unique<MagnifyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Magnify"));
   return effect;
  }
  if (effectId == QStringLiteral("pinch_bulge")) {
   auto effect = std::make_unique<PinchBulgeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Pinch / Bulge"));
   return effect;
  }
  if (effectId == QStringLiteral("polar_coordinates")) {
   auto effect = std::make_unique<PolarCoordinatesEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Polar Coordinates"));
   return effect;
  }
  if (effectId == QStringLiteral("directional_glow")) {
   auto effect = std::make_unique<DirectionalGlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Directional Glow / Streaks"));
   return effect;
  }
  if (effectId == QStringLiteral("lift_gamma_gain")) {
   auto effect = std::make_unique<LiftGammaGainEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Lift / Gamma / Gain"));
   return effect;
  }
  if (effectId == QStringLiteral("lens_distortion")) {
   auto effect = std::make_unique<LensDistortionEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Lens Distortion"));
   return effect;
  }
  if (effectId == QStringLiteral("twist")) {
   auto effect = std::make_unique<TwistTransform>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Twist (Geo Transform)"));
   return effect;
  }
  if (effectId == QStringLiteral("bend")) {
   auto effect = std::make_unique<BendTransform>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Bend (Geo Transform)"));
   return effect;
  }
  if (effectId == QStringLiteral("pbr_material")) {
   auto effect = std::make_unique<PBRMaterialEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("PBR Material"));
   return effect;
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
