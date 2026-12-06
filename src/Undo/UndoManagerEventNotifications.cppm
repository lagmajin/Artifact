module;

#include <QString>

module Undo.UndoManager;

import :EventNotifications;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Undo.Types;
import Event.Bus;

namespace Artifact {
void publishUndoManagerPropertyChanged(const QString& effectId) {
    ArtifactCore::globalEventBus().publish<UndoManagerChangedEvent>(
        {UndoManagerChangeKind::PropertyChanged, effectId});
}

void publishUndoManagerAnythingChanged() {
    ArtifactCore::globalEventBus().publish<UndoManagerChangedEvent>(
        {UndoManagerChangeKind::AnythingChanged, {}});
}

void publishUndoManagerHistoryChanged() {
    ArtifactCore::globalEventBus().publish<UndoManagerChangedEvent>(
        {UndoManagerChangeKind::HistoryChanged, {}});
}

void publishUndoManagerLayerModified(const QString& compositionId,
                                     const QString& layerId) {
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId, layerId,
                          LayerChangedEvent::ChangeType::Modified});
}

void publishUndoManagerProjectChanged() {
    ArtifactCore::globalEventBus().publish<ProjectChangedEvent>(
        {QString(), QString()});
}
} // namespace Artifact
