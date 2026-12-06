module;

#include <QJsonObject>

export module Undo.UndoManager:EffectPresetSnapshot;

import Artifact.Effect.Abstract;

export namespace Artifact {
bool applyEffectPresetSnapshot(const ArtifactAbstractEffectPtr& effect,
                               const QJsonObject& snapshot,
                               const QJsonObject& compensation);
bool effectPresetSnapshotPinsMatch(const ArtifactAbstractEffectPtr& effect,
                                   const QJsonObject& before,
                                   const QJsonObject& after);
} // namespace Artifact
