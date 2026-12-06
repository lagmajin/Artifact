module Artifact.Widgets.Render.QueueManager;

import Artifact.Service.Project;

namespace Artifact::RenderQueueManagerSupport {

bool hasActiveComposition() {
  auto* projectService = ArtifactProjectService::instance();
  if (!projectService) return false;
  const auto composition = projectService->currentComposition().lock();
  return static_cast<bool>(composition);
}

} // namespace Artifact::RenderQueueManagerSupport
