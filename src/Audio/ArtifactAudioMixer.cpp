module;
#include <utility>

#include <QDebug>
#include <QHash>
#include <QObject>
#include <QSignalBlocker>
#include <QString>
#include <QStringList>
#include <QVector>
#include <wobjectimpl.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

module Artifact.Audio.Mixer;

import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Artifact.Layer.Audio;
import Artifact.Layer.Video;
import Audio.Bus;
import Audio.Mixer;
import Memory.SharedPtr;
import Core.ArtifactString;


namespace Artifact
{
    using namespace ArtifactCore;

namespace
{
struct QObjectDeleteLaterDeleter
{
    template <class T>
    void operator()(T* object) const
    {
        if (object) {
            object->deleteLater();
        }
    }
};

float readLayerVolume(const ArtifactAbstractLayerPtr& layer)
{
    if (!layer) {
        return 1.0f;
    }
    if (auto audioLayer = ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) {
        return audioLayer->volume();
    }
    if (auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
        return static_cast<float>(videoLayer->audioVolume());
    }
    return 1.0f;
}

float readLayerPan(const ArtifactAbstractLayerPtr& layer)
{
    if (!layer) {
        return 0.0f;
    }
    if (auto audioLayer = ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) {
        return audioLayer->pan();
    }
    if (auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
        return static_cast<float>(videoLayer->audioPan());
    }
    return 0.0f;
}

bool readLayerMuted(const ArtifactAbstractLayerPtr& layer)
{
    if (!layer) {
        return false;
    }
    if (auto audioLayer = ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) {
        return audioLayer->isMuted();
    }
    if (auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
        return videoLayer->isAudioMuted();
    }
    return false;
}

void applyLayerVolume(const ArtifactAbstractLayerPtr& layer, const float volume)
{
    if (!layer) {
        return;
    }
    if (auto audioLayer = ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) {
        audioLayer->setVolume(volume);
        return;
    }
    if (auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
        videoLayer->setAudioVolume(volume);
        layer->changed();
    }
}

void applyLayerPan(const ArtifactAbstractLayerPtr& layer, const float pan)
{
    if (!layer) {
        return;
    }
    if (auto audioLayer = ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) {
        audioLayer->setPan(pan);
        return;
    }
    if (auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
        videoLayer->setAudioPan(pan);
        layer->changed();
    }
}

void applyLayerMuted(const ArtifactAbstractLayerPtr& layer, const bool muted)
{
    if (!layer) {
        return;
    }
    if (auto audioLayer = ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) {
        audioLayer->setMuted(muted);
        return;
    }
    if (auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
        videoLayer->setAudioMuted(muted);
        layer->changed();
    }
}

void applyLayerSolo(const ArtifactAbstractLayerPtr& layer, const bool solo)
{
    if (!layer || layer->isSolo() == solo) {
        return;
    }
    layer->setSolo(solo);
    layer->changed();
}

bool supportsMixerLayer(const ArtifactAbstractLayerPtr& layer)
{
    return static_cast<bool>(ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) ||
        static_cast<bool>(ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer));
}

float volumeToMeterDb(const float volume, const bool muted)
{
    if (muted || !std::isfinite(volume) || volume <= 0.0001f) {
        return -60.0f;
    }
    return std::clamp(20.0f * std::log10(volume), -60.0f, 6.02f);
}

float volumeToCoreDb(const float volume)
{
    const float safeVolume = std::isfinite(volume)
        ? std::clamp(volume, 0.0f, 2.0f)
        : 1.0f;
    return 20.0f * std::log10(std::max(0.001f, safeVolume));
}

float safeMeterDb(const float db)
{
    return std::isfinite(db) ? std::clamp(db, -60.0f, 6.02f) : -60.0f;
}
}

    W_OBJECT_IMPL(AudioMixerChannelStrip)
    W_OBJECT_IMPL(AudioMixerMasterBus)
    W_OBJECT_IMPL(AudioMixer)

class AudioMixerChannelStrip::Impl
{
public:
    LayerID layerId_;
    QString layerName_;

    float volume_ = 1.0f;
    float pan_ = 0.0f;
    bool muted_ = false;
    bool solo_ = false;
    bool stereoLinked_ = true;

    QStringList effectChain_;
    float leftLevel_ = -60.0f;
    float rightLevel_ = -60.0f;
    float peakLeft_ = -60.0f;
    float peakRight_ = -60.0f;
    ArtifactCore::SharedPtr<AudioBus> coreBus_;
    QString routingTargetName_ = QStringLiteral("Master");
};

AudioMixerChannelStrip::AudioMixerChannelStrip(QObject* parent)
    : QObject(parent)
    , impl_(new Impl())
{
}

AudioMixerChannelStrip::~AudioMixerChannelStrip()
{
    delete impl_;
}

void AudioMixerChannelStrip::setLayerId(LayerID id)
{
    impl_->layerId_ = id;
}

AudioMixerChannelStrip::LayerID AudioMixerChannelStrip::layerId() const
{
    return impl_->layerId_;
}

void AudioMixerChannelStrip::setLayerName(const QString& name)
{
    impl_->layerName_ = name;
}

QString AudioMixerChannelStrip::layerName() const
{
    return impl_->layerName_;
}

void AudioMixerChannelStrip::setVolume(float volume)
{
    const float clamped = std::isfinite(volume)
        ? std::clamp(volume, 0.0f, 2.0f) : 1.0f;
    if (std::abs(impl_->volume_ - clamped) <= 0.0001f) {
        return;
    }
    impl_->volume_ = clamped;
    Q_EMIT volumeChanged(impl_->volume_);
}

float AudioMixerChannelStrip::volume() const
{
    return impl_->volume_;
}

void AudioMixerChannelStrip::setPan(float pan)
{
    const float clamped = std::isfinite(pan)
        ? std::clamp(pan, -1.0f, 1.0f) : 0.0f;
    if (std::abs(impl_->pan_ - clamped) <= 0.0001f) {
        return;
    }
    impl_->pan_ = clamped;
    Q_EMIT panChanged(impl_->pan_);
}

float AudioMixerChannelStrip::pan() const
{
    return impl_->pan_;
}

void AudioMixerChannelStrip::setMuted(bool muted)
{
    if (impl_->muted_ == muted) {
        return;
    }
    impl_->muted_ = muted;
    Q_EMIT muteChanged(muted);
}

bool AudioMixerChannelStrip::isMuted() const
{
    return impl_->muted_;
}

void AudioMixerChannelStrip::setSolo(bool solo)
{
    if (impl_->solo_ == solo) {
        return;
    }
    impl_->solo_ = solo;
    Q_EMIT soloChanged(solo);
}

bool AudioMixerChannelStrip::isSolo() const
{
    return impl_->solo_;
}

void AudioMixerChannelStrip::setStereoLinked(bool linked)
{
    impl_->stereoLinked_ = linked;
}

bool AudioMixerChannelStrip::isStereoLinked() const
{
    return impl_->stereoLinked_;
}

void AudioMixerChannelStrip::addEffect(const QString& effectId)
{
    impl_->effectChain_.append(effectId);
}

void AudioMixerChannelStrip::removeEffect(int index)
{
    if (index >= 0 && index < impl_->effectChain_.size()) {
        impl_->effectChain_.removeAt(index);
    }
}

void AudioMixerChannelStrip::moveEffect(int from, int to)
{
    if (from >= 0 && from < impl_->effectChain_.size() &&
        to >= 0 && to < impl_->effectChain_.size()) {
        impl_->effectChain_.move(from, to);
    }
}

QStringList AudioMixerChannelStrip::effectChain() const
{
    return impl_->effectChain_;
}

float AudioMixerChannelStrip::leftLevel() const
{
    return impl_->leftLevel_;
}

float AudioMixerChannelStrip::rightLevel() const
{
    return impl_->rightLevel_;
}

float AudioMixerChannelStrip::peakLeft() const
{
    return impl_->peakLeft_;
}

float AudioMixerChannelStrip::peakRight() const
{
    return impl_->peakRight_;
}

void AudioMixerChannelStrip::updateLevels(float left, float right)
{
    const float safeLeft = safeMeterDb(left);
    const float safeRight = safeMeterDb(right);
    impl_->leftLevel_ = safeLeft;
    impl_->rightLevel_ = safeRight;
    impl_->peakLeft_ = std::max(impl_->peakLeft_, safeLeft);
    impl_->peakRight_ = std::max(impl_->peakRight_, safeRight);
    Q_EMIT levelChanged(safeLeft, safeRight);
}

void AudioMixerChannelStrip::resetPeak()
{
    impl_->peakLeft_ = -60.0f;
    impl_->peakRight_ = -60.0f;
}

void AudioMixerChannelStrip::setCoreBus(ArtifactCore::SharedPtr<ArtifactCore::AudioBus> coreBus)
{
    impl_->coreBus_ = std::move(coreBus);
}

ArtifactCore::SharedPtr<ArtifactCore::AudioBus> AudioMixerChannelStrip::coreBus() const
{
    return impl_->coreBus_;
}

void AudioMixerChannelStrip::setRoutingTargetName(const QString& name)
{
    impl_->routingTargetName_ = name.trimmed().isEmpty()
        ? QStringLiteral("Master") : name;
}

QString AudioMixerChannelStrip::routingTargetName() const
{
    return impl_->routingTargetName_;
}

class AudioMixerMasterBus::Impl
{
public:
    float volume_ = 1.0f;
    bool muted_ = false;
    float leftLevel_ = -60.0f;
        float rightLevel_ = -60.0f;
    ArtifactCore::SharedPtr<ArtifactCore::AudioBus> coreBus_;
};

AudioMixerMasterBus::AudioMixerMasterBus(QObject* parent)
    : QObject(parent)
    , impl_(new Impl())
{
}

AudioMixerMasterBus::~AudioMixerMasterBus()
{
    delete impl_;
}

void AudioMixerMasterBus::setVolume(float volume)
{
    const float clamped = std::isfinite(volume)
        ? std::clamp(volume, 0.0f, 2.0f) : 1.0f;
    if (std::abs(impl_->volume_ - clamped) <= 0.0001f) {
        return;
    }
    impl_->volume_ = clamped;
    if (impl_->coreBus_) {
        impl_->coreBus_->setVolume(volumeToCoreDb(clamped));
    }
    Q_EMIT volumeChanged(impl_->volume_);
}

float AudioMixerMasterBus::volume() const
{
    return impl_->volume_;
}

void AudioMixerMasterBus::setMuted(bool muted)
{
    if (impl_->muted_ == muted) {
        return;
    }
    impl_->muted_ = muted;
    if (impl_->coreBus_) {
        impl_->coreBus_->setMute(muted);
    }
    Q_EMIT muteChanged(muted);
}

bool AudioMixerMasterBus::isMuted() const
{
    return impl_->muted_;
}

float AudioMixerMasterBus::leftLevel() const
{
    return impl_->leftLevel_;
}

float AudioMixerMasterBus::rightLevel() const
{
    return impl_->rightLevel_;
}

void AudioMixerMasterBus::updateLevels(float left, float right)
{
    const float safeLeft = safeMeterDb(left);
    const float safeRight = safeMeterDb(right);
    impl_->leftLevel_ = safeLeft;
    impl_->rightLevel_ = safeRight;
    Q_EMIT levelChanged(safeLeft, safeRight);
}

void AudioMixerMasterBus::connectToCoreBus(ArtifactCore::SharedPtr<ArtifactCore::AudioBus> coreBus)
{
    impl_->coreBus_ = coreBus;
    if (coreBus) {
        const float coreVolume = coreBus->getVolume();
        const float linear = std::pow(10.0f, coreVolume / 20.0f);
        impl_->volume_ = std::isfinite(linear)
            ? std::clamp(linear, 0.0f, 2.0f)
            : 1.0f;
        impl_->muted_ = coreBus->isMute();
    } else {
        impl_->volume_ = 1.0f;
        impl_->muted_ = false;
    }
}

ArtifactCore::SharedPtr<ArtifactCore::AudioBus> AudioMixerMasterBus::coreBus() const
{
    return impl_->coreBus_;
}

class AudioMixer::Impl
{
public:
    std::map<LayerID, std::unique_ptr<AudioMixerChannelStrip, QObjectDeleteLaterDeleter>> channelStrips_;
    std::unique_ptr<AudioMixerMasterBus, QObjectDeleteLaterDeleter> masterBus_;
    ArtifactCore::SharedPtr<ArtifactCore::AudioMixer> coreMixer_;
    ArtifactCompositionPtr composition_;
    std::map<LayerID, bool> manualMuted_;
    std::map<LayerID, bool> soloMuted_;
    int sampleRate_ = 44100;
    int bufferSize_ = 512;

    void refreshDerivedLevels() const
    {
        float masterLeft = -60.0f;
        float masterRight = -60.0f;

        for (const auto& pair : channelStrips_) {
            auto* strip = pair.second.get();
            if (!strip) {
                continue;
            }

            const float level = volumeToMeterDb(strip->volume(), strip->isMuted());
            strip->updateLevels(level, level);
            masterLeft = std::max(masterLeft, level);
            masterRight = std::max(masterRight, level);
        }

        if (!masterBus_) {
            return;
        }

        if (masterBus_->isMuted() || channelStrips_.empty()) {
            masterBus_->updateLevels(-60.0f, -60.0f);
            return;
        }

        const float masterGain = volumeToMeterDb(masterBus_->volume(), false);
        masterBus_->updateLevels(
            std::clamp(masterLeft + masterGain, -60.0f, 6.02f),
            std::clamp(masterRight + masterGain, -60.0f, 6.02f));
    }

    void refreshPlaybackLevels(float leftRms, float rightRms) const
    {
        // Per-strip: show local volume‑relative level (master bus gets real RMS)
        for (const auto& pair : channelStrips_) {
            auto* strip = pair.second.get();
            if (!strip) continue;
            if (strip->isMuted()) {
                strip->updateLevels(-60.0f, -60.0f);
                continue;
            }
            // Map local volume [0..2] → dB; this is a reference level, not real RMS
            const float ref = volumeToMeterDb(strip->volume(), false);
            strip->updateLevels(ref, ref);
        }

        if (!masterBus_) {
            return;
        }
        if (masterBus_->isMuted()) {
            masterBus_->updateLevels(-60.0f, -60.0f);
            return;
        }
        // Master bus gets the actual renderer‑side measurement
        masterBus_->updateLevels(leftRms, rightRms);
    }
};

AudioMixer::AudioMixer(QObject* parent)
    : QObject(parent)
    , impl_(new Impl())
{
    impl_->masterBus_ = std::unique_ptr<AudioMixerMasterBus, QObjectDeleteLaterDeleter>(new AudioMixerMasterBus());
    QObject::connect(impl_->masterBus_.get(), &AudioMixerMasterBus::volumeChanged, this,
        [this](const float) {
            impl_->refreshDerivedLevels();
        });
    QObject::connect(impl_->masterBus_.get(), &AudioMixerMasterBus::muteChanged, this,
        [this](const bool) {
            impl_->refreshDerivedLevels();
        });
}

AudioMixer::~AudioMixer()
{
    delete impl_;
}

AudioMixerChannelStrip* AudioMixer::addChannelStrip(LayerID layerId)
{
    auto it = impl_->channelStrips_.find(layerId);
    if (it != impl_->channelStrips_.end()) {
        return it->second.get();
    }

    auto strip = std::unique_ptr<AudioMixerChannelStrip, QObjectDeleteLaterDeleter>(new AudioMixerChannelStrip());
    strip->setLayerId(layerId);
    AudioMixerChannelStrip* ptr = strip.get();
    impl_->channelStrips_[layerId] = std::move(strip);
    Q_EMIT channelStripAdded(layerId);
    return ptr;
}

void AudioMixer::removeChannelStrip(LayerID layerId)
{
    if (impl_->channelStrips_.erase(layerId) > 0) {
        impl_->manualMuted_.erase(layerId);
        impl_->soloMuted_.erase(layerId);
        Q_EMIT channelStripRemoved(layerId);
    }
}

AudioMixerChannelStrip* AudioMixer::getChannelStrip(LayerID layerId)
{
    auto it = impl_->channelStrips_.find(layerId);
    return it != impl_->channelStrips_.end() ? it->second.get() : nullptr;
}

QVector<AudioMixerChannelStrip*> AudioMixer::allChannelStrips() const
{
    QVector<AudioMixerChannelStrip*> result;
    for (const auto& pair : impl_->channelStrips_) {
        result.append(pair.second.get());
    }
    return result;
}

int AudioMixer::channelCount() const
{
    return static_cast<int>(impl_->channelStrips_.size());
}

AudioMixerMasterBus* AudioMixer::masterBus()
{
    return impl_->masterBus_.get();
}

const AudioMixerMasterBus* AudioMixer::masterBus() const
{
    return impl_->masterBus_.get();
}

void AudioMixer::updatePlaybackLevels(float leftRms, float rightRms)
{
    impl_->refreshPlaybackLevels(leftRms, rightRms);
}

void AudioMixer::clearChannelStrips()
{
    for (auto& pair : impl_->channelStrips_) {
        if (impl_->coreMixer_) {
            if (auto coreBus = pair.second->coreBus()) {
                impl_->coreMixer_->removeBus(coreBus);
            }
        }
        pair.second->setCoreBus(nullptr);
    }
    std::vector<LayerID> removedIds;
    removedIds.reserve(impl_->channelStrips_.size());
    for (const auto& pair : impl_->channelStrips_) {
        removedIds.push_back(pair.first);
    }
    for (const auto& id : removedIds) {
        Q_EMIT channelStripRemoved(id);
    }
    impl_->channelStrips_.clear();
    impl_->manualMuted_.clear();
    impl_->soloMuted_.clear();
}

void AudioMixer::connectToCoreMixer(ArtifactCore::SharedPtr<ArtifactCore::AudioMixer> coreMixer)
{
    impl_->coreMixer_ = coreMixer;
    impl_->masterBus_->connectToCoreBus(
        coreMixer ? coreMixer->getMasterBus() : nullptr);
    if (impl_->composition_) {
        syncFromComposition(impl_->composition_);
    }
}

ArtifactCore::SharedPtr<ArtifactCore::AudioMixer> AudioMixer::coreMixer() const
{
    return impl_->coreMixer_;
}

void AudioMixer::syncFromComposition(ArtifactCompositionPtr composition)
{
    impl_->composition_ = composition;
    impl_->manualMuted_.clear();
    impl_->soloMuted_.clear();
    clearChannelStrips();

    if (!composition) {
        impl_->refreshDerivedLevels();
        return;
    }

    for (const auto& layer : composition->allLayer()) {
        if (!layer || !supportsMixerLayer(layer)) {
            continue;
        }

        auto* strip = addChannelStrip(layer->id());
        {
            const QSignalBlocker blocker(strip);
            const QString layerName = layer->layerName().trimmed().isEmpty()
                ? QStringLiteral("Audio Layer")
                : layer->layerName();
            strip->setLayerName(layerName);
            strip->setStereoLinked(true);
            strip->setPan(readLayerPan(layer));
            strip->setVolume(readLayerVolume(layer));
            strip->setMuted(readLayerMuted(layer));
            strip->setSolo(layer->isSolo());

            if (impl_->coreMixer_) {
                auto bus = impl_->coreMixer_->ensureLayerBus(layer->id());
                strip->setCoreBus(bus);
                if (bus) {
                    const auto routeTarget = impl_->coreMixer_->getRoutingTarget(bus);
                    if (routeTarget) {
                        const auto targetName = routeTarget->getName();
                        strip->setRoutingTargetName(QString::fromUtf8(
                            targetName.data(), static_cast<qsizetype>(targetName.length())));
                    } else {
                        strip->setRoutingTargetName(QStringLiteral("Master"));
                    }
                    // Volume and pan stay with the layer, which already applies
                    // them to the PCM it produces. Mute is mirrored because
                    // ArtifactVideoLayer::getAudio never checks its own mute
                    // flag, so the bus is its only mute stage.
                    bus->setMute(readLayerMuted(layer));
                    bus->setSolo(layer->isSolo());
                } else {
                    strip->setRoutingTargetName(QStringLiteral("Master"));
                }
            } else {
                strip->setCoreBus(nullptr);
                strip->setRoutingTargetName(QStringLiteral("Master"));
            }
        }

        QObject::connect(strip, &AudioMixerChannelStrip::volumeChanged, this,
            [this, layer, strip](const float volume) {
                const auto current = impl_->channelStrips_.find(layer->id());
                if (current == impl_->channelStrips_.end() || current->second.get() != strip) {
                    return;
                }
                applyLayerVolume(layer, volume);
                // The layer bus is a routing node, not a second fader stage.
                // applyLayerVolume already writes the layer's volume, which the
                // layer's getAudio applies to the produced PCM; mirroring it
                // here would square the requested gain.
                impl_->refreshDerivedLevels();
            });
        QObject::connect(strip, &AudioMixerChannelStrip::panChanged, this,
            [this, layer, strip](const float pan) {
                const auto current = impl_->channelStrips_.find(layer->id());
                if (current == impl_->channelStrips_.end() || current->second.get() != strip) {
                    return;
                }
                applyLayerPan(layer, pan);
                // The layer bus is a routing node, not a second fader stage.
                // applyLayerPan already writes the layer's pan, which
                // ArtifactAudioLayer::getAudio applies to the produced PCM.
                // Mirroring it onto the bus would pan the signal twice.
                impl_->refreshDerivedLevels();
            });
        QObject::connect(strip, &AudioMixerChannelStrip::muteChanged, this,
            [this, layer, strip](const bool muted) {
                const auto current = impl_->channelStrips_.find(layer->id());
                if (current == impl_->channelStrips_.end() || current->second.get() != strip) {
                    return;
                }
                impl_->manualMuted_[layer->id()] = muted;
                applyLayerMuted(layer, muted);
                if (strip->coreBus()) {
                    strip->coreBus()->setMute(muted);
                }
                updateSoloStates();
            });
        QObject::connect(strip, &AudioMixerChannelStrip::soloChanged, this,
            [this, layer, strip](const bool solo) {
                const auto current = impl_->channelStrips_.find(layer->id());
                if (current == impl_->channelStrips_.end() || current->second.get() != strip) {
                    return;
                }
                applyLayerSolo(layer, solo);
                if (strip->coreBus()) {
                    strip->coreBus()->setSolo(solo);
                }
                updateSoloStates();
            });
    }

    updateSoloStates();
    impl_->refreshDerivedLevels();
}

ArtifactCompositionPtr AudioMixer::composition() const
{
    return impl_->composition_;
}

bool AudioMixer::hasAnySolo() const
{
    for (const auto& pair : impl_->channelStrips_) {
        if (pair.second->isSolo()) {
            return true;
        }
    }
    return false;
}

void AudioMixer::updateSoloStates()
{
    const bool anySolo = hasAnySolo();
    for (const auto& pair : impl_->channelStrips_) {
        auto* strip = pair.second.get();
        if (!strip) {
            continue;
        }

        if (anySolo) {
            if (impl_->manualMuted_.find(pair.first) == impl_->manualMuted_.end()) {
                impl_->manualMuted_[pair.first] = strip->isMuted();
            }
            const bool effectiveMuted = impl_->manualMuted_[pair.first] || !strip->isSolo();
            impl_->soloMuted_[pair.first] = !strip->isSolo();
            if (strip->isMuted() != effectiveMuted) {
                const QSignalBlocker blocker(strip);
                strip->setMuted(effectiveMuted);
            }
        } else if (impl_->soloMuted_.find(pair.first) != impl_->soloMuted_.end()) {
            strip->setMuted(impl_->manualMuted_[pair.first]);
            impl_->soloMuted_.erase(pair.first);
            impl_->manualMuted_.erase(pair.first);
        }
    }
    impl_->refreshDerivedLevels();
}

void AudioMixer::setAllMuted(bool muted)
{
    for (const auto& pair : impl_->channelStrips_) {
        pair.second->setMuted(muted);
    }
    impl_->masterBus_->setMuted(muted);
    impl_->refreshDerivedLevels();
}

void AudioMixer::resetAllPeaks()
{
    for (const auto& pair : impl_->channelStrips_) {
        pair.second->resetPeak();
    }
}

void AudioMixer::setSampleRate(int rate)
{
    impl_->sampleRate_ = rate > 0 ? rate : 44100;
}

int AudioMixer::sampleRate() const
{
    return impl_->sampleRate_;
}

void AudioMixer::setBufferSize(int size)
{
    impl_->bufferSize_ = std::clamp(size, 1, 1 << 20);
}

int AudioMixer::bufferSize() const
{
    return impl_->bufferSize_;
}

} // namespace Artifact
