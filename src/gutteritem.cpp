#include "gutteritem.h"

#include <QAbstractTextDocumentLayout>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>

#include "theme.h"

namespace {

QColor themeColor(const Theme *theme, const QString &key, const QColor &fallback) {
    if (!theme)
        return fallback;
    const QVariant v = theme->colors().value(key);
    return v.isValid() ? v.value<QColor>() : fallback;
}

QColor densityColor(const Theme *theme, int density) {
    const bool light = theme && theme->light();
    QColor c;
    switch (density) {
    case 1: c = themeColor(theme, QStringLiteral("cyan"), QColor("#7dcfff")); break;
    case 2: c = themeColor(theme, QStringLiteral("green"), QColor("#9ece6a")); break;
    case 3: c = themeColor(theme, QStringLiteral("yellow"), QColor("#e0af68")); break;
    case 4: c = themeColor(theme, QStringLiteral("red"), QColor("#f7768e")); break;
    default: c = themeColor(theme, QStringLiteral("muted"), QColor("#5c5c66")); break;
    }
    return light ? c.darker(130) : c;
}

} // namespace

GutterItem::GutterItem(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setClip(true);
}

void GutterItem::setDocument(QQuickTextDocument *doc) {
    if (m_quickDoc == doc)
        return;
    m_quickDoc = doc;
    if (m_quickDoc && m_quickDoc->textDocument()) {
        connect(m_quickDoc->textDocument(), &QTextDocument::contentsChanged, this, [this] { update(); });
        connect(m_quickDoc->textDocument()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
                this, [this] { update(); });
    }
    emit changed();
    update();
}

void GutterItem::setLineMetrics(const QVariantList &metrics) {
    m_metrics = metrics;
    emit changed();
    update();
}

QObject *GutterItem::themeObject() const {
    return m_theme;
}

void GutterItem::setThemeObject(QObject *themeObj) {
    auto *t = qobject_cast<Theme *>(themeObj);
    if (m_theme == t)
        return;
    if (m_theme)
        disconnect(m_theme, nullptr, this, nullptr);
    m_theme = t;
    if (m_theme)
        connect(m_theme, &Theme::changed, this, [this] { update(); });
    emit changed();
    update();
}

void GutterItem::setContentY(qreal y) {
    if (qFuzzyCompare(m_contentY, y))
        return;
    m_contentY = y;
    emit changed();
    update();
}

void GutterItem::setTopPadding(qreal pad) {
    if (qFuzzyCompare(m_topPadding, pad))
        return;
    m_topPadding = pad;
    emit changed();
    update();
}

void GutterItem::setCursorLine(int line) {
    if (m_cursorLine == line)
        return;
    m_cursorLine = line;
    emit changed();
    update();
}

void GutterItem::setFontSize(int size) {
    if (m_fontSize == size)
        return;
    m_fontSize = size;
    emit changed();
    update();
}

void GutterItem::setFontFamily(const QString &family) {
    if (m_fontFamily == family)
        return;
    m_fontFamily = family;
    emit changed();
    update();
}

void GutterItem::paint(QPainter *painter) {
    const qreal w = width();
    const qreal h = height();
    if (w <= 0 || h <= 0)
        return;

    const QColor bg = themeColor(m_theme, QStringLiteral("dark_background"),
                                 m_theme ? m_theme->background() : QColor("#13141c"));
    const QColor border = themeColor(m_theme, QStringLiteral("selection"), QColor("#292e42"));
    const QColor muted = themeColor(m_theme, QStringLiteral("dark_foreground"),
                                    themeColor(m_theme, QStringLiteral("muted"), QColor("#565f89")));
    const QColor fg = m_theme ? m_theme->foreground() : QColor("#e6e6e9");

    painter->fillRect(QRectF(0, 0, w, h), bg);
    painter->fillRect(QRectF(w - 1, 0, 1, h), border);

    QTextDocument *doc = m_quickDoc ? m_quickDoc->textDocument() : nullptr;
    if (!doc)
        return;

    QFont numFont(m_fontFamily);
    numFont.setPixelSize(std::max(10, m_fontSize - 2));
    const QFontMetricsF editorFm([&] {
        QFont ef(m_fontFamily);
        ef.setPixelSize(m_fontSize);
        return ef;
    }());
    const qreal fallbackLineH = editorFm.lineSpacing();

    QFont pillFont(m_fontFamily);
    pillFont.setPixelSize(std::max(9, m_fontSize - 3));
    pillFont.setWeight(QFont::Bold);

    const qreal pillRadius = m_theme ? std::min<qreal>(4.0, std::max<qreal>(2.0, m_theme->radius())) : 3.0;

    QTextBlock block = doc->begin();
    int idx = 0;
    auto *layout = doc->documentLayout();

    while (block.isValid()) {
        qreal blockTop = m_topPadding + idx * fallbackLineH;
        qreal blockHeight = fallbackLineH;
        if (layout) {
            const QRectF br = layout->blockBoundingRect(block);
            if (br.height() > 0.5) {
                blockTop = m_topPadding + br.top();
                blockHeight = br.height();
            }
        }

        const qreal y = blockTop - m_contentY;
        if (y > h + blockHeight)
            break;

        if (y + blockHeight >= -4.0) {
            const bool active = (idx == m_cursorLine);
            if (active) {
                QColor hl = border;
                hl.setAlpha(140);
                painter->fillRect(QRectF(0, y, w - 1, blockHeight), hl);
            }

            // Line number on the left column.
            painter->setFont(numFont);
            painter->setPen(active ? fg : muted);
            const QRectF numRect(4, y, 28, std::min(blockHeight, fallbackLineH + 2));
            painter->drawText(numRect, Qt::AlignRight | Qt::AlignVCenter, QString::number(idx + 1));

            // Syllable density badge + rhyme color accent tick on the right column.
            if (idx < m_metrics.size()) {
                const QVariantMap m = m_metrics[idx].toMap();
                const int syl = m.value(QStringLiteral("syllables")).toInt();
                const int density = m.value(QStringLiteral("density")).toInt();
                const QColor rhymeCol = m.value(QStringLiteral("color")).value<QColor>();

                if (syl > 0) {
                    const QColor dCol = densityColor(m_theme, density);
                    QColor pillBg = dCol;
                    pillBg.setAlpha(m_theme && m_theme->light() ? 40 : 48);

                    const qreal rowH = std::min(blockHeight, fallbackLineH + 2);
                    const qreal pillH = std::min<qreal>(rowH - 4.0, std::max<qreal>(14.0, m_fontSize + 1));
                    const qreal pillY = y + (rowH - pillH) * 0.5;
                    const QRectF pillRect(37, pillY, 24, pillH);

                    painter->setPen(Qt::NoPen);
                    painter->setBrush(pillBg);
                    painter->drawRoundedRect(pillRect, pillRadius, pillRadius);

                    painter->setFont(pillFont);
                    painter->setPen(dCol);
                    painter->drawText(pillRect, Qt::AlignCenter, QString::number(syl));
                }

                if (rhymeCol.isValid() && rhymeCol.alpha() > 0) {
                    painter->fillRect(QRectF(w - 4, y + 2, 3, std::max<qreal>(4.0, blockHeight - 4)), rhymeCol);
                }
            }
        }

        block = block.next();
        ++idx;
    }
}
