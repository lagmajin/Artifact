#include "ArtifactBuildMetadata.hpp"

#include <QCoreApplication>
#include <cstdio>

namespace Artifact {

QString buildWindowTitle() {
  const bool uiTestApplication =
      QCoreApplication::applicationName() ==
      QStringLiteral("ArtifactStudioUiTest");
  QString title = QStringLiteral("%1 %2")
                      .arg(uiTestApplication ? QStringLiteral("Artifact UI Test")
                                             : QStringLiteral("Artifact"),
                           QStringLiteral(ARTIFACT_VERSION_STRING));

  const QString buildHash = QStringLiteral(ARTIFACT_BUILD_GIT_HASH);
  const QString buildStamp = QStringLiteral(ARTIFACT_BUILD_TIMESTAMP);
  const QString buildDirty = QStringLiteral(ARTIFACT_BUILD_DIRTY);

  title += QStringLiteral(" | ");
  title += buildHash;
  if (buildDirty == QStringLiteral("dirty")) {
    title += QStringLiteral("*");
  }
  title += QStringLiteral(" | ");
  title += buildStamp;
  return title;
}

void printBuildVersion() {
  std::printf("ArtifactStudio v%s (%s)\n", ARTIFACT_VERSION_STRING, ARTIFACT_BUILD_GIT_HASH);
}

}
