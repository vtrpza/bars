#pragma once

#include <QQuickPaintedItem>
#include <QQuickTextDocument>
#include <QVariantList>

class Theme;

// High-FPS painted editor gutter drawing only syllable counts and the active-line
// accent tick, aligned to the QTextDocument layout.
class GutterItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QQuickTextDocument *document READ document WRITE setDocument NOTIFY changed)
    Q_PROPERTY(QVariantList lineMetrics READ lineMetrics WRITE setLineMetrics NOTIFY changed)
    Q_PROPERTY(QObject *themeObject READ themeObject WRITE setThemeObject NOTIFY changed)
    Q_PROPERTY(qreal contentY READ contentY WRITE setContentY NOTIFY changed)
    Q_PROPERTY(qreal topPadding READ topPadding WRITE setTopPadding NOTIFY changed)
    Q_PROPERTY(int cursorLine READ cursorLine WRITE setCursorLine NOTIFY changed)
    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY changed)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY changed)
    Q_PROPERTY(bool rightToLeft READ rightToLeft WRITE setRightToLeft NOTIFY changed)
    Q_PROPERTY(int lineHeight READ lineHeight WRITE setLineHeight NOTIFY changed)

public:
    explicit GutterItem(QQuickItem *parent = nullptr);

    QQuickTextDocument *document() const { return m_quickDoc; }
    void setDocument(QQuickTextDocument *doc);

    QVariantList lineMetrics() const { return m_metrics; }
    void setLineMetrics(const QVariantList &metrics);

    QObject *themeObject() const;
    void setThemeObject(QObject *themeObj);

    qreal contentY() const { return m_contentY; }
    void setContentY(qreal y);

    qreal topPadding() const { return m_topPadding; }
    void setTopPadding(qreal pad);

    int cursorLine() const { return m_cursorLine; }
    void setCursorLine(int line);

    int fontSize() const { return m_fontSize; }
    void setFontSize(int size);

    QString fontFamily() const { return m_fontFamily; }
    void setFontFamily(const QString &family);

    bool rightToLeft() const { return m_rightToLeft; }
    void setRightToLeft(bool rightToLeft);

    int lineHeight() const { return m_lineHeight; }
    void setLineHeight(int height);

    void paint(QPainter *painter) override;

signals:
    void changed();

private:
    QQuickTextDocument *m_quickDoc = nullptr;
    QVariantList m_metrics;
    Theme *m_theme = nullptr;
    qreal m_contentY = 0.0;
    qreal m_topPadding = 12.0;
    int m_cursorLine = 0;
    int m_fontSize = 19;
    int m_lineHeight = 34;
    QString m_fontFamily = QStringLiteral("JetBrainsMono Nerd Font");
    bool m_rightToLeft = false;
};
