#pragma once

#include <QObject>
#include <QString>

// Abstract native file chooser so tests inject a fake instead of invoking D-Bus.
class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    ~FilePicker() override = default;

    virtual void openFile(const QString &title, const QString &startDir) = 0;
    virtual void saveFile(const QString &title, const QString &suggestedName, const QString &startDir) = 0;

signals:
    void openChosen(const QString &path);
    void saveChosen(const QString &path);
    void cancelled();
    void failed(const QString &reason);
};
