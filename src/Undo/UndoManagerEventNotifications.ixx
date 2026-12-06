module;

#include <QString>

export module Undo.UndoManager:EventNotifications;

export namespace Artifact {
void publishUndoManagerPropertyChanged(const QString& effectId);
void publishUndoManagerAnythingChanged();
void publishUndoManagerHistoryChanged();
void publishUndoManagerLayerModified(const QString& compositionId,
                                     const QString& layerId);
void publishUndoManagerProjectChanged();
} // namespace Artifact
