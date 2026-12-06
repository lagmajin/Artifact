module;
#include <QJsonArray>
#include <QString>
#include <QVariantMap>

export module Artifact.AI.WorkspaceAutomationQueueAccess;

export namespace Artifact {

class WorkspaceAutomationQueueAccess final {
public:
    static WorkspaceAutomationQueueAccess* instance();

    int addAllCompositions();
    int jobCount() const;
    int getTotalProgress() const;
    QJsonArray toJson() const;
    QString jobStatusAt(int index) const;
    int jobProgressAt(int index) const;
    QString jobErrorMessageAt(int index) const;

    void addRenderQueueForComposition(const QString& compositionId,
                                      const QString& compositionName);
    void addRenderQueueWithPreset(const QString& compositionId,
                                  const QString& compositionName,
                                  const QString& presetId);
    void duplicateRenderQueueAt(int index);
    void moveRenderQueue(int fromIndex, int toIndex);
    void removeRenderQueueAt(int index);
    void removeAllRenderQueues();

    QString jobNameAt(int index) const;
    void setJobNameAt(int index, const QString& name);
    QString jobOutputPathAt(int index) const;
    void setJobOutputPathAt(int index, const QString& outputPath);
    void setJobBitDepthAt(int index, int bitDepth);
    bool jobFrameRangeAt(int index, int* startFrame, int* endFrame) const;
    void setJobFrameRangeAt(int index, int startFrame, int endFrame);
    QVariantMap jobSelectiveSettingsAt(int index) const;
    bool setJobSelectiveSettingsAt(int index, const QVariantMap& settings);
    bool jobOutputSettingsAt(int index,
                             QString* outputFormat,
                             QString* codec,
                             QString* codecProfile,
                             int* width,
                             int* height,
                             double* fps,
                             int* bitrateKbps) const;
    void setJobOutputSettingsAt(int index,
                                const QString& outputFormat,
                                const QString& codec,
                                const QString& codecProfile,
                                int width,
                                int height,
                                double fps,
                                int bitrateKbps);
    void setJobOutputSettingsAt(int index,
                                const QString& outputFormat,
                                const QString& codec,
                                int width,
                                int height,
                                double fps,
                                int bitrateKbps);
    bool jobIntegratedRenderEnabledAt(int index) const;
    void setJobIntegratedRenderEnabledAt(int index, bool enabled);
    QString jobRenderBackendAt(int index) const;
    void setJobRenderBackendAt(int index, const QString& backend);
    QString jobAudioSourcePathAt(int index) const;
    void setJobAudioSourcePathAt(int index, const QString& path);
    QString jobAudioCodecAt(int index) const;
    void setJobAudioCodecAt(int index, const QString& codec);
    int jobAudioBitrateKbpsAt(int index) const;
    void setJobAudioBitrateKbpsAt(int index, int bitrateKbps);

    void resetJobForRerun(int index);
    int rerenderAllDetectedFailedFrames(int index);
    int resetCompletedAndFailedJobsForRerun();
    void startRenderQueueAt(int index);
    void pauseRenderQueueAt(int index);
    void cancelRenderQueueAt(int index);
    void startAllJobs();
    void pauseAllJobs();
    void cancelAllJobs();

private:
    WorkspaceAutomationQueueAccess() = default;
};

}
