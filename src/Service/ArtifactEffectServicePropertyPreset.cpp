module;
#include <QString>

module Artifact.Service.Effect;

import :PropertyPreset;
import Artifact.Effect.Abstract;
import Artifact.Effect.DirectionalGlow;
import Artifact.Effect.WhiteBalance;
import ColorBalanceEffect;
import ChannelMixerEffect;
import LevelsEffect;
import ColoramaEffect;
import FillEffect;
import GradientRampEffect;
import PhotoFilterEffect;
import TritoneEffect;
import SelectiveColorEffect;
import Property.Abstract;
import Utils.String.UniString;

namespace Artifact::EffectServicePropertyPreset {
using namespace ArtifactCore;

namespace {
template <typename Properties>
bool containsProperty(const Properties& properties,
                      const QString& propertyName) {
  for (const auto& property : properties) {
    if (property.getName().compare(propertyName, Qt::CaseInsensitive) == 0) {
      return true;
    }
  }
  return false;
}
} // namespace

Category classify(const ArtifactAbstractEffect& effect,
                  const QString& propertyName) {
  if (const auto* selectiveColor =
          dynamic_cast<const SelectiveColorEffect*>(&effect)) {
    return containsProperty(selectiveColor->getProperties(), propertyName)
               ? Category::SelectiveColor
               : Category::None;
  }
  if (const auto* whiteBalance =
          dynamic_cast<const WhiteBalanceEffect*>(&effect)) {
    return containsProperty(whiteBalance->getProperties(), propertyName)
               ? Category::WhiteBalance
               : Category::None;
  }
  if (dynamic_cast<const DirectionalGlowEffect*>(&effect)) {
    return Category::DirectionalGlow;
  }
  if (dynamic_cast<const ColorBalanceEffect*>(&effect)) {
    return Category::ColorBalance;
  }
  if (dynamic_cast<const ChannelMixerEffect*>(&effect)) {
    return Category::ChannelMixer;
  }
  if (dynamic_cast<const LevelsEffect*>(&effect)) {
    return Category::Levels;
  }
  if (dynamic_cast<const ColoramaEffect*>(&effect)) {
    return Category::Colorama;
  }
  if (dynamic_cast<const FillEffect*>(&effect)) {
    return Category::Fill;
  }
  if (dynamic_cast<const GradientRampEffect*>(&effect)) {
    return Category::GradientRamp;
  }
  if (dynamic_cast<const PhotoFilterEffect*>(&effect)) {
    return Category::PhotoFilter;
  }
  if (dynamic_cast<const TritoneEffect*>(&effect)) {
    return Category::Tritone;
  }
  return Category::None;
}

bool hasPresetPin(Category category) {
  switch (category) {
    case Category::ColorBalance:
    case Category::ChannelMixer:
    case Category::Levels:
    case Category::Colorama:
    case Category::Fill:
    case Category::GradientRamp:
    case Category::PhotoFilter:
    case Category::Tritone:
      return true;
    default:
      return false;
  }
}

QString displayName(Category category, const ArtifactAbstractEffect& effect) {
  switch (category) {
    case Category::SelectiveColor:
      return QStringLiteral("Selective Color");
    case Category::DirectionalGlow:
      return QStringLiteral("Directional Glow");
    case Category::WhiteBalance:
      return effect.displayName().toQString();
    case Category::ColorBalance:
      return QStringLiteral("Color Balance");
    case Category::ChannelMixer:
      return QStringLiteral("Channel Mixer");
    case Category::Levels:
      return QStringLiteral("Levels");
    case Category::Colorama:
      return QStringLiteral("Colorama");
    case Category::Fill:
      return QStringLiteral("Fill");
    case Category::GradientRamp:
      return QStringLiteral("Gradient Ramp");
    case Category::PhotoFilter:
      return QStringLiteral("Photo Filter");
    case Category::Tritone:
      return QStringLiteral("Tritone");
    default:
      return effect.displayName().toQString();
  }
}

QString snapshotKey(Category category) {
  switch (category) {
    case Category::SelectiveColor:
      return QStringLiteral("_artifact_undo_selective_color_custom_preset_pinned");
    case Category::ColorBalance:
      return QStringLiteral("_artifact_undo_color_balance_custom_preset_pinned");
    case Category::ChannelMixer:
      return QStringLiteral("_artifact_undo_channel_mixer_custom_preset_pinned");
    case Category::Levels:
      return QStringLiteral("_artifact_undo_levels_custom_preset_pinned");
    case Category::Colorama:
      return QStringLiteral("_artifact_undo_colorama_custom_preset_pinned");
    case Category::Fill:
      return QStringLiteral("_artifact_undo_fill_custom_preset_pinned");
    case Category::GradientRamp:
      return QStringLiteral("_artifact_undo_gradient_ramp_custom_preset_pinned");
    case Category::PhotoFilter:
      return QStringLiteral("_artifact_undo_photo_filter_custom_preset_pinned");
    case Category::Tritone:
      return QStringLiteral("_artifact_undo_tritone_custom_preset_pinned");
    default:
      return {};
  }
}

bool customPresetPinned(const ArtifactAbstractEffect& effect,
                        Category category) {
  switch (category) {
    case Category::SelectiveColor:
      if (const auto* typed = dynamic_cast<const SelectiveColorEffect*>(&effect))
        return typed->customPresetPinnedForSnapshot();
      break;
    case Category::ColorBalance:
      if (const auto* typed = dynamic_cast<const ColorBalanceEffect*>(&effect))
        return typed->customPresetPinnedForSnapshot();
      break;
    case Category::ChannelMixer:
      if (const auto* typed = dynamic_cast<const ChannelMixerEffect*>(&effect))
        return typed->customPresetPinnedForSnapshot();
      break;
    case Category::Levels:
      if (const auto* typed = dynamic_cast<const LevelsEffect*>(&effect))
        return typed->customPresetPinnedForSnapshot();
      break;
    case Category::Colorama:
      if (const auto* typed = dynamic_cast<const ColoramaEffect*>(&effect))
        return typed->customPresetPinnedForSnapshot();
      break;
    case Category::Fill:
      if (const auto* typed = dynamic_cast<const FillEffect*>(&effect))
        return typed->customPresetPinnedForSnapshot();
      break;
    case Category::GradientRamp:
      if (const auto* typed = dynamic_cast<const GradientRampEffect*>(&effect))
        return typed->customPresetPinnedForSnapshot();
      break;
    case Category::PhotoFilter:
      if (const auto* typed = dynamic_cast<const PhotoFilterEffect*>(&effect))
        return typed->customPresetPinnedForSnapshot();
      break;
    case Category::Tritone:
      if (const auto* typed = dynamic_cast<const TritoneEffect*>(&effect))
        return typed->customPresetPinnedForSnapshot();
      break;
    default:
      break;
  }
  return false;
}

void restoreCustomPresetPinned(ArtifactAbstractEffect& effect,
                               Category category, bool pinned) {
  switch (category) {
    case Category::SelectiveColor:
      if (auto* typed = dynamic_cast<SelectiveColorEffect*>(&effect))
        typed->restoreCustomPresetPinnedForSnapshot(pinned);
      break;
    case Category::ColorBalance:
      if (auto* typed = dynamic_cast<ColorBalanceEffect*>(&effect))
        typed->restoreCustomPresetPinnedForSnapshot(pinned);
      break;
    case Category::ChannelMixer:
      if (auto* typed = dynamic_cast<ChannelMixerEffect*>(&effect))
        typed->restoreCustomPresetPinnedForSnapshot(pinned);
      break;
    case Category::Levels:
      if (auto* typed = dynamic_cast<LevelsEffect*>(&effect))
        typed->restoreCustomPresetPinnedForSnapshot(pinned);
      break;
    case Category::Colorama:
      if (auto* typed = dynamic_cast<ColoramaEffect*>(&effect))
        typed->restoreCustomPresetPinnedForSnapshot(pinned);
      break;
    case Category::Fill:
      if (auto* typed = dynamic_cast<FillEffect*>(&effect))
        typed->restoreCustomPresetPinnedForSnapshot(pinned);
      break;
    case Category::GradientRamp:
      if (auto* typed = dynamic_cast<GradientRampEffect*>(&effect))
        typed->restoreCustomPresetPinnedForSnapshot(pinned);
      break;
    case Category::PhotoFilter:
      if (auto* typed = dynamic_cast<PhotoFilterEffect*>(&effect))
        typed->restoreCustomPresetPinnedForSnapshot(pinned);
      break;
    case Category::Tritone:
      if (auto* typed = dynamic_cast<TritoneEffect*>(&effect))
        typed->restoreCustomPresetPinnedForSnapshot(pinned);
      break;
    default:
      break;
  }
}
} // namespace Artifact::EffectServicePropertyPreset
