#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLocalServer>
#include <QLocalSocket>
#include <QThread>
#include <QTimer>
#include <algorithm>

namespace {

bool envFlag(const char *name) {
    return qgetenv(name) == "1";
}

QString envString(const char *name) {
    return QString::fromLocal8Bit(qgetenv(name));
}

QByteArray jsonLine(const QJsonObject &object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}

} // namespace

class FakeMpv : public QObject {
public:
    explicit FakeMpv(const QString &socketPath) : m_socketPath(socketPath) {
        const QString duration = envString("BARS_FAKE_MPV_DURATION_MS");
        bool ok = false;
        const double parsed = duration.toDouble(&ok);
        m_durationMs = ok && parsed > 0 ? parsed : 180000.0;
        m_failLoad = envFlag("BARS_FAKE_MPV_FAIL");
        m_exitAfterLoad = envFlag("BARS_FAKE_MPV_EXIT_AFTER_LOAD");
        m_noSocket = envFlag("BARS_FAKE_MPV_NO_SOCKET");
        m_staleEofOnReload = envFlag("BARS_FAKE_MPV_STALE_EOF_ON_RELOAD");
        m_loadReplyFail = envFlag("BARS_FAKE_MPV_LOAD_REPLY_FAIL");
        m_splitFraming = envFlag("BARS_FAKE_MPV_SPLIT_FRAMING");

        const QString logPath = envString("BARS_FAKE_MPV_LOG");
        if (!logPath.isEmpty()) {
            m_logFile.setFileName(logPath);
            m_logEnabled = m_logFile.open(QIODevice::WriteOnly | QIODevice::Append);
        }

        connect(&m_tickTimer, &QTimer::timeout, this, &FakeMpv::tick);
    }

    bool start() {
        if (m_noSocket)
            return true;
        QFile::remove(m_socketPath);
        connect(&m_server, &QLocalServer::newConnection, this, &FakeMpv::onNewConnection);
        if (!m_server.listen(m_socketPath))
            return false;
        return true;
    }

private:
    void onNewConnection() {
        while (m_server.hasPendingConnections()) {
            QLocalSocket *socket = m_server.nextPendingConnection();
            m_clients.append(socket);
            m_buffers.insert(socket, QByteArray());
            connect(socket, &QLocalSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
            connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
                m_buffers.remove(socket);
                m_clients.removeAll(socket);
                socket->deleteLater();
            });
        }
    }

    void onReadyRead(QLocalSocket *socket) {
        if (!m_buffers.contains(socket))
            m_buffers.insert(socket, QByteArray());
        QByteArray &buffer = m_buffers[socket];
        buffer.append(socket->readAll());
        int newline = buffer.indexOf('\n');
        while (newline >= 0) {
            QByteArray line = buffer.left(newline);
            buffer.remove(0, newline + 1);
            if (line.endsWith('\r'))
                line.chop(1);
            if (m_logEnabled) {
                m_logFile.write(line);
                m_logFile.write("\n");
                m_logFile.flush();
            }
            if (!line.isEmpty())
                handleLine(socket, line);
            newline = buffer.indexOf('\n');
        }
    }

    void sendJson(QLocalSocket *socket, const QJsonObject &object) {
        if (!socket || socket->state() != QLocalSocket::ConnectedState)
            return;
        socket->write(jsonLine(object));
        socket->flush();
    }

    void sendEvent(QLocalSocket *socket, const QJsonObject &object) {
        sendJson(socket, object);
    }

    void sendEventAll(const QJsonObject &object) {
        for (QLocalSocket *socket : std::as_const(m_clients))
            sendJson(socket, object);
    }

    QJsonObject propertyEventObject(int id, const QString &name, const QJsonValue &data) const {
        QJsonObject object;
        object.insert(QStringLiteral("event"), QStringLiteral("property-change"));
        object.insert(QStringLiteral("id"), id);
        object.insert(QStringLiteral("name"), name);
        object.insert(QStringLiteral("data"), data);
        return object;
    }

    QJsonObject unavailablePropertyEventObject(int id, const QString &name) const {
        QJsonObject object;
        object.insert(QStringLiteral("event"), QStringLiteral("property-change"));
        object.insert(QStringLiteral("id"), id);
        object.insert(QStringLiteral("name"), name);
        return object;
    }

    void sendProperty(QLocalSocket *socket, int id, const QString &name, const QJsonValue &data) {
        sendEvent(socket, propertyEventObject(id, name, data));
    }

    void sendPropertyAll(int id, const QString &name, const QJsonValue &data) {
        for (QLocalSocket *socket : std::as_const(m_clients))
            sendEvent(socket, propertyEventObject(id, name, data));
    }

    void sendUnavailablePropertyAll(int id, const QString &name) {
        for (QLocalSocket *socket : std::as_const(m_clients))
            sendEvent(socket, unavailablePropertyEventObject(id, name));
    }

    void sendReply(QLocalSocket *socket, const QJsonObject &command) {
        QJsonObject reply;
        reply.insert(QStringLiteral("error"), QStringLiteral("success"));
        if (command.contains(QStringLiteral("request_id")))
            reply.insert(QStringLiteral("request_id"), command.value(QStringLiteral("request_id")));
        sendJson(socket, reply);
    }

    QJsonValue currentProperty(const QString &name) const {
        if (name == QLatin1String("time-pos"))
            return QJsonValue(m_timeMs / 1000.0);
        if (name == QLatin1String("duration"))
            return m_loaded ? QJsonValue(m_durationMs / 1000.0) : QJsonValue(QJsonValue::Null);
        if (name == QLatin1String("pause"))
            return QJsonValue(m_paused);
        if (name == QLatin1String("idle-active"))
            return QJsonValue(m_idleActive);
        if (name == QLatin1String("eof-reached"))
            return QJsonValue(m_eofReached);
        if (name == QLatin1String("volume"))
            return QJsonValue(m_volume);
        return QJsonValue(QJsonValue::Null);
    }

    void handleLine(QLocalSocket *socket, const QByteArray &line) {
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject())
            return;
        const QJsonObject object = document.object();
        const QJsonArray command = object.value(QStringLiteral("command")).toArray();
        if (command.isEmpty())
            return;
        const QString name = command.at(0).toString();

        if (name == QLatin1String("observe_property")) {
            sendReply(socket, object);
            const QJsonValue id = command.at(1);
            const QString property = command.at(2).toString();
            QJsonObject event;
            event.insert(QStringLiteral("event"), QStringLiteral("property-change"));
            event.insert(QStringLiteral("id"), id);
            event.insert(QStringLiteral("name"), property);
            event.insert(QStringLiteral("data"), currentProperty(property));
            sendEvent(socket, event);
            return;
        }

        if (name == QLatin1String("loadfile")) {
            ++m_loadCount;
            if (m_loadReplyFail) {
                QJsonObject reply;
                reply.insert(QStringLiteral("error"), QStringLiteral("fake loadfile failure"));
                if (object.contains(QStringLiteral("request_id")))
                    reply.insert(QStringLiteral("request_id"), object.value(QStringLiteral("request_id")));
                sendJson(socket, reply);
                return;
            }
            if (m_failLoad) {
                sendReply(socket, object);
                m_tickTimer.stop();
                m_timeMs = 0;
                m_loaded = false;
                m_eofReached = false;
                m_idleActive = true;
                QJsonObject end;
                end.insert(QStringLiteral("event"), QStringLiteral("end-file"));
                end.insert(QStringLiteral("reason"), QStringLiteral("error"));
                end.insert(QStringLiteral("error"), QStringLiteral("fake failure"));
                sendEvent(socket, end);
                sendProperty(socket, 4, QStringLiteral("idle-active"), true);
                return;
            }
            m_timeMs = 0;
            m_eofReached = false;
            m_loaded = true;
            m_idleActive = false;
            // Pause is a global mpv property: it persists across loadfile and no
            // pause property-change is emitted for the new file.
            if (m_splitFraming) {
                QJsonObject reply;
                reply.insert(QStringLiteral("error"), QStringLiteral("success"));
                if (object.contains(QStringLiteral("request_id")))
                    reply.insert(QStringLiteral("request_id"), object.value(QStringLiteral("request_id")));
                QJsonObject fileLoaded;
                fileLoaded.insert(QStringLiteral("event"), QStringLiteral("file-loaded"));
                const QByteArray replyLine = jsonLine(reply);
                const QByteArray fileLine = jsonLine(fileLoaded);
                const QByteArray restLines =
                    jsonLine(propertyEventObject(4, QStringLiteral("idle-active"), false))
                    + jsonLine(propertyEventObject(2, QStringLiteral("duration"), m_durationMs / 1000.0))
                    + jsonLine(propertyEventObject(1, QStringLiteral("time-pos"), 0.0));
                const int cut = std::max(1, int(fileLine.size()) / 2);
                socket->write(replyLine + fileLine.left(cut));
                socket->flush();
                QThread::msleep(60);
                socket->write(fileLine.mid(cut) + restLines);
                socket->flush();
            } else {
                sendReply(socket, object);
                if (m_staleEofOnReload && m_loadCount >= 2) {
                    QJsonObject end;
                    end.insert(QStringLiteral("event"), QStringLiteral("end-file"));
                    end.insert(QStringLiteral("reason"), QStringLiteral("eof"));
                    sendEvent(socket, end);
                }
                QJsonObject fileLoaded;
                fileLoaded.insert(QStringLiteral("event"), QStringLiteral("file-loaded"));
                sendEvent(socket, fileLoaded);
                sendProperty(socket, 4, QStringLiteral("idle-active"), false);
                sendProperty(socket, 2, QStringLiteral("duration"), m_durationMs / 1000.0);
                sendProperty(socket, 1, QStringLiteral("time-pos"), 0.0);
            }
            if (m_exitAfterLoad) {
                QTimer::singleShot(100, this, [socket] {
                    if (socket)
                        socket->flush();
                    QCoreApplication::exit(1);
                });
            }
            m_tickTimer.start(100);
            return;
        }

        if (name == QLatin1String("set_property")) {
            const QString property = command.at(1).toString();
            const QJsonValue value = command.at(2);
            if (property == QLatin1String("pause")) {
                m_paused = value.toBool();
                sendReply(socket, object);
                sendProperty(socket, 3, QStringLiteral("pause"), m_paused);
            } else if (property == QLatin1String("volume")) {
                m_volume = value.toDouble();
                sendReply(socket, object);
                sendProperty(socket, 6, QStringLiteral("volume"), m_volume);
            } else if (property == QLatin1String("loop-file")) {
                m_loopInf = value.toString() == QLatin1String("inf");
                sendReply(socket, object);
            } else {
                sendReply(socket, object);
            }
            return;
        }

        if (name == QLatin1String("seek")) {
            const double seconds = command.at(1).toDouble();
            m_timeMs = std::clamp(seconds * 1000.0, 0.0, m_durationMs);
            sendReply(socket, object);
            sendProperty(socket, 1, QStringLiteral("time-pos"), m_timeMs / 1000.0);
            return;
        }

        if (name == QLatin1String("stop")) {
            m_tickTimer.stop();
            m_timeMs = 0;
            m_eofReached = false;
            m_idleActive = true;
            m_loaded = false;
            sendReply(socket, object);
            QJsonObject end;
            end.insert(QStringLiteral("event"), QStringLiteral("end-file"));
            end.insert(QStringLiteral("reason"), QStringLiteral("stop"));
            sendEvent(socket, end);
            sendProperty(socket, 1, QStringLiteral("time-pos"), 0.0);
            sendProperty(socket, 5, QStringLiteral("eof-reached"), false);
            sendProperty(socket, 4, QStringLiteral("idle-active"), true);
            return;
        }

        if (name == QLatin1String("quit")) {
            sendReply(socket, object);
            if (socket) {
                socket->flush();
                socket->waitForBytesWritten(100);
            }
            QCoreApplication::exit(0);
            return;
        }

        sendReply(socket, object);
    }

    void tick() {
        if (!m_loaded || m_paused)
            return;
        m_timeMs += 100.0;
        sendPropertyAll(1, QStringLiteral("time-pos"), m_timeMs / 1000.0);
        if (m_timeMs < m_durationMs)
            return;
        QJsonObject end;
        end.insert(QStringLiteral("event"), QStringLiteral("end-file"));
        end.insert(QStringLiteral("reason"), QStringLiteral("eof"));
        sendEventAll(end);
        if (m_loopInf) {
            m_timeMs = 0;
            sendPropertyAll(1, QStringLiteral("time-pos"), 0.0);
            QJsonObject fileLoaded;
            fileLoaded.insert(QStringLiteral("event"), QStringLiteral("file-loaded"));
            sendEventAll(fileLoaded);
        } else {
            m_timeMs = 0;
            m_eofReached = true;
            m_idleActive = true;
            m_loaded = false;
            // Real mpv emits property-change duration/time-pos without "data"
            // after end-file eof on unload.
            sendUnavailablePropertyAll(1, QStringLiteral("time-pos"));
            sendUnavailablePropertyAll(2, QStringLiteral("duration"));
            sendPropertyAll(1, QStringLiteral("time-pos"), 0.0);
            sendPropertyAll(5, QStringLiteral("eof-reached"), true);
            sendPropertyAll(4, QStringLiteral("idle-active"), true);
            m_tickTimer.stop();
        }
    }

    QString m_socketPath;
    QLocalServer m_server;
    QList<QLocalSocket *> m_clients;
    QHash<QLocalSocket *, QByteArray> m_buffers;
    QFile m_logFile;
    bool m_logEnabled = false;
    QTimer m_tickTimer;
    double m_durationMs = 180000.0;
    double m_timeMs = 0.0;
    double m_volume = 100.0;
    bool m_paused = false;
    bool m_loaded = false;
    bool m_eofReached = false;
    bool m_idleActive = true;
    bool m_loopInf = false;
    bool m_failLoad = false;
    bool m_exitAfterLoad = false;
    bool m_noSocket = false;
    bool m_staleEofOnReload = false;
    bool m_loadReplyFail = false;
    bool m_splitFraming = false;
    int m_loadCount = 0;
};

int main(int argc, char *argv[]) {
    QStringList rawArgs;
    for (int i = 0; i < argc; ++i)
        rawArgs << QString::fromLocal8Bit(argv[i]);

    QString socketPath;
    for (int i = 1; i < argc; ++i) {
        const QString arg = rawArgs.at(i);
        if (arg.startsWith(QLatin1String("--input-ipc-server=")))
            socketPath = arg.mid(int(qstrlen("--input-ipc-server=")));
    }

    const QString argvLogPath = envString("BARS_FAKE_MPV_ARGV_LOG");
    if (!argvLogPath.isEmpty()) {
        QFile argvLog(argvLogPath);
        if (argvLog.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            for (const QString &arg : std::as_const(rawArgs))
                argvLog.write(arg.toUtf8() + '\n');
        }
    }

    QCoreApplication app(argc, argv);
    FakeMpv fake(socketPath);
    if (!fake.start())
        return 2;
    return app.exec();
}
