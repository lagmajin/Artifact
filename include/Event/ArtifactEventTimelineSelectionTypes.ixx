module;
#include <QString>

export module Artifact.Event.Timeline.Selection.Types;

export namespace Artifact {

struct TimelineKeyframeSelectionChangedEvent {
    int selectedCount = 0;
};
struct TimelineLayerSelectionRequestedEvent {
    QString clipId;
    QString layerId;
};
struct TimelinePropertyFocusChangedEvent {
    QString compositionId;
    QString layerId;
    QString propertyPath;
};
enum class TimelineKeyframeNavigationKind {
    Next,
    Previous,
    First,
    Last,
};
struct TimelineKeyframeNavigationRequestedEvent {
    TimelineKeyframeNavigationKind kind = TimelineKeyframeNavigationKind::Next;
};

} // namespace Artifact
