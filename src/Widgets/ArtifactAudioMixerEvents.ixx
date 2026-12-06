module;

#include <functional>

export module Artifact.Widgets.AudioMixerEvents;

export namespace Artifact {
class ArtifactAudioMixerEventSubscriptions final {
    class Impl;
    Impl* impl_;

public:
    ArtifactAudioMixerEventSubscriptions();
    ~ArtifactAudioMixerEventSubscriptions();

    ArtifactAudioMixerEventSubscriptions(
        const ArtifactAudioMixerEventSubscriptions&) = delete;
    ArtifactAudioMixerEventSubscriptions& operator=(
        const ArtifactAudioMixerEventSubscriptions&) = delete;

    void subscribePlaybackLevels(std::function<void(float, float)> callback);
    void subscribeRefreshEvents(std::function<void()> callback);
};
} // namespace Artifact
