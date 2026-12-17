#pragma once

#include <QColor>
#include <QSyntaxHighlighter>
#include <QTextDocument>
#include <QVector>

#include "phonetics.h"

class Theme;

// Real-time QSyntaxHighlighter combining automatic PT-BR multisyllabic vowel
// rhyme coloring with rap stencil (decalque) cue highlighting.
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
    void refreshPalette();

    // Theme-adapted color for each of the 6 rhyme family slots (0..5).
    static QColor familyColor(const Theme *theme, int slot);

protected:
    void highlightBlock(const QString &text) override;

private:
    QTextCharFormat makeRhymeFormat(int slot) const;
    void highlightStencilLine(const QString &text, const Phonetics::LineAnalysis &la);
    void highlightLyricCues(const QString &text, int startOffset);
    void highlightMetaCues(const QString &text);
    void highlightGridLine(const QString &text);

    Theme *m_theme = nullptr;
    Mode m_mode = AutoMode;
    bool m_dimmed = false;
    QVector<Phonetics::LineAnalysis> m_lines;
};
