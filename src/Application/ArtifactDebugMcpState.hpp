#pragma once

#include <QJsonObject>

namespace Artifact {

QJsonObject debugMcpNormalizeStateJson(QJsonObject state);
QJsonObject debugMcpReadStateJson();
bool debugMcpWriteStateJson(const QJsonObject& state);

}
