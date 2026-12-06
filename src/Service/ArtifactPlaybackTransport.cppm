module Artifact.Service.PlaybackTransport;

import Artifact.Service.Playback;

namespace Artifact {
bool playbackTransportAvailable() {
    return ArtifactPlaybackService::instance() != nullptr;
}

void playCurrentComposition() {
    if (auto* service = ArtifactPlaybackService::instance()) service->play();
}

void pauseCurrentComposition() {
    if (auto* service = ArtifactPlaybackService::instance()) service->pause();
}

void stopCurrentComposition() {
    if (auto* service = ArtifactPlaybackService::instance()) service->stop();
}
void stepCurrentComposition(bool previous) {
    if (auto* service = ArtifactPlaybackService::instance()) {
        if (previous) service->goToPreviousFrame();
        else service->goToNextFrame();
    }
}
} // namespace Artifact
