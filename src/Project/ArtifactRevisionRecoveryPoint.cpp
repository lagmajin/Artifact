module;
#include <QDateTime>
#include <QString>

module Artifact.Project.RevisionService;
import Artifact.Render.Queue.Service;
import Core.Diagnostics.SessionLedger;

namespace Artifact {

void ArtifactRevisionService::recordRecoveryPoint(const ProjectRevisionRecord& record,
                                                  const QString& projectKey,
                                                  const QString& message) {
  if (auto *rq = ArtifactRenderQueueService::instance()) {
    ArtifactCore::RecoveryPoint rp;
    rp.id = record.id;
    rp.timestampMs = record.timestampUtc.toMSecsSinceEpoch();
    rp.projectId = projectKey;
    rp.projectName = record.projectName;
    rp.snapshotPath = record.snapshotFile;
    rp.isAutosave = message.contains(QStringLiteral("Auto"), Qt::CaseInsensitive);
    rq->sessionLedger().addRecoveryPoint(rp);
  }
}

} // namespace Artifact
