#include "raphighlighter.h"

#include <QRegularExpression>
#include <QTextBlock>
#include <algorithm>

#include "theme.h"

namespace {

// Neutral ink derived from the theme foreground: the only colour other than
// the accent that the document highlighter uses.
QColor ink(const Theme *theme, qreal alpha) {
    QColor c = theme ? theme->foreground() : QColor(230, 230, 233);
    c.setAlphaF(alpha);
    return c;
}

QColor accentColor(const Theme *theme) {
    return theme ? theme->accent() : QColor(122, 162, 247);
}

bool isEvenOrdinal(int slot) {
    return (((slot % 2) + 2) % 2) == 0;
}

} // namespace

RapHighlighter::RapHighlighter(QTextDocument *parent, Theme *theme)
    : QSyntaxHighlighter(parent), m_theme(theme) {
    if (m_theme)
        connect(m_theme, &Theme::changed, this, &RapHighlighter::refreshPalette);
}

void RapHighlighter::setAnalysis(const Phonetics::DocumentAnalysis &analysis) {
    m_lines = analysis.lines;
    rehighlight();
}

void RapHighlighter::setMode(Mode mode) {
    if (m_mode == mode)
        return;
    m_mode = mode;
    rehighlight();
}

void RapHighlighter::setDimmed(bool dimmed) {
    if (m_dimmed == dimmed)
        return;
    m_dimmed = dimmed;
    rehighlight();
}

void RapHighlighter::setCursorLine(int line) {
    setCursorPosition(line, m_cursorColumn);
}

void RapHighlighter::setCursorPosition(int line, int column) {
    if (m_cursorLine == line && m_cursorColumn == column)
        return;
    const int oldLine = m_cursorLine;
    const int oldHot = hotSlot();
    m_cursorLine = line;
    m_cursorColumn = column;
    const int newHot = hotSlot();
    // Only the active line (section accent) and the hot family slot affect
    // formatting; movement inside the same line/word is a no-op redraw-wise.
    if (line == oldLine && oldHot == newHot)
        return;
    rehighlight();
    ++m_rehighlightCount;
}

void RapHighlighter::refreshPalette() {
    rehighlight();
}

int RapHighlighter::hotSlot() const {
    if (m_cursorColumn < 0 || m_cursorLine < 0 || m_cursorLine >= m_lines.size())
        return -1;
    const Phonetics::LineAnalysis &la = m_lines.at(m_cursorLine);
    if (la.kind != Phonetics::LineKind::Lyric)
        return -1;
    int slot = -1;
    for (const Phonetics::WordToken &t : la.tokens) {
        if (t.colorSlot >= 0 && m_cursorColumn >= t.start && m_cursorColumn <= t.start + t.length)
            slot = t.colorSlot;
    }
    return slot;
}

int RapHighlighter::activeSectionLine() const {
    if (m_cursorLine < 0 || m_lines.isEmpty())
        return -1;
    int line = std::min(m_cursorLine, static_cast<int>(m_lines.size()) - 1);
    for (; line >= 0; --line) {
        if (m_lines.at(line).kind == Phonetics::LineKind::Section)
            return line;
    }
    return -1;
}

QTextCharFormat RapHighlighter::makeRhymeFormat(int slot, bool hot) const {
    const bool even = isEvenOrdinal(slot);
    QTextCharFormat fmt;
    fmt.setForeground(ink(m_theme, m_dimmed ? 0.72 : 1.00));
    fmt.setFontWeight(QFont::Normal);
    if (even)
        fmt.setBackground(ink(m_theme, hot ? 0.11 : 0.055));
    fmt.setUnderlineStyle(even ? QTextCharFormat::SingleUnderline : QTextCharFormat::DotLine);
    fmt.setUnderlineColor(ink(m_theme, hot ? 0.75 : 0.55));
    return fmt;
}

void RapHighlighter::highlightBlock(const QString &text) {
    if (m_mode == CleanMode || text.isEmpty())
        return;
    // Qt lays out text formats in quadratic time on huge single lines; leave
    // lines over 2,000 characters uncolored so typing never stalls.
    if (text.size() > 2000)
        return;

    const int lineNum = currentBlock().blockNumber();
    Phonetics::LineAnalysis la;
    if (lineNum >= 0 && lineNum < m_lines.size()) {
        la = m_lines[lineNum];
    } else {
        la.kind = Phonetics::classifyLine(text, &la.lyricStart, &la.barTag);
    }

    if (la.kind == Phonetics::LineKind::Section) {
        QTextCharFormat secFmt;
        const bool active = lineNum == activeSectionLine();
        secFmt.setForeground(active ? accentColor(m_theme) : ink(m_theme, 0.72));
        secFmt.setFontPointSize(7.9);
        secFmt.setFontWeight(600);
        secFmt.setFontLetterSpacingType(QFont::PercentageSpacing);
        secFmt.setFontLetterSpacing(118);
        setFormat(0, text.size(), secFmt);
        return;
    }

    if (la.kind == Phonetics::LineKind::Lyric) {
        QTextCharFormat base;
        base.setForeground(ink(m_theme, m_dimmed ? 0.72 : 1.00));
        base.setFontWeight(QFont::Normal);
        setFormat(0, text.size(), base);

        if (la.lyricStart > 0) {
            QTextCharFormat prefix;
            prefix.setForeground(ink(m_theme, 0.45));
            setFormat(0, std::min(la.lyricStart, static_cast<int>(text.size())), prefix);
            if (m_mode == AutoMode)
                highlightMetaCues(text.left(la.lyricStart));
        }

        const int hot = hotSlot();
        for (const Phonetics::WordToken &t : la.tokens) {
            if (t.colorSlot >= 0 && t.start >= 0 && t.start + t.length <= text.size())
                setFormat(t.start, t.length, makeRhymeFormat(t.colorSlot, t.colorSlot == hot));
        }

        if (m_mode == AutoMode)
            highlightLyricCues(text, la.lyricStart);
        return;
    }

    if (m_mode == RhymesMode)
        return;

    highlightStencilLine(text, la);
}

void RapHighlighter::highlightStencilLine(const QString &text, const Phonetics::LineAnalysis &la) {
    switch (la.kind) {
    case Phonetics::LineKind::Blank:
        return;

    case Phonetics::LineKind::Divider: {
        QTextCharFormat fmt;
        fmt.setForeground(ink(m_theme, 0.45));
        setFormat(0, text.size(), fmt);
        return;
    }

    case Phonetics::LineKind::Section: {
        QTextCharFormat fmt;
        const bool active = currentBlock().blockNumber() == activeSectionLine();
        fmt.setForeground(active ? accentColor(m_theme) : ink(m_theme, 0.72));
        fmt.setFontPointSize(7.9);
        fmt.setFontWeight(600);
        fmt.setFontLetterSpacingType(QFont::PercentageSpacing);
        fmt.setFontLetterSpacing(118);
        setFormat(0, text.size(), fmt);
        return;
    }

    case Phonetics::LineKind::Grid:
        highlightGridLine(text);
        return;

    case Phonetics::LineKind::Meta:
        highlightMetaCues(text);
        return;

    case Phonetics::LineKind::Lyric:
        // Handled above.
        return;
    }
}

void RapHighlighter::highlightGridLine(const QString &text) {
    QTextCharFormat base;
    base.setForeground(ink(m_theme, 0.45));
    setFormat(0, text.size(), base);

    // Strong hits 'X' in beat grids.
    QTextCharFormat hitFmt;
    hitFmt.setForeground(ink(m_theme, 0.85));
    hitFmt.setFontWeight(600);
    static const QRegularExpression hitRe(QStringLiteral("(?<![A-Za-z])X(?![A-Za-z])"));
    for (auto it = hitRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(m.capturedStart(), m.capturedLength(), hitFmt);
    }

    // Beat numbers [1] [2] [3*] [4].
    QTextCharFormat beatFmt;
    beatFmt.setForeground(ink(m_theme, 0.72));
    beatFmt.setFontWeight(600);
    static const QRegularExpression beatRe(QStringLiteral("\\[[1-4]\\*?\\]"));
    for (auto it = beatRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(m.capturedStart(), m.capturedLength(), beatFmt);
    }

    QTextCharFormat clapFmt;
    clapFmt.setForeground(ink(m_theme, 0.85));
    clapFmt.setFontWeight(600);
    static const QRegularExpression clapRe(
        QStringLiteral("(?:3\\*|CLAP\\+ADLIB|SILÊNCIO TOTAL[^\\]]*|CORTE TOTAL[^\\]]*)"));
    for (auto it = clapRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(m.capturedStart(), m.capturedLength(), clapFmt);
    }
}

void RapHighlighter::highlightMetaCues(const QString &text) {
    QTextCharFormat base;
    base.setForeground(ink(m_theme, 0.45));
    setFormat(0, text.size(), base);

    // Bar markers (C09, C36-C40).
    QTextCharFormat barTagFmt;
    barTagFmt.setForeground(ink(m_theme, 0.72));
    static const QRegularExpression barTagRe(QStringLiteral("\\bC\\d{2}(?:-C\\d{2})?\\b"));
    for (auto it = barTagRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(m.capturedStart(), m.capturedLength(), barTagFmt);
    }

    // Chords (EbMaj7, Fm9, DbMaj7, Cm7).
    QTextCharFormat chordFmt;
    chordFmt.setForeground(ink(m_theme, 0.45));
    static const QRegularExpression chordRe(
        QStringLiteral("\\b[A-G][b#]?(?:Maj7|maj7|m9|m7|m|7|6/9)?\\b"));
    for (auto it = chordRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        if (m.captured().size() >= 2)
            setFormat(m.capturedStart(), m.capturedLength(), chordFmt);
    }

    // 808 and BPM telemetry.
    QTextCharFormat bassFmt;
    bassFmt.setForeground(ink(m_theme, 0.72));
    static const QRegularExpression bassRe(
        QStringLiteral("\\b(?:808|SEM 808|125\\.0 BPM|\\d{2,3}(?:\\.\\d+)?\\s*BPM|[0-9]+:[0-9]{2}(?:\\.[0-9])?)\\b"));
    for (auto it = bassRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(m.capturedStart(), m.capturedLength(), bassFmt);
    }

    // Highlight rule lead-ins (> Regra...) in neutral ink.
    if (text.trimmed().startsWith(u'>')) {
        QTextCharFormat tipFmt;
        tipFmt.setForeground(ink(m_theme, 0.72));
        tipFmt.setFontItalic(true);
        setFormat(0, text.size(), tipFmt);
    }

    // Critical alerts: neutral strong ink, no hue.
    QTextCharFormat alertFmt;
    alertFmt.setForeground(ink(m_theme, 0.85));
    alertFmt.setFontWeight(600);
    static const QRegularExpression alertRe(
        QStringLiteral("(?:>>>\\s*)?(?:MUTE TOTAL[^<\\n]*|CORTE SECO[^\\n]*|SILÊNCIO ABSOLUTO|A CAPELLA!?)"));
    for (auto it = alertRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(m.capturedStart(), m.capturedLength(), alertFmt);
    }
}

void RapHighlighter::highlightLyricCues(const QString &text, int startOffset) {
    const QString slice = text.mid(startOffset);

    // 1. Stressed CAPS syllables inside words (2+ consecutive uppercase letters) -> bold weight
    //    while preserving any underlying rhyme pill background.
    static const QRegularExpression capsRe(QStringLiteral("[A-ZÁÉÍÓÚÂÊÔÃÕÇ]{2,}"));
    for (auto it = capsRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        const int pos = startOffset + m.capturedStart();
        QTextCharFormat f = format(pos);
        f.setFontWeight(QFont::ExtraBold);
        setFormat(pos, m.capturedLength(), f);
    }

    // 2. Breath / silence cuts "//".
    QTextCharFormat pauseFmt;
    pauseFmt.setForeground(ink(m_theme, 0.85));
    pauseFmt.setFontWeight(QFont::Bold);
    static const QRegularExpression pauseRe(QStringLiteral("//"));
    for (auto it = pauseRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        setFormat(startOffset + m.capturedStart(), m.capturedLength(), pauseFmt);
    }

    // 3. Cross-bar enjambment arrows ">>>".
    QTextCharFormat enjFmt;
    enjFmt.setForeground(ink(m_theme, 0.72));
    enjFmt.setFontWeight(QFont::Bold);
    static const QRegularExpression enjRe(QStringLiteral(">>>"));
    for (auto it = enjRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        setFormat(startOffset + m.capturedStart(), m.capturedLength(), enjFmt);
    }

    // 4. Staccato plosive attack markers "!" before syllables.
    QTextCharFormat plosFmt;
    plosFmt.setForeground(ink(m_theme, 0.85));
    plosFmt.setFontWeight(QFont::Bold);
    static const QRegularExpression plosRe(QStringLiteral("!(?=[A-Za-zÀ-ÖØ-öø-ÿ])"));
    for (auto it = plosRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        setFormat(startOffset + m.capturedStart(), 1, plosFmt);
    }

    // 5. Parenthetical ad-libs "(humm)", "(yeah, yeah)", "(shhh)" -> italic subdued layer.
    QTextCharFormat adlibFmt;
    adlibFmt.setForeground(ink(m_theme, 0.45));
    adlibFmt.setFontItalic(true);
    static const QRegularExpression adlibRe(QStringLiteral("\\([^)\\n]+\\)"));
    for (auto it = adlibRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        setFormat(startOffset + m.capturedStart(), m.capturedLength(), adlibFmt);
    }

    // 6. Voice directives like [VOZ SECA], [SILÊNCIO -> DROP REFRÃO 2].
    QTextCharFormat dirFmt;
    dirFmt.setForeground(ink(m_theme, 0.85));
    dirFmt.setFontWeight(QFont::Bold);
    static const QRegularExpression dirRe(
        QStringLiteral("\\[(?:VOZ SECA|SILÊNCIO|SILENCIO|CORTE TOTAL|DEIXE O BEAT|[0-9]+\\s+tempo)[^\\]]*\\]"));
    for (auto it = dirRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        setFormat(startOffset + m.capturedStart(), m.capturedLength(), dirFmt);
    }
}
