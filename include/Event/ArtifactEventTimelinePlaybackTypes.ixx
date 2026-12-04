module;

export module Artifact.Event.Timeline.Playback.Types;

export namespace Artifact {

struct TimelineSeekRequestedEvent {
    double frame = 0.0;
};
struct TimelineScrubStartedEvent {};
struct TimelineScrubFinishedEvent {};

} // namespace Artifact
