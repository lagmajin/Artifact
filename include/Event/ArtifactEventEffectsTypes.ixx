module;
#include <QString>

export module Artifact.Event.Effects.Types;


export namespace Artifact {

enum class EffectServiceChangeKind {
    Added,
    Removed,
    Changed,
    OrderChanged
};

struct EffectServiceChangedEvent {
    EffectServiceChangeKind kind = EffectServiceChangeKind::Changed;
    QString layerId;
    QString effectId;
};

struct RenderQueueChangedEvent {
    int queueCount = 0;
    int selectedIndex = -1;
    QString reason;
};

enum class RenderQueueServiceChangeKind {
    JobAdded,
    JobRemoved,
    JobUpdated,
    JobStatusChanged,
    JobProgressChanged,
    AllJobsCompleted,
    AllJobsRemoved,
    QueueReordered,
    PreviewFrameReady
};

struct RenderQueueServiceChangedEvent {
    RenderQueueServiceChangeKind kind =
        RenderQueueServiceChangeKind::JobUpdated;
    int index = -1;
    int value = 0;
    int secondaryIndex = -1;
};

struct RenderQueueLogEvent {
    QString message;
    int sourceIndex = -1;
    bool alsoHistory = true;
};

struct ShowEffectInspectorRequested {
};

} // namespace Artifact
