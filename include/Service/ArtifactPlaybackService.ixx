module;
#include <functional>

#include <QObject>
#include <QImage>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <vector>
#include <wobjectdefs.h>

export module Artifact.Service.Playback;

import Frame.Position;
import Frame.Rate;
import Frame.Range;
import Frame.Debug;
import Image.UploadConversion;
import Image.ImageF32x4_RGBA;
import Memory.SharedPtr;
import Playback.State;
import Artifact.Composition.PlaybackController;
import Artifact.Composition.Abstract;
import Artifact.Playback.AudioDiagnostics;
import Artifact.Composition.InOutPoints;
import Artifact.Playback.Types;
import Utils.Optional;
import Utils.Id;

export namespace Artifact {

using namespace ArtifactCore;

struct ArtifactRamPreviewFrameCacheState {
  bool requested = false;
  bool ready = false;
  bool failed = false;
  bool inRam = false;
  bool onDisk = false;
  bool imageAvailable = false;
  bool playable = false;
  QString reason;
  QString compositionId;
  uint64_t compositionRevision = 0;
  QStringList layerIds;
  QStringList effectIds;
};

struct ArtifactRamPreviewSummary {
  bool enabled = false;
  FrameRange range{FramePosition(0), FramePosition(0)};
  int requestedFrames = 0;
  int readyFrames = 0;
  int playableFrames = 0;
  int readyMissingImageFrames = 0;
  int failedFrames = 0;
  int inRamFrames = 0;
  int onDiskFrames = 0;
  int rangeFrames = 0;
  float buildRangeProgress = 0.0f;
  int buildQueuePendingFrames = 0;
  int64_t buildQueueNextFrame = -1;
  bool buildQueueActive = false;
  bool buildRangeReady = false;
  bool playbackFallbackWhilePlaying = false;
  uint64_t buildQueueGeneration = 0;
  QString buildQueueReason;
  QString currentPriorityBand;
  QString currentPriorityReason;
  float hitRate = 0.0f;
};

// Retains prepared upload bytes across RAM-preview cache eviction or replacement.
// The payload owns no QObject and can be handed to bounded render work.
struct ArtifactRamPreviewFrameUploadSnapshot final {
  ArtifactCore::SharedPtr<const ArtifactCore::ImageUploadBuffer> upload;
  std::uint64_t contentRevision = 0;
  int width = 0;
  int height = 0;
};

struct ArtifactRamPreviewPriorityState {
  bool inCompositionRange = false;
  bool inWorkArea = false;
  bool currentFrame = false;
  bool pendingBuild = false;
  bool nextQueued = false;
  bool playing = false;
  bool reverse = false;
  int distanceFromCurrent = 0;
  QString band;
};

QString ramPreviewStatusNote(const ArtifactRamPreviewFrameCacheState &state);

QString ramPreviewNotReadyReason(const ArtifactRamPreviewFrameCacheState &state);

QString ramPreviewPriorityNote(const ArtifactRamPreviewPriorityState &state);

QString ramPreviewPriorityReason(const ArtifactRamPreviewPriorityState &state);

class ArtifactPlaybackService : public QObject {
  W_OBJECT(ArtifactPlaybackService)
private:
  class Impl;
  Impl *impl_;
  void syncWorkAreaAfterUndo(const ArtifactCompositionPtr &composition);

public:
  explicit ArtifactPlaybackService(QObject *parent = nullptr);
  ~ArtifactPlaybackService();

  static ArtifactPlaybackService *instance();

  // Playback control for current composition
  void play();
  void pause();
  void stop();
  void waitForStop();
  void togglePlayPause();
  void playFromFrame(const FramePosition &position);
  void pauseAndGoToFrame(const FramePosition &position);
  void shuttleForward();
  void shuttleReverse();
  void shuttleStop();

  // Frame navigation
  void goToFrame(const FramePosition &position);
  void goToNextFrame();
  void goToPreviousFrame();
  void goToStartFrame();
  void goToEndFrame();

  // State queries
  bool isPlaying() const;
  bool isPaused() const;
  bool isStopped() const;
  PlaybackState state() const;

  // Frame position
  FramePosition currentFrame() const;
  FrameRange playableRange() const;
  FramePosition playableEndFrame() const;
  void setCurrentFrame(const FramePosition &position);

  // Frame range
  FrameRange frameRange() const;
  void setFrameRange(const FrameRange &range);

  // Frame rate
  FrameRate frameRate() const;
  void setFrameRate(const FrameRate &rate);
  void setWorkAreaStartAtCurrentFrame();
  void setWorkAreaEndAtCurrentFrame();
  void moveWorkAreaToCurrentFrame();
  bool setWorkAreaRange(const ArtifactCompositionPtr &composition,
                        const FrameRange &range);

  // Playback speed
  float playbackSpeed() const;
  void setPlaybackSpeed(float speed);

  // Loop settings
  bool isLooping() const;
  void setLooping(bool loop);
  void setPingPong(bool enabled);
  bool isPingPong() const;

  // Playback Range Mode
  void setPlaybackRangeMode(PlaybackRangeMode mode);
  PlaybackRangeMode playbackRangeMode() const;

  void setPlaybackSkipMode(PlaybackSkipMode mode);
  PlaybackSkipMode playbackSkipMode() const;

  // Audio clock provider (allow external modules to supply a clock)
  void setAudioClockProvider(const std::function<double()> &provider);
  void setAudioMasterVolume(float volume);
  void setAudioMasterMuted(bool muted);
  ArtifactPlaybackAudioDiagnostics audioDiagnostics() const;
  void setAudioOutputDeviceName(const QString &deviceName);
  QString audioOutputDeviceName() const;
  // Use forward declaration to avoid importing AudioClockProvider header here
  void setPlaybackClockProvider(const std::function<double()> &provider);

  // Composition management
  void setCurrentComposition(ArtifactCompositionPtr composition);
  ArtifactCompositionPtr currentComposition() const;
  ArtifactCore::FrameDebugSnapshot frameDebugSnapshot() const;
  double audioOffsetSeconds() const;
  std::int64_t droppedFrameCount() const;
  std::int64_t lastObservedPresentedFrame() const;
  std::int64_t observedPresentedFrameCount() const;
  void recordPresentedFrame(int64_t frame);

  // In/Out Points
  void setInOutPoints(ArtifactInOutPoints *inOutPoints);
  ArtifactInOutPoints *inOutPoints() const;
  ArtifactCore::Optional<FramePosition> inPoint() const;
  ArtifactCore::Optional<FramePosition> outPoint() const;
  bool hasInPoint() const;
  bool hasOutPoint() const;
  void setInPointAtCurrentFrame();
  void setOutPointAtCurrentFrame();
  void clearInPoint();
  void clearOutPoint();
  void clearInOutPoints();
  void goToInPoint();
  void goToOutPoint();
  void addMarkerAtCurrentFrame(const QString &comment = QString());
  void addChapterMarkerAtCurrentFrame(const QString &name = QString());
  void deleteMarkerAtCurrentFrame();
  void clearAllMarkers();
  void editMarkerCommentAt(const FramePosition &frame, const QString &comment);
  void moveMarkerAt(const FramePosition &fromFrame, const FramePosition &toFrame);
  void editMarkerAt(const FramePosition &frame, const QString &comment,
                    const QString &webLink, const QStringList &tags,
                    const QString &colorHex);
  void addLayerMarkerAt(const ArtifactCore::LayerID &layerId,
                        const FramePosition &frame, const QString &comment);
  void editLayerMarkerAt(const ArtifactCore::LayerID &layerId,
                         const FramePosition &frame, const QString &comment,
                         const QString &webLink, const QStringList &tags,
                         const QString &colorHex);
  void moveLayerMarkerAt(const ArtifactCore::LayerID &layerId,
                         const FramePosition &fromFrame,
                         const FramePosition &toFrame);

  // RAM preview cache
  void setRamPreviewEnabled(bool enabled);
  bool isRamPreviewEnabled() const;
  void setDiskPreviewCacheEnabled(bool enabled);
  bool isDiskPreviewCacheEnabled() const;
  void setDiskPreviewCacheBudgetMB(int megabytes);
  void setRamPreviewRadius(int frames);
  int ramPreviewRadius() const;
  void setRamPreviewRange(const FrameRange &range);
  FrameRange ramPreviewRange() const;
  void clearRamPreviewCache();
  void invalidateRamPreviewCache(const QString &reason = {});
  // Removes only a frame interval from the current composition preview. This
  // is the v2 path for layer/effect edits whose temporal span is known.
  void invalidateRamPreviewRange(const FrameRange &range,
                                 const QString &reason = {});
  void prewarmRamPreviewAroundCurrentFrame();
  void requestRamPreviewBuild(const FrameRange &range,
                              const QString &reason = {});
  void cancelRamPreviewBuild(const QString &reason = {});
  void setRamPreviewPlaybackFallbackWhilePlaying(bool enabled);
  bool ramPreviewPlaybackFallbackWhilePlaying() const;
  float ramPreviewHitRate() const;
  int ramPreviewCachedFrameCount() const; // Updated to improve performance
  int ramPreviewRequestedFrameCount() const;
  int ramPreviewReadyFrameCountInRange() const;
  int ramPreviewFailedFrameCountInRange() const;
  int ramPreviewDiskFrameCountInRange() const;
  std::vector<bool> ramPreviewCacheBitmap() const;
  ArtifactRamPreviewFrameCacheState ramPreviewFrameState(int64_t frame) const;
  ArtifactRamPreviewPriorityState ramPreviewPriorityState(int64_t frame) const;
  QString ramPreviewPriorityReason(int64_t frame) const;
  ArtifactRamPreviewSummary ramPreviewSummary() const;
  bool isRamPreviewFramePendingBuild(int64_t frame) const;
  void deferRamPreviewBuildFrame(int64_t frame,
                                 const QString &reason = {});
  int64_t nextRamPreviewBuildFrame() const;
  bool tryGetRamPreviewFrameImage(int64_t frame,
                                  ArtifactCore::ImageF32x4_RGBA &outImage) const;
  // Owner-thread synchronous draw only. The pointer expires on cache mutation;
  // do not retain it, pump events, or pass it to background work.
  const ArtifactCore::ImageF32x4_RGBA *borrowRamPreviewFrameImage(int64_t frame) const;
  const ArtifactCore::ImageUploadBuffer *borrowRamPreviewFrameUpload(
      int64_t frame, std::uint64_t &contentRevision) const;
  // Captured on the service thread; the shared immutable upload remains valid
  // after the cache entry is evicted or replaced.
  ArtifactRamPreviewFrameUploadSnapshot pinRamPreviewFrameUpload(
      int64_t frame) const;
  // UI thumbnail boundary: sample into caller-owned, pre-sized storage.
  // Does not copy or resize the full-resolution cached frame.
  bool sampleRamPreviewThumbnail(int64_t frame,
                                ArtifactCore::ImageF32x4_RGBA &thumbnail) const;
  void markRamPreviewFrameRequested(int64_t frame, const QString &reason = {});
  void markRamPreviewFrameReady(int64_t frame);
  bool storeRamPreviewFrameImage(int64_t frame,
                                 const QImage &image,
                                 const QString &reason = {},
                                 bool persistToDisk = true);
  bool storeRamPreviewFrameImage(int64_t frame,
                                 const ArtifactCore::ImageF32x4_RGBA &image,
                                 const QString &reason = {},
                                 bool persistToDisk = true);
  bool storeCompositionPreviewFrameImage(int64_t frame,
                                         const QImage &image,
                                         const QString &compositionId,
                                         int previewDownsample,
                                         int effectiveDownsample,
                                         const QString &renderPath,
                                         const QString &reason = {},
                                         bool persistToDisk = true);
  bool storeCompositionPreviewFrameImage(int64_t frame,
                                         const ArtifactCore::ImageF32x4_RGBA &image,
                                         const QString &compositionId,
                                         int previewDownsample,
                                         int effectiveDownsample,
                                         const QString &renderPath,
                                         const QString &reason = {},
                                         bool persistToDisk = true);
  void markRamPreviewFrameFailed(int64_t frame, const QString &reason);
  void markRamPreviewFrameOnDisk(int64_t frame, bool onDisk = true);
  void clearRamPreviewFrameFailure(int64_t frame);

  // Marker navigation
  void goToNextMarker();
  void goToPreviousMarker();
  void goToNextChapter();
  void goToPreviousChapter();

  // Internal access for debugging
  ArtifactCompositionPlaybackController *controller() const;

public: // signals
};

} // namespace Artifact

W_REGISTER_ARGTYPE(Artifact::PlaybackRangeMode)
W_REGISTER_ARGTYPE(Artifact::PlaybackSkipMode)
