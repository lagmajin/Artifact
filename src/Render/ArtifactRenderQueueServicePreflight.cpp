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
import Utils.Id;
import Artifact.Project.Items;
import Artifact.Render.Queue.Encoder;
import Artifact.Layer.Abstract;
import Frame.Position;
import Audio.Effect.Spectrum;
import Artifact.Render.Queue.Job;
import Core.Diagnostics.ProjectDiagnostic;
import Artifact.Project.Manager;
import Audio.Segment;
import Artifact.Render.ROI;
import Artifact.Composition.Abstract;
import Composition.TemplateLock;
import Memory.SharedPtr;
import Artifact.Render.Queue.Service.Impl;

namespace Artifact {

namespace {

        FootageItem* findProjectRenderInput(const ArtifactCore::Id& projectItemId) {
            if (projectItemId.isNil()) return {};
            auto project = ArtifactProjectManager::getInstance().getCurrentProjectSharedPtr();
            if (!project) return {};
            FootageItem* matched = nullptr;
            std::function<void(ProjectItem*)> find = [&](ProjectItem* item) {
                if (!item || matched) return;
                if (item->id == projectItemId && item->type() == eProjectItemType::Footage) {
                    auto* footage = static_cast<FootageItem*>(item);
                    if (footage->assetUsage == ProjectAssetUsage::RenderInput) matched = footage;
                    return;
                }
                for (auto* child : item->children) find(child);
            };
            for (auto* root : project->projectItems()) find(root);
            return matched;
        }


        bool measureCompositionAudioForPreflight(
            const ArtifactCompositionPtr& composition,
            int startFrame,
            int endFrame,
            int sampleRate,
            ArtifactCore::AudioSpectrum& analyzer,
            QString* errorMessage)
        {
            if (!composition || !composition->hasAudio()) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition has no audio");
                return false;
            }
            const double fps = composition->frameRate().framerate() > 0.0
                ? composition->frameRate().framerate() : 30.0;
            const qint64 frameCount = std::max<qint64>(1, static_cast<qint64>(endFrame) - startFrame);
            qint64 tailSamples = 0;
            if (const auto mixer = composition->getAudioMixer()) {
                tailSamples = std::max<qint64>(0, mixer->graphTailSamples());
            }
            const qint64 baseSamples = static_cast<qint64>(std::ceil(
                (static_cast<double>(frameCount) / fps) * std::max(1, sampleRate)));
            const qint64 requestedSamples = baseSamples + tailSamples;
            if (requestedSamples <= 0 || requestedSamples > std::numeric_limits<int>::max()) {
                if (errorMessage) *errorMessage = QStringLiteral("Audio measurement range is too large");
                return false;
            }

            ArtifactCore::AudioSegment segment;
            if (!composition->getAudio(
                    segment,
                    ArtifactCore::FramePosition(startFrame),
                    static_cast<int>(requestedSamples),
                    std::max(1, sampleRate))) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio extraction failed");
                return false;
            }
            if (segment.channelCount() == 0 || segment.frameCount() <= 0) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio segment is empty");
                return false;
            }
            analyzer.resetLoudnessMeasurement();
            analyzer.process(segment);
            return std::isfinite(analyzer.getIntegratedLufs()) ||
                   std::isfinite(analyzer.getTruePeakDb());
        }

        ArtifactCore::ProjectDiagnostic makePreflightDiagnostic(
            ArtifactCore::DiagnosticSeverity severity,
            ArtifactCore::DiagnosticCategory category,
            const QString& message,
            const QString& description = QString(),
            const QString& fixAction = QString(),
            const QString& compId = QString(),
            const QString& layerId = QString())
        {
            ArtifactCore::ProjectDiagnostic diag(severity, category, message);
            if (!description.isEmpty()) {
                diag.setDescription(description);
            }
            if (!fixAction.isEmpty()) {
                diag.setFixAction(fixAction);
            }
            if (!compId.isEmpty()) {
                diag.setSourceCompId(compId);
            }
            if (!layerId.isEmpty()) {
                diag.setSourceLayerId(layerId);
            }
            return diag;
        }

        struct AlphaEdgeStats {
            qint64 sampledPixels = 0;
            qint64 edgePixels = 0;
            qint64 brighterThanAlpha = 0;
            qint64 darkerThanAlpha = 0;
            qint64 hiddenColorPixels = 0;
        };

        AlphaEdgeStats inspectAlphaEdges(const QImage& image, int sampleStep)
        {
            AlphaEdgeStats stats;
            if (image.isNull() || image.format() != QImage::Format_RGBA8888 ||
                sampleStep < 1) {
                return stats;
            }
            const int step = std::max(1, sampleStep);
            for (int y = 0; y < image.height(); y += step) {
                const uchar* row = image.constScanLine(y);
                if (!row) continue;
                for (int x = 0; x < image.width(); x += step) {
                    const uchar* pixel = row + static_cast<qsizetype>(x) * 4;
                    const int r = pixel[0];
                    const int g = pixel[1];
                    const int b = pixel[2];
                    const int a = pixel[3];
                    const int maxChannel = std::max({r, g, b});
                    ++stats.sampledPixels;
                    if (a == 0) {
                        if (maxChannel > 16) ++stats.hiddenColorPixels;
                    } else if (a < 255) {
                        ++stats.edgePixels;
                        if (maxChannel > a + 8) ++stats.brighterThanAlpha;
                        if (maxChannel + 8 < a) ++stats.darkerThanAlpha;
                    }
                }
            }
            return stats;
        }


        QStringList buildPreflightDetails(const ArtifactCore::DiagnosticResult& result)
        {
            QStringList details;
            for (const auto& diagnostic : result.getDiagnostics()) {
                const QString severity = diagnostic.isError()
                    ? QStringLiteral("ERROR")
                    : diagnostic.isWarning()
                        ? QStringLiteral("WARNING")
                        : QStringLiteral("INFO");
                details << QStringLiteral("%1: %2").arg(severity, diagnostic.getMessage());
                if (!diagnostic.getDescription().isEmpty()) {
                    details << QStringLiteral("  %1").arg(diagnostic.getDescription());
                }
                if (!diagnostic.getFixAction().isEmpty()) {
                    details << QStringLiteral("  Fix: %1").arg(diagnostic.getFixAction());
                }
            }
            return details;
        }

        void appendMissingAssetDiagnostics(const ArtifactCompositionPtr& composition,
                                           const QString& compId,
                                           ArtifactCore::DiagnosticResult& result)
        {
            if (!composition) {
                return;
            }

            const auto layers = composition->allLayer();
            for (const auto& layer : layers) {
                if (!layer) {
                    continue;
                }

                const auto json = layer->toJson();
                QString sourcePath;
                if (json.contains(QStringLiteral("video.sourcePath"))) {
                    sourcePath = json.value(QStringLiteral("video.sourcePath")).toString();
                } else if (json.contains(QStringLiteral("image.sourcePath"))) {
                    sourcePath = json.value(QStringLiteral("image.sourcePath")).toString();
                } else if (json.contains(QStringLiteral("svg.sourcePath"))) {
                    sourcePath = json.value(QStringLiteral("svg.sourcePath")).toString();
                } else if (json.contains(QStringLiteral("model.sourcePath"))) {
                    sourcePath = json.value(QStringLiteral("model.sourcePath")).toString();
                } else if (json.contains(QStringLiteral("sourcePath"))) {
                    sourcePath = json.value(QStringLiteral("sourcePath")).toString();
                }

                const QJsonValue sequenceValue =
                    json.value(QStringLiteral("image.sequencePaths"));
                bool sourcePathIsSequenceFrame = false;
                if (sequenceValue.isArray()) {
                    QSet<QString> checkedPaths;
                    if (!sourcePath.trimmed().isEmpty()) {
                        QString sourceIdentity = QDir::cleanPath(
                            QFileInfo(sourcePath).absoluteFilePath());
#ifdef Q_OS_WIN
                        sourceIdentity = sourceIdentity.toCaseFolded();
#endif
                        for (const QJsonValue& frameValue : sequenceValue.toArray()) {
                            if (!frameValue.isString()) {
                                continue;
                            }
                            QString frameIdentity = QDir::cleanPath(
                                QFileInfo(frameValue.toString().trimmed()).absoluteFilePath());
#ifdef Q_OS_WIN
                            frameIdentity = frameIdentity.toCaseFolded();
#endif
                            if (frameIdentity == sourceIdentity) {
                                sourcePathIsSequenceFrame = true;
                                break;
                            }
                        }
                    }
                    for (const QJsonValue& frameValue : sequenceValue.toArray()) {
                        if (!frameValue.isString()) {
                            continue;
                        }
                        const QString framePath = frameValue.toString().trimmed();
                        if (framePath.isEmpty()) {
                            continue;
                        }
                        QString frameIdentity = QDir::cleanPath(
                            QFileInfo(framePath).absoluteFilePath());
#ifdef Q_OS_WIN
                        frameIdentity = frameIdentity.toCaseFolded();
#endif
                        if (checkedPaths.contains(frameIdentity)) {
                            continue;
                        }
                        checkedPaths.insert(frameIdentity);
                        const QFileInfo frameInfo(framePath);
                        if (frameInfo.exists() && frameInfo.isFile()) {
                            continue;
                        }
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::File,
                            QStringLiteral("Missing image sequence frame"),
                            QStringLiteral("Layer '%1' references a missing sequence frame: %2")
                                .arg(layer->layerName(), framePath),
                            QStringLiteral("Restore the frame file or relink the sequence"),
                            compId,
                            layer->id().toString()));
                    }
                }
                const QFileInfo sourceInfo(sourcePath);
                if (!sourcePath.isEmpty() && !sourcePathIsSequenceFrame &&
                    (!sourceInfo.exists() || !sourceInfo.isFile())) {
                    auto diag = ArtifactCore::ProjectDiagnostic::createMissingFile(
                        sourcePath,
                        layer->id().toString());
                    diag.setSourceCompId(compId);
                    result.addDiagnostic(diag);
                }
            }
        }

        void appendMatteReferenceDiagnostics(const ArtifactCompositionPtr& composition,
                                             const QString& compId,
                                             ArtifactCore::DiagnosticResult& result)
        {
            if (!composition) {
                return;
            }

            const auto layers = composition->allLayer();
            QHash<QString, ArtifactAbstractLayerPtr> layerMap;
            for (const auto& layer : layers) {
                if (layer) {
                    layerMap.insert(layer->id().toString(), layer);
                }
            }

            QSet<QString> reportedCycleKeys;
            for (const auto& layer : layers) {
                if (!layer) {
                    continue;
                }

                const QString layerId = layer->id().toString();
                const QString layerName = layer->layerName();
                for (const auto& ref : layer->matteReferences()) {
                    if (!ref.enabled || ref.sourceLayerId.isNil()) {
                        continue;
                    }

                    const QString sourceId = ref.sourceLayerId.toString();
                    if (!layerMap.contains(sourceId) &&
                        !findProjectRenderInput(ref.sourceLayerId) &&
                        (ref.sourceAssetPath.isEmpty() ||
                         !QFileInfo::exists(ref.sourceAssetPath))) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Matte source is missing for layer '%1'")
                                .arg(layerName),
                            QStringLiteral("Layer '%1' references source layer '%2', which is not present in the composition.")
                                .arg(layerName, sourceId),
                            QStringLiteral("Select a different layer as the matte source"),
                            compId, layerId));
                        continue;
                    }

                    if (sourceId == layerId) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Layer '%1' references itself as matte source")
                                .arg(layerName),
                            QStringLiteral("A layer cannot use its own rendered surface as a track matte source."),
                            QStringLiteral("Select a different layer as the matte source"),
                            compId, layerId));
                    } else if (const auto sourceLayer = layerMap.value(sourceId);
                               sourceLayer && !sourceLayer->isVisible()) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Warning,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Matte source '%1' is hidden")
                                .arg(sourceLayer->layerName()),
                            QStringLiteral("Layer '%1' uses a hidden layer as its track matte source; the matte will still be evaluated.")
                                .arg(layerName),
                            QStringLiteral("Show the matte source layer if this is unintended"),
                            compId, sourceId));
                    }
                }

                int enabledMatteCount = 0;
                for (const auto& ref : layer->matteReferences()) {
                    if (ref.enabled && !ref.sourceLayerId.isNil()) {
                        ++enabledMatteCount;
                    }
                }
                if (enabledMatteCount > 3) {
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Warning,
                        ArtifactCore::DiagnosticCategory::Matte,
                        QStringLiteral("Layer '%1' has %2 track mattes; GPU render applies at most 3")
                            .arg(layerName).arg(enabledMatteCount),
                        QStringLiteral("Layer '%1' references %2 enabled matte sources. The GPU track-matte pass supports up to 3; additional mattes are ignored on GPU renders.")
                            .arg(layerName).arg(enabledMatteCount),
                        QStringLiteral("Reduce to 3 or fewer enabled mattes, or render on the CPU path"),
                        compId, layerId));
                }

                const auto hasCycleFrom = [&layerMap](
                        const QString& currentId, QSet<QString>& path,
                        QStringList& chain, QString& cycleKey,
                        const auto& self) -> bool {
                    if (path.contains(currentId)) {
                        const int cycleStart = chain.indexOf(currentId);
                        if (cycleStart >= 0) {
                            QStringList cycleIds;
                            for (int i = cycleStart; i < chain.size(); ++i) {
                                cycleIds.push_back(chain.at(i));
                            }
                            std::sort(cycleIds.begin(), cycleIds.end());
                            cycleKey = cycleIds.join(QStringLiteral("|"));
                        }
                        return true;
                    }
                    const auto currentLayer = layerMap.value(currentId);
                    if (!currentLayer) {
                        return false;
                    }

                    path.insert(currentId);
                    chain.push_back(currentId);
                    for (const auto& ref : currentLayer->matteReferences()) {
                        if (!ref.enabled || ref.sourceLayerId.isNil() ||
                            !layerMap.contains(ref.sourceLayerId.toString())) {
                            continue;
                        }
                        if (ref.sourceLayerId.toString() == currentId) {
                            continue;
                        }
                        if (self(ref.sourceLayerId.toString(), path, chain,
                                 cycleKey, self)) {
                            chain.removeLast();
                            path.remove(currentId);
                            return true;
                        }
                    }
                    chain.removeLast();
                    path.remove(currentId);
                    return false;
                };

                QSet<QString> path;
                QStringList chain;
                QString cycleKey;
                if (hasCycleFrom(layerId, path, chain, cycleKey, hasCycleFrom) &&
                    !reportedCycleKeys.contains(cycleKey)) {
                    reportedCycleKeys.insert(cycleKey);
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Error,
                        ArtifactCore::DiagnosticCategory::CircularDep,
                        QStringLiteral("Matte reference cycle detected"),
                        QStringLiteral("Layer '%1' participates in a circular track matte chain.")
                            .arg(layerName),
                        QStringLiteral("Break the matte chain by selecting a different source"),
                        compId, layerId));
                }
            }
        }

        void appendCompositionMismatchWarnings(const ArtifactRenderJob& job,
                                               const ArtifactCompositionPtr& composition,
                                               const QString& compId,
                                               ArtifactCore::DiagnosticResult& result)
        {
            if (!composition) {
                return;
            }

            const QSize compSize = composition->effectiveCompositionSize();
            const int compWidth = std::max(1, compSize.width());
            const int compHeight = std::max(1, compSize.height());
            if (compWidth > 0 && compHeight > 0 &&
                (job.resolutionWidth != compWidth || job.resolutionHeight != compHeight)) {
                const QString variantId = composition->activeResponsiveLayoutVariantId().trimmed();
                auto diag = makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Render size differs from composition size"),
                    QStringLiteral("Job output is %1x%2 while the composition is %3x%4.")
                        .arg(job.resolutionWidth)
                        .arg(job.resolutionHeight)
                        .arg(compWidth)
                        .arg(compHeight),
                    variantId.isEmpty()
                        ? QStringLiteral("Confirm whether the mismatch is intentional")
                        : QStringLiteral("Active layout variant is %1. Confirm whether the mismatch is intentional.")
                              .arg(variantId),
                    compId);
                result.addDiagnostic(diag);
            }

            const double compFps = composition->frameRate().framerate();
            if (compFps > 0.0 && job.frameRate > 0.0 &&
                std::abs(job.frameRate - compFps) > 0.01) {
                auto diag = makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Render frame rate differs from composition frame rate"),
                    QStringLiteral("Job frame rate is %1 fps while the composition is %2 fps.")
                        .arg(job.frameRate, 0, 'f', 3)
                        .arg(compFps, 0, 'f', 3),
                    QStringLiteral("Confirm whether the mismatch is intentional"),
                    compId);
                result.addDiagnostic(diag);
            }
        }

        void appendTemplateLockDiagnostics(const ArtifactCompositionPtr& composition,
                                            const QString& compId,
                                            ArtifactCore::DiagnosticResult& result)
        {
            if (!composition) {
                return;
            }

            const auto compJson = composition->toJson();
            const auto templateLockObj = compJson.object().value(QStringLiteral("templateLock")).toObject();
            if (templateLockObj.isEmpty()) {
                return;
            }

            const auto schema = ArtifactCore::TemplateLockSchema::fromJson(templateLockObj);
            if (!schema.isEnabled) {
                return;
            }

            for (const auto& region : schema.protectedRegions) {
                if (region.editability == ArtifactCore::Editability::Locked) {
                    auto diag = makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Warning,
                        ArtifactCore::DiagnosticCategory::Configuration,
                        QStringLiteral("Template locked region will be exported"),
                        QStringLiteral("Protected region '%1' (%2) is locked and will be included as-is in the export.")
                            .arg(region.displayName, region.description),
                        QStringLiteral("Verify the protected region does not contain sensitive or incorrect content"),
                        compId);
                    result.addDiagnostic(diag);
                }
            }

            if (!schema.editableFields.isEmpty()) {
                int editableCount = 0;
                for (const auto& field : schema.editableFields) {
                    if (!field.fieldId.isEmpty()) {
                        ++editableCount;
                    }
                }
                if (editableCount > 0) {
                    auto diag = makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Info,
                        ArtifactCore::DiagnosticCategory::Configuration,
                        QStringLiteral("Template has editable fields"),
                        QStringLiteral("The template has %1 editable field(s) that can be customized per export.")
                            .arg(editableCount),
                        QStringLiteral("Use template variations to customize output"),
                        compId);
                    result.addDiagnostic(diag);
                }
            }
        }

        void appendUnsupportedAovWarnings(const ArtifactRenderJob& job,
                                           const QString& compId,
                                           ArtifactCore::DiagnosticResult& result)
        {
            if (!job.multiChannelExportEnabled) {
                return;
            }

            if (Artifact::deriveContainerFromJob(job) != QStringLiteral("exr")) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Multi-channel output requires EXR"),
                    QStringLiteral("Named AOV channels are only serialized by the EXR image-sequence path."),
                    QStringLiteral("Choose EXR Sequence for this render job"),
                    compId));
            }
            const QString requestedBackend = job.renderBackend.trimmed().toLower();
            if (requestedBackend == QStringLiteral("cpu") ||
                requestedBackend.startsWith(QStringLiteral("external"))) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Multi-channel output requires GPU rendering"),
                    QStringLiteral("The CPU composition path does not produce named AOV attachments."),
                    QStringLiteral("Choose Auto or GPU as the render backend"),
                    compId));
            }
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Info,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("AOV export uses the scene render boundary"),
                QStringLiteral("Beauty and named AOVs are captured before composition final-image effects. This keeps Depth, Normal, Velocity, Position, UV, and ID channels spatially aligned."),
                QStringLiteral("Bake final-image effects into layers when they must affect the exported Beauty channel"),
                compId));

            if (job.deepExportEnabled) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Info,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Deep EXR uses one sample per pixel"),
                    QStringLiteral("This Deep EXR is constructed from Beauty plus the resolved Depth AOV. "
                                   "It preserves one visible depth sample per pixel, not native multi-hit visibility."),
                    QStringLiteral("Use it for depth-aware interchange; native multi-sample Deep requires renderer support"),
                    compId));
            }

            const QStringList channels =
                sanitizeMultiChannelExportChannelKeys(job.multiChannelExportChannels);
            const bool requestsVelocity =
                channels.contains(QStringLiteral("Velocity.X"), Qt::CaseInsensitive) ||
                channels.contains(QStringLiteral("Velocity.Y"), Qt::CaseInsensitive);
            if (requestsVelocity) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Velocity AOV covers 3D and transform-based 2D motion"),
                    QStringLiteral("This job requests Velocity.X/Y. 3D object and active camera motion are exported from the GPU velocity pass, and 2D layer vectors are generated on the export path from each layer's frame-to-frame transform delta in matching NDC units. The 2D vectors cover layer transforms only; effect and mesh-vertex deformation are not included."),
                    QStringLiteral("Velocity covers 3D/camera motion and transform-based 2D layer motion; effect-driven 2D deformation is not exported"),
                    compId));
            }

            const bool requestsObjectId =
                channels.contains(QStringLiteral("ObjectId"), Qt::CaseInsensitive);
            const bool requestsMaterialId =
                channels.contains(QStringLiteral("MaterialId"), Qt::CaseInsensitive);
            if (requestsObjectId || requestsMaterialId) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Info,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Cryptomatte export uses ranked coverage"),
                    QStringLiteral("ObjectId/MaterialId exports add CryptoObject/CryptoMaterial channels with ranked coverage: 2D layer coverage is measured from solo-layer alpha, GPU 3D IDs are merged as a single beauty-alpha rank, and the EXR carries a MurmurHash3 manifest, uint32_to_float32 conversion, and cryptomatte/* metadata. Deeper translucent 3D coverage beyond the front rank and full 2D/3D mixed-pixel reconciliation are not included."),
                    QStringLiteral("Use the EXR as ranked Cryptomatte for 2D and front-most 3D coverage; multi-layer translucent 3D selection remains a deep-AOV limitation"),
                    compId));
            }
        }

} // namespace

    ArtifactCore::DiagnosticResult ArtifactRenderQueueService::preflightRenderQueueAt(int index) const
    {
        ArtifactCore::DiagnosticResult result;
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render queue job index is out of range"),
                QStringLiteral("The requested job index %1 is outside the current queue size of %2.")
                    .arg(index)
                    .arg(count),
                QStringLiteral("Select a valid render queue job")));
            return result;
        }

        const auto job = impl_->queueManager.getJob(index);
        const QString compId = job.compositionId.toString();
        const QString jobName = job.jobName.trimmed().isEmpty() ? job.compositionName.trimmed() : job.jobName.trimmed();

        const QString outputPath = job.outputPath.trimmed();
        if (outputPath.isEmpty()) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render output path is empty"),
                QStringLiteral("Job '%1' does not have an output path.").arg(jobName),
                QStringLiteral("Set an output file path"),
                compId));
        } else {
            const QFileInfo outputInfo(outputPath);
            if (!outputInfo.dir().exists()) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::File,
                    QStringLiteral("Render output directory does not exist"),
                    QStringLiteral("The output directory '%1' is missing.").arg(outputInfo.absolutePath()),
                    QStringLiteral("Choose an existing output directory"),
                    compId));
            } else if (!QFileInfo(outputInfo.absolutePath()).isWritable()) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::File,
                    QStringLiteral("Render output directory is not writable"),
                    QStringLiteral("The output directory '%1' is not writable.")
                        .arg(outputInfo.absolutePath()),
                    QStringLiteral("Choose a writable output directory"),
                    compId));
            }
            if (outputInfo.exists() && outputInfo.isFile()) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::File,
                    QStringLiteral("Render output already exists"),
                    QStringLiteral("Rendering may overwrite the existing file '%1'.")
                        .arg(outputInfo.absoluteFilePath()),
                    QStringLiteral("Choose another path or enable versioning"),
                    compId));
            }
        }

        const QString outputFormat = Artifact::deriveContainerFromJob(job);
        const bool externalRendererConfigured = !qEnvironmentVariable(
            "ARTIFACT_RENDERER_EXECUTABLE").trimmed().isEmpty();
        const bool supportedFormat = isImageSequenceContainer(outputFormat)
            || isVideoContainer(outputFormat)
            || isAudioContainer(outputFormat)
            || outputFormat == QStringLiteral("svg");
        if (!supportedFormat && !externalRendererConfigured) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Unsupported render output format"),
                QStringLiteral("Job '%1' resolves to unsupported output format '%2'.")
                    .arg(jobName, outputFormat),
                QStringLiteral("Choose a supported image sequence or video format"),
                compId));
        }
        if (job.deepExportEnabled && outputFormat != QStringLiteral("exr")) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Deep export requires EXR"),
                QStringLiteral("Job '%1' requests Deep EXR but resolves to '%2'.")
                    .arg(jobName, outputFormat),
                QStringLiteral("Choose an EXR image-sequence output"),
                compId));
        }

        const QString normalizedCodec = normalizeCodecName(job.codec);
        const bool supportedCodec = normalizedCodec == QStringLiteral("h264")
            || normalizedCodec == QStringLiteral("h265")
            || normalizedCodec == QStringLiteral("prores")
            || normalizedCodec == QStringLiteral("mjpeg")
            || normalizedCodec == QStringLiteral("png")
            || normalizedCodec == QStringLiteral("gif")
            || normalizedCodec == QStringLiteral("apng")
            || normalizedCodec == QStringLiteral("webp")
            || normalizedCodec == QStringLiteral("vp9");
        const bool supportedAudioCodec = normalizedCodec == QStringLiteral("pcm_s16le") ||
            normalizedCodec == QStringLiteral("pcm_s24le") ||
            normalizedCodec == QStringLiteral("aac") ||
            normalizedCodec == QStringLiteral("mp3") ||
            normalizedCodec == QStringLiteral("flac") ||
            normalizedCodec == QStringLiteral("vorbis") ||
            normalizedCodec == QStringLiteral("opus");
        // 画像連番はコーデック名をコンテナ名から自動設定するため、
        // コーデック一覧での検証は動画・音声ジョブに限定する。
        const bool imageSequenceOutput =
            isImageSequenceContainer(outputFormat) ||
            outputFormat == QStringLiteral("svg");
        const bool codecAllowed = imageSequenceOutput || supportedCodec ||
            supportedAudioCodec;
        if (!codecAllowed && !externalRendererConfigured) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Unsupported render codec"),
                QStringLiteral("Job '%1' specifies unsupported codec '%2'.")
                    .arg(jobName, job.codec),
                QStringLiteral("Choose a supported codec"),
                compId));
        }
        // Alpha contract preflight: an explicit alpha request must survive the
        // chosen container/codec pair, otherwise the encoder silently drops it.
        const auto effectiveAlphaState = Artifact::effectiveAlphaStateForJob(job);
        const QString alphaStateLabel = Artifact::alphaStateName(effectiveAlphaState);
        if (job.alphaState != ArtifactRenderJob::AlphaState::Auto &&
            effectiveAlphaState == ArtifactRenderJob::AlphaState::AlphaOnly) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Alpha-only export is not supported"),
                QStringLiteral("Job '%1' requests alpha-only output, but the current encoder pipeline can only write RGB or RGB+Alpha.")
                    .arg(jobName),
                QStringLiteral("Choose opaque, straight or premultiplied alpha"),
                compId));
        }
        const bool alphaVideoJob =
            isVideoContainer(outputFormat) &&
            job.alphaState != ArtifactRenderJob::AlphaState::Auto &&
            Artifact::alphaStateCarriesAlpha(effectiveAlphaState);
        if (alphaVideoJob) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Info,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Alpha-capable encoder selected"),
                QStringLiteral("Job '%1' requests '%2' alpha; hardware/GPU backends are replaced by the software pipe encoder because they cannot carry alpha. The 'native' backend now applies the alpha pixel format directly.")
                    .arg(jobName, alphaStateLabel),
                QStringLiteral("Choose 'pipe' or 'native' as the encoder backend to make this explicit"),
                compId));
        }
        if (Artifact::alphaStateCarriesAlpha(effectiveAlphaState) &&
            isVideoContainer(outputFormat) &&
            !Artifact::outputFormatCarriesAlpha(job)) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Warning,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Alpha channel will be dropped"),
                QStringLiteral("Job '%1' requests '%2' alpha, but codec '%3' in a '%4' container cannot carry it.")
                    .arg(jobName, alphaStateLabel, normalizedCodec, outputFormat),
                QStringLiteral("Use WebM/VP9, MOV/ProRes 4444, WebP or a PNG sequence to keep transparency"),
                compId));
        }
        if (effectiveAlphaState == ArtifactRenderJob::AlphaState::Premultiplied) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Warning,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Premultiplied alpha needs an explicit boundary conversion"),
                QStringLiteral("Job '%1' requests premultiplied alpha; most video encoders expect straight alpha and may show bright edges.")
                    .arg(jobName),
                QStringLiteral("Use straight alpha for video output, or keep premultiplied material as an EXR sequence"),
                compId));
        }

        if (isAudioContainer(outputFormat) &&
            audioCodecForContainer(outputFormat).isEmpty() &&
            normalizedCodec != QStringLiteral("pcm_s16le") &&
            normalizedCodec != QStringLiteral("pcm_s24le") &&
            !externalRendererConfigured) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("WAV output requires a PCM audio codec"),
                QStringLiteral("Audio-only WAV jobs cannot use video codec '%1'.")
                    .arg(job.codec),
                QStringLiteral("Choose PCM 16-bit or PCM 24-bit"),
                compId));
        }

        // Warn when a depth that the chosen container cannot store was requested,
        // so the user is not surprised by an 8-bit file after asking for 32-bit.
        if (job.bitDepth != 8) {
            const QString ext = QFileInfo(outputSequenceExtension(job)).suffix().toLower();
            const bool dpxDepth = ext == QStringLiteral("dpx") &&
                (job.bitDepth == 10 || job.bitDepth == 12 ||
                 job.bitDepth == 16 || job.bitDepth == 32);
            const bool floatOrHalfDepth =
                (job.bitDepth == 16 || job.bitDepth == 32) &&
                (ext == QStringLiteral("exr") || ext == QStringLiteral("tiff") ||
                 ext == QStringLiteral("tif"));
            const bool supportsDepth = dpxDepth || floatOrHalfDepth;
            if (!supportsDepth) {
                const QString depthAction =
                    job.bitDepth == 10 || job.bitDepth == 12
                        ? QStringLiteral("Use DPX for 10/12-bit output")
                        : QStringLiteral("Use DPX, EXR, or TIFF for high bit-depth output");
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Output format ignores the requested bit depth"),
                    QStringLiteral("The '%1' format cannot store %2-bit samples; the file will be written at 8-bit.")
                        .arg(ext.isEmpty() ? QStringLiteral("selected") : ext)
                        .arg(job.bitDepth),
                    depthAction,
                    compId));
            } else if (!job.multiChannelExportEnabled && !job.deepExportEnabled) {
                // The container can store the depth, but the single-channel render
                // path reads back an RGBA8 target (RenderConfig::MainRTVFormat), so
                // the samples are already 8-bit before the writer sees them. Say so
                // instead of promising precision the pipeline does not produce.
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Render target is 8-bit"),
                    QStringLiteral("This job requests %1-bit output, but the single-channel render target is RGBA8: the file carries 8-bit precision even though it is written in a %1-bit container.").arg(job.bitDepth),
                    QStringLiteral("Enable multi-channel AOV or Deep EXR export for higher-precision samples"),
                    compId));
            }
        }

        if (isVideoContainer(outputFormat) && !externalRendererConfigured &&
            normalizeCodecName(job.codec) == QStringLiteral("h265") &&
            job.codecProfile.trimmed().compare(
                QStringLiteral("main10"), Qt::CaseInsensitive) == 0) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Info,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("HEVC Main10 precision depends on the render path"),
                QStringLiteral("The GPU/native path can pass linear float frames to the 10-bit encoder. Software rendering and the explicit FFmpeg pipe backend still provide 8-bit SDR frames; Main10 does not by itself produce HDR."),
                QStringLiteral("Use the GPU render path with the native encoder to preserve float precision through Main10 encoding."),
                compId));
        }

        if (job.resolutionWidth <= 0 || job.resolutionHeight <= 0) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render resolution is invalid"),
                QStringLiteral("The job resolution is %1x%2.").arg(job.resolutionWidth).arg(job.resolutionHeight),
                QStringLiteral("Set a valid render resolution"),
                compId));
        }

        if (job.frameRate <= 0.0) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render frame rate is invalid"),
                QStringLiteral("The job frame rate must be greater than 0."),
                QStringLiteral("Set a valid frame rate"),
                compId));
        }

        // SingleFrame derives its [start,end) from the composition at render
        // time (processFramesForJob), so the queued range is legitimately empty.
        // Only explicit range modes must supply a non-empty stored range.
        if (job.frameRangeMode != ArtifactRenderJob::FrameRangeMode::SingleFrame &&
            job.startFrame >= job.endFrame) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render frame range is empty"),
                QStringLiteral("Start frame %1 must be smaller than end frame %2.")
                    .arg(job.startFrame)
                    .arg(job.endFrame),
                QStringLiteral("Adjust the frame range"),
                compId));
        }

        if (job.outputFormat.trimmed().isEmpty()) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Warning,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Render output format is not set"),
                QStringLiteral("The job relies on the file extension or default container."),
                QStringLiteral("Choose an explicit output format"),
                compId));
        }

        ArtifactCompositionPtr composition;
        if (!composition) {
            const auto found = ArtifactProjectManager::getInstance().findComposition(job.compositionId);
            composition = found.ptr.lock();
        }

        if (!composition) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Reference,
                QStringLiteral("Render composition could not be found"),
                QStringLiteral("The queue job references composition '%1', but it is no longer available.")
                    .arg(job.compositionName),
                QStringLiteral("Relink the job to an existing composition"),
                compId));
            return result;
        }

        const QSize compositionSize = composition->effectiveCompositionSize();
        if (job.regionMode != ArtifactRenderJob::RegionMode::Full) {
            if (job.cropW <= 0 || job.cropH <= 0) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Render crop region is empty"),
                    QStringLiteral("ROI/custom crop must have a positive width and height."),
                    QStringLiteral("Set a valid crop rectangle"), compId));
            } else {
                const QRect compositionRect(QPoint(0, 0), compositionSize);
                const QRect cropRect(job.cropX, job.cropY, job.cropW, job.cropH);
                const QRect clippedCrop = cropRect.intersected(compositionRect);
                if (clippedCrop.isEmpty()) {
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Error,
                        ArtifactCore::DiagnosticCategory::Configuration,
                        QStringLiteral("Render crop does not intersect composition"),
                        QStringLiteral("Crop %1,%2 %3x%4 lies completely outside composition bounds %5x%6.")
                            .arg(job.cropX).arg(job.cropY).arg(job.cropW).arg(job.cropH)
                            .arg(compositionSize.width()).arg(compositionSize.height()),
                        QStringLiteral("Move the crop rectangle inside the composition"),
                        compId));
                } else if (!compositionRect.contains(cropRect)) {
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Warning,
                        ArtifactCore::DiagnosticCategory::Configuration,
                        QStringLiteral("Render crop extends outside composition"),
                        QStringLiteral("Crop %1,%2 %3x%4 is clipped to composition bounds %5x%6.")
                            .arg(job.cropX).arg(job.cropY).arg(job.cropW).arg(job.cropH)
                            .arg(compositionSize.width()).arg(compositionSize.height()),
                        QStringLiteral("Adjust the crop rectangle to the composition bounds"),
                        compId));
                }
            }
        }

        if (job.frameRangeMode == ArtifactRenderJob::FrameRangeMode::SelectedFrames) {
            int validRangeCount = 0;
            for (const auto& range : job.selectedFrameRanges) {
                if (range.first >= 0 && range.second > range.first) {
                    ++validRangeCount;
                }
            }
            if (validRangeCount == 0) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Selected frame ranges are empty"),
                    QStringLiteral("SelectedFrames mode requires at least one valid [start,end) range."),
                    QStringLiteral("Add a valid selected frame range or choose another range mode"),
                    compId));
            }
        }

        if (job.layerFilterMode == ArtifactRenderJob::LayerFilterMode::Selected &&
            job.layerWhitelist.isEmpty()) {
            result.addDiagnostic(makePreflightDiagnostic(
                ArtifactCore::DiagnosticSeverity::Error,
                ArtifactCore::DiagnosticCategory::Configuration,
                QStringLiteral("Selected layer filter is empty"),
                QStringLiteral("Selected mode requires at least one layer ID."),
                QStringLiteral("Select at least one layer or choose All/Custom"),
                compId));
        }

        if (job.splitPasses) {
            int enabledPassCount = 0;
            QStringList seenPassNames;
            for (const auto& pass : job.renderPasses) {
                if (pass.enabled && !pass.name.trimmed().isEmpty()) {
                    ++enabledPassCount;
                    const QString trimmedName = pass.name.trimmed();
                    if (seenPassNames.contains(trimmedName, Qt::CaseInsensitive)) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::Configuration,
                            QStringLiteral("Duplicate render pass name"),
                            QStringLiteral("Pass '%1' appears more than once; output paths would collide.")
                                .arg(trimmedName),
                            QStringLiteral("Give every enabled pass a unique name"),
                            compId));
                    }
                    seenPassNames.append(trimmedName);
                    if (pass.layerFilter == ArtifactRenderJob::LayerFilterMode::Selected &&
                        pass.layerIds.isEmpty()) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::Configuration,
                            QStringLiteral("Selected render pass has no layers"),
                            QStringLiteral("Pass '%1' uses Selected filtering but has no layer IDs.")
                                .arg(pass.name),
                            QStringLiteral("Add layer IDs to the pass or choose another filter"),
                            compId));
                    }
                    if (pass.overrideChannels) {
                        if (pass.channels.isEmpty()) {
                            result.addDiagnostic(makePreflightDiagnostic(
                                ArtifactCore::DiagnosticSeverity::Warning,
                                ArtifactCore::DiagnosticCategory::Configuration,
                                QStringLiteral("Empty channel override on render pass"),
                                QStringLiteral("Pass '%1' overrides channels but lists none; "
                                               "it will inherit no AOVs.")
                                    .arg(trimmedName),
                                QStringLiteral("Add channels or clear the channel override"),
                                compId));
                        } else {
                            for (const auto& channelKey : pass.channels) {
                                if (!rendererChannelFromKey(channelKey).has_value()) {
                                    result.addDiagnostic(makePreflightDiagnostic(
                                        ArtifactCore::DiagnosticSeverity::Error,
                                        ArtifactCore::DiagnosticCategory::Configuration,
                                        QStringLiteral("Unknown render pass channel"),
                                        QStringLiteral("Pass '%1' requests unknown channel '%2'.")
                                            .arg(trimmedName, channelKey),
                                        QStringLiteral("Use a channel key from the renderer channel list"),
                                        compId));
                                    break;
                                }
                            }
                        }
                    }
                    if (pass.overrideDeepExport && pass.deepExport &&
                        outputFormat != QStringLiteral("exr")) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Error,
                            ArtifactCore::DiagnosticCategory::Configuration,
                            QStringLiteral("Deep render pass requires EXR"),
                            QStringLiteral("Pass '%1' requests Deep EXR but the job resolves to '%2'.")
                                .arg(trimmedName, outputFormat),
                            QStringLiteral("Choose an EXR image-sequence output"),
                            compId));
                    }
                }
            }
            if (enabledPassCount == 0) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Render pass split has no enabled passes"),
                    QStringLiteral("splitPasses is enabled but no named pass is enabled."),
                    QStringLiteral("Enable at least one named render pass or disable pass splitting"),
                    compId));
            }
        }

        if (job.integratedRenderEnabled) {
            const QString audioPath = job.audioSourcePath.trimmed();
            const bool hasExternalAudioSource = !audioPath.isEmpty() && QFileInfo(audioPath).isFile();
            const bool hasCompositionAudio = composition->hasAudio();
            const QString format = job.outputFormat.trimmed().toLower();
            const QString audioCodec = job.audioCodec.trimmed().toLower();
            QStringList compatibleAudioCodecs;
            if (format == QStringLiteral("mp4")) {
                compatibleAudioCodecs = {QStringLiteral("aac")};
            } else if (format == QStringLiteral("mov")) {
                compatibleAudioCodecs = {QStringLiteral("aac"), QStringLiteral("pcm_s24le")};
            } else if (format == QStringLiteral("webm")) {
                compatibleAudioCodecs = {QStringLiteral("opus"), QStringLiteral("vorbis")};
            } else if (format == QStringLiteral("mkv")) {
                compatibleAudioCodecs = {QStringLiteral("aac"), QStringLiteral("opus"), QStringLiteral("flac")};
            } else if (format == QStringLiteral("avi")) {
                compatibleAudioCodecs = {QStringLiteral("pcm_s24le"), QStringLiteral("mp3")};
            }

            if (compatibleAudioCodecs.isEmpty()) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Selected container cannot include audio"),
                    QStringLiteral("The %1 output does not support integrated audio in the current render path.")
                        .arg(job.outputFormat),
                    QStringLiteral("Disable integrated audio or choose MP4, MOV, WebM, MKV, or AVI"),
                    compId));
            } else if (!compatibleAudioCodecs.contains(audioCodec)) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Audio codec is incompatible with the container"),
                    QStringLiteral("%1 audio is not supported in the %2 container.")
                        .arg(job.audioCodec, job.outputFormat),
                    QStringLiteral("Choose a compatible audio codec in Render Output Settings"),
                    compId));
            }

            const QString channelMode = job.audioChannelMode.trimmed().toLower();
            if (channelMode != QStringLiteral("source")
                && channelMode != QStringLiteral("mono")
                && channelMode != QStringLiteral("stereo")
                && channelMode != QStringLiteral("5.1")
                && channelMode != QStringLiteral("7.1")
                && channelMode != QStringLiteral("7.1.4")) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Audio channel mode is invalid"),
                    QStringLiteral("Unknown audio channel mode: %1").arg(job.audioChannelMode),
                    QStringLiteral("Choose Source, Mono, Stereo, 5.1, 7.1, or 7.1.4"),
                    compId));
            }
            if (job.audioSampleRate != 0 && job.audioSampleRate != 48000
                && job.audioSampleRate != 96000) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Audio sample rate is invalid"),
                    QStringLiteral("Unsupported sample rate: %1 Hz").arg(job.audioSampleRate),
                    QStringLiteral("Choose Source, 48 kHz, or 96 kHz"),
                    compId));
            }
            if (audioCodec == QStringLiteral("opus")
                && job.audioSampleRate != 48000) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Opus output requires 48 kHz"),
                    QStringLiteral("The current Opus render path requires an explicit 48 kHz sample rate."),
                    QStringLiteral("Set the audio sample rate to 48 kHz"),
                    compId));
            }

            if (!hasExternalAudioSource && !hasCompositionAudio) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Warning,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Integrated audio is enabled but no audio source is available"),
                    QStringLiteral("The job is marked for integrated audio, but neither the composition nor an external file provides audio."),
                    QStringLiteral("Attach an audio source or disable integrated audio"),
                    compId));
            }

            if (!audioPath.isEmpty() && !hasExternalAudioSource) {
                auto diag = ArtifactCore::ProjectDiagnostic::createMissingFile(audioPath, QString());
                diag.setSourceCompId(compId);
                result.addDiagnostic(diag);
            }

            if (hasCompositionAudio) {
                ArtifactCore::AudioSpectrum analyzer;
                QString measurementError;
                const int measurementRate = job.audioSampleRate > 0
                    ? job.audioSampleRate : 48000;
                if (!measureCompositionAudioForPreflight(
                        composition, job.startFrame, job.endFrame,
                        measurementRate, analyzer, &measurementError)) {
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Warning,
                        ArtifactCore::DiagnosticCategory::Audio,
                        QStringLiteral("Audio loudness preflight was unavailable"),
                        measurementError,
                        QStringLiteral("Check the composition audio range and source assets"),
                        compId));
                } else if (const auto measurement = analyzer.measurement();
                           measurement.exceedsTruePeak()) {
                    result.addDiagnostic(makePreflightDiagnostic(
                        ArtifactCore::DiagnosticSeverity::Warning,
                        ArtifactCore::DiagnosticCategory::Audio,
                        QStringLiteral("Audio true peak is close to full scale"),
                        QStringLiteral("Measured true peak is %1 dBTP (%2); the current preflight warning threshold is -1.0 dBTP.")
                            .arg(QString::number(measurement.truePeakDb, 'f', 1))
                            .arg(measurement.isApproximate ? QStringLiteral("approximate meter")
                                                            : QStringLiteral("meter")),
                        QStringLiteral("Lower the master level or add a true-peak limiter before export"),
                        compId));
                }
            }
        }

        if (isAudioContainer(outputFormat) && !job.integratedRenderEnabled) {
            const QString audioPath = job.audioSourcePath.trimmed();
            // The native path copies a WAV source verbatim; compressed targets
            // transcode from a WAV mix, so only a WAV source is usable there too.
            const bool hasExternalWav = QFileInfo(audioPath).isFile() &&
                QFileInfo(audioPath).suffix().compare(QStringLiteral("wav"),
                                                       Qt::CaseInsensitive) == 0;
            if (!composition->hasAudio() && !hasExternalWav) {
                result.addDiagnostic(makePreflightDiagnostic(
                    ArtifactCore::DiagnosticSeverity::Error,
                    ArtifactCore::DiagnosticCategory::Configuration,
                    QStringLiteral("Audio-only output has no source"),
                    QStringLiteral("Provide composition audio or an existing WAV source file."),
                    QStringLiteral("Attach audio or set a valid WAV source path"),
                    compId));
            }
            if (!audioPath.isEmpty() && !hasExternalWav && !composition->hasAudio()) {
                auto diag = ArtifactCore::ProjectDiagnostic::createMissingFile(audioPath, QString());
                diag.setSourceCompId(compId);
                result.addDiagnostic(diag);
            }
        }

        appendMissingAssetDiagnostics(composition, compId, result);
        appendMatteReferenceDiagnostics(composition, compId, result);
        appendCompositionMismatchWarnings(job, composition, compId, result);
        appendTemplateLockDiagnostics(composition, compId, result);
        appendUnsupportedAovWarnings(job, compId, result);

        // Alpha edge check on one sampled frame. Render a detached composition
        // snapshot so preflight never moves the live composition's playhead.
        if (Artifact::alphaStateCarriesAlpha(effectiveAlphaState) &&
            effectiveAlphaState != ArtifactRenderJob::AlphaState::AlphaOnly &&
            !isAudioContainer(outputFormat)) {
            const QJsonDocument snapshot = composition->toJson();
            auto probeComposition = ArtifactAbstractComposition::fromJson(snapshot);
            if (probeComposition) {
                const int probeFrame =
                    job.frameRangeMode == ArtifactRenderJob::FrameRangeMode::SingleFrame
                        ? job.startFrame
                        : job.startFrame + (job.endFrame - job.startFrame) / 2;
                const QImage probeImage =
                    impl_->renderSingleFrameComposition(job, probeComposition, probeFrame);
                if (!probeImage.isNull()) {
                    const AlphaEdgeStats stats = inspectAlphaEdges(probeImage, 2);
                    if (stats.sampledPixels > 0 &&
                        stats.hiddenColorPixels * 1000 >= stats.sampledPixels * 5) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Warning,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Transparent pixels carry hidden color"),
                            QStringLiteral("Job '%1' has fully transparent pixels with non-black RGB; resampling can bleed that hidden color into the matte edge.")
                                .arg(jobName),
                            QStringLiteral("Clear RGB under fully transparent areas or pre-multiply the source"),
                            compId));
                    }
                    const bool looksStraight = stats.edgePixels > 0 &&
                        stats.brighterThanAlpha > stats.darkerThanAlpha * 2 &&
                        stats.brighterThanAlpha * 4 >= stats.edgePixels;
                    const bool looksPremultiplied = stats.edgePixels > 0 &&
                        stats.darkerThanAlpha > stats.brighterThanAlpha * 2 &&
                        stats.darkerThanAlpha * 4 >= stats.edgePixels;
                    if (effectiveAlphaState == ArtifactRenderJob::AlphaState::Straight &&
                        looksPremultiplied) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Warning,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Frame looks premultiplied but straight alpha was requested"),
                            QStringLiteral("Job '%1' requests straight alpha, yet most partial-coverage pixels have RGB below alpha; expect dark fringes.")
                                .arg(jobName),
                            QStringLiteral("Use premultiplied alpha or unpremultiply at the export boundary"),
                            compId));
                    }
                    if (effectiveAlphaState == ArtifactRenderJob::AlphaState::Premultiplied &&
                        looksStraight) {
                        result.addDiagnostic(makePreflightDiagnostic(
                            ArtifactCore::DiagnosticSeverity::Warning,
                            ArtifactCore::DiagnosticCategory::Matte,
                            QStringLiteral("Frame looks straight but premultiplied alpha was requested"),
                            QStringLiteral("Job '%1' requests premultiplied alpha, yet most partial-coverage pixels have RGB above alpha; expect bright fringes.")
                                .arg(jobName),
                            QStringLiteral("Use straight alpha or premultiply at the export boundary"),
                            compId));
                    }
                }
            }
        }
        return result;
    }

    ArtifactCore::DiagnosticResult ArtifactRenderQueueService::preflightAllRenderQueues() const
    {
        ArtifactCore::DiagnosticResult result;
        QSet<QString> seenMatteDiagnostics;
        const int count = impl_->queueManager.jobCount();
        for (int i = 0; i < count; ++i) {
            const auto jobResult = preflightRenderQueueAt(i);
            for (const auto& diagnostic : jobResult.diagnostics()) {
                const auto category = diagnostic.getCategory();
                const bool isMatteDiagnostic =
                    category == ArtifactCore::DiagnosticCategory::Matte ||
                    category == ArtifactCore::DiagnosticCategory::CircularDep;
                if (!isMatteDiagnostic) {
                    result.addDiagnostic(diagnostic);
                    continue;
                }

                const auto encodeKeyField = [](const QString& value) {
                    return QString::number(value.size()) + QStringLiteral(":") + value;
                };
                const QString key =
                    encodeKeyField(QString::number(static_cast<int>(diagnostic.getSeverity()))) +
                    encodeKeyField(QString::number(static_cast<int>(category))) +
                    encodeKeyField(diagnostic.getSourceCompId()) +
                    encodeKeyField(diagnostic.getSourceLayerId()) +
                    encodeKeyField(diagnostic.getMessage());
                if (seenMatteDiagnostics.contains(key)) {
                    continue;
                }
                seenMatteDiagnostics.insert(key);
                result.addDiagnostic(diagnostic);
            }
        }
        return result;
    }

    QString ArtifactRenderQueueService::formatPreflightSummary(const ArtifactCore::DiagnosticResult& result)
    {
        return QStringLiteral("Preflight: %1E / %2W")
            .arg(result.getErrorCount())
            .arg(result.getWarningCount());
    }

    QStringList ArtifactRenderQueueService::formatPreflightDetails(const ArtifactCore::DiagnosticResult& result)
    {
        return buildPreflightDetails(result);
    }

} // namespace Artifact
