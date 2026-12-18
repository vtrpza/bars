# ADR 001 — Structure plan v1 (.bars.json), song-map boundary and CLI

Status: accepted for the structure-cues PoC, branch `feat/structure-cues`; amended by ADR 002 (`docs/adr-youtube-playback.md`) — optional `youtube` field, CLI success `youtube` key and the `Ctrl+L` / `Ctrl+Shift+Space` shortcuts. **Amended 2026-12-18** (product contract `docs/plan-bpm.md`): a plan's `bpm` sets the editor's working BPM on plan adoption — see the Update note in §4 and §9. Product contract: `docs/poc-song-map.md`.
Machine-readable schema: `share/structure-plan.schema.json` (one-for-one with §1). Implementer cards quote this document verbatim.

## 0. Modules and dependency direction

```
.bars.json ─► StructurePlan::parseFile/parseJson ─► Plan | ParseError     src/structureplan.{h,cpp}
lyrics text ─► StructurePlan::computeProgress(plan, text, cursorLine) ─► Progress
Backend (src/backend.{h,cpp}): owns plan state, sidecar rule, QVariantList model ──► QML (bindings only)
main.cpp CLI (plan-validate/--help/--version): calls StructurePlan directly, no Backend, no GUI
```

`src/structureplan.{h,cpp}` depends on **QtCore only**; it never includes `backend.h`, `theme.h`, `filepicker.h`, `phonetics.h`, Gui/Quick/Qml or `QTextDocument`. It takes `documentText` + 0-based `cursorLine` and speaks line numbers only. Backend depends on StructurePlan (never the reverse). QML never parses JSON, reads plan files or computes progress.

## 1. `.bars.json` format v1

UTF-8, one JSON object, no comments, no trailing data. Strict: unknown fields are errors.

| Field | Type | Req | Rule |
|---|---|---|---|
| `schema` | string | yes | exactly `"bars.structure-plan/v1"` |
| `title` | string | yes | 1–120 chars, ≥1 non-whitespace char; stored verbatim |
| `bpm` | integer | no | 60–220 inclusive (matches `Backend::setBpm` clamp); absent → `Plan::bpm = 0`; present → sets the editor working BPM on plan adoption (**Update 2026-12-18 — see `docs/plan-bpm.md`**) |
| `youtube` | string | no | YouTube URL validated by `YouTubeUrl::validate` (ADR 002 §2): http(s) YouTube host + 11-char id, 1–2048 code points, trimmed value stored; absent → `Plan::youtube = ""` |
| `sections` | array | yes | 1–32 objects in plan order |
| `sections[].label` | string | yes | 1–80 chars, ≥1 non-whitespace char; stored verbatim |
| `sections[].kind` | string | yes | one of `intro`, `verse`, `chorus`, `bridge`, `interlude`, `outro` |
| `sections[].bars` | integer | yes | 0–64 inclusive; 0 encodes the *No bars* divider |
| `sections[].hint` | string | no | 0–200 chars; absent → `""`; parsed, never rendered |

Integer = `isDouble() && std::floor(v) == v` (`8.0` ok; `8.5` and `"8"` are `invalid_type`). Duplicate keys are not detected: `QJsonDocument` keeps the last value (documented limitation; the result is still validated).
**Caps and why:** file ≤ 65 536 bytes (a 32-section plan is ~3 KiB; bounds parse work on untrusted AI output); sections 1–32 (real songs 8–14; 0 sections is indistinguishable from "no plan"); bars 0–64 (0 = divider, 64 = four 16-bar blocks); label 80 (fits the narrowest strip); hint 200, title 120, bpm 60–220.

```json
{
  "schema": "bars.structure-plan/v1",
  "title": "Fita na Moqueta",
  "bpm": 125,
  "sections": [
    { "label": "Intro", "kind": "intro", "bars": 4 },
    { "label": "Verso 1", "kind": "verse", "bars": 8, "hint": "Entrar seco no 808, sem ad-lib" },
    { "label": "Refrão", "kind": "chorus", "bars": 8 },
    { "label": "Verso 2", "kind": "verse", "bars": 8 },
    { "label": "Ponte", "kind": "bridge", "bars": 4 },
    { "label": "Outro", "kind": "outro", "bars": 2 }
  ]
}
```

**Validation order, first error wins:** (1) file exists → readable → ≤ 64 KiB; (2) JSON parses; (3) root is an object; (4) per object: unknown keys in `QJsonObject::keys()` order (alphabetical) → missing required fields in table order → present fields in table order (root: `schema`, `title`, `bpm`, `youtube`, `sections`). Paths are JSONPath-like, 0-based: `$`, `$.bpm`, `$.sections[2].bars`; file-level errors use `$`. Messages exclude the file name; callers prefix it (§6). ADR 002 §5.1/§5.2 add the `youtube` rows below and the ADR 002 §5.2 CLI key.

| Invalid input | `code` | `fieldPath` | Exact `message` |
|---|---|---|---|
| `"schema": "bars.structure-plan/v2"` | `invalid_value` | `$.schema` | `$.schema: unsupported schema, expected bars.structure-plan/v1` |
| no `schema` key | `missing_field` | `$.schema` | `$.schema: required field is missing` |
| root is `[]` | `invalid_type` | `$` | `$: must be an object` |
| `"sections": {}` | `invalid_type` | `$.sections` | `$.sections: must be an array` |
| `"sections": []` | `out_of_range` | `$.sections` | `$.sections: must have between 1 and 32 sections` |
| section has `"color": "#fff"` | `unknown_field` | `$.sections[0].color` | `$.sections[0].color: unknown field` |
| section has no `bars` | `missing_field` | `$.sections[0].bars` | `$.sections[0].bars: required field is missing` |
| `"bars": "8"` or `8.5` | `invalid_type` | `$.sections[0].bars` | `$.sections[0].bars: must be an integer` |
| `"bars": 65` | `out_of_range` | `$.sections[0].bars` | `$.sections[0].bars: must be between 0 and 64` |
| `"kind": "refrao"` | `invalid_value` | `$.sections[0].kind` | `$.sections[0].kind: must be one of: intro, verse, chorus, bridge, interlude, outro` |
| `"label": "   "` or `""` | `empty_value` | `$.sections[0].label` | `$.sections[0].label: must not be blank` |
| label with 81 chars | `out_of_range` | `$.sections[0].label` | `$.sections[0].label: must be at most 80 characters` |
| `"title": 7` | `invalid_type` | `$.title` | `$.title: must be a string` |
| `"bpm": 300` | `out_of_range` | `$.bpm` | `$.bpm: must be between 60 and 220` |
| `"youtube": 7` | `invalid_type` | `$.youtube` | `$.youtube: must be a string` |
| `youtube` with 2049 chars | `out_of_range` | `$.youtube` | `$.youtube: must be at most 2048 characters` |
| `"youtube": "https://example.com/x"` (or blank / bad id) | `invalid_value` | `$.youtube` | `$.youtube: must be a YouTube URL` |
| body is `{` | `invalid_json` | `$` | `invalid JSON at line 1, column 2` |
| missing / unreadable / >64 KiB file | `file_not_found` / `file_unreadable` / `file_too_large` | `$` | `plan file not found` / `plan file cannot be read` / `plan file exceeds 64 KiB` |

`invalid_json` line/column are 1-based from `QJsonParseError::offset` (UTF-8 byte offset): line = 1 + newlines before offset; column = 1 + bytes since the last newline (`{` → offset 1 → line 1, column 2; verified Qt 6).

## 2. Document ↔ plan mapping (deterministic, one rule set)

Split `documentText` on `\n` into 0-based lines. Three classes, tested in order: **blank** (`trimmed().isEmpty()`); **marker candidate** matching `^\s*\[([^\[\]]{1,80})\]\s*$` with Unicode whitespace (same whitespace set as `trimmed()`; bracket text = raw label); **content** (else).
**Normalization `norm(s)`** (comparison only): trim → NFKD decompose → delete combining marks (`Mark_NonSpacing`, `Mark_SpacingCombining`) → case-fold → collapse internal whitespace to one space. So `[ refrao ]`, `[REFRÃO]`, `[Refrão]` match plan label `"Refrão"`. Numbering is not stripped (`"Verso 1"` ≠ `"Verso"`); display labels stay verbatim. **Mode selection:** marker mode iff ≥1 marker candidate matches (by norm) ≥1 plan label; else positional mode. Recomputed from the document, never stored.

**Marker mode.** Walk lines with `used[i] = false`, `current = -1`:
- marker candidate: bind to the lowest plan index `i` with `!used[i]` and equal norms → `used[i]=true`, `current=i`, `startLine=endLine=line`; none matches → `current=-1` (previous range ended at `line-1`). Every marker line is a boundary and never fills, matched or not.
- blank or content line: if `current ≥ 0`, extend `endLine = line`; content counts, blank does not. If `current < 0`, the line maps to no section (active none, counted nowhere).
- unmatched plan sections keep `startLine = endLine = -1`, `filledBars = excessBars = 0`, state `empty` (or `no_bars` when `bars == 0`).

**Positional mode.** Walk sections in plan order, `offset = 0`: a non-last section owns physical lines `[offset, offset + bars - 1]`, the last section owns the tail `[offset, N-1]`; `offset += bars`. Blank and marker lines inside a range occupy positions and stay unfilled; only content lines count. A non-last `bars == 0` section owns nothing and reports `startLine = endLine = -1` with state `no_bars` (never `startLine > endLine`); a last `bars == 0` section still owns the tail range but counts nothing; any other section with `startLine > N-1` is unmapped (`-1`; state `empty`, or `no_bars` when `bars == 0`).

**Counts and states (both modes).** With `c` = content lines in the range, `bars` = target: `filledBars = bars == 0 ? 0 : min(bars, c)`; `excessBars = bars == 0 ? 0 : max(0, c - bars)` (content lines in a 0-bar range count nowhere); `state` = `no_bars` if `bars == 0`, else `empty` if `filledBars == 0`, else `in_progress` if `filledBars < bars`, else `complete`. `activeSection` = the plan index whose inclusive `[startLine, endLine]` contains `cursorLine` (ranges are disjoint), else `-1`; blank lines inside a range and a section's own marker line are active.

**Worked examples.** Plan `Intro(2), Verso(2), Refrão(2)`; notation `filled/excess state [start,end]`.
With markers, blank gap, over target:
```
0 [Intro]   1 a letra abre   2 (blank)   3 fecha a entrada   4 [Verso]   5 rima um
6 [Refrão]  7 canta um       8 canta dois  9 canta três
```
Intro c=2 → `2/0 complete [0,3]`; Verso c=1 → `1/0 in_progress [4,5]`; Refrão c=3 → `2/1 complete [6,9]`. Cursor line 2 → Intro active; line 9 → Refrão active.
No markers, 8 content lines 0–7: Intro `[0,1] 2/0 complete`; Verso `[2,3] 2/0 complete`; Refrão `[4,7]` (tail) `2/2 complete`. No markers, 3 content lines 0–2: Intro `[0,1] 2/0 complete`; Verso `[2,2] 1/0 in_progress`; Refrão offset 4 > 2 → unmapped `0/0 empty startLine -1`.
Tolerance, unmatched marker, duplicate labels:
```
0 [ intro ]  1 linha  2 [Ponte]  3 nada  4 [REFRAO]  5 um  6 dois  7 tres
```
Intro `[0,1] 1/0 in_progress`; Verso unmapped `empty`; Refrão `[4,7] 2/1 complete`; lines 2–3 map to no section (active none). With two plan sections labelled `"Refrão"`, the first `[Refrão]` binds the first, the second binds the second, a third is unmatched.

## 3. Backend/QML boundary

`src/structureplan.h` (locked names, QtCore only):

```cpp
#include "youtubeurl.h"   // ADR 002 §2: YouTubeUrl::validate, kMaxUrlChars
namespace StructurePlan {
inline constexpr int kMaxFileBytes = 65536, kMaxSections = 32, kMaxBarsPerSection = 64;
inline constexpr int kMaxLabelChars = 80, kMaxHintChars = 200, kMaxTitleChars = 120;
inline constexpr int kMaxYoutubeChars = YouTubeUrl::kMaxUrlChars; // 2048
inline constexpr int kMinBpm = 60, kMaxBpm = 220;
enum class Kind { Intro, Verse, Chorus, Bridge, Interlude, Outro };
struct Section { QString label; Kind kind = Kind::Verse; int bars = 0; QString hint; };
struct Plan { QString title; int bpm = 0; QString youtube; QVector<Section> sections; }; // bpm 0, youtube "" = absent
struct ParseError { QString code; QString fieldPath; QString message; };
struct ParseResult { bool ok = false; Plan plan; ParseError error; };
struct SectionProgress {
    QString label, kind, hint, state;      // kind: ASCII name; state: empty|in_progress|complete|no_bars
    int targetBars = 0, filledBars = 0, excessBars = 0;
    int startLine = -1, endLine = -1;      // 0-based inclusive; -1 = unmapped
};
struct Progress { QVector<SectionProgress> sections; int activeSection = -1; };
ParseResult parseJson(const QByteArray &json);
ParseResult parseFile(const QString &path);
QString kindName(Kind kind);
bool kindFromName(const QString &name, Kind *out);
Progress computeProgress(const Plan &plan, const QString &documentText, int cursorLine);
} // namespace StructurePlan
```

```cpp
// Backend additions (exact)
Q_PROPERTY(bool hasPlan READ hasPlan NOTIFY planChanged)
Q_PROPERTY(QString planPath READ planPath NOTIFY planChanged)     // active plan file, "" when none
Q_PROPERTY(QString planTitle READ planTitle NOTIFY planChanged)
Q_PROPERTY(QVariantList songMap READ songMap NOTIFY songMapChanged)
Q_PROPERTY(int activeSectionIndex READ activeSectionIndex NOTIFY songMapChanged)
Q_INVOKABLE bool loadPlan(const QString &path);   // explicit; false keeps previous plan + sets errorMessage
Q_INVOKABLE void requestLoadPlan();               // picker, then loadPlan()
Q_INVOKABLE void clearPlan();                     // hides plan; document and disk untouched
Q_INVOKABLE int sectionStartPosition(int index) const; // char offset for jump; -1 if unmapped/no document
signals: void planChanged(); void songMapChanged();
```

`songMap`: one `QVariantMap` per plan section in plan order, keys exactly `label` (QString verbatim), `kind` (QString enum name), `hint` (QString, ""), `targetBars` (int), `filledBars` (int), `excessBars` (int), `state` (QString ASCII key), `startLine` (int), `endLine` (int), `active` (bool); empty list when no plan. QML maps `state`/`kind` keys to translated text itself and never parses.
`requestLoadPlan()` reuses the existing picker without touching it: Backend sets a `m_pickerForPlan` flag, calls `m_picker->openFile(tr("Open structure plan"), currentDirectory())`; the existing `openChosen` lambda routes to `loadPlan(path)` when set, else `openPath(path)`; the flag resets on `openChosen`/`failed`. `FilePicker`, `PortalFilePicker` and `FakeFilePicker` are unchanged.
**Recompute.** `rebuildSongMap()` calls `computeProgress(m_plan, currentRawText(), m_cursorLine)`, converts to `QVariantList` + `activeSectionIndex`, and emits `songMapChanged()` only if either changed. It runs after `runAnalysis()` (edits via the existing 45 ms `m_analyzeDebounce`, open, new document, BPM change), after `updateCursorPosition()` (reuses `m_cursorLine`), on successful `loadPlan()`, on `clearPlan()`, and after sidecar resolution in `openPath()`. `planChanged()` fires only when plan or `planPath` changes. `sectionStartPosition(i)` uses `m_doc->findBlockByNumber(startLine).position()` (raw-text offset when no doc); QML sets `editor.cursorPosition`, scrolls via existing `ensureCursorVisible`, focuses the editor.

## 4. Sidecar and explicit load

- **Discovery:** for lyrics absolute path `P`, the single sidecar path is `P + ".bars.json"` (`/tmp/sample.txt` → `/tmp/sample.txt.bars.json`). No directory scan, no file watching.
- **`openPath(P)` always re-resolves the plan:** clear the current plan (any source); if the sidecar exists parse it. Valid → adopt (`planPath` = sidecar path). Missing → empty state, no error. Invalid → empty state + `errorMessage` naming the sidecar file and first error; lyrics load normally, `openPath` returns `true`, writing continues. A failed `openPath` changes nothing, including the plan.
- **Explicit `loadPlan(path)`** replaces the active plan (sidecar or previous explicit) and holds until the next `openPath`, `newDocument`, `clearPlan` or `loadPlan`; it never changes `m_filePath`. Invalid explicit load keeps the previous plan, sets `errorMessage`, returns `false`.
- **Precedence:** the most recent successful `loadPlan()` outranks the sibling for the current document; opening another lyrics file discards it and re-evaluates the new sibling. `saveToPath()` and edits never re-read the sidecar; `newDocument()` clears the plan.
- Loading/replacing/clearing never edits text, dirty flag, file path, BPM, metronome or unsaved prompt — **BPM/metronome clause amended 2026-12-18 for a plan carrying `bpm`; see the Update note below.**
- The offscreen look harness needs nothing extra: `omarchy agent look app -- ./build/bars sample.txt` calls `openPath` and picks up `sample.txt.bars.json`.

> **Update 2026-12-18 — plan bpm sets the editor BPM — see `docs/plan-bpm.md`.** This narrows the BPM/metronome clause above for one case only: a successful adoption of a plan that carries `bpm` (sidecar auto-adopt in `openPath`, or explicit `loadPlan(path)` success) sets the editor's working BPM to the plan's `bpm` (already validated 60–220) and retimes a running metronome/pulse to the new interval; the plan `bpm` outranks an inline BPM header in the lyric text. Everything else is unchanged: a plan without `bpm`, `clearPlan()`, `newDocument()`, opening a document with no valid sidecar plan, and every failure path leave BPM, metronome, dirty flag, file path, lyric text and unsaved prompt untouched; a manual BPM change sticks until the next plan adoption (reopening the file or loading the plan again — including the same unchanged plan — re-applies the plan `bpm`); plan adoption never opens a panel, moves focus or marks the document dirty. Product contract with the per-event table: `docs/plan-bpm.md`. Settled by Product Manager (task `t_c14a5684`).

## 5. CLI

`main()` inspects raw `argv[1]` **before** constructing any Qt application: `plan-validate` → set `QT_QPA_PLATFORM=offscreen` if unset, construct `QCoreApplication` only, run validator, return its code; `--help`/`-h` → help to stdout, return 0 (no application object); `--version`/`-v` → `bars 0.1.0\n` to stdout, return 0; anything else → existing GUI path unchanged (`bars [file]`, `QGuiApplication`, `QCommandLineParser`). Extra arguments after `--help`/`--version` are ignored.
`bars plan-validate <path> [--json]` (`--json` accepted before or after the path). Missing path, more than one path or unknown option → stderr `error: usage: bars plan-validate <path> [--json]\n`, exit **2**, never JSON.

| Invocation | stdout | stderr | exit |
|---|---|---|---|
| `plan-validate ok.bars.json` | `OK: Fita na Moqueta (6 sections)\n` | empty | 0 |
| `plan-validate ok.bars.json --json` | `{"bpm":125,"ok":true,"sections":6,"title":"Fita na Moqueta","youtube":null}\n` | empty | 0 |
| `plan-validate bad.bars.json` | empty | `error: /p/bad.bars.json: $.sections[0].bars: required field is missing\n` | 1 |
| `plan-validate bad.bars.json --json` | `{"code":"missing_field","message":"$.sections[0].bars: required field is missing","ok":false,"path":"$.sections[0].bars"}\n` | empty | 1 |

JSON is one compact UTF-8 line from `QJsonDocument::toJson(Compact)`; Qt sorts keys, so key order is not part of the contract. Success keys `ok`, `title`, `bpm` (number or `null` when absent), `sections` (count), `youtube` (string or `null` when absent, ADR 002 §5.2). Failure keys `ok`, `code`, `path` (field path), `message`; file-level failures use `path` `$`. The CLI never installs `Translator`: output is always the English source text (scripts use codes and exit codes), while its literals are `tr()`-visible so the catalog test forces translations (§6).

## 6. Errors and i18n

Stable ASCII codes: `file_not_found`, `file_unreadable`, `file_too_large`, `invalid_json`, `missing_field`, `unknown_field`, `invalid_type`, `invalid_value`, `empty_value`, `out_of_range`. `ParseError.message` is built inside `StructurePlan::parse*` with `Q_DECLARE_TR_FUNCTIONS(StructurePlan)` literals:

`plan file not found` · `plan file cannot be read` · `plan file exceeds 64 KiB` · `invalid JSON at line %1, column %2` · `%1: required field is missing` · `%1: unknown field` · `%1: must be a string` · `%1: must be an integer` · `%1: must be an object` · `%1: must be an array` · `%1: must be one of: intro, verse, chorus, bridge, interlude, outro` · `%1: unsupported schema, expected bars.structure-plan/v1` · `%1: must not be blank` · `%1: must be between %2 and %3` · `%1: must be at most %2 characters` · `%1: must have between %2 and %3 sections`

- GUI wrapper in Backend: `tr("Invalid plan %1: %2").arg(QFileInfo(planPath).fileName(), error.message)` through the existing `errorMessage`/`clearError()` banner — no new error channel; names file + field path.
- Picker title `tr("Open structure plan")`. UI card adds its own strings (placeholder, states, actions).
- CLI literals (main.cpp, `Q_DECLARE_TR_FUNCTIONS(BarsCli)`): help block, `OK: %1 (%2 sections)`, `error: %1: %2`, `error: usage: bars plan-validate <path> [--json]`.
- Every literal here plus UI strings must exist verbatim as keys in `src/i18n/{en,pt-BR,da,ar}.json`; the existing catalog tests fail otherwise.

## 7. Shortcut and placement

Existing shortcuts (all preserved): `F1`, `Ctrl+?`, `Ctrl+O`, `Ctrl+S`, `Ctrl+Shift+S`, `Ctrl+N`, `Ctrl+Q`, `Ctrl+H`, `Ctrl+D`, `Ctrl+Shift+D`, `Ctrl+R`, `Ctrl+Space`, `Ctrl+T`, `Ctrl+Up`, `Ctrl+Down`, `Ctrl+=`, `Ctrl++`, `Ctrl+-`, `Ctrl+0`, `Alt+Z`. **New: `Ctrl+P` → `backend.requestLoadPlan()`** (plan/plano, unused, no bare letter). Clear plan has no global shortcut (map-local action). Add `Ctrl+P` to the F1/Ctrl+? overlay Repeater and the README table. **New: `Ctrl+M` → `toggleSongMapFocus()`** (map/mapa, unused): moves focus into the song map so cards are operable with `Left`/`Right`/`Return`/`Space`, and pressing `Ctrl+M` again or `Esc` returns focus to the editor (the editor consumes `Tab`, so this is the keyboard route into the map). Add `Ctrl+M` to the F1/Ctrl+? overlay Repeater and the README table.
**Placement:** an always-present horizontal strip in the centre column, directly above the `RowLayout` holding `GutterItem` + the editor `Flickable` (inside the existing centre `Item`), full centre width; the empty placeholder uses the same strip. Stencil pane and inspector keep their columns, so the strip never overlaps gutter, editor, stencil, inspector, error banner or status bar. Height, wrap/scroll and visuals belong to the UI card; it must keep the editor usable at 760x500 with stencil split and inspector open. **ADR 002 §7 adds the transport strip directly below this song-map strip (same centre column), plus `Ctrl+L` and `Ctrl+Shift+Space`.**

## 8. Test plan (write each test RED first)

`tests/bars_tests.cpp`, `BarsTests` slots (existing and catalog tests stay green):
- **Parser:** `structurePlanParsesCanonicalExample`, `structurePlanReportsMissingAndUnknownFields`, `structurePlanRejectsInvalidTypesAndValues`, `structurePlanEnforcesCountsAndRanges`, `structurePlanReportsMalformedJsonAndFiles`.
- **Mapping/progress:** `structurePlanMapsMarkerModeSections`, `structurePlanMarkerMatchingToleratesCaseAccentsWhitespace`, `structurePlanFallsBackToPositionalMapping`, `structurePlanCountsFilledExcessAndStates`, `structurePlanComputesActiveSectionFromCursor`.
- **Backend integration:** `backendLoadsPlanAndRecomputesSongMapOnEdits`, `backendDiscoversSidecarOnOpenAndClearsOnDocumentChange`, `backendExplicitLoadTakesPrecedenceAndClearHidesPlan`, `backendKeepsPreviousPlanOnInvalidLoad`, `backendPlanDoesNotTouchDocumentOrDirtyState`, `backendSectionStartPositionAndActiveTracking`.
- **CLI via QProcess** (`applicationDirPath() + "/bars"`, no DISPLAY/WAYLAND_DISPLAY, `QT_QPA_PLATFORM=offscreen`): `cliPlanValidateAcceptsValidPlan`, `cliPlanValidateRejectsInvalidPlan`, `cliPlanValidateUsageErrorsExitTwo`, `cliHelpAndVersionWorkHeadless`.
- **Window/QML (UI card):** `songMapWindowShowsPlanAndTracksTyping`, `songMapWindowJumpsToSectionAndShowsErrors`. ADR 002 §8 lists the YouTube-playback slots (URL, fake-player IPC, parser `youtube`, CLI, backend, transport window).

## 9. Alternatives rejected, invariants, revisit

- **Lenient unknown fields** — rejected: a typo like `"bar": 8` would silently mean 0 bars; strict rejection with `$.sections[0].bar: unknown field` gives one-shot correction. Cost: new metadata needs parser+schema.
- **YAML/Markdown plan** — rejected: `QJsonDocument` is already in QtCore; JSON Schema publishes the contract.
- **Positional-only or markers-only mapping** — rejected: positional-only misreports progress after edits; markers-only leaves marker-less lyrics unmapped. Two modes, one count/state rule.
- **Watching the sidecar** — deferred: races atomic saves for little PoC value; re-open or `loadPlan` re-reads.
- **Parsing/progress in QML, or a new FilePicker signal** — rejected: loses single-source rules with `plan-validate` and widens the picker interface for one caller.
- **Invariants on every plan failure path:** lyric text, dirty flag, `filePath`, BPM, metronome and unsaved prompt stay untouched; previous plan survives invalid explicit load; invalid sidecar leaves empty state + error and `openPath` still succeeds; QML never sees a partial plan; missing sidecar is silent. **(Update 2026-12-18: on a *successful* adoption of a plan carrying `bpm`, the editor BPM and a running metronome's interval change per `docs/plan-bpm.md`; this failure-path invariant is unchanged.)**
- **Revisit when:** plans carry per-bar targets or multiple plans; a chat-AI round-trip shows strictness causes systematic failures; sidecars must live outside the lyrics directory.
