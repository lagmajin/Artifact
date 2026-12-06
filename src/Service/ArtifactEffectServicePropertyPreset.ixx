module;
#include <QString>

export module Artifact.Service.Effect:PropertyPreset;

import Artifact.Effect.Abstract;

export namespace Artifact::EffectServicePropertyPreset {
enum class Category : unsigned char {
  None,
  SelectiveColor,
  DirectionalGlow,
  WhiteBalance,
  ColorBalance,
  ChannelMixer,
  Levels,
  Colorama,
  Fill,
  GradientRamp,
  PhotoFilter,
  Tritone,
};

Category classify(const ArtifactAbstractEffect& effect,
                  const QString& propertyName);
bool hasPresetPin(Category category);
QString displayName(Category category,
                    const ArtifactAbstractEffect& effect);
QString snapshotKey(Category category);
bool customPresetPinned(const ArtifactAbstractEffect& effect,
                        Category category);
void restoreCustomPresetPinned(ArtifactAbstractEffect& effect,
                               Category category, bool pinned);
} // namespace Artifact::EffectServicePropertyPreset
