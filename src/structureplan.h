#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

#include "youtubeurl.h"

// Pure structure-plan parser and document-to-plan progress mapping.
// QtCore only: never includes Backend, Theme, FilePicker, Phonetics, Gui/Quick
// or QTextDocument. Line numbers are 0-based and inclusive.
namespace StructurePlan {

inline constexpr int kMaxFileBytes = 65536, kMaxSections = 32, kMaxBarsPerSection = 64;
inline constexpr int kMaxLabelChars = 80, kMaxHintChars = 200, kMaxTitleChars = 120;
inline constexpr int kMaxYoutubeChars = YouTubeUrl::kMaxUrlChars;
inline constexpr int kMinBpm = 60, kMaxBpm = 220;

enum class Kind { Intro, Verse, Chorus, Bridge, Interlude, Outro };

struct Section {
    QString label;
    Kind kind = Kind::Verse;
    int bars = 0;
    QString hint;
};

struct Plan {
    QString title;
    int bpm = 0; // 0 = absent
    QString youtube; // "" = absent
    QVector<Section> sections;
};

struct ParseError {
    QString code;
    QString fieldPath;
    QString message;
};

struct ParseResult {
    bool ok = false;
    Plan plan;
    ParseError error;
};

struct SectionProgress {
    QString label, kind, hint, state; // kind: ASCII name; state: empty|in_progress|complete|no_bars
    int targetBars = 0, filledBars = 0, excessBars = 0;
    int startLine = -1, endLine = -1; // 0-based inclusive; -1 = unmapped
};

struct Progress {
    QVector<SectionProgress> sections;
    int activeSection = -1;
};

ParseResult parseJson(const QByteArray &json);
ParseResult parseFile(const QString &path);
QString kindName(Kind kind);
bool kindFromName(const QString &name, Kind *out);
Progress computeProgress(const Plan &plan, const QString &documentText, int cursorLine);

} // namespace StructurePlan
