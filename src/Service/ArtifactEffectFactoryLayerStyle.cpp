module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.GauusianBlur;
import Artifact.Effect.Rasterizer.DropShadow;
import Artifact.Effect.Rasterizer.InnerShadow;
import Artifact.Effect.Rasterizer.Stroke;
import Artifact.Effect.Rasterizer.Satin;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createLayerStyle(const QString& effectId) {
  if (effectId == QStringLiteral("effect.blur.gaussian")) {
   auto effect = std::make_unique<GaussianBlur>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Gaussian Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("drop_shadow")) {
   auto effect = std::make_unique<DropShadowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Drop Shadow"));
   return effect;
  }
  if (effectId == QStringLiteral("inner_shadow")) {
   auto effect = std::make_unique<InnerShadowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Inner Shadow"));
   return effect;
  }
  if (effectId == QStringLiteral("stroke")) {
   auto effect = std::make_unique<StrokeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Stroke"));
   return effect;
  }
  if (effectId == QStringLiteral("satin")) {
   auto effect = std::make_unique<SatinEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Satin"));
   return effect;
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
