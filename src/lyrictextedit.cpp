#include "lyrictextedit.h"

#include <QAbstractTextDocumentLayout>
#include <QQuickTextDocument>
#include <QSignalBlocker>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextLayout>
#include <cmath>
#include <qqml.h>

LyricTextEdit::LyricTextEdit(QQuickItem *parent) : QQuickTextEdit(parent) {
    connect(this, &QQuickTextEdit::cursorRectangleChanged,
            this, &LyricTextEdit::effectiveCursorRectangleChanged);
}

void LyricTextEdit::setLineHeight(int height) {
    if (m_lineHeight == height)
        return;
    m_lineHeight = height;
    syncLineHeight();
    emit lineHeightChanged();
    emit effectiveCursorRectangleChanged();
}

void LyricTextEdit::setLineHeightMode(int mode) {
    if (m_lineHeightMode == mode)
        return;
    m_lineHeightMode = mode;
    syncLineHeight();
    emit lineHeightModeChanged();
    emit effectiveCursorRectangleChanged();
}

void LyricTextEdit::componentComplete() {
    QQuickTextEdit::componentComplete();
    connectDocument();
    if (m_connectedDoc)
        m_lastText = m_connectedDoc->toPlainText();
    syncLineHeight();
}

void LyricTextEdit::connectDocument() {
    QQuickTextDocument *quick = textDocument();
    if (m_quickDoc != quick) {
        if (m_quickDoc)
            disconnect(m_quickDoc, nullptr, this, nullptr);
        m_quickDoc = quick;
        if (m_quickDoc)
            connect(m_quickDoc, &QQuickTextDocument::textDocumentChanged,
                    this, &LyricTextEdit::connectDocument);
    }
    QTextDocument *doc = quick ? quick->textDocument() : nullptr;
    if (m_connectedDoc == doc)
        return;
    if (m_connectedDoc)
        disconnect(m_connectedDoc, nullptr, this, nullptr);
    m_connectedDoc = doc;
    if (m_connectedDoc)
        connect(m_connectedDoc, &QTextDocument::contentsChanged,
                this, &LyricTextEdit::onContentsChanged);
}

void LyricTextEdit::onContentsChanged() {
    if (m_applying || !m_connectedDoc)
        return;
    const QString text = m_connectedDoc->toPlainText();
    const bool textChanged = text != m_lastText;
    m_lastText = text;
    // Undo/redo of a line-height format command leaves the text unchanged;
    // re-applying it here would push another command and trap undo forever.
    if (!textChanged)
        return;
    syncLineHeight();
}

void LyricTextEdit::syncLineHeight() {
    QTextDocument *doc = m_connectedDoc;
    if (!doc || m_lineHeight <= 0)
        return;
    const bool fixed = m_lineHeightMode == FixedHeight;
    auto needsChange = [&](const QTextBlockFormat &format) {
        if (fixed)
            return format.lineHeightType() != QTextBlockFormat::FixedHeight
                   || std::abs(format.lineHeight() - static_cast<qreal>(m_lineHeight)) > 0.01;
        return format.lineHeightType() != QTextBlockFormat::ProportionalHeight
               || std::abs(format.lineHeight() - 100.0) > 0.01;
    };
    bool needs = false;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        if (needsChange(block.blockFormat())) {
            needs = true;
            break;
        }
    }
    if (!needs)
        return;
    const bool hadUndo = doc->isUndoAvailable();
    m_applying = true;
    // Block format changes touch the document but not its text; keep
    // QQuickTextEdit from emitting a spurious textChanged to the app.
    QSignalBlocker blocker(this);
    QTextCursor cursor(doc);
    cursor.beginEditBlock();
    for (QTextBlock block = doc->begin(); block.isValid();) {
        QTextBlock next = block.next();
        QTextBlockFormat format = block.blockFormat();
        if (needsChange(format)) {
            if (fixed)
                format.setLineHeight(m_lineHeight, QTextBlockFormat::FixedHeight);
            else
                format.setLineHeight(100, QTextBlockFormat::ProportionalHeight);
            cursor.setPosition(block.position());
            cursor.setBlockFormat(format);
        }
        block = next;
    }
    cursor.endEditBlock();
    m_applying = false;
    if (!hadUndo)
        doc->clearUndoRedoStacks();
}

QRectF LyricTextEdit::effectiveCursorRectangle() const {
    QRectF rect = QQuickTextEdit::cursorRectangle();
    if (m_lineHeight > 0)
        rect.setHeight(m_lineHeight);
    return rect;
}

QRectF LyricTextEdit::lineAt(int index) const {
    QTextDocument *doc = m_connectedDoc;
    if (!doc || index < 0)
        return {};
    int seen = 0;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        if (!block.layout())
            continue;
        const QRectF blockRect = doc->documentLayout()->blockBoundingRect(block);
        for (int i = 0; i < block.layout()->lineCount(); ++i) {
            if (seen++ != index)
                continue;
            const QTextLine line = block.layout()->lineAt(i);
            const qreal height = m_lineHeight > 0 ? static_cast<qreal>(m_lineHeight)
                                                   : line.height();
            return QRectF(blockRect.left() + line.x(), blockRect.top() + line.y(),
                          line.naturalTextWidth(), height);
        }
    }
    return {};
}

void registerLyricTextEditType() {
    static bool registered = false;
    if (registered)
        return;
    registered = true;
    qmlRegisterType<LyricTextEdit>("Bars", 1, 0, "LyricTextEdit");
}
