#pragma once

#include <functional>
#include <QString>

namespace Artifact {

using ArtifactWindowProjectLoadCallback =
    std::function<void(bool success, const QString& error)>;

QString applicationCurrentProjectPathForWindow();
bool applicationProjectCreatedForWindow();
bool applicationSaveProjectForWindow(const QString& path, QString* error);
void applicationLoadProjectForWindow(
    const QString& path, ArtifactWindowProjectLoadCallback callback);

} // namespace Artifact
