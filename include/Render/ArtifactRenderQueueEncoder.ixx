module;

#include <QImage>
#include <QString>
#include <QStringList>

#include <memory>

export module Artifact.Render.Queue.Encoder;

import Artifact.Render.Queue.Job;
import Image.ImageF32x4_RGBA;

export namespace Artifact {

class IVideoEncodeBackend {
public:
    virtual ~IVideoEncodeBackend() = default;
    virtual bool open(const ArtifactRenderJob& job, QString* errorMessage) = 0;
    virtual bool addFrame(const QImage& frame, int frameIndex, QString* errorMessage) = 0;
    virtual bool supportsFloatFrames() const { return false; }
    virtual bool addFloatFrame(
        const ArtifactCore::ImageF32x4_RGBA& frame, int frameIndex,
        QString* errorMessage) {
        (void)frame;
        (void)frameIndex;
        if (errorMessage) {
            *errorMessage = QStringLiteral("The selected video backend does not accept float frames");
        }
        return false;
    }
    virtual bool close(QString* errorMessage) = 0;
    // True when addFrame() may be called from a dedicated encode thread.
    // Backends that own thread-affine Qt objects (for example QProcess) must
    // keep the default false so the caller stays on the consumer thread.
    virtual bool encodeOnWorkerThread() const { return false; }
};

struct SequenceVideoOutputOptions {
    QString encoderName;
    QString pixelFormat;
    QString profile;
    QString preset;
    int bitrateKbps = 0;
    int gopSize = 0;
    int threadCount = 0;
};

QString normalizeVideoEncodeBackendName(const QString& backend);
QString normalizeRenderBackend(const QString& backend);
QString deriveContainerFromJob(const ArtifactRenderJob& job);
QString defaultOutputPathForJob(const ArtifactRenderJob& job);
bool isImageSequenceContainer(const QString& format);
QString sequenceExtension(const QString& format, const QString& codec);
bool isVideoContainer(const QString& format);
bool isAudioContainer(const QString& format);

// Compressed audio-only container -> audio codec name understood by
// FFmpegAudioEncoder::encodeAudio. Empty for WAV (PCM flavour comes from
// job.codec) and for non-audio containers.
QString audioCodecForContainer(const QString& format);
QString normalizeCodecName(const QString& codec);
// True when the resolved FFmpeg pixel format stores luma/chroma samples.
bool videoOutputUsesYuv(const ArtifactRenderJob& job);

// Alpha contract helpers. The canonical names are stable enough to be used
// in job JSON, service APIs and UI item data.
QString alphaStateName(ArtifactRenderJob::AlphaState state);
ArtifactRenderJob::AlphaState alphaStateFromName(const QString& name, bool* ok = nullptr);
bool alphaStateCarriesAlpha(ArtifactRenderJob::AlphaState state);
ArtifactRenderJob::AlphaState effectiveAlphaStateForJob(const ArtifactRenderJob& job);
// Single source of truth for the encoder pixel format. Video backends and the
// PNG-sequence-to-video fallback must pick the same format for a given job.
QString ffmpegPixelFormatForJob(const ArtifactRenderJob& job);
// True when the container/codec pair is capable of carrying an alpha channel.
bool outputFormatCarriesAlpha(const ArtifactRenderJob& job);
// Builds software FFmpeg output options for the external-renderer image-sequence
// bridge from the same job defaults used by the regular Render Queue encoder.
bool sequenceVideoOutputOptionsForJob(
    const ArtifactRenderJob& job,
    SequenceVideoOutputOptions* options,
    QStringList* formatArguments,
    QString* errorMessage);

std::unique_ptr<IVideoEncodeBackend> createVideoEncodeBackend(
    const ArtifactRenderJob& job,
    QString* backendName,
    QString* errorMessage);

}
