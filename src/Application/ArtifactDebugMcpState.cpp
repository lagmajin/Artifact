#include "ArtifactDebugMcpState.hpp"

#include <QByteArray>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QString>

namespace Artifact {

static QString debugMcpStateFilePath() {
  const QString envPath = qEnvironmentVariable("ARTIFACT_DEBUG_MCP_STATE_FILE");
  if (!envPath.trimmed().isEmpty()) {
    return envPath;
  }

  const QString tempRoot =
      QStandardPaths::writableLocation(QStandardPaths::TempLocation);
  QDir rootDir(tempRoot);
  if (!rootDir.exists(QStringLiteral("ArtifactStudio"))) {
    rootDir.mkpath(QStringLiteral("ArtifactStudio"));
  }
  return rootDir.filePath(QStringLiteral("ArtifactStudio/debug-mcp-state.json"));
}

static QJsonObject debugMcpDefaultStateJson() {
  QJsonObject root;
  root.insert(QStringLiteral("version"), 1);

  QJsonObject session;
  session.insert(QStringLiteral("paused"), false);
  session.insert(QStringLiteral("tickCount"), 0);
  session.insert(QStringLiteral("lastAction"), QStringLiteral("idle"));
  session.insert(QStringLiteral("pauseReason"), QJsonValue::Null);
  session.insert(QStringLiteral("wasPlayingBeforePause"), false);
  session.insert(QStringLiteral("pausedAtFrame"), QJsonValue::Null);
  root.insert(QStringLiteral("session"), session);

  root.insert(QStringLiteral("nextConditionId"), 1);
  root.insert(QStringLiteral("breakConditions"), QJsonArray{});
  root.insert(QStringLiteral("nextWatchId"), 1);
  root.insert(QStringLiteral("watchDescriptors"), QJsonArray{});
  root.insert(QStringLiteral("lastBreakHit"), QJsonValue::Null);
  root.insert(QStringLiteral("lastWatchSnapshot"), QJsonValue::Null);
  root.insert(QStringLiteral("history"), QJsonArray{});

  QJsonObject mockSnapshot;
  mockSnapshot.insert(QStringLiteral("snapshotVersion"), 1);
  mockSnapshot.insert(QStringLiteral("timestamp"),
                      QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
  root.insert(QStringLiteral("mockSnapshot"), mockSnapshot);
  return root;
}

QJsonObject debugMcpNormalizeStateJson(QJsonObject state) {
  const QJsonObject defaults = debugMcpDefaultStateJson();

  if (!state.contains(QStringLiteral("version"))) {
    state.insert(QStringLiteral("version"), defaults.value(QStringLiteral("version")));
  }

  QJsonObject session = state.value(QStringLiteral("session")).toObject();
  const QJsonObject defaultSession = defaults.value(QStringLiteral("session")).toObject();
  if (!session.contains(QStringLiteral("paused"))) {
    session.insert(QStringLiteral("paused"), defaultSession.value(QStringLiteral("paused")));
  }
  if (!session.contains(QStringLiteral("tickCount"))) {
    session.insert(QStringLiteral("tickCount"), defaultSession.value(QStringLiteral("tickCount")));
  }
  if (!session.contains(QStringLiteral("lastAction"))) {
    session.insert(QStringLiteral("lastAction"),
                   defaultSession.value(QStringLiteral("lastAction")));
  }
  if (!session.contains(QStringLiteral("pauseReason"))) {
    session.insert(QStringLiteral("pauseReason"),
                   defaultSession.value(QStringLiteral("pauseReason")));
  }
  if (!session.contains(QStringLiteral("wasPlayingBeforePause"))) {
    session.insert(QStringLiteral("wasPlayingBeforePause"),
                   defaultSession.value(QStringLiteral("wasPlayingBeforePause")));
  }
  if (!session.contains(QStringLiteral("pausedAtFrame"))) {
    session.insert(QStringLiteral("pausedAtFrame"),
                   defaultSession.value(QStringLiteral("pausedAtFrame")));
  }
  state.insert(QStringLiteral("session"), session);

  if (!state.value(QStringLiteral("breakConditions")).isArray()) {
    state.insert(QStringLiteral("breakConditions"), defaults.value(QStringLiteral("breakConditions")));
  }
  if (!state.value(QStringLiteral("watchDescriptors")).isArray()) {
    state.insert(QStringLiteral("watchDescriptors"), defaults.value(QStringLiteral("watchDescriptors")));
  }
  if (!state.value(QStringLiteral("history")).isArray()) {
    state.insert(QStringLiteral("history"), defaults.value(QStringLiteral("history")));
  }
  if (!state.contains(QStringLiteral("nextConditionId"))) {
    state.insert(QStringLiteral("nextConditionId"), defaults.value(QStringLiteral("nextConditionId")));
  }
  if (!state.contains(QStringLiteral("nextWatchId"))) {
    state.insert(QStringLiteral("nextWatchId"), defaults.value(QStringLiteral("nextWatchId")));
  }
  if (!state.contains(QStringLiteral("lastBreakHit"))) {
    state.insert(QStringLiteral("lastBreakHit"), defaults.value(QStringLiteral("lastBreakHit")));
  }
  if (!state.contains(QStringLiteral("lastWatchSnapshot"))) {
    state.insert(QStringLiteral("lastWatchSnapshot"), defaults.value(QStringLiteral("lastWatchSnapshot")));
  }
  if (!state.value(QStringLiteral("mockSnapshot")).isObject()) {
    state.insert(QStringLiteral("mockSnapshot"),
                 defaults.value(QStringLiteral("mockSnapshot")));
  }
  return state;
}

QJsonObject debugMcpReadStateJson() {
  QFile file(debugMcpStateFilePath());
  if (!file.open(QIODevice::ReadOnly)) {
    return debugMcpDefaultStateJson();
  }

  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
  if (!doc.isObject()) {
    return debugMcpDefaultStateJson();
  }
  return debugMcpNormalizeStateJson(doc.object());
}

bool debugMcpWriteStateJson(const QJsonObject& state) {
  const QString filePath = debugMcpStateFilePath();
  QDir dirInfo(QFileInfo(filePath).absolutePath());
  if (!dirInfo.exists()) {
    dirInfo.mkpath(QStringLiteral("."));
  }

  QSaveFile file(filePath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    qWarning() << "[DebugMCP] failed to open state file:" << filePath;
    return false;
  }

  const QByteArray payload = QJsonDocument(debugMcpNormalizeStateJson(state))
                                 .toJson(QJsonDocument::Indented);
  if (file.write(payload) != payload.size()) {
    qWarning() << "[DebugMCP] failed to write state file:" << filePath;
    file.cancelWriting();
    return false;
  }
  if (!file.commit()) {
    qWarning() << "[DebugMCP] failed to commit state file:" << filePath;
    return false;
  }
  return true;
}

}
