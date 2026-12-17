#pragma once

#include <QQuickPaintedItem>
#include <QQuickTextDocument>
#include <QVariantList>

class Theme;

// High-FPS painted editor gutter drawing line numbers, BPM-calibrated syllable
// pills, and active rhyme-family accent ticks synced to the QTextDocument layout.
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
    int m_fontSize = 14;
    QString m_fontFamily = QStringLiteral("JetBrainsMono Nerd Font");
};
