#include "ytplayer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QStandardPaths>
#include <atomic>
#include <algorithm>

#ifdef Q_OS_LINUX
#include <csignal>
#include <sys/prctl.h>
#endif

#include "youtubeurl.h"

namespace {

int nextSocketCounter() {
    static std::atomic<int> counter{1};
    return counter.fetch_add(1);
}

QString resolveBinary(const char *envVar, const char *defaultName) {
    QString value = qEnvironmentVariable(envVar);
    if (value.isEmpty())
        value = QString::fromLatin1(defaultName);
    if (value.contains(QLatin1Char('/'))) {
        const QFileInfo info(value);
        if (info.exists() && info.isFile() && info.isExecutable())
            return info.absoluteFilePath();
        return QString();
    }
    return QStandardPaths::findExecutable(value);
}

int connectTimeoutMs() {
    if (!qEnvironmentVariableIsSet("BARS_MPV_CONNECT_TIMEOUT_MS"))
        return 3000;
    bool ok = false;
    const int value = qEnvironmentVariable("BARS_MPV_CONNECT_TIMEOUT_MS").toInt(&ok);
    return ok && value > 0 ? value : 3000;
}

} // namespace

YtPlayer::YtPlayer(QObject *parent) : QObject(parent) {
    m_connectTimer = new QTimer(this);
    m_connectTimer->setInterval(50);
    connect(m_connectTimer, &QTimer::timeout, this, &YtPlayer::attemptConnect);
}

YtPlayer::~YtPlayer() {
    m_shuttingDown = true;
    if (m_connectTimer)
        m_connectTimer->stop();
    if (m_socket) {
        m_socket->disconnect(this);
        if (m_socket->state() == QLocalSocket::ConnectedState) {
            QJsonObject object;
            QJsonArray command;
            command.append(QStringLiteral("quit"));
            object.insert(QStringLiteral("command"), command);
            const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
            m_socket->write(line);
            m_socket->flush();
        }
        m_socket->disconnectFromServer();
        m_socket->close();
    }
    if (m_process) {
        m_process->disconnect(this);
        if (m_process->state() != QProcess::NotRunning) {
            m_process->terminate();
            if (!m_process->waitForFinished(300)) {
                m_process->kill();
                m_process->waitForFinished(1000);
            }
        }
    }
    if (!m_socketPath.isEmpty())
        QFile::remove(m_socketPath);
}

void YtPlayer::setState(const QString &state) {
    if (m_playbackState == state)
        return;
    m_playbackState = state;
    emit playbackStateChanged();
}

void YtPlayer::setPosition(int ms) {
    if (m_positionMs == ms)
        return;
    m_positionMs = ms;
    emit positionChanged();
}

void YtPlayer::setDuration(int ms) {
    if (m_durationMs == ms)
        return;
    m_durationMs = ms;
    emit durationChanged();
}

void YtPlayer::setVolume(int volume) {
    if (m_volume == volume)
        return;
    m_volume = volume;
    emit volumeChanged();
}

void YtPlayer::setLoop(bool enabled) {
    if (m_loopEnabled == enabled)
        return;
    m_loopEnabled = enabled;
    emit loopEnabledChanged();
}

void YtPlayer::setError(const QString &error) {
    if (m_playerError == error)
        return;
    m_playerError = error;
    emit playerErrorChanged();
}

void YtPlayer::setTrackUrlValue(const QString &url) {
    if (m_trackUrl == url)
        return;
    m_trackUrl = url;
    emit trackUrlChanged();
}

bool YtPlayer::isConnected() const {
    return m_socket && m_socket->state() == QLocalSocket::ConnectedState;
}

void YtPlayer::writeSocketLine(const QByteArray &line) {
    if (!m_socket || m_socket->state() != QLocalSocket::ConnectedState)
        return;
    m_socket->write(line);
    m_socket->flush();
}

void YtPlayer::sendJson(const QJsonObject &object) {
    writeSocketLine(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
}

void YtPlayer::sendObserve() {
    static const char *names[] = {"time-pos", "duration", "pause", "idle-active", "eof-reached", "volume"};
    for (int id = 1; id <= 6; ++id) {
        QJsonObject object;
        QJsonArray command;
        command.append(QStringLiteral("observe_property"));
        command.append(id);
        command.append(QString::fromLatin1(names[id - 1]));
        object.insert(QStringLiteral("command"), command);
        sendJson(object);
    }
}

namespace {

QByteArray commandObject(const QJsonArray &command, int requestId, bool includeRequestId) {
    QJsonObject object;
    object.insert(QStringLiteral("command"), command);
    if (includeRequestId)
        object.insert(QStringLiteral("request_id"), requestId);
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}

} // namespace

void YtPlayer::sendPauseCommand(bool pause) {
    if (!isConnected())
        return;
    const int id = m_nextRequestId++;
    QJsonArray command;
    command.append(QStringLiteral("set_property"));
    command.append(QStringLiteral("pause"));
    command.append(pause);
    m_pendingCommands.insert(id, QStringLiteral("set_property"));
    writeSocketLine(commandObject(command, id, true));
}

void YtPlayer::sendVolumeCommand() {
    if (!isConnected())
        return;
    const int id = m_nextRequestId++;
    QJsonArray command;
    command.append(QStringLiteral("set_property"));
    command.append(QStringLiteral("volume"));
    command.append(m_volume);
    m_pendingCommands.insert(id, QStringLiteral("set_property"));
    writeSocketLine(commandObject(command, id, true));
}

void YtPlayer::sendLoopCommand() {
    if (!isConnected())
        return;
    const int id = m_nextRequestId++;
    QJsonArray command;
    command.append(QStringLiteral("set_property"));
    command.append(QStringLiteral("loop-file"));
    command.append(m_loopEnabled ? QStringLiteral("inf") : QStringLiteral("no"));
    m_pendingCommands.insert(id, QStringLiteral("set_property"));
    writeSocketLine(commandObject(command, id, true));
}

void YtPlayer::sendLoadfileCommand(const QString &url) {
    if (!isConnected())
        return;
    const int id = m_nextRequestId++;
    QJsonArray command;
    command.append(QStringLiteral("loadfile"));
    command.append(url);
    command.append(QStringLiteral("replace"));
    m_pendingCommands.insert(id, QStringLiteral("loadfile"));
    writeSocketLine(commandObject(command, id, true));
    // mpv's pause property is global and persists across loadfile replace. Clear
    // it so a new URL submitted while paused actually plays (and matches state).
    sendPauseCommand(false);
}

void YtPlayer::sendSeekCommand(int ms) {
    if (!isConnected())
        return;
    const int id = m_nextRequestId++;
    const double seconds = qRound(static_cast<double>(ms) / 1000.0 * 1000.0) / 1000.0;
    QJsonArray command;
    command.append(QStringLiteral("seek"));
    command.append(seconds);
    command.append(QStringLiteral("absolute+exact"));
    m_pendingCommands.insert(id, QStringLiteral("seek"));
    writeSocketLine(commandObject(command, id, true));
}

void YtPlayer::sendStopCommand() {
    if (!isConnected())
        return;
    const int id = m_nextRequestId++;
    QJsonArray command;
    command.append(QStringLiteral("stop"));
    m_pendingCommands.insert(id, QStringLiteral("stop"));
    writeSocketLine(commandObject(command, id, true));
}

QString YtPlayer::makeSocketPath() {
    const QString suffix = QStringLiteral("/bars-mpv-%1-%2.sock")
                               .arg(QCoreApplication::applicationPid())
                               .arg(nextSocketCounter());
    QString base = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (base.isEmpty() || !QFileInfo(base).isDir())
        base = QDir::tempPath();
    QString candidate = base + suffix;
    if (candidate.toUtf8().size() > 100) {
        candidate = QDir::tempPath() + suffix;
        if (candidate.toUtf8().size() > 100)
            candidate = QStringLiteral("/tmp") + suffix;
    }
    return candidate;
}

bool YtPlayer::spawnPlayer(const QString &mpvPath, const QString &ytdlpPath) {
    m_socketPath = makeSocketPath();
    QFile::remove(m_socketPath);

    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(m_process, &QProcess::readyReadStandardError, this, [this] {
        if (m_process)
            appendStderr(m_process);
    });
    connect(m_process, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
        if (m_shuttingDown)
            return;
        handleProcessGone();
    });
#ifdef Q_OS_LINUX
    m_process->setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
#endif

    const QStringList args = {
        mpvPath,
        QStringLiteral("--no-config"),
        QStringLiteral("--no-video"),
        QStringLiteral("--no-terminal"),
        QStringLiteral("--msg-level=all=warn"),
        QStringLiteral("--idle=yes"),
        QStringLiteral("--force-window=no"),
        QStringLiteral("--audio-display=no"),
        QStringLiteral("--ytdl-format=bestaudio"),
        QStringLiteral("--script-opts=ytdl_hook-ytdl_path=") + ytdlpPath,
        QStringLiteral("--input-ipc-server=") + m_socketPath,
        QStringLiteral("--volume=") + QString::number(m_volume),
        QStringLiteral("--loop-file=") + (m_loopEnabled ? QStringLiteral("inf") : QStringLiteral("no")),
        QStringLiteral("--pause=no"),
    };
    m_process->start(mpvPath, args.mid(1));
    if (!m_process->waitForStarted(1500)) {
        appendStderr(m_process);
        warnFailure(tr("Could not start the audio player."));
        resetProcess();
        return false;
    }

    m_connecting = true;
    m_handshakeClock.restart();
    m_connectTimeoutMs = connectTimeoutMs();
    m_connectTimer->start();
    attemptConnect();
    return true;
}

void YtPlayer::attemptConnect() {
    if (!m_connecting || m_shuttingDown)
        return;
    if (!m_process || m_process->state() == QProcess::NotRunning) {
        handleProcessGone();
        return;
    }
    if (m_handshakeClock.elapsed() >= m_connectTimeoutMs) {
        handleHandshakeTimeout();
        return;
    }
    if (!m_socket) {
        m_socket = new QLocalSocket(this);
        connect(m_socket, &QLocalSocket::connected, this, &YtPlayer::onConnected);
        connect(m_socket, &QLocalSocket::readyRead, this, &YtPlayer::onReadyRead);
        connect(m_socket, &QLocalSocket::disconnected, this, [this] {
            if (m_shuttingDown || !m_socket)
                return;
            const bool wasConnecting = m_connecting;
            if (wasConnecting) {
                // Handshake failures are handled by timeout/process exit.
                return;
            }
            if (m_playbackState == QLatin1String("loading")
                || m_playbackState == QLatin1String("playing")
                || m_playbackState == QLatin1String("paused")) {
                handleProcessGone();
            }
        });
    }
    if (m_socket->state() == QLocalSocket::UnconnectedState)
        m_socket->connectToServer(m_socketPath);
}

void YtPlayer::onConnected() {
    if (!m_socket)
        return;
    m_connecting = false;
    m_connectTimer->stop();
    m_ipcBuffer.clear();
    sendObserve();
    sendLoopCommand();
    sendVolumeCommand();
    if (m_hasPendingLoad) {
        const QString url = m_pendingLoadUrl;
        m_hasPendingLoad = false;
        m_pendingLoadUrl.clear();
        sendLoadfileCommand(url);
    }
}

void YtPlayer::appendStderr(QProcess *process) {
    if (!process)
        return;
    m_stderrDiagnostics.append(process->readAllStandardError());
    if (m_stderrDiagnostics.size() > 4096)
        m_stderrDiagnostics = m_stderrDiagnostics.right(4096);
}

void YtPlayer::warnFailure(const QString &message) {
    qWarning().noquote() << message << QString::fromUtf8(m_stderrDiagnostics);
}

void YtPlayer::onReadyRead() {
    if (!m_socket)
        return;
    m_ipcBuffer.append(m_socket->readAll());
    int newline = m_ipcBuffer.indexOf('\n');
    while (newline >= 0) {
        QByteArray line = m_ipcBuffer.left(newline);
        m_ipcBuffer.remove(0, newline + 1);
        if (line.endsWith('\r'))
            line.chop(1);
        if (!line.isEmpty())
            handleIpcLine(line);
        newline = m_ipcBuffer.indexOf('\n');
    }
}

void YtPlayer::handleIpcLine(const QByteArray &line) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return;
    const QJsonObject object = document.object();
    if (object.contains(QStringLiteral("event"))) {
        handleEvent(object);
        return;
    }
    if (object.contains(QStringLiteral("request_id"))) {
        const QJsonValue error = object.value(QStringLiteral("error"));
        handleCommandReply(object.value(QStringLiteral("request_id")), error.isString() ? error.toString() : QString());
    }
}

void YtPlayer::handleCommandReply(const QJsonValue &requestIdValue, const QString &error) {
    if (!requestIdValue.isDouble())
        return;
    const int id = requestIdValue.toInt();
    if (!m_pendingCommands.contains(id))
        return;
    const QString name = m_pendingCommands.take(id);
    if (error == QLatin1String("success")) {
        if (name == QLatin1String("loadfile") && m_playbackState == QLatin1String("loading"))
            m_loadAccepted = true;
        return;
    }
    if (name == QLatin1String("loadfile")) {
        handleTrackError();
    } else {
        qWarning().noquote() << "YtPlayer:" << name << "failed:" << error;
    }
}

void YtPlayer::handleEvent(const QJsonObject &object) {
    const QString event = object.value(QStringLiteral("event")).toString();
    if (event == QLatin1String("property-change")) {
        handlePropertyChange(object.value(QStringLiteral("id")), object.value(QStringLiteral("data")));
    } else if (event == QLatin1String("file-loaded")) {
        if (m_playbackState == QLatin1String("loading")) {
            m_loadAccepted = true;
            promoteFromLoading();
        }
    } else if (event == QLatin1String("end-file")) {
        handleEndFile(object.value(QStringLiteral("reason")).toString());
    }
}

void YtPlayer::handlePropertyChange(const QJsonValue &idValue, const QJsonValue &data) {
    if (!idValue.isDouble())
        return;
    const int id = idValue.toInt();
    switch (id) {
    case 1: {
        if (!data.isDouble())
            return;
        const int position = std::max(0, qRound(data.toDouble() * 1000.0));
        if (m_playbackState == QLatin1String("loading")) {
            setPosition(position);
            if (m_loadAccepted)
                promoteFromLoading();
        } else if (m_playbackState == QLatin1String("playing") || m_playbackState == QLatin1String("paused")) {
            setPosition(position);
        }
        break;
    }
    case 2: {
        if (data.isDouble() && data.toDouble() > 0) {
            setDuration(qRound(data.toDouble() * 1000.0));
            break;
        }
        // Real mpv emits a duration-unavailable property-change after end-file
        // eof. Only forget the duration while a track is active; in idle/error
        // keep the last known duration so the readout survives track end.
        if (m_playbackState == QLatin1String("loading")
            || m_playbackState == QLatin1String("playing")
            || m_playbackState == QLatin1String("paused"))
            setDuration(-1);
        break;
    }
    case 3: {
        if (!data.isBool())
            return;
        const bool pause = data.toBool();
        m_observedPause = pause;
        if (m_playbackState == QLatin1String("playing") && pause) {
            setState(QStringLiteral("paused"));
        } else if (m_playbackState == QLatin1String("paused") && !pause) {
            setState(QStringLiteral("playing"));
        }
        break;
    }
    case 4:
        if (data.isBool())
            handleIdleActive(data.toBool());
        break;
    case 5:
        if (data.isBool())
            m_eofReached = data.toBool();
        break;
    case 6:
        if (data.isDouble()) {
            const int volume = std::clamp(qRound(data.toDouble()), 0, 100);
            setVolume(volume);
        }
        break;
    default:
        break;
    }
}

void YtPlayer::promoteFromLoading() {
    if (m_playbackState != QLatin1String("loading"))
        return;
    setState(m_observedPause ? QStringLiteral("paused") : QStringLiteral("playing"));
}

void YtPlayer::handleEofRule() {
    if (m_loopEnabled)
        return;
    if (m_hasPendingLoad || !m_loadAccepted)
        return;
    if (m_playbackState != QLatin1String("playing")
        && m_playbackState != QLatin1String("paused"))
        return;
    setState(QStringLiteral("idle"));
    setPosition(0);
    m_loadAccepted = false;
}

void YtPlayer::handleEndFile(const QString &reason) {
    if (m_playbackState != QLatin1String("loading") && m_playbackState != QLatin1String("playing")
        && m_playbackState != QLatin1String("paused"))
        return;
    if (reason == QLatin1String("eof")) {
        handleEofRule();
    } else if (reason == QLatin1String("stop")) {
        // Target state was already set by the caller.
    } else {
        handleTrackError();
    }
}

void YtPlayer::handleIdleActive(bool idleActive) {
    if (!idleActive)
        return;
    if (m_playbackState != QLatin1String("loading") && m_playbackState != QLatin1String("playing")
        && m_playbackState != QLatin1String("paused"))
        return;
    if (m_eofReached) {
        handleEofRule();
        return;
    }
    if (m_playbackState == QLatin1String("loading"))
        return;
    handleTrackError();
}

void YtPlayer::handleProcessGone() {
    if (m_shuttingDown)
        return;
    if (m_process)
        appendStderr(m_process);
    const bool wasConnecting = m_connecting;
    const QString state = m_playbackState;
    resetProcess();
    if (state != QLatin1String("loading") && state != QLatin1String("playing")
        && state != QLatin1String("paused")) {
        return;
    }
    if (wasConnecting) {
        setState(QStringLiteral("error"));
        setPosition(0);
        setDuration(-1);
        setError(tr("Could not start the audio player."));
        warnFailure(tr("Could not start the audio player."));
    } else {
        setState(QStringLiteral("error"));
        setPosition(0);
        setDuration(-1);
        setError(tr("The track could not be played."));
        warnFailure(tr("The track could not be played."));
    }
}

void YtPlayer::handleHandshakeTimeout() {
    if (m_shuttingDown)
        return;
    const QString state = m_playbackState;
    appendStderr(m_process);
    resetProcess();
    if (state == QLatin1String("loading") || state == QLatin1String("playing")
        || state == QLatin1String("paused")) {
        setState(QStringLiteral("error"));
        setPosition(0);
        setDuration(-1);
        setError(tr("Could not start the audio player."));
        warnFailure(tr("Could not start the audio player."));
    }
}

void YtPlayer::handleTrackError() {
    appendStderr(m_process);
    resetProcess();
    setState(QStringLiteral("error"));
    setPosition(0);
    setDuration(-1);
    setError(tr("The track could not be played."));
    warnFailure(tr("The track could not be played."));
}

void YtPlayer::handleStartError() {
    appendStderr(m_process);
    resetProcess();
    setState(QStringLiteral("error"));
    setPosition(0);
    setDuration(-1);
    setError(tr("Could not start the audio player."));
    warnFailure(tr("Could not start the audio player."));
}

void YtPlayer::resetProcess() {
    if (m_connectTimer)
        m_connectTimer->stop();
    m_connecting = false;
    if (m_socket) {
        QLocalSocket *socket = m_socket;
        m_socket = nullptr;
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
    if (m_process) {
        QProcess *process = m_process;
        m_process = nullptr;
        process->disconnect(this);
        if (process->state() != QProcess::NotRunning) {
            process->kill();
            process->waitForFinished(1000);
        }
        process->deleteLater();
    }
    if (!m_socketPath.isEmpty()) {
        QFile::remove(m_socketPath);
        m_socketPath.clear();
    }
    m_ipcBuffer.clear();
    m_pendingCommands.clear();
    m_hasPendingLoad = false;
    m_pendingLoadUrl.clear();
    m_loadAccepted = false;
}

bool YtPlayer::playUrl(const QString &url) {
    const QString trimmed = url.trimmed();
    if (trimmed.isEmpty()) {
        if (m_trackUrl.isEmpty()) {
            setError(tr("A YouTube link is required."));
            return false;
        }
        stopTrack();
        setTrackUrlValue(QString());
        return false;
    }

    const YouTubeUrl::Result validated = YouTubeUrl::validate(url);
    if (!validated.ok) {
        setError(tr("A YouTube link is required."));
        return false;
    }

    const QString mpvPath = resolveBinary("BARS_MPV_BIN", "mpv");
    const QString ytdlpPath = resolveBinary("BARS_YTDLP_BIN", "yt-dlp");
    const int timeout = connectTimeoutMs();

    setTrackUrlValue(validated.url);
    setState(QStringLiteral("loading"));
    setPosition(0);
    setDuration(-1);
    setError(QString());
    m_loadAccepted = false;
    m_observedPause = false;
    m_eofReached = false;
    m_pendingLoadUrl = validated.url;
    m_hasPendingLoad = true;

    QStringList missing;
    if (mpvPath.isEmpty())
        missing << QStringLiteral("mpv");
    if (ytdlpPath.isEmpty())
        missing << QStringLiteral("yt-dlp");
    if (!missing.isEmpty()) {
        m_hasPendingLoad = false;
        m_pendingLoadUrl.clear();
        if (m_process || m_socket)
            resetProcess();
        setState(QStringLiteral("error"));
        setPosition(0);
        setDuration(-1);
        setError(tr("Playback unavailable: missing %1.").arg(missing.join(QStringLiteral(", "))));
        return false;
    }

    if (isConnected() && m_process && m_process->state() != QProcess::NotRunning) {
        const QString pending = m_pendingLoadUrl;
        m_hasPendingLoad = false;
        m_pendingLoadUrl.clear();
        sendLoopCommand();
        sendVolumeCommand();
        sendLoadfileCommand(pending);
        return true;
    }
    if (m_process && m_process->state() != QProcess::NotRunning && m_connecting) {
        m_connectTimeoutMs = timeout;
        return true;
    }

    if (m_process || m_socket)
        resetProcess();
    if (!spawnPlayer(mpvPath, ytdlpPath)) {
        m_hasPendingLoad = false;
        m_pendingLoadUrl.clear();
        setState(QStringLiteral("error"));
        setPosition(0);
        setDuration(-1);
        setError(tr("Could not start the audio player."));
        return false;
    }
    m_connectTimeoutMs = timeout;
    return true;
}

void YtPlayer::togglePause() {
    const QString state = m_playbackState;
    if (state == QLatin1String("loading")) {
        m_hasPendingLoad = false;
        m_pendingLoadUrl.clear();
        m_loadAccepted = false;
        setState(QStringLiteral("idle"));
        setPosition(0);
        setDuration(-1);
        setError(QString());
        sendStopCommand();
        return;
    }
    if (state == QLatin1String("playing")) {
        m_observedPause = true;
        setState(QStringLiteral("paused"));
        sendPauseCommand(true);
        return;
    }
    if (state == QLatin1String("paused")) {
        m_observedPause = false;
        setState(QStringLiteral("playing"));
        sendPauseCommand(false);
        return;
    }
    if (!m_trackUrl.isEmpty()) {
        playUrl(m_trackUrl);
        return;
    }
    setError(tr("A YouTube link is required."));
}

void YtPlayer::stopTrack() {
    m_hasPendingLoad = false;
    m_pendingLoadUrl.clear();
    m_loadAccepted = false;
    m_eofReached = false;
    m_observedPause = false;
    setState(QStringLiteral("idle"));
    setPosition(0);
    setDuration(-1);
    setError(QString());
    sendStopCommand();
}

void YtPlayer::setTrackUrl(const QString &url) {
    stopTrack();
    setTrackUrlValue(url.trimmed());
}

void YtPlayer::seekToMs(int ms) {
    if (m_playbackState != QLatin1String("playing") && m_playbackState != QLatin1String("paused"))
        return;
    if (m_durationMs <= 0)
        return;
    const int clamped = std::clamp(ms, 0, m_durationMs);
    setPosition(clamped);
    sendSeekCommand(clamped);
}

void YtPlayer::setVolumePercent(int percent) {
    const int clamped = std::clamp(percent, 0, 100);
    setVolume(clamped);
    sendVolumeCommand();
}

void YtPlayer::setLoopEnabled(bool enabled) {
    setLoop(enabled);
    sendLoopCommand();
}

void YtPlayer::clearError() {
    if (m_playbackState == QLatin1String("error"))
        setState(QStringLiteral("idle"));
    setError(QString());
}
