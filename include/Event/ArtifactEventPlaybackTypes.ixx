module;
#include <QString>

export module Artifact.Event.Playback.Types;

export import Artifact.Playback.Types;
export import Playback.State;

export namespace Artifact {

struct FrameChangedEvent {
    QString compositionId;
    qint64 frame = 0;
};

struct PlaybackStateChangedEvent {
    ArtifactCore::PlaybackState state = ArtifactCore::PlaybackState::Stopped;
};

struct PlaybackSpeedChangedEvent {
    float speed = 1.0f;
};

struct PreviewQualityPresetChangedEvent {
    int preset = 1;
};

struct PlaybackLoopingChangedEvent {
    bool loop = false;
};

struct PlaybackFrameRangeChangedEvent {
    qint64 startFrame = 0;
    qint64 endFrame = 0;
};

struct PlaybackInOutPointsChangedEvent {
    bool hasInPoint = false;
    bool hasOutPoint = false;
};

struct PlaybackCompositionChangedEvent {
    QString compositionId;
};

struct PlaybackShortcutExecutedEvent {
    QString actionId;
};

struct PlaybackRamPreviewStateChangedEvent {
    bool enabled = false;
    qint64 startFrame = 0;
    qint64 endFrame = 0;
};

struct PlaybackRamPreviewStatsChangedEvent {
    float hitRate = 0.0f;
    int cachedFrameCount = 0;
};

struct AudioLevelChangedEvent {
    float leftRms = 0.0f;
    float rightRms = 0.0f;
    float leftPeak = 0.0f;
    float rightPeak = 0.0f;
};

struct WorkAreaChangedEvent {
    QString compositionId;
    qint64 startFrame = 0;
    qint64 endFrame = 0;
};

struct PlaybackRangeModeChangedEvent {
    PlaybackRangeMode mode;
};

struct PlaybackSkipModeChangedEvent {
    PlaybackSkipMode mode;
};

} // namespace Artifact
