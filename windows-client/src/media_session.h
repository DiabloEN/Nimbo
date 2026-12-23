#pragma once
#include "voice_events.h"
#include "screen_ink.h"
#include <QThread>
#include <QMap>
#include <QSet>
#include <mutex>
#include <atomic>
#include <memory>

class MediaWorker;
class WindowShareSource;
class MediaSession final : public VoiceEvents {
    Q_OBJECT
public:
    explicit MediaSession(QObject* parent = nullptr);
    ~MediaSession() override;
    void start(const MediaOptions& options);
    void stop();
    void moveRoom(QString url,QString token,bool annotations);
    void setMuted(bool muted);
    void selectAudioDevice(bool input,const QByteArray& id);
    void muteStreamPlayback(QString peer,bool mute);
    void setVolume(QString identity,int percent);
    void setBlur(bool on,int radius);
    void setProcessing(bool noise,bool echo,bool agc,QString engine);
    void setVideoHeight(int height);
    void setVisibleScreens(QSet<QString> peers);
    void setScreenAudio(bool enabled);
    void setMusic(const QString& url,const QString& token,const QCapturableWindow& window,bool listen,int volume);
    void setMusicProcess(const QString& url,const QString& token,quint32 pid,const QString& executable,bool listen,int volume);
    void setMusicVolume(int volume);
    void setMusicStream(const QString& identity);
    int activeMusicResources() const;
    double receivedMusicRms() const;
    double mixedMusicRms() const;
    void sendInk(QString host,QJsonObject command);
signals:
    void sentVideoHeightChanged(bool share,int height);
    void voiceControlHint();
    void screenViewersChanged(const QJsonObject& viewers);
    void roomMoved();
    void inkSession(QString host,QString session,bool allowed);
    void localInkChanged(ScreenInk::Strokes strokes);
public:
    void changeVideo(bool share, int mode, const QByteArray& cameraId, const QString& screenName, const QCapturableWindow& window,
                     std::shared_ptr<const WindowShareSource> windowIdentity={});
private:
    friend class MediaWorker;
    friend class NativeDesktopTests;
    QObject* workerContext() const;
    int activeEncoderQueues() const;
    int activeScreenAudioResources() const;
    quint64 audibleTestBlocks() const;
    void setTestOutputFailures(int attempts);
    void setTestInputUnavailable(bool unavailable);
    bool testInputRecoveryPending() const;
    QByteArray testOpenInputId() const;
    std::atomic<quint64> audibleBlocks_{0};
    void postFrame(const QString& member,bool screen,const QImage& frame);
    std::mutex previewMutex_;
    QMap<QPair<QString,bool>,QImage> pendingPreviews_;
    QThread thread_;
    MediaWorker* worker_;
};
