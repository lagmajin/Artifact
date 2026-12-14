module;
#include <QString>

module Artifact.Widgets.Render.QueueManager;

import Artifact.Render.Batch;

namespace Artifact::RenderQueueManagerSupport {

int addAllCompositions(const QString& outputDirectory) {
  auto* renderer = ArtifactBatchRenderer::instance();
  return renderer ? renderer->addAllCompositions(outputDirectory) : 0;
}

bool batchRendererAvailable() {
  return ArtifactBatchRenderer::instance() != nullptr;
}

bool hasBatchTemplates() {
  auto* renderer = ArtifactBatchRenderer::instance();
  return renderer && !renderer->availableTemplates().isEmpty();
}

BatchTemplateAddResult addUsingBatchTemplate(const QString& outputDirectory) {
  auto* renderer = ArtifactBatchRenderer::instance();
  if (!renderer) return {};

  const auto templates = renderer->availableTemplates();
  if (templates.isEmpty()) {
    BatchTemplate batchTemplate = renderer->defaultTemplate();
    batchTemplate.outputDirectory = outputDirectory;
    if (batchTemplate.outputDirectory.isEmpty()) return {0, QString(), false, true};
    renderer->saveTemplate(batchTemplate);
    return {renderer->addAllCompositions(batchTemplate.outputDirectory,
                                         batchTemplate.fileNamePattern),
            QString(), false, true};
  }

  const auto& batchTemplate = templates.first();
  return {renderer->addAllCompositions(batchTemplate.outputDirectory,
                                       batchTemplate.fileNamePattern),
          batchTemplate.name, true, true};
}

} // namespace Artifact::RenderQueueManagerSupport
