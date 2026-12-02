#include "ArtifactSessionState.hpp"

#include <algorithm>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QMetaType>
#include <QStandardPaths>
#include <QVariant>

import Core.FastSettingsStore;

namespace Artifact {

static QString sessionStateFilePath() {
  const QString appDataDir =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  QDir dataDir(appDataDir);
  if (!dataDir.exists()) {
    dataDir.mkpath(QStringLiteral("."));
  }
  return dataDir.filePath(QStringLiteral("session_state.cbor"));
}

QString recoveryDirectoryPath() {
  const QString appDataDir =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  QDir dataDir(appDataDir);
  if (!dataDir.exists()) {
    dataDir.mkpath(QStringLiteral("."));
  }
  return dataDir.filePath(QStringLiteral("Recovery"));
}

bool isStartupDialogSuppressed() {
  ArtifactCore::FastSettingsStore sessionStore(sessionStateFilePath());
  const QString suppressUntilIso =
      sessionStore
          .value(QStringLiteral("Session/startupDialogSuppressUntil"),
                 QString())
          .toString();
  if (suppressUntilIso.isEmpty()) {
    return false;
  }

  const QDateTime suppressUntil =
      QDateTime::fromString(suppressUntilIso, Qt::ISODate);
  if (!suppressUntil.isValid()) {
    return false;
  }
  return QDateTime::currentDateTime() < suppressUntil;
}

void suppressStartupDialogForDays(int days) {
  ArtifactCore::FastSettingsStore sessionStore(sessionStateFilePath());
  const QDateTime suppressUntil =
      QDateTime::currentDateTime().addDays(std::max(1, days));
  sessionStore.setValue(QStringLiteral("Session/startupDialogSuppressUntil"),
                        suppressUntil.toString(Qt::ISODate));
  sessionStore.sync();
}

static void sanitizeSessionStateStore() {
  ArtifactCore::FastSettingsStore sessionStore(sessionStateFilePath());
  const QVariant running =
      sessionStore.value(QStringLiteral("Session/isRunning"), false);
  if (running.isValid() && running.typeId() != QMetaType::Bool) {
    sessionStore.setValue(QStringLiteral("Session/isRunning"), false);
  }

  const QVariant pid = sessionStore.value(QStringLiteral("Session/pid"));
  if (pid.isValid() && !pid.canConvert<qlonglong>()) {
    sessionStore.remove(QStringLiteral("Session/pid"));
  }

  const QVariant startTs =
      sessionStore.value(QStringLiteral("Session/startTimestamp"));
  if (startTs.isValid() && startTs.typeId() != QMetaType::QString) {
    sessionStore.remove(QStringLiteral("Session/startTimestamp"));
  }

  const QVariant cleanTs =
      sessionStore.value(QStringLiteral("Session/lastCleanExitTimestamp"));
  if (cleanTs.isValid() && cleanTs.typeId() != QMetaType::QString) {
    sessionStore.remove(QStringLiteral("Session/lastCleanExitTimestamp"));
  }

  const QVariant layoutAttempted =
      sessionStore.value(QStringLiteral("Session/layoutRestoreAttempted"));
  if (layoutAttempted.isValid() &&
      layoutAttempted.typeId() != QMetaType::Bool) {
    sessionStore.remove(QStringLiteral("Session/layoutRestoreAttempted"));
  }

  const QVariant layoutGeomRestored =
      sessionStore.value(QStringLiteral("Session/layoutGeometryRestored"));
  if (layoutGeomRestored.isValid() &&
      layoutGeomRestored.typeId() != QMetaType::Bool) {
    sessionStore.remove(QStringLiteral("Session/layoutGeometryRestored"));
  }

  const QVariant layoutStateRestored =
      sessionStore.value(QStringLiteral("Session/layoutStateRestored"));
  if (layoutStateRestored.isValid() &&
      layoutStateRestored.typeId() != QMetaType::Bool) {
    sessionStore.remove(QStringLiteral("Session/layoutStateRestored"));
  }

  const QVariant layoutResetApplied =
      sessionStore.value(QStringLiteral("Session/layoutResetApplied"));
  if (layoutResetApplied.isValid() &&
      layoutResetApplied.typeId() != QMetaType::Bool) {
    sessionStore.remove(QStringLiteral("Session/layoutResetApplied"));
  }

  const QVariant layoutRestoreTs =
      sessionStore.value(QStringLiteral("Session/layoutRestoreTimestamp"));
  if (layoutRestoreTs.isValid() &&
      layoutRestoreTs.typeId() != QMetaType::QString) {
    sessionStore.remove(QStringLiteral("Session/layoutRestoreTimestamp"));
  }

  const QVariant startupDialogSuppressUntil =
      sessionStore.value(QStringLiteral("Session/startupDialogSuppressUntil"));
  if (startupDialogSuppressUntil.isValid() &&
      startupDialogSuppressUntil.typeId() != QMetaType::QString) {
    sessionStore.remove(QStringLiteral("Session/startupDialogSuppressUntil"));
  }
  sessionStore.sync();
}

void recordLayoutRestoreResult(bool attempted, bool geometryRestored,
                               bool stateRestored, bool resetApplied) {
  ArtifactCore::FastSettingsStore sessionStore(sessionStateFilePath());
  sessionStore.setValue(QStringLiteral("Session/layoutRestoreAttempted"),
                        attempted);
  sessionStore.setValue(QStringLiteral("Session/layoutGeometryRestored"),
                        geometryRestored);
  sessionStore.setValue(QStringLiteral("Session/layoutStateRestored"),
                        stateRestored);
  sessionStore.setValue(QStringLiteral("Session/layoutResetApplied"),
                        resetApplied);
  sessionStore.setValue(QStringLiteral("Session/layoutRestoreTimestamp"),
                        QDateTime::currentDateTime().toString(Qt::ISODate));
  sessionStore.sync();
}

bool markSessionStartAndDetectUncleanExit() {
  sanitizeSessionStateStore();
  ArtifactCore::FastSettingsStore sessionStore(sessionStateFilePath());
  const bool wasRunning =
      sessionStore.value(QStringLiteral("Session/isRunning"), false).toBool();
  sessionStore.setValue(QStringLiteral("Session/isRunning"), true);
  sessionStore.setValue(QStringLiteral("Session/startTimestamp"),
                        QDateTime::currentDateTime().toString(Qt::ISODate));
  sessionStore.setValue(
      QStringLiteral("Session/pid"),
      static_cast<qlonglong>(QCoreApplication::applicationPid()));
  sessionStore.sync();
  return wasRunning;
}

void markSessionEndClean() {
  ArtifactCore::FastSettingsStore sessionStore(sessionStateFilePath());
  sessionStore.setValue(QStringLiteral("Session/isRunning"), false);
  sessionStore.setValue(QStringLiteral("Session/lastCleanExitTimestamp"),
                        QDateTime::currentDateTime().toString(Qt::ISODate));
  sessionStore.sync();
}

}
