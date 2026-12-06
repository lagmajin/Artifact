module;

#include <QString>

export module Undo.UndoManager:MotionTrackerUndo;

export namespace Artifact {
bool applyMotionTrackerJsonForUndo(int trackerId, const QString& json);
} // namespace Artifact
