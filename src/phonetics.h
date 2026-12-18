#pragma once

#include <QColor>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace Phonetics {

enum class LineKind {
    Blank,
    Divider,
    Section,
    Grid,
    Meta,
    Lyric,
};

// Density band calibrated to half-time trap/pluggnb bars at ~115-135 BPM:
// 0 = none/meta, 1 = airy/melodic (1-8), 2 = conversational (9-11),
// 3 = technical/burst (12-16), 4 = dense/overflow (>16).
enum class DensityLevel {
    None = 0,
    Melodic = 1,
    Conversational = 2,
    Technical = 3,
    Overflow = 4,
};

struct WordToken {
    int start = 0;         // Character offset in the full line.
    int length = 0;        // Raw character length in the full line.
    QString cleanWord;     // Normalized lowercase word with diacritics preserved.
    int syllables = 0;
    QString rhymeKey;      // Normalized vowel skeleton from stressed syllable (e.g. "a-o", "i-a").
    QString displayFamily; // Pretty label (e.g. "Á-O", "Í-A").
    int colorSlot = -1;    // 0..5 when matched by a rhyme family, -1 otherwise.
    bool stopWord = false;
};

struct LineAnalysis {
    LineKind kind = LineKind::Blank;
    int lyricStart = 0; // Offset where spoken lyric text begins on this line.
    int syllables = 0;
    int plosives = 0;
    int liquids = 0;
    DensityLevel density = DensityLevel::None;
    QString barTag;     // e.g. "C09" when present on the line.
    QVector<WordToken> tokens;
    QString dominantFamily;
    int dominantColorSlot = -1;
};

struct RhymeFamilySummary {
    QString key;
    QString display;
    int colorSlot = 0;
    int occurrences = 0;
    QStringList words;
};

struct DocumentAnalysis {
    QVector<LineAnalysis> lines;
    QVector<RhymeFamilySummary> families;
    int totalLyricLines = 0;
    int detectedBpm = 0;
    QString detectedKey;
};

LineKind classifyLine(const QString &line, int *lyricStart = nullptr, QString *barTag = nullptr);
WordToken analyzeWord(const QString &rawWord, int startOffset);
int countLineSyllables(const QString &lyricSlice, QVector<WordToken> *outTokens = nullptr, int baseOffset = 0,
                       int *outPlosives = nullptr, int *outLiquids = nullptr);
DensityLevel densityForSyllables(int syllables, int bpm);
// When bpmOverridesHeader is true, an adopted plan bpm wins over any inline BPM header
// in the text for syllable-density computation (plan precedence).
DocumentAnalysis analyzeDocument(const QString &text, int bpm, bool bpmOverridesHeader = false);
QStringList suggestionsForFamily(const QString &rhymeKey, const QStringList &excludeWords = {});

} // namespace Phonetics
