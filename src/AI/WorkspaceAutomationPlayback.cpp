#include "../../include/AI/WorkspaceAutomationPlayback.hpp"
#include <QString>
#include <QVariant>

import Artifact.Composition.Abstract;
import Artifact.Composition.InOutPoints;
import Artifact.Service.Playback;
import Artifact.Service.Audio;
import Artifact.Playback.AudioDiagnostics;
import Utils.Id;
import Frame.Position;
import Frame.Range;
import Frame.Rate;
import Playback.State;
import Utils.Optional;

namespace Artifact::WorkspaceAutomationPlayback {

using namespace ArtifactCore;

QString currentPlaybackCompositionId(bool& available)
{
    auto* playback = ArtifactPlaybackService::instance();
    available = playback != nullptr;
    const auto composition = playback ? playback->currentComposition() : ArtifactCompositionPtr{};
    return composition ? composition->id().toString() : QString{};
}

bool currentPlaybackRate(double& rate)
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return false;
    }
    rate = playback->frameRate().framerate();
    return true;
}

QVariant playbackStart()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return false;
    }
    playback->play();
    return playback->state() == ArtifactCore::PlaybackState::Playing;
}

QVariant playbackPause()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return false;
    }
    playback->pause();
    return playback->state() == ArtifactCore::PlaybackState::Paused;
}

QVariant playbackStop()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return false;
    }
    playback->stop();
    return playback->state() == ArtifactCore::PlaybackState::Stopped;
}

QVariant playbackToggle()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return false;
    }
    const bool wasPlaying = playback->state() == ArtifactCore::PlaybackState::Playing;
    playback->togglePlayPause();
    const auto expected = wasPlaying ? ArtifactCore::PlaybackState::Paused
                                     : ArtifactCore::PlaybackState::Playing;
    return playback->state() == expected;
}

QVariant playbackGetState()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return QStringLiteral("unknown");
    }
    const auto state = playback->state();
    if (state == ArtifactCore::PlaybackState::Playing) {
        return QStringLiteral("playing");
    } else if (state == ArtifactCore::PlaybackState::Paused) {
        return QStringLiteral("paused");
    } else {
        return QStringLiteral("stopped");
    }
}

QVariant playbackGetCurrentFrame()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return 0;
    }
    return static_cast<int>(playback->currentFrame().framePosition());
}

QVariant playbackSetCurrentFrame(int frameNumber)
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback || frameNumber < 0) {
        return false;
    }
    playback->setCurrentFrame(FramePosition(frameNumber));
    return playback->currentFrame().framePosition() == frameNumber;
}

QVariant playbackNextFrame()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return false;
    }
    const auto before = playback->currentFrame();
    playback->goToNextFrame();
    return playback->currentFrame() != before;
}

QVariant playbackPreviousFrame()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return false;
    }
    const auto before = playback->currentFrame();
    playback->goToPreviousFrame();
    return playback->currentFrame() != before;
}

QVariant playbackGoToStart()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return false;
    }
    playback->goToStartFrame();
    return playback->currentFrame() == playback->frameRange().startPosition();
}

QVariant playbackGoToEnd()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return false;
    }
    playback->goToEndFrame();
    return playback->currentFrame() == playback->playableEndFrame();
}

QVariant playbackSetInPoint()
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!playback || !points) {
        return false;
    }
    playback->setInPointAtCurrentFrame();
    const auto applied = points->inPoint();
    return applied.has_value() && applied.value() == playback->currentFrame();
}

QVariant playbackSetOutPoint()
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!playback || !points) {
        return false;
    }
    playback->setOutPointAtCurrentFrame();
    const auto applied = points->outPoint();
    return applied.has_value() && applied.value() == playback->currentFrame();
}

QVariant playbackClearInPoint()
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!points) {
        return false;
    }
    playback->clearInPoint();
    return !points->inPoint().has_value();
}

QVariant playbackClearOutPoint()
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!points) {
        return false;
    }
    playback->clearOutPoint();
    return !points->outPoint().has_value();
}

QVariant playbackClearAllPoints()
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!points) {
        return false;
    }
    playback->clearInOutPoints();
    return !points->inPoint().has_value() && !points->outPoint().has_value();
}

QVariant playbackGoToNextMarker()
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!playback || !points) {
        return false;
    }
    const auto next = points->nextMarker(playback->currentFrame());
    if (!next) {
        return false;
    }
    playback->setCurrentFrame(*next);
    return playback->currentFrame() == *next;
}

QVariant playbackGoToPreviousMarker()
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!playback || !points) {
        return false;
    }
    const auto prev = points->previousMarker(playback->currentFrame());
    if (!prev) {
        return false;
    }
    playback->setCurrentFrame(*prev);
    return playback->currentFrame() == *prev;
}

QVariant playbackGoToNextChapter()
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!playback || !points) {
        return false;
    }
    const auto next = points->nextChapter(playback->currentFrame());
    if (!next) {
        return false;
    }
    playback->setCurrentFrame(*next);
    return playback->currentFrame() == *next;
}

QVariant playbackGoToPreviousChapter()
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!playback || !points) {
        return false;
    }
    const auto prev = points->previousChapter(playback->currentFrame());
    if (!prev) {
        return false;
    }
    playback->setCurrentFrame(*prev);
    return playback->currentFrame() == *prev;
}

QVariant playbackAddMarker(const QString& comment)
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!playback || !points) {
        return false;
    }
    playback->addMarkerAtCurrentFrame(comment);
    return points->getMarkerAt(playback->currentFrame()) != nullptr;
}

QVariant playbackAddChapter(const QString& name)
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!playback || !points) {
        return false;
    }
    playback->addChapterMarkerAtCurrentFrame(name);
    const auto* marker = points->getMarkerAt(playback->currentFrame());
    return marker != nullptr && marker->type() == MarkerType::Chapter;
}

QVariant playbackClearAllMarkers()
{
    auto* playback = ArtifactPlaybackService::instance();
    auto* points = playback ? playback->inOutPoints() : nullptr;
    if (!points) {
        return false;
    }
    playback->clearAllMarkers();
    return points->markerCount() == 0;
}

QVariant playbackGetDuration()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return 0;
    }
    const auto range = playback->frameRange();
    return static_cast<int>(range.endPosition().framePosition());
}

QVariant playbackGetFrameRange()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return QVariantMap();
    }
    const auto range = playback->frameRange();
    return QVariantMap{
        {QStringLiteral("start"), static_cast<int>(range.startPosition().framePosition())},
        {QStringLiteral("end"), static_cast<int>(range.endPosition().framePosition())}
    };
}

QVariant playbackSetFrameRange(int frameStart, int frameEnd)
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback || frameStart < 0 || frameEnd < frameStart) {
        return false;
    }
    playback->setFrameRange(FrameRange(FramePosition(frameStart), FramePosition(frameEnd)));
    const auto applied = playback->frameRange();
    return applied.startPosition().framePosition() == frameStart &&
           applied.endPosition().framePosition() == frameEnd;
}

QVariant playbackGetFrameRate()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return 0.0;
    }
    return static_cast<double>(playback->frameRate().framerate());
}

QVariant playbackGetSpeed()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return 1.0f;
    }
    return playback->playbackSpeed();
}

QVariant playbackSetSpeed(double speed)
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback || !std::isfinite(speed) || speed <= 0.0 ||
        speed > static_cast<double>(std::numeric_limits<float>::max())) {
        return false;
    }
    playback->setPlaybackSpeed(static_cast<float>(speed));
    return playback->playbackSpeed() == static_cast<float>(speed);
}

QVariant playbackGetLooping()
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return false;
    }
    return playback->isLooping();
}

QVariant playbackSetLooping(bool enabled)
{
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback) {
        return false;
    }
    playback->setLooping(enabled);
    return playback->isLooping() == enabled;
}

QVariant getAudioDeClickRanges(const QString& layerId)
{
    auto* audio = ArtifactAudioService::instance();
    return audio ? QVariant(audio->layerDeClickRanges(ArtifactCore::LayerID(layerId)))
                 : QVariantList{};
}

QVariant getAudioDeClickSettings(const QString& layerId)
{
    auto* audio = ArtifactAudioService::instance();
    return audio ? QVariant(audio->layerDeClickSettings(ArtifactCore::LayerID(layerId)))
                 : QVariantMap{};
}

QVariant getAudioLayerTrim(const QString& layerId)
{
    auto* audio = ArtifactAudioService::instance();
    return audio ? QVariant(audio->layerTrim(ArtifactCore::LayerID(layerId)))
                 : QVariantMap{};
}

QVariant getAudioLayerPlaybackRate(const QString& layerId)
{
    auto* audio = ArtifactAudioService::instance();
    return audio ? QVariant(audio->layerPlaybackRate(ArtifactCore::LayerID(layerId)))
                 : QVariant(1.0);
}

QVariant getPlaybackAudioDiagnostics()
{
    const auto diagnostics = ArtifactAudioService::instance()->playbackDiagnostics();
    return QVariantMap{
        {QStringLiteral("deviceOpen"), diagnostics.deviceOpen},
        {QStringLiteral("bufferedFrames"), QVariant::fromValue(diagnostics.bufferedFrames)},
        {QStringLiteral("targetBufferedFrames"), QVariant::fromValue(diagnostics.targetBufferedFrames)},
        {QStringLiteral("openRetryCount"), QVariant::fromValue(diagnostics.openRetryCount)},
        {QStringLiteral("resyncClearCount"), QVariant::fromValue(diagnostics.resyncClearCount)},
        {QStringLiteral("clockCorrectionCount"), QVariant::fromValue(diagnostics.clockCorrectionCount)},
        {QStringLiteral("sampleRate"), diagnostics.sampleRate},
        {QStringLiteral("channelCount"), diagnostics.channelCount},
        {QStringLiteral("underflowCount"), QVariant::fromValue(diagnostics.underflowCount)},
        {QStringLiteral("overflowCount"), QVariant::fromValue(diagnostics.overflowCount)},
        {QStringLiteral("formatMismatchCount"), QVariant::fromValue(diagnostics.formatMismatchCount)},
        {QStringLiteral("leftRmsDb"), diagnostics.leftRmsDb},
        {QStringLiteral("rightRmsDb"), diagnostics.rightRmsDb},
        {QStringLiteral("leftPeakDb"), diagnostics.leftPeakDb},
        {QStringLiteral("rightPeakDb"), diagnostics.rightPeakDb},
        {QStringLiteral("clippingDetected"), diagnostics.clippingDetected},
        {QStringLiteral("clippingThresholdDb"), diagnostics.clippingThresholdDb},
        {QStringLiteral("audioHealthy"), diagnostics.isHealthy()},
        {QStringLiteral("healthReason"), diagnostics.healthReason()}};
}

} // namespace Artifact::WorkspaceAutomationPlayback
