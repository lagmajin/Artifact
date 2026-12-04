#pragma once

#include <QString>

namespace Artifact {

void recordFinalProcessExitReached();
void setShutdownDiagnosticPathForExit(const QString& path);

}
