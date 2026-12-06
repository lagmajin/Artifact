#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QtGlobal>

namespace Artifact {

bool tryPopApplicationMcpFrame(QByteArray* input, QJsonObject* request);
QByteArray encodeApplicationMcpFrame(const QJsonObject& response);
int runMcpServerMode(int argc, char* argv[], quint16 tcpPort);

} // namespace Artifact
