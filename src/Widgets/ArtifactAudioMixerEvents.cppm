module;

#include <utility>
#include <functional>

module Artifact.Widgets.AudioMixerEvents;

import Event.Bus;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Playback.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Project.Composition.Types;

namespace Artifact {
class ArtifactAudioMixerEventSubscriptions::Impl {
public:
    ArtifactCore::EventBus eventBus = ArtifactCore::globalEventBus();
    ArtifactCore::EventBus::Subscription playbackLevelsSubscription;
    ArtifactCore::EventBus::Subscription projectChangedSubscription;
    ArtifactCore::EventBus::Subscription compositionChangedSubscription;
    ArtifactCore::EventBus::Subscription layerChangedSubscription;
};

ArtifactAudioMixerEventSubscriptions::ArtifactAudioMixerEventSubscriptions()
    : impl_(new Impl()) {}

ArtifactAudioMixerEventSubscriptions::~ArtifactAudioMixerEventSubscriptions() {
    delete impl_;
    impl_ = nullptr;
}

void ArtifactAudioMixerEventSubscriptions::subscribePlaybackLevels(
    std::function<void(float, float)> callback) {
    if (!impl_ || !callback) return;
    impl_->playbackLevelsSubscription =
        impl_->eventBus.subscribe<AudioLevelChangedEvent>(
            [callback = std::move(callback)](const AudioLevelChangedEvent& event) {
                callback(event.leftRms, event.rightRms);
            });
}

void ArtifactAudioMixerEventSubscriptions::subscribeRefreshEvents(
    std::function<void()> callback) {
    if (!impl_ || !callback) return;
    impl_->projectChangedSubscription =
        impl_->eventBus.subscribe<ProjectChangedEvent>(
            [callback](const ProjectChangedEvent&) { callback(); });
    impl_->compositionChangedSubscription =
        impl_->eventBus.subscribe<CurrentCompositionChangedEvent>(
            [callback](const CurrentCompositionChangedEvent&) { callback(); });
    impl_->layerChangedSubscription = impl_->eventBus.subscribe<LayerChangedEvent>(
        [callback](const LayerChangedEvent& event) {
            if (event.changeType == LayerChangedEvent::ChangeType::FrameReady) {
                return;
            }
            callback();
        });
}
} // namespace Artifact
