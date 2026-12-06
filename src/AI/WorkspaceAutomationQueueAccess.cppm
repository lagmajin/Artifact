module;
#include <QJsonArray>
#include <QString>
#include <QVariantMap>

module Artifact.AI.WorkspaceAutomationQueueAccess;

import Artifact.Render.Queue.Service;
import Utils.Id;

namespace Artifact {
namespace {

ArtifactRenderQueueService* queueService()
{
    return ArtifactRenderQueueService::instance();
}

}

WorkspaceAutomationQueueAccess* WorkspaceAutomationQueueAccess::instance()
{
    if (!queueService()) {
        return nullptr;
    }
    static WorkspaceAutomationQueueAccess access;
    return &access;
}

int WorkspaceAutomationQueueAccess::addAllCompositions()
{
    if (auto* service = queueService()) return service->addAllCompositions();
    return 0;
}

int WorkspaceAutomationQueueAccess::jobCount() const
{
    if (auto* service = queueService()) return service->jobCount();
    return 0;
}

int WorkspaceAutomationQueueAccess::getTotalProgress() const
{
    if (auto* service = queueService()) return service->getTotalProgress();
    return 0;
}

QJsonArray WorkspaceAutomationQueueAccess::toJson() const
{
    if (auto* service = queueService()) return service->toJson();
    return {};
}

QString WorkspaceAutomationQueueAccess::jobStatusAt(int index) const
{
    if (auto* service = queueService()) return service->jobStatusAt(index);
    return {};
}

int WorkspaceAutomationQueueAccess::jobProgressAt(int index) const
{
    if (auto* service = queueService()) return service->jobProgressAt(index);
    return -1;
}

QString WorkspaceAutomationQueueAccess::jobErrorMessageAt(int index) const
{
    if (auto* service = queueService()) return service->jobErrorMessageAt(index);
    return {};
}

void WorkspaceAutomationQueueAccess::addRenderQueueForComposition(
    const QString& compositionId,
    const QString& compositionName)
{
    if (auto* service = queueService()) {
        service->addRenderQueueForComposition(ArtifactCore::CompositionID(compositionId),
                                              compositionName);
    }
}

void WorkspaceAutomationQueueAccess::addRenderQueueWithPreset(
    const QString& compositionId,
    const QString& compositionName,
    const QString& presetId)
{
    if (auto* service = queueService()) {
        service->addRenderQueueWithPreset(ArtifactCore::CompositionID(compositionId),
                                          compositionName,
                                          presetId);
    }
}

void WorkspaceAutomationQueueAccess::duplicateRenderQueueAt(int index)
{
    if (auto* service = queueService()) service->duplicateRenderQueueAt(index);
}

void WorkspaceAutomationQueueAccess::moveRenderQueue(int fromIndex, int toIndex)
{
    if (auto* service = queueService()) service->moveRenderQueue(fromIndex, toIndex);
}

void WorkspaceAutomationQueueAccess::removeRenderQueueAt(int index)
{
    if (auto* service = queueService()) service->removeRenderQueueAt(index);
}

void WorkspaceAutomationQueueAccess::removeAllRenderQueues()
{
    if (auto* service = queueService()) service->removeAllRenderQueues();
}

QString WorkspaceAutomationQueueAccess::jobNameAt(int index) const
{
    if (auto* service = queueService()) return service->jobNameAt(index);
    return {};
}

void WorkspaceAutomationQueueAccess::setJobNameAt(int index, const QString& name)
{
    if (auto* service = queueService()) service->setJobNameAt(index, name);
}

QString WorkspaceAutomationQueueAccess::jobOutputPathAt(int index) const
{
    if (auto* service = queueService()) return service->jobOutputPathAt(index);
    return {};
}

void WorkspaceAutomationQueueAccess::setJobOutputPathAt(int index,
                                                        const QString& outputPath)
{
    if (auto* service = queueService()) service->setJobOutputPathAt(index, outputPath);
}

void WorkspaceAutomationQueueAccess::setJobBitDepthAt(int index, int bitDepth)
{
    if (auto* service = queueService()) service->setJobBitDepthAt(index, bitDepth);
}

bool WorkspaceAutomationQueueAccess::jobFrameRangeAt(
    int index,
    int* startFrame,
    int* endFrame) const
{
    if (auto* service = queueService()) {
        return service->jobFrameRangeAt(index, startFrame, endFrame);
    }
    return false;
}

void WorkspaceAutomationQueueAccess::setJobFrameRangeAt(
    int index,
    int startFrame,
    int endFrame)
{
    if (auto* service = queueService()) {
        service->setJobFrameRangeAt(index, startFrame, endFrame);
    }
}

QVariantMap WorkspaceAutomationQueueAccess::jobSelectiveSettingsAt(int index) const
{
    if (auto* service = queueService()) return service->jobSelectiveSettingsAt(index);
    return {};
}

bool WorkspaceAutomationQueueAccess::setJobSelectiveSettingsAt(
    int index,
    const QVariantMap& settings)
{
    if (auto* service = queueService()) {
        return service->setJobSelectiveSettingsAt(index, settings);
    }
    return false;
}

bool WorkspaceAutomationQueueAccess::jobOutputSettingsAt(
    int index,
    QString* outputFormat,
    QString* codec,
    QString* codecProfile,
    int* width,
    int* height,
    double* fps,
    int* bitrateKbps) const
{
    if (auto* service = queueService()) {
        return service->jobOutputSettingsAt(index,
                                            outputFormat,
                                            codec,
                                            codecProfile,
                                            width,
                                            height,
                                            fps,
                                            bitrateKbps);
    }
    return false;
}

void WorkspaceAutomationQueueAccess::setJobOutputSettingsAt(
    int index,
    const QString& outputFormat,
    const QString& codec,
    const QString& codecProfile,
    int width,
    int height,
    double fps,
    int bitrateKbps)
{
    if (auto* service = queueService()) {
        service->setJobOutputSettingsAt(index,
                                        outputFormat,
                                        codec,
                                        codecProfile,
                                        width,
                                        height,
                                        fps,
                                        bitrateKbps);
    }
}

void WorkspaceAutomationQueueAccess::setJobOutputSettingsAt(
    int index,
    const QString& outputFormat,
    const QString& codec,
    int width,
    int height,
    double fps,
    int bitrateKbps)
{
    if (auto* service = queueService()) {
        service->setJobOutputSettingsAt(index,
                                        outputFormat,
                                        codec,
                                        width,
                                        height,
                                        fps,
                                        bitrateKbps);
    }
}

bool WorkspaceAutomationQueueAccess::jobIntegratedRenderEnabledAt(int index) const
{
    if (auto* service = queueService()) return service->jobIntegratedRenderEnabledAt(index);
    return false;
}

void WorkspaceAutomationQueueAccess::setJobIntegratedRenderEnabledAt(
    int index,
    bool enabled)
{
    if (auto* service = queueService()) {
        service->setJobIntegratedRenderEnabledAt(index, enabled);
    }
}

QString WorkspaceAutomationQueueAccess::jobRenderBackendAt(int index) const
{
    if (auto* service = queueService()) return service->jobRenderBackendAt(index);
    return {};
}

void WorkspaceAutomationQueueAccess::setJobRenderBackendAt(
    int index,
    const QString& backend)
{
    if (auto* service = queueService()) service->setJobRenderBackendAt(index, backend);
}

QString WorkspaceAutomationQueueAccess::jobAudioSourcePathAt(int index) const
{
    if (auto* service = queueService()) return service->jobAudioSourcePathAt(index);
    return {};
}

void WorkspaceAutomationQueueAccess::setJobAudioSourcePathAt(
    int index,
    const QString& path)
{
    if (auto* service = queueService()) service->setJobAudioSourcePathAt(index, path);
}

QString WorkspaceAutomationQueueAccess::jobAudioCodecAt(int index) const
{
    if (auto* service = queueService()) return service->jobAudioCodecAt(index);
    return {};
}

void WorkspaceAutomationQueueAccess::setJobAudioCodecAt(
    int index,
    const QString& codec)
{
    if (auto* service = queueService()) service->setJobAudioCodecAt(index, codec);
}

int WorkspaceAutomationQueueAccess::jobAudioBitrateKbpsAt(int index) const
{
    if (auto* service = queueService()) return service->jobAudioBitrateKbpsAt(index);
    return 0;
}

void WorkspaceAutomationQueueAccess::setJobAudioBitrateKbpsAt(
    int index,
    int bitrateKbps)
{
    if (auto* service = queueService()) {
        service->setJobAudioBitrateKbpsAt(index, bitrateKbps);
    }
}

void WorkspaceAutomationQueueAccess::resetJobForRerun(int index)
{
    if (auto* service = queueService()) service->resetJobForRerun(index);
}

int WorkspaceAutomationQueueAccess::rerenderAllDetectedFailedFrames(int index)
{
    if (auto* service = queueService()) {
        return service->rerenderAllDetectedFailedFrames(index);
    }
    return 0;
}

int WorkspaceAutomationQueueAccess::resetCompletedAndFailedJobsForRerun()
{
    if (auto* service = queueService()) {
        return service->resetCompletedAndFailedJobsForRerun();
    }
    return 0;
}

void WorkspaceAutomationQueueAccess::startRenderQueueAt(int index)
{
    if (auto* service = queueService()) service->startRenderQueueAt(index);
}

void WorkspaceAutomationQueueAccess::pauseRenderQueueAt(int index)
{
    if (auto* service = queueService()) service->pauseRenderQueueAt(index);
}

void WorkspaceAutomationQueueAccess::cancelRenderQueueAt(int index)
{
    if (auto* service = queueService()) service->cancelRenderQueueAt(index);
}

void WorkspaceAutomationQueueAccess::startAllJobs()
{
    if (auto* service = queueService()) service->startAllJobs();
}

void WorkspaceAutomationQueueAccess::pauseAllJobs()
{
    if (auto* service = queueService()) service->pauseAllJobs();
}

void WorkspaceAutomationQueueAccess::cancelAllJobs()
{
    if (auto* service = queueService()) service->cancelAllJobs();
}

}
