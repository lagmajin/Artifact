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
import Artifact.Render.Queue.Encoder;
import Core.Defaults;
import Application.AppSettings;
import Core.Parallel;
import Frame.Position;




import Artifact.Render.Queue.Job;
import Core.Diagnostics.ProjectDiagnostic;
import Artifact.Project.Manager;
import Artifact.Project.Items;
import Image.Cryptomatte.Pixel;
import Audio.Segment;
import Artifact.Render.IRenderer;
import Image.ExportOptions;
import Artifact.Layers.Model3D;
import Memory.SharedPtr;
import Artifact.Render.Queue.Service.Impl;

namespace Artifact
{
    // Frame-level diagnostics stay behind a dedicated category, but the
    // threshold is debug so a render that never starts or stalls is visible
    // in the log by default. Silence with
    // QT_LOGGING_RULES="artifact.render.queue.frames.debug=false".
    Q_LOGGING_CATEGORY(renderQueueFrameLog,
                       "artifact.render.queue.frames",
                       QtDebugMsg)

    namespace {
        // Mirrors MeshRenderer::Impl::MaxSceneLights. The offline pass reports
        // the drop once instead of letting extra lights vanish silently.

        const std::array<std::uint8_t, 256>& srgbToBt709ByteLut() {
            static const std::array<std::uint8_t, 256> lookup = [] {
                std::array<std::uint8_t, 256> values{};
                for (std::size_t code = 0; code < values.size(); ++code) {
                    const double srgb = static_cast<double>(code) / 255.0;
                    const double linear = srgb <= 0.04045
                        ? srgb / 12.92
                        : std::pow((srgb + 0.055) / 1.055, 2.4);
                    const double bt709 = linear < 0.018
                        ? 4.5 * linear
                        : 1.099 * std::pow(linear, 0.45) - 0.099;
                    values[code] = static_cast<std::uint8_t>(
                        std::clamp(bt709, 0.0, 1.0) * 255.0 + 0.5);
                }
                return values;
            }();
            return lookup;
        }

        bool convertSrgbFrameToBt709InPlace(QImage& frame) {
            if (frame.isNull()) {
                return false;
            }
            if (frame.format() != QImage::Format_RGBA8888) {
                frame = frame.convertToFormat(QImage::Format_RGBA8888);
                if (frame.isNull()) {
                    return false;
                }
            }

            const auto& lookup = srgbToBt709ByteLut();
            for (int y = 0; y < frame.height(); ++y) {
                auto* row = frame.scanLine(y);
                for (int x = 0; x < frame.width(); ++x) {
                    auto* pixel = row + static_cast<std::size_t>(x) * 4u;
                    pixel[0] = lookup[pixel[0]];
                    pixel[1] = lookup[pixel[1]];
                    pixel[2] = lookup[pixel[2]];
                }
            }
            return true;
        }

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


        struct EffectiveRenderFrameRange {
            int startFrame = 0;
            int endFrame = 100;

            int count() const {
                return std::max(0, endFrame - startFrame);
            }
        };


        bool ffmpegExeSupportsEncoder(const QString& ffmpegPath, const QString& encoderName)
        {
            if (ffmpegPath.trimmed().isEmpty() || encoderName.trimmed().isEmpty()) {
                return false;
            }

            QProcess probe;
            probe.setProcessChannelMode(QProcess::MergedChannels);
            probe.start(ffmpegPath, {QStringLiteral("-hide_banner"), QStringLiteral("-encoders")});
            if (!probe.waitForFinished(5000)) {
                probe.kill();
                probe.waitForFinished(1000);
                return false;
            }
            const QString output = QString::fromUtf8(probe.readAllStandardOutput());
            return output.contains(encoderName, Qt::CaseInsensitive);
        }

        QString deriveIntegratedVideoTempPath(const QString& finalOutputPath)
        {
            const QFileInfo info(finalOutputPath);
            const QString suffix = info.suffix().isEmpty() ? QStringLiteral("mp4") : info.suffix();
            const QString baseName = info.completeBaseName().isEmpty()
                ? QStringLiteral("render")
                : info.completeBaseName();
            return info.dir().filePath(QStringLiteral("%1.__video_tmp__.%2").arg(baseName, suffix));
        }

        QString deriveStagedVideoOutputPath(const QString& targetPath)
        {
            const QFileInfo info(targetPath);
            QString stagedName =
                info.completeBaseName() + QStringLiteral(".partial-") +
                QUuid::createUuid().toString(QUuid::WithoutBraces);
            if (!info.suffix().isEmpty()) {
                stagedName += QLatin1Char('.') + info.suffix();
            }
            return info.dir().filePath(stagedName);
        }

        bool promoteStagedVideoOutput(const QString& stagedPath,
                                      const QString& finalPath,
                                      const bool autoVersionOutput,
                                      QString* errorMessage)
        {
            const QFileInfo stagedInfo(stagedPath);
            if (!stagedInfo.isFile() || stagedInfo.size() <= 0) {
                if (errorMessage) {
                    *errorMessage = QStringLiteral(
                        "The encoder did not produce a non-empty staged video file.");
                }
                return false;
            }

            QString backupPath;
            if (QFileInfo::exists(finalPath)) {
                if (autoVersionOutput) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral(
                            "The output path became occupied while encoding; the existing file was preserved.");
                    }
                    return false;
                }
                if (!QFileInfo(finalPath).isFile()) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral(
                            "The output path exists but is not a regular file.");
                    }
                    return false;
                }
                backupPath = finalPath + QStringLiteral(".backup-") +
                    QUuid::createUuid().toString(QUuid::WithoutBraces);
                QFile existingOutput(finalPath);
                if (!existingOutput.rename(backupPath)) {
                    if (errorMessage) {
                        *errorMessage = QStringLiteral(
                            "Could not preserve the existing output before replacement.");
                    }
                    return false;
                }
            }

            QFile stagedOutput(stagedPath);
            if (!stagedOutput.rename(finalPath)) {
                QString restoreFailure;
                if (!backupPath.isEmpty()) {
                    QFile backupOutput(backupPath);
                    if (!backupOutput.rename(finalPath)) {
                        restoreFailure = QStringLiteral(
                            " The previous output remains at %1.").arg(backupPath);
                    }
                }
                if (errorMessage) {
                    *errorMessage = QStringLiteral(
                        "Could not move the completed encode to its output path.%1")
                        .arg(restoreFailure);
                }
                return false;
            }
            if (!backupPath.isEmpty() && !QFile::remove(backupPath)) {
                qWarning() << "[RenderQueue] Completed output but could not remove backup"
                           << backupPath;
            }
            return true;
        }

        void removeStagedVideoOutput(const QString& path, const char* context)
        {
            if (path.isEmpty()) {
                return;
            }
            if (!QFile::remove(path) && QFileInfo::exists(path)) {
                qWarning() << "[RenderQueue] Could not remove staged video output"
                           << "context=" << context
                           << "path=" << path;
            }
        }

        QString deriveIntegratedAudioTempPath(const QString& finalOutputPath)
        {
            const QFileInfo info(finalOutputPath);
            const QString baseName = info.completeBaseName().isEmpty()
                ? QStringLiteral("render")
                : info.completeBaseName();
            return info.dir().filePath(QStringLiteral("%1.__audio_tmp__.wav").arg(baseName));
        }

        // Intermediate WAV for an audio-only deliverable that will be transcoded
        // to a compressed container (mp3/flac/ogg/m4a).
        QString deriveAudioOnlyTempPath(const QString& finalOutputPath)
        {
            const QFileInfo info(finalOutputPath);
            const QString baseName = info.completeBaseName().isEmpty()
                ? QStringLiteral("audio")
                : info.completeBaseName();
            return info.dir().filePath(QStringLiteral("%1.__audio_encode_tmp__.wav").arg(baseName));
        }

        EffectiveRenderFrameRange effectiveRenderRangeForComposition(
            const ArtifactCompositionPtr& composition)
        {
            if (!composition) {
                return {};
            }
            const auto totalRange = composition->frameRange();
            if (totalRange.duration() <= 0) {
                return {};
            }
            return {
                static_cast<int>(std::max<int64_t>(0, totalRange.start())),
                static_cast<int>(std::max<int64_t>(
                    std::max<int64_t>(0, totalRange.start() + 1),
                    totalRange.end()))
            };
        }

        bool writeAudioSegmentAsWav(const QString& filePath,
                                    const ArtifactCore::AudioSegment& segment,
                                    QString* errorMessage,
                                    int bitDepth = 16)
        {
            const int channels = std::max(1, segment.channelCount());
            const int frameCount = segment.frameCount();
            const int sampleRate = std::max(1, segment.sampleRate);
            if (frameCount <= 0 || sampleRate <= 0 || segment.channelData.isEmpty()) {
                if (errorMessage) *errorMessage = QStringLiteral("Audio segment is empty");
                return false;
            }

            QFile file(filePath);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                if (errorMessage) *errorMessage = QStringLiteral("Failed to open audio temp file: %1").arg(filePath);
                return false;
            }

            if (bitDepth != 16 && bitDepth != 24) {
                if (errorMessage) *errorMessage = QStringLiteral("Unsupported WAV bit depth");
                return false;
            }
            const quint32 bytesPerSample = static_cast<quint32>(bitDepth / 8);
            const quint32 dataBytes = static_cast<quint32>(frameCount) * static_cast<quint32>(channels) * bytesPerSample;
            const quint32 riffSize = 36u + dataBytes;

            QDataStream out(&file);
            out.setByteOrder(QDataStream::LittleEndian);

            auto writeTag = [&](const char* tag) {
                if (out.writeRawData(tag, 4) != 4) {
                    return false;
                }
                return true;
            };

            if (!writeTag("RIFF")) return false;
            out << riffSize;
            if (!writeTag("WAVE")) return false;
            if (!writeTag("fmt ")) return false;
            out << quint32(16);
            out << quint16(1);
            out << quint16(channels);
            out << quint32(sampleRate);
            out << quint32(sampleRate * channels * bytesPerSample);
            out << quint16(channels * bytesPerSample);
            out << quint16(bitDepth);
            if (!writeTag("data")) return false;
            out << dataBytes;

            for (int i = 0; i < frameCount; ++i) {
                for (int ch = 0; ch < channels; ++ch) {
                    const float sample = (ch < segment.channelData.size() && i < segment.channelData[ch].size())
                        ? segment.channelData[ch][i]
                        : 0.0f;
                    const float safeSample = std::isfinite(sample) ? sample : 0.0f;
                    const float clamped = std::clamp(safeSample, -1.0f, 1.0f);
                    if (bitDepth == 24) {
                        const qint32 pcm = static_cast<qint32>(std::lround(clamped * 8388607.0f));
                        out << static_cast<quint8>(pcm & 0xff);
                        out << static_cast<quint8>((pcm >> 8) & 0xff);
                        out << static_cast<quint8>((pcm >> 16) & 0xff);
                    } else {
                        const qint16 pcm = static_cast<qint16>(std::lround(clamped * 32767.0f));
                        out << pcm;
                    }
                }
            }

            return out.status() == QDataStream::Ok;
        }

        bool exportCompositionAudioToWav(const ArtifactCompositionPtr& composition,
                                         int startFrame,
                                         int endFrame,
                                         const QString& wavPath,
                                         QString* errorMessage,
                                         int bitDepth = 16)
        {
            if (!composition) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition is null");
                return false;
            }
            if (!composition->hasAudio()) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition has no audio");
                return false;
            }

            const double fps = composition->frameRate().framerate() > 0.0
                ? composition->frameRate().framerate()
                : 30.0;
            const int frameCount = std::max(1, endFrame - startFrame);
            const int sampleRate = 48000;
            qint64 tailSamples = 0;
            if (const auto mixer = composition->getAudioMixer()) {
                tailSamples = std::max<qint64>(0, mixer->graphTailSamples());
            }
            const qint64 baseSamples = static_cast<qint64>(std::ceil(
                (static_cast<double>(frameCount) / fps) * sampleRate));
            const qint64 requestedSamples = baseSamples + tailSamples;
            if (requestedSamples <= 0 || requestedSamples > std::numeric_limits<int>::max()) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio range is too large");
                return false;
            }

            ArtifactCore::AudioSegment segment;
            if (!composition->getAudio(segment, ArtifactCore::FramePosition(startFrame),
                                       static_cast<int>(requestedSamples), sampleRate)) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio extraction failed");
                return false;
            }

            if (segment.channelCount() == 0) {
                if (errorMessage) *errorMessage = QStringLiteral("Composition audio segment is empty");
                return false;
            }

            return writeAudioSegmentAsWav(wavPath, segment, errorMessage, bitDepth);
        }




        // Samples a rendered frame for the classic straight/premultiplied
        // mismatch signals. Fully transparent pixels that still carry colour
        // are the main source of fringes after resampling; on partial-coverage
        // pixels, premultiplied RGB can never exceed alpha, while straight RGB
        // normally does.





        void appendCompositionMismatchWarnings(const ArtifactRenderJob& job,
                                                const ArtifactCompositionPtr& composition,
                                                const QString& compId,
                                                ArtifactCore::DiagnosticResult& result);

        void appendTemplateLockDiagnostics(const ArtifactCompositionPtr& composition,
                                            const QString& compId,
                                            ArtifactCore::DiagnosticResult& result);
    }

    namespace {





        QStringList sanitizeMultiChannelExportChannelKeys(
            const QStringList& requestedChannels);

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






        quint32 cryptomatteMurmurHash(const QString& value)
        {
            // The render pass and manifest must use precisely the same
            // 32-bit MurmurHash payload. Keep the conversion owned by the Core
            // Cryptomatte contract instead of maintaining a local variant.
            return ArtifactCore::Image::Cryptomatte::CryptoSample::nameToId(value);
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





        QImage makeMultiChannelPreview(
            const ArtifactCore::MultiChannelImage& image, const QSize& previewSize)
        {
            if (image.isEmpty() || previewSize.isEmpty()) return {};
            const auto red = image.getChannel(ArtifactCore::ChannelType::Red);
            const auto green = image.getChannel(ArtifactCore::ChannelType::Green);
            const auto blue = image.getChannel(ArtifactCore::ChannelType::Blue);
            const auto fallbackTypes = image.channelTypes();
            ArtifactCore::SharedPtr<const ArtifactCore::VideoChannel> fallback;
            if (!fallbackTypes.empty()) {
                fallback = image.getChannel(fallbackTypes.front());
            }
            if ((!red || !green || !blue) && !fallback) return {};

            QImage preview(previewSize, QImage::Format_RGBA8888);
            const auto channelData = [](const auto& channel) -> const float* {
                return channel && channel->data() ? channel->data() : nullptr;
            };
            const float* redData = channelData(red);
            const float* greenData = channelData(green);
            const float* blueData = channelData(blue);
            const float* fallbackData = channelData(fallback);
            const size_t redSize = red ? red->size() : 0u;
            const size_t greenSize = green ? green->size() : 0u;
            const size_t blueSize = blue ? blue->size() : 0u;
            const size_t fallbackSize = fallback ? fallback->size() : 0u;
            const int previewHeight = preview.height();
            const int previewWidth = preview.width();
            const int sourceWidth = image.width();
            const int sourceHeight = image.height();
            const auto buildPreviewRow = [&](int y) {
                auto* dst = preview.scanLine(y);
                const int sourceY = static_cast<int>(
                    static_cast<std::int64_t>(y) * sourceHeight / previewHeight);
                for (int x = 0; x < previewWidth; ++x) {
                    const int sourceX = static_cast<int>(
                        static_cast<std::int64_t>(x) * sourceWidth / previewWidth);
                    const size_t pixel = static_cast<size_t>(sourceY) *
                                         static_cast<size_t>(sourceWidth) +
                                         static_cast<size_t>(sourceX);
                    const auto sample = [pixel](const float* data, size_t size) {
                        return data && size > pixel ? data[pixel] : 0.0f;
                    };
                    const float gray = sample(fallbackData, fallbackSize);
                    const auto toByte = [](float value) {
                        return static_cast<uint8_t>(
                            std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
                    };
                    const size_t byteIndex = static_cast<size_t>(x) * 4u;
                    dst[byteIndex + 0] = toByte(red ? sample(redData, redSize) : gray);
                    dst[byteIndex + 1] = toByte(green ? sample(greenData, greenSize) : gray);
                    dst[byteIndex + 2] = toByte(blue ? sample(blueData, blueSize) : gray);
                    dst[byteIndex + 3] = 255;
                }
            };
            ArtifactCore::Parallel::ForPixels(
                0, previewHeight, previewWidth, previewHeight,
                buildPreviewRow);
            return preview;
        }

    }
    // Select a storage type the chosen image-sequence format can represent.
    // DPX uses unsigned integer samples for 10/12/16-bit output; EXR/TIFF retain
    // their existing HALF/FLOAT behavior for 16/32-bit output.













    // Resolve output collisions once, at the job-start boundary. Sequence paths
    // are checked against their generated frame names before any frame is written.


    // レンダリングキューマネージャクラス

    namespace {



    }


    W_OBJECT_IMPL(ArtifactRenderQueueService)



    ArtifactRenderQueueService::ArtifactRenderQueueService(QObject* parent /*= nullptr*/)
        : QObject(parent), impl_(new Impl) {
        impl_->owner_ = this;
        auto* as = ArtifactCore::ArtifactAppSettings::instance();
        impl_->farmEnabled_ = as->farmEnabled();
        impl_->farmWorkerCount_ = as->farmWorkerCount();
        impl_->farmRetryPolicy_.maxAttempts = as->farmRetryMaxAttempts();
        impl_->farmRetryPolicy_.initialBackoffMs = as->farmRetryInitialBackoffMs();
        impl_->farmRetryPolicy_.maxBackoffMs = as->farmRetryMaxBackoffMs();
        impl_->farmRpcPort_ = as->farmRpcPort();
        impl_->farmAllowRemote_ = as->farmAllowRemote();
        impl_->loadPersistentQueue();
    }

    ArtifactRenderQueueService::~ArtifactRenderQueueService() {
        impl_->persistQueueState();
        delete impl_;
    }

    ArtifactRenderQueueService* ArtifactRenderQueueService::instance()
    {
        static ArtifactRenderQueueService service;
        return &service;
    }

    void ArtifactRenderQueueService::addRenderQueue() {
        ArtifactCompositionPtr currentComposition;
        currentComposition = ArtifactProjectManager::getInstance().currentComposition();
        if (currentComposition) {
            const auto compositionName = currentComposition->settings().compositionName().toQString();
            addRenderQueueForComposition(currentComposition->id(), compositionName);
            return;
        }

        ArtifactRenderJob job;
        job.compositionId = ArtifactCore::CompositionID::Nil();
        job.compositionName = "New Render Job";
        job.status = ArtifactRenderJob::Status::Pending;
        job.outputPath.clear();
        job.outputFormat = "MP4";
        job.codec = "H.264";
        job.codecProfile.clear();
        job.resolutionWidth = kDefaultWidth;
        job.resolutionHeight = kDefaultHeight;
        job.frameRate = kDefaultFrameRate;
        job.bitrate = kDefaultBitrate;
        job.startFrame = 0;
        job.endFrame = 100;
        job.outputPath = defaultOutputPathForJob(job);

        impl_->queueManager.addJob(job);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::addRenderQueueForComposition(const ArtifactCore::CompositionID& compositionId, const QString& compositionName)
    {
        ArtifactRenderJob job;
        job.compositionId = compositionId;
        job.compositionName = compositionName.trimmed().isEmpty() ? QStringLiteral("Composition") : compositionName.trimmed();
        job.status = ArtifactRenderJob::Status::Pending;
        job.outputPath.clear();
        job.outputFormat = "MP4";
        job.codec = "H.264";
        job.codecProfile.clear();
        job.resolutionWidth = kDefaultWidth;
        job.resolutionHeight = kDefaultHeight;
        job.frameRate = kDefaultFrameRate;
        job.bitrate = 8000;
        job.startFrame = 0;
        job.endFrame = 100;
        job.outputPath = defaultOutputPathForJob(job);

        const auto found = ArtifactProjectManager::getInstance().findComposition(compositionId);
        if (found.success) {
            if (const auto comp = found.ptr.lock()) {
                const auto totalRange = comp->frameRange();
                const auto effectiveRange = effectiveRenderRangeForComposition(comp);
                job.startFrame = std::max(0, effectiveRange.startFrame);
                job.endFrame = std::max(job.startFrame + 1, effectiveRange.endFrame);
                job.frameRate = comp->frameRate().framerate();
                // Carry the composition's TimeCode so the render output gets a tmcd
                // track without the user re-entering it per job.
                job.startTimeCodeFrame = comp->startTimeCode().frame();
                job.dropFrame = comp->frameRate().hasDropframe();
                const QSize size = comp->effectiveCompositionSize();
                if (size.width() > 0 && size.height() > 0) {
                    job.resolutionWidth = size.width();
                    job.resolutionHeight = size.height();
                }
                if (totalRange.duration() <= 0 && effectiveRange.count() <= 0) {
                    job.startFrame = 0;
                    job.endFrame = 100;
                }
                // 音声ありコンポジションは音声統合レンダーをデフォルトで有効化
                if (comp->hasAudio()) {
                    job.integratedRenderEnabled = true;
                }
            }
        }

        impl_->queueManager.addJob(job);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::addRenderQueueWithPreset(
        const ArtifactCore::CompositionID& compositionId,
        const QString& compositionName,
        const QString& presetId)
    {
        ArtifactRenderJob job;
        job.compositionId = compositionId;
        job.compositionName = compositionName.trimmed().isEmpty() ? QStringLiteral("Composition") : compositionName.trimmed();
        job.status = ArtifactRenderJob::Status::Pending;
        job.outputPath.clear();
        job.outputFormat = "MP4";
        job.codec = "H.264";
        job.codecProfile.clear();
        job.resolutionWidth = kDefaultWidth;
        job.resolutionHeight = kDefaultHeight;
        job.frameRate = kDefaultFrameRate;
        job.bitrate = kDefaultBitrate;
        job.startFrame = 0;
        job.endFrame = 100;
        job.outputPath = defaultOutputPathForJob(job);

        // プリセットを適用
        const auto* preset = ArtifactRenderFormatPresetManager::instance().findPresetById(presetId);
        if (preset) {
            job.outputFormat = preset->container;
            job.codec = preset->codec;
            job.codecProfile = preset->codecProfile;
            if (preset->isImageSequence) {
                job.outputPath = defaultOutputPathForJob(job);
            } else if (preset->isAnimatedImage) {
                job.outputPath = defaultOutputPathForJob(job);
            } else {
                job.outputPath = defaultOutputPathForJob(job);
            }
        }
        if (job.outputPath.trimmed().isEmpty()) {
            job.outputPath = defaultOutputPathForJob(job);
        }

        const auto found = ArtifactProjectManager::getInstance().findComposition(compositionId);
        if (found.success) {
            if (const auto comp = found.ptr.lock()) {
                const auto totalRange = comp->frameRange();
                const auto effectiveRange = effectiveRenderRangeForComposition(comp);
                job.startFrame = std::max(0, effectiveRange.startFrame);
                job.endFrame = std::max(job.startFrame + 1, effectiveRange.endFrame);
                job.frameRate = comp->frameRate().framerate();
                // Carry the composition's TimeCode so the render output gets a tmcd
                // track without the user re-entering it per job.
                job.startTimeCodeFrame = comp->startTimeCode().frame();
                job.dropFrame = comp->frameRate().hasDropframe();
                const QSize size = comp->effectiveCompositionSize();
                if (size.width() > 0 && size.height() > 0) {
                    job.resolutionWidth = size.width();
                    job.resolutionHeight = size.height();
                }
                if (totalRange.duration() <= 0 && effectiveRange.count() <= 0) {
                    job.startFrame = 0;
                    job.endFrame = 100;
                }
                // 音声ありコンポジションは音声統合レンダーをデフォルトで有効化
                if (comp->hasAudio()) {
                    job.integratedRenderEnabled = true;
                }
            }
        }

        impl_->queueManager.addJob(job);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::addMultipleRenderQueuesForComposition(
        const ArtifactCore::CompositionID& compositionId,
        const QString& compositionName,
        const QVector<QString>& presetIds)
    {
        for (const auto& presetId : presetIds) {
            addRenderQueueWithPreset(compositionId, compositionName, presetId);
        }
    }

    void ArtifactRenderQueueService::removeRenderQueue() {
        const int count = impl_->queueManager.jobCount();
        if (count <= 0) {
            return;
        }
        impl_->queueManager.removeJob(count - 1);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::removeRenderQueueAt(int index) {
        if (index < 0 || index >= impl_->queueManager.jobCount()) {
            return;
        }
        impl_->queueManager.removeJob(index);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::removeRenderQueuesAt(const QList<int>& indices) {
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount()) {
                uniqueIndices.insert(index);
            }
        }
        for (auto it = uniqueIndices.rbegin(); it != uniqueIndices.rend(); ++it) {
            impl_->queueManager.removeJob(*it);
        }
        if (!uniqueIndices.empty()) impl_->syncCoreQueueModel();
        return static_cast<int>(uniqueIndices.size());
    }

    void ArtifactRenderQueueService::duplicateRenderQueueAt(int index)
    {
        const int count = impl_->queueManager.jobCount();
        if (index < 0 || index >= count) {
            return;
        }
        const ArtifactRenderJob source = impl_->queueManager.getJob(index);
        ArtifactRenderJob copy = source;
        copy.status = ArtifactRenderJob::Status::Pending;
        copy.progress = 0;
        copy.errorMessage.clear();
        if (!copy.compositionName.trimmed().isEmpty()) {
            copy.compositionName += QStringLiteral(" Copy");
        }

        impl_->queueManager.addJob(copy);
        // 複製ジョブの進捗率 0% を即座に UI に反映
        const int newIndex = impl_->queueManager.jobCount() - 1;
        if (impl_->jobProgressChanged) {
            impl_->jobProgressChanged(newIndex, 0);
        }
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::moveRenderQueue(int fromIndex, int toIndex)
    {
        const int count = impl_->queueManager.jobCount();
        if (fromIndex < 0 || fromIndex >= count || toIndex < 0 || toIndex >= count || fromIndex == toIndex) {
            return;
        }
        impl_->queueManager.moveJob(fromIndex, toIndex);
        impl_->syncCoreQueueModel();
    }

    void ArtifactRenderQueueService::startRenderQueueAt(int index)
    {
        startRenderQueuesAt(QList<int>{index});
    }

    int ArtifactRenderQueueService::startRenderQueuesAt(const QList<int>& indices) {
        if (impl_->isRendering_.load(std::memory_order_acquire)) {
            impl_->publishLogNotice(QStringLiteral(
                "Render is already in progress; start request ignored."));
            return 0;
        }
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount()) {
                uniqueIndices.insert(index);
            }
        }

        // A selected job cannot complete while an unfinished dependency is
        // excluded from the run. Include the transitive dependency closure,
        // while leaving already completed jobs untouched.
        bool dependenciesAdded = true;
        while (dependenciesAdded) {
            dependenciesAdded = false;
            for (const int index : std::vector<int>(uniqueIndices.begin(), uniqueIndices.end())) {
                const auto job = impl_->queueManager.getJob(index);
                for (const QString& dependency : job.dependsOn) {
                    for (int candidate = 0;
                         candidate < impl_->queueManager.jobCount(); ++candidate) {
                        const auto dependencyJob = impl_->queueManager.getJob(candidate);
                        if (dependencyJob.jobName != dependency ||
                            dependencyJob.status == ArtifactRenderJob::Status::Completed ||
                            dependencyJob.status == ArtifactRenderJob::Status::Failed ||
                            dependencyJob.status == ArtifactRenderJob::Status::Canceled) {
                            continue;
                        }
                        if (uniqueIndices.insert(candidate).second) {
                            dependenciesAdded = true;
                        }
                        break;
                    }
                }
            }
        }

        // Detect cycles in the pending dependency closure before starting any
        // job.  Otherwise iteration order could start a parent before the
        // cycle is discovered by the worker scheduler.
        std::map<int, int> dependencyVisitState;
        std::vector<int> dependencyPath;
        std::set<int> cyclicIndices;
        const auto findDependencyIndex = [&](const QString& dependencyName) {
            for (int candidate = 0;
                 candidate < impl_->queueManager.jobCount(); ++candidate) {
                if (impl_->queueManager.getJob(candidate).jobName == dependencyName) {
                    return candidate;
                }
            }
            return -1;
        };
        const auto visitDependency = [&](int index, auto&& self) -> void {
            dependencyVisitState[index] = 1;
            dependencyPath.push_back(index);
            const auto job = impl_->queueManager.getJob(index);
            for (const QString& dependencyName : job.dependsOn) {
                const int dependencyIndex = findDependencyIndex(dependencyName);
                if (dependencyIndex < 0 || !uniqueIndices.contains(dependencyIndex) ||
                    impl_->queueManager.getJob(dependencyIndex).status != ArtifactRenderJob::Status::Pending) {
                    continue;
                }
                const int dependencyState = dependencyVisitState[dependencyIndex];
                if (dependencyState == 0) {
                    self(dependencyIndex, self);
                } else if (dependencyState == 1) {
                    const auto cycleStart = std::find(
                        dependencyPath.begin(), dependencyPath.end(), dependencyIndex);
                    if (cycleStart != dependencyPath.end()) {
                        cyclicIndices.insert(cycleStart, dependencyPath.end());
                    }
                }
            }
            dependencyPath.pop_back();
            dependencyVisitState[index] = 2;
        };
        for (const int index : uniqueIndices) {
            if (impl_->queueManager.getJob(index).status == ArtifactRenderJob::Status::Pending &&
                dependencyVisitState[index] == 0) {
                visitDependency(index, visitDependency);
            }
        }

        int started = 0;
        bool changed = false;
        QSet<QString> reservedOutputPaths;
        for (int candidate = 0;
             candidate < impl_->queueManager.jobCount(); ++candidate) {
            const auto queued = impl_->queueManager.getJob(candidate);
            if (queued.status == ArtifactRenderJob::Status::Rendering) {
                const QString key = outputPathReservationKey(queued);
                if (!key.isEmpty()) reservedOutputPaths.insert(key);
            }
        }
        for (const int index : uniqueIndices) {
            const auto currentJob = impl_->queueManager.getJob(index);
            if (currentJob.status != ArtifactRenderJob::Status::Pending) {
                continue;
            }
            if (cyclicIndices.contains(index)) {
                impl_->queueManager.markJobFailed(
                    index, QStringLiteral("Dependency cycle detected"));
                changed = true;
                continue;
            }

            QStringList dependencyErrors;
            for (const QString& dependencyName : currentJob.dependsOn) {
                const int dependencyIndex = findDependencyIndex(dependencyName);
                if (dependencyIndex < 0) {
                    dependencyErrors.append(
                        QStringLiteral("Missing dependency: %1").arg(dependencyName));
                    continue;
                }
                const auto dependencyJob = impl_->queueManager.getJob(dependencyIndex);
                if (dependencyJob.status == ArtifactRenderJob::Status::Failed ||
                    dependencyJob.status == ArtifactRenderJob::Status::Canceled) {
                    dependencyErrors.append(
                        QStringLiteral("Dependency '%1' is %2")
                            .arg(dependencyName)
                            .arg(dependencyJob.status == ArtifactRenderJob::Status::Failed
                                     ? QStringLiteral("failed")
                                     : QStringLiteral("canceled")));
                }
            }
            if (!dependencyErrors.isEmpty()) {
                impl_->queueManager.markJobFailed(
                    index,
                    QStringLiteral("Dependency validation failed: %1")
                        .arg(dependencyErrors.join(QStringLiteral("; "))));
                changed = true;
                continue;
            }

            const auto selectiveJob = impl_->queueManager.getJob(index);
            QString resolvedOutput;
            QString versionError;
            if (!resolveOutputPath(selectiveJob,
                                   selectiveJob.autoVersionOutput,
                                   reservedOutputPaths,
                                   &resolvedOutput,
                                   &versionError)) {
                impl_->queueManager.markJobFailed(
                    index, QStringLiteral("Output path versioning failed: %1")
                               .arg(versionError));
                changed = true;
                continue;
            }
            if (resolvedOutput != selectiveJob.outputPath.trimmed()) {
                impl_->queueManager.setJobOutputPath(index, resolvedOutput);
            }

            const auto preflight = preflightRenderQueueAt(index);
            if (preflight.hasErrors()) {
                impl_->queueManager.markJobFailed(index, summarizePreflightDiagnostics(preflight));
                changed = true;
                continue;
            }
            impl_->queueManager.startRendering(index);
            ArtifactRenderJob resolvedJob = selectiveJob;
            resolvedJob.outputPath = resolvedOutput;
            const QString outputKey = outputPathReservationKey(resolvedJob);
            if (!outputKey.isEmpty()) reservedOutputPaths.insert(outputKey);
            impl_->selectiveJobIndices_.insert(index);
            ++started;
            changed = true;
        }
        if (changed) {
            impl_->selectiveRun_ = started > 0;
            impl_->syncCoreQueueModel();
            if (started > 0) {
                impl_->shutdownRequested_.store(false, std::memory_order_release);
                startAllJobs();
            }
        }
        return started;
    }

    void ArtifactRenderQueueService::pauseRenderQueueAt(int index)
    {
        if (index < 0 || index >= impl_->queueManager.jobCount()) {
            return;
        }
        impl_->queueManager.pauseRendering(index);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::pauseRenderQueuesAt(const QList<int>& indices) {
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount())
                uniqueIndices.insert(index);
        }
        int changed = 0;
        for (const int index : uniqueIndices) {
            if (impl_->queueManager.getJob(index).status == ArtifactRenderJob::Status::Rendering) {
                impl_->queueManager.pauseRendering(index);
                ++changed;
            }
        }
        if (changed > 0) impl_->syncCoreQueueModel();
        return changed;
    }

    int ArtifactRenderQueueService::resumeRenderQueuesAt(const QList<int>& indices) {
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount())
                uniqueIndices.insert(index);
        }
        int changed = 0;
        for (const int index : uniqueIndices) {
            if (impl_->queueManager.getJob(index).status == ArtifactRenderJob::Status::Pending) {
                impl_->queueManager.startRendering(index);
                ++changed;
            }
        }
        if (changed > 0) impl_->syncCoreQueueModel();
        return changed;
    }

    void ArtifactRenderQueueService::cancelRenderQueueAt(int index)
    {
        if (index < 0 || index >= impl_->queueManager.jobCount()) {
            return;
        }
        impl_->queueManager.cancelRendering(index);
        impl_->syncCoreQueueModel();
    }

    int ArtifactRenderQueueService::cancelRenderQueuesAt(const QList<int>& indices) {
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount())
                uniqueIndices.insert(index);
        }
        int changed = 0;
        for (const int index : uniqueIndices) {
            const auto status = impl_->queueManager.getJob(index).status;
            if (status == ArtifactRenderJob::Status::Pending
                || status == ArtifactRenderJob::Status::Rendering) {
                impl_->queueManager.cancelRendering(index);
                ++changed;
            }
        }
        if (changed > 0) impl_->syncCoreQueueModel();
        return changed;
    }

    void ArtifactRenderQueueService::removeAllRenderQueues() {
        impl_->queueManager.removeAllJobs();
        impl_->syncCoreQueueModel();
        impl_->persistQueueState();
    }

    void ArtifactRenderQueueService::removeRenderQueuesForComposition(const ArtifactCore::CompositionID& compositionId)
    {
        impl_->queueManager.removeJobsForComposition(compositionId);
        impl_->syncCoreQueueModel();
    }

    bool ArtifactRenderQueueService::hasRenderQueueForComposition(const ArtifactCore::CompositionID& compositionId) const
    {
        return impl_->queueManager.hasJobForComposition(compositionId);
    }

    int ArtifactRenderQueueService::renderQueueCountForComposition(const ArtifactCore::CompositionID& compositionId) const
    {
        return impl_->queueManager.countJobsForComposition(compositionId);
    }













































































    int ArtifactRenderQueueService::resetRenderQueuesAt(const QList<int>& indices) {
        std::set<int> uniqueIndices;
        for (const int index : indices) {
            if (index >= 0 && index < impl_->queueManager.jobCount())
                uniqueIndices.insert(index);
        }
        int changed = 0;
        for (const int index : uniqueIndices) {
            const auto status = impl_->queueManager.getJob(index).status;
            if (status == ArtifactRenderJob::Status::Completed
                || status == ArtifactRenderJob::Status::Failed) {
                if (impl_->queueManager.resetJobForRerun(index)) ++changed;
            }
        }
        if (changed > 0) impl_->syncCoreQueueModel();
        return changed;
    }

    QList<ArtifactRenderQueueService::FailedFrameInfo> ArtifactRenderQueueService::detectFailedFrames(int jobIndex) const
    {
        const int count = impl_->queueManager.jobCount();
        if (jobIndex < 0 || jobIndex >= count) {
            return {};
        }
        
        const auto job = impl_->queueManager.getJob(jobIndex);
        ArtifactRenderQueueManager::FailedFrameDetector detector;
        const auto failedFrames = detector.detectFailedFrames(jobIndex, job);
        
        // 変換
        QList<FailedFrameInfo> result;
        for (const auto& ff : failedFrames) {
            result.append(FailedFrameInfo{ff.jobId, ff.frameNumber, ff.errorMessage, ff.timestamp});
        }
        return result;
    }

    int ArtifactRenderQueueService::rerenderFailedFrames(int jobIndex, const QList<int>& frameNumbers)
    {
        const int count = impl_->queueManager.jobCount();
        if (jobIndex < 0 || jobIndex >= count || frameNumbers.isEmpty()) {
            return 0;
        }

        auto job = impl_->queueManager.getJob(jobIndex);
        QList<int> frames;
        for (const int frame : frameNumbers) {
            if (frame >= job.startFrame && frame < job.endFrame && !frames.contains(frame)) {
                frames.append(frame);
            }
        }
        if (frames.isEmpty()) return 0;
        std::sort(frames.begin(), frames.end());

        QList<QPair<int, int>> ranges;
        int rangeStart = frames.front();
        int rangeEnd = rangeStart + 1;
        for (int i = 1; i < frames.size(); ++i) {
            if (frames[i] <= rangeEnd) {
                rangeEnd = frames[i] + 1;
            } else {
                ranges.append(qMakePair(rangeStart, rangeEnd));
                rangeStart = frames[i];
                rangeEnd = rangeStart + 1;
            }
        }
        ranges.append(qMakePair(rangeStart, rangeEnd));

        job.frameRangeMode = ArtifactRenderJob::FrameRangeMode::SelectedFrames;
        job.selectedFrameRanges = ranges;
        job.status = ArtifactRenderJob::Status::Pending;
        job.progress = 0;
        job.errorMessage.clear();
        impl_->queueManager.updateJob(jobIndex, job);
        impl_->syncCoreQueueModel();

        return frames.size();
    }

    int ArtifactRenderQueueService::rerenderAllDetectedFailedFrames(int jobIndex)
    {
        const auto failedFrames = detectFailedFrames(jobIndex);
        if (failedFrames.isEmpty()) {
            return 0;
        }

        QList<int> frameNumbers;
        frameNumbers.reserve(failedFrames.size());
        for (const auto& failed : failedFrames) {
            frameNumbers.append(failed.frameNumber);
        }
        return rerenderFailedFrames(jobIndex, frameNumbers);
    }









    // シグナルセッターメソッド




































    // -- Phase 4: RPC Server --















}
