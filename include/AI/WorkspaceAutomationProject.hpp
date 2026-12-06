#pragma once

#include <QJsonObject>
#include <QString>
#include <QVariant>

namespace Artifact::WorkspaceAutomationProject {

QJsonObject projectToJson();
QVariant createProject(const QString& projectName);
QVariant createComposition(const QString& name, int width, int height);
QVariant importAssetsFromPaths(const QStringList& paths);
QVariant duplicateComposition(const QString& compositionId);
void publishLayerCreated(const QString& compositionId, const QString& layerId);
void publishLayerModified(const QString& compositionId, const QString& layerId);
void publishLayerRemoved(const QString& compositionId, const QString& layerId);
void postLayerModified(const QString& compositionId, const QString& layerId);
void publishProjectChanged();

QString summarizeCurrentProjectState();
void populateProjectContext(void* context, bool resetMissingProject);

} // namespace Artifact::WorkspaceAutomationProject
