#pragma once

#include <QString>

namespace Artifact {

QString recoveryDirectoryPath();
bool isStartupDialogSuppressed();
void suppressStartupDialogForDays(int days);
void recordLayoutRestoreResult(bool attempted, bool geometryRestored,
                               bool stateRestored, bool resetApplied);
bool markSessionStartAndDetectUncleanExit();
void markSessionEndClean();

}
