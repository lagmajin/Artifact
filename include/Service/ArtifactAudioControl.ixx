export module Artifact.Service.AudioControl;

export namespace Artifact {
void setAudioMasterVolume(float volume);
void setAudioMasterMuted(bool muted);
void syncAudioServiceToCurrentComposition();
} // namespace Artifact
