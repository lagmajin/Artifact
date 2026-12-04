module;
#include <QString>

export module Artifact.Event.Layer.Change.Types;

export namespace Artifact {

struct LayerChangedEvent {
    QString compositionId;
    QString layerId;
    // FrameReady is a runtime redraw hint, never an authoring mutation.
    // Reuse the existing event route without invalidating persistent previews.
    enum class ChangeType { Created, Removed, Modified, FrameReady } changeType;
};

struct LayerNoteChangedEvent {
    QString compositionId;
    QString layerId;
    QString note;
};

} // namespace Artifact
