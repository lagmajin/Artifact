module Artifact.Service.AudioControl;

import Artifact.Service.Audio;

namespace Artifact {
void setAudioMasterVolume(float volume) {
    ArtifactAudioService::instance()->setMasterVolume(volume);
}

void setAudioMasterMuted(bool muted) {
    ArtifactAudioService::instance()->setMasterMuted(muted);
}

void syncAudioServiceToCurrentComposition() {
    ArtifactAudioService::instance()->syncCurrentComposition();
}
} // namespace Artifact
