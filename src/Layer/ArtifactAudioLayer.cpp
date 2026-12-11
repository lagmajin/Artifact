module;
#include <utility>
#include <algorithm>
#include <cmath>
#include <mutex>

#include <QDebug>
#include <QJsonObject>
#include <QVariant>
#include <QUuid>
#include <cstdint>
#include <vector>

module Artifact.Layer.Audio;

import ArtifactCore.Utils.PerformanceProfiler;
import Audio.Panner;
import Memory.SharedPtr;

import Property.Abstract;
import Property.Group;
import Audio.LipSyncTrack;
import Audio.SimpleWav;
import Time.TimeRemap;
import Artifact.Audio.Waveform;
import Artifact.Layer.Switch;
import Artifact.Composition.Abstract;
import Asset.Manager;
import AssetType;
import EnvironmentVariable.Expansion;
import Time.Rational;

namespace Artifact
{

  class ArtifactAudioLayer::Impl
  {
  public:
   float volume_ = 1.0f;
   float clipGainDb_ = 0.0f;
   float fadeInSeconds_ = 0.0f;
   float fadeOutSeconds_ = 0.0f;
   int fadeInCurve_ = 0;   // 0=Linear, 1=Exponential, 2=Logarithmic, 3=S-curve
   int fadeOutCurve_ = 0;
   float trimInSeconds_ = 0.0f;
   float trimOutSeconds_ = 0.0f;
   float playbackRate_ = 1.0f;
   bool reversed_ = false;
   bool loopEnabled_ = false;
   float loopCrossfadeSeconds_ = 0.0f;
   bool preservePitch_ = false;
   float pitchShiftSemitones_ = 0.0f;
   // Cached pitch-preserved stretch of the trimmed window at the source
   // rate. Invalidated whenever any stretch input changes; the cache key
   // below carries the full input fingerprint.
   struct StretchedWindowCache {
     qint64 winStartSample = -1;
     qint64 winEndSample = -1;
     int sourceSampleRate = 0;
     int sourceChannels = 0;
     float playbackRate = 1.0f;
     bool reversed = false;
     float pitchShiftSemitones = 0.0f;
     QVector<float> samples;  // interleaved, source rate/channels
     qint64 frameCount = 0;
   };
   mutable StretchedWindowCache stretchedWindowCache_;
   mutable std::mutex stretchedWindowMutex_;
   std::vector<std::pair<qint64, qint64>> deClickRanges_;
   std::uint64_t deClickRevision_ = 0;
   float deClickThresholdDb_ = -20.0f;
   qint64 deClickMaxClickSamples_ = 64;
   float pan_ = 0.0f;
   bool muted_ = false;
    QString sourcePath_;
    QUuid sourceAssetId_;
    std::uint64_t cachedSourceVersion_ = 0;
    ArtifactCore::SimpleWav wav_;
    SharedPtr<QVector<float>> sharedPcm_;
    int sourceSampleRate_ = 0;
    int sourceChannelCount_ = 0;
    bool isLoaded_ = false;

    double duration_ = 0.0;
    qint64 totalFrames_ = 0;

   // 最終デコード結果のキャッシュ（シークバック・ループ時にリサンプリングを回避）
    struct ResampledCache {
        qint64 startSample = -1;
        int sampleRate = 0;
        float volume = 1.0f;
        float clipGainDb = 0.0f;
        float fadeInSeconds = 0.0f;
        float fadeOutSeconds = 0.0f;
        int fadeInCurve = 0;
        int fadeOutCurve = 0;
        float trimInSeconds = 0.0f;
        float trimOutSeconds = 0.0f;
        float playbackRate = 1.0f;
        bool reversed = false;
        bool loopEnabled = false;
        float loopCrossfadeSeconds = 0.0f;
        bool preservePitch = false;
        float pitchShiftSemitones = 0.0f;
        std::uint64_t deClickRevision = 0;
        float deClickThresholdDb = -20.0f;
        qint64 deClickMaxClickSamples = 64;
        float pan = 0.0f;
        ArtifactCore::AudioSegment segment;
    };
   ResampledCache resampledCache_;
   // Guards resampledCache_: getAudio is called from the playback audio
   // path, scrub/UI and render-queue workers concurrently. Critical
   // sections are short (cache probe + memcpy), so a plain mutex is safe
   // for the pull-based audio path.
   mutable std::mutex resampledCacheMutex_;

   void resetResampledCache()
   {
     std::lock_guard<std::mutex> lock(resampledCacheMutex_);
     resampledCache_ = ResampledCache{};
   }

   const QVector<float>& pcm() const
   {
     static const QVector<float> empty;
     return sharedPcm_ ? *sharedPcm_ : empty;
   }

   bool refreshSourceVersionIfNeeded()
   {
     if (sourceAssetId_.isNull()) {
       return false;
     }
     const auto currentVersion = ArtifactCore::AssetManager::instance().sourceVersion(
         sourceAssetId_);
     if (currentVersion == 0 || cachedSourceVersion_ == 0) {
       cachedSourceVersion_ = currentVersion;
       return false;
     }
     if (currentVersion == cachedSourceVersion_) {
       return false;
     }

      cachedSourceVersion_ = currentVersion;
      resetResampledCache();
      if (sourcePath_.isEmpty() || !wav_.loadFromFile(sourcePath_)) {
       sharedPcm_.reset();
       isLoaded_ = false;
       return true;
     }

     sharedPcm_ = ArtifactCore::staticPointerCast<QVector<float>>(
         ArtifactCore::AssetManager::instance().decodedPayload(
             sourceAssetId_, currentVersion, QStringLiteral("audio.pcm.f32")));
     if (!sharedPcm_) {
       sharedPcm_ = ArtifactCore::makeShared<QVector<float>>(wav_.getAudioData());
       sharedPcm_ = ArtifactCore::staticPointerCast<QVector<float>>(
           ArtifactCore::AssetManager::instance().publishDecodedPayload(
               sourceAssetId_, currentVersion, QStringLiteral("audio.pcm.f32"),
               sharedPcm_));
     }
     sourceSampleRate_ = wav_.sampleRate();
     sourceChannelCount_ = std::max(1, wav_.channelCount());
     totalFrames_ = wav_.frameCount();
     duration_ = sourceSampleRate_ > 0
                     ? static_cast<double>(totalFrames_) / sourceSampleRate_
                     : 0.0;
     isLoaded_ = totalFrames_ > 0 && sharedPcm_ && !sharedPcm_->isEmpty();
     return true;
   }

   Impl() = default;
   ~Impl() = default;
  };

ArtifactAudioLayer::ArtifactAudioLayer() : impl_(new Impl())
{
}

ArtifactAudioLayer::~ArtifactAudioLayer()
{
  ArtifactCore::AssetManager::instance().releaseSource(impl_->sourceAssetId_);
  delete impl_;
}

void ArtifactAudioLayer::setVolume(float volume)
{
  impl_->volume_ = std::isfinite(volume) ? std::clamp(volume, 0.0f, 2.0f) : 1.0f;
  Q_EMIT changed();
}

float ArtifactAudioLayer::volume() const
{
  return impl_->volume_;
}

void ArtifactAudioLayer::setClipGainDb(float gainDb)
{
  impl_->clipGainDb_ = std::isfinite(gainDb) ? std::clamp(gainDb, -60.0f, 12.0f) : 0.0f;
  Q_EMIT changed();
}

float ArtifactAudioLayer::clipGainDb() const
{
  return impl_->clipGainDb_;
}

void ArtifactAudioLayer::setFadeInSeconds(float seconds)
{
  impl_->fadeInSeconds_ = std::isfinite(seconds) ? std::max(0.0f, seconds) : 0.0f;
  Q_EMIT changed();
}

float ArtifactAudioLayer::fadeInSeconds() const
{
  return impl_->fadeInSeconds_;
}

void ArtifactAudioLayer::setFadeOutSeconds(float seconds)
{
  impl_->fadeOutSeconds_ = std::isfinite(seconds) ? std::max(0.0f, seconds) : 0.0f;
  Q_EMIT changed();
}

float ArtifactAudioLayer::fadeOutSeconds() const
{
  return impl_->fadeOutSeconds_;
}

void ArtifactAudioLayer::setFadeInCurve(int curve)
{
  const int clamped = std::clamp(curve, 0, 3);
  if (impl_->fadeInCurve_ == clamped) return;
  impl_->fadeInCurve_ = clamped;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

int ArtifactAudioLayer::fadeInCurve() const { return impl_->fadeInCurve_; }

void ArtifactAudioLayer::setFadeOutCurve(int curve)
{
  const int clamped = std::clamp(curve, 0, 3);
  if (impl_->fadeOutCurve_ == clamped) return;
  impl_->fadeOutCurve_ = clamped;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

int ArtifactAudioLayer::fadeOutCurve() const { return impl_->fadeOutCurve_; }

void ArtifactAudioLayer::setTrimInSeconds(float seconds)
{
  const float clamped = std::isfinite(seconds)
      ? std::max(0.0f, seconds) : 0.0f;
  if (impl_->trimInSeconds_ == clamped) return;
  impl_->trimInSeconds_ = clamped;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

float ArtifactAudioLayer::trimInSeconds() const { return impl_->trimInSeconds_; }

void ArtifactAudioLayer::setTrimOutSeconds(float seconds)
{
  const float clamped = std::isfinite(seconds)
      ? std::max(0.0f, seconds) : 0.0f;
  if (impl_->trimOutSeconds_ == clamped) return;
  impl_->trimOutSeconds_ = clamped;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

float ArtifactAudioLayer::trimOutSeconds() const { return impl_->trimOutSeconds_; }

void ArtifactAudioLayer::setPlaybackRate(float rate)
{
  const float clamped = std::isfinite(rate)
      ? std::clamp(rate, 0.1f, 8.0f) : 1.0f;
  if (impl_->playbackRate_ == clamped) return;
  impl_->playbackRate_ = clamped;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

float ArtifactAudioLayer::playbackRate() const { return impl_->playbackRate_; }

void ArtifactAudioLayer::setReversed(bool reversed)
{
  if (impl_->reversed_ == reversed) return;
  impl_->reversed_ = reversed;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

bool ArtifactAudioLayer::isReversed() const { return impl_->reversed_; }

void ArtifactAudioLayer::setLoopEnabled(bool enabled)
{
  if (impl_->loopEnabled_ == enabled) return;
  impl_->loopEnabled_ = enabled;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

bool ArtifactAudioLayer::isLoopEnabled() const { return impl_->loopEnabled_; }

void ArtifactAudioLayer::setLoopCrossfadeSeconds(float seconds)
{
  const float clamped = std::isfinite(seconds)
      ? std::clamp(seconds, 0.0f, 3600.0f) : 0.0f;
  if (impl_->loopCrossfadeSeconds_ == clamped) return;
  impl_->loopCrossfadeSeconds_ = clamped;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

float ArtifactAudioLayer::loopCrossfadeSeconds() const
{
  return impl_->loopCrossfadeSeconds_;
}

void ArtifactAudioLayer::setPreservePitch(bool preserve)
{
  if (impl_->preservePitch_ == preserve) return;
  impl_->preservePitch_ = preserve;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

bool ArtifactAudioLayer::isPreservePitch() const { return impl_->preservePitch_; }

void ArtifactAudioLayer::setPitchShiftSemitones(float semitones)
{
  const float clamped = std::isfinite(semitones)
      ? std::clamp(semitones, -24.0f, 24.0f) : 0.0f;
  if (impl_->pitchShiftSemitones_ == clamped) return;
  impl_->pitchShiftSemitones_ = clamped;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

float ArtifactAudioLayer::pitchShiftSemitones() const
{
  return impl_->pitchShiftSemitones_;
}

void ArtifactAudioLayer::addDeClickRange(qint64 startSample, qint64 endSample)
{
  const qint64 start = std::max<qint64>(0, std::min(startSample, endSample));
  const qint64 end = std::max<qint64>(start, std::max(startSample, endSample));
  if (end <= start) return;
  impl_->deClickRanges_.emplace_back(start, end);
  std::sort(impl_->deClickRanges_.begin(), impl_->deClickRanges_.end());
  std::vector<std::pair<qint64, qint64>> merged;
  merged.reserve(impl_->deClickRanges_.size());
  for (const auto& range : impl_->deClickRanges_) {
    if (!merged.empty() && range.first <= merged.back().second) {
      merged.back().second = std::max(merged.back().second, range.second);
    } else {
      merged.push_back(range);
    }
  }
  impl_->deClickRanges_ = std::move(merged);
  ++impl_->deClickRevision_;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

void ArtifactAudioLayer::clearDeClickRanges()
{
  if (impl_->deClickRanges_.empty()) return;
  impl_->deClickRanges_.clear();
  ++impl_->deClickRevision_;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

void ArtifactAudioLayer::setDeClickRanges(
    const std::vector<std::pair<qint64, qint64>>& ranges)
{
  std::vector<std::pair<qint64, qint64>> normalized;
  normalized.reserve(ranges.size());
  for (const auto& range : ranges) {
    const qint64 start = std::max<qint64>(0, std::min(range.first, range.second));
    const qint64 end = std::max<qint64>(start, std::max(range.first, range.second));
    if (end > start) {
      normalized.emplace_back(start, end);
    }
  }
  std::sort(normalized.begin(), normalized.end());
  std::vector<std::pair<qint64, qint64>> merged;
  merged.reserve(normalized.size());
  for (const auto& range : normalized) {
    if (!merged.empty() && range.first <= merged.back().second) {
      merged.back().second = std::max(merged.back().second, range.second);
    } else {
      merged.push_back(range);
    }
  }
  if (impl_->deClickRanges_ == merged) return;
  impl_->deClickRanges_ = std::move(merged);
  ++impl_->deClickRevision_;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

int ArtifactAudioLayer::deClickRangeCount() const
{
  return static_cast<int>(impl_->deClickRanges_.size());
}

std::vector<std::pair<qint64, qint64>> ArtifactAudioLayer::deClickRanges() const
{
  return impl_->deClickRanges_;
}

void ArtifactAudioLayer::setDeClickThresholdDb(float thresholdDb)
{
  impl_->deClickThresholdDb_ = std::isfinite(thresholdDb)
      ? std::clamp(thresholdDb, -80.0f, 0.0f) : -20.0f;
  ++impl_->deClickRevision_;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

float ArtifactAudioLayer::deClickThresholdDb() const
{
  return impl_->deClickThresholdDb_;
}

void ArtifactAudioLayer::setDeClickMaxClickSamples(qint64 samples)
{
  impl_->deClickMaxClickSamples_ = std::clamp<qint64>(samples, 1, 4096);
  ++impl_->deClickRevision_;
  impl_->resetResampledCache();
  Q_EMIT changed();
}

qint64 ArtifactAudioLayer::deClickMaxClickSamples() const
{
  return impl_->deClickMaxClickSamples_;
}

void ArtifactAudioLayer::setPan(float pan)
{
  impl_->pan_ = std::isfinite(pan) ? std::clamp(pan, -1.0f, 1.0f) : 0.0f;
  Q_EMIT changed();
}

float ArtifactAudioLayer::pan() const
{
  return impl_->pan_;
}

bool ArtifactAudioLayer::isMuted() const
{
  return impl_->muted_;
}

void ArtifactAudioLayer::mute()
{
  setMuted(!impl_->muted_);
}

void ArtifactAudioLayer::setMuted(bool muted)
{
  if (impl_->muted_ == muted) return;
  impl_->muted_ = muted;
  Q_EMIT changed();
}

bool ArtifactAudioLayer::loadFromPath(const QString& path)
{
  // テンプレート ($VAR 等) はメンバ保持し、ファイル IO のみ展開結果を使う。
  const QString templatePath = path.trimmed();
  QString trimmed = templatePath;
  if (containsExpansionMarker(trimmed)) {
      ExpansionContext expansionContext;
      trimmed = expandTokens(trimmed, expansionContext);
  }
  if (templatePath.isEmpty()) {
    ArtifactCore::AssetManager::instance().releaseSource(impl_->sourceAssetId_);
    impl_->sourceAssetId_ = QUuid{};
    impl_->cachedSourceVersion_ = 0;
    impl_->isLoaded_ = false;
    impl_->sourcePath_.clear();
    impl_->sharedPcm_.reset();
    impl_->sourceSampleRate_ = 0;
    impl_->sourceChannelCount_ = 0;
    impl_->totalFrames_ = 0;
    impl_->duration_ = 0.0;
    impl_->deClickRanges_.clear();
    ++impl_->deClickRevision_;
    impl_->resetResampledCache();
    Q_EMIT changed();
    return false;
  }

  if (!impl_->wav_.loadFromFile(trimmed)) {
    ArtifactCore::AssetManager::instance().releaseSource(impl_->sourceAssetId_);
    impl_->sourceAssetId_ = QUuid{};
    impl_->cachedSourceVersion_ = 0;
    impl_->isLoaded_ = false;
    impl_->sourcePath_ = templatePath;
    impl_->sharedPcm_.reset();
    impl_->sourceSampleRate_ = 0;
    impl_->sourceChannelCount_ = 0;
    impl_->totalFrames_ = 0;
    impl_->duration_ = 0.0;
    impl_->deClickRanges_.clear();
    ++impl_->deClickRevision_;
    impl_->resetResampledCache();
    qWarning() << "[AudioLayer] load failed path=" << trimmed;
    Q_EMIT changed();
    return false;
  }

   const QUuid nextAssetId = ArtifactCore::AssetManager::instance().acquireSource(
       trimmed, ArtifactCore::AssetType::Audio);
   if (nextAssetId.isNull()) {
     ArtifactCore::AssetManager::instance().releaseSource(impl_->sourceAssetId_);
     impl_->sourceAssetId_ = QUuid{};
     impl_->cachedSourceVersion_ = 0;
     impl_->isLoaded_ = false;
     impl_->sourcePath_ = templatePath;
     impl_->sharedPcm_.reset();
     impl_->sourceSampleRate_ = 0;
     impl_->sourceChannelCount_ = 0;
     impl_->totalFrames_ = 0;
     impl_->duration_ = 0.0;
     impl_->deClickRanges_.clear();
     ++impl_->deClickRevision_;
     impl_->resetResampledCache();
     Q_EMIT changed();
     return false;
   }
   ArtifactCore::AssetManager::instance().releaseSource(impl_->sourceAssetId_);
   impl_->sourceAssetId_ = nextAssetId;
   impl_->cachedSourceVersion_ = ArtifactCore::AssetManager::instance().sourceVersion(nextAssetId);

   impl_->sourcePath_ = templatePath;
   const auto sourceVersion = ArtifactCore::AssetManager::instance().sourceVersion(nextAssetId);
   impl_->sharedPcm_ = ArtifactCore::staticPointerCast<QVector<float>>(
       ArtifactCore::AssetManager::instance().decodedPayload(
           nextAssetId, sourceVersion, QStringLiteral("audio.pcm.f32")));
   if (!impl_->sharedPcm_) {
     impl_->sharedPcm_ = ArtifactCore::makeShared<QVector<float>>(impl_->wav_.getAudioData());
     impl_->sharedPcm_ = ArtifactCore::staticPointerCast<QVector<float>>(
         ArtifactCore::AssetManager::instance().publishDecodedPayload(
             nextAssetId, sourceVersion, QStringLiteral("audio.pcm.f32"), impl_->sharedPcm_));
   }
   impl_->sourceSampleRate_ = impl_->wav_.sampleRate();
   impl_->sourceChannelCount_ = std::max(1, impl_->wav_.channelCount());
   impl_->totalFrames_ = impl_->wav_.frameCount();
   impl_->duration_ = impl_->sourceSampleRate_ > 0
       ? static_cast<double>(impl_->totalFrames_) / impl_->sourceSampleRate_
       : 0.0;
   impl_->isLoaded_ = impl_->totalFrames_ > 0 && impl_->sourceSampleRate_ > 0;

   // 新規ロード時はキャッシュクリア
   impl_->deClickRanges_.clear();
   ++impl_->deClickRevision_;
   impl_->resetResampledCache();

   qDebug() << "[AudioLayer] loaded path=" << trimmed
            << "sampleRate=" << impl_->sourceSampleRate_
            << "channels=" << impl_->sourceChannelCount_
            << "frames=" << impl_->totalFrames_
            << "duration=" << impl_->duration_ << "sec";
   Q_EMIT changed();
  return impl_->isLoaded_;
}

QString ArtifactAudioLayer::sourcePath() const
{
  return impl_->sourcePath_;
}

QUuid ArtifactAudioLayer::sourceAssetId() const { return impl_->sourceAssetId_; }

bool ArtifactAudioLayer::localizeSourceIdentity()
{
  if (impl_->sourceAssetId_.isNull() || isSourceIdentityLocalized()) return false;
  const QUuid localizedId = ArtifactCore::AssetManager::instance().localizeSource(impl_->sourceAssetId_);
  if (localizedId.isNull()) return false;
  impl_->sourceAssetId_ = localizedId;
  impl_->cachedSourceVersion_ = ArtifactCore::AssetManager::instance().sourceVersion(localizedId);
  setDirty(LayerDirtyFlag::Property);
  Q_EMIT changed();
  return true;
}

bool ArtifactAudioLayer::relinkSourceIdentityToShared()
{
  if (!isSourceIdentityLocalized() || impl_->sourcePath_.isEmpty()) return false;
  const QUuid sharedId = ArtifactCore::AssetManager::instance().acquireSource(
      impl_->sourcePath_, ArtifactCore::AssetType::Audio);
  if (sharedId.isNull()) return false;
  ArtifactCore::AssetManager::instance().releaseSource(impl_->sourceAssetId_);
  impl_->sourceAssetId_ = sharedId;
  impl_->cachedSourceVersion_ = ArtifactCore::AssetManager::instance().sourceVersion(sharedId);
  setDirty(LayerDirtyFlag::Property);
  Q_EMIT changed();
  return true;
}

bool ArtifactAudioLayer::isSourceIdentityLocalized() const
{
  return ArtifactCore::AssetManager::instance().isLocalizedSource(impl_->sourceAssetId_);
}

bool ArtifactAudioLayer::isLoaded() const
{
  return impl_->isLoaded_;
}

QJsonObject ArtifactAudioLayer::toJson() const
{
  QJsonObject obj = ArtifactAbstractLayer::toJson();
  obj["type"] = static_cast<int>(LayerType::Audio);
  obj["audio.sourcePath"] = impl_->sourcePath_;
  obj["audio.sourceAssetId"] = impl_->sourceAssetId_.toString(QUuid::WithoutBraces);
  obj["audio.sourceLocalized"] = isSourceIdentityLocalized();
  obj["audio.volume"] = static_cast<double>(impl_->volume_);
  obj["audio.clipGainDb"] = static_cast<double>(impl_->clipGainDb_);
  obj["audio.fadeInSeconds"] = static_cast<double>(impl_->fadeInSeconds_);
  obj["audio.fadeOutSeconds"] = static_cast<double>(impl_->fadeOutSeconds_);
  obj["audio.fadeInCurve"] = impl_->fadeInCurve_;
  obj["audio.fadeOutCurve"] = impl_->fadeOutCurve_;
  obj["audio.trimInSeconds"] = static_cast<double>(impl_->trimInSeconds_);
  obj["audio.trimOutSeconds"] = static_cast<double>(impl_->trimOutSeconds_);
  obj["audio.playbackRate"] = static_cast<double>(impl_->playbackRate_);
  obj["audio.reversed"] = impl_->reversed_;
  obj["audio.loopEnabled"] = impl_->loopEnabled_;
  obj["audio.loopCrossfadeSeconds"] = static_cast<double>(impl_->loopCrossfadeSeconds_);
  obj["audio.preservePitch"] = impl_->preservePitch_;
  obj["audio.pitchShiftSemitones"] = static_cast<double>(impl_->pitchShiftSemitones_);
  QJsonArray deClickRanges;
  for (const auto& range : impl_->deClickRanges_) {
    QJsonObject item;
    item["startSample"] = static_cast<double>(range.first);
    item["endSample"] = static_cast<double>(range.second);
    deClickRanges.append(item);
  }
  obj["audio.deClickRanges"] = deClickRanges;
  obj["audio.deClickThresholdDb"] = static_cast<double>(impl_->deClickThresholdDb_);
  obj["audio.deClickMaxClickSamples"] = static_cast<double>(impl_->deClickMaxClickSamples_);
  obj["audio.pan"] = static_cast<double>(impl_->pan_);
  obj["audio.muted"] = impl_->muted_;
  return obj;
}

void ArtifactAudioLayer::fromJsonProperties(const QJsonObject& obj)
{
  ArtifactAbstractLayer::fromJsonProperties(obj);
  if (obj.contains("audio.sourcePath")) {
    loadFromPath(obj.value("audio.sourcePath").toString());
  } else if (obj.contains("sourcePath")) {
    loadFromPath(obj.value("sourcePath").toString());
  }
  if (obj.value(QStringLiteral("audio.sourceLocalized")).toBool(false)) {
    const QUuid savedId(obj.value(QStringLiteral("audio.sourceAssetId")).toString());
    bool restored = false;
    if (!savedId.isNull() && ArtifactCore::AssetManager::instance().acquireExistingSource(savedId)) {
      ArtifactCore::AssetManager::instance().releaseSource(impl_->sourceAssetId_);
      impl_->sourceAssetId_ = savedId;
      impl_->cachedSourceVersion_ = ArtifactCore::AssetManager::instance().sourceVersion(savedId);
      restored = true;
    }
    if (!restored) localizeSourceIdentity();
  }
  if (obj.contains("audio.volume")) {
    setVolume(static_cast<float>(obj.value("audio.volume").toDouble(1.0)));
  }
  if (obj.contains("audio.clipGainDb")) {
    setClipGainDb(static_cast<float>(obj.value("audio.clipGainDb").toDouble(0.0)));
  }
  if (obj.contains("audio.fadeInSeconds")) {
    setFadeInSeconds(static_cast<float>(obj.value("audio.fadeInSeconds").toDouble(0.0)));
  }
  if (obj.contains("audio.fadeOutSeconds")) {
    setFadeOutSeconds(static_cast<float>(obj.value("audio.fadeOutSeconds").toDouble(0.0)));
  }
  if (obj.contains("audio.fadeInCurve")) {
    setFadeInCurve(obj.value("audio.fadeInCurve").toInt(0));
  }
  if (obj.contains("audio.fadeOutCurve")) {
    setFadeOutCurve(obj.value("audio.fadeOutCurve").toInt(0));
  }
  if (obj.contains("audio.trimInSeconds")) {
    setTrimInSeconds(static_cast<float>(obj.value("audio.trimInSeconds").toDouble(0.0)));
  }
  if (obj.contains("audio.trimOutSeconds")) {
    setTrimOutSeconds(static_cast<float>(obj.value("audio.trimOutSeconds").toDouble(0.0)));
  }
  if (obj.contains("audio.playbackRate")) {
    setPlaybackRate(static_cast<float>(obj.value("audio.playbackRate").toDouble(1.0)));
  }
  if (obj.contains("audio.reversed")) {
    setReversed(obj.value("audio.reversed").toBool(false));
  }
  if (obj.contains("audio.loopEnabled")) {
    setLoopEnabled(obj.value("audio.loopEnabled").toBool(false));
  }
  if (obj.contains("audio.loopCrossfadeSeconds")) {
    setLoopCrossfadeSeconds(static_cast<float>(
        obj.value("audio.loopCrossfadeSeconds").toDouble(0.0)));
  }
  if (obj.contains("audio.preservePitch")) {
    setPreservePitch(obj.value("audio.preservePitch").toBool(false));
  }
  if (obj.contains("audio.pitchShiftSemitones")) {
    setPitchShiftSemitones(static_cast<float>(
        obj.value("audio.pitchShiftSemitones").toDouble(0.0)));
  }
  clearDeClickRanges();
  const auto deClickRanges = obj.value("audio.deClickRanges").toArray();
  for (const auto& value : deClickRanges) {
    const auto item = value.toObject();
    addDeClickRange(static_cast<qint64>(item.value("startSample").toDouble()),
                    static_cast<qint64>(item.value("endSample").toDouble()));
  }
  if (obj.contains("audio.deClickThresholdDb")) {
    setDeClickThresholdDb(static_cast<float>(obj.value("audio.deClickThresholdDb").toDouble(-20.0)));
  }
  if (obj.contains("audio.deClickMaxClickSamples")) {
    setDeClickMaxClickSamples(static_cast<qint64>(obj.value("audio.deClickMaxClickSamples").toDouble(64.0)));
  }
  if (obj.contains("audio.pan")) {
    setPan(static_cast<float>(obj.value("audio.pan").toDouble(0.0)));
  }
  if (obj.contains("audio.muted")) {
    setMuted(obj.value("audio.muted").toBool(false));
  }
}

std::vector<ArtifactCore::PropertyGroup> ArtifactAudioLayer::getLayerPropertyGroups() const
{
  auto groups = ArtifactAbstractLayer::getLayerPropertyGroups();
  std::vector<ArtifactCore::PropertyGroup> filteredGroups;
  filteredGroups.reserve(groups.size() + 1);
  for (const auto& group : groups) {
    const QString groupName = group.name();
    if (groupName == QStringLiteral("Transform") ||
        groupName == QStringLiteral("Physics")) {
      continue;
    }
    filteredGroups.push_back(group);
  }

  ArtifactCore::PropertyGroup audioGroup(QStringLiteral("Audio"));

  auto makeProp = [this](const QString& name, ArtifactCore::PropertyType type, const QVariant& value, int priority = 0) {
    return persistentLayerProperty(name, type, value, priority);
  };

  audioGroup.addProperty(makeProp(QStringLiteral("audio.sourcePath"), ArtifactCore::PropertyType::String, impl_->sourcePath_, -130));
  auto localizedProp = makeProp(QStringLiteral("source.localized"), ArtifactCore::PropertyType::Boolean,
                                isSourceIdentityLocalized(), -129);
  localizedProp->setDisplayLabel(QStringLiteral("Localized Source"));
  audioGroup.addProperty(localizedProp);
  auto useCountProp = makeProp(QStringLiteral("source.sharedUseCount"), ArtifactCore::PropertyType::Integer,
                               ArtifactCore::AssetManager::instance().useCount(impl_->sourceAssetId_), -128);
  useCountProp->setDisplayLabel(QStringLiteral("Source Uses"));
  audioGroup.addProperty(useCountProp);
  auto volumeProp = makeProp(QStringLiteral("audio.volume"), ArtifactCore::PropertyType::Float, impl_->volume_, -120);
  volumeProp->setAnimatable(true);
  volumeProp->setHardRange(0.0, 2.0);
  volumeProp->setSoftRange(0.0, 2.0);
  volumeProp->setStep(0.01);
  volumeProp->setUnit(QStringLiteral("linear"));
  volumeProp->setTooltip(QStringLiteral("Audio gain (0.0 - 2.0)"));
  audioGroup.addProperty(volumeProp);
  auto clipGainProp = makeProp(QStringLiteral("audio.clipGainDb"), ArtifactCore::PropertyType::Float,
                               impl_->clipGainDb_, -119);
  clipGainProp->setAnimatable(true);
  clipGainProp->setDisplayLabel(QStringLiteral("Clip Gain"));
  clipGainProp->setHardRange(-60.0, 12.0);
  clipGainProp->setSoftRange(-12.0, 6.0);
  clipGainProp->setStep(0.1);
  clipGainProp->setUnit(QStringLiteral("dB"));
  clipGainProp->setTooltip(QStringLiteral("Non-destructive clip gain"));
  audioGroup.addProperty(clipGainProp);
  auto fadeInProp = makeProp(QStringLiteral("audio.fadeInSeconds"), ArtifactCore::PropertyType::Float,
                             impl_->fadeInSeconds_, -118);
  fadeInProp->setDisplayLabel(QStringLiteral("Fade In"));
  fadeInProp->setHardRange(0.0, 3600.0);
  fadeInProp->setSoftRange(0.0, 10.0);
  fadeInProp->setStep(0.01);
  fadeInProp->setUnit(QStringLiteral("s"));
  audioGroup.addProperty(fadeInProp);
  auto fadeInCurveProp = makeProp(QStringLiteral("audio.fadeInCurve"),
                                  ArtifactCore::PropertyType::Integer,
                                  impl_->fadeInCurve_, -117);
  fadeInCurveProp->setHardRange(0, 3);
  fadeInCurveProp->setDisplayLabel(QStringLiteral("Fade In Curve"));
  fadeInCurveProp->setTooltip(QStringLiteral(
      "0=Linear, 1=Exponential, 2=Logarithmic, 3=S-curve"));
  audioGroup.addProperty(fadeInCurveProp);
  auto fadeOutProp = makeProp(QStringLiteral("audio.fadeOutSeconds"), ArtifactCore::PropertyType::Float,
                              impl_->fadeOutSeconds_, -117);
  fadeOutProp->setDisplayLabel(QStringLiteral("Fade Out"));
  fadeOutProp->setHardRange(0.0, 3600.0);
  fadeOutProp->setSoftRange(0.0, 10.0);
  fadeOutProp->setStep(0.01);
  fadeOutProp->setUnit(QStringLiteral("s"));
  audioGroup.addProperty(fadeOutProp);
  auto fadeOutCurveProp = makeProp(QStringLiteral("audio.fadeOutCurve"),
                                   ArtifactCore::PropertyType::Integer,
                                   impl_->fadeOutCurve_, -116);
  fadeOutCurveProp->setHardRange(0, 3);
  fadeOutCurveProp->setDisplayLabel(QStringLiteral("Fade Out Curve"));
  fadeOutCurveProp->setTooltip(QStringLiteral(
      "0=Linear, 1=Exponential, 2=Logarithmic, 3=S-curve"));
  audioGroup.addProperty(fadeOutCurveProp);
  auto trimInProp = makeProp(QStringLiteral("audio.trimInSeconds"),
                             ArtifactCore::PropertyType::Float,
                             impl_->trimInSeconds_, -114);
  trimInProp->setDisplayLabel(QStringLiteral("Trim In"));
  trimInProp->setHardRange(0.0, 3600.0);
  trimInProp->setSoftRange(0.0, 30.0);
  trimInProp->setStep(0.01);
  trimInProp->setUnit(QStringLiteral("s"));
  trimInProp->setTooltip(QStringLiteral("Non-destructive source trim from the head"));
  audioGroup.addProperty(trimInProp);
  auto trimOutProp = makeProp(QStringLiteral("audio.trimOutSeconds"),
                              ArtifactCore::PropertyType::Float,
                              impl_->trimOutSeconds_, -113);
  trimOutProp->setDisplayLabel(QStringLiteral("Trim Out"));
  trimOutProp->setHardRange(0.0, 3600.0);
  trimOutProp->setSoftRange(0.0, 30.0);
  trimOutProp->setStep(0.01);
  trimOutProp->setUnit(QStringLiteral("s"));
  trimOutProp->setTooltip(QStringLiteral("Non-destructive source trim from the tail"));
  audioGroup.addProperty(trimOutProp);
  auto rateProp = makeProp(QStringLiteral("audio.playbackRate"),
                           ArtifactCore::PropertyType::Float,
                           impl_->playbackRate_, -112);
  rateProp->setDisplayLabel(QStringLiteral("Playback Rate"));
  rateProp->setHardRange(0.1, 8.0);
  rateProp->setSoftRange(0.25, 4.0);
  rateProp->setStep(0.05);
  rateProp->setUnit(QStringLiteral("x"));
  rateProp->setTooltip(QStringLiteral(
      "Constant playback speed; ignored while time remap is enabled"));
  audioGroup.addProperty(rateProp);
  auto reversedProp = makeProp(QStringLiteral("audio.reversed"),
                               ArtifactCore::PropertyType::Boolean,
                               impl_->reversed_, -111);
  reversedProp->setDisplayLabel(QStringLiteral("Reversed"));
  reversedProp->setTooltip(QStringLiteral(
      "Play the trimmed source window backwards; fades stay on clip edges"));
  audioGroup.addProperty(reversedProp);
  auto loopProp = makeProp(QStringLiteral("audio.loopEnabled"),
                           ArtifactCore::PropertyType::Boolean,
                           impl_->loopEnabled_, -111);
  loopProp->setDisplayLabel(QStringLiteral("Loop"));
  loopProp->setTooltip(QStringLiteral(
      "Repeat the trimmed source window while the layer is active"));
  audioGroup.addProperty(loopProp);
  auto loopCrossfadeProp = makeProp(
      QStringLiteral("audio.loopCrossfadeSeconds"),
      ArtifactCore::PropertyType::Float, impl_->loopCrossfadeSeconds_, -110);
  loopCrossfadeProp->setDisplayLabel(QStringLiteral("Loop Crossfade"));
  loopCrossfadeProp->setHardRange(0.0, 3600.0);
  loopCrossfadeProp->setSoftRange(0.0, 10.0);
  loopCrossfadeProp->setStep(0.01);
  loopCrossfadeProp->setUnit(QStringLiteral("s"));
  loopCrossfadeProp->setTooltip(QStringLiteral(
      "Equal-power crossfade at the loop boundary; 0 = hard loop"));
  audioGroup.addProperty(loopCrossfadeProp);
  auto preservePitchProp = makeProp(QStringLiteral("audio.preservePitch"),
                                    ArtifactCore::PropertyType::Boolean,
                                    impl_->preservePitch_, -111);
  preservePitchProp->setDisplayLabel(QStringLiteral("Preserve Pitch"));
  preservePitchProp->setTooltip(QStringLiteral(
      "Pitch-preserving time stretch for the playback rate; applies to the trimmed window"));
  audioGroup.addProperty(preservePitchProp);
  auto pitchShiftProp = makeProp(QStringLiteral("audio.pitchShiftSemitones"),
                                 ArtifactCore::PropertyType::Float,
                                 impl_->pitchShiftSemitones_, -110);
  pitchShiftProp->setDisplayLabel(QStringLiteral("Pitch Shift"));
  pitchShiftProp->setHardRange(-24.0, 24.0);
  pitchShiftProp->setSoftRange(-12.0, 12.0);
  pitchShiftProp->setStep(0.01);
  pitchShiftProp->setUnit(QStringLiteral("st"));
  pitchShiftProp->setTooltip(QStringLiteral(
      "Pitch shift in semitones (duration preserved); 0 = no shift"));
  audioGroup.addProperty(pitchShiftProp);
  auto deClickThresholdProp = makeProp(
      QStringLiteral("audio.deClickThresholdDb"), ArtifactCore::PropertyType::Float,
      impl_->deClickThresholdDb_, -116);
  deClickThresholdProp->setDisplayLabel(QStringLiteral("De-click Threshold"));
  deClickThresholdProp->setHardRange(-80.0, 0.0);
  deClickThresholdProp->setSoftRange(-40.0, -6.0);
  deClickThresholdProp->setStep(0.5);
  deClickThresholdProp->setUnit(QStringLiteral("dB"));
  deClickThresholdProp->setTooltip(QStringLiteral("Detection threshold for persisted de-click repairs"));
  audioGroup.addProperty(deClickThresholdProp);
  auto deClickWidthProp = makeProp(
      QStringLiteral("audio.deClickMaxClickSamples"), ArtifactCore::PropertyType::Integer,
      static_cast<qint64>(impl_->deClickMaxClickSamples_), -115);
  deClickWidthProp->setDisplayLabel(QStringLiteral("De-click Max Width"));
  deClickWidthProp->setHardRange(1.0, 4096.0);
  deClickWidthProp->setSoftRange(1.0, 256.0);
  deClickWidthProp->setUnit(QStringLiteral("samples"));
  deClickWidthProp->setTooltip(QStringLiteral("Maximum isolated click width to repair"));
  audioGroup.addProperty(deClickWidthProp);
  auto panProp = makeProp(QStringLiteral("audio.pan"), ArtifactCore::PropertyType::Float, impl_->pan_, -115);
  panProp->setAnimatable(true);
  panProp->setHardRange(-1.0, 1.0);
  panProp->setSoftRange(-1.0, 1.0);
  panProp->setStep(0.01);
  panProp->setUnit(QStringLiteral("pan"));
  panProp->setTooltip(QStringLiteral("Audio pan (-1.0 left, 0.0 center, 1.0 right)"));
  audioGroup.addProperty(panProp);
  audioGroup.addProperty(makeProp(QStringLiteral("audio.muted"), ArtifactCore::PropertyType::Boolean, impl_->muted_, -110));
  audioGroup.addProperty(makeProp(QStringLiteral("audio.sampleRate"), ArtifactCore::PropertyType::Integer, impl_->sourceSampleRate_, -100));
  audioGroup.addProperty(makeProp(QStringLiteral("audio.channels"), ArtifactCore::PropertyType::Integer, impl_->sourceChannelCount_, -90));

  filteredGroups.push_back(audioGroup);
  return filteredGroups;
}

bool ArtifactAudioLayer::setLayerPropertyValue(const QString& propertyPath, const QVariant& value)
{
  if (propertyPath == QStringLiteral("source.localized") ||
      propertyPath == QStringLiteral("source.sharedUseCount")) return false;
  if (propertyPath == QStringLiteral("audio.sourcePath")) {
    return loadFromPath(value.toString());
  }
  if (propertyPath == QStringLiteral("audio.volume")) {
    setVolume(static_cast<float>(value.toDouble()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.clipGainDb")) {
    setClipGainDb(static_cast<float>(value.toDouble()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.fadeInSeconds")) {
    setFadeInSeconds(static_cast<float>(value.toDouble()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.fadeInCurve")) {
    setFadeInCurve(value.toInt());
    return true;
  }
  if (propertyPath == QStringLiteral("audio.fadeOutCurve")) {
    setFadeOutCurve(value.toInt());
    return true;
  }
  if (propertyPath == QStringLiteral("audio.trimInSeconds")) {
    setTrimInSeconds(static_cast<float>(value.toDouble()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.trimOutSeconds")) {
    setTrimOutSeconds(static_cast<float>(value.toDouble()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.playbackRate")) {
    setPlaybackRate(static_cast<float>(value.toDouble()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.reversed")) {
    setReversed(value.toBool());
    return true;
  }
  if (propertyPath == QStringLiteral("audio.loopEnabled")) {
    setLoopEnabled(value.toBool());
    return true;
  }
  if (propertyPath == QStringLiteral("audio.loopCrossfadeSeconds")) {
    setLoopCrossfadeSeconds(static_cast<float>(value.toDouble()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.preservePitch")) {
    setPreservePitch(value.toBool());
    return true;
  }
  if (propertyPath == QStringLiteral("audio.pitchShiftSemitones")) {
    setPitchShiftSemitones(static_cast<float>(value.toDouble()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.fadeOutSeconds")) {
    setFadeOutSeconds(static_cast<float>(value.toDouble()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.deClickThresholdDb")) {
    setDeClickThresholdDb(static_cast<float>(value.toDouble()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.deClickMaxClickSamples")) {
    setDeClickMaxClickSamples(static_cast<qint64>(value.toLongLong()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.pan")) {
    setPan(static_cast<float>(value.toDouble()));
    return true;
  }
  if (propertyPath == QStringLiteral("audio.muted")) {
    setMuted(value.toBool());
    return true;
  }
  return ArtifactAbstractLayer::setLayerPropertyValue(propertyPath, value);
}

void ArtifactAudioLayer::draw(ArtifactIRenderer* renderer)
{
  Q_UNUSED(renderer);
}

bool ArtifactAudioLayer::hasVideo() const
{
  return false;
}

bool ArtifactAudioLayer::hasAudio() const
{
  impl_->refreshSourceVersionIfNeeded();
  return impl_->isLoaded_;
}

double ArtifactAudioLayer::duration() const
{
  impl_->refreshSourceVersionIfNeeded();
  return impl_->duration_;
}

int ArtifactAudioLayer::sampleRate() const
{
  impl_->refreshSourceVersionIfNeeded();
  return impl_->sourceSampleRate_;
}

int ArtifactAudioLayer::channelCount() const
{
  impl_->refreshSourceVersionIfNeeded();
  return impl_->sourceChannelCount_;
}

qint64 ArtifactAudioLayer::totalFrames() const
{
  impl_->refreshSourceVersionIfNeeded();
  return impl_->totalFrames_;
}

WaveformData ArtifactAudioLayer::buildWaveformData(int displayWidth) const
{
  impl_->refreshSourceVersionIfNeeded();
  WaveformData data;
  data.width = displayWidth;
  data.sampleRate = impl_->sourceSampleRate_;

  if (!impl_->isLoaded_ || impl_->sourceSampleRate_ <= 0 ||
      impl_->sourceChannelCount_ <= 0 || displayWidth <= 0 ||
      impl_->pcm().isEmpty()) {
    return data;
  }

  auto *composition = static_cast<ArtifactAbstractComposition *>(this->composition());
  const double requestedFps = composition ? composition->frameRate().framerate() : 0.0;
  const double compositionFps =
      (std::isfinite(requestedFps) && requestedFps > 0.0)
          ? std::clamp(requestedFps, 1.0, 10000.0)
          : 30.0;

  const qint64 sourceFrameCount =
      static_cast<qint64>(impl_->pcm().size() /
                          std::max(1, impl_->sourceChannelCount_));

  // Mirror getAudio()'s audible window: trim + playback rate on the
  // non-remap mapping, so the displayed region matches what is heard.
  const qint64 winStartSample = std::clamp<qint64>(
      static_cast<qint64>(std::llround(
          static_cast<double>(impl_->trimInSeconds_) * impl_->sourceSampleRate_)),
      static_cast<qint64>(0), std::max<qint64>(0, sourceFrameCount - 1));
  const qint64 winEndSample = std::clamp<qint64>(
      sourceFrameCount -
          static_cast<qint64>(std::llround(
              static_cast<double>(impl_->trimOutSeconds_) * impl_->sourceSampleRate_)),
      winStartSample, sourceFrameCount);
  if (winEndSample <= winStartSample) {
    return data;
  }
  const float playbackRate = std::isfinite(impl_->playbackRate_)
      ? std::clamp(impl_->playbackRate_, 0.1f, 8.0f) : 1.0f;

  const qint64 sourceStartFrame =
      std::max<qint64>(0, startTime().framePosition());

  const long double sourceStartSamples =
      static_cast<long double>(winStartSample) +
      static_cast<long double>(sourceStartFrame) /
      static_cast<long double>(compositionFps) * impl_->sourceSampleRate_ *
          static_cast<long double>(playbackRate);
  const long double durationFrames = std::max<long double>(
      1.0L,
      static_cast<long double>(outPoint().framePosition()) -
      static_cast<long double>(inPoint().framePosition()));
  const long double sourceDurationSamples =
      durationFrames / static_cast<long double>(compositionFps) *
      impl_->sourceSampleRate_ * static_cast<long double>(playbackRate);
  const auto clampRounded = [](long double value, qint64 lower, qint64 upper) {
    if (!std::isfinite(value)) return lower;
    const long double rounded = std::round(value);
    if (rounded <= static_cast<long double>(lower)) return lower;
    if (rounded >= static_cast<long double>(upper)) return upper;
    return static_cast<qint64>(rounded);
  };
  const qint64 startSample = clampRounded(
      sourceStartSamples, winStartSample, std::max<qint64>(winStartSample, winEndSample - 1));
  const qint64 sampleCount = clampRounded(
      sourceDurationSamples, 1, std::max<qint64>(1, winEndSample - startSample));

  const int firstSample = static_cast<int>(std::clamp<qint64>(startSample, 0, sourceFrameCount));
  const int lastSample = static_cast<int>(std::clamp<qint64>(startSample + sampleCount, firstSample, sourceFrameCount));
  if (firstSample >= lastSample) {
    return data;
  }

  const int sampleSpan = lastSample - firstSample;
  const int channelCount = std::max(1, impl_->sourceChannelCount_);

  data.peaks.resize(displayWidth);
  data.rms.resize(displayWidth);

  float minVal = 0.0f;
  float maxVal = 0.0f;
  for (int bin = 0; bin < displayWidth; ++bin) {
    const int binStart = firstSample +
                         static_cast<int>((static_cast<double>(sampleSpan) * bin) /
                                          std::max(1, displayWidth));
    const int binEnd = firstSample +
                       static_cast<int>((static_cast<double>(sampleSpan) * (bin + 1)) /
                                        std::max(1, displayWidth));
    if (binStart >= binEnd) {
      break;
    }

    float peak = 0.0f;
    float sumSquares = 0.0f;
    int count = 0;
    for (int frame = binStart; frame < binEnd; ++frame) {
      const int base = frame * channelCount;
      float sample = 0.0f;
      for (int ch = 0; ch < channelCount; ++ch) {
        const int index = base + ch;
        if (index < impl_->pcm().size()) {
          sample += impl_->pcm()[index];
        }
      }
      sample /= static_cast<float>(channelCount);
      peak = std::max(peak, std::abs(sample));
      sumSquares += sample * sample;
      ++count;
    }

    const float rms = count > 0
                          ? std::sqrt(sumSquares / static_cast<float>(count))
                          : 0.0f;
    data.peaks[bin] = peak;
    data.rms[bin] = rms;
    minVal = std::min(minVal, -peak);
    maxVal = std::max(maxVal, peak);
  }

  data.minSample = minVal;
  data.maxSample = maxVal;
  return data;
}

QString ArtifactAudioLayer::waveformPreviewSummary(int displayWidth) const
{
  const auto waveform = buildWaveformData(displayWidth);
  return Artifact::waveformPreviewSummary(waveform.peaks, waveform.rms);
}

bool ArtifactAudioLayer::buildLipSyncTrack(ArtifactCore::LipSyncTrack& track,
                                           double frameRate) const
{
  impl_->refreshSourceVersionIfNeeded();
  if (!impl_ || !impl_->isLoaded_ || impl_->sourceSampleRate_ <= 0 ||
      impl_->sourceChannelCount_ <= 0 || impl_->pcm().isEmpty()) {
    return false;
  }

  if (frameRate <= 0.0) {
    return false;
  }

  ArtifactCore::AudioSegment segment;
  segment.sampleRate = impl_->sourceSampleRate_;
  segment.layout = impl_->sourceChannelCount_ == 1
                       ? ArtifactCore::AudioChannelLayout::Mono
                       : ArtifactCore::AudioChannelLayout::Stereo;
  segment.channelData.resize(impl_->sourceChannelCount_);
  segment.setFrameCount(static_cast<int>(impl_->totalFrames_));

  const int sourceFrames =
      static_cast<int>(std::min<qint64>(impl_->totalFrames_,
                                        impl_->pcm().size() /
                                            std::max(1, impl_->sourceChannelCount_)));
  for (int frame = 0; frame < sourceFrames; ++frame) {
    for (int ch = 0; ch < impl_->sourceChannelCount_; ++ch) {
      const int index = frame * impl_->sourceChannelCount_ + ch;
      if (index < impl_->pcm().size()) {
        segment.channelData[ch][frame] = impl_->pcm()[index];
      }
    }
  }

  return track.analyze(segment, frameRate);
}

bool ArtifactAudioLayer::applyLipSyncToSwitchLayer(ArtifactSwitchLayer* switchLayer,
                                                   double frameRate) const
{
  if (!switchLayer) {
    return false;
  }

  ArtifactCore::LipSyncTrack track;
  if (!buildLipSyncTrack(track, frameRate)) {
    return false;
  }

  switchLayer->applyLipSyncTrack(track);
  return true;
}

namespace {

// Evaluate an animatable audio.* numeric property (volume/pan/clipGain
// automation) at the requested composition block frame. Falls back to the
// stored member value when the property has no keyframes.
double animatedAudioNumber(const ArtifactAudioLayer* layer,
                           const char* propertyPath,
                           double fallback,
                           int64_t blockFrame) {
  if (!layer) {
    return fallback;
  }
  const auto property = layer->getProperty(QString::fromLatin1(propertyPath));
  if (!property || !property->hasKeyFrames()) {
    return fallback;
  }
  int64_t fps = 30;
  if (auto* composition = dynamic_cast<ArtifactAbstractComposition*>(
          layer->compositionObject())) {
    const double rawFps = composition->frameRate().framerate();
    fps = std::isfinite(rawFps) && rawFps > 0.0
              ? std::max<int64_t>(
                    1, static_cast<int64_t>(std::llround(
                           std::clamp(rawFps, 1.0, 10000.0))))
              : 30;
  }
  const QVariant value =
      property->interpolateValue(RationalTime(blockFrame, fps));
  return value.isValid() ? value.toDouble() : fallback;
}

// Fade progress (0-1) to gain multiplier.
// 0=Linear, 1=Exponential(t^2), 2=Logarithmic(sqrt), 3=S-curve(cos).
float evalFadeCurve(double t, int curve) {
  t = std::clamp(t, 0.0, 1.0);
  switch (curve) {
  case 1:  return static_cast<float>(t * t);
  case 2:  return static_cast<float>(std::sqrt(t));
  case 3:  return static_cast<float>(0.5 - 0.5 * std::cos(M_PI * t));
  default: return static_cast<float>(t);
  }
}

} // namespace

bool ArtifactAudioLayer::getAudio(ArtifactCore::AudioSegment& outSegment,
                                  const FramePosition& start,
                                  int frameCount,
                                  int sampleRate)
{
  ArtifactCore::ScopedPerformanceTimer timer("Audio/Layer/getAudio");
  if (!hasAudio() || impl_->muted_ || frameCount <= 0 || sampleRate <= 0 ||
      impl_->sourceSampleRate_ <= 0 || impl_->sourceChannelCount_ <= 0) {
    return false;
  }

  auto* composition = static_cast<ArtifactAbstractComposition*>(this->composition());
  const double requestedFps = composition ? composition->frameRate().framerate() : 0.0;
  const double compositionFps =
      (std::isfinite(requestedFps) && requestedFps > 0.0)
          ? std::clamp(requestedFps, 1.0, 10000.0)
          : 30.0;

  const qint64 sourceFrameCount = impl_->pcm().size() / std::max(1, impl_->sourceChannelCount_);

  // Effective (animated) layer parameters, evaluated at this block's
  // composition frame so preview and export agree per frame.
  const int srcChannels = impl_->sourceChannelCount_;
  const float effClipGainDb = static_cast<float>(animatedAudioNumber(
      this, "audio.clipGainDb", impl_->clipGainDb_, start.framePosition()));
  const float volume = static_cast<float>(animatedAudioNumber(
      this, "audio.volume", impl_->volume_, start.framePosition()));
  const float effPan = static_cast<float>(animatedAudioNumber(
      this, "audio.pan", impl_->pan_, start.framePosition()));
  const float clipGain = std::pow(10.0f, effClipGainDb / 20.0f);
  const float playbackRate =
      std::isfinite(impl_->playbackRate_) ? std::clamp(impl_->playbackRate_, 0.1f, 8.0f) : 1.0f;

  // Non-destructive trim window in source samples. Fades are measured inside
  // this window; output outside it is silence.
  const qint64 winStartSample = std::clamp<qint64>(
      static_cast<qint64>(std::llround(
          static_cast<double>(impl_->trimInSeconds_) * impl_->sourceSampleRate_)),
      static_cast<qint64>(0), std::max<qint64>(0, sourceFrameCount - 1));
  const qint64 winEndSample = std::clamp<qint64>(
      sourceFrameCount -
          static_cast<qint64>(std::llround(
              static_cast<double>(impl_->trimOutSeconds_) * impl_->sourceSampleRate_)),
      winStartSample, sourceFrameCount);
  if (winEndSample <= winStartSample) {
    return false;
  }
  const double winStartSeconds =
      static_cast<double>(winStartSample) / std::max(1, impl_->sourceSampleRate_);
  const double winDurationSeconds =
      static_cast<double>(winEndSample - winStartSample) /
      std::max(1, impl_->sourceSampleRate_);

  // Pitch-preserved stretch (non-time-remap only). The trimmed window is
  // stretched once per fingerprint and cached; per-block sampling then
  // reads the stretched buffer at the source rate. Pitch shift is a
  // duration-preserving resample applied inside the cache build.
  const bool useTimeRemapEarly = isTimeRemapEnabled();
  const bool preservePitchActive =
      impl_->preservePitch_ && !useTimeRemapEarly &&
      std::abs(playbackRate - 1.0f) > 1e-6f;
  const float pitchShiftFactor =
      std::pow(2.0f, impl_->pitchShiftSemitones_ / 12.0f);
  const bool pitchShiftActive =
      !useTimeRemapEarly && std::abs(impl_->pitchShiftSemitones_) > 1e-6f;
  const bool useStretchedWindow = preservePitchActive || pitchShiftActive;
  const int outChannels = std::max(1, impl_->sourceChannelCount_);
  AudioChannelLayout outLayout = AudioChannelLayout::Stereo;
  const auto initializeOutput = [&]() {
    outLayout = AudioChannelLayout::Stereo;
    if (outChannels == 1) outLayout = AudioChannelLayout::Mono;
    else if (outChannels == 2) outLayout = AudioChannelLayout::Stereo;
    else if (outChannels == 6) outLayout = AudioChannelLayout::Surround51;
    else if (outChannels == 8) outLayout = AudioChannelLayout::Surround71;
    outSegment.sampleRate = sampleRate;
    outSegment.layout = outLayout;
    outSegment.channelData.resize(outChannels);
    outSegment.setFrameCount(frameCount);
    outSegment.zero();
  };
  if (useStretchedWindow) {
    std::lock_guard<std::mutex> stretchLock(impl_->stretchedWindowMutex_);
    auto& cache = impl_->stretchedWindowCache_;
    const bool cacheHit =
        cache.winStartSample == winStartSample &&
        cache.winEndSample == winEndSample &&
        cache.sourceSampleRate == impl_->sourceSampleRate_ &&
        cache.sourceChannels == srcChannels &&
        cache.playbackRate == playbackRate &&
        cache.reversed == impl_->reversed_ &&
        cache.pitchShiftSemitones == impl_->pitchShiftSemitones_ &&
        cache.frameCount > 0 &&
        cache.samples.size() ==
            static_cast<std::size_t>(cache.frameCount * srcChannels);
    if (!cacheHit) {
      const qint64 windowFrames = winEndSample - winStartSample;
      QVector<float> window(
          static_cast<std::size_t>(windowFrames * srcChannels));
      if (impl_->reversed_) {
        for (qint64 f = 0; f < windowFrames; ++f) {
          const qint64 src = winEndSample - 1 - f;
          for (int ch = 0; ch < srcChannels; ++ch) {
            window[static_cast<std::size_t>(f * srcChannels + ch)] =
                impl_->pcm()[static_cast<std::size_t>(src * srcChannels + ch)];
          }
        }
      } else {
        for (qint64 f = 0; f < windowFrames; ++f) {
          const qint64 src = winStartSample + f;
          for (int ch = 0; ch < srcChannels; ++ch) {
            window[static_cast<std::size_t>(f * srcChannels + ch)] =
                impl_->pcm()[static_cast<std::size_t>(src * srcChannels + ch)];
          }
        }
      }
      QVector<float> stretched;
      qint64 stretchedFrames = 0;
      if (preservePitchActive) {
        ArtifactCore::AudioTimeStretchProcessor processor;
        processor.setSampleRate(impl_->sourceSampleRate_);
        processor.setChannels(srcChannels);
        processor.setPreservePitch(true);
        const double ratio = static_cast<double>(playbackRate);
        const qint64 expected =
            std::max<qint64>(1, static_cast<qint64>(std::ceil(
                static_cast<double>(windowFrames) / ratio)));
        stretched.resize(static_cast<std::size_t>(expected * srcChannels));
        const int written = processor.processTimeStretch(
            window.constData(), static_cast<int>(windowFrames), ratio,
            stretched.data());
        if (written > 0) {
          stretchedFrames = written;
          stretched.resize(static_cast<std::size_t>(written * srcChannels));
        }
      }
      if (stretchedFrames <= 0) {
        // Fall back to the raw window (rate 1 pitch semantics); playback
        // offsets below still divide by playbackRate, so timing is kept.
        stretched = window;
        stretchedFrames = windowFrames;
      }
      if (pitchShiftActive && pitchShiftFactor > 0.0f &&
          std::abs(pitchShiftFactor - 1.0f) > 1e-6f) {
        QVector<float> shifted(
            static_cast<std::size_t>(stretchedFrames * srcChannels));
        for (qint64 f = 0; f < stretchedFrames; ++f) {
          const double srcPosD =
              static_cast<double>(f) * static_cast<double>(pitchShiftFactor);
          const qint64 src0 = static_cast<qint64>(std::floor(srcPosD));
          const float frac = static_cast<float>(srcPosD - static_cast<double>(src0));
          for (int ch = 0; ch < srcChannels; ++ch) {
            const float s0 = (src0 >= 0 && src0 < stretchedFrames)
                ? stretched[static_cast<std::size_t>(src0 * srcChannels + ch)]
                : 0.0f;
            const float s1 = (src0 + 1 < stretchedFrames)
                ? stretched[static_cast<std::size_t>((src0 + 1) * srcChannels + ch)]
                : 0.0f;
            shifted[static_cast<std::size_t>(f * srcChannels + ch)] =
                s0 + frac * (s1 - s0);
          }
        }
        stretched = std::move(shifted);
      }
      cache.winStartSample = winStartSample;
      cache.winEndSample = winEndSample;
      cache.sourceSampleRate = impl_->sourceSampleRate_;
      cache.sourceChannels = srcChannels;
      cache.playbackRate = playbackRate;
      cache.reversed = impl_->reversed_;
      cache.pitchShiftSemitones = impl_->pitchShiftSemitones_;
      cache.samples = std::move(stretched);
      cache.frameCount = stretchedFrames;
    }
    if (cache.frameCount <= 0) {
      return false;
    }
    // Delegate the rest of this evaluation to the stretched buffer by
    // sampling it through the same per-sample path below via a local
    // source view. Fall through with adjusted window bounds.
    // (Implemented by swapping the effective PCM view used under this
    // lock scope: see stretched sampling note below.)
    // NOTE: to keep the change surface small, the stretched buffer is
    // consumed by the dedicated branch appended after this block via
    // `stretchedHandled` flag; when false the legacy path runs.
    // Consume the stretched buffer directly: it is already at the source
    // rate and stretched-frame count, so block sampling is a plain
    // rate-1 read of the stretched window (loop/crossfade/fades/vol/pan
    // below reuse the same helpers by treating the stretched buffer as
    // the source). We signal this by setting the local flags consumed
    // further down; the legacy path is skipped via early return below
    // after filling outSegment.
    const auto& stretchedCache = impl_->stretchedWindowCache_;
    const qint64 stretchedLen = stretchedCache.frameCount;
    const double stretchedSpan = static_cast<double>(stretchedLen);
    const bool stretchedLoop = impl_->loopEnabled_ && stretchedLen > 0;
    const double stretchedCrossfade = stretchedLoop
        ? std::min(stretchedSpan,
                   static_cast<double>(impl_->loopCrossfadeSeconds_) *
                       static_cast<double>(impl_->sourceSampleRate_) /
                       static_cast<double>(playbackRate))
        : 0.0;
    const long double stretchedLocalFrame =
        static_cast<long double>(start.framePosition()) -
        static_cast<long double>(inPoint().framePosition()) +
        static_cast<long double>(startTime().framePosition());
    long double stretchedOffset =
        stretchedLocalFrame / static_cast<long double>(compositionFps) *
        static_cast<long double>(impl_->sourceSampleRate_);
    if (stretchedLoop && stretchedSpan > 0.0L) {
      const long double spanLd = static_cast<long double>(stretchedLen);
      const long double wrapped = std::fmod(stretchedOffset, spanLd);
      stretchedOffset = wrapped < 0.0L ? wrapped + spanLd : wrapped;
    }
    if (!stretchedLoop &&
        (stretchedOffset < 0.0L ||
         stretchedOffset >= static_cast<long double>(stretchedLen))) {
      return false;
    }
    initializeOutput();
    const auto stretchedSampleAt = [&](double position, int channel) {
      const qint64 frame0 = static_cast<qint64>(std::floor(position));
      if (frame0 < 0 || frame0 >= stretchedLen) {
        return 0.0f;
      }
      const float frac =
          static_cast<float>(position - static_cast<double>(frame0));
      const float s0 = stretchedCache.samples[
          static_cast<std::size_t>(frame0 * srcChannels + channel)];
      const float s1 = frame0 + 1 < stretchedLen
          ? stretchedCache.samples[
                static_cast<std::size_t>((frame0 + 1) * srcChannels + channel)]
          : 0.0f;
      return s0 + frac * (s1 - s0);
    };
    const double stretchedSourceStep =
        static_cast<double>(impl_->sourceSampleRate_) /
        std::max(1, sampleRate);
    int stretchedProduced = 0;
    for (int i = 0; i < frameCount; ++i) {
      double pos = static_cast<double>(stretchedOffset) +
                   static_cast<double>(i) * stretchedSourceStep;
      if (stretchedLoop) {
        double wrapped = std::fmod(pos, stretchedSpan);
        if (wrapped < 0.0) wrapped += stretchedSpan;
        pos = wrapped;
      } else if (pos < 0.0 || pos >= stretchedSpan) {
        break;
      }
      const double windowPos = pos;
      const double sourceTime = windowPos /
          static_cast<double>(std::max(1, impl_->sourceSampleRate_));
      const double stretchedDuration = stretchedSpan /
          static_cast<double>(std::max(1, impl_->sourceSampleRate_));
      float fade = 1.0f;
      if (impl_->fadeInSeconds_ > 0.0f) {
        const double t = std::clamp(
            sourceTime / static_cast<double>(impl_->fadeInSeconds_), 0.0, 1.0);
        fade *= evalFadeCurve(t, impl_->fadeInCurve_);
      }
      if (impl_->fadeOutSeconds_ > 0.0f) {
        const double t = std::clamp(
            (stretchedDuration - sourceTime) /
                static_cast<double>(impl_->fadeOutSeconds_),
            0.0, 1.0);
        fade *= evalFadeCurve(t, impl_->fadeOutCurve_);
      }
      const float clipScale = clipGain * fade;
      float crossfadeGain = 1.0f;
      double partnerPos = pos;
      if (stretchedCrossfade > 0.0 &&
          windowPos >= stretchedSpan - stretchedCrossfade) {
        const double progress =
            (windowPos - (stretchedSpan - stretchedCrossfade)) /
            stretchedCrossfade;
        crossfadeGain =
            static_cast<float>(std::cos(progress * (M_PI * 0.5)));
        partnerPos = windowPos - (stretchedSpan - stretchedCrossfade);
      }
      float partnerGain = 0.0f;
      if (stretchedCrossfade > 0.0) {
        const double progress =
            (windowPos - (stretchedSpan - stretchedCrossfade)) /
            stretchedCrossfade;
        partnerGain =
            static_cast<float>(std::sin(progress * (M_PI * 0.5)));
      }
      if (srcChannels == 1) {
        float sample = stretchedSampleAt(pos, 0) * volume * clipScale *
                       crossfadeGain;
        if (stretchedCrossfade > 0.0) {
          sample += stretchedSampleAt(partnerPos, 0) * volume * clipScale *
                    partnerGain;
        }
        for (int ch = 0; ch < outChannels; ++ch) {
          outSegment.channelData[ch][i] = sample;
        }
      } else {
        const int copyCh = std::min(srcChannels, outChannels);
        for (int ch = 0; ch < copyCh; ++ch) {
          float sample = stretchedSampleAt(pos, ch) * volume * clipScale *
                         crossfadeGain;
          if (stretchedCrossfade > 0.0) {
            sample += stretchedSampleAt(partnerPos, ch) * volume * clipScale *
                      partnerGain;
          }
          outSegment.channelData[ch][i] = sample;
        }
      }
      stretchedProduced = i + 1;
    }
    if (stretchedProduced > 0 && outChannels <= 2) {
      const auto gains =
          ArtifactCore::AudioPanner::calculateConstantPowerGains(effPan);
      for (int i = 0; i < stretchedProduced; ++i) {
        if (outChannels >= 1) outSegment.channelData[0][i] *= gains.channelGains[0];
        if (outChannels >= 2) outSegment.channelData[1][i] *= gains.channelGains[1];
      }
    }
    if (stretchedProduced <= 0) {
      return false;
    }
    outSegment.setFrameCount(
        std::min(frameCount, static_cast<int>(stretchedProduced)));
    return true;
  }

  // Time-remapped layers map each composition frame through the remap curve
  // (same convention as the video layer); otherwise the layer-local offset
  // applies, scaled by the constant playback rate. Reversed layers walk the
  // trimmed window backwards from its end.
  const bool useTimeRemap = isTimeRemapEnabled();
  long double samplePosition;
  if (useTimeRemap) {
      samplePosition =
          static_cast<long double>(getSourceFrameAtCompFrame(start.framePosition())) /
          static_cast<long double>(compositionFps) *
          static_cast<long double>(impl_->sourceSampleRate_);
  } else {
      const long double localFrame =
          static_cast<long double>(start.framePosition()) -
          static_cast<long double>(inPoint().framePosition()) +
          static_cast<long double>(startTime().framePosition());
      const long double windowOffset =
          localFrame / static_cast<long double>(compositionFps) *
          static_cast<long double>(impl_->sourceSampleRate_) *
          static_cast<long double>(playbackRate);
      if (impl_->loopEnabled_ && static_cast<long double>(winEndSample) >
                                     static_cast<long double>(winStartSample)) {
        const long double span = static_cast<long double>(winEndSample) -
                                  static_cast<long double>(winStartSample);
        // Wrap into [0, span) so playback repeats for the whole active
        // range; negative offsets (pre-roll) wrap to the tail as well.
        const long double wrapped = std::fmod(windowOffset, span);
        const long double normalized =
            wrapped < 0.0L ? wrapped + span : wrapped;
        samplePosition = impl_->reversed_
            ? static_cast<long double>(winEndSample - 1) - normalized
            : static_cast<long double>(winStartSample) + normalized;
      } else {
        samplePosition = impl_->reversed_
            ? static_cast<long double>(winEndSample - 1) - windowOffset
            : static_cast<long double>(winStartSample) + windowOffset;
      }
  }

  initializeOutput();

  if (!std::isfinite(samplePosition)) {
    return false;
  }
  const bool loopEnabled =
      impl_->loopEnabled_ && !useTimeRemap &&
      winEndSample > winStartSample;
  if (!loopEnabled &&
      (samplePosition < static_cast<long double>(winStartSample) ||
       samplePosition >= static_cast<long double>(winEndSample))) {
    return false;
  }
  const qint64 startSample = static_cast<qint64>(std::floor(samplePosition));

  // リサンプリング結果キャッシュを確認（チャンネル数も一致するか検証）
  // Time-remapped output is not linear in startSample, so bypass the cache.
  auto& rc = impl_->resampledCache_;
  {
    std::lock_guard<std::mutex> cacheLock(impl_->resampledCacheMutex_);
    if (!useTimeRemap &&
        rc.startSample == startSample && rc.sampleRate == sampleRate &&
        rc.volume == volume && rc.pan == effPan &&
        rc.clipGainDb == effClipGainDb &&
        rc.fadeInSeconds == impl_->fadeInSeconds_ &&
        rc.fadeOutSeconds == impl_->fadeOutSeconds_ &&
        rc.fadeInCurve == impl_->fadeInCurve_ &&
        rc.fadeOutCurve == impl_->fadeOutCurve_ &&
        rc.trimInSeconds == impl_->trimInSeconds_ &&
        rc.trimOutSeconds == impl_->trimOutSeconds_ &&
        rc.playbackRate == playbackRate &&
        rc.reversed == (impl_->reversed_ && !useTimeRemap) &&
        rc.loopEnabled == loopEnabled &&
        rc.loopCrossfadeSeconds == impl_->loopCrossfadeSeconds_ &&
        rc.deClickRevision == impl_->deClickRevision_ &&
        rc.deClickThresholdDb == impl_->deClickThresholdDb_ &&
        rc.deClickMaxClickSamples == impl_->deClickMaxClickSamples_ &&
        rc.segment.channelCount() >= outChannels &&
        rc.segment.frameCount() >= frameCount) {
      for (int ch = 0; ch < outChannels; ++ch) {
        std::copy_n(rc.segment.channelData[ch].data(), frameCount,
                    outSegment.channelData[ch].data());
      }
      return true;
    }
  }

  int producedFrames = 0;
  const double sourceStep =
      static_cast<double>(impl_->sourceSampleRate_) * playbackRate /
      std::max(1, sampleRate);
  const double loopSpan =
      static_cast<double>(winEndSample - winStartSample);
  const double crossfadeSamples =
      loopEnabled
          ? std::min(loopSpan,
                     static_cast<double>(impl_->loopCrossfadeSeconds_) *
                         static_cast<double>(impl_->sourceSampleRate_))
          : 0.0;
  const auto wrapWindowPosition = [&](double position) {
    if (!loopEnabled || loopSpan <= 0.0) {
      return position;
    }
    double wrapped = std::fmod(position - static_cast<double>(winStartSample),
                                loopSpan);
    if (wrapped < 0.0) {
      wrapped += loopSpan;
    }
    return static_cast<double>(winStartSample) + wrapped;
  };
  const auto sampleAtSourcePosition = [&](double position, int channel) {
    const qint64 frame0 = static_cast<qint64>(std::floor(position));
    if (frame0 < 0 || frame0 >= sourceFrameCount) {
      return 0.0f;
    }
    const qint64 frame1 = frame0 + 1;
    const float frac = static_cast<float>(position - static_cast<double>(frame0));
    const int base0 = static_cast<int>(frame0) * srcChannels;
    const int base1 = frame1 < sourceFrameCount
        ? static_cast<int>(frame1) * srcChannels
        : base0;
    const float s0 =
        srcChannels == 1 ? impl_->pcm()[base0] : impl_->pcm()[base0 + channel];
    const float s1 = frame1 < sourceFrameCount
        ? (srcChannels == 1 ? impl_->pcm()[base1] : impl_->pcm()[base1 + channel])
        : 0.0f;
    return s0 + frac * (s1 - s0);
  };
  for (int i = 0; i < frameCount; ++i) {
    // Non-remap: constant-rate resample from the block start (backwards when
    // reversed). Time-remap: each output frame maps through the remap curve.
    const double srcPos = useTimeRemap
        ? static_cast<double>(getSourceFrameAtCompFrame(
              start.framePosition() + i)) *
              impl_->sourceSampleRate_ / compositionFps
        : impl_->reversed_
            ? static_cast<double>(startSample) - static_cast<double>(i) * sourceStep
            : static_cast<double>(startSample) + static_cast<double>(i) * sourceStep;
    const double wrappedSrcPos =
        loopEnabled && !useTimeRemap ? wrapWindowPosition(srcPos) : srcPos;
    if (!useTimeRemap && impl_->reversed_ && !loopEnabled) {
      if (srcPos >= static_cast<double>(winEndSample)) continue;
      const qint64 srcFrameCheck = static_cast<qint64>(std::floor(srcPos));
      if (srcFrameCheck < winStartSample) break;
    } else if (!loopEnabled) {
      if (wrappedSrcPos < static_cast<double>(winStartSample)) continue;
      const qint64 srcFrameCheck = static_cast<qint64>(std::floor(wrappedSrcPos));
      if (srcFrameCheck >= winEndSample) break;
    }
    const qint64 srcFrame0 = static_cast<qint64>(std::floor(wrappedSrcPos));
    if (srcFrame0 < 0) continue;

    const double sourceTimeSeconds = wrappedSrcPos / std::max(1, impl_->sourceSampleRate_);
    const double windowPosition =
        wrappedSrcPos - static_cast<double>(winStartSample);
    float fade = 1.0f;
    if (impl_->fadeInSeconds_ > 0.0f) {
      const double t = std::clamp(
          (sourceTimeSeconds - winStartSeconds) /
              static_cast<double>(impl_->fadeInSeconds_), 0.0, 1.0);
      fade *= evalFadeCurve(t, impl_->fadeInCurve_);
    }
    if (impl_->fadeOutSeconds_ > 0.0f) {
      const double t = std::clamp(
          (winDurationSeconds -
              (sourceTimeSeconds - winStartSeconds)) /
              static_cast<double>(impl_->fadeOutSeconds_), 0.0, 1.0);
      fade *= evalFadeCurve(t, impl_->fadeOutCurve_);
    }
    const float clipScale = clipGain * fade;
    // Equal-power crossfade across the loop boundary: within the last
    // crossfadeSamples of the window, blend the tail into the window head.
    float crossfadeGain = 1.0f;
    double crossfadePartner = wrappedSrcPos;
    if (crossfadeSamples > 0.0 && windowPosition >= loopSpan - crossfadeSamples) {
      const double progress =
          (windowPosition - (loopSpan - crossfadeSamples)) / crossfadeSamples;
      const double angle = progress * (M_PI * 0.5);
      crossfadeGain = static_cast<float>(std::cos(angle));
      crossfadePartner = static_cast<double>(winStartSample) +
                         (windowPosition - (loopSpan - crossfadeSamples));
    }

    if (srcChannels == 1) {
      float sample = sampleAtSourcePosition(wrappedSrcPos, 0) * volume * clipScale;
      if (crossfadeSamples > 0.0) {
        const double progress =
            (windowPosition - (loopSpan - crossfadeSamples)) / crossfadeSamples;
        const float partnerGain =
            static_cast<float>(std::sin(progress * (M_PI * 0.5)));
        sample = sample * crossfadeGain +
                 sampleAtSourcePosition(crossfadePartner, 0) * volume *
                     clipScale * partnerGain;
      }
      for (int ch = 0; ch < outChannels; ++ch) {
        outSegment.channelData[ch][i] = sample;
      }
    } else {
      // Multi-channel source: interpolate each channel independently
      const int copyCh = std::min(srcChannels, outChannels);
      float partnerGain = 0.0f;
      if (crossfadeSamples > 0.0) {
        const double progress =
            (windowPosition - (loopSpan - crossfadeSamples)) / crossfadeSamples;
        partnerGain =
            static_cast<float>(std::sin(progress * (M_PI * 0.5)));
      }
      for (int ch = 0; ch < copyCh; ++ch) {
        float sample = sampleAtSourcePosition(wrappedSrcPos, ch) * volume *
                       clipScale * crossfadeGain;
        if (crossfadeSamples > 0.0) {
          sample += sampleAtSourcePosition(crossfadePartner, ch) * volume *
                    clipScale * partnerGain;
        }
        outSegment.channelData[ch][i] = sample;
      }
      // Extra output channels remain zero (already zeroed)
    }
    producedFrames = i + 1;
  }

  // Apply de-click ranges mapped from source samples into this block.
  // Non-remap: source advances playbackRate samples per output sample.
  if (producedFrames > 0 && !impl_->deClickRanges_.empty()) {
    const double sourceSamplesPerOutput = useTimeRemap
        ? static_cast<double>(impl_->sourceSampleRate_) / std::max(1, sampleRate)
        : static_cast<double>(impl_->sourceSampleRate_) * playbackRate /
              std::max(1, sampleRate);
    AudioSyncTools deClickTools;
    for (const auto& range : impl_->deClickRanges_) {
      const qint64 rangeStart = std::max(range.first, startSample);
      const qint64 rangeEnd = std::min(range.second,
          startSample + static_cast<qint64>(std::ceil(
              producedFrames * sourceSamplesPerOutput)));
      if (rangeEnd <= rangeStart) continue;
      const qint64 localStart = static_cast<qint64>(std::floor(
          (rangeStart - startSample) / sourceSamplesPerOutput));
      const qint64 localEnd = static_cast<qint64>(std::ceil(
          (rangeEnd - startSample) / sourceSamplesPerOutput));
      const qint64 localCount = std::min<qint64>(producedFrames, localEnd) -
          std::max<qint64>(0, localStart);
      if (localCount > 0) {
        outSegment = deClickTools.deClick(outSegment,
            std::max<qint64>(0, localStart), localCount,
            impl_->deClickThresholdDb_, impl_->deClickMaxClickSamples_);
      }
    }
  }

  // Apply panning only for stereo/mono output (first 2 channels)
  if (outChannels <= 2 && producedFrames > 0) {
    const auto gains = ArtifactCore::AudioPanner::calculateConstantPowerGains(effPan);
    for (int i = 0; i < producedFrames; ++i) {
      if (outChannels >= 1) outSegment.channelData[0][i] *= gains.channelGains[0];
      if (outChannels >= 2) outSegment.channelData[1][i] *= gains.channelGains[1];
    }
  }

  if (producedFrames <= 0) {
    return false;
  }

  if (!useTimeRemap) {
    std::lock_guard<std::mutex> cacheLock(impl_->resampledCacheMutex_);
    rc.startSample = startSample;
    rc.sampleRate = sampleRate;
    rc.volume = volume;
    rc.clipGainDb = effClipGainDb;
    rc.fadeInSeconds = impl_->fadeInSeconds_;
    rc.fadeOutSeconds = impl_->fadeOutSeconds_;
    rc.fadeInCurve = impl_->fadeInCurve_;
    rc.fadeOutCurve = impl_->fadeOutCurve_;
    rc.trimInSeconds = impl_->trimInSeconds_;
    rc.trimOutSeconds = impl_->trimOutSeconds_;
    rc.playbackRate = playbackRate;
    rc.reversed = impl_->reversed_ && !useTimeRemap;
    rc.loopEnabled = loopEnabled;
    rc.loopCrossfadeSeconds = impl_->loopCrossfadeSeconds_;
    rc.deClickRevision = impl_->deClickRevision_;
    rc.deClickThresholdDb = impl_->deClickThresholdDb_;
    rc.deClickMaxClickSamples = impl_->deClickMaxClickSamples_;
    rc.pan = effPan;
    rc.segment.sampleRate = sampleRate;
    rc.segment.layout = outLayout;
    rc.segment.channelData.resize(outChannels);
    rc.segment.setFrameCount(producedFrames);
    for (int ch = 0; ch < outChannels; ++ch) {
      std::copy_n(outSegment.channelData[ch].data(), producedFrames,
                  rc.segment.channelData[ch].data());
    }
  }

  // Time-remapped blocks are produced too; only their caching is skipped.
  return true;
}

} // namespace Artifact
