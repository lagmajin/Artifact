#pragma once

#include <functional>
#include <QString>

namespace Artifact {

QString applicationWorkspaceModeTextForWindow(int mode);
int applicationWorkspaceModeFromTextForWindow(const QString& text);
void applicationForEachWorkspaceModeForWindow(
    const std::function<void(int, const QString&, const QString&,
                             const QString&)>& callback);

} // namespace Artifact
