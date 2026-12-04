module;
#include <QString>
#include <QtGlobal>

export module Artifact.Event.Timeline.Edit.Types;

export namespace Artifact {

struct TimelineClipMoveRequestedEvent {
    QString clipId;
    double startFrame = 0.0;
};
struct TimelineClipResizeRequestedEvent {
    QString clipId;
    double startFrame = 0.0;
    double durationFrame = 0.0;
};
struct TimelineClipSlideRequestedEvent {
    QString clipId;
    double startFrame = 0.0;
};
struct TimelineKeyframeMoveRequestedEvent {
    QString layerId;
    QString propertyPath;
    qint64 fromFrame = 0;
    qint64 toFrame = 0;
};
enum class TimelineKeyframeEditCommandKind {
    Add,
    Remove,
    SelectAll,
    Copy,
    Paste,
    ReverseSelected,
    ReverseCurrentLayer,
    ReverseSelectedLayers,
    ReverseComposition,
};
struct TimelineKeyframeEditCommandRequestedEvent {
    TimelineKeyframeEditCommandKind kind = TimelineKeyframeEditCommandKind::Add;
};
enum class TimelineGraphCommandKind {
    ShowEditor,
    ShowValue,
    ShowSpeed,
};
struct TimelineGraphCommandRequestedEvent {
    TimelineGraphCommandKind kind = TimelineGraphCommandKind::ShowEditor;
};
enum class TimelineTimeRemapCommandKind {
    Enable,
    Freeze,
    Reverse,
    SlowHalf,
    SlowQuarter,
    StopMotion12Fps,
    StopMotion8Fps,
    StopMotion4Fps,
};
struct TimelineTimeRemapCommandRequestedEvent {
    TimelineTimeRemapCommandKind kind = TimelineTimeRemapCommandKind::Enable;
};

} // namespace Artifact
