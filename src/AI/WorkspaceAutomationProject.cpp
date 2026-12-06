#include "../../include/AI/WorkspaceAutomationProject.hpp"
#include <algorithm>

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVariant>

import Artifact.Project.Manager;
import Artifact.Project.Statistics;
import Artifact.Project.Settings;
import Artifact.Composition.Abstract;
import Artifact.Composition.Setting;
import Artifact.Layer.Abstract;
import Artifact.Layers.Selection.Manager;
import Core.AI.Context;
import Artifact.Composition.Result;
import Artifact.Service.Project;
import Artifact.Composition.InitParams;
import Artifact.Project;
import Utils.String.UniString;
import Utils.Id;
import Event.Bus;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Project.State.Types;

namespace Artifact::WorkspaceAutomationProject {

using namespace ArtifactCore;

QJsonObject projectToJson()
{
    QJsonObject obj;
    auto* service = ArtifactProjectService::instance();
    const auto project = service ? service->getCurrentProjectSharedPtr() : ArtifactProjectPtr{};
    if (!project) {
        obj[QStringLiteral("available")] = false;
        obj[QStringLiteral("errorCode")] = QStringLiteral("NO_OPEN_PROJECT");
        obj[QStringLiteral("message")] = QStringLiteral("No project is currently open.");
        obj[QStringLiteral("retryable")] = true;
        obj[QStringLiteral("projectPath")] = ArtifactProjectManager::getInstance().currentProjectPath();
        obj[QStringLiteral("assetsPath")] = ArtifactProjectManager::getInstance().currentProjectAssetsPath();
        return obj;
    }

    obj = project->toJson();
    obj[QStringLiteral("available")] = true;
    obj[QStringLiteral("projectName")] = service ? service->projectName().toQString() : QString();
    obj[QStringLiteral("projectPath")] = ArtifactProjectManager::getInstance().currentProjectPath();
    obj[QStringLiteral("assetsPath")] = ArtifactProjectManager::getInstance().currentProjectAssetsPath();
    obj[QStringLiteral("compositionCount")] = obj.value(QStringLiteral("compositions")).toArray().size();
    obj[QStringLiteral("projectItemCount")] = obj.value(QStringLiteral("projectItems")).toArray().size();
    return obj;
}

QVariant createProject(const QString& projectName)
{
    auto& manager = ArtifactProjectManager::getInstance();
    const QString name = projectName.trimmed().isEmpty() ? QStringLiteral("Untitled") : projectName.trimmed();
    const auto result = manager.createProject(ArtifactCore::UniString::fromQString(name), false);
    return QVariantMap{
        {QStringLiteral("success"), result.isSuccess},
        {QStringLiteral("isSuccess"), result.isSuccess}
    };
}

QVariant createComposition(const QString& name, int width, int height)
{
    auto& manager = ArtifactProjectManager::getInstance();
    ArtifactCompositionInitParams params;
    const QString compositionName = name.trimmed().isEmpty() ? QStringLiteral("Composition") : name.trimmed();
    params.setCompositionName(UniString(compositionName));
    if (width > 0 && height > 0) {
        params.setResolution(width, height);
    }
    const auto result = manager.createComposition(params);
    QJsonObject obj;
    obj[QStringLiteral("success")] = result.success;
    obj[QStringLiteral("id")] = result.id.toString();
    obj[QStringLiteral("message")] = result.message.toQString();
    return obj.toVariantMap();
}

QVariant importAssetsFromPaths(const QStringList& paths)
{
    auto& manager = ArtifactProjectManager::getInstance();
    bool createdProject = false;
    if (!manager.isProjectCreated()) {
        const auto createResult = manager.createProject(
            ArtifactCore::UniString::fromQString(QStringLiteral("Untitled")), false);
        if (!createResult.isSuccess) {
            return QVariantMap{
                {QStringLiteral("success"), false},
                {QStringLiteral("requestedCount"), static_cast<int>(paths.size())},
                {QStringLiteral("importedCount"), 0},
                {QStringLiteral("failedCount"), static_cast<int>(paths.size())},
                {QStringLiteral("partial"), false},
                {QStringLiteral("createdProject"), false},
                {QStringLiteral("importedPaths"), QVariantList{}},
                {QStringLiteral("error"), QStringLiteral("Failed to create a project for asset import")}
            };
        }
        createdProject = true;
    }
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return QVariantMap{{QStringLiteral("success"), false},
                           {QStringLiteral("requestedCount"), static_cast<int>(paths.size())},
                           {QStringLiteral("importedCount"), 0},
                           {QStringLiteral("failedCount"), static_cast<int>(paths.size())},
                           {QStringLiteral("partial"), false},
                           {QStringLiteral("createdProject"), createdProject},
                           {QStringLiteral("importedPaths"), QVariantList{}}};
    }

    const QStringList importedPaths = service->importAssetsFromPaths(paths);
    const int requestedCount = static_cast<int>(paths.size());
    const int importedCount = static_cast<int>(importedPaths.size());
    QJsonObject obj;
    obj[QStringLiteral("success")] = requestedCount > 0 && importedCount == requestedCount;
    obj[QStringLiteral("requestedCount")] = requestedCount;
    obj[QStringLiteral("importedCount")] = importedCount;
    obj[QStringLiteral("failedCount")] = std::max(0, requestedCount - importedCount);
    obj[QStringLiteral("partial")] = importedCount > 0 && importedCount < requestedCount;
    obj[QStringLiteral("createdProject")] = createdProject;
    obj[QStringLiteral("importedPaths")] = QJsonArray::fromStringList(importedPaths);
    if (importedCount < requestedCount) {
        obj[QStringLiteral("error")] = QStringLiteral("One or more assets could not be imported");
    }
    return obj.toVariantMap();
}

QVariant duplicateComposition(const QString& compositionId)
{
    auto& manager = ArtifactProjectManager::getInstance();
    const auto result = manager.duplicateComposition(CompositionID(compositionId));
    if (result.success) {
        if (auto* service = ArtifactProjectService::instance()) {
            service->changeCurrentComposition(result.id);
        }
    }
    QJsonObject obj;
    obj[QStringLiteral("success")] = result.success;
    obj[QStringLiteral("id")] = result.id.toString();
    obj[QStringLiteral("message")] = result.message.toQString();
    return obj.toVariantMap();
}

void publishLayerCreated(const QString& compositionId, const QString& layerId)
{
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId, layerId, LayerChangedEvent::ChangeType::Created});
}

void publishLayerModified(const QString& compositionId, const QString& layerId)
{
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId, layerId, LayerChangedEvent::ChangeType::Modified});
}

void publishLayerRemoved(const QString& compositionId, const QString& layerId)
{
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId, layerId, LayerChangedEvent::ChangeType::Removed});
}

void postLayerModified(const QString& compositionId, const QString& layerId)
{
    ArtifactCore::globalEventBus().post<LayerChangedEvent>(
        LayerChangedEvent{compositionId, layerId, LayerChangedEvent::ChangeType::Modified});
}

void publishProjectChanged()
{
    ArtifactCore::globalEventBus().publish<ProjectChangedEvent>({QString(), QString()});
}

QString summarizeCurrentProjectState() {
  QStringList lines;
  auto *projectService = ArtifactProjectService::instance();
  auto *selectionManager = ArtifactLayerSelectionManager::instance();
  auto project =
      projectService ? projectService->getCurrentProjectSharedPtr() : nullptr;

  if (!project) {
    lines << QStringLiteral("Project: (none)");
    return lines.join('\n');
  }

  const auto stats = ArtifactProjectStatistics::collect(project.get());
  const QString projectName = project->settings().projectName().trimmed();
  lines << QStringLiteral("Project: %1")
               .arg(projectName.isEmpty() ? QStringLiteral("(untitled)")
                                          : projectName);
  lines << QStringLiteral("Compositions: %1").arg(stats.compositionCount);
  lines << QStringLiteral("Total layers: %1").arg(stats.totalLayerCount);
  lines << QStringLiteral("Total effects: %1").arg(stats.totalEffectCount);

  int layerHeavyCompositionCount = 0;
  for (const auto &detail : stats.compositionDetails) {
    const QString detailName = detail.name.trimmed().isEmpty()
                                   ? QStringLiteral("(unnamed)")
                                   : detail.name.trimmed();
    lines << QStringLiteral(
                 "Composition: %1 | layers=%2 | effects=%3 | durationFrames=%4")
                 .arg(detailName)
                 .arg(detail.layerCount)
                 .arg(detail.effectCount)
                 .arg(detail.totalDurationFrames);
    if (detail.layerCount >= 10) {
      ++layerHeavyCompositionCount;
    }
  }
  lines << QStringLiteral("Compositions with 10+ layers: %1")
               .arg(layerHeavyCompositionCount);

  if (auto comp = projectService ? projectService->currentComposition().lock()
                                 : ArtifactCompositionPtr{}) {
    const QString compName =
        comp->settings().compositionName().toQString().trimmed();
    lines << QStringLiteral("Active composition: %1 [%2]")
                 .arg(compName.isEmpty() ? QStringLiteral("(unnamed)")
                                         : compName,
                      comp->id().toString());
  }

  if (selectionManager) {
    const auto selected = selectionManager->selectedLayers();
    lines << QStringLiteral("Selected layers: %1").arg(selected.size());
    int index = 0;
    for (const auto &layer : selected) {
      if (!layer) {
        continue;
      }
      const QString layerName = layer->layerName().trimmed();
      lines << QStringLiteral("Selected layer %1: %2 [%3]")
                   .arg(++index)
                   .arg(layerName.isEmpty() ? QStringLiteral("(unnamed)")
                                            : layerName,
                        layer->id().toString());
    }
  }

  lines << QStringLiteral("Composition details:");
  for (const auto &detail : stats.compositionDetails) {
    lines << QStringLiteral("- %1 | layers=%2 | effects=%3 | durationFrames=%4")
                 .arg(detail.name.isEmpty() ? QStringLiteral("(unnamed)")
                                            : detail.name)
                 .arg(detail.layerCount)
                 .arg(detail.effectCount)
                 .arg(detail.totalDurationFrames);
  }

  return lines.join('\n');
}

void populateProjectContext(void* contextHandle, bool resetMissingProject)
{
  auto& context = *static_cast<ArtifactCore::AIContext*>(contextHandle);
  auto *projectService = ArtifactProjectService::instance();
  auto *selectionManager = ArtifactLayerSelectionManager::instance();
  auto project =
      projectService ? projectService->getCurrentProjectSharedPtr() : nullptr;
  if (project) {
    const auto stats = ArtifactProjectStatistics::collect(project.get());
    context.setCompositionCount(stats.compositionCount);
    context.setTotalLayerCount(stats.totalLayerCount);
    context.setTotalEffectCount(stats.totalEffectCount);
    context.clearCompositionNames();
    if (!resetMissingProject) context.clearHeavyCompositionNames();

    int heavyCount = 0;
    for (const auto &detail : stats.compositionDetails) {
      const QString detailName = detail.name.trimmed().isEmpty()
                                     ? QStringLiteral("(unnamed)")
                                     : detail.name.trimmed();
      context.addCompositionName(detailName);
      if (detail.layerCount >= 10) {
        ++heavyCount;
        context.addHeavyCompositionName(detailName);
      }
    }
    context.setHeavyCompositionCount(heavyCount);
  } else if (resetMissingProject) {
    context.setCompositionCount(0);
    context.setTotalLayerCount(0);
    context.setTotalEffectCount(0);
    context.setHeavyCompositionCount(0);
    context.clearCompositionNames();
    context.clearHeavyCompositionNames();
  }

  if (auto comp = projectService ? projectService->currentComposition().lock()
                                 : ArtifactCompositionPtr{}) {
    const QString compName =
        comp->settings().compositionName().toQString().trimmed();
    context.setActiveCompositionId(comp->id().toString());
    context.setActiveCompositionName(
        compName.isEmpty() ? QStringLiteral("(unnamed)") : compName);
  }
  if (selectionManager) {
    for (const auto &layer : selectionManager->selectedLayers()) {
      if (!layer) {
        continue;
      }
      const QString layerName = layer->layerName().trimmed();
      context.addSelectedLayer(layerName.isEmpty() ? layer->id().toString()
                                                   : layerName);
    }
  }
}

} // namespace Artifact::WorkspaceAutomationProject
