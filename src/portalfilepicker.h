#pragma once

#include <QDBusObjectPath>
#include <QVariantMap>

#include "filepicker.h"

// Native file chooser over xdg-desktop-portal (org.freedesktop.portal.FileChooser),
// patterned after Omacut (MIT, David Heinemeier Hansson).
class PortalFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);
    ~PortalFilePicker() override;

    void openFile(const QString &title, const QString &startDir) override;
    void saveFile(const QString &title, const QString &suggestedName, const QString &startDir) override;

private slots:
    void onPortalResponse(uint response, const QVariantMap &results);

private:
    enum class Action { None, Open, Save };
    void clearPending();
    QString makeToken();

    Action m_action = Action::None;
    QString m_requestPath;
    int m_counter = 0;
};
