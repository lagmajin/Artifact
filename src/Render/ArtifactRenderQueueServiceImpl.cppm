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

module Artifact.Render.Queue.Service.Impl;

import Memory.SharedPtr;
import Artifact.Render.Queue.Service;
import Image.Cryptomatte.Pixel;
import Artifact.Project.Manager;




import Artifact.Render.Queue.Job;
import Artifact.Project.Items;
import Image.DeepImageBuffer;
import Artifact.Render.IRenderer;
import Encoder.FFmpegEncoder;
import Image.ExportOptions;
import Memory.SharedPtr;

namespace Artifact {

Q_DECLARE_LOGGING_CATEGORY(renderQueueFrameLog)

namespace {

        quint32 cryptomatteMurmurHash(const QString& value)
        {
            // The render pass and manifest must use precisely the same
            // 32-bit MurmurHash payload. Keep the conversion owned by the Core
            // Cryptomatte contract instead of maintaining a local variant.
            return ArtifactCore::Image::Cryptomatte::CryptoSample::nameToId(value);
        }
        void appendCryptomatteMetadata(
            ArtifactCore::ImageExportOptions& options, const QString& draftPrefix,
            const QString& standardId, const QString& displayName,
            const QString& manifestJson)
        {
            options.stringAttributes.insert(
                QStringLiteral("%1.name").arg(draftPrefix), displayName);
            options.stringAttributes.insert(
                QStringLiteral("%1.hash").arg(draftPrefix),
                QStringLiteral("MurmurHash3_32"));
            options.stringAttributes.insert(
                QStringLiteral("%1.manifest").arg(draftPrefix), manifestJson);

            const QString standardPrefix =
                QStringLiteral("cryptomatte/%1").arg(standardId);
            options.stringAttributes.insert(
                QStringLiteral("%1/name").arg(standardPrefix), displayName);
            options.stringAttributes.insert(
                QStringLiteral("%1/hash").arg(standardPrefix),
                QStringLiteral("MurmurHash3_32"));
            options.stringAttributes.insert(
                QStringLiteral("%1/conversion").arg(standardPrefix),
                QStringLiteral("uint32_to_float32"));
            options.stringAttributes.insert(
                QStringLiteral("%1/manifest").arg(standardPrefix),
                manifestJson);
        }

} // namespace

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
        ArtifactCore::ChannelType coreChannelFromRendererChannel(RendererChannel channel)
        {
            switch (channel) {
            case RendererChannel::Red: return ArtifactCore::ChannelType::Red;
            case RendererChannel::Green: return ArtifactCore::ChannelType::Green;
            case RendererChannel::Blue: return ArtifactCore::ChannelType::Blue;
            case RendererChannel::Alpha: return ArtifactCore::ChannelType::Alpha;
            case RendererChannel::Depth: return ArtifactCore::ChannelType::Depth;
            case RendererChannel::NormalX: return ArtifactCore::ChannelType::NormalX;
            case RendererChannel::NormalY: return ArtifactCore::ChannelType::NormalY;
            case RendererChannel::NormalZ: return ArtifactCore::ChannelType::NormalZ;
            case RendererChannel::VelocityX: return ArtifactCore::ChannelType::VelocityX;
            case RendererChannel::VelocityY: return ArtifactCore::ChannelType::VelocityY;
            case RendererChannel::ObjectId: return ArtifactCore::ChannelType::ObjectId;
            case RendererChannel::MaterialId: return ArtifactCore::ChannelType::MaterialId;
            case RendererChannel::AlbedoR: return ArtifactCore::ChannelType::AlbedoR;
            case RendererChannel::AlbedoG: return ArtifactCore::ChannelType::AlbedoG;
            case RendererChannel::AlbedoB: return ArtifactCore::ChannelType::AlbedoB;
            case RendererChannel::Emission: return ArtifactCore::ChannelType::Emission;
            case RendererChannel::PositionX: return ArtifactCore::ChannelType::PositionX;
            case RendererChannel::PositionY: return ArtifactCore::ChannelType::PositionY;
            case RendererChannel::PositionZ: return ArtifactCore::ChannelType::PositionZ;
            case RendererChannel::U: return ArtifactCore::ChannelType::U;
            case RendererChannel::V: return ArtifactCore::ChannelType::V;
            case RendererChannel::Custom: return ArtifactCore::ChannelType::Custom;
            }
            return ArtifactCore::ChannelType::Custom;
        }
        QString cryptomatteMetadataId(const QString& layerName)
        {
            // Cryptomatte's metadata id is the first seven hexadecimal
            // digits of the adjusted uint32-to-float payload.
            QString value = QString::number(
                ArtifactCore::Image::Cryptomatte::CryptoSample::nameToId(layerName),
                16).rightJustified(8, QLatin1Char('0'));
            value.chop(1);
            return value;
        }
        QString buildCryptomatteManifestJson(const ArtifactCompositionPtr& composition,
                                             bool materialManifest)
        {
            if (!composition) {
                return QStringLiteral("{}");
            }

            QJsonObject manifest;
            const auto& layers = composition->allLayerRef();
            for (const auto& layer : layers) {
                if (!layer) {
                    continue;
                }

                QString entryName;
                quint32 hashedValue = 0;
                if (materialManifest) {
                    entryName = layer->layerName() + QStringLiteral("|material");
                    if (auto* modelLayer =
                            dynamic_cast<Artifact3DLayer*>(layer.get())) {
                        entryName = modelLayer->materialSignature();
                    }
                    hashedValue = cryptomatteMurmurHash(entryName);
                } else {
                    entryName = layer->id().toString();
                    hashedValue = cryptomatteMurmurHash(entryName);
                }

                if (entryName.trimmed().isEmpty()) {
                    continue;
                }
                // Cryptomatte manifests map the original name to its encoded
                // uint32 bit payload in hexadecimal. Nuke uses this exact
                // direction when rebuilding its ID-to-name lookup.
                const QString hashValue =
                    QString::number(static_cast<qulonglong>(hashedValue), 16)
                        .rightJustified(8, QLatin1Char('0'));
                if (!manifest.contains(entryName)) {
                    manifest.insert(entryName, hashValue);
                }
            }

            return QString::fromUtf8(
                QJsonDocument(manifest).toJson(QJsonDocument::Compact));
        }

} // namespace


// Moved helper definitions (formerly in ArtifactRenderQueueService.cpp).

QImage resolveProjectRenderInputImage(const ArtifactCore::Id& projectItemId,  const std::int64_t frameNumber) {
            FootageItem* matched = findProjectRenderInput(projectItemId);
            if (!matched) return {};
            QString path = matched->filePath;
            if (matched->isSequence && !matched->sequencePaths.isEmpty()) {
                const auto count = static_cast<std::int64_t>(matched->sequencePaths.size());
                const auto index = static_cast<int>(((frameNumber % count) + count) % count);
                path = matched->sequencePaths.at(index);
            }
            ArtifactCore::ImageF32x4_RGBA decoded;
            if (path.trimmed().isEmpty() || !decoded.load(path)) return {};
            return decoded.toQImage();
        }

QString resolveFfmpegExePath() {
            const QString executableName = QStringLiteral("ffmpeg.exe");
            const QString executableStem = QStringLiteral("ffmpeg");

            const QString appDir = QCoreApplication::applicationDirPath();
            const QString currentDir = QDir::currentPath();

            const QStringList candidatePaths = {
                QDir(appDir).filePath(executableName),
                QDir(appDir).filePath(executableStem),
                QDir(appDir).filePath(QStringLiteral("ffmpeg/") + executableName),
                QDir(appDir).filePath(QStringLiteral("ffmpeg/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("tools/") + executableName),
                QDir(appDir).filePath(QStringLiteral("tools/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("tools/ffmpeg/") + executableName),
                QDir(appDir).filePath(QStringLiteral("tools/ffmpeg/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("bin/") + executableName),
                QDir(appDir).filePath(QStringLiteral("bin/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("../") + executableName),
                QDir(appDir).filePath(QStringLiteral("../") + executableStem),
                QDir(appDir).filePath(QStringLiteral("../ffmpeg/") + executableName),
                QDir(appDir).filePath(QStringLiteral("../ffmpeg/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("../tools/") + executableName),
                QDir(appDir).filePath(QStringLiteral("../tools/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("../tools/ffmpeg/") + executableName),
                QDir(appDir).filePath(QStringLiteral("../tools/ffmpeg/") + executableStem),
                QDir(appDir).filePath(QStringLiteral("../bin/") + executableName),
                QDir(appDir).filePath(QStringLiteral("../bin/") + executableStem),
                QDir(currentDir).filePath(executableName),
                QDir(currentDir).filePath(executableStem),
                QDir(currentDir).filePath(QStringLiteral("ffmpeg/") + executableName),
                QDir(currentDir).filePath(QStringLiteral("ffmpeg/") + executableStem),
                QDir(currentDir).filePath(QStringLiteral("tools/") + executableName),
                QDir(currentDir).filePath(QStringLiteral("tools/") + executableStem),
                QDir(currentDir).filePath(QStringLiteral("bin/") + executableName),
                QDir(currentDir).filePath(QStringLiteral("bin/") + executableStem)
            };

            for (const QString& candidate : candidatePaths) {
                const QFileInfo info(candidate);
                if (info.exists() && info.isFile()) {
                    return info.absoluteFilePath();
                }
            }

            const QStringList envPath = QProcessEnvironment::systemEnvironment()
                                            .value(QStringLiteral("PATH"))
                                            .split(QDir::listSeparator(), Qt::SkipEmptyParts);
            for (const QString& pathEntry : envPath) {
                const QString candidate = QDir(pathEntry).filePath(executableName);
                const QFileInfo info(candidate);
                if (info.exists() && info.isFile()) {
                    return info.absoluteFilePath();
                }
            }

            return executableName;
        }



QString rendererChannelKey(RendererChannel channel) {
            switch (channel) {
            case RendererChannel::Red:
                return QStringLiteral("R");
            case RendererChannel::Green:
                return QStringLiteral("G");
            case RendererChannel::Blue:
                return QStringLiteral("B");
            case RendererChannel::Alpha:
                return QStringLiteral("A");
            case RendererChannel::Depth:
                return QStringLiteral("Depth");
            case RendererChannel::NormalX:
                return QStringLiteral("Normal.X");
            case RendererChannel::NormalY:
                return QStringLiteral("Normal.Y");
            case RendererChannel::NormalZ:
                return QStringLiteral("Normal.Z");
            case RendererChannel::VelocityX:
                return QStringLiteral("Velocity.X");
            case RendererChannel::VelocityY:
                return QStringLiteral("Velocity.Y");
            case RendererChannel::ObjectId:
                return QStringLiteral("ObjectId");
            case RendererChannel::MaterialId:
                return QStringLiteral("MaterialId");
            case RendererChannel::AlbedoR:
                return QStringLiteral("Albedo.R");
            case RendererChannel::AlbedoG:
                return QStringLiteral("Albedo.G");
            case RendererChannel::AlbedoB:
                return QStringLiteral("Albedo.B");
            case RendererChannel::Emission:
                return QStringLiteral("Emission");
            case RendererChannel::PositionX:
                return QStringLiteral("Position.X");
            case RendererChannel::PositionY:
                return QStringLiteral("Position.Y");
            case RendererChannel::PositionZ:
                return QStringLiteral("Position.Z");
            case RendererChannel::U:
                return QStringLiteral("UV.U");
            case RendererChannel::V:
                return QStringLiteral("UV.V");
            case RendererChannel::Custom:
                return QStringLiteral("Custom");
            }
            return QStringLiteral("Unknown");
        }

std::optional<RendererChannel> rendererChannelFromKey(const QString& key) {
            const QString normalized = key.trimmed();
            for (const auto channel : kAllRendererChannels) {
                if (rendererChannelKey(channel).compare(normalized, Qt::CaseInsensitive) == 0) {
                    return channel;
                }
            }
            return std::nullopt;
        }

QStringList missingRequestedMultiChannelChannels( const ArtifactRenderJob& job,  const ArtifactCore::MultiChannelImage& image) {
            QStringList missing;
            const size_t expectedSamples = static_cast<size_t>(image.width()) * image.height();
            for (const auto& key : sanitizeMultiChannelExportChannelKeys(
                     job.multiChannelExportChannels)) {
                const auto rendererChannel = rendererChannelFromKey(key);
                if (!rendererChannel) {
                    missing.push_back(key);
                    continue;
                }
                const auto channel = image.getChannel(
                    coreChannelFromRendererChannel(*rendererChannel));
                if (!channel || !channel->data() || channel->size() != expectedSamples) {
                    missing.push_back(key);
                }
            }
            return missing;
        }

ArtifactCore::DeepImageBuffer deepImageFromResolvedChannels( const ArtifactCore::MultiChannelImage& image) {
            const int width = image.width();
            const int height = image.height();
            if (width <= 0 || height <= 0) return {};

            const size_t pixelCount = static_cast<size_t>(width) *
                static_cast<size_t>(height);
            if (pixelCount > std::numeric_limits<size_t>::max() / 4u) {
                return {};
            }
            const auto red = image.getChannel(ArtifactCore::ChannelType::Red);
            const auto green = image.getChannel(ArtifactCore::ChannelType::Green);
            const auto blue = image.getChannel(ArtifactCore::ChannelType::Blue);
            const auto alpha = image.getChannel(ArtifactCore::ChannelType::Alpha);
            const auto depth = image.getChannel(ArtifactCore::ChannelType::Depth);
            if (!red || !green || !blue || !alpha || !depth ||
                !red->data() || !green->data() || !blue->data() ||
                !alpha->data() || !depth->data() ||
                red->size() != pixelCount || green->size() != pixelCount ||
                blue->size() != pixelCount || alpha->size() != pixelCount ||
                depth->size() != pixelCount) {
                return {};
            }

            // Render-queue output is a cold path. The resolved AOV payload is
            // already on the CPU, so do not issue a second GPU readback merely
            // to construct the one-sample-per-pixel Deep interchange buffer.
            std::vector<float> rgba(pixelCount * 4u);
            for (size_t index = 0; index < pixelCount; ++index) {
                rgba[index * 4u + 0u] = red->data()[index];
                rgba[index * 4u + 1u] = green->data()[index];
                rgba[index * 4u + 2u] = blue->data()[index];
                rgba[index * 4u + 3u] = alpha->data()[index];
            }
            return ArtifactCore::DeepImageBuffer::fromFlatRGBAWithDepth(
                rgba.data(), depth->data(), width, height);
        }

QStringList defaultMultiChannelExportChannelKeys() {
            QStringList names;
            names.reserve(static_cast<int>(kDefaultMultiChannelExportChannels.size()));
            for (const auto channel : kDefaultMultiChannelExportChannels) {
                names.push_back(rendererChannelKey(channel));
            }
            return names;
        }

QStringList sanitizeMultiChannelExportChannelKeys(const QStringList& requestedChannels) {
            QStringList sanitized;
            for (const auto& name : requestedChannels) {
                const auto parsed = rendererChannelFromKey(name.trimmed());
                if (!parsed.has_value()) {
                    continue;
                }
                const QString canonical = rendererChannelKey(*parsed);
                if (!sanitized.contains(canonical, Qt::CaseInsensitive)) {
                    sanitized.push_back(canonical);
                }
            }
            if (sanitized.isEmpty()) {
                sanitized = defaultMultiChannelExportChannelKeys();
            }
            return sanitized;
        }

bool requestedMultiChannelContains(const ArtifactRenderJob& job,  const QString& channelName) {
            const QStringList channels =
                sanitizeMultiChannelExportChannelKeys(job.multiChannelExportChannels);
            return channels.contains(channelName, Qt::CaseInsensitive);
        }

void populateCryptomatteDraftAttributes( const ArtifactRenderJob& job,  const ArtifactCompositionPtr& composition,  ArtifactCore::ImageExportOptions& options) {
            if (!job.multiChannelExportEnabled || !composition) {
                return;
            }

            options.creator = QStringLiteral("ArtifactStudio");
            if (requestedMultiChannelContains(job, QStringLiteral("ObjectId"))) {
                appendCryptomatteMetadata(
                    options, QStringLiteral("artifact.cryptomatte.object"),
                    cryptomatteMetadataId(QStringLiteral("CryptoObject")),
                    QStringLiteral("CryptoObject"),
                    buildCryptomatteManifestJson(composition, false));
            }
            if (requestedMultiChannelContains(job, QStringLiteral("MaterialId"))) {
                appendCryptomatteMetadata(
                    options, QStringLiteral("artifact.cryptomatte.material"),
                    cryptomatteMetadataId(QStringLiteral("CryptoMaterial")),
                    QStringLiteral("CryptoMaterial"),
                    buildCryptomatteManifestJson(composition, true));
            }
        }

void configureRendererChannelsForRenderQueueJob( ArtifactIRenderer& renderer,  const ArtifactRenderJob& job) {
            const bool requiresChannels = job.multiChannelExportEnabled ||
                job.deepExportEnabled;
            renderer.setMultiChannelEnabled(requiresChannels);
            for (const auto channel : kAllRendererChannels) {
                renderer.setChannelEnabled(channel, false);
                renderer.setAuxiliaryChannelSource(channel, nullptr);
            }

            if (!requiresChannels) {
                return;
            }

            QStringList requestedChannels =
                sanitizeMultiChannelExportChannelKeys(job.multiChannelExportChannels);
            if (job.deepExportEnabled) {
                requestedChannels << QStringLiteral("R") << QStringLiteral("G")
                                  << QStringLiteral("B") << QStringLiteral("A")
                                  << QStringLiteral("Depth");
                requestedChannels.removeDuplicates();
            }
            for (const auto& channelName : requestedChannels) {
                const auto channel = rendererChannelFromKey(channelName);
                if (channel.has_value()) {
                    renderer.setChannelEnabled(*channel, true);
                }
            }
        }


OutputFramePatternMarker firstOutputFramePatternMarker( const QString& fileName) {
        OutputFramePatternMarker marker;
        const auto consider = [&marker](int position, int length) {
            if (position >= 0 &&
                (marker.position < 0 || position < marker.position)) {
                marker = OutputFramePatternMarker{position, length};
            }
        };

        const int bracketedHashPosition = fileName.indexOf(QStringLiteral("[####]"));
        consider(bracketedHashPosition, bracketedHashPosition >= 0 ? 6 : 0);
        const int hashPosition = fileName.indexOf(QStringLiteral("####"));
        consider(hashPosition, hashPosition >= 0 ? 4 : 0);
        const int wildcardPosition = fileName.indexOf(QLatin1Char('*'));
        consider(wildcardPosition, wildcardPosition >= 0 ? 1 : 0);

        static const QRegularExpression percentFrameToken(
            QStringLiteral("%(?:0\\d+)?d"));
        const auto percentMatch = percentFrameToken.match(fileName);
        if (percentMatch.hasMatch()) {
            consider(percentMatch.capturedStart(), percentMatch.capturedLength());
        }
        return marker;
    }

QString sequenceFramePath(const QString& outputPath,  int frameNumber,  int framePadding,  const QString& frameExtension) {
        const QFileInfo info(outputPath);
        QString baseName = info.completeBaseName();
        if (baseName.isEmpty()) baseName = QStringLiteral("render");
        QString extension = frameExtension.trimmed();
        if (extension.isEmpty()) extension = info.suffix();
        const QString frame = QStringLiteral("%1")
            .arg(frameNumber, std::clamp(framePadding, 1, 10), 10,
                 QLatin1Char('0'));
        const OutputFramePatternMarker marker =
            firstOutputFramePatternMarker(baseName);
        if (marker.position >= 0) {
            baseName.replace(marker.position, marker.length, frame);
        } else {
            baseName += QLatin1Char('_') + frame;
        }
        const QString fileName = extension.isEmpty()
            ? baseName
            : baseName + QLatin1Char('.') + extension;
        return info.dir().filePath(fileName);
    }

QString outputSequenceReservationKey(const QString& outputPath,  const QString& frameExtension) {
        const QFileInfo info(outputPath);
        QString baseName = info.completeBaseName();
        if (baseName.isEmpty()) baseName = QStringLiteral("render");
        const OutputFramePatternMarker marker =
            firstOutputFramePatternMarker(baseName);
        if (marker.position >= 0) {
            baseName.replace(marker.position, marker.length,
                             QStringLiteral("<frame>"));
        } else {
            baseName += QStringLiteral("_<frame>");
        }
        const QString extension = frameExtension.trimmed().isEmpty()
            ? info.suffix() : frameExtension.trimmed();
        const QString fileName = extension.isEmpty()
            ? baseName
            : baseName + QLatin1Char('.') + extension;
        QString key = QDir::cleanPath(info.dir().absoluteFilePath(fileName));
#ifdef Q_OS_WIN
        key = key.toCaseFolded();
#endif
        return key;
    }

bool outputPathExists(const QString& outputPath,  bool imageSequence,  const QString& frameExtension) {
        const QFileInfo info(outputPath);
        if (!imageSequence) {
            return info.exists();
        }

        const QString baseName = info.completeBaseName().isEmpty()
            ? QStringLiteral("render") : info.completeBaseName();
        const OutputFramePatternMarker marker =
            firstOutputFramePatternMarker(baseName);
        QString expression = QStringLiteral("^");
        if (marker.position >= 0) {
            expression += QRegularExpression::escape(baseName.left(marker.position));
            expression += QStringLiteral("\\d+");
            expression += QRegularExpression::escape(
                baseName.mid(marker.position + marker.length));
        } else {
            expression += QRegularExpression::escape(baseName);
            expression += QStringLiteral("_\\d+");
        }
        const QString extension = frameExtension.trimmed().isEmpty()
            ? info.suffix() : frameExtension.trimmed();
        if (!extension.isEmpty()) {
            expression += QStringLiteral("\\.") +
                          QRegularExpression::escape(extension);
        }
        expression += QLatin1Char('$');
        QRegularExpression matcher(expression);
#ifdef Q_OS_WIN
        matcher.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
#endif
        const QDir directory = info.dir();
        const QStringList entries = directory.entryList(
            QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
        for (const QString& entry : entries) {
            if (matcher.match(entry).hasMatch()) {
                return true;
            }
        }
        return false;
    }

QString outputPathReservationKey(const QString& outputPath) {
        if (outputPath.trimmed().isEmpty()) {
            return {};
        }
        QString key = QDir::cleanPath(QFileInfo(outputPath).absoluteFilePath());
#ifdef Q_OS_WIN
        key = key.toCaseFolded();
#endif
        return key;
    }

bool isImageSequenceOutput(const ArtifactRenderJob& job) {
        return Artifact::isImageSequenceContainer(
            Artifact::deriveContainerFromJob(job));
    }

QString outputSequenceExtension(const ArtifactRenderJob& job) {
        const QString format = job.outputFormat.trimmed().isEmpty()
            ? Artifact::deriveContainerFromJob(job)
            : job.outputFormat;
        return Artifact::sequenceExtension(format, job.codec);
    }

QString outputPathReservationKey(const ArtifactRenderJob& job) {
        if (isImageSequenceOutput(job)) {
            return outputSequenceReservationKey(job.outputPath,
                                                outputSequenceExtension(job));
        }
        return outputPathReservationKey(job.outputPath);
    }

QString outputVersionBaseName(const QString& fileName,  int patternPosition) {
        QString base = patternPosition >= 0
            ? fileName.left(patternPosition)
            : QFileInfo(fileName).completeBaseName();
        if (patternPosition >= 0 && !base.isEmpty() &&
            (base.endsWith(QLatin1Char('_')) || base.endsWith(QLatin1Char('-')) ||
             base.endsWith(QLatin1Char('.')))) {
            base.chop(1);
        }
        static const QRegularExpression versionSuffix(
            QStringLiteral("_v(\\d+)$"), QRegularExpression::CaseInsensitiveOption);
        const auto match = versionSuffix.match(base);
        base = match.hasMatch() ? base.left(match.capturedStart()) : base;
        return base.isEmpty() ? QStringLiteral("render") : base;
    }

int firstOutputVersion(const QString& fileName,  int patternPosition) {
        QString base = patternPosition >= 0
            ? fileName.left(patternPosition)
            : QFileInfo(fileName).completeBaseName();
        if (patternPosition >= 0 && !base.isEmpty() &&
            (base.endsWith(QLatin1Char('_')) || base.endsWith(QLatin1Char('-')) ||
             base.endsWith(QLatin1Char('.')))) {
            base.chop(1);
        }
        static const QRegularExpression versionSuffix(
            QStringLiteral("_v(\\d+)$"), QRegularExpression::CaseInsensitiveOption);
        const auto match = versionSuffix.match(base);
        if (!match.hasMatch()) {
            return 1;
        }
        bool ok = false;
        const int previous = match.captured(1).toInt(&ok);
        return ok && previous < std::numeric_limits<int>::max()
            ? std::max(1, previous + 1) : 1;
    }

QString versionedOutputCandidate(const QString& outputPath,  qint64 version,  bool imageSequence) {
        const QFileInfo info(outputPath);
        const QString baseName = info.completeBaseName();
        const OutputFramePatternMarker marker = imageSequence
            ? firstOutputFramePatternMarker(baseName)
            : OutputFramePatternMarker{};
        const QString versionTag = QStringLiteral("_v%1")
            .arg(version, 3, 10, QLatin1Char('0'));

        if (marker.position >= 0) {
            QString prefix = baseName.left(marker.position);
            QString separator;
            if (!prefix.isEmpty() &&
                (prefix.endsWith(QLatin1Char('_')) ||
                 prefix.endsWith(QLatin1Char('-')) ||
                 prefix.endsWith(QLatin1Char('.')))) {
                separator = prefix.right(1);
                prefix.chop(1);
            }
            prefix = outputVersionBaseName(baseName, marker.position);
            const QString extension = info.suffix().isEmpty()
                ? QString() : QLatin1Char('.') + info.suffix();
            return info.dir().filePath(prefix + versionTag + separator +
                baseName.mid(marker.position) + extension);
        }

        const QString base = outputVersionBaseName(info.fileName());
        const QString suffix = info.suffix();
        const QString candidateName = suffix.isEmpty()
            ? base + versionTag
            : base + versionTag + QLatin1Char('.') + suffix;
        return info.dir().filePath(candidateName);
    }

bool resolveOutputPath(const ArtifactRenderJob& job,  bool autoVersionOutput,  const QSet<QString>& reservedOutputs,  QString* resolvedPath,  QString* errorMessage) {
        if (!resolvedPath) {
            if (errorMessage) *errorMessage = QStringLiteral("Output path result is unavailable.");
            return false;
        }
        const QString requested = job.outputPath.trimmed();
        if (requested.isEmpty()) {
            *resolvedPath = requested;
            return true;
        }
        if (!autoVersionOutput) {
            *resolvedPath = requested;
            return true;
        }
        const bool imageSequence = isImageSequenceOutput(job);
        const QString frameExtension = outputSequenceExtension(job);
        const QString requestedKey = imageSequence
            ? outputSequenceReservationKey(requested, frameExtension)
            : outputPathReservationKey(requested);
        const bool collides = outputPathExists(requested, imageSequence,
                                               frameExtension) ||
            reservedOutputs.contains(requestedKey);
        if (!collides) {
            *resolvedPath = requested;
            return true;
        }

        const QFileInfo info(requested);
        const OutputFramePatternMarker marker = imageSequence
            ? firstOutputFramePatternMarker(info.completeBaseName())
            : OutputFramePatternMarker{};
        const int firstVersion = firstOutputVersion(
            imageSequence ? info.completeBaseName() : info.fileName(),
            marker.position);
        for (int attempt = 0; attempt < 100000; ++attempt) {
            const qint64 version = static_cast<qint64>(firstVersion) + attempt;
            const QString candidate = versionedOutputCandidate(
                requested, version, imageSequence);
            const QString candidateKey = imageSequence
                ? outputSequenceReservationKey(candidate, frameExtension)
                : outputPathReservationKey(candidate);
            if (!outputPathExists(candidate, imageSequence, frameExtension) &&
                !reservedOutputs.contains(candidateKey)) {
                *resolvedPath = candidate;
                return true;
            }
        }
        if (errorMessage) {
            *errorMessage = QStringLiteral("Could not find an unused versioned output path.");
        }
        return false;
    }

QJsonObject renderQueueJobToJson(const ArtifactRenderJob& job) {
            const auto idsToJson = [](const QList<ArtifactCore::LayerID>& ids) {
                QJsonArray result;
                for (const auto& id : ids) result.append(id.toString());
                return result;
            };
            const auto filterToInt = [](ArtifactRenderJob::LayerFilterMode mode) {
                return static_cast<int>(mode);
            };

            QJsonObject obj;
            obj["compositionId"] = job.compositionId.toString();
            obj["compositionName"] = job.compositionName;
            obj["jobName"] = job.jobName;
            obj["priority"] = job.priority;
            obj["jobTimeoutMs"] = job.jobTimeoutMs;
            obj["frameTimeoutMs"] = job.frameTimeoutMs;
            obj["dependsOn"] = QJsonArray::fromStringList(job.dependsOn);
            obj["workerPool"] = job.workerPool;
            obj["workerRequirements"] = job.workerRequirements;
            obj["status"] = static_cast<int>(job.status);
            obj["progress"] = job.progress;
            obj["errorMessage"] = job.errorMessage;
            obj["outputPath"] = job.outputPath;
            obj["outputFormat"] = job.outputFormat;
            obj["codec"] = job.codec;
            obj["codecProfile"] = job.codecProfile;
            obj["encoderBackend"] = job.encoderBackend;
            obj["renderBackend"] = job.renderBackend;
            obj["integratedRenderEnabled"] = job.integratedRenderEnabled;
            obj["multiChannelExportEnabled"] = job.multiChannelExportEnabled;
            obj["deepExportEnabled"] = job.deepExportEnabled;
            obj["autoVersionOutput"] = job.autoVersionOutput;
            obj["multiChannelExportChannels"] = QJsonArray::fromStringList(
                sanitizeMultiChannelExportChannelKeys(job.multiChannelExportChannels));
            obj["framePadding"] = job.framePadding;
            obj["audioSourcePath"] = job.audioSourcePath;
            obj["audioCodec"] = job.audioCodec;
            obj["audioBitrateKbps"] = job.audioBitrateKbps;
            obj["audioChannelMode"] = job.audioChannelMode;
            obj["audioSampleRate"] = job.audioSampleRate;
            obj["resolutionWidth"] = job.resolutionWidth;
            obj["resolutionHeight"] = job.resolutionHeight;
            obj["frameRate"] = job.frameRate;
            obj["startTimeCodeFrame"] = static_cast<qint64>(job.startTimeCodeFrame);
            obj["dropFrame"] = job.dropFrame;
            obj["bitDepth"] = job.bitDepth;
            obj["exrCompression"] = job.exrCompression;
            obj["alphaState"] = Artifact::alphaStateName(job.alphaState);
            obj["bitrate"] = job.bitrate;
            obj["rateControlMode"] = job.rateControlMode == ArtifactRenderJob::RateControlMode::Bitrate
                ? QStringLiteral("bitrate") : QStringLiteral("crf");
            obj["crf"] = job.crf;
            obj["startFrame"] = job.startFrame;
            obj["endFrame"] = job.endFrame;
            obj["frameRangeMode"] = static_cast<int>(job.frameRangeMode);

            QJsonArray selectedRanges;
            for (const auto& range : job.selectedFrameRanges) {
                QJsonObject rangeObject;
                rangeObject["start"] = range.first;
                rangeObject["end"] = range.second;
                selectedRanges.append(rangeObject);
            }
            obj["selectedFrameRanges"] = selectedRanges;
            obj["regionMode"] = static_cast<int>(job.regionMode);
            obj["cropX"] = job.cropX;
            obj["cropY"] = job.cropY;
            obj["cropW"] = job.cropW;
            obj["cropH"] = job.cropH;
            obj["layerFilterMode"] = filterToInt(job.layerFilterMode);
            obj["layerWhitelist"] = idsToJson(job.layerWhitelist);
            obj["layerBlacklist"] = idsToJson(job.layerBlacklist);
            obj["excludeGuideLayers"] = job.excludeGuideLayers;
            obj["excludeAdjustmentLayers"] = job.excludeAdjustmentLayers;
            obj["splitPasses"] = job.splitPasses;
            obj["resolutionPreset"] = static_cast<int>(job.resolutionPreset);

            QJsonArray passArray;
            for (const auto& pass : job.renderPasses) {
                QJsonObject passObject;
                passObject["name"] = pass.name;
                passObject["layerFilter"] = filterToInt(pass.layerFilter);
                passObject["layerIds"] = idsToJson(pass.layerIds);
                passObject["enabled"] = pass.enabled;
                passObject["overrideChannels"] = pass.overrideChannels;
                passObject["channels"] = QJsonArray::fromStringList(pass.channels);
                passObject["overrideDeepExport"] = pass.overrideDeepExport;
                passObject["deepExport"] = pass.deepExport;
                passArray.append(passObject);
            }
            obj["renderPasses"] = passArray;
            obj["overlayOffsetX"] = static_cast<double>(job.overlayOffsetX);
            obj["overlayOffsetY"] = static_cast<double>(job.overlayOffsetY);
            obj["overlayScale"] = static_cast<double>(job.overlayScale);
            obj["overlayRotationDeg"] = static_cast<double>(job.overlayRotationDeg);
            return obj;
        }

ArtifactRenderJob renderQueueJobFromJson(const QJsonObject& obj) {
            const auto intToFrameRange = [](int value) {
                return value >= 0 && value <= static_cast<int>(ArtifactRenderJob::FrameRangeMode::SingleFrame)
                    ? static_cast<ArtifactRenderJob::FrameRangeMode>(value)
                    : ArtifactRenderJob::FrameRangeMode::Composition;
            };
            const auto intToRegion = [](int value) {
                return value >= 0 && value <= static_cast<int>(ArtifactRenderJob::RegionMode::CustomCrop)
                    ? static_cast<ArtifactRenderJob::RegionMode>(value)
                    : ArtifactRenderJob::RegionMode::Full;
            };
            const auto intToFilter = [](int value) {
                return value >= 0 && value <= static_cast<int>(ArtifactRenderJob::LayerFilterMode::Custom)
                    ? static_cast<ArtifactRenderJob::LayerFilterMode>(value)
                    : ArtifactRenderJob::LayerFilterMode::All;
            };
            const auto intToResolution = [](int value) {
                return value >= 0 && value <= static_cast<int>(ArtifactRenderJob::ResolutionPreset::Quarter)
                    ? static_cast<ArtifactRenderJob::ResolutionPreset>(value)
                    : ArtifactRenderJob::ResolutionPreset::Composition;
            };
            const auto jsonToIds = [](const QJsonArray& values) {
                QList<ArtifactCore::LayerID> result;
                constexpr qsizetype kMaxLayerIds = 10000;
                for (const auto& value : values) {
                    if (result.size() >= kMaxLayerIds) break;
                    if (!value.isString()) continue;
                    const QString id = value.toString().trimmed();
                    if (!id.isEmpty() && id.size() <= 1024) {
                        result.append(ArtifactCore::LayerID(id));
                    }
                }
                return result;
            };

            ArtifactRenderJob job;
            job.compositionId = ArtifactCore::CompositionID(obj["compositionId"].toString());
            job.compositionName = obj["compositionName"].toString().trimmed();
            job.jobName = obj["jobName"].toString().trimmed();
            job.priority = std::clamp(obj["priority"].toInt(0), -1000, 1000);
            job.jobTimeoutMs = std::clamp(obj["jobTimeoutMs"].toInt(0), 0, 7 * 24 * 60 * 60 * 1000);
            job.frameTimeoutMs = std::clamp(obj["frameTimeoutMs"].toInt(0), 0, 24 * 60 * 60 * 1000);
            for (const auto& dependency : obj["dependsOn"].toArray()) {
                if (job.dependsOn.size() >= 64) break;
                const QString name = dependency.toString().trimmed();
                if (!name.isEmpty() && name != job.jobName) {
                    job.dependsOn.append(name.left(256));
                }
            }
            job.workerPool = obj["workerPool"].toString().trimmed().left(128);
            job.workerRequirements = obj["workerRequirements"].toObject();
            const int savedStatus = obj["status"].toInt(static_cast<int>(ArtifactRenderJob::Status::Pending));
            if (savedStatus == static_cast<int>(ArtifactRenderJob::Status::Completed)
                || savedStatus == static_cast<int>(ArtifactRenderJob::Status::Failed)
                || savedStatus == static_cast<int>(ArtifactRenderJob::Status::Canceled)) {
                job.status = static_cast<ArtifactRenderJob::Status>(savedStatus);
            }
            job.progress = std::clamp(obj["progress"].toInt(0), 0, 100);
            job.errorMessage = obj["errorMessage"].toString().left(4096);
            job.outputPath = obj["outputPath"].toString().trimmed();
            job.outputFormat = obj["outputFormat"].toString().trimmed();
            job.codec = obj["codec"].toString().trimmed();
            job.codecProfile = obj["codecProfile"].toString().trimmed();
            job.encoderBackend = obj["encoderBackend"].toString("auto").trimmed();
            const QString savedRenderBackend = obj["renderBackend"].toString("auto");
            job.renderBackend = savedRenderBackend.trimmed().compare(
                QStringLiteral("external-cycles"), Qt::CaseInsensitive) == 0
                ? QStringLiteral("external-cycles")
                : normalizeRenderBackend(savedRenderBackend);
            job.integratedRenderEnabled = obj["integratedRenderEnabled"].toBool(false);
            job.multiChannelExportEnabled = obj["multiChannelExportEnabled"].toBool(false);
            job.deepExportEnabled = obj["deepExportEnabled"].toBool(false);
            job.autoVersionOutput = obj["autoVersionOutput"].toBool(true);
            if (job.deepExportEnabled) job.multiChannelExportEnabled = true;
            qsizetype channelCount = 0;
            for (const auto& value : obj["multiChannelExportChannels"].toArray()) {
                if (channelCount++ >= 128) break;
                job.multiChannelExportChannels.push_back(value.toString());
            }
            if (job.multiChannelExportEnabled) {
                job.multiChannelExportChannels = sanitizeMultiChannelExportChannelKeys(
                    job.multiChannelExportChannels);
            }
            job.framePadding = obj["framePadding"].toInt(4);
            job.audioSourcePath = obj["audioSourcePath"].toString().trimmed();
            job.audioCodec = obj["audioCodec"].toString("aac").trimmed();
            job.audioBitrateKbps = std::clamp(obj["audioBitrateKbps"].toInt(128), 0, 1000000);
            job.audioChannelMode = obj["audioChannelMode"].toString("stereo").trimmed();
            job.audioSampleRate = obj["audioSampleRate"].toInt(48000);
            if (job.audioChannelMode != QStringLiteral("source")
                && job.audioChannelMode != QStringLiteral("mono")
                && job.audioChannelMode != QStringLiteral("stereo")
                && job.audioChannelMode != QStringLiteral("5.1")
                && job.audioChannelMode != QStringLiteral("7.1")) {
                job.audioChannelMode = QStringLiteral("stereo");
            }
            if (job.audioSampleRate != 0 && job.audioSampleRate != 48000
                && job.audioSampleRate != 96000) {
                job.audioSampleRate = 48000;
            }
            job.resolutionWidth = std::clamp(obj["resolutionWidth"].toInt(1920), 1, 16384);
            job.resolutionHeight = std::clamp(obj["resolutionHeight"].toInt(1080), 1, 16384);
            const double frameRate = obj["frameRate"].toDouble(30.0);
            job.frameRate = std::isfinite(frameRate) ? std::clamp(frameRate, 0.001, 240.0) : 30.0;
            job.startTimeCodeFrame = obj.contains("startTimeCodeFrame")
                ? static_cast<long long>(obj["startTimeCodeFrame"].toVariant().toLongLong())
                : -1;
            job.dropFrame = obj["dropFrame"].toBool(false);
            job.bitDepth = obj["bitDepth"].toInt(8);
            job.exrCompression = obj["exrCompression"].toString(QStringLiteral("zip"));
            bool alphaStateKnown = false;
            job.alphaState = Artifact::alphaStateFromName(
                obj["alphaState"].toString(QStringLiteral("auto")), &alphaStateKnown);
            if (!alphaStateKnown) job.alphaState = ArtifactRenderJob::AlphaState::Auto;
            job.bitrate = std::clamp(obj["bitrate"].toInt(8000), 0, 1000000);
            job.rateControlMode =
                obj["rateControlMode"].toString(QStringLiteral("crf")).compare(
                    QStringLiteral("bitrate"), Qt::CaseInsensitive) == 0
                    ? ArtifactRenderJob::RateControlMode::Bitrate
                    : ArtifactRenderJob::RateControlMode::Crf;
            job.crf = std::clamp(obj["crf"].toInt(18), 0, 51);
            job.startFrame = std::max(0, obj["startFrame"].toInt(0));
            job.endFrame = std::max(job.startFrame, obj["endFrame"].toInt(100));
            job.frameRangeMode = intToFrameRange(obj["frameRangeMode"].toInt(0));
            qsizetype rangeCount = 0;
            for (const auto& rangeValue : obj["selectedFrameRanges"].toArray()) {
                if (rangeCount++ >= 10000) break;
                if (!rangeValue.isObject()) continue;
                const auto rangeObject = rangeValue.toObject();
                const int start = rangeObject["start"].toInt(-1);
                const int end = rangeObject["end"].toInt(-1);
                if (start >= 0 && end > start) job.selectedFrameRanges.append(qMakePair(start, end));
            }
            job.regionMode = intToRegion(obj["regionMode"].toInt(0));
            job.cropX = obj["cropX"].toInt(0);
            job.cropY = obj["cropY"].toInt(0);
            job.cropW = std::max(0, obj["cropW"].toInt(0));
            job.cropH = std::max(0, obj["cropH"].toInt(0));
            job.layerFilterMode = intToFilter(obj["layerFilterMode"].toInt(0));
            job.layerWhitelist = jsonToIds(obj["layerWhitelist"].toArray());
            job.layerBlacklist = jsonToIds(obj["layerBlacklist"].toArray());
            job.excludeGuideLayers = obj["excludeGuideLayers"].toBool(false);
            job.excludeAdjustmentLayers = obj["excludeAdjustmentLayers"].toBool(false);
            job.splitPasses = obj["splitPasses"].toBool(false);
            job.resolutionPreset = intToResolution(obj["resolutionPreset"].toInt(1));
            qsizetype passCount = 0;
            for (const auto& passValue : obj["renderPasses"].toArray()) {
                if (passCount++ >= 256) break;
                if (!passValue.isObject()) continue;
                const auto passObject = passValue.toObject();
                ArtifactRenderJob::RenderPassConfig pass;
                pass.name = passObject["name"].toString();
                pass.layerFilter = intToFilter(passObject["layerFilter"].toInt(0));
                pass.layerIds = jsonToIds(passObject["layerIds"].toArray());
                pass.enabled = passObject["enabled"].toBool(true);
                pass.overrideChannels = passObject["overrideChannels"].toBool(false);
                qsizetype passChannelCount = 0;
                for (const auto& channelValue : passObject["channels"].toArray()) {
                    if (passChannelCount++ >= 128) break;
                    pass.channels.append(channelValue.toString());
                }
                pass.overrideDeepExport = passObject["overrideDeepExport"].toBool(false);
                pass.deepExport = passObject["deepExport"].toBool(false);
                job.renderPasses.append(pass);
            }
            const double overlayOffsetX = obj["overlayOffsetX"].toDouble(0.0);
            const double overlayOffsetY = obj["overlayOffsetY"].toDouble(0.0);
            const double overlayScale = obj["overlayScale"].toDouble(1.0);
            const double overlayRotation = obj["overlayRotationDeg"].toDouble(0.0);
            job.overlayOffsetX = std::isfinite(overlayOffsetX)
                ? std::clamp(static_cast<float>(overlayOffsetX), -100000.0f, 100000.0f) : 0.0f;
            job.overlayOffsetY = std::isfinite(overlayOffsetY)
                ? std::clamp(static_cast<float>(overlayOffsetY), -100000.0f, 100000.0f) : 0.0f;
            job.overlayScale = std::isfinite(overlayScale)
                ? std::clamp(static_cast<float>(overlayScale), 0.001f, 1000.0f) : 1.0f;
            job.overlayRotationDeg = std::isfinite(overlayRotation)
                ? std::clamp(static_cast<float>(overlayRotation), -360000.0f, 360000.0f) : 0.0f;
            return job;
        }

bool isValidCompletedHistoryJobJson(const QJsonObject& jobJson) {
            return jobJson.value(QStringLiteral("compositionId")).isString()
                && jobJson.value(QStringLiteral("outputPath")).isString()
                && jobJson.value(QStringLiteral("outputFormat")).isString()
                && jobJson.value(QStringLiteral("codec")).isString();
        }

// ArtifactRenderQueueManager out-of-line definitions.

void ArtifactRenderQueueManager::addJob(const ArtifactRenderJob& job) {
            ArtifactRenderJob normalized = job;
            if (normalized.outputPath.trimmed().isEmpty()) {
                normalized.outputPath = defaultOutputPathForJob(normalized);
            }
            jobs.append(normalized);
            if (jobAdded) jobAdded(jobs.size() - 1);
}

void ArtifactRenderQueueManager::removeJob(int index) {
            if (index >= 0 && index < jobs.size()) {
                jobs.removeAt(index);
                if (jobRemoved) jobRemoved(index);
            }
}

void ArtifactRenderQueueManager::removeAllJobs() {
            jobs.clear();
            if (allJobsRemoved) allJobsRemoved();
}

void ArtifactRenderQueueManager::moveJob(int fromIndex,  int toIndex) {
            if (fromIndex < 0 || fromIndex >= jobs.size() || toIndex < 0) {
                return;
            }
            if (toIndex > jobs.size()) {
                toIndex = jobs.size();
            }
            ArtifactRenderJob job = jobs.takeAt(fromIndex);
            if (fromIndex < toIndex) {
                --toIndex;
            }
            toIndex = std::clamp<int>(toIndex, 0, static_cast<int>(jobs.size()));
            jobs.insert(toIndex, job);
            if (queueReordered) queueReordered(fromIndex, toIndex);
}

void ArtifactRenderQueueManager::startRendering(int index) {
            if (index >= 0 && index < jobs.size()) {
                jobs[index].status = ArtifactRenderJob::Status::Rendering;
                if (jobStatusChanged) jobStatusChanged(index, jobs[index].status);
            }
}

void ArtifactRenderQueueManager::pauseRendering(int index) {
            if (index >= 0 && index < jobs.size()) {
                jobs[index].status = ArtifactRenderJob::Status::Pending;
                if (jobStatusChanged) jobStatusChanged(index, jobs[index].status);
            }
}

void ArtifactRenderQueueManager::cancelRendering(int index) {
            if (index >= 0 && index < jobs.size()) {
                jobs[index].status = ArtifactRenderJob::Status::Canceled;
                if (jobStatusChanged) jobStatusChanged(index, jobs[index].status);
            }
}

void ArtifactRenderQueueManager::startAllJobs() {
            QSet<QString> reservedOutputs;
            for (int i = 0; i < jobs.size(); ++i) {
                if (jobs[i].status == ArtifactRenderJob::Status::Rendering) {
                    const QString key = outputPathReservationKey(jobs[i]);
                    if (!key.isEmpty()) reservedOutputs.insert(key);
                }
            }
            for (int i = 0; i < jobs.size(); ++i) {
                if (jobs[i].status == ArtifactRenderJob::Status::Pending) {
                    QString resolvedOutput;
                    QString versionError;
                    if (!resolveOutputPath(jobs[i],
                                           jobs[i].autoVersionOutput,
                                           reservedOutputs,
                                           &resolvedOutput,
                                           &versionError)) {
                        markJobFailed(i, QStringLiteral("Output path versioning failed: %1")
                                             .arg(versionError));
                        continue;
                    }
                    if (resolvedOutput != jobs[i].outputPath.trimmed()) {
                        jobs[i].outputPath = resolvedOutput;
                        if (jobUpdated) jobUpdated(i);
                    }
                    const QString outputKey = outputPathReservationKey(jobs[i]);
                    if (!outputKey.isEmpty()) reservedOutputs.insert(outputKey);
                    jobs[i].status = ArtifactRenderJob::Status::Rendering;
                    if (jobStatusChanged) jobStatusChanged(i, jobs[i].status);
                }
            }
}

void ArtifactRenderQueueManager::setJobStatus(int index,  ArtifactRenderJob::Status status) {
            if (index < 0 || index >= jobs.size()) {
                return;
            }
            jobs[index].status = status;
            if (jobStatusChanged) {
                jobStatusChanged(index, jobs[index].status);
            }
}

void ArtifactRenderQueueManager::setJobProgress(int index,  int progress) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].progress = std::clamp(progress, 0, 100);
            if (jobProgressChanged) jobProgressChanged(index, jobs[index].progress);
            if (jobUpdated) jobUpdated(index);
}

void ArtifactRenderQueueManager::setJobCompleted(int index) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].progress = 100;
            jobs[index].status = ArtifactRenderJob::Status::Completed;
            qInfo() << "[EncodeSession][Job] status=completed"
                    << "index=" << index
                    << "output=" << jobs[index].outputPath;
            if (jobProgressChanged) jobProgressChanged(index, jobs[index].progress);
            if (jobStatusChanged) jobStatusChanged(index, jobs[index].status);
            if (jobUpdated) jobUpdated(index);
}

void ArtifactRenderQueueManager::markJobFailed(int index,  const QString& message) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].status = ArtifactRenderJob::Status::Failed;
            jobs[index].progress = 0;  // 失敗時に進捗率をリセット（再実行時に分かりやすくする）
            jobs[index].errorMessage = message;
            qWarning() << "[EncodeSession][Job] status=failed"
                       << "index=" << index
                       << "output=" << jobs[index].outputPath
                       << "format=" << jobs[index].outputFormat
                       << "codec=" << jobs[index].codec
                       << "encoderBackend=" << jobs[index].encoderBackend
                       << "reason=" << message;
            if (jobStatusChanged) jobStatusChanged(index, jobs[index].status);
            if (jobProgressChanged) jobProgressChanged(index, jobs[index].progress);  // 進捗更新も発火
            if (jobUpdated) jobUpdated(index);
}

void ArtifactRenderQueueManager::setJobOutputPath(int index,  const QString& outputPath) {
            if (index < 0 || index >= jobs.size()) return;
            auto& job = jobs[index];
            const QString trimmed = outputPath.trimmed().left(32768);
            job.outputPath = trimmed.isEmpty() ? defaultOutputPathForJob(job) : trimmed;
            if (jobUpdated) jobUpdated(index);
}

bool ArtifactRenderQueueManager::jobFrameRangeAt(int index,  int* startFrame,  int* endFrame) const {
            if (index < 0 || index >= jobs.size()) {
                return false;
            }
            if (startFrame) *startFrame = jobs[index].startFrame;
            if (endFrame) *endFrame = jobs[index].endFrame;
            return true;
}

void ArtifactRenderQueueManager::setJobFrameRange(int index,  int startFrame,  int endFrame) {
            if (index < 0 || index >= jobs.size()) return;
            const int clampedStart = std::max(0, startFrame);
            const int clampedEnd = std::max(clampedStart, endFrame);
            jobs[index].startFrame = clampedStart;
            jobs[index].endFrame = clampedEnd;
            if (jobUpdated) jobUpdated(index);
}

bool ArtifactRenderQueueManager::jobIntegratedRenderEnabledAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return false;
            }
            return jobs[index].integratedRenderEnabled;
}

void ArtifactRenderQueueManager::setJobIntegratedRenderEnabled(int index,  bool enabled) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].integratedRenderEnabled = enabled;
            if (jobUpdated) jobUpdated(index);
}

bool ArtifactRenderQueueManager::jobMultiChannelEnabledAt(int index) const {
            if (index < 0 || index >= jobs.size()) return false;
            return jobs[index].multiChannelExportEnabled;
}

void ArtifactRenderQueueManager::setJobMultiChannelEnabled(int index,  bool enabled) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].multiChannelExportEnabled = enabled;
            if (!enabled) {
                jobs[index].deepExportEnabled = false;
            }
            if (enabled) {
                jobs[index].multiChannelExportChannels =
                    sanitizeMultiChannelExportChannelKeys(
                        jobs[index].multiChannelExportChannels);
            }
            if (jobUpdated) jobUpdated(index);
}

QStringList ArtifactRenderQueueManager::jobMultiChannelChannelsAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return defaultMultiChannelExportChannelKeys();
            }
            return sanitizeMultiChannelExportChannelKeys(
                jobs[index].multiChannelExportChannels);
}

void ArtifactRenderQueueManager::setJobMultiChannelChannels(int index,  const QStringList& channels) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].multiChannelExportChannels =
                sanitizeMultiChannelExportChannelKeys(channels);
            if (jobUpdated) jobUpdated(index);
}

bool ArtifactRenderQueueManager::jobDeepExportEnabledAt(int index) const {
            if (index < 0 || index >= jobs.size()) return false;
            return jobs[index].deepExportEnabled;
}

void ArtifactRenderQueueManager::setJobDeepExportEnabled(int index,  bool enabled) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].deepExportEnabled = enabled;
            if (enabled) {
                jobs[index].multiChannelExportEnabled = true;
                jobs[index].multiChannelExportChannels =
                    sanitizeMultiChannelExportChannelKeys(
                        jobs[index].multiChannelExportChannels);
            }
            if (jobUpdated) jobUpdated(index);
}

int ArtifactRenderQueueManager::jobFramePaddingAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 4;
            return jobs[index].framePadding;
}

void ArtifactRenderQueueManager::setJobFramePadding(int index,  int padding) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].framePadding = std::clamp(padding, 1, 10);
            if (jobUpdated) jobUpdated(index);
}

long long ArtifactRenderQueueManager::jobStartTimeCodeFrameAt(int index) const {
            if (index < 0 || index >= jobs.size()) return -1;
            return jobs[index].startTimeCodeFrame;
}

bool ArtifactRenderQueueManager::jobDropFrameAt(int index) const {
            if (index < 0 || index >= jobs.size()) return false;
            return jobs[index].dropFrame;
}

void ArtifactRenderQueueManager::setJobTimeCode(int index,  long long startTimeCodeFrame,  bool dropFrame) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].startTimeCodeFrame = startTimeCodeFrame < 0 ? -1 : startTimeCodeFrame;
            jobs[index].dropFrame = dropFrame;
            if (jobUpdated) jobUpdated(index);
}

int ArtifactRenderQueueManager::jobBitDepthAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 8;
            return jobs[index].bitDepth;
}

void ArtifactRenderQueueManager::setJobBitDepth(int index,  int bitDepth) {
            if (index < 0 || index >= jobs.size()) return;
            // Only depths exposed by the output dialog are accepted.
            const int clamped = bitDepth == 10 || bitDepth == 12 ||
                bitDepth == 16 || bitDepth == 32 ? bitDepth : 8;
            jobs[index].bitDepth = clamped;
            if (jobUpdated) jobUpdated(index);
}

QString ArtifactRenderQueueManager::jobExrCompressionAt(int index) const {
            if (index < 0 || index >= jobs.size()) return QStringLiteral("zip");
            return jobs[index].exrCompression;
}

void ArtifactRenderQueueManager::setJobExrCompression(int index,  const QString& compression) {
            if (index < 0 || index >= jobs.size()) return;
            // Only the methods the EXR writer accepts; anything else falls back to zip.
            static const QStringList kSupported = {
                QStringLiteral("none"), QStringLiteral("zip"), QStringLiteral("zips"),
                QStringLiteral("piz"), QStringLiteral("pxr24")};
            const QString normalized = compression.trimmed().toLower();
            jobs[index].exrCompression =
                kSupported.contains(normalized) ? normalized : QStringLiteral("zip");
            if (jobUpdated) jobUpdated(index);
}

ArtifactRenderJob::RateControlMode ArtifactRenderQueueManager::jobRateControlModeAt(int index) const {
            if (index < 0 || index >= jobs.size()) return ArtifactRenderJob::RateControlMode::Crf;
            return jobs[index].rateControlMode;
}

void ArtifactRenderQueueManager::setJobRateControlMode(int index,  ArtifactRenderJob::RateControlMode mode) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].rateControlMode = mode == ArtifactRenderJob::RateControlMode::Bitrate
                ? ArtifactRenderJob::RateControlMode::Bitrate
                : ArtifactRenderJob::RateControlMode::Crf;
            if (jobUpdated) jobUpdated(index);
}

int ArtifactRenderQueueManager::jobCrfAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 18;
            return jobs[index].crf;
}

void ArtifactRenderQueueManager::setJobCrf(int index,  int crf) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].crf = std::clamp(crf, 0, 51);
            if (jobUpdated) jobUpdated(index);
}

QString ArtifactRenderQueueManager::jobAlphaStateAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return QStringLiteral("auto");
            }
            return Artifact::alphaStateName(jobs[index].alphaState);
}

void ArtifactRenderQueueManager::setJobAlphaState(int index,  const QString& state) {
            if (index < 0 || index >= jobs.size()) return;
            bool known = false;
            const auto parsed = Artifact::alphaStateFromName(state, &known);
            jobs[index].alphaState = known ? parsed : ArtifactRenderJob::AlphaState::Auto;
            if (jobUpdated) jobUpdated(index);
}

QString ArtifactRenderQueueManager::jobAudioSourcePathAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return {};
            }
            return jobs[index].audioSourcePath;
}

void ArtifactRenderQueueManager::setJobAudioSourcePath(int index,  const QString& path) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].audioSourcePath = path.trimmed().left(32768);
            if (jobUpdated) jobUpdated(index);
}

QString ArtifactRenderQueueManager::jobAudioCodecAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return QStringLiteral("aac");
            }
            return jobs[index].audioCodec;
}

void ArtifactRenderQueueManager::setJobAudioCodec(int index,  const QString& codec) {
            if (index < 0 || index >= jobs.size()) return;
            const QString normalized = codec.trimmed().left(256);
            jobs[index].audioCodec = normalized.isEmpty() ? QStringLiteral("aac") : normalized;
            if (jobUpdated) jobUpdated(index);
}

int ArtifactRenderQueueManager::jobAudioBitrateKbpsAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return 128;
            }
            return jobs[index].audioBitrateKbps;
}

void ArtifactRenderQueueManager::setJobAudioBitrateKbps(int index,  int bitrateKbps) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].audioBitrateKbps = std::clamp(bitrateKbps, 32, 1024);
            if (jobUpdated) jobUpdated(index);
}

QString ArtifactRenderQueueManager::jobAudioChannelModeAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return QStringLiteral("stereo");
            }
            return jobs[index].audioChannelMode;
}

void ArtifactRenderQueueManager::setJobAudioChannelMode(int index,  const QString& mode) {
            if (index < 0 || index >= jobs.size()) return;
            const QString normalized = mode.trimmed().toLower();
            jobs[index].audioChannelMode =
                normalized == QStringLiteral("mono") || normalized == QStringLiteral("5.1")
                    || normalized == QStringLiteral("7.1")
                    || normalized == QStringLiteral("7.1.4")
                    || normalized == QStringLiteral("source")
                ? normalized
                : QStringLiteral("stereo");
            if (jobUpdated) jobUpdated(index);
}

int ArtifactRenderQueueManager::jobAudioSampleRateAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return 48000;
            }
            return jobs[index].audioSampleRate;
}

void ArtifactRenderQueueManager::setJobAudioSampleRate(int index,  int sampleRate) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].audioSampleRate =
                sampleRate == 0 || sampleRate == 48000 || sampleRate == 96000
                ? sampleRate
                : 48000;
            if (jobUpdated) jobUpdated(index);
}

void ArtifactRenderQueueManager::updateJob(int index,  const ArtifactRenderJob& job) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index] = job;
            jobs[index].outputFormat = jobs[index].outputFormat.trimmed().left(256).isEmpty()
                ? QStringLiteral("MP4") : jobs[index].outputFormat.trimmed().left(256);
            jobs[index].jobName = jobs[index].jobName.trimmed().left(256);
            jobs[index].audioSourcePath = jobs[index].audioSourcePath.trimmed().left(32768);
            jobs[index].outputPath = jobs[index].outputPath.trimmed().left(32768);
            jobs[index].codec = jobs[index].codec.trimmed().left(256).isEmpty()
                ? QStringLiteral("H.264") : jobs[index].codec.trimmed().left(256);
            jobs[index].codecProfile = jobs[index].codecProfile.trimmed().left(256);
            jobs[index].audioCodec = jobs[index].audioCodec.trimmed().left(256).isEmpty()
                ? QStringLiteral("aac") : jobs[index].audioCodec.trimmed().left(256);
            const QString audioMode = jobs[index].audioChannelMode.trimmed().toLower();
            jobs[index].audioChannelMode =
                audioMode == QStringLiteral("mono") || audioMode == QStringLiteral("5.1") ||
                        audioMode == QStringLiteral("7.1") || audioMode == QStringLiteral("7.1.4") ||
                        audioMode == QStringLiteral("source")
                    ? audioMode : QStringLiteral("stereo");
            jobs[index].resolutionWidth = std::clamp(jobs[index].resolutionWidth, 16, 16384);
            jobs[index].resolutionHeight = std::clamp(jobs[index].resolutionHeight, 16, 16384);
            jobs[index].frameRate = std::isfinite(jobs[index].frameRate)
                ? std::clamp(jobs[index].frameRate, 1.0, 240.0) : 30.0;
            jobs[index].bitrate = std::clamp(jobs[index].bitrate, 128, 200000);
            jobs[index].audioBitrateKbps = std::clamp(jobs[index].audioBitrateKbps, 32, 1024);
            jobs[index].audioSampleRate =
                jobs[index].audioSampleRate == 0 || jobs[index].audioSampleRate == 48000 ||
                        jobs[index].audioSampleRate == 96000
                    ? jobs[index].audioSampleRate : 48000;
            jobs[index].startFrame = std::max(0, jobs[index].startFrame);
            jobs[index].endFrame = std::max(jobs[index].startFrame, jobs[index].endFrame);
            jobs[index].overlayOffsetX = std::isfinite(jobs[index].overlayOffsetX)
                ? std::clamp(jobs[index].overlayOffsetX, -100000.0f, 100000.0f) : 0.0f;
            jobs[index].overlayOffsetY = std::isfinite(jobs[index].overlayOffsetY)
                ? std::clamp(jobs[index].overlayOffsetY, -100000.0f, 100000.0f) : 0.0f;
            jobs[index].overlayScale = std::isfinite(jobs[index].overlayScale)
                ? std::clamp(jobs[index].overlayScale, 0.05f, 8.0f) : 1.0f;
            jobs[index].overlayRotationDeg = std::isfinite(jobs[index].overlayRotationDeg)
                ? std::clamp(jobs[index].overlayRotationDeg, -360000.0f, 360000.0f) : 0.0f;
            if (jobs[index].outputPath.trimmed().isEmpty()) {
                jobs[index].outputPath = defaultOutputPathForJob(jobs[index]);
            }
            if (jobUpdated) jobUpdated(index);
}

void ArtifactRenderQueueManager::pauseAllJobs() {
            for (int i = 0; i < jobs.size(); ++i) {
                if (jobs[i].status == ArtifactRenderJob::Status::Rendering) {
                    jobs[i].status = ArtifactRenderJob::Status::Pending;
                    if (jobStatusChanged) jobStatusChanged(i, jobs[i].status);
                }
            }
}

void ArtifactRenderQueueManager::cancelAllJobs() {
            for (int i = 0; i < jobs.size(); ++i) {
                if (jobs[i].status == ArtifactRenderJob::Status::Rendering ||
                    jobs[i].status == ArtifactRenderJob::Status::Pending) {
                    jobs[i].status = ArtifactRenderJob::Status::Canceled;
                    if (jobStatusChanged) jobStatusChanged(i, jobs[i].status);
                }
            }
}

ArtifactRenderJob ArtifactRenderQueueManager::getJob(int index) const {
            return index >= 0 && index < jobs.size() ? jobs[index] : ArtifactRenderJob();
}

QString ArtifactRenderQueueManager::jobCompositionNameAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return {};
            }
            return jobs[index].compositionName;
}

QString ArtifactRenderQueueManager::jobNameAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return {};
            }
            const auto& job = jobs[index];
            return job.jobName.isEmpty() ? job.compositionName : job.jobName;
}

void ArtifactRenderQueueManager::setJobName(int index,  const QString& name) {
            if (index < 0 || index >= jobs.size()) {
                return;
            }
            jobs[index].jobName = name.trimmed().left(256);
            if (jobUpdated) jobUpdated(index);
}

int ArtifactRenderQueueManager::jobPriorityAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 0;
            return jobs[index].priority;
}

void ArtifactRenderQueueManager::setJobPriority(int index,  int priority) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].priority = std::clamp(priority, -1000, 1000);
            if (jobUpdated) jobUpdated(index);
}

int ArtifactRenderQueueManager::jobTimeoutMsAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 0;
            return jobs[index].jobTimeoutMs;
}

void ArtifactRenderQueueManager::setJobTimeoutMs(int index,  int timeoutMs) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].jobTimeoutMs = std::clamp(timeoutMs, 0, 7 * 24 * 60 * 60 * 1000);
            if (jobUpdated) jobUpdated(index);
}

int ArtifactRenderQueueManager::jobFrameTimeoutMsAt(int index) const {
            if (index < 0 || index >= jobs.size()) return 0;
            return jobs[index].frameTimeoutMs;
}

void ArtifactRenderQueueManager::setJobFrameTimeoutMs(int index,  int timeoutMs) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].frameTimeoutMs = std::clamp(timeoutMs, 0, 24 * 60 * 60 * 1000);
            if (jobUpdated) jobUpdated(index);
}

QStringList ArtifactRenderQueueManager::jobDependenciesAt(int index) const {
            if (index < 0 || index >= jobs.size()) return {};
            return jobs[index].dependsOn;
}

QString ArtifactRenderQueueManager::jobWorkerPoolAt(int index) const {
            if (index < 0 || index >= jobs.size()) return {};
            return jobs[index].workerPool;
}

void ArtifactRenderQueueManager::setJobWorkerPool(int index,  const QString& pool) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].workerPool = pool.trimmed().left(128);
            if (jobUpdated) jobUpdated(index);
}

QJsonObject ArtifactRenderQueueManager::jobWorkerRequirementsAt(int index) const {
            if (index < 0 || index >= jobs.size()) return {};
            return jobs[index].workerRequirements;
}

void ArtifactRenderQueueManager::setJobWorkerRequirements(int index,  const QJsonObject& requirements) {
            if (index < 0 || index >= jobs.size()) return;
            jobs[index].workerRequirements = requirements;
            if (jobUpdated) jobUpdated(index);
}

void ArtifactRenderQueueManager::setJobDependencies(int index,  const QStringList& dependencies) {
            if (index < 0 || index >= jobs.size()) return;
            QStringList normalized;
            const QString currentName = jobs[index].jobName;
            const auto reaches = [this](const QString& from, const QString& target,
                                        const auto& self, QStringList visiting) -> bool {
                if (from == target) return true;
                if (visiting.contains(from)) return false;
                visiting.append(from);
                for (const auto& candidate : jobs) {
                    if (candidate.jobName == from) {
                        for (const auto& dependency : candidate.dependsOn) {
                            if (self(dependency, target, self, visiting)) return true;
                        }
                    }
                }
                return false;
            };
            for (const auto& dependency : dependencies) {
                const QString name = dependency.trimmed().left(256);
                if (!name.isEmpty() && name != jobs[index].jobName
                    && !normalized.contains(name, Qt::CaseSensitive)) {
                    if (normalized.size() >= 64) break;
                    if (reaches(name, currentName, reaches, QStringList{})) continue;
                    normalized.append(name);
                }
            }
            jobs[index].dependsOn = normalized;
            if (jobUpdated) jobUpdated(index);
}

QString ArtifactRenderQueueManager::jobStatusAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return QStringLiteral("Pending");
            }
            switch (jobs[index].status) {
            case ArtifactRenderJob::Status::Pending: return QStringLiteral("Pending");
            case ArtifactRenderJob::Status::Rendering: return QStringLiteral("Rendering");
            case ArtifactRenderJob::Status::Completed: return QStringLiteral("Completed");
            case ArtifactRenderJob::Status::Failed: return QStringLiteral("Failed");
            case ArtifactRenderJob::Status::Canceled: return QStringLiteral("Canceled");
            default: return QStringLiteral("Pending");
            }
}

QString ArtifactRenderQueueManager::jobOutputPathAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return {};
            }
            return jobs[index].outputPath;
}

int ArtifactRenderQueueManager::jobProgressAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return 0;
            }
            return jobs[index].progress;
}

QString ArtifactRenderQueueManager::jobErrorMessageAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return {};
            }
            return jobs[index].errorMessage;
}

bool ArtifactRenderQueueManager::jobOverlayTransformAt(int index,  float* offsetX,  float* offsetY,  float* scale,  float* rotationDeg) const {
            if (index < 0 || index >= jobs.size()) {
                return false;
            }
            const auto& job = jobs[index];
            if (offsetX) *offsetX = job.overlayOffsetX;
            if (offsetY) *offsetY = job.overlayOffsetY;
            if (scale) *scale = job.overlayScale;
            if (rotationDeg) *rotationDeg = job.overlayRotationDeg;
            return true;
}

void ArtifactRenderQueueManager::setJobOverlayTransform(int index,  float offsetX,  float offsetY,  float scale,  float rotationDeg) {
            if (index < 0 || index >= jobs.size()) {
                return;
            }
            auto& job = jobs[index];
            job.overlayOffsetX = std::isfinite(offsetX)
                ? std::clamp(offsetX, -100000.0f, 100000.0f) : 0.0f;
            job.overlayOffsetY = std::isfinite(offsetY)
                ? std::clamp(offsetY, -100000.0f, 100000.0f) : 0.0f;
            job.overlayScale = std::isfinite(scale)
                ? std::clamp(scale, 0.05f, 8.0f) : 1.0f;
            job.overlayRotationDeg = std::isfinite(rotationDeg)
                ? std::clamp(rotationDeg, -360000.0f, 360000.0f) : 0.0f;
            if (jobUpdated) jobUpdated(index);
}

bool ArtifactRenderQueueManager::resetJobForRerun(int index) {
            if (index < 0 || index >= jobs.size()) {
                return false;
            }
            auto& job = jobs[index];
            const bool wasRenderable = (job.status == ArtifactRenderJob::Status::Completed
                || job.status == ArtifactRenderJob::Status::Failed
                || job.status == ArtifactRenderJob::Status::Canceled);
            
            // Keep the requested path here. The shared resolver applies the
            // job's overwrite/version policy when the rerun actually starts.
            job.status = ArtifactRenderJob::Status::Pending;
            job.progress = 0;
            job.errorMessage.clear();
            if (jobStatusChanged) jobStatusChanged(index, job.status);
            if (jobProgressChanged) jobProgressChanged(index, job.progress);
            if (jobUpdated) jobUpdated(index);
            return wasRenderable;
}

int ArtifactRenderQueueManager::resetCompletedAndFailedJobsForRerun() {
            int changed = 0;
            for (int i = 0; i < jobs.size(); ++i) {
                const auto status = jobs[i].status;
                if (status == ArtifactRenderJob::Status::Completed
                    || status == ArtifactRenderJob::Status::Failed) {
                    resetJobForRerun(i);
                    ++changed;
                }
            }
            return changed;
}

int ArtifactRenderQueueManager::countJobsForComposition(const ArtifactCore::CompositionID& compositionId) const {
            int count = 0;
            for (const auto& job : jobs) {
                if (job.compositionId == compositionId) {
                    ++count;
                }
            }
            return count;
}

bool ArtifactRenderQueueManager::hasJobForComposition(const ArtifactCore::CompositionID& compositionId) const {
            return countJobsForComposition(compositionId) > 0;
}

ArtifactCore::CompositionID ArtifactRenderQueueManager::jobCompositionIdAt(int index) const {
            if (index < 0 || index >= jobs.size()) {
                return ArtifactCore::CompositionID::Nil();
            }
            return jobs[index].compositionId;
}

void ArtifactRenderQueueManager::removeJobsForComposition(const ArtifactCore::CompositionID& compositionId) {
            for (int i = jobs.size() - 1; i >= 0; --i) {
                if (jobs[i].compositionId == compositionId) {
                    jobs.removeAt(i);
                    if (jobRemoved) {
                        jobRemoved(i);
                    }
                }
            }
            if (jobs.isEmpty() && allJobsRemoved) {
                allJobsRemoved();
            }
}

int ArtifactRenderQueueManager::jobCount() const {
            return jobs.size();
}

int ArtifactRenderQueueManager::getTotalProgress() const {
            if (jobs.isEmpty()) return 0;

            int totalProgress = 0;
            int activeJobs = 0;

            for (const ArtifactRenderJob& job : jobs) {
                if (job.status == ArtifactRenderJob::Status::Rendering || job.status == ArtifactRenderJob::Status::Completed) {
                    totalProgress += job.progress;
                    activeJobs++;
                }
            }

            return activeJobs > 0 ? totalProgress / activeJobs : 0;
}

QJsonArray renderQueueServiceToJson(QObject* owner) {
  auto* service = qobject_cast<ArtifactRenderQueueService*>(owner);
  return service ? service->toJson() : QJsonArray();
}
void renderQueueServiceFromJson(QObject* owner, const QJsonArray& jobs) {
  if (auto* service = qobject_cast<ArtifactRenderQueueService*>(owner)) {
    service->fromJson(jobs);
  }
}

} // namespace Artifact
