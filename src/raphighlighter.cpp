#include "raphighlighter.h"

#include <QRegularExpression>
#include <QTextBlock>

#include "theme.h"

namespace {

// Pull a named color from the Omarchy theme with safe fallback.
QColor themeColor(const Theme *theme, const QString &key, const QColor &fallback) {
    if (!theme)
        return fallback;
    const QVariant v = theme->colors().value(key);
    return v.isValid() ? v.value<QColor>() : fallback;
}

// Ensure sufficient legibility on light themes by slightly deepening bright pastel tones.
QColor legibleColor(const QColor &c, bool lightTheme) {
    if (!lightTheme)
        return c;
    return c.darker(135);
}

} // namespace

RapHighlighter::RapHighlighter(QTextDocument *parent, Theme *theme)
    : QSyntaxHighlighter(parent), m_theme(theme) {
    if (m_theme)
        connect(m_theme, &Theme::changed, this, &RapHighlighter::refreshPalette);
}

QColor RapHighlighter::familyColor(const Theme *theme, int slot) {
    static const char *keys[6] = {"cyan", "magenta", "green", "yellow", "red", "blue"};
    static const char *fallbacks[6] = {"#7dcfff", "#bb9af7", "#9ece6a", "#e0af68", "#f7768e", "#7aa2f7"};
    const int idx = ((slot % 6) + 6) % 6;
    const QColor base = themeColor(theme, QLatin1String(keys[idx]), QColor(fallbacks[idx]));
    return legibleColor(base, theme && theme->light());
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

void RapHighlighter::refreshPalette() {
    rehighlight();
}

QTextCharFormat RapHighlighter::makeRhymeFormat(int slot) const {
    const QColor fg = familyColor(m_theme, slot);
    QColor bg = fg;
    bg.setAlpha(m_theme && m_theme->light() ? 38 : (m_dimmed ? 28 : 44));

    QTextCharFormat fmt;
    fmt.setForeground(m_dimmed ? fg.darker(115) : fg);
    fmt.setBackground(bg);
    fmt.setFontWeight(QFont::DemiBold);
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

    if (m_mode == RhymesMode) {
        if (la.kind == Phonetics::LineKind::Section) {
            QTextCharFormat secFmt;
            secFmt.setForeground(legibleColor(m_theme ? m_theme->accent() : QColor("#7aa2f7"),
                                              m_theme && m_theme->light()));
            secFmt.setFontWeight(QFont::Bold);
            setFormat(0, text.size(), secFmt);
            return;
        }
        if (la.kind == Phonetics::LineKind::Lyric) {
            for (const Phonetics::WordToken &t : la.tokens) {
                if (t.colorSlot >= 0 && t.start >= 0 && t.start + t.length <= text.size())
                    setFormat(t.start, t.length, makeRhymeFormat(t.colorSlot));
            }
        }
        return;
    }

    highlightStencilLine(text, la);
}

void RapHighlighter::highlightStencilLine(const QString &text, const Phonetics::LineAnalysis &la) {
    const bool light = m_theme && m_theme->light();
    const QColor muted = themeColor(m_theme, QStringLiteral("muted"), QColor("#5c5c66"));
    const QColor accent = legibleColor(m_theme ? m_theme->accent() : QColor("#7aa2f7"), light);

    switch (la.kind) {
    case Phonetics::LineKind::Blank:
        return;

    case Phonetics::LineKind::Divider: {
        QTextCharFormat fmt;
        fmt.setForeground(muted);
        setFormat(0, text.size(), fmt);
        return;
    }

    case Phonetics::LineKind::Section: {
        QTextCharFormat fmt;
        fmt.setForeground(accent);
        fmt.setFontWeight(QFont::Bold);
        QColor tint = accent;
        tint.setAlpha(light ? 26 : 30);
        fmt.setBackground(tint);
        setFormat(0, text.size(), fmt);
        return;
    }

    case Phonetics::LineKind::Grid:
        highlightGridLine(text);
        return;

    case Phonetics::LineKind::Meta:
        highlightMetaCues(text);
        return;

    case Phonetics::LineKind::Lyric: {
        // Dim prefix ("Guia :" or "C33 [EbMaj7 | 808] :") while keeping bar tags readable.
        if (la.lyricStart > 0) {
            QTextCharFormat prefixFmt;
            prefixFmt.setForeground(muted);
            setFormat(0, la.lyricStart, prefixFmt);
            highlightMetaCues(text.left(la.lyricStart));
        }

        // First apply automatic PT-BR vowel-rhyme pill highlights.
        for (const Phonetics::WordToken &t : la.tokens) {
            if (t.colorSlot >= 0 && t.start >= 0 && t.start + t.length <= text.size())
                setFormat(t.start, t.length, makeRhymeFormat(t.colorSlot));
        }

        // Layer stencil delivery cues (CAPS stresses, // pauses, >>> enjambments, ad-libs, mutes).
        highlightLyricCues(text, la.lyricStart);
        return;
    }
    }
}

void RapHighlighter::highlightGridLine(const QString &text) {
    const bool light = m_theme && m_theme->light();
    const QColor muted = themeColor(m_theme, QStringLiteral("muted"), QColor("#5c5c66"));
    const QColor cyan = legibleColor(themeColor(m_theme, QStringLiteral("cyan"), QColor("#7dcfff")), light);
    const QColor red = legibleColor(themeColor(m_theme, QStringLiteral("red"), QColor("#f7768e")), light);
    const QColor yellow = legibleColor(themeColor(m_theme, QStringLiteral("yellow"), QColor("#e0af68")), light);

    QTextCharFormat base;
    base.setForeground(muted);
    setFormat(0, text.size(), base);

    // Highlight strong hits 'X' in beat grids.
    QTextCharFormat hitFmt;
    hitFmt.setForeground(cyan);
    hitFmt.setFontWeight(QFont::Bold);
    static const QRegularExpression hitRe(QStringLiteral("(?<![A-Za-z])X(?![A-Za-z])"));
    for (auto it = hitRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(m.capturedStart(), m.capturedLength(), hitFmt);
    }

    // Highlight beat numbers [1] [2] [3*] [4] and clap marker 3*.
    QTextCharFormat beatFmt;
    beatFmt.setForeground(yellow);
    beatFmt.setFontWeight(QFont::DemiBold);
    static const QRegularExpression beatRe(QStringLiteral("\\[[1-4]\\*?\\]"));
    for (auto it = beatRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(m.capturedStart(), m.capturedLength(), beatFmt);
    }

    QTextCharFormat clapFmt;
    clapFmt.setForeground(red);
    clapFmt.setFontWeight(QFont::Bold);
    static const QRegularExpression clapRe(QStringLiteral("(?:3\\*|CLAP\\+ADLIB|SILÊNCIO TOTAL[^\\]]*|CORTE TOTAL[^\\]]*)"));
    for (auto it = clapRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(m.capturedStart(), m.capturedLength(), clapFmt);
    }
}

void RapHighlighter::highlightMetaCues(const QString &text) {
    const bool light = m_theme && m_theme->light();
    const QColor muted = themeColor(m_theme, QStringLiteral("dark_foreground"),
                                    themeColor(m_theme, QStringLiteral("muted"), QColor("#6c7086")));
    const QColor blue = legibleColor(themeColor(m_theme, QStringLiteral("blue"), QColor("#7aa2f7")), light);
    const QColor green = legibleColor(themeColor(m_theme, QStringLiteral("green"), QColor("#9ece6a")), light);
    const QColor yellow = legibleColor(themeColor(m_theme, QStringLiteral("yellow"), QColor("#e0af68")), light);
    const QColor red = legibleColor(themeColor(m_theme, QStringLiteral("red"), QColor("#f7768e")), light);

    QTextCharFormat base;
    base.setForeground(muted);
    setFormat(0, text.size(), base);

    // Bar markers (C09, C36-C40) and chords (EbMaj7, Fm9, DbMaj7, Cm7).
    QTextCharFormat chordFmt;
    chordFmt.setForeground(blue);
    chordFmt.setFontWeight(QFont::Bold);
    static const QRegularExpression chordRe(
        QStringLiteral("\\b(?:C\\d{2}(?:-C\\d{2})?|[A-G][b#]?(?:Maj7|maj7|m9|m7|m|7|6/9)?)\\b"));
    for (auto it = chordRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        if (m.captured().size() >= 2)
            setFormat(m.capturedStart(), m.capturedLength(), chordFmt);
    }

    // 808 and BPM telemetry.
    QTextCharFormat bassFmt;
    bassFmt.setForeground(green);
    bassFmt.setFontWeight(QFont::Bold);
    static const QRegularExpression bassRe(
        QStringLiteral("\\b(?:808|SEM 808|125\\.0 BPM|\\d{2,3}(?:\\.\\d+)?\\s*BPM|[0-9]+:[0-9]{2}(?:\\.[0-9])?)\\b"));
    for (auto it = bassRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(m.capturedStart(), m.capturedLength(), bassFmt);
    }

    // Highlight rule lead-ins (> Regra...) in warm yellow.
    if (text.trimmed().startsWith(u'>')) {
        QTextCharFormat tipFmt;
        tipFmt.setForeground(yellow);
        tipFmt.setFontItalic(true);
        setFormat(0, text.size(), tipFmt);
    }

    // Critical alerts: MUTE TOTAL, CORTE SECO, SILÊNCIO ABSOLUTO, A CAPELLA.
    QTextCharFormat alertFmt;
    alertFmt.setForeground(red);
    alertFmt.setFontWeight(QFont::Bold);
    QColor alertBg = red;
    alertBg.setAlpha(light ? 30 : 40);
    alertFmt.setBackground(alertBg);
    static const QRegularExpression alertRe(
        QStringLiteral("(?:>>>\\s*)?(?:MUTE TOTAL[^<\\n]*|CORTE SECO[^\\n]*|SILÊNCIO ABSOLUTO|A CAPELLA!?)"));
    for (auto it = alertRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(m.capturedStart(), m.capturedLength(), alertFmt);
    }
}

void RapHighlighter::highlightLyricCues(const QString &text, int startOffset) {
    const bool light = m_theme && m_theme->light();
    const QColor orange = legibleColor(themeColor(m_theme, QStringLiteral("orange"), QColor("#ff9e64")), light);
    const QColor magenta = legibleColor(themeColor(m_theme, QStringLiteral("magenta"), QColor("#bb9af7")), light);
    const QColor yellow = legibleColor(themeColor(m_theme, QStringLiteral("yellow"), QColor("#e0af68")), light);
    const QColor red = legibleColor(themeColor(m_theme, QStringLiteral("red"), QColor("#f7768e")), light);
    const QColor muted = themeColor(m_theme, QStringLiteral("dark_foreground"),
                                    themeColor(m_theme, QStringLiteral("muted"), QColor("#6c7086")));

    const QString slice = text.mid(startOffset);

    // 1. Stressed CAPS syllables inside words (2+ consecutive uppercase letters) -> bold weight
    //    while preserving any underlying rhyme pill background!
    static const QRegularExpression capsRe(QStringLiteral("[A-ZÁÉÍÓÚÂÊÔÃÕÇ]{2,}"));
    for (auto it = capsRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        const int pos = startOffset + m.capturedStart();
        QTextCharFormat f = format(pos);
        f.setFontWeight(QFont::ExtraBold);
        if (!f.hasProperty(QTextFormat::ForegroundBrush)) {
            const QColor bright = themeColor(m_theme, QStringLiteral("bright_foreground"),
                                             m_theme ? m_theme->foreground() : QColor("#e6e6e9"));
            f.setForeground(bright);
        }
        setFormat(pos, m.capturedLength(), f);
    }

    // 2. Breath / silence cuts "//" -> bold warm orange so pauses are unmistakable.
    QTextCharFormat pauseFmt;
    pauseFmt.setForeground(orange);
    pauseFmt.setFontWeight(QFont::Bold);
    static const QRegularExpression pauseRe(QStringLiteral("//"));
    for (auto it = pauseRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        setFormat(startOffset + m.capturedStart(), m.capturedLength(), pauseFmt);
    }

    // 3. Cross-bar enjambment arrows ">>>" -> vivid magenta.
    QTextCharFormat enjFmt;
    enjFmt.setForeground(magenta);
    enjFmt.setFontWeight(QFont::Bold);
    static const QRegularExpression enjRe(QStringLiteral(">>>"));
    for (auto it = enjRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        setFormat(startOffset + m.capturedStart(), m.capturedLength(), enjFmt);
    }

    // 4. Staccato plosive attack markers "!" before syllables.
    QTextCharFormat plosFmt;
    plosFmt.setForeground(yellow);
    plosFmt.setFontWeight(QFont::Bold);
    static const QRegularExpression plosRe(QStringLiteral("!(?=[A-Za-zÀ-ÖØ-öø-ÿ])"));
    for (auto it = plosRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        setFormat(startOffset + m.capturedStart(), 1, plosFmt);
    }

    // 5. Parenthetical ad-libs "(humm)", "(yeah, yeah)", "(shhh)" -> italic subdued layer.
    QTextCharFormat adlibFmt;
    adlibFmt.setForeground(muted);
    adlibFmt.setFontItalic(true);
    static const QRegularExpression adlibRe(QStringLiteral("\\([^)\\n]+\\)"));
    for (auto it = adlibRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        setFormat(startOffset + m.capturedStart(), m.capturedLength(), adlibFmt);
    }

    // 6. Voice directives like [VOZ SECA], [SILÊNCIO -> DROP REFRÃO 2].
    QTextCharFormat dirFmt;
    dirFmt.setForeground(red);
    dirFmt.setFontWeight(QFont::Bold);
    QColor dirBg = red;
    dirBg.setAlpha(light ? 30 : 40);
    dirFmt.setBackground(dirBg);
    static const QRegularExpression dirRe(
        QStringLiteral("\\[(?:VOZ SECA|SILÊNCIO|SILENCIO|CORTE TOTAL|DEIXE O BEAT|[0-9]+\\s+tempo)[^\\]]*\\]"));
    for (auto it = dirRe.globalMatch(slice); it.hasNext();) {
        const auto m = it.next();
        setFormat(startOffset + m.capturedStart(), m.capturedLength(), dirFmt);
    }
}
