#include "gutteritem.h"

#include <QAbstractTextDocumentLayout>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <algorithm>

#include "theme.h"

namespace {

QColor ink(const Theme *theme, qreal alpha) {
    QColor c = theme ? theme->foreground() : QColor(230, 230, 233);
    c.setAlphaF(alpha);
    return c;
}

QColor accentColor(const Theme *theme) {
    return theme ? theme->accent() : QColor(122, 162, 247);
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

void GutterItem::setRightToLeft(bool rightToLeft) {
    if (m_rightToLeft == rightToLeft)
        return;
    m_rightToLeft = rightToLeft;
    emit changed();
    update();
}

void GutterItem::setLineHeight(int height) {
    if (m_lineHeight == height)
        return;
    m_lineHeight = height;
    emit changed();
    update();
}

void GutterItem::paint(QPainter *painter) {
    const qreal w = width();
    const qreal h = height();
    if (w <= 0 || h <= 0)
        return;

    QTextDocument *doc = m_quickDoc ? m_quickDoc->textDocument() : nullptr;
    if (!doc)
        return;

    // Transparent background: no fill, no border, no line numbers.
    QFont countFont(m_fontFamily);
    const int countPx = std::max(9, static_cast<int>(qRound(m_fontSize * 0.58)));
    countFont.setPixelSize(countPx);
    const qreal fallbackLineH = m_lineHeight > 0 ? static_cast<qreal>(m_lineHeight) : 34.0;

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
            int syl = 0;
            int density = 0;
            if (idx < m_metrics.size()) {
                const QVariantMap m = m_metrics[idx].toMap();
                syl = m.value(QStringLiteral("syllables")).toInt();
                density = m.value(QStringLiteral("density")).toInt();
            }

            if (syl > 0) {
                QFont font(countFont);
                int weight = 400;
                QColor color = ink(m_theme, 0.72);
                switch (density) {
                case 1:
                    color = ink(m_theme, 0.45);
                    weight = 400;
                    break;
                case 2:
                    color = ink(m_theme, 0.72);
                    weight = 400;
                    break;
                case 3:
                    color = ink(m_theme, 0.85);
                    weight = 500;
                    break;
                case 4:
                    color = ink(m_theme, 1.00);
                    weight = 700;
                    break;
                default:
                    break;
                }
                if (active) {
                    color = accentColor(m_theme);
                    weight = density == 4 ? 700 : 600;
                }
                font.setWeight(static_cast<QFont::Weight>(weight));
                painter->setFont(font);
                painter->setPen(color);

                const QString text = QString::number(syl);
                if (m_rightToLeft) {
                    const QRectF rect(4.0, y, std::max<qreal>(0.0, w - 4.0), blockHeight);
                    painter->drawText(rect, Qt::AlignLeft | Qt::AlignVCenter, text);
                } else {
                    const QRectF rect(0.0, y, std::max<qreal>(0.0, w - 4.0), blockHeight);
                    painter->drawText(rect, Qt::AlignRight | Qt::AlignVCenter, text);
                }
            }

            if (active) {
                const QColor accent = accentColor(m_theme);
                painter->setPen(Qt::NoPen);
                painter->setBrush(accent);
                const qreal tickX = m_rightToLeft ? w - 2.0 : 0.0;
                const qreal tickY = y + (blockHeight - 14.0) / 2.0;
                painter->drawRoundedRect(QRectF(tickX, tickY, 2.0, 14.0), 1.0, 1.0);
            }
        }

        block = block.next();
        ++idx;
    }
}
