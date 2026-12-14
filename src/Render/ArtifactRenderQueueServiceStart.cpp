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
import Audio.Segment;
import Render.Queue.Manager;
import Artifact.Layer.Abstract;
import Artifact.Event.Effects.Types;
import Artifact.Render.Queue.Encoder;
import Artifact.Render.Queue.Job;
import Artifact.Render.CompositionViewDrawing;
import Artifact.Render.GPUTextureCacheManager;
import Media.Encoder.FFmpegAudioEncoder;
import IO.VectorExport;
import Artifact.Layer.FormParticle;
import Artifact.Layer.Procedural3D;
import Memory.SharedPtr;
import Artifact.Render.Queue.Service.Impl;

namespace Artifact {

namespace {

        QString deriveAudioOnlyTempPath(const QString& finalOutputPath)
        {
            const QFileInfo info(finalOutputPath);
            const QString baseName = info.completeBaseName().isEmpty()
                ? QStringLiteral("audio")
                : info.completeBaseName();
            return info.dir().filePath(QStringLiteral("%1.__audio_encode_tmp__.wav").arg(baseName));
        }
        QString deriveIntegratedAudioTempPath(const QString& finalOutputPath)
        {
            const QFileInfo info(finalOutputPath);
            const QString baseName = info.completeBaseName().isEmpty()
                ? QStringLiteral("render")
                : info.completeBaseName();
            return info.dir().filePath(QStringLiteral("%1.__audio_tmp__.wav").arg(baseName));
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


    void ArtifactRenderQueueService::startAllJobs() {
        if (impl_->isRendering_.exchange(true, std::memory_order_acq_rel)) {
            impl_->publishLogNotice(QStringLiteral(
                "Render is already in progress; start request ignored."));
            return;
        }
        impl_->shutdownRequested_.store(false, std::memory_order_release);

        if (!impl_->selectiveRun_) {
            impl_->expandSelectedFrameRanges();
            impl_->expandEnabledRenderPasses();
        }

        // Promote only the jobs participating in this run.  A selective run
        // must leave unrelated Pending jobs untouched for a later launch.
        if (impl_->selectiveRun_) {
            for (const int index : impl_->selectiveJobIndices_) {
                impl_->queueManager.startRendering(index);
            }
        } else {
            impl_->queueManager.startAllJobs();
        }
        impl_->syncCoreQueueModel();

        // 既存のワーカースレッドがあれば待機
        if (impl_->workerThread_.joinable()) {
            impl_->workerThread_.join();
        }
        impl_->beginEncodeSessionCapture();

        // UI スレッドをブロックしないよう、ワーカースレッドで実行
        impl_->workerThread_ = std::thread([this]() {
            try {
                const int count = impl_->queueManager.jobCount();
                auto anyFailure = ArtifactCore::makeShared<std::atomic_bool>(false);
                std::unordered_set<int> completedJobs;
                std::unordered_set<int> failedJobs;
                std::vector<int> jobOrder;
                jobOrder.reserve(count);
                std::vector<bool> emitted(static_cast<size_t>(count), false);
                for (int orderIndex = 0; orderIndex < count; ++orderIndex) {
                    int selected = -1;
                    for (int candidate = 0; candidate < count; ++candidate) {
                        if (emitted[static_cast<size_t>(candidate)]) continue;
                        const auto candidateJob = impl_->queueManager.getJob(candidate);
                        bool prerequisitesEmitted = true;
                        for (const QString& dependency : candidateJob.dependsOn) {
                            for (int prerequisite = 0; prerequisite < count; ++prerequisite) {
                                if (!emitted[static_cast<size_t>(prerequisite)] &&
                                    impl_->queueManager.getJob(prerequisite).jobName == dependency) {
                                    prerequisitesEmitted = false;
                                    break;
                                }
                            }
                            if (!prerequisitesEmitted) break;
                        }
                        if (!prerequisitesEmitted) continue;
                        if (selected < 0 || candidateJob.priority >
                                impl_->queueManager.getJob(selected).priority) {
                            selected = candidate;
                        }
                    }
                    if (selected < 0) {
                        for (int candidate = 0; candidate < count; ++candidate) {
                            if (!emitted[static_cast<size_t>(candidate)]) {
                                selected = candidate;
                                break;
                            }
                        }
                    }
                    if (selected < 0) break;
                    emitted[static_cast<size_t>(selected)] = true;
                    jobOrder.push_back(selected);
                }
                for (const int i : jobOrder) {
                if (impl_->shutdownRequested_.load(std::memory_order_acquire)) break;

                const auto job = impl_->queueManager.getJob(i);
                if (impl_->selectiveRun_ &&
                    !impl_->selectiveJobIndices_.contains(i)) {
                    continue;
                }
                if (job.status != ArtifactRenderJob::Status::Rendering &&
                    job.status != ArtifactRenderJob::Status::Pending) {
                    continue;
                }

                bool dependenciesReady = true;
                bool dependencyFailed = false;
                QString dependencyFailureReason;
                for (const QString& dependency : job.dependsOn) {
                    bool completed = false;
                    bool found = false;
                    for (int candidate = 0; candidate < count; ++candidate) {
                        const auto dependencyJob = impl_->queueManager.getJob(candidate);
                        if (dependencyJob.jobName == dependency) {
                            found = true;
                            if (completedJobs.contains(candidate)
                                || dependencyJob.status == ArtifactRenderJob::Status::Completed) {
                                completed = true;
                            } else if (failedJobs.contains(candidate)
                                       || dependencyJob.status == ArtifactRenderJob::Status::Failed
                                       || dependencyJob.status == ArtifactRenderJob::Status::Canceled) {
                                dependencyFailed = true;
                                dependencyFailureReason = QStringLiteral(
                                    "Dependency '%1' did not complete").arg(dependency);
                            }
                            break;
                        }
                    }
                    if (!found) {
                        dependencyFailed = true;
                        dependencyFailureReason = QStringLiteral(
                            "Dependency '%1' was not found").arg(dependency);
                    }
                    if (!completed) {
                        dependenciesReady = false;
                        break;
                    }
                }
                if (dependencyFailed) {
                    QMetaObject::invokeMethod(this, [this, i, dependencyFailureReason, anyFailure]() {
                        anyFailure->store(true, std::memory_order_release);
                        impl_->queueManager.markJobFailed(i, dependencyFailureReason);
                    }, Qt::QueuedConnection);
                    continue;
                }
                if (!dependenciesReady) {
                    QMetaObject::invokeMethod(this, [this, i]() {
                        impl_->queueManager.setJobStatus(i, ArtifactRenderJob::Status::Pending);
                    }, Qt::QueuedConnection);
                    continue;
                }

                const auto preflight = preflightRenderQueueAt(i);
                if (preflight.hasErrors()) {
                    const QString reason = summarizePreflightDiagnostics(preflight);
                    QMetaObject::invokeMethod(this, [this, i, reason, anyFailure]() {
                        anyFailure->store(true, std::memory_order_release);
                        impl_->queueManager.markJobFailed(i, reason);
                    }, Qt::QueuedConnection);
                    continue;
                }

                QMetaObject::invokeMethod(this, [this, i]() {
                    impl_->queueManager.setJobStatus(i, ArtifactRenderJob::Status::Rendering);
                    impl_->queueManager.setJobProgress(i, 0);
                }, Qt::QueuedConnection);

                // 出力設定
                const QString outputPath = job.outputPath.trimmed();
                const QFileInfo outInfo(outputPath);
                QDir outDir = outInfo.dir();
                if (!outDir.exists()) outDir.mkpath(".");

                const QString ext = outInfo.suffix().toLower();
                const QString format = Artifact::deriveContainerFromJob(job);
                const bool isVideo = !isImageSequenceContainer(format) &&
                    (isVideoContainer(format) ||
                     ext == QStringLiteral("mp4") || ext == QStringLiteral("mov") ||
                     ext == QStringLiteral("avi") || ext == QStringLiteral("mkv") ||
                     ext == QStringLiteral("webm") || ext == QStringLiteral("wmv") ||
                     ext == QStringLiteral("gif") || ext == QStringLiteral("apng") ||
                     ext == QStringLiteral("webp"));
                const bool isHtmlPlayer = ext == QStringLiteral("html") ||
                    format == QStringLiteral("html") ||
                    job.codec.trimmed().toLower() == QStringLiteral("css");

                int startF = job.startFrame;
                int endF = job.endFrame;
                if (const auto rangeComposition = impl_->resolveComposition(job)) {
                    switch (job.frameRangeMode) {
                    case ArtifactRenderJob::FrameRangeMode::Composition: {
                        const auto range = rangeComposition->frameRange();
                        startF = static_cast<int>(range.startPosition().framePosition());
                        endF = static_cast<int>(range.endPosition().framePosition());
                        break;
                    }
                    case ArtifactRenderJob::FrameRangeMode::WorkArea: {
                        const auto range = rangeComposition->workAreaRange();
                        startF = static_cast<int>(range.startPosition().framePosition());
                        endF = static_cast<int>(range.endPosition().framePosition());
                        break;
                    }
                    case ArtifactRenderJob::FrameRangeMode::SingleFrame:
                        startF = static_cast<int>(rangeComposition->framePosition().framePosition());
                        endF = startF + 1;
                        break;
                    case ArtifactRenderJob::FrameRangeMode::Custom:
                    case ArtifactRenderJob::FrameRangeMode::SelectedFrames:
                        // SelectedFrames currently uses the persisted custom range;
                        // the timeline selection bridge can replace it later without
                        // changing the queue worker contract.
                        break;
                    }
                    const auto range = rangeComposition->frameRange();
                    const int rangeStart = static_cast<int>(
                        range.startPosition().framePosition());
                    const int rangeEnd = static_cast<int>(
                        range.endPosition().framePosition());
                    startF = std::clamp(startF, rangeStart, rangeEnd);
                    // Keep SingleFrame valid even when the current frame is
                    // the range's last frame (where the exclusive end can
                    // equal startF). Other modes retain their requested end.
                    const int minimumEnd = startF + 1;
                    const int maximumEnd = std::max(minimumEnd, rangeEnd);
                    endF = std::clamp(endF, minimumEnd, maximumEnd);
                }
                const int totalFrames = std::max(1, endF - startF);
                if (qEnvironmentVariableIsSet(
                        "ARTIFACT_UI_TEST_TEXT_ANIMATION_VIDEO")) {
                    qWarning() << "[TextAnimationVideoFixture] resolved render range"
                               << "job=" << i << "mode="
                               << static_cast<int>(job.frameRangeMode)
                               << "stored=" << job.startFrame << job.endFrame
                               << "resolved=" << startF << endF
                               << "total=" << totalFrames;
                    const QString reportPath = qEnvironmentVariable(
                        "ARTIFACT_UI_TEST_TEXT_ANIMATION_VIDEO_RANGE_REPORT").trimmed();
                    if (!reportPath.isEmpty()) {
                        QSaveFile reportFile(reportPath);
                        if (reportFile.open(QIODevice::WriteOnly)) {
                            const QJsonObject report{
                                {QStringLiteral("jobIndex"), i},
                                {QStringLiteral("mode"), static_cast<int>(job.frameRangeMode)},
                                {QStringLiteral("storedStart"), job.startFrame},
                                {QStringLiteral("storedEnd"), job.endFrame},
                                {QStringLiteral("resolvedStart"), startF},
                                {QStringLiteral("resolvedEnd"), endF},
                                {QStringLiteral("totalFrames"), totalFrames},
                            };
                            reportFile.write(QJsonDocument(report).toJson());
                            reportFile.commit();
                        }
                    }
                }
                ArtifactRenderJob effectiveJob = job;
                effectiveJob.startFrame = startF;
                effectiveJob.endFrame = endF;
                effectiveJob.frameRangeMode = ArtifactRenderJob::FrameRangeMode::Custom;

                const QString normalizedFormat = format.trimmed().toLower();
                if (isAudioContainer(normalizedFormat)) {
                    const auto audioComposition = impl_->resolveComposition(effectiveJob);
                    const QString targetAudioCodec =
                        audioCodecForContainer(normalizedFormat);
                    // Compressed containers are produced from a WAV mix, so the
                    // intermediate always goes through the native writer.
                    const bool needsTranscode = !targetAudioCodec.isEmpty();
                    const int audioBitDepth =
                        normalizeCodecName(effectiveJob.codec) ==
                            QStringLiteral("pcm_s24le") ? 24 : 16;
                    QString audioError;
                    bool audioSuccess = false;
                    QString wavPath = outputPath;
                    if (needsTranscode) {
                        wavPath = deriveAudioOnlyTempPath(outputPath);
                    }
                    if (audioComposition && audioComposition->hasAudio()) {
                        audioSuccess = exportCompositionAudioToWav(
                            audioComposition, startF, endF, wavPath, &audioError,
                            audioBitDepth);
                    } else {
                        const QString sourcePath = effectiveJob.audioSourcePath.trimmed();
                        const QFileInfo sourceInfo(sourcePath);
                        if (sourceInfo.isFile() && sourceInfo.suffix().compare(
                                QStringLiteral("wav"), Qt::CaseInsensitive) == 0) {
                            const QFileInfo destinationInfo(wavPath);
                            if (sourceInfo.absoluteFilePath() == destinationInfo.absoluteFilePath()) {
                                audioSuccess = true;
                            } else {
                                QFile::remove(wavPath);
                                audioSuccess = QFile::copy(sourcePath, wavPath);
                            }
                            if (!audioSuccess) {
                                audioError = QStringLiteral("Failed to copy WAV audio source");
                            }
                        } else {
                            audioError = QStringLiteral("No composition audio or WAV source is available");
                        }
                    }
                    if (audioSuccess && needsTranscode) {
                        const int transcodeBitrate =
                            effectiveJob.audioBitrateKbps > 0
                                ? effectiveJob.audioBitrateKbps * 1000
                                : 192000;
                        audioSuccess = ArtifactCore::FFmpegAudioEncoder::encodeAudio(
                            wavPath, outputPath, targetAudioCodec,
                            transcodeBitrate, effectiveJob.audioSampleRate);
                        if (!audioSuccess) {
                            audioError = QStringLiteral("Failed to encode %1 output")
                                             .arg(normalizedFormat);
                        }
                        QFile::remove(wavPath);
                    }
                    if (audioSuccess) {
                        completedJobs.insert(i);
                    } else {
                        failedJobs.insert(i);
                    }
                    QMetaObject::invokeMethod(this, [this, i, audioSuccess, audioError, anyFailure]() {
                        if (audioSuccess) {
                            impl_->queueManager.setJobProgress(i, 100);
                            impl_->queueManager.setJobCompleted(i);
                        } else {
                            anyFailure->store(true, std::memory_order_release);
                            impl_->queueManager.markJobFailed(
                                i, audioError.isEmpty()
                                    ? QStringLiteral("Audio export failed") : audioError);
                        }
                    }, Qt::QueuedConnection);
                    continue;
                }

                std::atomic<bool> success = true;
                std::atomic<int> framesRendered = 0;
                QString failureReason;
                QStringList htmlFrameFiles;
                if (isHtmlPlayer) {
                    htmlFrameFiles.reserve(totalFrames);
                }

                if (impl_->usesExternalRenderer(job)) {
                    const bool externalSuccess = impl_->runExternalRendererJob(
                        effectiveJob, i, &failureReason);
                    if (externalSuccess) {
                        completedJobs.insert(i);
                    } else {
                        failedJobs.insert(i);
                    }
                    QMetaObject::invokeMethod(this, [this, i, externalSuccess, failureReason, anyFailure]() {
                        if (externalSuccess) {
                            impl_->queueManager.setJobProgress(i, 100);
                            impl_->queueManager.setJobCompleted(i);
                        } else if (impl_->queueManager.getJob(i).status == ArtifactRenderJob::Status::Canceled) {
                            impl_->queueManager.setJobProgress(i, 0);
                        } else {
                            const QString reason = failureReason.trimmed().isEmpty()
                                ? QStringLiteral("External renderer failed")
                                : failureReason;
                            anyFailure->store(true, std::memory_order_release);
                            impl_->queueManager.markJobFailed(i, reason);
                        }
                    }, Qt::QueuedConnection);
                    continue;
                }

                const ArtifactCompositionPtr composition = impl_->resolveComposition(job);
                const ArtifactCompositionPtr renderComposition = impl_->cloneCompositionSnapshot(composition);
                const ArtifactCompositionPtr* compositionForRender =
                    renderComposition ? &renderComposition : &composition;
                if (!(*compositionForRender)) {
                    success.store(false, std::memory_order_relaxed);
                    failureReason = QStringLiteral("Failed to build render snapshot");
                }
                const bool hasCompositionAudio = (*compositionForRender) && (*compositionForRender)->hasAudio();
                const bool hasExternalAudioSource = QFileInfo(job.audioSourcePath.trimmed()).isFile();
                const bool wantsIntegratedRender = job.integratedRenderEnabled && (hasCompositionAudio || hasExternalAudioSource);
                const QString videoTargetPath = wantsIntegratedRender
                    ? deriveIntegratedVideoTempPath(outputPath)
                    : outputPath;
                const QString videoRenderPath = isVideo
                    ? deriveStagedVideoOutputPath(videoTargetPath)
                    : videoTargetPath;
                const QString muxOutputPath = wantsIntegratedRender
                    ? deriveStagedVideoOutputPath(outputPath)
                    : QString();
                const QString audioTempPath = hasCompositionAudio
                    ? deriveIntegratedAudioTempPath(outputPath)
                    : QString();
                QString audioSourcePathForMux;
                bool removeAudioTempFile = false;
                std::unique_ptr<IVideoEncodeBackend> videoBackend;
                if (isVideo) {
                    QString backendName;
                    ArtifactRenderJob backendJob = effectiveJob;
                    backendJob.outputPath = videoRenderPath;
                    videoBackend = createVideoEncodeBackend(backendJob, &backendName, &failureReason);
                    if (!videoBackend) {
                        qWarning() << "[RenderService] Failed to initialize video backend"
                                   << "job=" << i
                       << "backend=" << backendName
                       << "error=" << failureReason;
                        success.store(false, std::memory_order_relaxed);
                    } else {
                        qInfo() << "[RenderService] Video backend selected"
                                << "job=" << i
                                << "requested=" << job.encoderBackend
                                << "selected=" << backendName;
                    }
                }

                const auto requestedBackend = impl_->effectiveRenderBackendForJob(job);
                const auto effectiveOutputSize = [&job, &compositionForRender]() {
                    const QSize compositionSize = compositionForRender
                        ? (*compositionForRender)->effectiveCompositionSize()
                        : QSize(job.resolutionWidth, job.resolutionHeight);
                    const bool hasCrop = job.regionMode != ArtifactRenderJob::RegionMode::Full &&
                        job.cropW > 0 && job.cropH > 0;
                    const QRect compositionRect(QPoint(0, 0), compositionSize);
                    const QRect cropRect = QRect(job.cropX, job.cropY, job.cropW, job.cropH)
                        .intersected(compositionRect);
                    const int baseW = hasCrop && !cropRect.isEmpty()
                        ? cropRect.width() : compositionSize.width();
                    const int baseH = hasCrop && !cropRect.isEmpty()
                        ? cropRect.height() : compositionSize.height();
                    switch (job.resolutionPreset) {
                    case ArtifactRenderJob::ResolutionPreset::Composition:
                        return QSize(std::max(16, baseW), std::max(16, baseH));
                    case ArtifactRenderJob::ResolutionPreset::Half:
                        return QSize(std::max(16, baseW / 2),
                                     std::max(16, baseH / 2));
                    case ArtifactRenderJob::ResolutionPreset::Third:
                        return QSize(std::max(16, baseW / 3),
                                     std::max(16, baseH / 3));
                    case ArtifactRenderJob::ResolutionPreset::Quarter:
                        return QSize(std::max(16, baseW / 4),
                                     std::max(16, baseH / 4));
                    case ArtifactRenderJob::ResolutionPreset::Custom:
                        return QSize(std::max(16, job.resolutionWidth),
                                     std::max(16, job.resolutionHeight));
                    }
                    return QSize(std::max(16, job.resolutionWidth),
                                 std::max(16, job.resolutionHeight));
                };
                const QSize effectiveSize = effectiveOutputSize();
                // Propagate the resolved frame size so the video backend and
                // HTML player declare the same dimensions as the rendered PNGs.
                effectiveJob.resolutionWidth = effectiveSize.width();
                effectiveJob.resolutionHeight = effectiveSize.height();
                const bool requiresGeneratorGpu =
                    (*compositionForRender) &&
                    std::any_of(
                        (*compositionForRender)->allLayerRef().begin(),
                        (*compositionForRender)->allLayerRef().end(),
                        [](const ArtifactAbstractLayerPtr& layer) {
                            return layer &&
                                (layer->revealEnabled() || dynamic_cast<ArtifactProcedural3DLayer*>(layer.get()) != nullptr ||
                                 dynamic_cast<ArtifactFormParticleLayer*>(layer.get()) != nullptr);
                        });
                bool useGpuBackend = false;
                const bool isHevcMain10Video = isVideo &&
                    normalizeCodecName(job.codec) == QStringLiteral("h265") &&
                    job.codecProfile.trimmed().compare(
                        QStringLiteral("main10"), Qt::CaseInsensitive) == 0;
                const bool requestsFloatBeautyOutput = isHevcMain10Video &&
                    videoBackend && videoBackend->supportsFloatFrames();
                bool highPrecisionBeautyOutput = false;
                const auto initializeGpuRendererForJob =
                    [&](QString* rendererFailureReason) {
                    if (requestsFloatBeautyOutput) {
                        QString floatTargetFailure;
                        if (impl_->ensureGpuRendererInitialized(
                                effectiveSize.width(), effectiveSize.height(),
                                true, &floatTargetFailure)) {
                            highPrecisionBeautyOutput = true;
                            return true;
                        }
                        qWarning() << "[RenderQueue] Float32 output target unavailable;"
                                      " retrying with the SDR target"
                                   << "job=" << i
                                   << "reason=" << floatTargetFailure;
                    }
                    if (impl_->ensureGpuRendererInitialized(
                            effectiveSize.width(), effectiveSize.height(),
                            false, rendererFailureReason)) {
                        highPrecisionBeautyOutput = false;
                        return true;
                    }
                    return false;
                };
                if (success.load(std::memory_order_relaxed)) {
                    if (requestedBackend == Impl::RenderBackend::GPU ||
                        requiresGeneratorGpu) {
                        const char* requestedLabel = "gpu";
                        QString gpuFailureReason;
                        if (initializeGpuRendererForJob(&gpuFailureReason)) {
                            useGpuBackend = true;
                        } else {
                            if (requiresGeneratorGpu) {
                                success.store(false, std::memory_order_relaxed);
                                failureReason = QStringLiteral(
                                    "Reveal, Procedural 3D and Form layers require the GPU render path: %1")
                                                    .arg(gpuFailureReason);
                            } else {
                                qWarning() << "[RenderQueue] GPU backend unavailable, falling back to CPU"
                                           << "job=" << i
                                           << "requested=" << requestedLabel
                                           << "reason=" << gpuFailureReason;
                            }
                        }
                    } else if (requestedBackend == Impl::RenderBackend::Auto) {
                        QString gpuProbeReason;
                        if (initializeGpuRendererForJob(&gpuProbeReason)) {
                            useGpuBackend = true;
                        } else {
                            qInfo() << "[RenderQueue] Auto backend resolved to CPU"
                                    << "job=" << i
                                    << "reason=" << gpuProbeReason;
                        }
                    }
                }
                if (isHevcMain10Video && !highPrecisionBeautyOutput) {
                    qWarning() << "[RenderQueue] HEVC Main10 will encode 8-bit SDR render frames"
                               << "job=" << i
                               << "renderBackend=" << job.renderBackend
                               << "encoderBackend=" << job.encoderBackend;
                }

                QHash<QString, LayerSurfaceCacheEntry> gpuSurfaceCache;
                std::unique_ptr<GPUTextureCacheManager> gpuTextureCacheManager;
                if (useGpuBackend && success.load(std::memory_order_relaxed)) {
                    gpuTextureCacheManager = std::make_unique<GPUTextureCacheManager>();
                    gpuTextureCacheManager->setDevice(
                        impl_->gpuRenderer_->device(),
                        impl_->gpuRenderer_->immediateContext());
                }

                if (wantsIntegratedRender && hasCompositionAudio) {
                    QString audioError;
                    if (!exportCompositionAudioToWav(*compositionForRender, startF, endF, audioTempPath, &audioError)) {
                        qWarning() << "[RenderQueue] Failed to export composition audio:" << audioError;
                        if (hasExternalAudioSource) {
                            audioSourcePathForMux = job.audioSourcePath.trimmed();
                        } else {
                            success.store(false, std::memory_order_relaxed);
                            failureReason = audioError;
                        }
                    } else {
                        audioSourcePathForMux = audioTempPath;
                        removeAudioTempFile = true;
                    }
                } else if (wantsIntegratedRender && hasExternalAudioSource) {
                    audioSourcePathForMux = job.audioSourcePath.trimmed();
                }

                impl_->processFramesForJob(
                    this,
                    i,
                    job,
                    *compositionForRender,
                    useGpuBackend,
                    isVideo,
                    highPrecisionBeautyOutput,
                    isHtmlPlayer,
                    videoRenderPath,
                    outDir,
                    outInfo,
                    videoBackend.get(),
                    gpuSurfaceCache,
                    gpuTextureCacheManager.get(),
                    htmlFrameFiles,
                    startF,
                    endF,
                    totalFrames,
                    ext,
                    success,
                    failureReason);

                // 終了処理
                if (videoBackend) {
                    QString finalizeError;
                    if (!videoBackend->close(&finalizeError) &&
                        success.load(std::memory_order_relaxed)) {
                        success.store(false, std::memory_order_relaxed);
                        failureReason = finalizeError.trimmed().isEmpty()
                            ? QStringLiteral("Video encoder finalization failed")
                            : finalizeError;
                    }
                }

                if (success.load(std::memory_order_relaxed) && isHtmlPlayer) {
                    const double htmlDuration =
                        std::max(1.0, static_cast<double>(htmlFrameFiles.size()) /
                                           std::max(1.0, job.frameRate));
                    const QString html = ArtifactCore::HtmlPlayerWriter::generateFrameSequencePlayer(
                        job.compositionName,
                        QSize(effectiveJob.resolutionWidth,
                              effectiveJob.resolutionHeight),
                        htmlFrameFiles,
                        htmlDuration);
                    QFile htmlFile(outputPath);
                    if (!htmlFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
                        success.store(false, std::memory_order_relaxed);
                        failureReason = QStringLiteral("Failed to write HTML export file");
                    } else {
                        QTextStream stream(&htmlFile);
                        stream << html;
                        htmlFile.close();
                    }
                }

                if (success.load(std::memory_order_relaxed) && wantsIntegratedRender && !audioSourcePathForMux.isEmpty()) {
                    const QString audioCodec = job.audioCodec.trimmed().isEmpty()
                        ? QStringLiteral("aac")
                        : job.audioCodec.trimmed();
                    const int audioBitrate = std::max(32, job.audioBitrateKbps) * 1000;
                    const int outputAudioChannels =
                        job.audioChannelMode == QStringLiteral("mono") ? 1
                        : job.audioChannelMode == QStringLiteral("stereo") ? 2
                        : job.audioChannelMode == QStringLiteral("5.1") ? 6
                        : job.audioChannelMode == QStringLiteral("7.1") ? 8
                        : job.audioChannelMode == QStringLiteral("7.1.4") ? 12
                        : 0;
                    if (!ArtifactCore::FFmpegAudioEncoder::muxAudioWithVideo(
                            videoRenderPath,
                            audioSourcePathForMux,
                            muxOutputPath,
                            audioCodec,
                            audioBitrate,
                            outputAudioChannels,
                            job.audioSampleRate)) {
                        success.store(false, std::memory_order_relaxed);
                        ArtifactCore::FFmpegAudioEncoder audioDiagnostics;
                        const QString muxError = audioDiagnostics.lastError();
                        failureReason = muxError.trimmed().isEmpty()
                            ? QStringLiteral("Audio mux failed")
                            : QStringLiteral("Audio mux failed: %1").arg(muxError);
                        qWarning() << "[EncodeSession][AudioMux] failed"
                                   << "video=" << videoRenderPath
                                   << "audio=" << audioSourcePathForMux
                                   << "output=" << outputPath
                                   << "codec=" << audioCodec
                                   << "channels=" << outputAudioChannels
                                   << "sampleRate=" << job.audioSampleRate
                                   << "reason=" << failureReason;
                    } else {
                        QString promotionError;
                        if (!promoteStagedVideoOutput(
                                muxOutputPath,
                                outputPath,
                                job.autoVersionOutput,
                                &promotionError)) {
                            success.store(false, std::memory_order_relaxed);
                            failureReason = promotionError;
                            qWarning() << "[EncodeSession][AudioMux] could not promote completed output"
                                       << "staged=" << muxOutputPath
                                       << "output=" << outputPath
                                       << "reason=" << failureReason;
                        } else {
                            removeStagedVideoOutput(videoRenderPath, "after-mux-promotion");
                        }
                    }
                }

                if (success.load(std::memory_order_relaxed) && isVideo &&
                    !(wantsIntegratedRender && !audioSourcePathForMux.isEmpty())) {
                    QString promotionError;
                    if (!promoteStagedVideoOutput(
                            videoRenderPath,
                            outputPath,
                            job.autoVersionOutput,
                            &promotionError)) {
                        success.store(false, std::memory_order_relaxed);
                        failureReason = promotionError;
                        qWarning() << "[RenderQueue] could not promote completed video"
                                   << "staged=" << videoRenderPath
                                   << "output=" << outputPath
                                   << "reason=" << failureReason;
                    }
                }

                if (!success.load(std::memory_order_relaxed)) {
                    if (isVideo) {
                        removeStagedVideoOutput(videoRenderPath, "failed-job-cleanup");
                    }
                    if (!muxOutputPath.isEmpty()) {
                        removeStagedVideoOutput(muxOutputPath, "failed-mux-cleanup");
                    }
                }

                if (removeAudioTempFile) {
                    QFile::remove(audioTempPath);
                }

                QMetaObject::invokeMethod(this, [this, i, success_val = success.load(), failureReason, anyFailure]() {
                    if (success_val) {
                        qInfo() << "[EncodeSession][Job] completed"
                                << "index=" << i;
                        impl_->queueManager.setJobProgress(i, 100);
                        impl_->queueManager.setJobCompleted(i);
                    } else {
                        const QString reason = failureReason.trimmed().isEmpty()
                            ? QStringLiteral("Render interrupted or failed")
                            : failureReason;
                        qWarning() << "[EncodeSession][Job] failed"
                                   << "index=" << i
                                   << "reason=" << reason;
                        anyFailure->store(true, std::memory_order_release);
                        impl_->queueManager.markJobFailed(i, reason);
                    }
                }, Qt::QueuedConnection);
                if (success.load(std::memory_order_relaxed)) {
                    completedJobs.insert(i);
                } else {
                    failedJobs.insert(i);
                }
            }

            QMetaObject::invokeMethod(this, [this, anyFailure]() {
                impl_->isRendering_.store(false, std::memory_order_release);
                impl_->finishEncodeSessionCapture(
                    anyFailure->load(std::memory_order_acquire)
                        ? QStringLiteral("completed-with-failures")
                        : (impl_->shutdownRequested_.load(std::memory_order_acquire)
                               ? QStringLiteral("cancelled")
                               : QStringLiteral("completed")));
                impl_->selectiveJobIndices_.clear();
                impl_->selectiveRun_ = false;
                if (impl_->allJobsCompleted) impl_->allJobsCompleted();
                impl_->publishServiceEvent(RenderQueueServiceChangedEvent{
                    RenderQueueServiceChangeKind::AllJobsCompleted});
            }, Qt::QueuedConnection);

            } catch (const std::exception& ex) {
                qCritical() << "[RenderService] Worker thread exception:" << ex.what();
                const QString exceptionText = QString::fromUtf8(ex.what());
                QMetaObject::invokeMethod(this, [this, exceptionText]() {
                    impl_->isRendering_.store(false, std::memory_order_release);
                    impl_->finishEncodeSessionCapture(
                        QStringLiteral("worker-exception: %1").arg(exceptionText));
                }, Qt::QueuedConnection);
            } catch (...) {
                qCritical() << "[RenderService] Worker thread unknown exception";
                QMetaObject::invokeMethod(this, [this]() {
                    impl_->isRendering_.store(false, std::memory_order_release);
                    impl_->finishEncodeSessionCapture(
                        QStringLiteral("worker-unknown-exception"));
                }, Qt::QueuedConnection);
            }
        });

        ArtifactCore::RendererQueueManager::instance().startRendering();
    }

} // namespace Artifact
