#include "ArtifactQtPluginPaths.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QImageReader>
#include <QString>
#include <QStringList>

namespace Artifact {

void configureQtPluginPaths() {
  const QString appDir = QCoreApplication::applicationDirPath();
  const QStringList candidates = {
      appDir,
      QDir(appDir).filePath(QStringLiteral("plugins")),
      QDir(appDir).filePath(
          QStringLiteral("../vcpkg_installed/x64-windows/Qt6/plugins")),
      QDir(appDir).filePath(
          QStringLiteral("../vcpkg_installed/x64-windows/debug/Qt6/plugins")),
      QDir(appDir).filePath(
          QStringLiteral("../vcpkg_installed/x64-windows/Qt6/plugins")),
      QDir(appDir).filePath(
          QStringLiteral("../vcpkg_installed/x64-windows/debug/Qt6/plugins"))};

  for (const QString &path : candidates) {
    if (QDir(path).exists()) {
      QCoreApplication::addLibraryPath(path);
    }
  }

  qDebug() << "[QtPluginPaths] libraryPaths="
           << QCoreApplication::libraryPaths();
  qDebug() << "[QtPluginPaths] supportedImageFormats="
           << QImageReader::supportedImageFormats();
}

}
