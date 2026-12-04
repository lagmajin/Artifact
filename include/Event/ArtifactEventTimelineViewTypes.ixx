module;
#include <QString>

export module Artifact.Event.Timeline.View.Types;

export namespace Artifact {

struct TimelineZoomLevelChangedEvent {
    double zoomPercent = 100.0;
};
struct TimelineTrackRowHeightChangedEvent {
    int rowHeight = 0;
};
struct TimelineDebugMessageEvent {
    QString message;
};
struct TimelineWorkAreaChangeRequestedEvent {
    double start = 0.0;
    double end = 1.0;
};
struct TimelineNavigatorRangeChangedEvent {
    double start = 0.0;
    double end = 1.0;
};
struct TimelineShyChangedEvent {
    bool shy = false;
};
struct TimelineMotionBlurChangedEvent {
    bool enabled = false;
};
struct TimelineFrameBlendingChangedEvent {
    bool enabled = false;
};
struct TimelineGraphEditorToggledEvent {
    bool enabled = false;
};
struct TimelineVerticalScrollEvent {
    double offset = 0.0;
    QString sourceWidget; // Optional, to prevent echo/feedback loops
};
struct TimelineVisibleRowsChangedEvent {
    // Fired when rows are rebuilt (e.g. unfold, search, layer count changed)
};

} // namespace Artifact
