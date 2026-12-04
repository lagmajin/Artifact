module;
#include <QtGlobal>

export module Artifact.Event.Timeline.CurveEditor.Types;

export namespace Artifact {

struct CurveEditorInteractionStartedEvent {
};
struct CurveEditorInteractionFinishedEvent {
};
struct CurveEditorCurrentFrameChangedEvent {
    qint64 frame = 0;
};
struct CurveEditorKeySelectedEvent {
    int trackIndex = -1;
    int keyIndex = -1;
};
struct CurveEditorKeyMovedEvent {
    int trackIndex = -1;
    int keyIndex = -1;
    qint64 newFrame = 0;
    float newValue = 0.0f;
};
struct CurveEditorKeyDeletedEvent {
    int trackIndex = -1;
    int keyIndex = -1;
};

} // namespace Artifact
