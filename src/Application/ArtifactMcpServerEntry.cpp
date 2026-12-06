#include "../../include/Application/ArtifactMcpServerEntry.hpp"
#include "ArtifactConsoleSetup.hpp"

#include <iostream>

#include <QCoreApplication>
#include <QDebug>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>

import Core.AI.Context;
import Core.AI.McpBridge;

namespace Artifact {

bool tryPopApplicationMcpFrame(QByteArray* input, QJsonObject* request)
{
  return ArtifactCore::McpBridge::tryPopFrame(input, request);
}

QByteArray encodeApplicationMcpFrame(const QJsonObject& response)
{
  return ArtifactCore::McpBridge::encodeFrame(response);
}

static int runMcpTcpServerMode(int argc, char *argv[], quint16 port) {
  QCoreApplication app(argc, argv);
  QTcpServer server;
  if (!server.listen(QHostAddress::LocalHost, port)) {
    qCritical() << "[MCP] Failed to listen on TCP port" << port << server.errorString();
    return 2;
  }
  QObject::connect(&server, &QTcpServer::newConnection, &server, [&server]() {
    while (server.hasPendingConnections()) {
      QTcpSocket *socket = server.nextPendingConnection();
      auto *buffer = new QByteArray();
      QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, buffer]() {
        buffer->append(socket->readAll());
        constexpr qsizetype kMaxMcpFrameBufferBytes = 16 * 1024 * 1024;
        if (buffer->size() > kMaxMcpFrameBufferBytes) {
          qWarning() << "[MCP] Disconnecting client with oversized frame buffer";
          socket->disconnectFromHost();
          return;
        }
        QJsonObject request;
        while (ArtifactCore::McpBridge::tryPopFrame(buffer, &request)) {
          const QJsonObject reply = ArtifactCore::McpBridge::handleRequest(
              request, ArtifactCore::AIContext());
          if (reply.isEmpty()) {
            continue;
          }
          socket->write(ArtifactCore::McpBridge::encodeFrame(reply));
        }
        socket->flush();
      });
      QObject::connect(socket, &QTcpSocket::disconnected, socket, [socket, buffer]() {
        delete buffer;
        socket->deleteLater();
      });
    }
  });
  qInfo() << "[MCP] Debug TCP server listening on localhost:" << port;
  return app.exec();
}

int runMcpServerMode(int argc, char *argv[], quint16 tcpPort) {
  if (tcpPort > 0) {
    return runMcpTcpServerMode(argc, argv, tcpPort);
  }
  Artifact::configureWindowsBinaryConsole();

  QByteArray inputBuffer;
  char chunk[4096];
  while (true) {
    std::cin.read(chunk, sizeof(chunk));
    const std::streamsize readCount = std::cin.gcount();
    if (readCount <= 0) {
      break;
    }
    inputBuffer.append(chunk, static_cast<int>(readCount));

    QJsonObject request;
    while (ArtifactCore::McpBridge::tryPopFrame(&inputBuffer, &request)) {
      const QJsonObject response = ArtifactCore::McpBridge::handleRequest(
          request, ArtifactCore::AIContext());
      if (response.isEmpty()) {
        continue;
      }
      const QByteArray frame = ArtifactCore::McpBridge::encodeFrame(response);
      std::cout.write(frame.constData(),
                      static_cast<std::streamsize>(frame.size()));
      std::cout.flush();
    }
  }

  return 0;
}

} // namespace Artifact
