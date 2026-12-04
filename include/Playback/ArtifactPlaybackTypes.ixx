export module Artifact.Playback.Types;

export namespace Artifact {

enum class PlaybackRangeMode {
    All,
    WorkArea,
    Selection
};

enum class PlaybackSkipMode {
    None,
    Skip1,
    Skip3
};

} // namespace Artifact
