#include "ArtifactPythonStartup.hpp"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <string>
#include <vector>

import Artifact.AI.WorkspaceAutomation;
import Artifact.PythonAPI;
import Script.Python.CoreAPI;
import Script.Python.Engine;

namespace Artifact {

void registerPythonApplicationAPI() {
  ArtifactCore::CorePythonAPI::registerAll();
  ArtifactCore::CorePythonAPI::setCompositionBridge(
      [](const std::string &method, const std::vector<std::string> &arguments) {
        QVariantList args;
        QByteArray encodedArguments("[");
        for (const auto &argument : arguments) {
          if (encodedArguments.size() > 1) {
            encodedArguments.append(',');
          }
          encodedArguments.append(argument.data(),
                                  static_cast<qsizetype>(argument.size()));
        }
        encodedArguments.append(']');
        QJsonParseError parseError;
        const QJsonDocument parsedArguments = QJsonDocument::fromJson(
            encodedArguments, &parseError);
        if (parseError.error != QJsonParseError::NoError ||
            !parsedArguments.isArray()) {
          return std::string("{\"success\":false,\"errorCode\":\"INVALID_ARGUMENTS\",\"message\":\"Workspace arguments must be JSON values\"}");
        }
        args = parsedArguments.array().toVariantList();
        const QVariant result = Artifact::WorkspaceAutomation::instance().invokeMethod(
            QString::fromStdString(method), args);
        const QJsonValue jsonValue = QJsonValue::fromVariant(result);
        if (jsonValue.isObject() || jsonValue.isArray()) {
          return QString::fromUtf8(
              QJsonDocument::fromVariant(result).toJson(QJsonDocument::Compact).constData())
              .toStdString();
        }
        QJsonObject wrapped;
        wrapped.insert(QStringLiteral("value"), jsonValue);
        return QString::fromUtf8(QJsonDocument(wrapped).toJson(QJsonDocument::Compact))
            .toStdString();
      });

  ArtifactPythonAPI::registerAll();
}

void bootstrapPythonScripts() {
  auto &py = ArtifactCore::PythonEngine::instance();
  if (!py.initialize()) {
    return;
  }

  registerPythonApplicationAPI();

  const QString appDir = QCoreApplication::applicationDirPath();
  const QStringList scriptDirs = {
      QDir(appDir).filePath("scripts"),
      QDir(QDir::currentPath()).filePath("scripts")};

  for (const QString &dirPath : scriptDirs) {
    QDir dir(dirPath);
    if (!dir.exists()) {
      continue;
    }

    py.addSearchPath(dir.absolutePath().toStdString());
    const QFileInfoList files =
        dir.entryInfoList(QStringList() << "*.py", QDir::Files, QDir::Name);
    for (const QFileInfo &fileInfo : files) {
      py.executeFile(fileInfo.absoluteFilePath().toStdString());
    }
  }
}

}
