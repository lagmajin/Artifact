module;

#include "ArtifactPythonStartup.hpp"

#include <QByteArray>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QScopeGuard>
#include <QString>
#include <cstddef>
#include <iostream>
#include <string>

module Artifact.AppMain;

import Artifact.Application.CommandLine;
import Artifact.Application.Manager;
import Artifact.Project.Manager;
import Artifact.Service.Project;
import Script.Python.Engine;

namespace Artifact {

int runPythonCli(int argc, char *argv[],
                        const Artifact::CommandLine& commandLine) {
  QCoreApplication app(argc, argv);
  auto* applicationManager = Artifact::ArtifactApplicationManager::instance();
  (void)applicationManager;
  (void)Artifact::ArtifactProjectService::instance();

  QString capturedStdout;
  QString capturedStderr;
  QString capturedValue;
  const bool machineOutput = commandLine.gui.jsonOutput ||
                             commandLine.python.jsonLines;
  const bool machineRepl = commandLine.python.jsonLines;
  const bool interactive = commandLine.python.action == QStringLiteral("repl");
  auto& python = ArtifactCore::PythonEngine::instance();
  python.setOutputCallback([&](const std::string& text, bool isError) {
    const QString output = QString::fromUtf8(
        text.data(), static_cast<qsizetype>(text.size()));
    if (machineOutput) {
      (isError ? capturedStderr : capturedStdout).append(output);
    }
    if (!machineOutput) {
      std::ostream& stream = isError ? std::cerr : std::cout;
      stream.write(text.data(), static_cast<std::streamsize>(text.size()));
      stream.flush();
    }
  });
  const auto pythonCleanup = qScopeGuard([&python]() {
    python.setOutputCallback({});
    if (python.isInitialized()) {
      python.finalize();
    }
  });
  Q_UNUSED(pythonCleanup);

  const auto writeJsonResponse = [&](bool success, int exitCode,
                                     const QString& errorCode,
                                     const QString& errorMessage) {
    QJsonObject response;
    response[QStringLiteral("schemaVersion")] = 1;
    response[QStringLiteral("ok")] = success;
    response[QStringLiteral("command")] = QStringLiteral("python.%1").arg(
        commandLine.python.action);
    QJsonObject result;
    result[QStringLiteral("stdout")] = capturedStdout;
    result[QStringLiteral("stderr")] = capturedStderr;
    if (commandLine.python.action == QStringLiteral("eval") && success) {
      result[QStringLiteral("value")] = capturedValue;
    }
    response[QStringLiteral("result")] = result;
    QJsonArray warnings;
    if (python.isExternalRuntime()) {
      warnings.append(QStringLiteral(
          "External Python mode cannot call Artifact's in-process C++ API"));
    }
    response[QStringLiteral("warnings")] = warnings;
    if (!success) {
      QJsonObject error;
      error[QStringLiteral("code")] = errorCode;
      error[QStringLiteral("message")] = errorMessage;
      error[QStringLiteral("details")] = QJsonObject{};
      response[QStringLiteral("error")] = error;
    }
    const QByteArray json = QJsonDocument(response).toJson(QJsonDocument::Compact);
    std::cout.write(json.constData(), static_cast<std::streamsize>(json.size()));
    std::cout.put('\n');
    std::cout.flush();
    return exitCode;
  };

  if (!python.initialize()) {
    const std::string error = python.getLastError();
    const QString message = QString::fromUtf8(
        error.data(), static_cast<qsizetype>(error.size()));
    if (machineOutput) {
      return writeJsonResponse(false, 3, QStringLiteral("python_unavailable"), message);
    }
    if (capturedStderr.isEmpty()) {
      std::cerr << (message.isEmpty() ? "Python runtime is unavailable" : message.toStdString())
                << '\n';
    }
    return 3;
  }

  if (python.isExternalRuntime() && interactive) {
    const QString message = QStringLiteral(
        "Interactive Python requires the embedded Python runtime");
    if (machineOutput) {
      return writeJsonResponse(false, 3, QStringLiteral("persistent_runtime_unavailable"), message);
    }
    std::cerr << message.toStdString() << '\n';
    return 3;
  }
  if (python.isExternalRuntime() && !machineOutput) {
    std::cerr << "Warning: external Python cannot call Artifact's in-process C++ API\n";
  }

  Artifact::registerPythonApplicationAPI();
  python.clearError();
  if (!commandLine.python.projectPath.isEmpty() &&
      !Artifact::ArtifactProjectManager::getInstance().loadFromFile(
          commandLine.python.projectPath)) {
    const QString message = QStringLiteral("Failed to load project: %1")
                                .arg(commandLine.python.projectPath);
    if (machineOutput) {
      return writeJsonResponse(false, 1, QStringLiteral("project_load_failed"), message);
    }
    std::cerr << message.toStdString() << '\n';
    return 1;
  }

  bool succeeded = true;
  if (commandLine.python.action == QStringLiteral("run")) {
    succeeded = python.executeFile(commandLine.python.target.toStdString());
  } else if (commandLine.python.action == QStringLiteral("eval")) {
    const std::string value = python.evaluate(commandLine.python.target.toStdString());
    succeeded = !python.hasError();
    if (succeeded && !machineOutput) {
      std::cout << value << '\n';
    }
    if (succeeded && machineOutput) {
      capturedValue = QString::fromUtf8(value.data(),
                                        static_cast<qsizetype>(value.size()));
    }
  } else {
    bool continuation = false;
    bool hadFailure = false;
    QString pendingRequestId;
    while (true) {
      if (!machineRepl) {
        std::cout << (continuation ? "... " : ">>> ") << std::flush;
      }
      std::string line;
      bool inputReady = false;
      bool requestOverLimit = false;
      if (machineRepl) {
        constexpr size_t maximumRequestBytes = 1024 * 1024;
        bool consumedInput = false;
        char character = 0;
        while (std::cin.get(character)) {
          consumedInput = true;
          if (character == '\n') {
            break;
          }
          if (line.size() < maximumRequestBytes) {
            line.push_back(character);
          } else {
            requestOverLimit = true;
          }
        }
        inputReady = consumedInput;
      } else {
        inputReady = static_cast<bool>(std::getline(std::cin, line));
      }
      if (!inputReady) {
        if (continuation) {
          if (machineRepl) {
            QJsonObject event;
            event[QStringLiteral("schemaVersion")] = 1;
            event[QStringLiteral("event")] = QStringLiteral("session_end");
            event[QStringLiteral("ok")] = false;
            event[QStringLiteral("status")] = QStringLiteral("incomplete_input");
            if (!pendingRequestId.isEmpty()) {
              event[QStringLiteral("requestId")] = pendingRequestId;
            }
            event[QStringLiteral("message")] = QStringLiteral(
                "Input ended while Python was waiting for more lines");
            const QByteArray json = QJsonDocument(event).toJson(QJsonDocument::Compact);
            std::cout.write(json.constData(),
                            static_cast<std::streamsize>(json.size()));
            std::cout.put('\n');
            std::cout.flush();
          } else {
            std::cerr << "Incomplete Python input at end of stream\n";
          }
          hadFailure = true;
          python.resetConsole();
        }
        break;
      }
      if (machineRepl) {
        capturedStdout.clear();
        capturedStderr.clear();
        const QByteArray requestBytes(line.data(),
                                      static_cast<qsizetype>(line.size()));
        QString requestId;
        const auto writeJsonLineResponse = [&requestId](QJsonObject response) {
          response[QStringLiteral("schemaVersion")] = 1;
          if (!requestId.isEmpty()) {
            response[QStringLiteral("requestId")] = requestId;
          }
          const QByteArray json = QJsonDocument(response).toJson(QJsonDocument::Compact);
          std::cout.write(json.constData(), static_cast<std::streamsize>(json.size()));
          std::cout.put('\n');
          std::cout.flush();
        };
        if (requestOverLimit || requestBytes.size() > 1024 * 1024) {
          QJsonObject response;
          response[QStringLiteral("ok")] = false;
          response[QStringLiteral("command")] = QStringLiteral("python.repl");
          response[QStringLiteral("status")] = QStringLiteral("error");
          QJsonObject error;
          error[QStringLiteral("code")] = QStringLiteral("request_too_large");
          error[QStringLiteral("message")] = QStringLiteral(
              "JSON Lines request exceeds 1 MiB");
          error[QStringLiteral("details")] = QJsonObject{};
          response[QStringLiteral("error")] = error;
          writeJsonLineResponse(response);
          hadFailure = true;
          continue;
        }
        QJsonParseError parseError;
        const QJsonDocument requestDocument =
            QJsonDocument::fromJson(requestBytes, &parseError);
        const QJsonObject request = requestDocument.object();
        const QJsonValue codeValue = request.value(QStringLiteral("code"));
        const QJsonValue requestIdValue = request.value(QStringLiteral("requestId"));
        requestId = requestIdValue.toString();
        if (parseError.error != QJsonParseError::NoError ||
            !requestDocument.isObject() || !codeValue.isString() ||
            (!requestIdValue.isUndefined() &&
             (!requestIdValue.isString() || requestId.size() > 256))) {
          QJsonObject response;
          response[QStringLiteral("ok")] = false;
          response[QStringLiteral("command")] = QStringLiteral("python.repl");
          response[QStringLiteral("status")] = QStringLiteral("error");
          QJsonObject error;
          error[QStringLiteral("code")] = QStringLiteral("invalid_request");
          error[QStringLiteral("message")] = QStringLiteral(
              "Each JSON Lines request requires a string code and optional requestId up to 256 characters");
          error[QStringLiteral("details")] = QJsonObject{};
          response[QStringLiteral("error")] = error;
          writeJsonLineResponse(response);
          hadFailure = true;
          continue;
        }
        python.clearError();
        continuation = python.pushConsoleLine(
            codeValue.toString().toUtf8().toStdString());
        pendingRequestId = continuation ? requestId : QString();
        const bool lineFailed = !continuation && python.hasError();
        if (lineFailed) {
          hadFailure = true;
          if (capturedStderr.isEmpty()) {
            const std::string error = python.getLastError();
            capturedStderr = QString::fromUtf8(
                error.data(), static_cast<qsizetype>(error.size()));
          }
        }
        QJsonObject response;
        response[QStringLiteral("ok")] = !lineFailed;
        response[QStringLiteral("command")] = QStringLiteral("python.repl");
        response[QStringLiteral("status")] =
            continuation ? QStringLiteral("needs_more_input")
                         : (lineFailed ? QStringLiteral("error")
                                       : QStringLiteral("executed"));
        QJsonObject result;
        result[QStringLiteral("stdout")] = capturedStdout;
        result[QStringLiteral("stderr")] = capturedStderr;
        response[QStringLiteral("result")] = result;
        if (lineFailed) {
          QJsonObject error;
          error[QStringLiteral("code")] = QStringLiteral("python_execution_failed");
          error[QStringLiteral("message")] = capturedStderr.trimmed();
          error[QStringLiteral("details")] = QJsonObject{};
          response[QStringLiteral("error")] = error;
        }
        writeJsonLineResponse(response);
        continue;
      }
      if (!continuation &&
          (line == "exit()" || line == "quit()" ||
           line == "exit" || line == "quit")) {
        break;
      }
      python.clearError();
      continuation = python.pushConsoleLine(line);
      if (!continuation && python.hasError()) {
        hadFailure = true;
      }
    }
    succeeded = !hadFailure;
  }

  if (!succeeded) {
    const std::string lastError = python.getLastError();
    if (capturedStderr.isEmpty() && !lastError.empty()) {
      capturedStderr = QString::fromUtf8(lastError.data(),
                                         static_cast<qsizetype>(lastError.size()));
    }
  }

  int exitCode = succeeded ? 0 : 1;
  if (machineRepl) {
    return exitCode;
  }
  if (machineOutput) {
    exitCode = writeJsonResponse(
        succeeded, exitCode,
        succeeded ? QString() : QStringLiteral("python_execution_failed"),
        succeeded ? QString() : capturedStderr.trimmed());
  }

  return exitCode;
}

}
