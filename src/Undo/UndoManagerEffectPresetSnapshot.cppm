module;

#include <QJsonObject>
#include <QString>

module Undo.UndoManager;

import :EffectPresetSnapshot;
import Artifact.Effect.Abstract;
import Artifact.Project.PresetManager;
import ColorBalanceEffect;
import ChannelMixerEffect;
import LevelsEffect;
import ColoramaEffect;
import SelectiveColorEffect;
import PhotoFilterEffect;
import TritoneEffect;
import GradientRampEffect;
import FillEffect;

namespace Artifact {
namespace {
const QString kColorBalancePresetPinSnapshotKey =
    QStringLiteral("_artifact_undo_color_balance_custom_preset_pinned");
const QString kChannelMixerPresetPinSnapshotKey =
    QStringLiteral("_artifact_undo_channel_mixer_custom_preset_pinned");
const QString kLevelsPresetPinSnapshotKey =
    QStringLiteral("_artifact_undo_levels_custom_preset_pinned");
const QString kColoramaPresetPinSnapshotKey =
    QStringLiteral("_artifact_undo_colorama_custom_preset_pinned");
const QString kSelectiveColorPresetPinSnapshotKey =
    QStringLiteral("_artifact_undo_selective_color_custom_preset_pinned");
const QString kPhotoFilterPresetPinSnapshotKey =
    QStringLiteral("_artifact_undo_photo_filter_custom_preset_pinned");
const QString kTritonePresetPinSnapshotKey =
    QStringLiteral("_artifact_undo_tritone_custom_preset_pinned");
const QString kGradientRampPresetPinSnapshotKey =
    QStringLiteral("_artifact_undo_gradient_ramp_custom_preset_pinned");
const QString kFillPresetPinSnapshotKey =
    QStringLiteral("_artifact_undo_fill_custom_preset_pinned");

template <typename EffectType>
bool tracksPresetPinForType(const ArtifactAbstractEffectPtr& effect,
                            const QJsonObject& before,
                            const QJsonObject& after,
                            const QString& key) {
    const bool beforeTracks = before.contains(key);
    const bool afterTracks = after.contains(key);
    if (!beforeTracks && !afterTracks) return true;
    return beforeTracks && afterTracks && before.value(key).isBool() &&
           after.value(key).isBool() &&
           dynamic_cast<EffectType*>(effect.get()) != nullptr;
}

template <typename EffectType>
bool restorePresetPin(const ArtifactAbstractEffectPtr& effect,
                      const QJsonObject& snapshot, const QString& key) {
    if (!snapshot.contains(key)) return true;
    auto* typedEffect = dynamic_cast<EffectType*>(effect.get());
    if (!typedEffect) return false;
    typedEffect->restoreCustomPresetPinnedForSnapshot(snapshot.value(key).toBool());
    return true;
}

bool applySnapshot(const ArtifactAbstractEffectPtr& effect,
                   const QJsonObject& sourceSnapshot) {
    QJsonObject targetSnapshot = sourceSnapshot;
    targetSnapshot.remove(kColorBalancePresetPinSnapshotKey);
    targetSnapshot.remove(kChannelMixerPresetPinSnapshotKey);
    targetSnapshot.remove(kLevelsPresetPinSnapshotKey);
    targetSnapshot.remove(kColoramaPresetPinSnapshotKey);
    targetSnapshot.remove(kSelectiveColorPresetPinSnapshotKey);
    targetSnapshot.remove(kPhotoFilterPresetPinSnapshotKey);
    targetSnapshot.remove(kTritonePresetPinSnapshotKey);
    targetSnapshot.remove(kGradientRampPresetPinSnapshotKey);
    targetSnapshot.remove(kFillPresetPinSnapshotKey);

    auto target = effect;
    if (!ArtifactPresetManager::applyPresetJsonToEffect(target, targetSnapshot)) {
        return false;
    }
    if (!restorePresetPin<ColorBalanceEffect>(
            target, sourceSnapshot, kColorBalancePresetPinSnapshotKey) ||
        !restorePresetPin<ChannelMixerEffect>(
            target, sourceSnapshot, kChannelMixerPresetPinSnapshotKey) ||
        !restorePresetPin<LevelsEffect>(
            target, sourceSnapshot, kLevelsPresetPinSnapshotKey) ||
        !restorePresetPin<SelectiveColorEffect>(
            target, sourceSnapshot, kSelectiveColorPresetPinSnapshotKey) ||
        !restorePresetPin<PhotoFilterEffect>(
            target, sourceSnapshot, kPhotoFilterPresetPinSnapshotKey) ||
        !restorePresetPin<TritoneEffect>(
            target, sourceSnapshot, kTritonePresetPinSnapshotKey) ||
        !restorePresetPin<GradientRampEffect>(
            target, sourceSnapshot, kGradientRampPresetPinSnapshotKey) ||
        !restorePresetPin<FillEffect>(
            target, sourceSnapshot, kFillPresetPinSnapshotKey) ||
        !restorePresetPin<ColoramaEffect>(
            target, sourceSnapshot, kColoramaPresetPinSnapshotKey)) {
        return false;
    }
    return ArtifactPresetManager::effectToPresetJson(effect) == targetSnapshot;
}
} // namespace

bool applyEffectPresetSnapshot(const ArtifactAbstractEffectPtr& effect,
                               const QJsonObject& snapshot,
                               const QJsonObject& compensation) {
    if (!effect || snapshot.isEmpty()) return false;
    if (applySnapshot(effect, snapshot)) return true;
    if (!compensation.isEmpty()) applySnapshot(effect, compensation);
    return false;
}

bool effectPresetSnapshotPinsMatch(const ArtifactAbstractEffectPtr& effect,
                                   const QJsonObject& before,
                                   const QJsonObject& after) {
    return effect &&
           tracksPresetPinForType<ColorBalanceEffect>(
               effect, before, after, kColorBalancePresetPinSnapshotKey) &&
           tracksPresetPinForType<ChannelMixerEffect>(
               effect, before, after, kChannelMixerPresetPinSnapshotKey) &&
           tracksPresetPinForType<LevelsEffect>(
               effect, before, after, kLevelsPresetPinSnapshotKey) &&
           tracksPresetPinForType<ColoramaEffect>(
               effect, before, after, kColoramaPresetPinSnapshotKey) &&
           tracksPresetPinForType<SelectiveColorEffect>(
               effect, before, after, kSelectiveColorPresetPinSnapshotKey) &&
           tracksPresetPinForType<PhotoFilterEffect>(
               effect, before, after, kPhotoFilterPresetPinSnapshotKey) &&
           tracksPresetPinForType<TritoneEffect>(
               effect, before, after, kTritonePresetPinSnapshotKey) &&
           tracksPresetPinForType<GradientRampEffect>(
               effect, before, after, kGradientRampPresetPinSnapshotKey) &&
           tracksPresetPinForType<FillEffect>(
               effect, before, after, kFillPresetPinSnapshotKey);
}
} // namespace Artifact
