module;
#include <QTransform>
#include <QPointF>
#include <QRectF>
#include <QObject>
#include <QList>
#include <QThread>
#include <QEventLoop>
#include <QDir>
#include <QImage>
#include <QHash>
#include <QSet>
#include <QColor>
#include <QPainter>
#include <QFont>
#include <QSize>
#include <QSizeF>
#include <QMatrix4x4>
#include <Render/SceneShadowProjection.hpp>
#include <QFile>
#include <QDataStream>
#include <QTextOption>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QByteArray>
#include <QVariant>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>
#include <QRegularExpression>
#include <QLoggingCategory>
#include <QProcess>
#include <QUuid>
#include <QCoreApplication>
#include <QTextStream>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <OpenImageIO/typedesc.h>
#include <wobjectimpl.h>
#include <mutex>
#include <map>
#include <iostream>
#include <vector>
#include <string>
#include <unordered_map>
#include <set>
#include <unordered_set>
#include <memory>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <functional>
#include <optional>
#include <utility>
#include <array>
#include <mutex>
#include <thread>
#include <future>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <variant>
#include <any>
#include <atomic>
#include <condition_variable>
#include <queue>
#include <deque>
#include <list>
#include <tuple>
#include <numeric>
#include <regex>
#include <random>

module Artifact.Render.Queue.Service;

import Memory.SharedPtr;
import Render.Farm.Master;
import Application.AppSettings;
import Render.Farm.Types;
import Memory.SharedPtr;
import Artifact.Render.Queue.Service.Impl;

namespace Artifact {

    void ArtifactRenderQueueService::setFarmWorkerCount(int count) {
        impl_->farmWorkerCount_ = std::max(0, count);
        ArtifactCore::ArtifactAppSettings::instance()->setFarmWorkerCount(impl_->farmWorkerCount_);
    }

    int ArtifactRenderQueueService::farmWorkerCount() const {
        return impl_->farmWorkerCount_;
    }

    void ArtifactRenderQueueService::setFarmEnabled(bool enabled) {
        impl_->farmEnabled_ = enabled;
        ArtifactCore::ArtifactAppSettings::instance()->setFarmEnabled(impl_->farmEnabled_);
    }

    bool ArtifactRenderQueueService::farmEnabled() const {
        return impl_->farmEnabled_;
    }

    void ArtifactRenderQueueService::setFarmRetryPolicy(const ArtifactCore::RetryPolicy& policy) {
        impl_->farmRetryPolicy_ = policy;
        auto* as = ArtifactCore::ArtifactAppSettings::instance();
        as->setFarmRetryMaxAttempts(impl_->farmRetryPolicy_.maxAttempts);
        as->setFarmRetryInitialBackoffMs(impl_->farmRetryPolicy_.initialBackoffMs);
        as->setFarmRetryMaxBackoffMs(impl_->farmRetryPolicy_.maxBackoffMs);
    }

    ArtifactCore::RetryPolicy ArtifactRenderQueueService::farmRetryPolicy() const {
        return impl_->farmRetryPolicy_;
    }

    void ArtifactRenderQueueService::startFarmRpcServer(unsigned short port) {
        impl_->farmRpcPort_ = port;
        ArtifactCore::ArtifactAppSettings::instance()->setFarmRpcPort(port);
        ArtifactCore::RenderFarmMaster::instance().startRpcServer(port);
    }

    void ArtifactRenderQueueService::stopFarmRpcServer() {
        ArtifactCore::RenderFarmMaster::instance().stopRpcServer();
    }

    bool ArtifactRenderQueueService::isFarmRpcServerRunning() const {
        return ArtifactCore::RenderFarmMaster::instance().isRpcServerRunning();
    }

    QJsonObject ArtifactRenderQueueService::farmProgressSnapshot() const {
        const auto progress = ArtifactCore::RenderFarmMaster::instance().overallProgress();
        return QJsonObject{
            {QStringLiteral("completedFrames"), progress.completedFrames.load()},
            {QStringLiteral("failedFrames"), progress.failedFrames.load()},
            {QStringLiteral("totalFrames"), progress.totalFrames},
            {QStringLiteral("elapsedMs"), progress.elapsedMs},
            {QStringLiteral("estimatedRemainingMs"), progress.estimatedRemainingMs}
        };
    }

    void ArtifactRenderQueueService::setFarmRpcAuthToken(const QString& token) {
        ArtifactCore::RenderFarmMaster::instance().setRpcAuthToken(token.trimmed());
    }

    bool ArtifactRenderQueueService::setFarmRpcTlsCertificateFiles(
        const QString& certificateFile, const QString& privateKeyFile) {
        return ArtifactCore::RenderFarmMaster::instance().setRpcTlsCertificateFiles(
            certificateFile, privateKeyFile);
    }

    bool ArtifactRenderQueueService::setFarmWorkerMaintenance(
        const QString& workerId, bool maintenance) {
        return ArtifactCore::RenderFarmMaster::instance().setRemoteWorkerMaintenance(
            workerId.trimmed(), maintenance);
    }

    bool ArtifactRenderQueueService::startFarmHttpApi(unsigned short port) {
        return ArtifactCore::RenderFarmMaster::instance().startHttpApi(port);
    }

    void ArtifactRenderQueueService::stopFarmHttpApi() {
        ArtifactCore::RenderFarmMaster::instance().stopHttpApi();
    }

    bool ArtifactRenderQueueService::isFarmHttpApiRunning() const {
        return ArtifactCore::RenderFarmMaster::instance().isHttpApiRunning();
    }

    unsigned short ArtifactRenderQueueService::farmHttpApiPort() const {
        return ArtifactCore::RenderFarmMaster::instance().httpApiPort();
    }

    void ArtifactRenderQueueService::setFarmAllowRemoteWorkers(bool allow) {
        impl_->farmAllowRemote_ = allow;
        ArtifactCore::ArtifactAppSettings::instance()->setFarmAllowRemote(allow);
        ArtifactCore::RenderFarmMaster::instance().setAllowRemoteWorkers(allow);
    }

    bool ArtifactRenderQueueService::farmAllowRemoteWorkers() const {
        return impl_->farmAllowRemote_;
    }

    QJsonArray ArtifactRenderQueueService::farmWorkerSnapshot() const {
        return ArtifactCore::RenderFarmMaster::instance().remoteWorkerSnapshot();
    }

} // namespace Artifact
