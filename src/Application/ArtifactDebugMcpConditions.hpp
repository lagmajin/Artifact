#pragma once

#include <QJsonArray>
#include <QJsonObject>

namespace Artifact {

QJsonArray trimJsonArray(const QJsonArray& array, int maxEntries);
QJsonArray debugMcpWatchValues(const QJsonObject& state, const QJsonObject& snapshot);
bool debugMcpMatchesCondition(const QJsonObject& condition, const QJsonObject& snapshot);
bool debugMcpRecordBreakHit(QJsonObject& state, const QJsonObject& snapshot,
                            const QJsonObject& condition,
                            const QJsonArray& beforeSnapshots);

}
