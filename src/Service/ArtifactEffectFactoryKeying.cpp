module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.Keying.ChromaKey;
import Artifact.Effect.Keying.LumaKey;
import Artifact.Effect.Keying.DifferenceKey;
import Artifact.Effect.Rasterizer.DifferenceMatte;
import Artifact.Effect.Keying.IBKKeyer;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createKeying(const QString& effectId) {
  if (effectId == QStringLiteral("chroma_key")) {
   auto effect = std::make_unique<ChromaKeyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Chroma Key"));
   return effect;
  }
  if (effectId == QStringLiteral("Effect.Keying.ChromaKey")) {
   auto effect = std::make_unique<ChromaKeyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Chroma Key"));
   return effect;
  }
  if (effectId == QStringLiteral("luma_key") ||
      effectId == QStringLiteral("Effect.Keying.LumaKey")) {
   auto effect = std::make_unique<LumaKeyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Luma Key"));
   return effect;
  }
  if (effectId == QStringLiteral("difference_key") ||
      effectId == QStringLiteral("Effect.Keying.DifferenceKey")) {
    auto effect = std::make_unique<DifferenceKeyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Difference Key"));
    return effect;
  }

  if (effectId == QStringLiteral("difference_matte") ||
      effectId == QStringLiteral("Effect.Rasterizer.DifferenceMatte")) {
    auto effect = std::make_unique<DifferenceMatteEffect>();
    effect->setEffectID(UniString::fromQString(effectId));
    effect->setDisplayName(QStringLiteral("Difference Matte"));
    return effect;
  }
  if (effectId == QStringLiteral("ibk_keyer") ||
      effectId == QStringLiteral("Effect.Keying.IBKKeyer")) {
    auto effect = std::make_unique<IBKKeyerEffect>();
    effect->setEffectID(UniString::fromQString(effectId));
    effect->setDisplayName(QStringLiteral("IBK Keyer"));
    return effect;
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
