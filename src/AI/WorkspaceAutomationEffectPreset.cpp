#include "../../include/AI/WorkspaceAutomationEffectPreset.hpp"
#include <memory>
#include <utility>

#include <QJsonObject>
#include <QString>
#include <QVariant>

import Artifact.Project.PresetManager;
import Artifact.Service.Effect;
import Undo.UndoManager;
import Artifact.Effect.Abstract;
import Artifact.Service.Project;
import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Utils.Id;
import Utils.String.UniString;

namespace Artifact::WorkspaceAutomationEffectPreset {

namespace {

static ArtifactAbstractEffectPtr findLayerEffect(const QString& layerId, const QString& effectId)
{
    auto* ps = ArtifactProjectService::instance();
    if (!ps) return {};

    auto comp = ps->currentComposition().lock();
    if (!comp) return {};

    auto layer = comp->layerById(ArtifactCore::LayerID(layerId));
    if (!layer) return {};

    for (const auto& effect : layer->getEffects()) {
        if (effect && effect->effectID().toQString() == effectId) {
            return effect;
        }
    }
    return {};
}

} // namespace

bool loadLayerEffectPreset(const QString& layerId, const QString& effectId,
                           const QString& filePath, QString& effectName)
{
    auto* effectService = ArtifactEffectService::instance();
    if (!effectService) return false;

    auto effect = findLayerEffect(layerId, effectId);
    if (!effect) {
        return false;
    }

    const QJsonObject beforePreset =
        ArtifactPresetManager::effectToPresetJson(effect);
    const bool ok = effectService->loadEffectPreset(effect, filePath);
    if (!ok) {
        return false;
    }

    const QJsonObject afterPreset =
        ArtifactPresetManager::effectToPresetJson(effect);
    auto command = std::make_unique<EffectPresetSnapshotCommand>(
        effect, beforePreset, afterPreset);
    if (auto* undo = UndoManager::instance()) {
        if (!undo->push(std::move(command))) {
            auto restoreTarget = effect;
            ArtifactPresetManager::applyPresetJsonToEffect(
                restoreTarget, beforePreset);
            return false;
        }
    }
    effectName = effect->displayName().toQString();
    return true;
}

} // namespace Artifact::WorkspaceAutomationEffectPreset
