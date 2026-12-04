#include "ArtifactShutdownDiagnostics.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <QByteArray>
#include <QFile>

namespace Artifact {

static char shutdownDiagnosticPathForExit[4096]{};

void recordFinalProcessExitReached() {
  if (shutdownDiagnosticPathForExit[0] == '\0') {
    return;
  }
  if (FILE *file = std::fopen(shutdownDiagnosticPathForExit, "ab")) {
    static constexpr char message[] =
        "FINAL process exit handler reached\n";
    std::fwrite(message, 1, sizeof(message) - 1, file);
    std::fflush(file);
    std::fclose(file);
  }
}

void setShutdownDiagnosticPathForExit(const QString &path) {
  const QByteArray encodedPath = QFile::encodeName(path);
  const size_t copyLength = std::min(
      static_cast<size_t>(encodedPath.size()),
      sizeof(shutdownDiagnosticPathForExit) - 1);
  std::memcpy(shutdownDiagnosticPathForExit, encodedPath.constData(),
              copyLength);
  shutdownDiagnosticPathForExit[copyLength] = '\0';
}

}
