module;
#include <utility>
#include <QThread>
#include <QTimer>
#include <QDateTime>
#include <QDir>
#include <QStandardPaths>
#include <QObject>
#include <QDebug>
#include <cstdlib>
#include <cmath>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <wobjectdefs.h>
#include <wobjectimpl.h>
#include <memory>
module Artifact.Audio.ScrubController;

import Audio.Cache;
import Audio.Segment;
import AudioRenderer;
import Event.Bus;
import Frame.Position;
import Artifact.Composition.Abstract;
import Core.Diagnostics.ProjectDiagnostic;
import Core.FastSettingsStore;

namespace Artifact
{
    using namespace ArtifactCore;

    static void publishAudioScrubChanged(AudioScrubChangeKind kind,
                                         FramePosition frame = FramePosition(0),
                                         int latencyMs = 0)
    {
        globalEventBus().publish(AudioScrubChangedEvent{
            kind, std::move(frame), latencyMs});
    }

    static constexpr int kScrubFrameCount = 2400;
    static constexpr int kScrubSampleRate = 48000;

    AudioSegment resampleScrubSegment(const AudioSegment& source,
                                       const int targetSampleRate)
    {
        if (targetSampleRate <= 0 || source.sampleRate <= 0 ||
            source.sampleRate == targetSampleRate || source.frameCount() <= 0) {
            return source;
        }

        const int sourceFrames = source.frameCount();
        const double requestedFrames = static_cast<double>(sourceFrames) *
            static_cast<double>(targetSampleRate) / source.sampleRate;
        if (!std::isfinite(requestedFrames) ||
            requestedFrames > std::numeric_limits<int>::max()) {
            return {};
        }

        const int targetFrames = std::max(
            1, static_cast<int>(std::llround(requestedFrames)));
        AudioSegment result = source;
        result.sampleRate = targetSampleRate;
        for (int channel = 0; channel < source.channelCount(); ++channel) {
            const auto& input = source.channelData[channel];
            auto& output = result.channelData[channel];
            output.resize(targetFrames);
            const int inputFrames = std::min(
                sourceFrames, static_cast<int>(input.size()));
            if (inputFrames <= 0) {
                std::fill(output.begin(), output.end(), 0.0f);
                continue;
            }
            for (int frame = 0; frame < targetFrames; ++frame) {
                const double sourcePosition = static_cast<double>(frame) *
                    source.sampleRate / targetSampleRate;
                const double clampedPosition = std::clamp(
                    sourcePosition, 0.0, static_cast<double>(inputFrames - 1));
                const int first = static_cast<int>(std::floor(clampedPosition));
                const int second = std::min(inputFrames - 1, first + 1);
                const float fraction = static_cast<float>(
                    clampedPosition - first);
                output[frame] = input[first] * (1.0f - fraction) +
                    input[second] * fraction;
            }
        }
        return result;
    }

    // ──────────────────────────────────────────
    // ScrubWorker — runs on dedicated worker thread
    // Pure data access only (no QObject APIs beyond Qt core)
    // ──────────────────────────────────────────
    class ScrubWorker : public QObject
    {
        W_OBJECT(ScrubWorker)
    public:
        void setCache(AudioCache* cache) { cache_ = cache; }

        void checkFrame(int64_t frame)
        {
            if (!cache_) return;
            AudioSegment segment;
            if (!cache_->getCached(frame, segment)) {
                Q_EMIT cacheMiss(FramePosition(frame));
            }
        }

        void cacheMiss(FramePosition frame) W_SIGNAL(cacheMiss, frame);

    private:
        AudioCache* cache_ = nullptr;
    };

    W_OBJECT_IMPL(ScrubWorker)

    // ──────────────────────────────────────────
    // ArtifactAudioScrubController
    // ──────────────────────────────────────────
    class ArtifactAudioScrubController::Impl
    {
    public:
        QThread workerThread;
        ScrubWorker* worker = nullptr;
        QTimer* debounceTimer = nullptr;

        bool enabled = true;
        bool scrubActive = false;
        int latencyTarget_ = 10;
        float volumeScale_ = 0.5f;
        int measureLatencyMs_ = 0;

        int64_t lastFrame_ = -1;
        int64_t pendingFrame_ = -1;
        qint64 lastFrameTime_ = 0;
        float currentSpeedFps_ = 0.0f;

        std::unique_ptr<AudioRenderer> audioRenderer_;
        ArtifactCompositionPtr composition_;

        bool deviceOpenFailed_ = false;

        void onDebounceTick()
        {
            if (!scrubActive || pendingFrame_ < 0) return;

            const int64_t f = pendingFrame_;
            pendingFrame_ = -1;

            if (!audioRenderer_ || !composition_) return;

            if (!audioRenderer_->isDeviceOpen()) {
                if (!audioRenderer_->openDevice(QStringLiteral(""))) {
                    deviceOpenFailed_ = true;
                    return;
                }
                deviceOpenFailed_ = false;
            }

            AudioSegment segment;
            if (!composition_->getAudio(segment, FramePosition(f),
                                        kScrubFrameCount, kScrubSampleRate)) {
                publishAudioScrubChanged(AudioScrubChangeKind::CacheMiss,
                                         FramePosition(f));
                return;
            }

            const float vol = calcScrubVolume();
            if (vol < 0.001f) return;

            for (auto& ch : segment.channelData) {
                for (auto& s : ch) {
                    const float input = std::isfinite(s) ? s : 0.0f;
                    const float scaled = input * vol;
                    s = std::isfinite(scaled)
                        ? scaled
                        : std::copysign(std::numeric_limits<float>::max(), scaled);
                }
            }

            const AudioSegment outputSegment = resampleScrubSegment(
                segment, audioRenderer_->sampleRate());

            if (!audioRenderer_->isActive()) {
                bool queued = false;
                if (audioRenderer_->bufferedFrames() <= kScrubFrameCount * 2) {
                    queued = audioRenderer_->enqueue(outputSegment);
                }
                // Do not start an empty renderer when enqueue rejected the
                // first scrub segment.  An existing buffer may still be
                // drained, so preserve startup for that case.
                if (queued || audioRenderer_->bufferedFrames() > 0) {
                    audioRenderer_->start();
                }
            } else {
                audioRenderer_->enqueue(outputSegment);
            }
        }

        float calcScrubVolume() const
        {
            if (!scrubActive || lastFrame_ < 0 || lastFrameTime_ <= 0) {
                return 0.0f;
            }
            const float v = std::max(0.0f, currentSpeedFps_);
            if (v < 0.35f) return 0.0f;
            const float normalized = std::clamp(v / 18.0f, 0.0f, 1.0f);
            const float eased = normalized * normalized * (3.0f - 2.0f * normalized);
            const float vol = (0.22f + 0.78f * eased) * volumeScale_;
            return qBound(0.0f, vol, volumeScale_);
        }

        void updateSpeed(int64_t currentFrame, qint64 nowMs)
        {
            if (lastFrame_ >= 0 && lastFrameTime_ > 0) {
                const qint64 dt = nowMs - lastFrameTime_;
                if (dt > 0) {
                    const auto current = static_cast<std::uint64_t>(currentFrame);
                    const auto previous = static_cast<std::uint64_t>(lastFrame_);
                    const std::uint64_t df = currentFrame >= lastFrame_
                        ? current - previous : previous - current;
                    const double speed = static_cast<double>(df) * 1000.0 / dt;
                    currentSpeedFps_ = std::isfinite(speed)
                        ? static_cast<float>(std::min(
                            speed,
                            static_cast<double>(std::numeric_limits<float>::max())))
                        : 0.0f;
                }
            } else {
                currentSpeedFps_ = 0.0f;
            }
        }

        void updateDebounceInterval()
        {
            // Keep scrub response aligned with the configured latency target.
            // Lower targets react faster; higher targets trade responsiveness for stability.
            const int intervalMs = qBound(1, latencyTarget_, 33);
            if (debounceTimer && debounceTimer->interval() != intervalMs) {
                debounceTimer->setInterval(intervalMs);
            }
        }

        ~Impl()
        {
            if (audioRenderer_) {
                if (audioRenderer_->isActive()) audioRenderer_->stop();
                audioRenderer_->closeDevice();
            }
            workerThread.quit();
            workerThread.wait();
            delete worker;
        }
    };

    W_OBJECT_IMPL(ArtifactAudioScrubController)

    ArtifactAudioScrubController& ArtifactAudioScrubController::instance()
    {
        static ArtifactAudioScrubController inst;
        return inst;
    }

    ArtifactAudioScrubController::ArtifactAudioScrubController(QObject* parent)
        : QObject(parent), impl_(new Impl)
    {
        impl_->worker = new ScrubWorker();
        impl_->worker->moveToThread(&impl_->workerThread);

        impl_->debounceTimer = new QTimer(this);
        impl_->debounceTimer->setSingleShot(false);
        impl_->updateDebounceInterval();
        QObject::connect(impl_->debounceTimer, &QTimer::timeout,
                         this, [this]() { impl_->onDebounceTick(); });

        QObject::connect(impl_->worker, &ScrubWorker::cacheMiss,
                         this, [this](FramePosition frame) {
                             publishAudioScrubChanged(
                                 AudioScrubChangeKind::CacheMiss,
                                 std::move(frame));
                         });

        impl_->audioRenderer_ = std::make_unique<AudioRenderer>();
        impl_->workerThread.start();

        loadSettings();
    }

    ArtifactAudioScrubController::~ArtifactAudioScrubController()
    {
        delete impl_;
    }

    void ArtifactAudioScrubController::setComposition(ArtifactCompositionPtr comp)
    {
        if (impl_->scrubActive) {
            stopScrub();
        }
        impl_->composition_ = std::move(comp);
    }

    void ArtifactAudioScrubController::setEnabled(bool enabled)
    {
        impl_->enabled = enabled;
        if (!enabled && impl_->scrubActive) {
            stopScrub();
        }
    }

    bool ArtifactAudioScrubController::isEnabled() const
    {
        return impl_->enabled;
    }

    void ArtifactAudioScrubController::setLatencyTargetMs(int ms)
    {
        impl_->latencyTarget_ = qBound(5, ms, 200);
        impl_->updateDebounceInterval();
    }

    int ArtifactAudioScrubController::latencyTargetMs() const
    {
        return impl_->latencyTarget_;
    }

    void ArtifactAudioScrubController::setVolumeScale(float scale)
    {
        impl_->volumeScale_ = std::isfinite(scale)
            ? qBound(0.0f, scale, 1.0f) : 0.5f;
    }

    float ArtifactAudioScrubController::volumeScale() const
    {
        return impl_->volumeScale_;
    }

    void ArtifactAudioScrubController::startScrub()
    {
        if (!impl_->enabled) return;
        // A new drag must never replay audio queued by the previous drag.
        // stopScrub() normally clears this buffer, but clearing here as well
        // makes restart/re-entry safe when the caller starts without a stop.
        if (impl_->audioRenderer_) {
            impl_->audioRenderer_->clearBuffer();
        }
        impl_->deviceOpenFailed_ = false;
        impl_->scrubActive = true;
        impl_->lastFrame_ = -1;
        impl_->pendingFrame_ = -1;
        impl_->lastFrameTime_ = 0;
        impl_->currentSpeedFps_ = 0.0f;
        publishAudioScrubChanged(AudioScrubChangeKind::Started);
    }

    void ArtifactAudioScrubController::stopScrub()
    {
        impl_->scrubActive = false;
        impl_->debounceTimer->stop();
        impl_->pendingFrame_ = -1;
        impl_->lastFrame_ = -1;
        impl_->lastFrameTime_ = 0;
        impl_->currentSpeedFps_ = 0.0f;
        if (impl_->audioRenderer_) {
            impl_->audioRenderer_->clearBuffer();
        }
        publishAudioScrubChanged(AudioScrubChangeKind::Stopped);
    }

    void ArtifactAudioScrubController::updateScrubPosition(FramePosition frame)
    {
        if (!impl_->scrubActive || !impl_->enabled) return;

        const int64_t f = frame.framePosition();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();

        impl_->pendingFrame_ = f;
        impl_->updateSpeed(f, now);

        if (impl_->lastFrame_ >= 0 && impl_->lastFrameTime_ > 0) {
            const qint64 elapsed = now - impl_->lastFrameTime_;
            impl_->measureLatencyMs_ = static_cast<int>(std::clamp<qint64>(
                elapsed, 0, std::numeric_limits<int>::max()));
            publishAudioScrubChanged(AudioScrubChangeKind::LatencyUpdated,
                                     FramePosition(0),
                                     impl_->measureLatencyMs_);
        }
        impl_->lastFrame_ = f;
        impl_->lastFrameTime_ = now;

        if (!impl_->debounceTimer->isActive()) {
            impl_->debounceTimer->start();
        }
    }

    bool ArtifactAudioScrubController::isScrubbing() const
    {
        return impl_->scrubActive;
    }

    int ArtifactAudioScrubController::latencyMs() const
    {
        return impl_->measureLatencyMs_;
    }

    float ArtifactAudioScrubController::scrubSpeedFps() const
    {
        return impl_->currentSpeedFps_;
    }

    float ArtifactAudioScrubController::scrubVolume() const
    {
        return impl_->calcScrubVolume();
    }

    static QString scrubSettingsPath()
    {
        const QString appData = QStandardPaths::writableLocation(
            QStandardPaths::AppLocalDataLocation);
        return QDir(appData).filePath(QStringLiteral("audio_scrub.cbor"));
    }

    void ArtifactAudioScrubController::loadSettings()
    {
        FastSettingsStore store(scrubSettingsPath());
        setEnabled(store.valueBool(QStringLiteral("scrub.enabled"), true));
        setLatencyTargetMs(static_cast<int>(
            store.valueInt64(QStringLiteral("scrub.latencyMs"), 10)));
        setVolumeScale(static_cast<float>(
            store.value(QStringLiteral("scrub.volumeScale"), 0.5).toDouble()));
    }

    void ArtifactAudioScrubController::saveSettings()
    {
        FastSettingsStore store(scrubSettingsPath());
        store.setValue(QStringLiteral("scrub.enabled"), isEnabled());
        store.setValue(QStringLiteral("scrub.latencyMs"), latencyTargetMs());
        store.setValue(QStringLiteral("scrub.volumeScale"), volumeScale());
        store.sync();
    }

    std::vector<ArtifactCore::ProjectDiagnostic> ArtifactAudioScrubController::gatherDiagnostics() const
    {
        std::vector<ArtifactCore::ProjectDiagnostic> result;

        if (!impl_->enabled) {
            ProjectDiagnostic diag(
                DiagnosticSeverity::Info,
                DiagnosticCategory::Audio,
                QStringLiteral("Audio scrubbing is off"));
            diag.setDescription(QStringLiteral(
                "Timeline drag will stay silent until audio scrubbing is enabled."));
            diag.setFixAction(QStringLiteral("Enable audio scrubbing in Settings"));
            result.push_back(std::move(diag));
        }

        if (impl_->measureLatencyMs_ > 50) {
            ProjectDiagnostic diag(
                DiagnosticSeverity::Warning,
                DiagnosticCategory::Performance,
                QStringLiteral("Audio scrub latency is high: %1 ms")
                    .arg(impl_->measureLatencyMs_));
            diag.setDescription(QStringLiteral(
                "Audio scrub response is above the 50 ms warning threshold."));
            diag.setFixAction(QStringLiteral(
                "Lower the latency target in Settings > Audio > Scrubbing"));
            result.push_back(std::move(diag));
        }

        if (impl_->deviceOpenFailed_) {
            ProjectDiagnostic diag(
                DiagnosticSeverity::Warning,
                DiagnosticCategory::Audio,
                QStringLiteral("Audio scrub output device could not open"));
            diag.setDescription(QStringLiteral(
                "The scrub controller could not open an audio output device, so scrub playback is silent."));
            diag.setFixAction(QStringLiteral(
                "Check audio device configuration in system settings"));
            result.push_back(std::move(diag));
        }

        return result;
    }

} // namespace Artifact
