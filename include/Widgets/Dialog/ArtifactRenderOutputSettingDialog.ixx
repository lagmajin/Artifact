module;
#include <utility>
#include <QDialog>
#include <QString>
#include <QStringList>
#include <wobjectdefs.h>
export module Artifact.Widget.Dialog.RenderOutputSetting;

export namespace Artifact
{

 class ArtifactRenderOutputSettingDialog :public QDialog
 {
  W_OBJECT(ArtifactRenderOutputSettingDialog)
 private:
  class Impl;
  Impl* impl_;
 protected:
 public:
  explicit ArtifactRenderOutputSettingDialog(QWidget* parent = nullptr);
  ~ArtifactRenderOutputSettingDialog();
  void setOutputPath(const QString& path);
  [[nodiscard]] QString outputPath() const;
  void setOutputFormat(const QString& format);
  [[nodiscard]] QString outputFormat() const;
  void setCodec(const QString& codec);
  [[nodiscard]] QString codec() const;
  void setCodecProfile(const QString& profile);
  [[nodiscard]] QString codecProfile() const;
  void setEncoderBackend(const QString& backend);
  [[nodiscard]] QString encoderBackend() const;
  void setRenderBackend(const QString& backend);
  [[nodiscard]] QString renderBackend() const;
  // Alpha contract: auto / opaque / straight / premultiplied / alpha-only.
  void setAlphaState(const QString& state);
  [[nodiscard]] QString alphaState() const;
  void setMultiChannelEnabled(bool enabled);
  [[nodiscard]] bool multiChannelEnabled() const;
  void setMultiChannelChannels(const QStringList& channels);
  [[nodiscard]] QStringList multiChannelChannels() const;
  void setDeepExportEnabled(bool enabled);
  [[nodiscard]] bool deepExportEnabled() const;
  void setFramePadding(int digits);
  [[nodiscard]] int framePadding() const;
  void setBitDepth(int bits);
  [[nodiscard]] int bitDepth() const;
  void setExrCompression(const QString& compression);
  [[nodiscard]] QString exrCompression() const;
  // Start Timecode written into the container's tmcd track. A negative frame means
  // "do not embed a Timecode". fps is used for the 29.97 / 59.94 nominal rate.
  void setStartTimeCodeFrame(long long frame, double fps);
  [[nodiscard]] long long startTimeCodeFrame(double fps) const;
  void setDropFrameEnabled(bool enabled);
  [[nodiscard]] bool dropFrameEnabled() const;
  void setResolution(int width, int height);
  [[nodiscard]] int outputWidth() const;
  [[nodiscard]] int outputHeight() const;
  void setCompositionFrameRate(double fps);
  [[nodiscard]] double compositionFrameRate() const;
  void setFrameRate(double fps);
  [[nodiscard]] double frameRate() const;
  void setEstimatedFrameCount(int frameCount);
  void setBitrateKbps(int bitrateKbps);
  [[nodiscard]] int bitrateKbps() const;
  // Rate control: "crf" keeps constant quality and ignores bitrate, "bitrate"
  // makes the Bitrate field authoritative. crf is 0-51, lower is higher quality.
  void setRateControlMode(const QString& mode);
  [[nodiscard]] QString rateControlMode() const;
  void setCrf(int crf);
  [[nodiscard]] int crf() const;
  void setIncludeAudio(bool include);
  [[nodiscard]] bool includeAudio() const;
  void setAudioCodec(const QString& codec);
  [[nodiscard]] QString audioCodec() const;
  void setAudioBitrateKbps(int bitrateKbps);
  [[nodiscard]] int audioBitrateKbps() const;
  void setAudioChannelMode(const QString& mode);
  [[nodiscard]] QString audioChannelMode() const;
  void setAudioSampleRate(int sampleRate);
  [[nodiscard]] int audioSampleRate() const;
  void setAudioSourcePath(const QString& path);
  [[nodiscard]] QString audioSourcePath() const;
  void setPreflightSummary(const QString& summary);
  void setPreflightDetails(const QStringList& details);
 };

};
