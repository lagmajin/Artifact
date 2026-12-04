module;
#include <QString>

export module Artifact.Event.Undo.Types;


export namespace Artifact {

enum class UndoManagerChangeKind {
    PropertyChanged,
    AnythingChanged,
    HistoryChanged
};

struct UndoManagerChangedEvent {
    UndoManagerChangeKind kind = UndoManagerChangeKind::HistoryChanged;
    QString effectId;
};

} // namespace Artifact
