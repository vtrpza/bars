#pragma once

#include <QColor>
#include <QSyntaxHighlighter>
#include <QTextDocument>
#include <QVector>

#include "phonetics.h"

class Theme;

// Real-time QSyntaxHighlighter combining neutral-ink PT-BR rhyme family forms
// (solid/dotted underlines + washes) with rap stencil (decalque) cue highlighting.
class RapHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    enum Mode {
        AutoMode = 0,   // Decalque cues + automatic PT-BR rhyme families
        RhymesMode = 1, // Pure automatic PT-BR rhyme families + section headers
        CleanMode = 2,  // Distraction-free plain text
    };

    explicit RapHighlighter(QTextDocument *parent, Theme *theme);

    void setAnalysis(const Phonetics::DocumentAnalysis &analysis);
    void setMode(Mode mode);
    void setDimmed(bool dimmed);
    void setCursorLine(int line);
    void setCursorPosition(int line, int column);
    void refreshPalette();
    int rehighlightCount() const { return m_rehighlightCount; }

protected:
    void highlightBlock(const QString &text) override;

private:
    QTextCharFormat makeRhymeFormat(int slot, bool hot) const;
    int hotSlot() const;
    int activeSectionLine() const;
    void highlightStencilLine(const QString &text, const Phonetics::LineAnalysis &la);
    void highlightLyricCues(const QString &text, int startOffset);
    void highlightMetaCues(const QString &text);
    void highlightGridLine(const QString &text);

    Theme *m_theme = nullptr;
    Mode m_mode = AutoMode;
    bool m_dimmed = false;
    int m_cursorLine = -1;
    int m_cursorColumn = -1;
    int m_rehighlightCount = 0;
    QVector<Phonetics::LineAnalysis> m_lines;
};
