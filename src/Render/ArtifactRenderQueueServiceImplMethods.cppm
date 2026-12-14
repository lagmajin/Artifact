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

#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
module Artifact.Render.Queue.Service.Impl;

import Render.Queue.Manager;
import Memory.SharedPtr;
import Artifact.Event.Effects.Types;




import Artifact.Render.Queue.Encoder;
import Artifact.Render.Queue.Job;
import Diagnostics.Logger;
import Artifact.Render.IRenderer;
import Artifact.Render.DiligentDeviceManager;
import Artifact.Render.GPUTextureCacheManager;
import Encoder.FFmpegEncoder;
import Configuration.LayeredConfigStore;
import Artifact.Composition.Abstract;
import Memory.SharedPtr;

namespace Artifact {
ArtifactRenderQueueServiceImpl::ArtifactRenderQueueServiceImpl() {
            // ArtifactCoreのレンダリングキューマネージャにコールバックを登録
            // （FFmpegEncoder disabled: エンコーダへの供給は processFramesForJob
            //  の消費者ループが担うため、このコールバックは空が正。旧 frameBuffer
            //  直列化バッファは参照ゼロのため撤去。instance 寿命に縛らない
            //  captureless lambda で登録）
            auto& coreQueueManager = ArtifactCore::RendererQueueManager::instance();
            coreQueueManager.setRenderFrameFunc(
                [](const ArtifactCore::Id&, int, const QString&) {
                });

            queueManager.jobAdded = [this](int index) {
                handleJobAdded(index);
            };

            queueManager.jobRemoved = [this](int index) {
                handleJobRemoved(index);
            };

            queueManager.jobUpdated = [this](int index) {
                handleJobUpdated(index);
            };

            queueManager.jobStatusChanged = [this](int index, ArtifactRenderJob::Status status) {
                handleJobStatusChanged(index, status);
            };

            queueManager.jobProgressChanged = [this](int index, int progress) {
                handleJobProgressChanged(index, progress);
            };

            queueManager.allJobsRemoved = [this]() {
                publishServiceEvent(RenderQueueServiceChangedEvent{
                    RenderQueueServiceChangeKind::AllJobsRemoved});
                if (allJobsRemoved) {
                    allJobsRemoved();
                }
            };

            queueManager.queueReordered = [this](int fromIndex, int toIndex) {
                publishServiceEvent(RenderQueueServiceChangedEvent{
                    RenderQueueServiceChangeKind::QueueReordered, fromIndex,
                    0, toIndex});
                if (queueReordered) {
                    queueReordered(fromIndex, toIndex);
                }
            };
}

ArtifactRenderQueueServiceImpl::~ArtifactRenderQueueServiceImpl() {
            shutdownRequested_.store(true, std::memory_order_release);
            if (workerThread_.joinable()) {
                workerThread_.join();
            }
            finishEncodeSessionCapture(QStringLiteral("service-destroyed"));
            if (gpuRenderer_ && gpuRenderer_->isInitialized()) {
                gpuRenderer_->destroy();
            }
}

void ArtifactRenderQueueServiceImpl::beginEncodeSessionCapture() {
            if (encodeSessionActive_) {
                return;
            }
            auto* logger = ArtifactCore::Logger::instance();
            logger->install();
            // A render that stalls never reaches finishEncodeSessionCapture(). Keep
            // the live application log enabled so its last completed stage survives.
            logger->setFileLoggingEnabled(true);
            encodeSessionActive_ = true;
            encodeSessionStartedAt_ = QDateTime::currentDateTime();
            qInfo() << "[EncodeSession] begin"
                    << "jobs=" << queueManager.jobCount()
                    << "selective=" << selectiveRun_;
            for (int index = 0; index < queueManager.jobCount(); ++index) {
                const auto job = queueManager.getJob(index);
                if (selectiveRun_ && !selectiveJobIndices_.contains(index)) {
                    continue;
                }
                qInfo() << "[EncodeSession][Job] configuration"
                        << "index=" << index
                        << "name=" << job.jobName
                        << "composition=" << job.compositionId.toString()
                        << "output=" << job.outputPath
                        << "format=" << job.outputFormat
                        << "codec=" << job.codec
                        << "profile=" << job.codecProfile
                        << "encoderBackend=" << job.encoderBackend
                        << "renderBackend=" << job.renderBackend
                        << "resolution=" << job.resolutionWidth << "x"
                        << job.resolutionHeight
                        << "fps=" << job.frameRate
                        << "bitrateKbps=" << job.bitrate
                        << "frames=" << job.startFrame << "-" << job.endFrame
                        << "integratedAudio=" << job.integratedRenderEnabled
                        << "audioSource=" << job.audioSourcePath
                        << "audioCodec=" << job.audioCodec;
            }
}

void ArtifactRenderQueueServiceImpl::finishEncodeSessionCapture(const QString& endReason) {
            if (!encodeSessionActive_) {
                return;
            }
            encodeSessionActive_ = false;
            qInfo() << "[EncodeSession] end" << "reason=" << endReason;
            const QDateTime finishedAt = QDateTime::currentDateTime();
            const auto allLogs = ArtifactCore::Logger::instance()->getLogs();
            std::vector<ArtifactCore::LogMessage> logs;
            logs.reserve(allLogs.size());
            QStringList failureEvidence;
            for (const auto& log : allLogs) {
                if (log.timestamp < encodeSessionStartedAt_ ||
                    log.timestamp > finishedAt) {
                    continue;
                }
                logs.push_back(log);
                const bool severe = log.level == ArtifactCore::LogLevel::Error ||
                                    log.level == ArtifactCore::LogLevel::Fatal;
                const bool encodingRelated =
                    log.message.contains(QStringLiteral("[Encode"), Qt::CaseInsensitive) ||
                    log.message.contains(QStringLiteral("[Render"), Qt::CaseInsensitive) ||
                    log.message.contains(QStringLiteral("[FFmpeg"), Qt::CaseInsensitive) ||
                    log.message.contains(QStringLiteral("encoder"), Qt::CaseInsensitive) ||
                    log.message.contains(QStringLiteral("mux"), Qt::CaseInsensitive);
                const bool diagnosticWarning =
                    log.level == ArtifactCore::LogLevel::Warning &&
                    encodingRelated &&
                    (log.message.contains(QStringLiteral("fail"), Qt::CaseInsensitive) ||
                     log.message.contains(QStringLiteral("error"), Qt::CaseInsensitive) ||
                     log.message.contains(QStringLiteral("timeout"), Qt::CaseInsensitive));
                if (severe || diagnosticWarning) {
                    failureEvidence.push_back(log.message);
                }
            }

            QString appData =
                QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            if (appData.isEmpty()) {
                appData = QDir::homePath();
            }
            QDir outputDir(
                QDir(appData).filePath(QStringLiteral("Logs/EncodeSessions")));
            if (!outputDir.mkpath(QStringLiteral("."))) {
                qWarning() << "[EncodeSession] failed to create log directory"
                           << outputDir.absolutePath();
                return;
            }
            const QFileInfoList oldLogs = outputDir.entryInfoList(
                {QStringLiteral("encode_session_*.log")},
                QDir::Files, QDir::Time);
            const QDateTime retentionCutoff = finishedAt.addDays(-7);
            for (int index = 0; index < oldLogs.size(); ++index) {
                if (index >= 99 || oldLogs[index].lastModified() < retentionCutoff) {
                    QFile::remove(oldLogs[index].absoluteFilePath());
                }
            }

            QSaveFile file(outputDir.filePath(
                QStringLiteral("encode_session_%1.log")
                    .arg(encodeSessionStartedAt_.toString(
                        QStringLiteral("yyyyMMdd_HHmmss_zzz")))));
            if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
                qWarning() << "[EncodeSession] failed to open log" << file.fileName();
                return;
            }

            QString output;
            output += QStringLiteral("Artifact render/encode diagnostic session\n");
            output += QStringLiteral("Started: %1\nFinished: %2\nDuration: %3 ms\nEnd reason: %4\n")
                .arg(encodeSessionStartedAt_.toString(Qt::ISODateWithMs),
                     finishedAt.toString(Qt::ISODateWithMs))
                .arg(encodeSessionStartedAt_.msecsTo(finishedAt))
                .arg(endReason);
            output += QStringLiteral("\n=== Job results ===\n");
            int completed = 0;
            int failed = 0;
            const auto statusName = [](ArtifactRenderJob::Status status) {
                switch (status) {
                case ArtifactRenderJob::Status::Pending: return QStringLiteral("pending");
                case ArtifactRenderJob::Status::Rendering: return QStringLiteral("rendering");
                case ArtifactRenderJob::Status::Completed: return QStringLiteral("completed");
                case ArtifactRenderJob::Status::Failed: return QStringLiteral("failed");
                case ArtifactRenderJob::Status::Canceled: return QStringLiteral("cancelled");
                }
                return QStringLiteral("unknown");
            };
            for (int index = 0; index < queueManager.jobCount(); ++index) {
                const auto job = queueManager.getJob(index);
                if (selectiveRun_ && !selectiveJobIndices_.contains(index)) {
                    continue;
                }
                completed += job.status == ArtifactRenderJob::Status::Completed ? 1 : 0;
                failed += job.status == ArtifactRenderJob::Status::Failed ? 1 : 0;
                output += QStringLiteral(
                    "Job %1: status=%2 progress=%3 output=%4 format=%5 codec=%6 "
                    "encoderBackend=%7 renderBackend=%8 error=%9\n")
                    .arg(index)
                    .arg(statusName(job.status))
                    .arg(job.progress)
                    .arg(job.outputPath, job.outputFormat, job.codec,
                         job.encoderBackend, job.renderBackend,
                         job.errorMessage);
            }
            output += QStringLiteral("Completed: %1  Failed: %2\n")
                .arg(completed).arg(failed);
            output += QStringLiteral("\n=== Automatic diagnosis ===\n");
            if (!failureEvidence.isEmpty()) {
                output += failureEvidence.join(QLatin1Char('\n'));
                output += QLatin1Char('\n');
            } else if (endReason != QStringLiteral("completed")) {
                output += QStringLiteral(
                    "Encoding did not complete normally. Inspect the final stage and "
                    "job status records below.\n");
            } else {
                output += QStringLiteral(
                    "No explicit encoder failure was captured.\n");
            }
            output += QStringLiteral("\n=== Session log ===\n");
            for (const auto& log : logs) {
                const char* level = "INFO";
                switch (log.level) {
                case ArtifactCore::LogLevel::Debug: level = "DEBUG"; break;
                case ArtifactCore::LogLevel::Info: level = "INFO"; break;
                case ArtifactCore::LogLevel::Warning: level = "WARNING"; break;
                case ArtifactCore::LogLevel::Error: level = "ERROR"; break;
                case ArtifactCore::LogLevel::Fatal: level = "FATAL"; break;
                }
                output += QStringLiteral("[%1][%2] %3")
                    .arg(log.timestamp.toString(
                             QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                         QString::fromLatin1(level), log.message);
                if (!log.context.isEmpty()) {
                    output += QStringLiteral(" (%1)").arg(log.context);
                }
                output += QLatin1Char('\n');
            }
            if (file.write(output.toUtf8()) < 0 || !file.commit()) {
                qWarning() << "[EncodeSession] failed to save log" << file.fileName();
                return;
            }
            qInfo() << "[EncodeSession] log saved" << file.fileName();
}

QString ArtifactRenderQueueServiceImpl::xpuNodeKindName(XpuNodeDesc::Kind kind) {
            switch (kind) {
            case XpuNodeDesc::Kind::CpuGroup:
                return QStringLiteral("cpu-group");
            case XpuNodeDesc::Kind::GpuAssist:
                return QStringLiteral("gpu-assist");
            case XpuNodeDesc::Kind::GpuFull:
            default:
                return QStringLiteral("gpu-full");
            }
}

QVariant ArtifactRenderQueueServiceImpl::xpuStartupOverride( const char* environmentName,  const char* configKey,  const char* legacyEnvironmentName,  bool reportConflict) {
            const QVariant configured = ArtifactCore::LayeredConfigStore::instance()
                .value(QString::fromLatin1(configKey));
            const QByteArray environmentValue = qgetenv(environmentName);
            const QByteArray legacyEnvironmentValue = legacyEnvironmentName
                ? qgetenv(legacyEnvironmentName) : QByteArray{};
            if (configured.isValid()) {
                if (reportConflict && (!environmentValue.isEmpty() ||
                                       !legacyEnvironmentValue.isEmpty())) {
                    static std::atomic_flag reportedConflict = ATOMIC_FLAG_INIT;
                    if (!reportedConflict.test_and_set(
                            std::memory_order_relaxed)) {
                        qWarning().noquote()
                            << "[StartupFlags]" << environmentName
                            << "is set in the environment but"
                            << configKey
                            << "is set in ArtifactStartup.json; the JSON value wins.";
                    }
                }
                return configured;
            }
            if (!environmentValue.isEmpty()) {
                return QString::fromLocal8Bit(environmentValue);
            }
            if (!legacyEnvironmentValue.isEmpty()) {
                return QString::fromLocal8Bit(legacyEnvironmentValue);
            }
            return {};
}

std::optional<bool> ArtifactRenderQueueServiceImpl::parseXpuBool(const QVariant& value) {
            const QString text = value.toString().trimmed().toLower();
            if (text == QLatin1String("1") || text == QLatin1String("on") ||
                text == QLatin1String("true") || text == QLatin1String("yes")) {
                return true;
            }
            if (text == QLatin1String("0") || text == QLatin1String("off") ||
                text == QLatin1String("false") || text == QLatin1String("no")) {
                return false;
            }
            return std::nullopt;
}

QString ArtifactRenderQueueServiceImpl::xpuSpecString() {
            static const QVariant setting = xpuStartupOverride(
                "ARTIFACT_XPU", "RenderQueue/XpuSpec", "ARTIFACT_HETERO");
            return setting.toString().trimmed();
}

int ArtifactRenderQueueServiceImpl::xpuEncoderThreadsForMixedBudget(int hardwareThreads) {
            static const QVariant setting = xpuStartupOverride(
                "ARTIFACT_XPU_ENCODER_THREADS",
                "RenderQueue/XpuEncoderThreads", nullptr, false);
            bool ok = false;
            const int configured = setting.toInt(&ok);
            const int requested = ok ? std::clamp(configured, 0, 64) : 0;
            const int usableThreads = std::max(1, hardwareThreads - 3);
            return requested > 0
                ? std::min(requested, usableThreads)
                : 1;
}

QString ArtifactRenderQueueServiceImpl::xpuIgpuRole() const {
            const QString spec = xpuSpecString().toLower();
            if (spec.contains(QStringLiteral("igpu=off"))) {
                return QStringLiteral("off");
            }
            if (spec.contains(QStringLiteral("igpu=assist"))) {
                return QStringLiteral("assist");
            }
            if (spec.contains(QStringLiteral("igpu=full"))) {
                return QStringLiteral("full");
            }
            return QStringLiteral("full");
}

std::vector<ArtifactRenderQueueServiceImpl::XpuNodeDesc> ArtifactRenderQueueServiceImpl::buildXpuPlan() const {
            std::vector<XpuNodeDesc> plan;
            XpuNodeDesc cpu;
            cpu.kind = XpuNodeDesc::Kind::CpuGroup;
            cpu.id = QStringLiteral("cpu:0");
            cpu.maxInFlight = std::max(1, maxInFlightFrames_);
            cpu.memoryBudgetBytes = 0; // bounded by outputBuffer limits
            plan.push_back(cpu);

            const QString igpuRole = xpuIgpuRole();
            std::vector<GpuAdapterCandidate> candidates;
            const auto activeDevice = gpuRenderer_
                ? gpuRenderer_->device()
                : Diligent::RefCntAutoPtr<Diligent::IRenderDevice>{};
            QString activeBackend;
            if (activeDevice) {
                switch (activeDevice->GetDeviceInfo().Type) {
                    case Diligent::RENDER_DEVICE_TYPE_D3D12:
                        activeBackend = QStringLiteral("d3d12");
                        break;
                    case Diligent::RENDER_DEVICE_TYPE_VULKAN:
                        activeBackend = QStringLiteral("vulkan");
                        break;
                    default:
                        break;
                }
            }
            if (activeDevice && activeDevice->GetDeviceInfo().Type ==
                                    Diligent::RENDER_DEVICE_TYPE_VULKAN) {
                // Diligent's Vulkan factory uses process-global function
                // pointers and rejects adapter enumeration while a device is
                // alive. The active device already owns the selected adapter
                // snapshot, so use it for this diagnostic plan instead of
                // probing the Vulkan factory again.
                const auto& adapter = activeDevice->GetAdapterInfo();
                GpuAdapterCandidate candidate;
                candidate.name = QString::fromLatin1(adapter.Description).trimmed();
                candidate.backend = QStringLiteral("vulkan");
                candidate.vendorId = adapter.VendorId;
                candidate.deviceId = adapter.DeviceId;
                candidate.localMemoryBytes = adapter.Memory.LocalMemory;
                candidate.unifiedMemoryBytes = adapter.Memory.UnifiedMemory;
                candidate.selected = true;
                switch (adapter.Type) {
                    case Diligent::ADAPTER_TYPE_DISCRETE:
                        candidate.type = QStringLiteral("Discrete");
                        break;
                    case Diligent::ADAPTER_TYPE_INTEGRATED:
                        candidate.type = QStringLiteral("Integrated");
                        break;
                    case Diligent::ADAPTER_TYPE_SOFTWARE:
                        candidate.type = QStringLiteral("Software");
                        break;
                    case Diligent::ADAPTER_TYPE_UNKNOWN:
                    default:
                        candidate.type = QStringLiteral("Unknown");
                        break;
                }
                candidates.push_back(std::move(candidate));
                // Preserve the active Vulkan adapter without probing its
                // single-instance factory, while still discovering D3D12
                // devices that can run as independent XPU workers.
                DiligentDeviceManager probe;
                auto d3d12Candidates = probe.availableAdapters(
                    QStringLiteral("vulkan"));
                for (auto& d3d12Candidate : d3d12Candidates) {
                    candidates.push_back(std::move(d3d12Candidate));
                }
            } else {
                DiligentDeviceManager probe;
                candidates = probe.availableAdapters();
            }
            for (const auto& candidate : candidates) {
                const bool crossBackendD3D12Worker =
                    activeBackend == QLatin1String("vulkan") &&
                    candidate.backend.compare(
                        QStringLiteral("d3d12"), Qt::CaseInsensitive) == 0;
                if (crossBackendD3D12Worker && activeDevice) {
                    const auto& activeAdapter = activeDevice->GetAdapterInfo();
                    const QString activeName = QString::fromLatin1(
                        activeAdapter.Description).trimmed();
                    const bool samePciIdentity = activeAdapter.VendorId != 0 &&
                        activeAdapter.DeviceId != 0 &&
                        candidate.vendorId == activeAdapter.VendorId &&
                        candidate.deviceId == activeAdapter.DeviceId;
                    QString activeAdapterType;
                    if (activeAdapter.Type ==
                        Diligent::ADAPTER_TYPE_INTEGRATED) {
                        activeAdapterType = QStringLiteral("Integrated");
                    } else if (activeAdapter.Type ==
                               Diligent::ADAPTER_TYPE_DISCRETE) {
                        activeAdapterType = QStringLiteral("Discrete");
                    }
                    const bool sameDescription =
                        candidate.name == activeName &&
                        candidate.type.compare(
                            activeAdapterType, Qt::CaseInsensitive) == 0 &&
                        !activeAdapterType.isEmpty();
                    if (samePciIdentity || sameDescription) {
                        // One physical GPU can appear once per API. Do not
                        // schedule the active Vulkan adapter again via D3D12.
                        continue;
                    }
                }
                if (!activeBackend.isEmpty() &&
                    candidate.backend.compare(
                        activeBackend, Qt::CaseInsensitive) != 0 &&
                    !crossBackendD3D12Worker) {
                    continue;
                }
                if (candidate.type.compare(
                        QStringLiteral("Software"), Qt::CaseInsensitive) == 0) {
                    continue;
                }
                const bool isDiscrete = candidate.type.compare(
                    QStringLiteral("Discrete"), Qt::CaseInsensitive) == 0;
                const bool isIntegrated = candidate.type.compare(
                    QStringLiteral("Integrated"), Qt::CaseInsensitive) == 0;
                XpuNodeDesc node;
                node.adapterId = static_cast<int>(candidate.adapterId);
                node.backend = candidate.backend;
                node.adapterType = candidate.type;
                node.autoScore = candidate.autoScore;
                node.selected = candidate.selected;
                if (activeDevice && !activeBackend.isEmpty() &&
                    candidate.backend.compare(
                        activeBackend, Qt::CaseInsensitive) == 0) {
                    const auto& activeAdapter = activeDevice->GetAdapterInfo();
                    node.selected = node.selected ||
                        (candidate.vendorId == activeAdapter.VendorId &&
                         candidate.deviceId == activeAdapter.DeviceId &&
                         candidate.name == QString::fromLatin1(
                             activeAdapter.Description).trimmed());
                }
                node.maxInFlight = 1; // one immediate context per worker
                node.memoryBudgetBytes = candidate.localMemoryBytes != 0
                    ? static_cast<quint64>(candidate.localMemoryBytes)
                    : static_cast<quint64>(candidate.unifiedMemoryBytes);
                if (isDiscrete) {
                    node.kind = XpuNodeDesc::Kind::GpuFull;
                    node.id = QStringLiteral("gpu:%1:%2")
                        .arg(node.backend)
                        .arg(node.adapterId);
                } else if (isIntegrated) {
                    if (!shouldIncludeIntegratedGpuWorkers()) {
                        continue;
                    }
                    node.kind = (igpuRole == QLatin1String("assist"))
                        ? XpuNodeDesc::Kind::GpuAssist
                        : XpuNodeDesc::Kind::GpuFull;
                    node.id = QStringLiteral("igpu:%1:%2")
                        .arg(node.backend)
                        .arg(node.adapterId);
                } else {
                    continue;
                }
                plan.push_back(node);
            }
            return plan;
}

QString ArtifactRenderQueueServiceImpl::xpuPlanDebugState(const std::vector<XpuNodeDesc>& plan) {
            if (plan.empty()) {
                return QStringLiteral("xpuPlan nodes=0");
            }
            QStringList parts;
            parts.reserve(static_cast<qsizetype>(plan.size()));
            for (const auto& node : plan) {
                parts.push_back(
                    QStringLiteral("id=%1 kind=%2 backend=%3 adapter=%4 selected=%5 score=%6 budgetMiB=%7 inFlight=%8")
                        .arg(node.id)
                        .arg(xpuNodeKindName(node.kind))
                        .arg(node.backend.isEmpty() ? QStringLiteral("<none>") : node.backend)
                        .arg(node.adapterId)
                        .arg(node.selected)
                        .arg(node.autoScore)
                        .arg(node.memoryBudgetBytes / (1024ull * 1024ull))
                        .arg(node.maxInFlight));
            }
            return QStringLiteral("xpuPlan nodes=%1 [%2]")
                .arg(static_cast<qulonglong>(plan.size()))
                .arg(parts.join(QStringLiteral(" | ")));
}

bool ArtifactRenderQueueServiceImpl::xpuMixedRequested() const {
            return xpuSpecString().toLower().contains(
                QStringLiteral("mixed=on"));
}

int ArtifactRenderQueueServiceImpl::resolveMaxInFlightFrames() {
            bool ok = false;
            const int value = xpuMaxInFlightSetting().toInt(&ok);
            if (!ok) {
                return 4;
            }
            return std::clamp(value, 1, 64);
}

bool ArtifactRenderQueueServiceImpl::hasExplicitMaxInFlightFrames() {
            return xpuMaxInFlightSetting().isValid();
}

QVariant ArtifactRenderQueueServiceImpl::xpuMaxInFlightSetting() {
            static const QVariant setting = xpuStartupOverride(
                "ARTIFACT_XPU_MAX_IN_FLIGHT",
                "RenderQueue/XpuMaxInFlight");
            return setting;
}

int ArtifactRenderQueueServiceImpl::xpuPreviewMinIntervalMs() {
            static const int value = [] {
                bool ok = false;
                const QVariant setting = xpuStartupOverride(
                    "ARTIFACT_XPU_PREVIEW_MIN_INTERVAL_MS",
                    "RenderQueue/XpuPreviewMinIntervalMs");
                const int configured = setting.toInt(&ok);
                return ok ? std::clamp(configured, 0, 60000) : 250;
            }();
            return value;
}

bool ArtifactRenderQueueServiceImpl::xpuAsyncSequenceEnabled() {
            const QString direct = xpuAsyncSequenceSetting()
                .toString().trimmed().toLower();
            if (direct == QLatin1String("off") || direct == QLatin1String("0") ||
                direct == QLatin1String("false") || direct == QLatin1String("no")) {
                return false;
            }
            if (direct == QLatin1String("1") || direct == QLatin1String("on") ||
                direct == QLatin1String("true") || direct == QLatin1String("yes") ||
                direct == QLatin1String("manager")) {
                return true;
            }
            const QString spec = xpuSpecString().toLower();
            return !spec.contains(QStringLiteral("asyncseq=off"));
}

bool ArtifactRenderQueueServiceImpl::xpuAsyncSequenceUseManager() {
            const QString direct = xpuAsyncSequenceSetting()
                .toString().trimmed().toLower();
            if (direct == QLatin1String("manager")) {
                return true;
            }
            return xpuSpecString().toLower().contains(
                QStringLiteral("asyncseq=manager"));
}

QVariant ArtifactRenderQueueServiceImpl::xpuAsyncSequenceSetting() {
            static const QVariant setting = xpuStartupOverride(
                "ARTIFACT_XPU_ASYNC_SEQUENCE",
                "RenderQueue/XpuAsyncSequence");
            return setting;
}

bool ArtifactRenderQueueServiceImpl::xpuParityHashEnabled() {
            static const QVariant direct = xpuStartupOverride(
                "ARTIFACT_XPU_PARITY_HASH", "RenderQueue/XpuParityHash");
            if (direct.isValid()) {
                return parseXpuBool(direct).value_or(false);
            }
            return xpuSpecString().toLower().contains(
                QStringLiteral("parity=on"));
}

bool ArtifactRenderQueueServiceImpl::xpuPipelineEnabled() {
            static const QVariant direct = xpuStartupOverride(
                "ARTIFACT_XPU_PIPELINE", "RenderQueue/XpuPipeline");
            if (direct.isValid()) {
                return parseXpuBool(direct).value_or(false);
            }
            return xpuSpecString().toLower().contains(
                QStringLiteral("pipeline=on"));
}

bool ArtifactRenderQueueServiceImpl::xpuBenchEnabled() {
            static const QVariant direct = xpuStartupOverride(
                "ARTIFACT_XPU_BENCH", "RenderQueue/XpuBench");
            if (direct.isValid()) {
                return parseXpuBool(direct).value_or(false);
            }
            return xpuSpecString().toLower().contains(
                QStringLiteral("bench=on"));
}

size_t ArtifactRenderQueueServiceImpl::xpuImageParityHash(const QImage& image) {
            if (image.isNull()) {
                return 0;
            }
            size_t h = 1469598103934665603ULL;
            h ^= static_cast<size_t>(image.width());
            h *= 1099511628211ULL;
            h ^= static_cast<size_t>(image.height());
            h *= 1099511628211ULL;
            h ^= static_cast<size_t>(image.format());
            h *= 1099511628211ULL;
            const QImage conv = image.format() == QImage::Format_RGBA8888
                ? image : image.convertToFormat(QImage::Format_RGBA8888);
            const uchar* bits = conv.constBits();
            const size_t bytes = static_cast<size_t>(conv.sizeInBytes());
            // Sample every 16 bytes to keep consumer overhead bounded
            // while still catching CPU/GPU pixel diffs. Tail byte included.
            for (size_t i = 0; i < bytes; i += 16) {
                h ^= static_cast<size_t>(bits[i]);
                h *= 1099511628211ULL;
            }
            if (bytes > 0) {
                h ^= static_cast<size_t>(bits[bytes - 1]);
                h *= 1099511628211ULL;
            }
            return h;
}

size_t ArtifactRenderQueueServiceImpl::xpuImageParityHash( const ArtifactCore::ImageF32x4_RGBA& image) {
            if (image.isEmpty()) {
                return 0;
            }
            size_t h = 1469598103934665603ULL;
            h ^= static_cast<size_t>(image.width());
            h *= 1099511628211ULL;
            h ^= static_cast<size_t>(image.height());
            h *= 1099511628211ULL;
            h ^= 32u;
            h *= 1099511628211ULL;
            const float* rgba = image.rgba32fData();
            if (!rgba) {
                return 0;
            }
            const auto* bytes = reinterpret_cast<const unsigned char*>(
                rgba);
            const size_t byteCount = static_cast<size_t>(image.width()) *
                static_cast<size_t>(image.height()) * 4u * sizeof(float);
            for (size_t i = 0; i < byteCount; i += 16) {
                h ^= static_cast<size_t>(bytes[i]);
                h *= 1099511628211ULL;
            }
            if (byteCount > 0) {
                h ^= static_cast<size_t>(bytes[byteCount - 1]);
                h *= 1099511628211ULL;
            }
            return h;
}

size_t ArtifactRenderQueueServiceImpl::xpuCombineParityHash(size_t combined,  size_t frameHash) {
            return combined ^ (frameHash + 0x9e3779b97f4a7c15ULL +
                               (combined << 6) + (combined >> 2));
}

ArtifactRenderQueueServiceImpl::RenderBackend ArtifactRenderQueueServiceImpl::parseRenderBackend(const QString& backend) {
            const QString value = normalizeRenderBackend(backend);
            if (value == QLatin1String("gpu")) {
                return RenderBackend::GPU;
            }
            if (value == QLatin1String("cpu")) {
                return RenderBackend::CPU;
            }
            return RenderBackend::Auto;
}

QString ArtifactRenderQueueServiceImpl::renderBackendName(RenderBackend backend) {
            switch (backend) {
            case RenderBackend::CPU:
                return QStringLiteral("cpu");
            case RenderBackend::GPU:
                return QStringLiteral("gpu");
            case RenderBackend::Auto:
            default:
                return QStringLiteral("auto");
            }
}

ArtifactRenderQueueServiceImpl::RenderBackend ArtifactRenderQueueServiceImpl::effectiveRenderBackendForJob(const ArtifactRenderJob& job) const {
            const RenderBackend jobBackend = parseRenderBackend(job.renderBackend);
            if (jobBackend != RenderBackend::Auto) {
                return jobBackend;
            }
            return renderBackend_;
}

bool ArtifactRenderQueueServiceImpl::usesExternalRenderer(const ArtifactRenderJob& job) const {
            return normalizeRenderBackend(job.renderBackend) == QStringLiteral("external");
}

QString ArtifactRenderQueueServiceImpl::resolveExternalRendererExecutablePath() const {
            const QString exeName =
#if defined(Q_OS_WIN)
                QStringLiteral("artifact-renderer.exe");
#else
                QStringLiteral("artifact-renderer");
#endif
            const QString appDir = QCoreApplication::applicationDirPath();
            const QString currentDir = QDir::currentPath();
            const QStringList candidates = {
                QDir(appDir).filePath(exeName),
                QDir(appDir).filePath(QStringLiteral("../") + exeName),
                QDir(currentDir).filePath(exeName),
                QDir(currentDir).filePath(QStringLiteral("bin/") + exeName)
            };
            for (const QString& candidate : candidates) {
                const QFileInfo info(candidate);
                if (info.exists() && info.isFile()) {
                    return info.absoluteFilePath();
                }
            }
            return exeName;
}

QString ArtifactRenderQueueServiceImpl::externalRenderWorkDir(const ArtifactRenderJob& job,  int index) const {
            QString tempRoot = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
            if (tempRoot.trimmed().isEmpty()) {
                tempRoot = QDir::tempPath();
            }
            const QString safeId = job.compositionId.toString().trimmed().isEmpty()
                ? QStringLiteral("composition")
                : job.compositionId.toString();
            const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
            return QDir(tempRoot).filePath(
                QStringLiteral("ArtifactStudio/external-render/%1_%2_%3")
                    .arg(index)
                    .arg(safeId)
                    .arg(stamp));
}

bool ArtifactRenderQueueServiceImpl::writeJsonDocumentFile(const QString& path,  const QJsonObject& object,  QString* errorMessage) {
            QDir dir(QFileInfo(path).absolutePath());
            if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral("Failed to create external renderer job directory: %1").arg(dir.absolutePath());
                }
                return false;
            }

            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral("Failed to write external renderer job file: %1").arg(path);
                }
                return false;
            }
            file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
            if (!file.commit()) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral("Failed to commit external renderer job file: %1").arg(path);
                }
                return false;
            }
            return true;
}

void ArtifactRenderQueueServiceImpl::applyExternalRendererEvent(int index,  const QJsonObject& event) {
            const QString eventName = event.value(QStringLiteral("event")).toString();
            if (eventName == QStringLiteral("renderProgress")) {
                const int progress = std::clamp(event.value(QStringLiteral("progress")).toInt(0), 0, 100);
                if (owner_) {
                    QMetaObject::invokeMethod(owner_, [this, index, progress]() {
                        queueManager.setJobProgress(index, progress);
                    }, Qt::QueuedConnection);
                }
            } else if (eventName == QStringLiteral("renderCompleted")) {
                if (owner_) {
                    QMetaObject::invokeMethod(owner_, [this, index]() {
                        queueManager.setJobProgress(index, 100);
                    }, Qt::QueuedConnection);
                }
            }
}

void ArtifactRenderQueueServiceImpl::consumeExternalRendererJsonLines(int index,  QByteArray* buffer) {
            if (!buffer) {
                return;
            }
            for (;;) {
                const int newline = buffer->indexOf('\n');
                if (newline < 0) {
                    break;
                }
                const QByteArray line = buffer->left(newline).trimmed();
                buffer->remove(0, newline + 1);
                if (line.isEmpty()) {
                    continue;
                }
                QJsonParseError parseError;
                const QJsonDocument doc = QJsonDocument::fromJson(line, &parseError);
                if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
                    applyExternalRendererEvent(index, doc.object());
                }
            }
}

bool ArtifactRenderQueueServiceImpl::encodeSequenceToVideo(const ArtifactRenderJob& job,  const QString& sequenceDir,  const QString& finalOutputPath,  QString* failureReason) {
            const QString ffmpegPath = resolveFfmpegExePath();
            if (ffmpegPath.isEmpty() || ffmpegPath == QStringLiteral("ffmpeg.exe")) {
                if (failureReason) {
                    *failureReason = QStringLiteral("FFmpeg executable not found. Please ensure FFmpeg is installed and in the PATH.");
                }
                return false;
            }

            const QString fpsStr = QString::number(job.frameRate > 0.0 ? job.frameRate : 30.0, 'f', 2);
            const QString inputPattern = QDir(sequenceDir).filePath(
                QStringLiteral("%1_%2%3d.png")
                    .arg(job.compositionId.toString())
                    .arg(QLatin1Char('%'))
                    .arg(std::clamp(job.framePadding, 1, 10)));
            
            QStringList args;
            args << QStringLiteral("-n")
                 << QStringLiteral("-framerate") << fpsStr
                 << QStringLiteral("-i") << inputPattern;

            SequenceVideoOutputOptions outputOptions;
            QStringList outputArguments;
            if (!sequenceVideoOutputOptionsForJob(
                    job, &outputOptions, &outputArguments, failureReason)) {
                return false;
            }

            const QFileInfo destinationInfo(finalOutputPath);
            const QString outputSuffix = destinationInfo.suffix();
            QString temporaryFileName = destinationInfo.completeBaseName() +
                QStringLiteral(".partial-") +
                QUuid::createUuid().toString(QUuid::WithoutBraces);
            if (!outputSuffix.isEmpty()) {
                temporaryFileName += QLatin1Char('.') + outputSuffix;
            }
            const QString temporaryOutputPath =
                destinationInfo.dir().filePath(temporaryFileName);
            args.append(outputArguments);
            args << temporaryOutputPath;

            QProcess process;
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(ffmpegPath, args);
            if (!process.waitForStarted(5000)) {
                QFile::remove(temporaryOutputPath);
                if (failureReason) {
                    *failureReason = QStringLiteral("Failed to start FFmpeg for video encoding.");
                }
                return false;
            }

            if (!process.waitForFinished(-1)) {
                process.kill();
                process.waitForFinished(5000);
                QFile::remove(temporaryOutputPath);
                if (failureReason) {
                    *failureReason = QStringLiteral("FFmpeg encoding timed out or was interrupted.");
                }
                return false;
            }

            if (process.exitCode() != 0) {
                QFile::remove(temporaryOutputPath);
                if (failureReason) {
                    *failureReason = QStringLiteral("FFmpeg encoding failed: %1").arg(QString::fromUtf8(process.readAllStandardOutput()).trimmed());
                }
                return false;
            }

            const QFileInfo temporaryInfo(temporaryOutputPath);
            if (!temporaryInfo.isFile() || temporaryInfo.size() <= 0) {
                QFile::remove(temporaryOutputPath);
                if (failureReason) {
                    *failureReason = QStringLiteral(
                        "FFmpeg reported success without producing a non-empty video file.");
                }
                return false;
            }

            QString backupOutputPath;
            if (QFileInfo::exists(finalOutputPath)) {
                if (job.autoVersionOutput) {
                    QFile::remove(temporaryOutputPath);
                    if (failureReason) {
                        *failureReason = QStringLiteral(
                            "The output path became occupied while encoding; the existing file was preserved.");
                    }
                    return false;
                }
                if (!QFileInfo(finalOutputPath).isFile()) {
                    QFile::remove(temporaryOutputPath);
                    if (failureReason) {
                        *failureReason = QStringLiteral(
                            "The output path exists but is not a regular file.");
                    }
                    return false;
                }
                backupOutputPath = finalOutputPath + QStringLiteral(".backup-") +
                    QUuid::createUuid().toString(QUuid::WithoutBraces);
                QFile existingOutput(finalOutputPath);
                if (!existingOutput.rename(backupOutputPath)) {
                    QFile::remove(temporaryOutputPath);
                    if (failureReason) {
                        *failureReason = QStringLiteral(
                            "Could not preserve the existing output before replacement.");
                    }
                    return false;
                }
            }

            QFile temporaryOutput(temporaryOutputPath);
            if (!temporaryOutput.rename(finalOutputPath)) {
                QString restoreFailure;
                if (!backupOutputPath.isEmpty()) {
                    QFile backupOutput(backupOutputPath);
                    if (!backupOutput.rename(finalOutputPath)) {
                        restoreFailure = QStringLiteral(
                            " The previous output remains at %1.").arg(backupOutputPath);
                    }
                }
                QFile::remove(temporaryOutputPath);
                if (failureReason) {
                    *failureReason = QStringLiteral(
                        "Could not move the completed encode to its output path.%1")
                        .arg(restoreFailure);
                }
                return false;
            }
            if (!backupOutputPath.isEmpty()) {
                QFile::remove(backupOutputPath);
            }

            return true;
}

bool ArtifactRenderQueueServiceImpl::runExternalRendererJob(const ArtifactRenderJob& job,  int index,  QString* failureReason) {
            const QString format = Artifact::deriveContainerFromJob(job);
            const bool isImageSequence = (format == QStringLiteral("png") || format == QStringLiteral("exr") || 
                                          format == QStringLiteral("tiff") || format == QStringLiteral("jpeg") || 
                                          format == QStringLiteral("bmp"));

            QString tempSequenceDir;
            QString workDir;
            QString summaryPath;
            QString eventLogPath;
            QString cancelPath;
            QJsonObject jobJson;

            if (!isImageSequence) {
                tempSequenceDir = externalRenderWorkDir(job, index);
                QDir().mkpath(tempSequenceDir);
                
                ArtifactRenderJob tempJob = job;
                tempJob.outputPath = tempSequenceDir;
                tempJob.outputFormat = QStringLiteral("png");
                
                jobJson = buildExternalRendererJobJson(tempJob, tempSequenceDir, &summaryPath, &eventLogPath, &cancelPath);
                workDir = tempSequenceDir;
            } else {
                workDir = externalRenderWorkDir(job, index);
                jobJson = buildExternalRendererJobJson(job, workDir, &summaryPath, &eventLogPath, &cancelPath);
            }
            const QString jobPath = QDir(workDir).filePath(QStringLiteral("job.json"));
            if (!writeJsonDocumentFile(jobPath, jobJson, failureReason)) {
                if (!tempSequenceDir.isEmpty()) {
                    QDir(tempSequenceDir).removeRecursively();
                }
                return false;
            }

            QProcess process;
            process.setProcessChannelMode(QProcess::SeparateChannels);
            QStringList args;
            args << QStringLiteral("--job") << jobPath;

            const QString executable = resolveExternalRendererExecutablePath();
            process.start(executable, args);
            if (!process.waitForStarted(10000)) {
                if (failureReason) {
                    *failureReason = QStringLiteral("Failed to start external renderer: %1").arg(executable);
                }
                if (!tempSequenceDir.isEmpty()) {
                    QDir(tempSequenceDir).removeRecursively();
                }
                return false;
            }

            QByteArray stdoutBuffer;
            QByteArray stderrBuffer;
            auto consumeOutput = [&]() {
                stdoutBuffer.append(process.readAllStandardOutput());
                stderrBuffer.append(process.readAllStandardError());
                consumeExternalRendererJsonLines(index, &stdoutBuffer);
                consumeExternalRendererJsonLines(index, &stderrBuffer);
            };

            while (!process.waitForFinished(100)) {
                consumeOutput();
                if (shutdownRequested_.load(std::memory_order_acquire) ||
                    queueManager.getJob(index).status != ArtifactRenderJob::Status::Rendering) {
                    QFile cancelFile(cancelPath);
                    if (cancelFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                        cancelFile.write("cancel\n");
                    }
                    if (!process.waitForFinished(3000)) {
                        process.terminate();
                        if (!process.waitForFinished(3000)) {
                            process.kill();
                            process.waitForFinished(3000);
                        }
                    }
                    if (failureReason) {
                        *failureReason = QStringLiteral("External rendering cancelled");
                    }
                    if (!tempSequenceDir.isEmpty()) {
                        QDir(tempSequenceDir).removeRecursively();
                    }
                    return false;
                }
            }
            consumeOutput();
            consumeExternalRendererJsonLines(index, &stdoutBuffer);
            consumeExternalRendererJsonLines(index, &stderrBuffer);

            if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
                if (failureReason) {
                    const QString stderrText = QString::fromUtf8(stderrBuffer).trimmed();
                    *failureReason = stderrText.isEmpty()
                        ? QStringLiteral("External renderer failed with exit code %1").arg(process.exitCode())
                        : stderrText;
                }
                if (!tempSequenceDir.isEmpty()) {
                    QDir(tempSequenceDir).removeRecursively();
                }
                return false;
            }

            QFile summaryFile(summaryPath);
            constexpr qint64 kMaxExternalRendererSummaryBytes = 16LL * 1024LL * 1024LL;
            if (summaryFile.size() > 0 &&
                summaryFile.size() <= kMaxExternalRendererSummaryBytes &&
                summaryFile.open(QIODevice::ReadOnly)) {
                QJsonParseError parseError;
                const QJsonDocument summaryDoc = QJsonDocument::fromJson(summaryFile.readAll(), &parseError);
                if (parseError.error == QJsonParseError::NoError && summaryDoc.isObject()) {
                    applyExternalRendererEvent(index, summaryDoc.object());
                }
            }

            
            if (!isImageSequence) {
                // All queue start paths resolve the destination before rendering.
                // Keep that path stable here; re-versioning after the external
                // render would make the recorded job path disagree with its output.
                const QString videoTarget = job.outputPath.trimmed();
                if (!encodeSequenceToVideo(job, tempSequenceDir, videoTarget, failureReason)) {
                    QDir(tempSequenceDir).removeRecursively();
                    return false;
                }
                QDir(tempSequenceDir).removeRecursively();
            }

            return true;
}

bool ArtifactRenderQueueServiceImpl::ensureGpuRendererInitialized( int width,  int height,  bool highPrecisionBeautyOutput,  QString* failureReason) {
            if (!gpuRenderer_) {
                gpuRenderer_ = std::make_unique<ArtifactIRenderer>();
            }
            if (gpuRenderer_->isInitialized() &&
                gpuRendererWidth_ == width &&
                gpuRendererHeight_ == height &&
                gpuRendererFloatOutput_ == highPrecisionBeautyOutput) {
                return true;
            }
            if (gpuRenderer_->isInitialized()) {
                gpuMattePipeline_.reset();
                gpuRenderer_->destroy();
            }
            gpuRenderer_->initializeHeadless(
                width, height,
                highPrecisionBeautyOutput
                    ? ArtifactIRenderer::HeadlessOutputPrecision::LinearFloat32
                    : ArtifactIRenderer::HeadlessOutputPrecision::Sdr8);
            if (!gpuRenderer_->isInitialized()) {
                if (failureReason) {
                    *failureReason = QStringLiteral("Failed to initialize GPU renderer");
                }
                gpuRenderer_->destroy();
                return false;
            }
            gpuRendererWidth_ = width;
            gpuRendererHeight_ = height;
            gpuRendererFloatOutput_ = highPrecisionBeautyOutput;
            return true;
}

bool ArtifactRenderQueueServiceImpl::shouldIncludeIntegratedGpuWorkers() const {
            // Canonical: ARTIFACT_XPU_INCLUDE_INTEGRATED. Legacy alias:
            // ARTIFACT_MULTI_GPU_INCLUDE_INTEGRATED. Only igpu=full may enter
            // final-frame workers; igpu=assist is a reservation for consumer
            // offload and must not be dispatched as a full renderer.
            if (xpuIgpuRole() != QLatin1String("full")) {
                return false;
            }
            const auto parsed = parseXpuBool(xpuIncludeIntegratedSetting());
            return !parsed.has_value() || *parsed;
}

QVariant ArtifactRenderQueueServiceImpl::xpuIncludeIntegratedSetting() {
            static const QVariant setting = xpuStartupOverride(
                "ARTIFACT_XPU_INCLUDE_INTEGRATED",
                "RenderQueue/XpuIncludeIntegrated",
                "ARTIFACT_MULTI_GPU_INCLUDE_INTEGRATED");
            return setting;
}

std::vector<int> ArtifactRenderQueueServiceImpl::resolveFrameParallelD3D12AdapterIds( const std::vector<XpuNodeDesc>& plan,  size_t requiredFrameBytes) const {
            std::vector<int> adapterIds;
            // Preserve the active renderer's adapter when the shared worker
            // budget can admit only a subset of the available devices.
            for (int selectionPass = 0; selectionPass < 2; ++selectionPass) {
                const bool selectedPass = selectionPass == 0;
                for (const auto& node : plan) {
                    if (node.selected != selectedPass ||
                        node.kind != XpuNodeDesc::Kind::GpuFull ||
                        node.backend.compare(
                            QStringLiteral("d3d12"), Qt::CaseInsensitive) != 0) {
                        continue;
                    }
                    // The selected adapter is already hosting the primary
                    // renderer. Additional adapters need enough known
                    // local/unified memory for one bounded frame.
                    if (requiredFrameBytes > 0 && !node.selected &&
                        node.memoryBudgetBytes > 0 &&
                        node.memoryBudgetBytes < requiredFrameBytes) {
                        qWarning() << "[RenderQueue] XPU adapter skipped by frame memory budget"
                                   << "adapterId=" << node.adapterId
                                   << "budgetBytes=" << node.memoryBudgetBytes
                                   << "requiredBytes=" << requiredFrameBytes;
                        continue;
                    }
                    adapterIds.push_back(node.adapterId);
                }
            }
            return adapterIds;
}

bool ArtifactRenderQueueServiceImpl::xpuPlanHasSelectedFullGpu( const std::vector<XpuNodeDesc>& plan) {
            return std::any_of(plan.begin(), plan.end(), [](const auto& node) {
                return node.selected &&
                    node.kind == XpuNodeDesc::Kind::GpuFull;
            });
}

bool ArtifactRenderQueueServiceImpl::ensureWorkerRendererInitialized( GpuFinalWorker& worker,  int width,  int height,  int adapterId,  bool highPrecisionBeautyOutput,  QString* failureReason) {
            // Diligent device creation is serialized; each completed worker
            // then owns its renderer and immediate context exclusively.
            static std::mutex deviceCreationMutex;
            std::lock_guard<std::mutex> creationLock(deviceCreationMutex);
            if (!worker.renderer) {
                worker.renderer = std::make_unique<ArtifactIRenderer>();
            }
            worker.renderer->initializeHeadlessWithAdapter(
                width, height, adapterId,
                highPrecisionBeautyOutput
                    ? ArtifactIRenderer::HeadlessOutputPrecision::LinearFloat32
                    : ArtifactIRenderer::HeadlessOutputPrecision::Sdr8);
            if (!worker.renderer->isInitialized()) {
                if (failureReason) {
                    *failureReason = QStringLiteral(
                        "Failed to initialize GPU worker renderer (adapterId=%1)")
                        .arg(adapterId);
                }
                return false;
            }

            worker.rendererWidth = width;
            worker.rendererHeight = height;
            worker.adapterId = adapterId;
            worker.backend = QStringLiteral("d3d12");
            worker.textureCache = std::make_unique<GPUTextureCacheManager>();
            worker.textureCache->setDevice(
                worker.renderer->device(), worker.renderer->immediateContext());
            // Match the preview cache policy: hidden resources retire gradually
            // instead of staying resident for the whole render job.
            worker.textureCache->setResourceExpirationFrames(600);
            worker.textureCache->setMaxExpiredEvictionsPerFrame(8);
            worker.matteResourcePool =
                std::make_unique<GpuMatteResourcePool>(worker.renderer.get());
            return true;
}

bool ArtifactRenderQueueServiceImpl::renderSingleFrameOnWorker( GpuFinalWorker& worker,  const FrameRenderSnapshot& snapTemplate,  int frameNumber,  FrameRenderOutput& output,  QString& failureReason) {
            if (!worker.renderer || !worker.renderer->isInitialized() ||
                !worker.composition) {
                failureReason = QStringLiteral(
                    "GPU worker not initialized (frame %1)").arg(frameNumber);
                return false;
            }

            FrameRenderSnapshot snap = snapTemplate;
            snap.frameNumber = frameNumber;
            snap.composition = worker.composition;
            snap.compositionIsIsolated = true;
            snap.gpuSurfaceCache = &worker.surfaceCache;
            snap.gpuTextureCacheManager = worker.textureCache.get();
            snap.gpuMatteResourcePool = worker.matteResourcePool.get();
            snap.gpuRevealPipeline = &worker.revealPipeline;
            snap.gpuMotionBlurPass = &worker.motionBlurPass;
            return renderSingleFrameNoLock(
                worker.renderer.get(), &worker.mattePipeline,
                worker.rendererWidth, worker.rendererHeight,
                snap, output, failureReason);
}

QString ArtifactRenderQueueServiceImpl::resolveDummyOutputPath(const ArtifactRenderJob& job,  int index) const {
            QString target = job.outputPath.trimmed();
            const QString safeName = job.compositionName.trimmed().isEmpty()
                ? QStringLiteral("Composition")
                : job.compositionName.trimmed();
            const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
            const QString fileName = QStringLiteral("%1_%2_%3.png").arg(safeName).arg(index + 1).arg(stamp);

            if (target.isEmpty()) {
                QString desktop = QStandardPaths::writableLocation(
                    QStandardPaths::DesktopLocation);
                if (desktop.trimmed().isEmpty()) desktop = QDir::homePath();
                return QDir(desktop).filePath(fileName);
            }

            QFileInfo info(target);
            if (info.isDir()) {
                return QDir(info.absoluteFilePath()).filePath(fileName);
            }

            QString dir = info.absolutePath();
            if (dir.isEmpty()) {
                dir = QStandardPaths::writableLocation(
                    QStandardPaths::DesktopLocation);
                if (dir.trimmed().isEmpty()) dir = QDir::homePath();
            }
            QString base = info.completeBaseName();
            if (base.isEmpty()) {
                base = QStringLiteral("render");
            }
            return QDir(dir).filePath(base + QStringLiteral(".png"));
}

} // namespace Artifact
