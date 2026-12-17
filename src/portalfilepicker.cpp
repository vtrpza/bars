// Portal file picking follows Omacut (MIT, David Heinemeier Hansson).
#include "portalfilepicker.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QUrl>

namespace {

constexpr auto kPortalService = "org.freedesktop.portal.Desktop";
constexpr auto kPortalPath = "/org/freedesktop/portal/desktop";
constexpr auto kFileChooserIface = "org.freedesktop.portal.FileChooser";
constexpr auto kRequestIface = "org.freedesktop.portal.Request";

} // namespace

PortalFilePicker::PortalFilePicker(QObject *parent) : FilePicker(parent) {}

PortalFilePicker::~PortalFilePicker() {
    clearPending();
}

void PortalFilePicker::clearPending() {
    if (!m_requestPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(
            QLatin1String(kPortalService), m_requestPath, QLatin1String(kRequestIface),
            QStringLiteral("Response"), this, SLOT(onPortalResponse(uint, QVariantMap)));
        m_requestPath.clear();
    }
    m_action = Action::None;
}

QString PortalFilePicker::makeToken() {
    return QStringLiteral("bars_%1_%2").arg(QCoreApplication::applicationPid()).arg(++m_counter);
}

void PortalFilePicker::openFile(const QString &title, const QString &startDir) {
    clearPending();
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed(tr("Could not reach the desktop file dialog."));
        return;
    }

    const QString token = makeToken();
    QString sender = bus.baseService();
    sender.remove(0, 1);
    sender.replace(u'.', u'_');
    m_requestPath = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    m_action = Action::Open;

    bus.connect(QLatin1String(kPortalService), m_requestPath, QLatin1String(kRequestIface),
                QStringLiteral("Response"), this, SLOT(onPortalResponse(uint, QVariantMap)));

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), token);
    if (!startDir.isEmpty())
        options.insert(QStringLiteral("current_folder"), QByteArray(startDir.toUtf8() + '\0'));

    QDBusMessage call = QDBusMessage::createMethodCall(
        QLatin1String(kPortalService), QLatin1String(kPortalPath),
        QLatin1String(kFileChooserIface), QStringLiteral("OpenFile"));
    call << QString() << title << options;

    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        if (reply.isError()) {
            clearPending();
            emit failed(reply.error().message());
        }
    });
}

void PortalFilePicker::saveFile(const QString &title, const QString &suggestedName, const QString &startDir) {
    clearPending();
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed(tr("Could not reach the desktop file dialog."));
        return;
    }

    const QString token = makeToken();
    QString sender = bus.baseService();
    sender.remove(0, 1);
    sender.replace(u'.', u'_');
    m_requestPath = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    m_action = Action::Save;

    bus.connect(QLatin1String(kPortalService), m_requestPath, QLatin1String(kRequestIface),
                QStringLiteral("Response"), this, SLOT(onPortalResponse(uint, QVariantMap)));

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), token);
    if (!suggestedName.isEmpty())
        options.insert(QStringLiteral("current_name"), suggestedName);
    if (!startDir.isEmpty())
        options.insert(QStringLiteral("current_folder"), QByteArray(startDir.toUtf8() + '\0'));

    QDBusMessage call = QDBusMessage::createMethodCall(
        QLatin1String(kPortalService), QLatin1String(kPortalPath),
        QLatin1String(kFileChooserIface), QStringLiteral("SaveFile"));
    call << QString() << title << options;

    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        if (reply.isError()) {
            clearPending();
            emit failed(reply.error().message());
        }
    });
}

void PortalFilePicker::onPortalResponse(uint response, const QVariantMap &results) {
    const Action action = m_action;
    clearPending();
    if (response != 0) {
        emit cancelled();
        return;
    }
    const QStringList uris = results.value(QStringLiteral("uris")).toStringList();
    if (uris.isEmpty()) {
        emit cancelled();
        return;
    }
    const QString localPath = QUrl(uris.first()).toLocalFile();
    if (localPath.isEmpty()) {
        emit failed(tr("Only local files are supported."));
        return;
    }
    if (action == Action::Open)
        emit openChosen(localPath);
    else if (action == Action::Save)
        emit saveChosen(localPath);
}
