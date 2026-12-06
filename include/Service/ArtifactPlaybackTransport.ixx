export module Artifact.Service.PlaybackTransport;

export namespace Artifact {
bool playbackTransportAvailable();
void playCurrentComposition();
void pauseCurrentComposition();
void stopCurrentComposition();
void stepCurrentComposition(bool previous);
} // namespace Artifact
