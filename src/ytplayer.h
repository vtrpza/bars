#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTimer>

class QJsonValue;
class QJsonObject;

// mpv interaction over its JSON IPC socket. QtCore + QtNetwork + youtubeurl.h
// only: never includes Backend, StructurePlan or GUI headers.
class YtPlayer : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString trackUrl READ trackUrl NOTIFY trackUrlChanged)
    Q_PROPERTY(QString playbackState READ playbackState NOTIFY playbackStateChanged)
    Q_PROPERTY(int positionMs READ positionMs NOTIFY positionChanged)
    Q_PROPERTY(int durationMs READ durationMs NOTIFY durationChanged)
    Q_PROPERTY(int volume READ volume NOTIFY volumeChanged)
    Q_PROPERTY(bool loopEnabled READ loopEnabled NOTIFY loopEnabledChanged)
    Q_PROPERTY(QString playerError READ playerError NOTIFY playerErrorChanged)

public:
    explicit YtPlayer(QObject *parent = nullptr);
    ~YtPlayer() override;

    QString trackUrl() const { return m_trackUrl; }
    QString playbackState() const { return m_playbackState; }
    int positionMs() const { return m_positionMs; }
    int durationMs() const { return m_durationMs; }
    int volume() const { return m_volume; }
    bool loopEnabled() const { return m_loopEnabled; }
    QString playerError() const { return m_playerError; }

    Q_INVOKABLE bool playUrl(const QString &url);
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void stopTrack();
    Q_INVOKABLE void setTrackUrl(const QString &url);
    Q_INVOKABLE void seekToMs(int ms);
    Q_INVOKABLE void setVolumePercent(int percent);
    Q_INVOKABLE void setLoopEnabled(bool enabled);
    Q_INVOKABLE void clearError();

signals:
    void trackUrlChanged();
    void playbackStateChanged();
    void positionChanged();
    void durationChanged();
    void volumeChanged();
    void loopEnabledChanged();
    void playerErrorChanged();

private:
    void setState(const QString &state);
    void setPosition(int ms);
    void setDuration(int ms);
    void setVolume(int volume);
    void setLoop(bool enabled);
    void setError(const QString &error);
    void setTrackUrlValue(const QString &url);

    bool spawnPlayer(const QString &mpvPath, const QString &ytdlpPath);
    QString makeSocketPath();
    void attemptConnect();
    void onConnected();
    void onReadyRead();
    void handleIpcLine(const QByteArray &line);
    void handleCommandReply(const QJsonValue &requestId, const QString &error);
    void handleEvent(const QByteArray &line, const QJsonValue &event);
    void handlePropertyChange(const QJsonValue &id, const QJsonValue &data);
    void handleEndFile(const QString &reason);
    void handleIdleActive(bool idleActive);
    void promoteFromLoading();
    void handleProcessGone();
    void handleHandshakeTimeout();
    void handleTrackError();
    void handleStartError();
    void handleEofRule();

    void resetProcess();
    void sendJson(const QJsonObject &object);
    void sendObserve();
    void sendPauseCommand(bool pause);
    void sendVolumeCommand();
    void sendLoopCommand();
    void sendLoadfileCommand(const QString &url);
    void sendSeekCommand(int ms);
    void sendStopCommand();
    void writeSocketLine(const QByteArray &line);
    bool isConnected() const;
    void appendStderr(QProcess *process);
    void warnFailure(const QString &message);

    QString m_playbackState = QStringLiteral("idle");
    QString m_trackUrl;
    int m_positionMs = 0;
    int m_durationMs = -1;
    int m_volume = 100;
    bool m_loopEnabled = false;
    QString m_playerError;

    QProcess *m_process = nullptr;
    QLocalSocket *m_socket = nullptr;
    QTimer *m_connectTimer = nullptr;
    QElapsedTimer m_handshakeClock;
    QString m_socketPath;
    QByteArray m_ipcBuffer;
    QByteArray m_stderrDiagnostics;
    int m_connectTimeoutMs = 3000;
    bool m_connecting = false;
    bool m_shuttingDown = false;
    bool m_loadAccepted = false;
    bool m_observedPause = false;
    bool m_eofReached = false;
    bool m_hasPendingLoad = false;
    QString m_pendingLoadUrl;
    int m_nextRequestId = 1;
    QHash<int, QString> m_pendingCommands;
};
