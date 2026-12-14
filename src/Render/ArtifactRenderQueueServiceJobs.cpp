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
import Artifact.Render.Queue.Encoder;
import Artifact.Render.Queue.Job;
import Encoder.FFmpegEncoder;
import Memory.SharedPtr;
import Artifact.Render.Queue.Service.Impl;

namespace Artifact {

    ArtifactCore::CompositionID ArtifactRenderQueueService::jobCompositionIdAt(int index) const
    {
        return impl_->queueManager.jobCompositionIdAt(index);
    }

    QString ArtifactRenderQueueService::jobCompositionNameAt(int index) const
    {
        return impl_->queueManager.jobCompositionNameAt(index);
    }

    QString ArtifactRenderQueueService::jobNameAt(int index) const
    {
        return impl_->queueManager.jobNameAt(index);
    }

    void ArtifactRenderQueueService::setJobNameAt(int index, const QString& name)
    {
        impl_->queueManager.setJobName(index, name.trimmed());
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobPriorityAt(int index) const {
        return impl_->queueManager.jobPriorityAt(index);
    }

    void ArtifactRenderQueueService::setJobPriorityAt(int index, int priority) {
        impl_->queueManager.setJobPriority(index, priority);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::setJobPriorityForIndices(
        const QList<int>& indices, int priority) {
        int changed = 0;
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index < 0 || index >= impl_->queueManager.jobCount()
                || !uniqueIndices.insert(index).second) continue;
            impl_->queueManager.setJobPriority(index, priority);
            ++changed;
        }
        if (changed > 0) impl_->syncCoreQueueModel();
        return changed;
    }

    int ArtifactRenderQueueService::jobTimeoutMsAt(int index) const {
        return impl_->queueManager.jobTimeoutMsAt(index);
    }

    void ArtifactRenderQueueService::setJobTimeoutMsAt(int index, int timeoutMs) {
        impl_->queueManager.setJobTimeoutMs(index, timeoutMs);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobFrameTimeoutMsAt(int index) const {
        return impl_->queueManager.jobFrameTimeoutMsAt(index);
    }

    void ArtifactRenderQueueService::setJobFrameTimeoutMsAt(int index, int timeoutMs) {
        impl_->queueManager.setJobFrameTimeoutMs(index, timeoutMs);
        impl_->syncCoreQueueModel();
    }

    QStringList ArtifactRenderQueueService::jobDependenciesAt(int index) const {
        return impl_->queueManager.jobDependenciesAt(index);
    }

    void ArtifactRenderQueueService::setJobDependenciesAt(
        int index, const QStringList& dependencies) {
        impl_->queueManager.setJobDependencies(index, dependencies);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobWorkerPoolAt(int index) const {
        return impl_->queueManager.jobWorkerPoolAt(index);
    }

    void ArtifactRenderQueueService::setJobWorkerPoolAt(
        int index, const QString& pool) {
        impl_->queueManager.setJobWorkerPool(index, pool);
        impl_->syncCoreQueueModel();
    }

    QJsonObject ArtifactRenderQueueService::jobWorkerRequirementsAt(int index) const {
        return impl_->queueManager.jobWorkerRequirementsAt(index);
    }

    void ArtifactRenderQueueService::setJobWorkerRequirementsAt(
        int index, const QJsonObject& requirements) {
        impl_->queueManager.setJobWorkerRequirements(index, requirements);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobStatusAt(int index) const
    {
        return impl_->queueManager.jobStatusAt(index);
    }

    int ArtifactRenderQueueService::jobProgressAt(int index) const
    {
        return impl_->queueManager.jobProgressAt(index);
    }

    QString ArtifactRenderQueueService::jobOutputPathAt(int index) const
    {
        return impl_->queueManager.jobOutputPathAt(index);
    }

    void ArtifactRenderQueueService::setJobOutputPathAt(int index, const QString& outputPath)
    {
        impl_->queueManager.setJobOutputPath(index, outputPath.trimmed());
        impl_->syncCoreQueueModel();
    }

    bool ArtifactRenderQueueService::jobIntegratedRenderEnabledAt(int index) const
    {
        return impl_->queueManager.jobIntegratedRenderEnabledAt(index);
    }

    void ArtifactRenderQueueService::setJobIntegratedRenderEnabledAt(int index, bool enabled)
    {
        impl_->queueManager.setJobIntegratedRenderEnabled(index, enabled);
        impl_->syncCoreQueueModel();
    }

    bool ArtifactRenderQueueService::jobMultiChannelEnabledAt(int index) const
    {
        return impl_->queueManager.jobMultiChannelEnabledAt(index);
    }

    void ArtifactRenderQueueService::setJobMultiChannelEnabledAt(int index, bool enabled)
    {
        impl_->queueManager.setJobMultiChannelEnabled(index, enabled);
        impl_->syncCoreQueueModel();
    }

    QStringList ArtifactRenderQueueService::jobMultiChannelChannelsAt(int index) const
    {
        return impl_->queueManager.jobMultiChannelChannelsAt(index);
    }

    void ArtifactRenderQueueService::setJobMultiChannelChannelsAt(int index, const QStringList& channels)
    {
        impl_->queueManager.setJobMultiChannelChannels(index, channels);
        impl_->syncCoreQueueModel();
    }

    bool ArtifactRenderQueueService::jobDeepExportEnabledAt(int index) const
    {
        return impl_->queueManager.jobDeepExportEnabledAt(index);
    }

    void ArtifactRenderQueueService::setJobDeepExportEnabledAt(int index, bool enabled)
    {
        impl_->queueManager.setJobDeepExportEnabled(index, enabled);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobFramePaddingAt(int index) const
    {
        return impl_->queueManager.jobFramePaddingAt(index);
    }

    void ArtifactRenderQueueService::setJobFramePaddingAt(int index, int padding)
    {
        impl_->queueManager.setJobFramePadding(index, padding);
        impl_->syncCoreQueueModel();
    }

    long long ArtifactRenderQueueService::jobStartTimeCodeFrameAt(int index) const
    {
        return impl_->queueManager.jobStartTimeCodeFrameAt(index);
    }

    bool ArtifactRenderQueueService::jobDropFrameAt(int index) const
    {
        return impl_->queueManager.jobDropFrameAt(index);
    }

    void ArtifactRenderQueueService::setJobTimeCodeAt(int index, long long startTimeCodeFrame, bool dropFrame)
    {
        impl_->queueManager.setJobTimeCode(index, startTimeCodeFrame, dropFrame);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobBitDepthAt(int index) const
    {
        return impl_->queueManager.jobBitDepthAt(index);
    }

    void ArtifactRenderQueueService::setJobBitDepthAt(int index, int bitDepth)
    {
        impl_->queueManager.setJobBitDepth(index, bitDepth);
        impl_->syncCoreQueueModel();
    }

    ArtifactRenderJob::RateControlMode ArtifactRenderQueueService::jobRateControlModeAt(int index) const
    {
        return impl_->queueManager.jobRateControlModeAt(index);
    }

    void ArtifactRenderQueueService::setJobRateControlModeAt(int index, ArtifactRenderJob::RateControlMode mode)
    {
        impl_->queueManager.setJobRateControlMode(index, mode);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobCrfAt(int index) const
    {
        return impl_->queueManager.jobCrfAt(index);
    }

    void ArtifactRenderQueueService::setJobCrfAt(int index, int crf)
    {
        impl_->queueManager.setJobCrf(index, crf);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobExrCompressionAt(int index) const
    {
        return impl_->queueManager.jobExrCompressionAt(index);
    }

    void ArtifactRenderQueueService::setJobExrCompressionAt(int index, const QString& compression)
    {
        impl_->queueManager.setJobExrCompression(index, compression);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobAlphaStateAt(int index) const
    {
        return impl_->queueManager.jobAlphaStateAt(index);
    }

    void ArtifactRenderQueueService::setJobAlphaStateAt(int index, const QString& state)
    {
        impl_->queueManager.setJobAlphaState(index, state);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobAudioSourcePathAt(int index) const
    {
        return impl_->queueManager.jobAudioSourcePathAt(index);
    }

    void ArtifactRenderQueueService::setJobAudioSourcePathAt(int index, const QString& path)
    {
        impl_->queueManager.setJobAudioSourcePath(index, path);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobAudioCodecAt(int index) const
    {
        return impl_->queueManager.jobAudioCodecAt(index);
    }

    void ArtifactRenderQueueService::setJobAudioCodecAt(int index, const QString& codec)
    {
        impl_->queueManager.setJobAudioCodec(index, codec);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobAudioBitrateKbpsAt(int index) const
    {
        return impl_->queueManager.jobAudioBitrateKbpsAt(index);
    }

    void ArtifactRenderQueueService::setJobAudioBitrateKbpsAt(int index, int bitrateKbps)
    {
        impl_->queueManager.setJobAudioBitrateKbps(index, bitrateKbps);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobAudioChannelModeAt(int index) const
    {
        return impl_->queueManager.jobAudioChannelModeAt(index);
    }

    void ArtifactRenderQueueService::setJobAudioChannelModeAt(int index, const QString& mode)
    {
        impl_->queueManager.setJobAudioChannelMode(index, mode);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::jobAudioSampleRateAt(int index) const
    {
        return impl_->queueManager.jobAudioSampleRateAt(index);
    }

    void ArtifactRenderQueueService::setJobAudioSampleRateAt(int index, int sampleRate)
    {
        impl_->queueManager.setJobAudioSampleRate(index, sampleRate);
        impl_->syncCoreQueueModel();
    }

    bool ArtifactRenderQueueService::jobFrameRangeAt(int index, int* startFrame, int* endFrame) const
    {
        return impl_->queueManager.jobFrameRangeAt(index, startFrame, endFrame);
    }

    void ArtifactRenderQueueService::setJobFrameRangeAt(int index, int startFrame, int endFrame)
    {
        impl_->queueManager.setJobFrameRange(index, startFrame, endFrame);
        impl_->syncCoreQueueModel();
    }

    QVariantMap ArtifactRenderQueueService::jobSelectiveSettingsAt(int index) const
    {
        if (index < 0 || index >= impl_->queueManager.jobCount()) return {};
        const auto job = impl_->queueManager.getJob(index);
        QVariantMap settings;
        settings.insert(QStringLiteral("frameRangeMode"),
                        static_cast<int>(job.frameRangeMode));
        QVariantList selectedRanges;
        for (const auto& range : job.selectedFrameRanges) {
            QVariantMap rangeValue;
            rangeValue.insert(QStringLiteral("start"), range.first);
            rangeValue.insert(QStringLiteral("end"), range.second);
            selectedRanges.append(rangeValue);
        }
        settings.insert(QStringLiteral("selectedFrameRanges"), selectedRanges);
        settings.insert(QStringLiteral("regionMode"),
                        static_cast<int>(job.regionMode));
        settings.insert(QStringLiteral("cropX"), job.cropX);
        settings.insert(QStringLiteral("cropY"), job.cropY);
        settings.insert(QStringLiteral("cropW"), job.cropW);
        settings.insert(QStringLiteral("cropH"), job.cropH);
        settings.insert(QStringLiteral("layerFilterMode"),
                        static_cast<int>(job.layerFilterMode));
        auto idsToStrings = [](const QList<ArtifactCore::LayerID>& ids) {
            QStringList values;
            for (const auto& id : ids) values.append(id.toString());
            return values;
        };
        settings.insert(QStringLiteral("layerWhitelist"), idsToStrings(job.layerWhitelist));
        settings.insert(QStringLiteral("layerBlacklist"), idsToStrings(job.layerBlacklist));
        settings.insert(QStringLiteral("excludeGuideLayers"), job.excludeGuideLayers);
        settings.insert(QStringLiteral("excludeAdjustmentLayers"), job.excludeAdjustmentLayers);
        settings.insert(QStringLiteral("splitPasses"), job.splitPasses);
        settings.insert(QStringLiteral("resolutionPreset"),
                        static_cast<int>(job.resolutionPreset));
        QVariantList passes;
        for (const auto& pass : job.renderPasses) {
            QVariantMap value;
            value.insert(QStringLiteral("name"), pass.name);
            value.insert(QStringLiteral("layerFilter"), static_cast<int>(pass.layerFilter));
            value.insert(QStringLiteral("layerIds"), idsToStrings(pass.layerIds));
            value.insert(QStringLiteral("enabled"), pass.enabled);
            value.insert(QStringLiteral("overrideChannels"), pass.overrideChannels);
            value.insert(QStringLiteral("channels"), pass.channels);
            value.insert(QStringLiteral("overrideDeepExport"), pass.overrideDeepExport);
            value.insert(QStringLiteral("deepExport"), pass.deepExport);
            passes.append(value);
        }
        settings.insert(QStringLiteral("renderPasses"), passes);
        return settings;
    }

    bool ArtifactRenderQueueService::setJobSelectiveSettingsAt(
        int index, const QVariantMap& settings)
    {
        if (index < 0 || index >= impl_->queueManager.jobCount()) return false;
        auto job = impl_->queueManager.getJob(index);
        const auto boundedEnum = [](int value, int maximum, int fallback) {
            return value >= 0 && value <= maximum ? value : fallback;
        };
        job.frameRangeMode = static_cast<ArtifactRenderJob::FrameRangeMode>(
            boundedEnum(settings.value(QStringLiteral("frameRangeMode"),
                                      static_cast<int>(job.frameRangeMode)).toInt(),
                        static_cast<int>(ArtifactRenderJob::FrameRangeMode::SingleFrame),
                        static_cast<int>(ArtifactRenderJob::FrameRangeMode::Composition)));
        if (settings.contains(QStringLiteral("selectedFrameRanges"))) {
            job.selectedFrameRanges.clear();
            for (const auto& raw : settings.value(QStringLiteral("selectedFrameRanges")).toList()) {
                const QVariantMap range = raw.toMap();
                const int start = range.value(QStringLiteral("start"), -1).toInt();
                const int end = range.value(QStringLiteral("end"), -1).toInt();
                if (start >= 0 && end > start) {
                    job.selectedFrameRanges.append(qMakePair(start, end));
                }
            }
        }
        job.regionMode = static_cast<ArtifactRenderJob::RegionMode>(
            boundedEnum(settings.value(QStringLiteral("regionMode"),
                                      static_cast<int>(job.regionMode)).toInt(),
                        static_cast<int>(ArtifactRenderJob::RegionMode::CustomCrop),
                        static_cast<int>(ArtifactRenderJob::RegionMode::Full)));
        job.cropX = settings.value(QStringLiteral("cropX"), job.cropX).toInt();
        job.cropY = settings.value(QStringLiteral("cropY"), job.cropY).toInt();
        job.cropW = std::max(0, settings.value(QStringLiteral("cropW"), job.cropW).toInt());
        job.cropH = std::max(0, settings.value(QStringLiteral("cropH"), job.cropH).toInt());
        job.layerFilterMode = static_cast<ArtifactRenderJob::LayerFilterMode>(
            boundedEnum(settings.value(QStringLiteral("layerFilterMode"),
                                      static_cast<int>(job.layerFilterMode)).toInt(),
                        static_cast<int>(ArtifactRenderJob::LayerFilterMode::Custom),
                        static_cast<int>(ArtifactRenderJob::LayerFilterMode::All)));
        const auto stringsToIds = [](const QVariant& value) {
            QList<ArtifactCore::LayerID> ids;
            for (const auto& text : value.toStringList()) {
                if (!text.trimmed().isEmpty()) ids.append(ArtifactCore::LayerID(text));
            }
            return ids;
        };
        if (settings.contains(QStringLiteral("layerWhitelist"))) {
            job.layerWhitelist = stringsToIds(settings.value(QStringLiteral("layerWhitelist")));
        }
        if (settings.contains(QStringLiteral("layerBlacklist"))) {
            job.layerBlacklist = stringsToIds(settings.value(QStringLiteral("layerBlacklist")));
        }
        job.excludeGuideLayers = settings.value(QStringLiteral("excludeGuideLayers"),
                                                job.excludeGuideLayers).toBool();
        job.excludeAdjustmentLayers = settings.value(QStringLiteral("excludeAdjustmentLayers"),
                                                      job.excludeAdjustmentLayers).toBool();
        job.splitPasses = settings.value(QStringLiteral("splitPasses"), job.splitPasses).toBool();
        job.resolutionPreset = static_cast<ArtifactRenderJob::ResolutionPreset>(
            boundedEnum(settings.value(QStringLiteral("resolutionPreset"),
                                      static_cast<int>(job.resolutionPreset)).toInt(),
                        static_cast<int>(ArtifactRenderJob::ResolutionPreset::Quarter),
                        static_cast<int>(ArtifactRenderJob::ResolutionPreset::Composition)));
        if (settings.contains(QStringLiteral("renderPasses"))) {
            job.renderPasses.clear();
            qsizetype passCount = 0;
            for (const auto& raw : settings.value(QStringLiteral("renderPasses")).toList()) {
                if (passCount++ >= 256) break;
                const QVariantMap value = raw.toMap();
                ArtifactRenderJob::RenderPassConfig pass;
                pass.name = value.value(QStringLiteral("name")).toString().trimmed();
                pass.layerFilter = static_cast<ArtifactRenderJob::LayerFilterMode>(
                    boundedEnum(value.value(QStringLiteral("layerFilter"), 0).toInt(),
                                static_cast<int>(ArtifactRenderJob::LayerFilterMode::Custom), 0));
                pass.layerIds = stringsToIds(value.value(QStringLiteral("layerIds")));
                pass.enabled = value.value(QStringLiteral("enabled"), true).toBool();
                pass.overrideChannels = value.value(QStringLiteral("overrideChannels"), false).toBool();
                qsizetype channelCount = 0;
                for (const auto& channel : value.value(QStringLiteral("channels")).toStringList()) {
                    if (channelCount++ >= 128) break;
                    pass.channels.append(channel);
                }
                pass.overrideDeepExport = value.value(QStringLiteral("overrideDeepExport"), false).toBool();
                pass.deepExport = value.value(QStringLiteral("deepExport"), false).toBool();
                if (!pass.name.isEmpty()) job.renderPasses.append(pass);
            }
        }

        impl_->queueManager.updateJob(index, job);
        impl_->syncCoreQueueModel();
        return true;
    }

    bool ArtifactRenderQueueService::jobOutputSettingsAt(
        int index,
        QString* outputFormat,
        QString* codec,
        QString* codecProfile,
        int* width,
        int* height,
        double* fps,
        int* bitrateKbps) const
    {
        return impl_->queueManager.jobOutputSettingsAt(index, outputFormat, codec, codecProfile, width, height, fps, bitrateKbps);
    }

    bool ArtifactRenderQueueService::jobOutputSettingsAt(
        int index,
        QString* outputFormat,
        QString* codec,
        int* width,
        int* height,
        double* fps,
        int* bitrateKbps) const
    {
        QString codecProfile;
        return jobOutputSettingsAt(index, outputFormat, codec, &codecProfile, width, height, fps, bitrateKbps);
    }

    void ArtifactRenderQueueService::setJobOutputSettingsAt(
        int index,
        const QString& outputFormat,
        const QString& codec,
        const QString& codecProfile,
        int width,
        int height,
        double fps,
        int bitrateKbps)
    {
        impl_->queueManager.setJobOutputSettings(index, outputFormat, codec, codecProfile, width, height, fps, bitrateKbps);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::setJobOutputSettingsAt(
        int index,
        const QString& outputFormat,
        const QString& codec,
        int width,
        int height,
        double fps,
        int bitrateKbps)
    {
        setJobOutputSettingsAt(index, outputFormat, codec, QString(), width, height, fps, bitrateKbps);
    }

    QString ArtifactRenderQueueService::jobEncoderBackendAt(int index) const
    {
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            return QStringLiteral("auto");
        }
        return normalizeVideoEncodeBackendName(impl_->queueManager.getJob(index).encoderBackend);
    }

    void ArtifactRenderQueueService::setJobEncoderBackendAt(int index, const QString& backend)
    {
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            return;
        }
        auto job = impl_->queueManager.getJob(index);
        job.encoderBackend = normalizeVideoEncodeBackendName(backend);
        impl_->queueManager.updateJob(index, job);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobRenderBackendAt(int index) const
    {
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            return QStringLiteral("auto");
        }
        const QString backend = impl_->queueManager.getJob(index).renderBackend;
        return backend.trimmed().compare(QStringLiteral("external-cycles"), Qt::CaseInsensitive) == 0
            ? QStringLiteral("external-cycles") : normalizeRenderBackend(backend);
    }

    void ArtifactRenderQueueService::setJobRenderBackendAt(int index, const QString& backend)
    {
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            return;
        }
        auto job = impl_->queueManager.getJob(index);
        job.renderBackend = backend.trimmed().compare(
            QStringLiteral("external-cycles"), Qt::CaseInsensitive) == 0
            ? QStringLiteral("external-cycles")
            : normalizeRenderBackend(backend);
        impl_->queueManager.updateJob(index, job);
        impl_->syncCoreQueueModel();
    }

    QString ArtifactRenderQueueService::jobErrorMessageAt(int index) const
    {
        return impl_->queueManager.jobErrorMessageAt(index);
    }

    bool ArtifactRenderQueueService::jobOverlayTransformAt(int index, float* offsetX, float* offsetY, float* scale, float* rotationDeg) const
    {
        return impl_->queueManager.jobOverlayTransformAt(index, offsetX, offsetY, scale, rotationDeg);
    }

    void ArtifactRenderQueueService::setJobOverlayTransform(int index, float offsetX, float offsetY, float scale, float rotationDeg)
    {
        impl_->queueManager.setJobOverlayTransform(index, offsetX, offsetY, scale, rotationDeg);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::resetJobForRerun(int index)
    {
        impl_->queueManager.resetJobForRerun(index);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::resetCompletedAndFailedJobsForRerun()
    {
        const int changed = impl_->queueManager.resetCompletedAndFailedJobsForRerun();
        if (changed > 0) {
            impl_->syncCoreQueueModel();
        }
        return changed;
    }

    int ArtifactRenderQueueService::jobCount() const {
        return impl_->queueManager.jobCount();
    }

    void ArtifactRenderQueueService::setJobAddedCallback(std::function<void(int)> callback) {
        impl_->jobAdded = callback;
    }

    void ArtifactRenderQueueService::setJobRemovedCallback(std::function<void(int)> callback) {
        impl_->jobRemoved = callback;
    }

    void ArtifactRenderQueueService::setJobUpdatedCallback(std::function<void(int)> callback) {
        impl_->jobUpdated = callback;
    }

    void ArtifactRenderQueueService::setJobProgressChangedCallback(std::function<void(int, int)> callback) {
        impl_->jobProgressChanged = callback;
    }

    void ArtifactRenderQueueService::setJobStatusChangedCallback(std::function<void(int, int)> callback) {
        impl_->jobStatusChangedForUi = callback;
    }

} // namespace Artifact
