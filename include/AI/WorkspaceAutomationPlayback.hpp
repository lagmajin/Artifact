#pragma once

#include <QString>
#include <QVariant>

namespace Artifact::WorkspaceAutomationPlayback {

QString currentPlaybackCompositionId(bool& available);
bool currentPlaybackRate(double& rate);
QVariant playbackStart();
QVariant playbackPause();
QVariant playbackStop();
QVariant playbackToggle();
QVariant playbackGetState();
QVariant playbackGetCurrentFrame();
QVariant playbackSetCurrentFrame(int frameNumber);
QVariant playbackNextFrame();
QVariant playbackPreviousFrame();
QVariant playbackGoToStart();
QVariant playbackGoToEnd();
QVariant playbackSetInPoint();
QVariant playbackSetOutPoint();
QVariant playbackClearInPoint();
QVariant playbackClearOutPoint();
QVariant playbackClearAllPoints();
QVariant playbackGoToNextMarker();
QVariant playbackGoToPreviousMarker();
QVariant playbackGoToNextChapter();
QVariant playbackGoToPreviousChapter();
QVariant playbackAddMarker(const QString& comment);
QVariant playbackAddChapter(const QString& name);
QVariant playbackClearAllMarkers();
QVariant playbackGetDuration();
QVariant playbackGetFrameRange();
QVariant playbackSetFrameRange(int frameStart, int frameEnd);
QVariant playbackGetFrameRate();
QVariant playbackGetSpeed();
QVariant playbackSetSpeed(double speed);
QVariant playbackGetLooping();
QVariant playbackSetLooping(bool enabled);
QVariant getAudioDeClickRanges(const QString& layerId);
QVariant getAudioDeClickSettings(const QString& layerId);
QVariant getAudioLayerTrim(const QString& layerId);
QVariant getAudioLayerPlaybackRate(const QString& layerId);
QVariant getPlaybackAudioDiagnostics();

} // namespace Artifact::WorkspaceAutomationPlayback
