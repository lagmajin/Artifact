module;
#include <cstdint>
#include <functional>


#include <wobjectdefs.h>
#include <QObject>
#include <QImage>
#include <QString>
export module Artifact.Playback.Engine;

export import Artifact.Playback.AudioDiagnostics;

 import Frame.Position;
 import Frame.Rate;
 import Frame.Range;
 import Artifact.Playback.Types;
 import Artifact.Composition.Abstract;
 import Playback.State;
 import Artifact.Composition.InOutPoints;

W_REGISTER_ARGTYPE(QImage)

export namespace Artifact {

using namespace ArtifactCore;

/// 再生スレッドエンジン
/// 専用スレッドで高精度な再生制御を行う
class ArtifactPlaybackEngine : public QObject {
    W_OBJECT(ArtifactPlaybackEngine)
private:
    class Impl;
    Impl* impl_;

public:
    explicit ArtifactPlaybackEngine(QObject* parent = nullptr);
    ~ArtifactPlaybackEngine();

    // 設定
    void setFrameRate(const FrameRate& rate);
    FrameRate frameRate() const;

    void setFrameRange(const FrameRange& range);
    FrameRange frameRange() const;

    void setPlaybackSpeed(float speed);  // 1.0=通常，0.5=半速，2.0=倍速，-1.0=逆再生
    float playbackSpeed() const;

    void setLooping(bool loop);
    bool isLooping() const;

    void setPingPong(bool enabled);
    bool isPingPong() const;

    void setPlaybackSkipMode(PlaybackSkipMode mode);
    PlaybackSkipMode playbackSkipMode() const;

    // Presentation feedback from the owning PlaybackService. Sequential
    // transport waits for this acknowledgement when a renderer is present.
    void recordPresentedFrame(int64_t frame);

    // 再生制御
    void play();
    void pause();
    void stop();
    void waitForStop();
    void togglePlayPause();

    // フレームナビゲーション
    void goToFrame(const FramePosition& position);
    void goToNextFrame();
    void goToPreviousFrame();
    void goToStartFrame();
    void goToEndFrame();

    // マーカー/チャプター移動
    void goToNextMarker();
    void goToPreviousMarker();
    void goToNextChapter();
    void goToPreviousChapter();

    // 状態取得
    bool isPlaying() const;
    bool isPaused() const;
    bool isStopped() const;

    FramePosition currentFrame() const;
    void setCurrentFrame(const FramePosition& position);
    QImage renderPreviewFrame(const FramePosition& position);

    // In/Out Points
    void setInOutPoints(ArtifactInOutPoints* inOutPoints);
    ArtifactInOutPoints* inOutPoints() const;

    // オーディオクロック同期
    void setAudioClockProvider(const std::function<double()>& provider);

    void setAudioMasterVolume(float volume);
    float audioMasterVolume() const;
    void setAudioMasterMuted(bool muted);
    bool audioMasterMuted() const;
    ArtifactPlaybackAudioDiagnostics audioDiagnostics() const;
    void setAudioOutputDeviceName(const QString& deviceName);
    QString audioOutputDeviceName() const;

    // コンプポジション設定
    void setComposition(ArtifactCompositionPtr composition);
    ArtifactCompositionPtr composition() const;

public: // signals
    void frameChanged(const FramePosition& position, const QImage& frame)
        W_SIGNAL(frameChanged, position, frame);
    void playbackStateChanged(PlaybackState state)
        W_SIGNAL(playbackStateChanged, state);
    void playbackSpeedChanged(float speed);
    void loopingChanged(bool loop);
    void frameRangeChanged(const FrameRange& range);
    void droppedFrameDetected(int64_t count)
        W_SIGNAL(droppedFrameDetected, count);
    void audioLevelChanged(float leftRms, float rightRms, float leftPeak, float rightPeak)
        W_SIGNAL(audioLevelChanged, leftRms, rightRms, leftPeak, rightPeak);
};

} // namespace Artifact
