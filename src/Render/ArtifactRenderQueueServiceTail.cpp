module;
#include <QTransform>
#include <QPointF>
#include <QRectF>
#include <QObject>
#include <QList>
#include <QThread>
#include <QEventLoop>
#include <QDir>
#include <QImage>
#include <QHash>
#include <QSet>
#include <QColor>
#include <QPainter>
#include <QFont>
#include <QSize>
#include <QSizeF>
#include <QMatrix4x4>
#include <Render/SceneShadowProjection.hpp>
#include <QFile>
#include <QDataStream>
#include <QTextOption>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QByteArray>
#include <QVariant>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>
#include <QRegularExpression>
#include <QLoggingCategory>
#include <QProcess>
#include <QUuid>
#include <QCoreApplication>
#include <QTextStream>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <OpenImageIO/typedesc.h>
#include <wobjectimpl.h>
#include <mutex>
#include <map>
#include <iostream>
#include <vector>
#include <string>
#include <unordered_map>
#include <set>
#include <unordered_set>
#include <memory>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <functional>
#include <optional>
#include <utility>
#include <array>
#include <mutex>
#include <thread>
#include <future>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <variant>
#include <any>
#include <atomic>
#include <condition_variable>
#include <queue>
#include <deque>
#include <list>
#include <tuple>
#include <numeric>
#include <regex>
#include <random>

module Artifact.Render.Queue.Service;

import Memory.SharedPtr;
import Frame.Position;
import Artifact.Render.Queue.Job;
import Frame.Debug;
import Core.Diagnostics.Trace;
import Artifact.Project.Manager;
import Artifact.Project.Items;
import Audio.Segment;
import Core.Diagnostics.SessionLedger;
import Memory.SharedPtr;
import Artifact.Render.Queue.Service.Impl;

namespace Artifact {

namespace {

        struct EffectiveRenderFrameRange {
            int startFrame = 0;
            int endFrame = 100;

            int count() const {
                return std::max(0, endFrame - startFrame);
            }
        };


        bool ffmpegExeSupportsEncoder(const QString& ffmpegPath, const QString& encoderName)
        {
            if (ffmpegPath.trimmed().isEmpty() || encoderName.trimmed().isEmpty()) {
                return false;
            }

            QProcess probe;
            probe.setProcessChannelMode(QProcess::MergedChannels);
            probe.start(ffmpegPath, {QStringLiteral("-hide_banner"), QStringLiteral("-encoders")});
            if (!probe.waitForFinished(5000)) {
                probe.kill();
                probe.waitForFinished(1000);
                return false;
            }
            const QString output = QString::fromUtf8(probe.readAllStandardOutput());
            return output.contains(encoderName, Qt::CaseInsensitive);
        }

        QString deriveIntegratedVideoTempPath(const QString& finalOutputPath)
        {
            const QFileInfo info(finalOutputPath);
            const QString suffix = info.suffix().isEmpty() ? QStringLiteral("mp4") : info.suffix();
            const QString baseName = info.completeBaseName().isEmpty()
                ? QStringLiteral("render")
                : info.completeBaseName();
            return info.dir().filePath(QStringLiteral("%1.__video_tmp__.%2").arg(baseName, suffix));
        }

        QString deriveStagedVideoOutputPath(const QString& targetPath)
        {
            const QFileInfo info(targetPath);
            QString stagedName =
                info.completeBaseName() + QStringLiteral(".partial-") +
                QUuid::createUuid().toString(QUuid::WithoutBraces);
            if (!info.suffix().isEmpty()) {
                stagedName += QLatin1Char('.') + info.suffix();
            }
            return info.dir().filePath(stagedName);
        }

        bool promoteStagedVideoOutput(const QString& stagedPath,
                                      const QString& finalPath,
                                      const bool autoVersionOutput,
                                      QString* errorMessage)
        {
            const QFileInfo stagedInfo(stagedPath);
            if (!stagedInfo.isFile() || stagedInfo.size() <= 0) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral(
                        "The encoder did not produce a non-empty staged video file.");
                }
                return false;
            }

            QString backupPath;
            if (QFileInfo::exists(finalPath)) {
                if (autoVersionOutput) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral(
                            "The output path became occupied while encoding; the existing file was preserved.");
                    }
                    return false;
                }
                if (!QFileInfo(finalPath).isFile()) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral(
                            "The output path exists but is not a regular file.");
                    }
                    return false;
                }
                backupPath = finalPath + QStringLiteral(".backup-") +
                    QUuid::createUuid().toString(QUuid::WithoutBraces);
                QFile existingOutput(finalPath);
                if (!existingOutput.rename(backupPath)) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral(
                            "Could not preserve the existing output before replacement.");
                    }
                    return false;
                }
            }

            QFile stagedOutput(stagedPath);
            if (!stagedOutput.rename(finalPath)) {
                QString restoreFailure;
                if (!backupPath.isEmpty()) {
                    QFile backupOutput(backupPath);
                    if (!backupOutput.rename(finalPath)) {
                        restoreFailure = QStringLiteral(
                            " The previous output remains at %1.").arg(backupPath);
                    }
                }
                if (errorMessage) {
                    *errorMessage = QStringLiteral(
                        "Could not move the completed encode to its output path.%1")
                        .arg(restoreFailure);
                }
                return false;
            }
            if (!backupPath.isEmpty() && !QFile::remove(backupPath)) {
                qWarning() << "[RenderQueue] Completed output but could not remove backup"
                           << backupPath;
            }
            return true;
        }

        void removeStagedVideoOutput(const QString& path, const char* context)
        {
            if (path.isEmpty()) {
                return;
            }
            if (!QFile::remove(path) && QFileInfo::exists(path)) {
                qWarning() << "[RenderQueue] Could not remove staged video output"
                           << "context=" << context
                           << "path=" << path;
            }
        }

        QString deriveIntegratedAudioTempPath(const QString& finalOutputPath)
        {
            const QFileInfo info(finalOutputPath);
            const QString baseName = info.completeBaseName().isEmpty()
                ? QStringLiteral("render")
                : info.completeBaseName();
            return info.dir().filePath(QStringLiteral("%1.__audio_tmp__.wav").arg(baseName));
        }

        QString deriveAudioOnlyTempPath(const QString& finalOutputPath)
        {
            const QFileInfo info(finalOutputPath);
            const QString baseName = info.completeBaseName().isEmpty()
                ? QStringLiteral("audio")
                : info.completeBaseName();
            return info.dir().filePath(QStringLiteral("%1.__audio_encode_tmp__.wav").arg(baseName));
        }

        EffectiveRenderFrameRange effectiveRenderRangeForComposition(
            const ArtifactCompositionPtr& composition)
        {
            if (!composition) {
                return {};
            }
            const auto totalRange = composition->frameRange();
            if (totalRange.duration() <= 0) {
                return {};
            }
            return {
                static_cast<int>(std::max<int64_t>(0, totalRange.start())),
                static_cast<int>(std::max<int64_t>(
                    std::max<int64_t>(0, totalRange.start() + 1),
                    totalRange.end()))
            };
        }

        bool writeAudioSegmentAsWav(const QString& filePath,
                                    const ArtifactCore::AudioSegment& segment,
                                    QString* errorMessage,
                                    int bitDepth = 16)
        {
            const int channels = std::max(1, segment.channelCount());
            const int frameCount = segment.frameCount();
            const int sampleRate = std::max(1, segment.sampleRate);
            if (frameCount <= 0 || sampleRate <= 0 || segment.channelData.isEmpty()) {
                if (errorMessage) *errorMessage = QStringLiteral("Audio segment is empty");
                return false;
            }

            QFile file(filePath);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                if (errorMessage) *errorMessage = QStringLiteral("Failed to open audio temp file: %1").arg(filePath);
                return false;
            }

            if (bitDepth != 16 && bitDepth != 24) {
                if (errorMessage) *errorMessage = QStringLiteral("Unsupported WAV bit depth");
                return false;
            }
            const quint32 bytesPerSample = static_cast<quint32>(bitDepth / 8);
            const quint32 dataBytes = static_cast<quint32>(frameCount) * static_cast<quint32>(channels) * bytesPerSample;
            const quint32 riffSize = 36u + dataBytes;

            QDataStream out(&file);
            out.setByteOrder(QDataStream::LittleEndian);

            auto writeTag = [&](const char* tag) {
                if (out.writeRawData(tag, 4) != 4) {
                    return false;
                }
                return true;
            };

            if (!writeTag("RIFF")) return false;
            out << riffSize;
            if (!writeTag("WAVE")) return false;
            if (!writeTag("fmt ")) return false;
            out << quint32(16);
            out << quint16(1);
            out << quint16(channels);
            out << quint32(sampleRate);
            out << quint32(sampleRate * channels * bytesPerSample);
            out << quint16(channels * bytesPerSample);
            out << quint16(bitDepth);
            if (!writeTag("data")) return false;
            out << dataBytes;

            for (int i = 0; i < frameCount; ++i) {
                for (int ch = 0; ch < channels; ++ch) {
                    const float sample = (ch < segment.channelData.size() && i < segment.channelData[ch].size())
                        ? segment.channelData[ch][i]
                        : 0.0f;
                    const float safeSample = std::isfinite(sample) ? sample : 0.0f;
                    const float clamped = std::clamp(safeSample, -1.0f, 1.0f);
                    if (bitDepth == 24) {
                        const qint32 pcm = static_cast<qint32>(std::lround(clamped * 8388607.0f));
                        out << static_cast<quint8>(pcm & 0xff);
                        out << static_cast<quint8>((pcm >> 8) & 0xff);
                        out << static_cast<quint8>((pcm >> 16) & 0xff);
                    } else {
                        const qint16 pcm = static_cast<qint16>(std::lround(clamped * 32767.0f));
                        out << pcm;
                    }
                }
            }

            return out.status() == QDataStream::Ok;
        }

        bool exportCompositionAudioToWav(const ArtifactCompositionPtr& composition,
                                         int startFrame,
                                         int endFrame,
                                         const QString& wavPath,
                                         QString* errorMessage,
                                         int bitDepth = 16)
        {
            if (!composition) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition is null");
                return false;
            }
            if (!composition->hasAudio()) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition has no audio");
                return false;
            }

            const double fps = composition->frameRate().framerate() > 0.0
                ? composition->frameRate().framerate()
                : 30.0;
            const int frameCount = std::max(1, endFrame - startFrame);
            const int sampleRate = 48000;
            qint64 tailSamples = 0;
            if (const auto mixer = composition->getAudioMixer()) {
                tailSamples = std::max<qint64>(0, mixer->graphTailSamples());
            }
            const qint64 baseSamples = static_cast<qint64>(std::ceil(
                (static_cast<double>(frameCount) / fps) * sampleRate));
            const qint64 requestedSamples = baseSamples + tailSamples;
            if (requestedSamples <= 0 || requestedSamples > std::numeric_limits<int>::max()) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio range is too large");
                return false;
            }

            ArtifactCore::AudioSegment segment;
            if (!composition->getAudio(segment, ArtifactCore::FramePosition(startFrame),
                                       static_cast<int>(requestedSamples), sampleRate)) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio extraction failed");
                return false;
            }

            if (segment.channelCount() == 0) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio segment is empty");
                return false;
            }

            return writeAudioSegmentAsWav(wavPath, segment, errorMessage, bitDepth);
        }


} // namespace


    void ArtifactRenderQueueService::pauseAllJobs() {
        impl_->queueManager.pauseAllJobs();
        impl_->shutdownRequested_.store(true, std::memory_order_release);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::cancelAllJobs() {
        impl_->queueManager.cancelAllJobs();
        impl_->shutdownRequested_.store(true, std::memory_order_release);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::getTotalProgress() const {
        return impl_->queueManager.getTotalProgress();
    }

    void ArtifactRenderQueueService::setAllJobsCompletedCallback(std::function<void()> callback) {
        impl_->allJobsCompleted = callback;
    }

    void ArtifactRenderQueueService::setAllJobsRemovedCallback(std::function<void()> callback) {
        impl_->allJobsRemoved = callback;
    }

    void ArtifactRenderQueueService::setQueueReorderedCallback(std::function<void(int, int)> callback) {
        impl_->queueReordered = callback;
    }

    QJsonArray ArtifactRenderQueueService::toJson() const {
        QJsonArray arr;
        const int count = impl_->queueManager.jobCount();
        for (int i = 0; i < count; ++i) {
            arr.append(renderQueueJobToJson(impl_->queueManager.getJob(i)));
        }
        return arr;
    }

    QJsonArray ArtifactRenderQueueService::completedJobHistory() const {
        return impl_->completedHistoryJson(true);
    }

    bool ArtifactRenderQueueService::exportQueueJson(const QString& filePath) const {
        const QString path = filePath.trimmed();
        if (path.isEmpty()) return false;
        const QFileInfo info(path);
        if (!QDir().mkpath(info.absolutePath())) return false;
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
        const QJsonObject root{
            {QStringLiteral("version"), 1},
            {QStringLiteral("jobs"), toJson()},
            {QStringLiteral("history"), completedJobHistory()}
        };
        if (file.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) < 0) {
            file.cancelWriting();
            return false;
        }
        return file.commit();
    }

    bool ArtifactRenderQueueService::importQueueJson(const QString& filePath) {
        const QString path = filePath.trimmed();
        if (path.isEmpty()) return false;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return false;
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) return false;
        const QJsonValue jobs = document.object().value(QStringLiteral("jobs"));
        if (!jobs.isArray()) return false;
        fromJson(jobs.toArray());
        const QJsonValue history = document.object().value(QStringLiteral("history"));
        if (history.isArray()) {
            impl_->restoreCompletedHistory(history.toArray());
            impl_->markCompletedHistoryChanged();
        }
        impl_->persistCompletedHistoryState();
        impl_->persistQueueState();
        return true;
    }

    void ArtifactRenderQueueService::clearCompletedJobHistory() {
        impl_->completedHistory.clear();
        impl_->markCompletedHistoryChanged();
        impl_->persistCompletedHistoryState();
        impl_->persistQueueState();
    }

    bool ArtifactRenderQueueService::requeueCompletedHistoryAt(int historyIndex) {
        if (historyIndex < 0 || historyIndex >= impl_->completedHistory.size()) return false;
        ArtifactRenderJob job = impl_->completedHistory.at(historyIndex).job;
        job.status = ArtifactRenderJob::Status::Pending;
        job.progress = 0;
        job.errorMessage.clear();
        const QString baseName = job.jobName.trimmed().isEmpty()
            ? job.compositionName.trimmed() : job.jobName.trimmed();
        job.jobName = baseName + QStringLiteral(" / Requeue");
        impl_->queueManager.addJob(job);
        impl_->syncCoreQueueModel();
        return true;
    }

    void ArtifactRenderQueueService::fromJson(const QJsonArray& arr) {
        impl_->queueManager.removeAllJobs();
        constexpr qsizetype kMaxRestoredJobs = 10000;
        qsizetype restoredJobs = 0;
        for (const auto& value : arr) {
            if (restoredJobs >= kMaxRestoredJobs) break;
            if (!value.isObject()) continue;

            ArtifactRenderJob job = renderQueueJobFromJson(value.toObject());
            // A process cannot safely restore an in-flight render thread. Queue
            // imports also restart completed/failed jobs in a pending state.
            job.status = ArtifactRenderJob::Status::Pending;
            job.progress = 0;
            impl_->queueManager.addJob(job);
            ++restoredJobs;
        }
    }

    void ArtifactRenderQueueService::clearQueueForLoad() {
        impl_->queueManager.removeAllJobs();
    }

    int ArtifactRenderQueueService::addAllCompositions()
    {
        auto& pm = ArtifactProjectManager::getInstance();
        const auto items = pm.projectItems();
        int added = 0;
        QString desktop = QStandardPaths::writableLocation(
            QStandardPaths::DesktopLocation);
        if (desktop.trimmed().isEmpty()) desktop = QDir::homePath();
        const QString timestamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));

        for (const auto* item : items) {
            if (!item || item->type() != eProjectItemType::Composition) continue;
            const auto* compItem = static_cast<const CompositionItem*>(item);
            if (compItem->compositionId == ArtifactCore::CompositionID::Nil()) continue;

            const auto found = pm.findComposition(compItem->compositionId);
            if (!found.success) continue;
            auto comp = found.ptr.lock();
            if (!comp) continue;

            const auto& settings = comp->settings();
            ArtifactRenderJob job;
            job.compositionId = compItem->compositionId;
            job.compositionName = item->name.toQString();
            job.outputFormat = QStringLiteral("MP4");
            job.codec = QStringLiteral("H.264");
            job.codecProfile = QStringLiteral("high");
            job.encoderBackend = QStringLiteral("auto");
            job.renderBackend = QStringLiteral("auto");
            job.resolutionWidth = settings.compositionSize().width();
            job.resolutionHeight = settings.compositionSize().height();
            job.frameRate = comp->frameRate().framerate();
            job.bitrate = 8000;
            const auto range = effectiveRenderRangeForComposition(comp);
            job.startFrame = std::max(0, range.startFrame);
            job.endFrame = std::max(job.startFrame + 1, range.endFrame);

            const QString safeName = item->name.toQString().trimmed().isEmpty()
                ? QStringLiteral("Composition_%1").arg(added + 1)
                : item->name.toQString().trimmed();
            job.outputPath = QDir(desktop).filePath(
                QStringLiteral("%1_%2.mp4").arg(safeName, timestamp));

            impl_->queueManager.addJob(job);
            ++added;
        }
        return added;
    }

    int ArtifactRenderQueueService::addCompositions(const QList<ArtifactCore::CompositionID>& compIds)
    {
        auto& pm = ArtifactProjectManager::getInstance();
        int added = 0;
        QString desktop = QStandardPaths::writableLocation(
            QStandardPaths::DesktopLocation);
        if (desktop.trimmed().isEmpty()) desktop = QDir::homePath();
        const QString timestamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));

        for (const auto& compId : compIds) {
            if (compId == ArtifactCore::CompositionID::Nil()) continue;
            const auto found = pm.findComposition(compId);
            if (!found.success) continue;
            auto comp = found.ptr.lock();
            if (!comp) continue;

            const auto& settings = comp->settings();
            ArtifactRenderJob job;
            job.compositionId = compId;
            job.compositionName = comp->settings().compositionName().toQString();
            job.outputFormat = QStringLiteral("MP4");
            job.codec = QStringLiteral("H.264");
            job.codecProfile = QStringLiteral("high");
            job.encoderBackend = QStringLiteral("auto");
            job.renderBackend = QStringLiteral("auto");
            job.resolutionWidth = settings.compositionSize().width();
            job.resolutionHeight = settings.compositionSize().height();
            job.frameRate = comp->frameRate().framerate();
            job.bitrate = 8000;
            const auto range = effectiveRenderRangeForComposition(comp);
            job.startFrame = std::max(0, range.startFrame);
            job.endFrame = std::max(job.startFrame + 1, range.endFrame);

            const QString safeName = job.compositionName.trimmed().isEmpty()
                ? QStringLiteral("Composition_%1").arg(added + 1)
                : job.compositionName.trimmed();
            job.outputPath = QDir(desktop).filePath(
                QStringLiteral("%1_%2.mp4").arg(safeName, timestamp));

            impl_->queueManager.addJob(job);
            ++added;
        }
        return added;
    }

    QImage ArtifactRenderQueueService::lastRenderedFrame() const {
        ArtifactCore::TraceLockScope traceLock(QStringLiteral("ArtifactRenderQueueService::previewMutex_"));
        std::lock_guard<std::mutex> lock(impl_->previewMutex_);
        impl_->previewUpdatePending_.store(false, std::memory_order_release);
        return impl_->lastPreviewFrame_;
    }

    int ArtifactRenderQueueService::lastRenderedFrameNumber() const {
        ArtifactCore::TraceLockScope traceLock(QStringLiteral("ArtifactRenderQueueService::previewMutex_"));
        std::lock_guard<std::mutex> lock(impl_->previewMutex_);
        return impl_->lastPreviewFrameNumber_;
    }

    int ArtifactRenderQueueService::lastRenderedJobIndex() const {
        ArtifactCore::TraceLockScope traceLock(QStringLiteral("ArtifactRenderQueueService::previewMutex_"));
        std::lock_guard<std::mutex> lock(impl_->previewMutex_);
        return impl_->lastPreviewJobIndex_;
    }

    void ArtifactRenderQueueService::setRenderBackend(RenderBackend backend) {
        impl_->renderBackend_ = static_cast<Impl::RenderBackend>(backend);
    }

    ArtifactRenderQueueService::RenderBackend ArtifactRenderQueueService::renderBackend() const {
        return static_cast<RenderBackend>(impl_->renderBackend_);
    }

    void ArtifactRenderQueueService::setTileRenderMode(TileRenderMode mode) {
        impl_->tileRenderMode_ = mode;
    }

    ArtifactRenderQueueService::TileRenderMode ArtifactRenderQueueService::tileRenderMode() const {
        return impl_->tileRenderMode_;
    }

    void ArtifactRenderQueueService::setTileSize(int pixels) {
        impl_->tileSize_ = std::max(64, pixels);
    }

    int ArtifactRenderQueueService::tileSize() const {
        return impl_->tileSize_;
    }

    ArtifactCore::FrameDebugSnapshot ArtifactRenderQueueService::frameDebugSnapshot() const {
        struct TraceScopeGuard {
            ArtifactCore::TraceScopeRecord scope;
            QElapsedTimer timer;
            TraceScopeGuard() {
                scope.name = QStringLiteral("ArtifactRenderQueueService::frameDebugSnapshot");
                scope.domain = ArtifactCore::TraceDomain::Event;
                timer.start();
            }
            ~TraceScopeGuard() {
                scope.endNs = timer.nsecsElapsed();
                if (scope.endNs <= scope.startNs) {
                    scope.endNs = scope.startNs + 1;
                }
                ArtifactCore::TraceRecorder::instance().recordScope(scope);
            }
        } traceGuard;

        ArtifactCore::FrameDebugSnapshot snapshot;
        snapshot.frame = ArtifactCore::FramePosition(lastRenderedFrameNumber());
        snapshot.timestampMs = static_cast<std::int64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count());
        snapshot.compositionName = QStringLiteral("<render-queue>");
        snapshot.selectedLayerName = QStringLiteral("<none>");
        snapshot.renderLastFrameMs = 0.0;
        snapshot.renderAverageFrameMs = 0.0;
        snapshot.renderBackend = [this]() {
            switch (renderBackend()) {
            case RenderBackend::CPU: return QStringLiteral("cpu");
            case RenderBackend::GPU: return QStringLiteral("gpu");
            case RenderBackend::Auto:
            default: return QStringLiteral("auto");
            }
        }();
        snapshot.playbackState = QStringLiteral("stopped");
        snapshot.compareMode = ArtifactCore::FrameDebugCompareMode::Disabled;

        const int totalJobs = jobCount();
        for (int i = 0; i < totalJobs; ++i) {
            const QString status = jobStatusAt(i);
            if (status.contains(QStringLiteral("fail"), Qt::CaseInsensitive) ||
                status.contains(QStringLiteral("error"), Qt::CaseInsensitive)) {
                snapshot.failed = true;
                snapshot.failureReason = jobErrorMessageAt(i);
                break;
            }
        }
        ArtifactCore::TraceRecorder::instance().recordFrameDebugSnapshot(snapshot);
        return snapshot;
    }

    const ArtifactCore::SessionLedger& ArtifactRenderQueueService::sessionLedger() const {
        return impl_->sessionLedger_;
    }

    ArtifactCore::SessionLedger& ArtifactRenderQueueService::sessionLedger() {
        return impl_->sessionLedger_;
    }





















} // namespace Artifact
