#pragma once

#include <QtQuick/private/qquicktextedit_p.h>

// QML TextEdit with the fixed line-height controls the Nada lyric column needs.
// Qt 6.12's TextEdit does not expose lineHeight/lineHeightMode, so this thin
// subclass applies the block line height through QTextBlockFormat (never via
// bottom margins) and keeps the editor's undo history free of load-time format
// commands. It also exposes lineAt() and reports the lyric line height in
// cursorRectangle (shadowing QQuickTextEdit's base cursorRectangle) so cursor
// geometry matches the rendered rhythm.
class LyricTextEdit : public QQuickTextEdit {
    Q_OBJECT
    Q_PROPERTY(int lineHeight READ lineHeight WRITE setLineHeight NOTIFY lineHeightChanged)
    Q_PROPERTY(int lineHeightMode READ lineHeightMode WRITE setLineHeightMode NOTIFY lineHeightModeChanged)
    Q_PROPERTY(QRectF cursorRectangle READ effectiveCursorRectangle NOTIFY effectiveCursorRectangleChanged)

public:
    enum LineHeightMode {
        ProportionalHeight = 0,
        FixedHeight = 1,
    };
    Q_ENUM(LineHeightMode)

    explicit LyricTextEdit(QQuickItem *parent = nullptr);

    int lineHeight() const { return m_lineHeight; }
    void setLineHeight(int height);
    int lineHeightMode() const { return m_lineHeightMode; }
    void setLineHeightMode(int mode);

    QRectF effectiveCursorRectangle() const;
    Q_INVOKABLE QRectF lineAt(int index) const;

signals:
    void lineHeightChanged();
    void lineHeightModeChanged();
    void effectiveCursorRectangleChanged();

protected:
    void componentComplete() override;

private:
    void connectDocument();
    void onContentsChanged();
    void syncLineHeight();

    int m_lineHeight = 0;
    int m_lineHeightMode = FixedHeight;
    bool m_applying = false;
    QString m_lastText;
    QQuickTextDocument *m_quickDoc = nullptr;
    QTextDocument *m_connectedDoc = nullptr;
};

void registerLyricTextEditType();
