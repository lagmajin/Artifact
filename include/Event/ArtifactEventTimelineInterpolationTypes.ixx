module;

export module Artifact.Event.Timeline.Interpolation.Types;

import Math.Interpolation.Types;

export namespace Artifact {

struct TimelineInterpolationCommandRequestedEvent {
    ArtifactCore::InterpolationType type = ArtifactCore::InterpolationType::Linear;
};

} // namespace Artifact
