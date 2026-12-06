module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.Rasterizer.PixelSort;
import Artifact.Effect.Glow;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createBuiltinSpecial(const QString& effectId) {
  if (effectId == QStringLiteral("builtin.pixel_sort_pro")) {
   return std::make_unique<PixelSortProEffect>();
  }

  if (effectId == QStringLiteral("builtin.optical_glow")) {
   return std::make_unique<OpticalGlowEffect>();
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
