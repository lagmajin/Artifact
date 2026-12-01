module;
#include <QString>

module Artifact.Service.Project;
import Artifact.Render.Queue.Service;
import Core.Diagnostics.SessionLedger;
import Utils.Id;

namespace Artifact {

int ArtifactProjectService::renderQueueCountForComposition(
    const CompositionID &id) const {
  auto *queueService = ArtifactRenderQueueService::instance();
  return queueService ? queueService->renderQueueCountForComposition(id) : 0;
}

QString ArtifactProjectService::compositionRemovalConfirmationMessage(
    const CompositionID &id) const {
  const int queuedCount = renderQueueCountForComposition(id);
  if (queuedCount <= 0) {
    return QStringLiteral("このコンポジションを削除しますか？");
  }
  return QStringLiteral(
             "このコンポジションはレンダーキューに %1 件登録されています。\n"
             "削除すると該当キューも削除されます。\n"
             "続行しますか？")
      .arg(queuedCount);
}

bool ArtifactProjectService::removeCompositionWithRenderQueueCleanup(
    const CompositionID &id, int *removedQueueCount) {
  int queuedCount = renderQueueCountForComposition(id);
  if (removedQueueCount) {
    *removedQueueCount = queuedCount;
  }
  if (queuedCount > 0) {
    if (auto *queueService = ArtifactRenderQueueService::instance()) {
      queueService->removeRenderQueuesForComposition(id);
    }
  }
  return removeComposition(id);
}

void ArtifactProjectService::recordProjectOpened(const QString& projectName,
                                                 const QString& requestedName) {
  if (auto* queueService = ArtifactRenderQueueService::instance()) {
    queueService->sessionLedger().recordProjectOpened(projectName, requestedName);
  }
}

} // namespace Artifact
