#include "ArtifactDebugMcpConditions.hpp"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonValue>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>

namespace Artifact {

QJsonArray trimJsonArray(const QJsonArray& array, const int maxEntries) {
  if (array.size() <= maxEntries) {
    return array;
  }
  QJsonArray trimmed;
  const int start = std::max(0, static_cast<int>(array.size()) - maxEntries);
  for (int i = start; i < array.size(); ++i) {
    trimmed.append(array.at(i));
  }
  return trimmed;
}

static QJsonArray debugMcpSelectionArray(const QJsonObject& snapshot, const QString& key) {
  const QJsonObject selection = snapshot.value(QStringLiteral("selection")).toObject();
  return selection.value(key).toArray();
}

static QString debugMcpJoinedArray(const QJsonArray& array) {
  QStringList parts;
  parts.reserve(array.size());
  for (const QJsonValue& value : array) {
    parts.push_back(value.toString());
  }
  return parts.join(QStringLiteral(","));
}

static QString debugMcpSnapshotTraceText(const QJsonObject& snapshot) {
  const QJsonValue traceTextValue = snapshot.value(QStringLiteral("traceText"));
  if (traceTextValue.isString() && !traceTextValue.toString().trimmed().isEmpty()) {
    return traceTextValue.toString();
  }

  const QJsonValue traceValue = snapshot.value(QStringLiteral("trace"));
  if (traceValue.isString() && !traceValue.toString().trimmed().isEmpty()) {
    return traceValue.toString();
  }
  if (traceValue.isObject()) {
    return QString::fromUtf8(
        QJsonDocument(traceValue.toObject()).toJson(QJsonDocument::Compact));
  }
  if (traceValue.isArray()) {
    return QString::fromUtf8(
        QJsonDocument(traceValue.toArray()).toJson(QJsonDocument::Compact));
  }
  return QString();
}

static QString debugMcpSnapshotPropertiesText(const QJsonObject& snapshot) {
  const QJsonValue propertiesValue = snapshot.value(QStringLiteral("properties"));
  if (!propertiesValue.isArray()) {
    return QString();
  }

  QStringList parts;
  const QJsonArray properties = propertiesValue.toArray();
  parts.reserve(properties.size());
  for (const QJsonValue& propertyValue : properties) {
    const QJsonObject property = propertyValue.toObject();
    const QString path = property.value(QStringLiteral("path")).toString();
    const QJsonValue serializedValue =
        QJsonValue::fromVariant(property.value(QStringLiteral("value")).toVariant());
    QString value;
    if (serializedValue.isObject()) {
      value = QString::fromUtf8(
          QJsonDocument(serializedValue.toObject()).toJson(QJsonDocument::Compact));
    } else if (serializedValue.isArray()) {
      value = QString::fromUtf8(
          QJsonDocument(serializedValue.toArray()).toJson(QJsonDocument::Compact));
    } else if (serializedValue.isNull() || serializedValue.isUndefined()) {
      value = QStringLiteral("null");
    } else {
      value = serializedValue.toVariant().toString();
    }
    parts.push_back(QStringLiteral("%1=%2").arg(path, value));
  }
  return parts.join(QStringLiteral("\n"));
}

static QJsonValue debugMcpWatchValue(const QJsonObject& snapshot, const QString& path, bool* found) {
  if (found) {
    *found = false;
  }
  if (path.startsWith(QStringLiteral("property:"))) {
    const QString propertyPath = path.mid(QStringLiteral("property:").size());
    for (const QJsonValue& entryValue : snapshot.value(QStringLiteral("properties")).toArray()) {
      const QJsonObject entry = entryValue.toObject();
      if (entry.value(QStringLiteral("path")).toString() == propertyPath) {
        if (found) {
          *found = true;
        }
        return entry.value(QStringLiteral("value"));
      }
    }
    return QJsonValue(QJsonValue::Null);
  }

  QJsonValue value(snapshot);
  const QStringList segments = path.split('.', Qt::SkipEmptyParts);
  for (const QString& segment : segments) {
    if (!value.isObject()) {
      return QJsonValue(QJsonValue::Null);
    }
    const QJsonObject object = value.toObject();
    if (!object.contains(segment)) {
      return QJsonValue(QJsonValue::Null);
    }
    value = object.value(segment);
  }
  if (found) {
    *found = !segments.isEmpty();
  }
  return value;
}

QJsonArray debugMcpWatchValues(const QJsonObject& state, const QJsonObject& snapshot) {
  QJsonArray values;
  const QJsonArray descriptors = state.value(QStringLiteral("watchDescriptors")).toArray();
  for (const QJsonValue& descriptorValue : descriptors) {
    const QJsonObject descriptor = descriptorValue.toObject();
    if (!descriptor.value(QStringLiteral("enabled")).toBool(true)) {
      continue;
    }
    const QString path = descriptor.value(QStringLiteral("path")).toString().trimmed();
    if (path.isEmpty()) {
      continue;
    }
    bool found = false;
    QJsonObject value;
    value.insert(QStringLiteral("id"), descriptor.value(QStringLiteral("id")));
    value.insert(QStringLiteral("path"), path);
    value.insert(QStringLiteral("label"), descriptor.value(QStringLiteral("label")));
    value.insert(QStringLiteral("value"), debugMcpWatchValue(snapshot, path, &found));
    value.insert(QStringLiteral("found"), found);
    values.append(value);
  }
  return values;
}

static QString debugMcpSnapshotSignature(const QJsonObject& snapshot) {
  const QJsonArray layerIds = debugMcpSelectionArray(snapshot, QStringLiteral("layerIds"));
  const QJsonArray layerNames = debugMcpSelectionArray(snapshot, QStringLiteral("layerNames"));
  const QJsonObject diagnostics = snapshot.value(QStringLiteral("diagnostics")).toObject();
  const QJsonObject latestFailure = diagnostics.value(QStringLiteral("latestFailure")).toObject();
  return QStringLiteral("frame=%1|selectionIds=%2|selectionNames=%3|health=%4|diagSeq=%5|diagSeverity=%6|diagCode=%7|diagComponent=%8|trace=%9|properties=%10")
      .arg(snapshot.value(QStringLiteral("playback"))
               .toObject()
               .value(QStringLiteral("frame"))
               .toVariant()
               .toLongLong())
      .arg(debugMcpJoinedArray(layerIds))
      .arg(debugMcpJoinedArray(layerNames))
      .arg(snapshot.value(QStringLiteral("diagnostics"))
               .toObject()
               .value(QStringLiteral("healthState"))
               .toString())
      .arg(diagnostics.value(QStringLiteral("latestSequence")).toVariant().toLongLong())
      .arg(latestFailure.value(QStringLiteral("severity")).toString())
      .arg(latestFailure.value(QStringLiteral("code")).toString())
      .arg(latestFailure.value(QStringLiteral("component")).toString())
      .arg(debugMcpSnapshotTraceText(snapshot))
      .arg(debugMcpSnapshotPropertiesText(snapshot));
}

static QString debugMcpConditionSummary(const QJsonObject& condition) {
  const QString label = condition.value(QStringLiteral("label")).toString().trimmed();
  const QString suffix = label.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(label);
  return QStringLiteral("#%1 %2%3")
      .arg(condition.value(QStringLiteral("id")).toInt())
      .arg(condition.value(QStringLiteral("kind")).toString())
      .arg(suffix);
}

static QString debugMcpSnapshotSelectionKey(const QJsonObject& snapshot) {
  const QJsonArray layerIds = debugMcpSelectionArray(snapshot, QStringLiteral("layerIds"));
  const QJsonArray layerNames = debugMcpSelectionArray(snapshot, QStringLiteral("layerNames"));
  return QStringLiteral("%1|%2")
      .arg(debugMcpJoinedArray(layerIds))
      .arg(debugMcpJoinedArray(layerNames));
}

static QString debugMcpSnapshotHealthState(const QJsonObject& snapshot) {
  return snapshot.value(QStringLiteral("diagnostics"))
      .toObject()
      .value(QStringLiteral("healthState"))
      .toString();
}

static QJsonObject debugMcpLatestFailure(const QJsonObject& snapshot) {
  return snapshot.value(QStringLiteral("diagnostics"))
      .toObject()
      .value(QStringLiteral("latestFailure"))
      .toObject();
}

static qint64 debugMcpSnapshotFrame(const QJsonObject& snapshot) {
  return snapshot.value(QStringLiteral("playback"))
      .toObject()
      .value(QStringLiteral("frame"))
      .toVariant()
      .toLongLong();
}

bool debugMcpMatchesCondition(const QJsonObject& condition, const QJsonObject& snapshot) {
  if (!condition.value(QStringLiteral("enabled")).toBool(true)) {
    return false;
  }

  const QString kind = condition.value(QStringLiteral("kind")).toString();
  const QJsonValue rawValue = condition.value(QStringLiteral("value"));

  if (kind == QStringLiteral("frame_equals")) {
    return debugMcpSnapshotFrame(snapshot) ==
           rawValue.toVariant().toLongLong();
  }

  if (kind == QStringLiteral("frame_range")) {
    const QJsonObject value = rawValue.toObject();
    const qint64 frame = debugMcpSnapshotFrame(snapshot);
    const qint64 minFrame = value.value(QStringLiteral("min")).toVariant().toLongLong();
    const qint64 maxFrame = value.value(QStringLiteral("max")).toVariant().toLongLong();
    const bool lowerOk = !value.contains(QStringLiteral("min")) || frame >= minFrame;
    const bool upperOk = !value.contains(QStringLiteral("max")) || frame <= maxFrame;
    return lowerOk && upperOk;
  }

  if (kind == QStringLiteral("selection_contains")) {
    const QString selectionKey = debugMcpSnapshotSelectionKey(snapshot);
    if (rawValue.isArray()) {
      for (const QJsonValue& entry : rawValue.toArray()) {
        const QString needle = entry.toString();
        if (!needle.isEmpty() &&
            (selectionKey.contains(needle, Qt::CaseInsensitive) ||
             debugMcpJoinedArray(debugMcpSelectionArray(snapshot, QStringLiteral("layerIds")))
                 .contains(needle, Qt::CaseInsensitive) ||
             debugMcpJoinedArray(debugMcpSelectionArray(snapshot, QStringLiteral("layerNames")))
                 .contains(needle, Qt::CaseInsensitive))) {
          return true;
        }
      }
      return false;
    }
    const QString needle = rawValue.toString();
    return !needle.isEmpty() && selectionKey.contains(needle, Qt::CaseInsensitive);
  }

  if (kind == QStringLiteral("health_is")) {
    return debugMcpSnapshotHealthState(snapshot).compare(
               rawValue.toString(), Qt::CaseInsensitive) == 0;
  }

  if (kind == QStringLiteral("trace_contains")) {
    const QString needle = rawValue.toString().trimmed();
    return !needle.isEmpty() &&
           debugMcpSnapshotTraceText(snapshot).contains(needle, Qt::CaseInsensitive);
  }

  if (kind == QStringLiteral("diagnostic_severity_is")) {
    const QJsonObject failure = debugMcpLatestFailure(snapshot);
    return !failure.isEmpty() &&
           failure.value(QStringLiteral("severity")).toString().compare(
               rawValue.toString(), Qt::CaseInsensitive) == 0;
  }

  if (kind == QStringLiteral("diagnostic_code_is")) {
    const QJsonObject failure = debugMcpLatestFailure(snapshot);
    return !failure.isEmpty() &&
           failure.value(QStringLiteral("code")).toString().compare(
               rawValue.toString(), Qt::CaseInsensitive) == 0;
  }

  if (kind == QStringLiteral("diagnostic_matches")) {
    const QJsonObject failure = debugMcpLatestFailure(snapshot);
    const QJsonObject expected = rawValue.toObject();
    if (failure.isEmpty()) {
      return false;
    }
    const auto matches = [&failure, &expected](const QString& key) {
      return !expected.contains(key) ||
             failure.value(key).toString().compare(
                 expected.value(key).toString(), Qt::CaseInsensitive) == 0;
    };
    return matches(QStringLiteral("severity")) &&
           matches(QStringLiteral("code")) &&
           matches(QStringLiteral("component")) &&
           matches(QStringLiteral("objectId"));
  }

  if (kind == QStringLiteral("property_equals")) {
    const QJsonObject value = rawValue.toObject();
    const QString path = value.value(QStringLiteral("path")).toString(
        condition.value(QStringLiteral("path")).toString());
    if (path.isEmpty()) {
      return false;
    }

    const QJsonValue propertiesValue = snapshot.value(QStringLiteral("properties"));
    if (!propertiesValue.isArray()) {
      return false;
    }

    const QJsonArray properties = propertiesValue.toArray();
    for (const QJsonValue& entryValue : properties) {
      const QJsonObject entry = entryValue.toObject();
      if (entry.value(QStringLiteral("path")).toString() != path) {
        continue;
      }
      const QJsonValue entrySerialized =
          QJsonValue::fromVariant(entry.value(QStringLiteral("value")).toVariant());
      const QJsonValue expectedSerialized =
          QJsonValue::fromVariant(value.value(QStringLiteral("value")).toVariant());
      if (entrySerialized.isObject() && expectedSerialized.isObject()) {
        return entrySerialized.toObject() == expectedSerialized.toObject();
      }
      if (entrySerialized.isArray() && expectedSerialized.isArray()) {
        return entrySerialized.toArray() == expectedSerialized.toArray();
      }
      return entrySerialized.toVariant() == expectedSerialized.toVariant();
    }
    return false;
  }

  return false;
}

static bool debugMcpConditionAlreadyHit(const QJsonObject& state, int conditionId, const QString& signature) {
  const QJsonObject lastBreakHit = state.value(QStringLiteral("lastBreakHit")).toObject();
  return lastBreakHit.value(QStringLiteral("conditionId")).toInt(-1) == conditionId &&
         lastBreakHit.value(QStringLiteral("signature")).toString() == signature;
}

static void debugMcpAppendHistoryEntry(QJsonObject& state, QJsonObject entry) {
  QJsonArray history = state.value(QStringLiteral("history")).toArray();
  entry.insert(QStringLiteral("timestamp"),
               QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
  history.append(entry);
  if (history.size() > 100) {
    history = trimJsonArray(history, 100);
  }
  state.insert(QStringLiteral("history"), history);
}

bool debugMcpRecordBreakHit(QJsonObject& state, const QJsonObject& snapshot,
                            const QJsonObject& condition,
                            const QJsonArray& beforeSnapshots) {
  const int conditionId = condition.value(QStringLiteral("id")).toInt(-1);
  if (conditionId < 0) {
    return false;
  }

  const QString signature = debugMcpSnapshotSignature(snapshot);
  if (debugMcpConditionAlreadyHit(state, conditionId, signature)) {
    return false;
  }

  QJsonObject session = state.value(QStringLiteral("session")).toObject();
  const QString playbackState = snapshot.value(QStringLiteral("playback"))
      .toObject()
      .value(QStringLiteral("state"))
      .toString()
      .toLower();
  const bool wasPlaying = playbackState == QStringLiteral("playing");
  session.insert(QStringLiteral("paused"), true);
  session.insert(QStringLiteral("lastAction"), QStringLiteral("break-hit"));
  session.insert(QStringLiteral("pauseReason"), QStringLiteral("breakpoint"));
  session.insert(QStringLiteral("wasPlayingBeforePause"), wasPlaying);
  session.insert(QStringLiteral("pausedAtFrame"), debugMcpSnapshotFrame(snapshot));
  state.insert(QStringLiteral("session"), session);

  QJsonObject lastBreakHit;
  lastBreakHit.insert(QStringLiteral("conditionId"), conditionId);
  lastBreakHit.insert(QStringLiteral("condition"), condition);
  lastBreakHit.insert(QStringLiteral("reason"),
                      QStringLiteral("Matched %1").arg(debugMcpConditionSummary(condition)));
  lastBreakHit.insert(QStringLiteral("matchedAt"),
                      QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
  lastBreakHit.insert(QStringLiteral("signature"), signature);
  lastBreakHit.insert(QStringLiteral("snapshot"), snapshot);
  lastBreakHit.insert(QStringLiteral("watches"), debugMcpWatchValues(state, snapshot));
  lastBreakHit.insert(QStringLiteral("beforeSnapshots"), trimJsonArray(beforeSnapshots, 8));
  lastBreakHit.insert(QStringLiteral("afterSnapshots"), QJsonArray{});
  state.insert(QStringLiteral("lastBreakHit"), lastBreakHit);

  QJsonObject historyEntry;
  historyEntry.insert(QStringLiteral("type"), QStringLiteral("break-hit"));
  historyEntry.insert(QStringLiteral("conditionId"), conditionId);
  historyEntry.insert(QStringLiteral("conditionKind"),
                      condition.value(QStringLiteral("kind")).toString());
  debugMcpAppendHistoryEntry(state, historyEntry);
  return true;
}

}
