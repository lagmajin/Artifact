module;
#include <cstdint>
#include <QString>

export module Artifact.Event.Project.Composition.Types;

export namespace Artifact {

struct CompositionCreatedEvent {
    QString compositionId;
    QString compositionName;
};
struct CreateCompositionRequestedEvent {};
struct CompositionRemovedEvent {
    QString compositionId;
};
struct CompositionChangedEvent {
    QString compositionId;
    // Monotonically increasing content revision. Consumers that cache a
    // composition frame can use this directly in their cache key.
    uint64_t revision = 0;
};
struct CompositionNoteChangedEvent {
    QString compositionId;
    QString note;
};
struct CurrentCompositionChangedEvent {
    QString compositionId;
};
struct CompositionThumbnailUpdatedEvent {
    QString compositionId;
};

} // namespace Artifact
