# Bars — Nada (zero chrome) · implementation-ready design spec

Step 2 (guided) after `docs/design/audit.md` + `directions.html`; base direction **03 Nada**.
Gallery of every state: `docs/design/nada-states.html`. Open decisions: `questions-step2.md`.
Paths are relative to the app repo (`/home/vtrpza/Work/bars`, read-only this card). Verified against
`src/Main.qml`, `src/TransportStrip.qml`, `src/theme.{h,cpp}`, `src/i18n/*.json`,
`docs/adr-youtube-playback.md`, `README.md` at `80979f8`.

## 0. Defaults taken (each overridable — see questions-step2)
1. **Accent = here/now only** (active line tick+count, active section label, playhead/seek fill, active section fill, playing glyph); everything else neutral ink. Rhyme family = form (solid vs dotted underline); syllable density = weight.
2. **Song map** = summoned top panel (`Ctrl+M`); at rest only a 56 px hairline segment in the bottom line.
3. **Inspector** = summoned right overlay (`Ctrl+R`) — one quiet list, no cards.
4. **BPM / pulse / highlight**: `92 BPM` chip opens a 248 px popover (`Ctrl+B`); `Ctrl+T`, `Ctrl+Space`, `Ctrl+Up/Down`, `Ctrl+H` keep working unopened.
5. **Transport**: at rest the bottom line shows play glyph + `m:ss / m:ss`; its top 2 px rule is the seek track. URL, play button, seek slider, volume, loop = summoned bottom sheet (`Ctrl+L`); `Ctrl+Shift+Space` toggles playback anywhere.
6. **Stencil** = left overlay pane with a title micro-label, no header bar; off ⇒ editor full-bleed.
7. **Gutter** = syllable counts only; `Ln %1, Col %2` lives in the bottom line.
8. Lyric face = **reading sans** (was mono); mono only for numbers/time/URL/keys/micro-labels. Lyric default 19 px (`backend.fontSize` 19, zoom 14–32, reset 19).
9. Plan/document errors move from the 34 px banner to a bottom-line segment (no reflow).
10. Only hue besides accent: `theme.colors.red` on error text; no other `theme.colors.*` hue in UI or highlighter. One summoned surface at a time (`activeOverlay`, depth 1); summoning closes the previous one.

## 1. Tokens
### 1.1 Mapping onto `Theme` — `src/NadaTokens.qml` (`QtObject`, instantiated once `NadaTokens { id: tk }`)
`Theme` has only `accent, accentForeground, background, foreground, colors{}, light, radius`
(verified `src/theme.h`). `bg = theme.background`, `fg = theme.foreground`, `accent = theme.accent`,
`danger = theme.colors.red || "#f7768e"`, `function ink(a) = Qt.rgba(fg.r, fg.g, fg.b, a)`. No
literal colour otherwise.

| Token | Formula | Used for |
| --- | --- | --- |
| `ink100` | `ink(1.00)` | lyric, hero number, active/focused label |
| `ink85` | `ink(0.85)` | panel body, section name, current time, keys, active chip |
| `ink72` | `ink(0.72)` | meta mono (file, counts, `Ln/Col`, BPM, duration), micro-labels, help actions, state words |
| `ink45` | `ink(0.45)` | hints (`Esc fecha`), placeholders, scale captions, idle glyph |
| `ink30` / `ink14` | `ink(0.30)` / `ink(0.14)` | separator dots, inactive beat dots / panel border, overlay divider |
| `ink10` / `ink08` | `ink(0.10)` / `ink(0.08)` | bottom-line top rule (no track) / in-panel separators, map dividers |
| `ink06` / `ink12` | `ink(0.06)` / `ink(0.12)` | hover wash / idle tracks (seek, volume, section, density scale) |
| `washSolid` / `washHot` | `ink(0.055)` / `ink(0.11)` | rhyme family 0,2,4 background / active family background |
| `ulSolid` / `ulHot` | `ink(0.55)` / `ink(0.75)` | rhyme underline / active family underline |
| `sel` | `ink(0.16)` | selection background (`selectedTextColor: fg`) |
| `panel` | `theme.colors.lighter_background \|\| (theme.light ? Qt.tint(bg, Qt.rgba(1,1,1,0.55)) : Qt.tint(bg, Qt.rgba(fg.r,fg.g,fg.b,0.05)))` | opaque panel surface (lighter than `bg` in both themes) |
| `panelRadius` / `chipRadius` / `fieldRadius` | `min(10,max(4,theme.radius))` / `min(4,max(2,theme.radius))` / `min(6,max(3,theme.radius))` | panels+popover+help+dialog / chips+focus rings / text-field hit area |

Contrast: body/meta never below `ink72` (≥ 4.5:1 on the fallback dark and light palettes);
`ink45`/`ink30` only for non-essential hints, never for information.

### 1.2 Type scale
Faces: **UI** = platform UI font, `font.family` unset (Adwaita Sans; gallery fallback
`"Adwaita Sans","Inter","Cantarell","Noto Sans",sans-serif`). **Mono** = `win.monoFont`
(`"JetBrainsMono Nerd Font"`, tabular figures). **Lyric** = UI face.

| Role | Face | px | Weight | Line-height | Tracking | Case |
| --- | --- | --- | --- | --- | --- | --- |
| Lyric | UI | 19 (zoom 14–32) | 400 | **34 px fixed** (`lineHeight: 34`, `lineHeightMode: TextEdit.FixedHeight`) | `0.002em` | as typed |
| Section line (in doc) | UI | 7.9 pt ≈ 10.5 px | 600 | 34 px fixed (block keeps rhythm) | `setFontLetterSpacing(118)` | as typed |
| Hero number | Mono | 28 | 500 | 28 | `-0.02em` | — |
| Micro-label | UI | 9.5 | 600 | 1.2 | `0.18em` | UPPER (catalog strings already upper where needed) |
| Panel body / action / section name | UI | 12 / 11.5 | 400 (500 when active) | 1.45 / 1.3 | 0 | — |
| Mono meta (bottom line, counts) | Mono | 10.5 | 400 (600 active) | 1.2 | `0.01em` | — |
| Mono key / chip / URL field | Mono | 11 / 11.5 | 400/500 | 1.3 | `0.02em` | — |

Micro-labels only for structure (`MAPA`, `INSPETOR`, `DECALQUE · …`, `SHORTCUTS`, `BARRA ATUAL`,
`FAMÍLIAS DE RIMA`, `BANCO FONÉTICO`, help groups) — never actions, never the bottom line.
Zoom changes only Lyric px + `lineHeight = Math.round(lyricPx * 34 / 19)`; gutter and chrome do not zoom.

### 1.3 Space, radii, focus, motion
- Spacing (px): `2, 4, 6, 8, 12, 14, 20, 24, 32, 40, 56, 64, 84`. Bottom-line padding `20`, item gap `9` around a `2×2` `ink30` dot. Panel padding `24`, section gap `20`.
- Measure: left-anchored, no max width ≤ 1440; above that cap the text column at 1240 px (`rightAir = max(84, win.width - 64 - 30 - 22 - 1240)`). `Alt+Z` wraps to the column.
- Radii: `2` hairlines/dots; `panelRadius` panels; `chipRadius` chips/focus ring corners.
- Focus ring: `Rectangle { color: "transparent"; border.color: theme.accent; border.width: 1; radius: chipRadius }` inset 0; min hit 22×22 (pointer targets ≥ 24 px tall). Text inputs: 1 px underline turns `accent`. No filled accent button — ever.
- Motion (only these): panel in `opacity 0→1` 120 ms + `y` ±4 px → 0 (`Easing.OutCubic`); out `opacity→0` 90 ms; hover 90 ms; saved flash 1700 ms then 250 ms fade; tap pulse 60 ms. Seek fill and glyph swap are instant. Theme change instant. Window title unchanged (`● file — Bars`).

## 2. Layout anatomy
### 2.1 Resting editor (full-bleed)
Stack: `ApplicationWindow` (min 760×500, default 1240×780, `color: bg`) → root `Item`
(`LayoutMirroring.enabled: rightToLeft`, children inherit) → four siblings: `editorHost`
(`anchors.fill`, `bottomMargin: 30`) holding a `RowLayout` (`leftMargin: marginX`, `spacing: gutterGap`)
of `GutterItem` (30 wide, `contentY: flick.contentY`, `topPadding: topAir`, `lineHeight`) + `Flickable`
→ `TextEdit` (`x 0`, `y topAir`, width `fill − rightAir − overlayInset`) with the empty-document hint
on its first line (`ink30`, lyric face); `overlayHost` (z 10); `NadaStatusLine` (z 20) +
`NadaBpmPopover` (z 30); modal help/dialog (z 50).
`narrow = width < 900`, `shortWin = height < 560`; `marginX = narrow ? 36 : 64`; `gutterWidth = 30`;
`gutterGap = narrow ? 14 : 22`; `topAir = shortWin ? 40 : 64`; `rightAir = narrow ? 40 : 84`;
`overlayInset = inspectorOpen ? 320 : 0` (scroll room only, never text layout).
Text x = `marginX + 30 + gutterGap` (116 px, 80 px narrow). No toolbar, song-map strip, transport
strip, error banner or status-bar copy.

### 2.2 Document formatting (`raphighlighter.cpp`) and gutter (`gutteritem.cpp`)

| Element | Rule |
| --- | --- |
| Lyric | `ink100`, weight 400 (drop the DemiBold; weight is the gutter's job) |
| Rhyme family even ordinal (0,2,4…) | `setBackground(ink(.055))`, `SingleUnderline`, `setUnderlineColor(ink(.55))` |
| Rhyme family odd ordinal (1,3,5…) | no background, `DotLine`, underline `ink(.55)` |
| Family of the cursor word | same form; wash `ink(.11)` (even only); underline `ink(.75)` |
| `m_dimmed` (stencil split) | word colour `ink72`, marks unchanged |
| Section line (`LineKind::Section`) | 7.9 pt, weight 600, letter-spacing 118 %, no background, `ink72`; the section containing the cursor line → `theme.accent` |
| Divider / meta / grid | divider `ink45`; bar tag `ink72`; chords `ink45`, bass `ink72`, hits `ink85` 600 — hue tables removed |
| Clean mode | no formats (unchanged) |

`familyColor()` and the cue hue tables are deleted; parity = `t.colorSlot % 2`;
`makeRhymeFormat(slot, hot)`. `GutterItem` drops line numbers, the background fill and the right
border; transparent background; adds `Q_PROPERTY(bool rightToLeft)` and `lineHeight` (fallback row
height instead of the editor font's `lineSpacing()`; `blockBoundingRect` still wins). Count: mono,
px `max(9, round(fontSize * 0.58))` (11 at 19), right-aligned at the column's text-side edge (LTR
right edge of the 30 px column, 4 px pad). By `density`: `1 → ink45/400`, `2 → ink72/400`,
`3 → ink85/500`, `4 → ink100/700`; cursor line `accent`, weight 600 (4 keeps 700). Empty line draws
nothing. Active tick: `2×14` `accent`, radius 1, at the outer edge (LTR `x=0`, RTL `x=width-2`),
vertically centred in the cursor block, drawn even on empty lines.

### 2.3 Bottom line — `NadaStatusLine` (height 30, `bg`, z 20)
Top edge is the rule: no track → 1 px `ink10`; a track (`trackUrl !== ""` or `playerError !== ""`) →
2 px track `ink12` with played fraction `accent`, radius 1, draggable only when `durationMs > 0` and
state `playing|paused` (press = drag, release = `seekToMs`); hit area full width × 12 px. Padding
`0 20`, items centred, gap 9. Left group: `nadaPlanHairline · nadaFileName · nadaSection ·
nadaSectionCount` (or `nadaError`). Right group: `nadaLnCol · nadaPulseDots · nadaBpmChip ·
nadaModeSegment · nadaPlayState · nadaTime · nadaTransportError · nadaSavedFlash`. Separators are
`2×2` `ink30` dots, hidden together with the segment they precede.

| Segment | Content / style | Behaviour |
| --- | --- | --- |
| `nadaPlanHairline` | 56×2, radius 1; segments ∝ `targetBars` (zero-bar weight 1.6), gap 2; done `ink30`, active = filled fraction `accent` + rest `ink12`, future `ink12` | click → toggle map; tooltip `<planTitle> · %1/%2 bars`; `Accessible.name: qsTr("Song progress")` |
| `nadaFileName` `nadaSection` `nadaSectionCount` | file `Untitled`/name + ` ●` when dirty (mono 10.5 `ink72`, max 180, elide middle, never clickable) · active section label (UI 11.5 `ink85`, max 160, hidden when `!hasPlan` or index < 0) · `%1/%2 bars` + ` +N` excess (`ink100` 600) (mono 10.5 `ink72`) | section click → toggle map |
| `nadaLnCol` | `Ln %1, Col %2`; mono 10.5 `ink72`, LTR-isolated | — |
| `nadaPulseDots` | 4 dots 3 px gap 3, only while `metronomeRunning`; active beat `ink100`, clap beat (idx 2) `accent`, others `ink30`; `Accessible.ignored` | — |
| `nadaBpmChip` | `%1 BPM`; mono 10.5 `ink72`, hover `ink100`, hit 24 px tall pad 4 | click → BPM popover; `Accessible.name: qsTr("Adjust BPM")` |
| `nadaModeSegment` | short mode (`Rhymes`/`Clean`), hidden at mode 0; UI 10.5 `ink45` | click → cycle mode |
| `nadaPlayState` | 22×22 hit: play triangle 9 px / pause = two 2×10 bars gap 3 / loading = three 2×2 dots; playing `accent`, paused+error `ink85`, idle `ink72` | click → `togglePlayback()`; `Accessible.name` Play/Pause/Cancel |
| `nadaTime` | `m:ss / m:ss` (`--:--` while `durationMs < 0`); position `ink85`, `/ dur` `ink45`; mono 10.5 tabular, LTR-isolated | click → open transport |
| `nadaTransportError` | `! <playerError>` + `×`; UI 11 `danger`, max 320, elide right, `×` 18×18 | click text → open transport; `×` → `ytPlayer.clearError()` |
| `errorText` | `! <backend.errorMessage>` + `errorDismissButton` `×`; UI 11 `danger`, max 560, tooltip = full text | replaces section+count in the left group; `×` → `backend.clearError()` |
| `nadaSavedFlash` | `Saved`; UI 10.5 600 `ink85`, preceded by a dot | 1700 ms + 250 ms fade |
State matrix (unlisted parts stay):

| State | Left | Right |
| --- | --- | --- |
| no plan, no track | file | `Ln/Col` · BPM (rule 1 px, no song hairline, no glyph/time) |
| plan, no track | + plan hairline · section · count | `Ln/Col` · BPM (+ mode) |
| track idle | as above | + play `▶` idle · `0:00 / --:--`; seek track, no fill, not draggable |
| loading | — | glyph 3 dots · `0:00 / --:--`; click glyph cancels |
| playing | — | glyph pause `accent` · time · seek fill `accent` |
| paused | — | glyph play `ink85` · time · fill kept |
| transport error | — | glyph play (retry) · error replaces time · seek fill 0 |
| plan/doc error | file · error (no section/count) | unchanged |
| saved flash | dirty `●` gone | `Saved` at far right, fades |
| pulse running | — | 4 beat dots before `92 BPM` |
| mode ≠ Auto | — | `Rhymes`/`Clean` after BPM |

### 2.4 Song map panel — `NadaMapPanel` (`Ctrl+M`, plan hairline or section name click)
`top: 0; left: 0; right: 0; height: 72`; `panel`, bottom border 1 px `ink14` + shadow (§2.13). `MAPA` micro-label at `x=20` centred; section list from the text column (`x = marginX+52`) to the right-aligned hint `Ctrl+M closes` (mono 10 `ink45`) at 20. List = horizontal `songMapList` (model `win.songMapModel`, reversed in RTL); entry width `max(132, floor(share*available))` (`share = flex/total`, `flex = max(1,targetBars)`, zero-bar 1.6), height 40, leading 1 px `ink08` divider (mirroring-aware; none on first). Entry: `label` (UI 12 `ink85`; active `accent` 500) + `%1/%2 bars` (mono 9.5 `ink72`) + state word (mono 9.5 `ink45`, only `Empty`/`Complete`/`No bars`; `In progress` omitted) + `+N` (`ink100` 600); 8 px below: 2 px track `ink12`, fill `filled/target` (`accent` when active, else `ink45`); zero-bar = dashed track (3/4 `ink30`), label `ink45`. Entry states: hover `ink06`; focus 1 px `accent` inset ring + `ink06`; active 2 px `accent` bar at the leading edge (28 px tall, centred) + accent label/fill. Empty plan: `songMapEmpty` (existing `No structure plan loaded — …`, UI 12 `ink72`) + `loadPlanButton` text hit at the list origin. Trailing text hits (before the hint): `loadPlanButton` and `clearPlanButton` (only `hasPlan`), 24 px tall, UI 11.5 `ink72`, hover `ink100`. Overlays the text; nothing reflows.

### 2.5 Inspector — `NadaInspector` (`Ctrl+R`)
`right: 0; top: 0; bottom: 30; width: 320`; `panel`; left border 1 px `ink14`; shadow left; content `Flickable` padding 24 (top 20). Top row (24): micro `INSPETOR` · dense hint `Ctrl+R` · `×` 22×22 (`ink45`, hover `ink100`, `Accessible.name: Close`). Sections split by 20 px + 1 px `ink08`.
1. **`BARRA ATUAL`**: number mono 28/500 `ink100` + column `%Ln syllables` (UI 12 `ink85`) / density word (UI 11 `ink72`). Density scale: 1 px `ink12` line, 4 ticks at 0/33/66/100 % (`ink30` 1×6), caret at `(density-1)/3` (`ink85` 2×10; hidden at density 0); captions `Sparse` / `Over bar` (mono 9.5 `ink45`). Texture row: word (UI 11 `ink72`) + `P:%1 · G:%2` (mono 10 `ink45`) + 2 px split bar (`plosives/(p+l)` `ink85`, rest `ink12`). Focus row `Focus: %1 (%2 syl)` mono 11 `ink85`.
2. **`FAMÍLIAS DE RIMA`**: rows = swatch 14×1 (solid/dotted by family parity, `ink85`) + `[key]` (mono 11.5; active `ink100` 600) + count (mono 10 `ink45`, right) / words ` · ` (UI 11.5 `ink45`; active family `ink72`, wrap). Empty: existing `Type two lines with matching vowels …` UI 11.5 `ink45`.
3. **`BANCO FONÉTICO · [key]`**: wrapped chips, UI 11.5 `ink85`, padding `4 10`, border 1 px `ink14`, radius 4, `bg`, gap 6, hover `ink06`, focus ring `accent`. Click/Enter → `insertWord`, focus back to the editor, panel stays.
Footer (pinned, 1 px `ink08` rule, pad 10): `Ctrl+R closes · Esc closes` mono 10 `ink45`.

### 2.6 Transport panel — `NadaTransportPanel` (`Ctrl+L`)
Bottom sheet `left: 0; right: 0; bottom: 30`; `panel`; top border 1 px `ink14`; shadow up; height `56` — one row at `width ≥ 980` (`padding 13 20`, gap 14, centred), else `compact`: two rows (A = URL + play; B = seek, time, loop, volume), height `90`; the error row adds `28` to either.
Row A: `trackUrlField` (flex 1, min 240, max 560, h 28; mono 11.5 `ink85`; no box — 1 px bottom underline `ink14`, focused `accent`; placeholder `Paste a YouTube link` `ink45`; `×` `trackUrlClearButton` 18×18 inside the right edge; Enter → `ytPlayer.playUrl(text)`, close, `escapeRequested()`; Esc → close) · 1×16 `ink14` divider · `playPauseButton` (text hit `Play`/`Pause`/`Cancel`, UI 11.5, 56×28; `ink85`, hover `ink100`; playing → `accent` text + 1 px `accent` underline 2 px below).
Row B (hidden when `width ≥ 980` — its items join row A after the play button in that order): `seekSlider` (flex 1, min 140, max 320, `stepSize: 1000`) · `positionLabel` `ink85` `/` `ink45` `durationLabel` `ink45` (mono 10.5, `LayoutMirroring.enabled: false`) · `loopButton` (`Loop`, UI 11.5; on `ink85` + 1 px underline, off `ink45`, hit 50×26) · `volumeLabel` (9.5 `ink45`) + `volumeSlider` (80 px, `stepSize: 5`, `Accessible.name: Volume`) · hint `Esc closes` mono 10 `ink45`.
Error row: `transportError` (UI 11 `danger`, wrap, max 2 lines) + `transportErrorDismiss` `×` 18×18, visible when `playerError !== ""`. Sliders: 2 px track `ink12`, fill `accent`, handle 8 px circle `ink85` with `bg` border (`ink45` disabled). Seek: `from 0; to max(1, durationMs); enabled: durationMs > 0 && state in (playing,paused)`; ADR press/`dragMs`/release unchanged. Tab order: URL → clear → play → seek → loop → volume → dismiss (visible/enabled only).

### 2.7 BPM popover — `NadaBpmPopover` (`Ctrl+B`, or click on the BPM chip)
`width: 248`, `bottom: 38`, `x` = chip right − 248 clamped to `[20, width − 268]` (mirrored in RTL); `panel`, 1 px `ink14`, `panelRadius`, shadow; padding `14 16 12`, gap 10.
Row 1: `−` hit 22 · `92 BPM` mono 12 `ink100` (min 84, centred) · `+` hit 22 (`bpmPopoverMinus/Plus/Value`; hits `ink72`, hover `ink100`). Row 2: `Pulse` text hit (UI 11.5; on `ink85` + 1 px underline, off `ink45`) + 4 beat dots (`nadaPopoverDots`) + hint `Ctrl+Space` (mono 10 `ink45`). Row 3: `Tap` hit (`ink72`) + hint `Ctrl+T`. Row 4 (2 lines — the 248 px width does not fit label + hint + value on one line): line 1 = micro `HIGHLIGHT` + hint `Ctrl+H`; line 2 = full mode label `Auto: Stencil + Rhymes`/`Rhymes only`/`Clean notepad` (UI 11.5 `ink85`, hit, cycles).
Footer (1 px `ink08`, pad 8): `Ctrl+B closes · Esc closes`. Focus: `−` → `+` → Pulse → Tap → Highlight; `↑/↓` BPM ±1; `Space` on Pulse toggles; `Esc` closes → editor.

### 2.8 Stencil pane — `NadaStencilPane` (`Ctrl+D`; `Ctrl+Shift+D` pins the current file)
`left: 0; top: 0; bottom: 30; width: clamp(320, width*0.4, 560)`; `panel`; right border 1 px `ink14`; shadow right; padding 24. **No header bar**: top row (20) = micro `DECALQUE · <stencilTitle or Reference>` (mono·600 `ink72`, 0.18em, elide right) + `×` 22×22 (`Close`). 16 px below: read-only `stencilEdit` (mono 12.5 `ink85`, line-height 26, `NoWrap`, clip, selection `sel`) filling the rest. Empty: existing stencil hint centred, max 280, UI 11.5 `ink45`. Footer `Ctrl+D closes` mono 10.
Opening **does not move focus** (caret stays in the editor; you read while writing); pointer click focuses the text; `Esc` closes → editor. When off: `visible: false`, nothing reserved, editor full-bleed, scroll inset unchanged.

### 2.9 Help overlay — `NadaHelpOverlay` (`F1` / `Ctrl+?`)
Modal panel `width: min(640, width − 64)`, `panelRadius`, 1 px `ink14`, shadow; padding `20 24`. Top row: micro `SHORTCUTS` · hint `Esc closes` · `×` 22×22. Body `Flickable`, height `min(content, height − 180)`; two columns (column-major, 14 rows left / 12 right, gap 32, row 25): key mono 11 `ink85` (width 124) + action UI 11.5 `ink72` (wraps to 2 lines); group micro-label rows (`File, Editing, Structure, Playback, Rhythm, Panes`). Rows in §4. Single tab stop (overlay ↔ `×`); `↑/↓/PgUp/PgDn` scroll; `Esc`/`F1`/`Ctrl+?` close → editor. Opening help closes any other overlay.

### 2.10 Discard dialog — `NadaConfirmDialog` (`discardDialog`)
Modal panel `width 380`, `panelRadius`, 1 px `ink14`, shadow; padding `22 24 18`; micro `UNSAVED CHANGES`; question `Save your changes before continuing?` UI 12.5 `ink85`; right-aligned text hits gap 24: `Cancel` `ink45`, `Discard` `ink72`, `Save` `ink100` 600 + 1 px `accent` underline. Initial focus `Save`; Tab cycles; Enter = Save, Esc = Cancel; focus ring on the focused hit.

### 2.11 RTL (ar)
- `LayoutMirroring.enabled: rightToLeft; childrenInherit: true` on the root → gutter right of the text; bottom-line groups, map entries, transport rows, popover controls mirror; inspector moves to `left: 0`, stencil to `right: 0`.
- Editor `horizontalAlignment: rightToLeft ? TextEdit.AlignRight : TextEdit.AlignLeft`; bidi stays Qt's. `GutterItem.rightToLeft`: tick at `x = width−2`, count aligned to the text side (4 px pad).
- Numeric/key segments (`nadaLnCol`, `nadaTime`, `nadaSectionCount`, `%1 BPM`, shortcut keys) set `LayoutMirroring.enabled: false` so `1:24 / 3:07` and `Ctrl+M` keep LTR order inside a mirrored row; `Ln %1, Col %2` uses the translated string. Map model reversed; `←` = forward, `→` = backward; old `▶/◀` markers gone; plan hairline fills right-to-left.

### 2.12 760×500
`narrow`: `marginX 36`, `gutterGap 14` (text x 80), `rightAir 40`; `shortWin`: `topAir 40`. Bottom line keeps every segment (left ≈ 291 px, right ≈ 333 px). Elision: file 120, section 110, transport error `max(120, width − leftGroup − 300)`. Map list scrolls (min 132 px/section); inspector 320, stencil 320 (editor keeps 440); transport `compact` two rows (90, 118 with error); popover 248 at right 20; help `min(640, w−64)` body scrolls; dialog 380. `editorHost.bottomMargin` stays 30.

### 2.13 Surfaces, shadows, z, one-at-a-time
`overlayHost` z 10; bottom line z 20; popover z 30; help/dialog `Overlay` z 50. Panel background: `Rectangle { anchors.fill: parent; color: tk.panel; radius: tk.panelRadius; border.width: 1; border.color: tk.ink14; layer.enabled: true; layer.effect: MultiEffect { shadowEnabled: true; shadowBlur: 1.0; blurMax: 32; shadowVerticalOffset: 6; shadowColor: theme.light ? Qt.rgba(0.1, 0.08, 0.05, 0.16) : Qt.rgba(0, 0, 0, 0.55) } }` — `import QtQuick.Effects` (Qt 6.12 has it); the effect sits on the background rectangle only, never on text siblings or the `ListView`. `win.activeOverlay ∈ ""|"map"|"inspector"|"transport"|"stencil"|"bpm"`; help and dialog are modal and exclusive too. `Esc` order: dialog → help → bpm → panel → editor. A click in the editor text closes `map` and `bpm` only (and places the caret). Playback, plan, save, BPM and language events never open or move anything.

## 3. Component inventory

| File | Root objectName | Props / signals / functions (objectNames in parens) | Replaces |
| --- | --- | --- | --- |
| `src/NadaTokens.qml` | — (`QtObject`) | tokens, `ink(a)`, radii (§1) | `surfaceColor/elevatedColor/borderColor/mutedColor`, `colorForDensity/Kind/State` |
| `src/NadaStatusLine.qml` | `nadaStatusLine` | props `fileName, dirty, hasPlan, sectionLabel, sectionCount, excessBars, lineCol, planModel, bpmText, modeText, showMode, playbackState, hasTrack, positionText, durationText, seekRatio, seekEnabled, pulseRunning, currentBeat, planErrorText, playerErrorText, savedFlash`; signals `seekPressed/Moved/Released(ratio), playClicked, timeClicked, bpmClicked, modeClicked, planClicked, clearPlanError, clearPlayerError`; `nadaPlanHairline, nadaFileName, nadaSection, nadaSectionCount, nadaLnCol, nadaPulseDots, nadaBpmChip, nadaModeSegment, nadaPlayState, nadaTime, nadaTransportError, errorText, errorDismissButton, nadaSavedFlash` | status bar (Main.qml 1442–1496), map strip (712–1020), error banner (570–596), TransportStrip seek/time row |
| `src/NadaMapPanel.qml` | `nadaMapPanel` | props `model, activeIndex, planTitle, hasPlan, rightToLeft`; signals `sectionActivated(planIndex), loadRequested, clearRequested, escapeRequested`; functions `focusActive(), focusAdjacent(index, step)`; `songMapList, songMapEntry, sectionEntryLabel, sectionEntryCounts, sectionEntryExcess, sectionEntryState, sectionEntryActiveMarker, songMapEmpty, loadPlanButton, clearPlanButton` | `songMapStrip` (712–1020) |
| `src/NadaInspector.qml` | `inspectorPane` | props `syllables, density, densityLabel, textureLabel, plosives, liquids, focusWord, focusSyllables, families, bank, activeFamily`; signals `wordChosen(word), escapeRequested`; `activeSyllables, inspectorDensity, inspectorScale, inspectorTexture, inspectorFocus, inspectorFamilies, inspectorBank, inspectorClose` | inspector drawer (1136–1436) |
| `src/NadaTransportPanel.qml` | `transportStrip` | `ytPlayer` bindings exactly as ADR §7 (`trackUrlField, trackUrlClearButton, playPauseButton, seekSlider, positionLabel, durationLabel, volumeSlider, loopButton, transportError, transportErrorDismiss`); props `rightToLeft, compact`; `escapeRequested()`; `focusUrl(), togglePlayback(), formatTime(ms)` | `TransportStrip.qml` (whole file) |
| `src/NadaBpmPopover.qml` | `nadaBpmPopover` | props `bpm, pulseRunning, currentBeat, highlightMode, modeFullLabel, rightToLeft`; signals `adjust(int), pulseToggled, tapRequested, modeCycled, escapeRequested`; `bpmPopoverMinus, bpmPopoverPlus, bpmPopoverValue, pulseToggle, tapTempoButton, highlightModeButton, nadaPopoverDots` | BPM cluster (408–493) |
| `src/NadaStencilPane.qml` | `stencilPane` | props `stencilTitle, hasStencil, rightToLeft`; `escapeRequested()`; `stencilEdit, stencilClose, stencilEmpty` | stencil split pane (609–702) |
| `src/NadaHelpOverlay.qml` | `help` | `function rows()` reading `translator.language`; `escapeRequested()` | `help` Popup (1503–1567) |
| `src/NadaConfirmDialog.qml` | `discardDialog` | props `message`; signals `accepted, discarded, cancelled`; `discardCancel, discardDiscard, discardSave` | `discardDialog` (1572–1645) |
| `src/Main.qml` (rewrite) | `win` | keeps editor, gutter, shortcuts, dirty guard, `insertWord, activateSection, sync*`; adds `activeOverlay`, `Esc` layer handler, `Shortcut Ctrl+B`; drops toolbar + colour helpers | 332–565, 567–596, 606–1437 |
| `src/raphighlighter.cpp`, `src/gutteritem.{h,cpp}`, `src/backend.cpp`, `src/resources.qrc` | — | §2.2 (`rightToLeft`, `lineHeight`); fontSize default 19, clamp 14–32, reset 19; qrc adds the 8 QML files and drops `TransportStrip.qml` | `familyColor`, `makeRhymeFormat`, cue hue tables, line numbers/pills, fontSize 14 |
| `src/i18n/*.json` | — | §5 | §5 |

Focus: editor → summoned overlay → editor. Tab order inside each overlay as in §2. Every hit has
`Accessible.name` (`Close`, `Song progress`, `Track position`, `Adjust BPM`, `Transport`, `Play`,
`Pause`, `Cancel`, `Volume`, `Loop` or its own label); dots/hairlines duplicating adjacent text are
`Accessible.ignored: true`.

## 4. Keyboard map
All existing shortcuts keep their keys and backend calls (verified list): `F1`, `Ctrl+?`, `Ctrl+O`,
`Ctrl+P`, `Ctrl+M`, `Ctrl+S`, `Ctrl+Shift+S`, `Ctrl+N`, `Ctrl+Q`, `Ctrl+H`, `Ctrl+D`, `Ctrl+Shift+D`,
`Ctrl+R`, `Ctrl+Space`, `Ctrl+T`, `Ctrl+Up`, `Ctrl+Down`, `Ctrl+=`, `Ctrl++`, `Ctrl+-`, `Ctrl+0`,
`Alt+Z`, `Ctrl+L`, `Ctrl+Shift+Space`. New: **`Ctrl+B`** BPM popover; **`Esc`** closes the frontmost
layer (§2.13). `Ctrl+M` opens the map with the active section focused (again = close); `Ctrl+R`
opens/takes focus the inspector; `Ctrl+D` opens the stencil without taking focus; `Ctrl+L` opens
the transport and focuses the URL (again = close); `Ctrl+Shift+Space` works with no panel open.
Help rows (group · key · action): **File** `Ctrl+O / Ctrl+S` Open / Save file · `Ctrl+Shift+S` Save As ·
`Ctrl+N` New lyric sheet · `Ctrl+Q` Quit · **Editing** `Ctrl++ / − / 0` Zoom text · `Alt+Z` Toggle
word wrap · **Structure** `Ctrl+P` Load a structure plan (.bars.json) · `Ctrl+M` Open or close the
song map · **Playback** `Ctrl+L` Open the transport and focus the track URL field ·
`Ctrl+Shift+Space` Play or pause the track · **Rhythm** `Ctrl+B` Open BPM controls · `Ctrl+T` Tap
tempo BPM · `Ctrl+Up / Down` Adjust BPM · `Ctrl+Space` Start or stop the visual BPM pulse · `Ctrl+H`
Cycle highlight mode · **Panes** `Ctrl+D` Open or close the stencil · `Ctrl+Shift+D` Pin current
file as stencil & trace over · `Ctrl+R` Open or close the inspector · `Esc` Close panels and return
to the editor · `F1 / Ctrl+?` Open or close the shortcuts.

| Overlay | Enter / Space | ← → | ↑ ↓ | Home / End | Tab / Shift+Tab | Esc |
| --- | --- | --- | --- | --- | --- | --- |
| map | jump to section, close | prev / next section (mirrored RTL) | — | first / last | entries → `Load plan` → `Clear` | close → editor |
| inspector | on a chip: insert word, back to editor | — | — | — | chips → `×` | close → editor |
| transport | URL: play + close; hits: activate | sliders step (`seek 1000 ms`, `volume 5`) | — | slider min / max | URL → clear → play → seek → loop → volume → `×` | close → editor |
| bpm popover | activate hit (Pulse toggles) | — | BPM ±1 | — | `−` → `+` → Pulse → Tap → Highlight | close → editor |
| stencil | — | caret when focused | scroll when focused | — | — | close → editor |
| help | activate hit | — | scroll | top / bottom | overlay ↔ `×` | close → editor |
| dialog | Save | — | — | — | Cancel → Discard → Save | Cancel |

Overlay keys are handled by the focused panel (`Keys.onPressed` + `focus: true`), never as global
shortcuts. No bare letter key is captured globally.

## 5. i18n (`src/i18n/{en,pt-BR,da,ar}.json`, pt-BR primary)
New keys (all four catalogs; plurals untouched):

| Key (en) | pt-BR | da | ar |
| --- | --- | --- | --- |
| `Inspector` | `Inspetor` | `Inspektør` | `المفتش` |
| `Shortcuts` | `Atalhos` | `Genveje` | `الاختصارات` |
| `File` | `Arquivo` | `Fil` | `ملف` |
| `Editing` | `Edição` | `Redigering` | `تحرير` |
| `Structure` | `Estrutura` | `Struktur` | `الهيكل` |
| `Playback` | `Reprodução` | `Afspilning` | `التشغيل` |
| `Rhythm` | `Ritmo` | `Rytme` | `الإيقاع` |
| `Panes` | `Painéis` | `Paneler` | `اللوحات` |
| `Pulse` | `Pulso` | `Puls` | `نبض` |
| `Highlight` | `Realce` | `Fremhævning` | `التلوين` |
| `Close` | `Fechar` | `Luk` | `إغلاق` |
| `%1 closes` | `%1 fecha` | `%1 lukker` | `%1 يغلق` |
| `Esc closes` | `Esc fecha` | `Esc lukker` | `Esc يغلق` |
| `Song progress` | `Progresso da música` | `Sangfremdrift` | `تقدم الأغنية` |
| `Track position` | `Posição da faixa` | `Sangposition` | `موضع المقطع` |
| `Transport` | `Transporte` | `Transport` | `النقل` |
| `Open transport` | `Abrir transporte` | `Åbn transport` | `فتح النقل` |
| `Open BPM controls` | `Abrir controles de BPM` | `Åbn BPM-kontroller` | `فتح عناصر التحكم في الإيقاع` |
| `Close panels and return to the editor` | `Fechar painéis e voltar à letra` | `Luk paneler og gå tilbage til teksten` | `إغلاق اللوحات والعودة إلى النص` |
| `Sparse` | `Leve` | `Let` | `خفيف` |
| `Over bar` | `Acima` | `Over` | `زائد` |
| `Save As` | `Salvar como` | `Gem som` | `حفظ باسم` |
| `New lyric sheet` | `Nova folha de letra` | `Ny tekstside` | `ورقة كلمات جديدة` |
| `Open or close the song map` | `Abrir ou fechar o mapa da música` | `Åbn eller luk sangkortet` | `فتح خريطة الأغنية أو إغلاقها` |
| `Open or close the stencil` | `Abrir ou fechar o decalque` | `Åbn eller luk skabelonen` | `فتح المرجع أو إغلاقه` |
| `Open or close the inspector` | `Abrir ou fechar o inspetor` | `Åbn eller luk inspektøren` | `فتح المفتش أو إغلاقه` |
| `Open the transport and focus the track URL field` | `Abrir o transporte e focar o link da faixa` | `Åbn transporten og fokusér på linkfeltet` | `فتح النقل والتركيز على حقل رابط الأغنية` |
| `Open or close the shortcuts` | `Abrir ou fechar os atalhos` | `Åbn eller luk genvejene` | `فتح الاختصارات أو إغلاقها` |

Changed value (key kept): `Tap` pt-BR `Tap` → **`Marcar`** (no English leakage).
Dropped keys (no remaining literal): `F1 Shortcuts`, `Open`, `Trace over`, `Focus the song map`,
`Focus the track URL field`, `Show or hide the stencil pane`, `Show or hide the rhyme inspector`,
`Show or hide the shortcuts`. All other keys stay (still shown in panels, help, or engine messages).
Retranslation: labels bound to `qsTr()` keep the `langHook: translator.language` pattern; list
models (help rows, state words, mode labels) are built by a `function …()` reading
`translator.language`, never a literal array built once.

## 6. Invariants and acceptance checks
1. **Overlay, never reflow.** Panels sit in `overlayHost` above the editor; text geometry is unchanged
   while they open/close. Only scroll room changes (`overlayInset 320` with the inspector).
2. **No event-driven focus or panels.** Plan load/clear/invalid, playback state/position, errors,
   save/flash, theme reload, BPM/tap, language change never open a panel, never move focus, never
   touch lyric text, dirty flag, file path or cursor. Player errors show in the bottom line.
3. **One summoned surface**; `help`/dialog modal; `Esc` order dialog → help → bpm → panel; focus
   always lands back in the editor.
4. **Accent discipline.** `theme.accent` only as: gutter tick + active count, active section label,
   focused 1 px ring/underline, 2 px active fills (seek, plan hairline active segment, map fill,
   transport underline), playing glyph, active map entry bar. No other `theme.colors.*` key reaches
   UI or highlighter; no hex literal outside `NadaTokens` (`#f7768e` fallback).
5. **Type rhythm.** Lyric line height 34 px fixed at 19 and scales with zoom; section lines never
   change block height; gutter rows align with editor blocks at every zoom 14–32.
6. **No QML warnings** under the offscreen loader (empty `QQmlEngine::warnings`): no
   `QtQuick.Effects` on text, no anchors on `ListView` delegates, `ytPlayer` fields synced
   imperatively in `Connections` (two-way bindings stay forbidden by ADR §7).
7. **Keyboard parity.** Every shortcut above works from the editor with no panel open; `Esc` from
   any overlay lands in the editor; a bare letter opens nothing.
8. **760×500** with any single overlay open: no clipping, editor usable, bottom line complete.
   **RTL**: panels mirror sides, numbers/keys stay LTR, section order reversed.
9. **Data safety and i18n unchanged**: atomic save, dirty guard, `englishCatalogListsEveryString`
   and `catalogsMatchTheEnglishOne` green after §5.
