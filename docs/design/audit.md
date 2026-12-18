# Bars — UI audit + principles for the minimalist redesign

Scope: what is on screen in `src/Main.qml` at `7db18c1` plus the YouTube transport strip from
ADR 002 (`docs/adr-youtube-playback.md`). Evidence: `now-dark.png`, `now-light.png`,
`now-stencil.png`, `src/i18n/{en,pt-BR}.json`, `src/theme.cpp`. User: a pt-BR rapper writing bars
to a beat, keyboard-first, Hyprland/Wayland, live Omarchy light + dark theme, 760×500 minimum.

## 1. Every visible element today

| Region | Elements | Anchor in Main.qml |
| --- | --- | --- |
| Top toolbar (44 px) | file title, `Abrir`, `Salvar` · BPM cluster: pulse `▶`, `−`, `NNN BPM`, `+`, 4 beat dots, `Tap` · `Auto`, `Decalque`, `Tatuar`, `Rimas`, `?` | 332–560 |
| Error banner | full-width red strip (`Plano inválido …`) + `×` | 567–592 |
| Song map strip | `MAPA` + plan title + `Abrir plano` / `Limpar`; section cards: label, kind cue, `filled/target`, progress bar, state text, active marker; empty-state line | 709–1017 |
| Transport strip (in flight) | URL field, Play/Pause/Cancel, seek, `m:ss` ×2, volume, `Loop`, inline error + `×` | ADR 002 §7 |
| Stencil pane (toggle) | `DECALQUE · <file>` + `×`, read-only reference text (320 px) | 606–700 |
| Centre | syllable gutter (line no., syllable count, density colour bar); editor (mono, rhyme families in 4–6 hues, active-bar strip, current-line band) | 1019–1115 |
| Inspector (toggle) | 3 bordered cards: `BARRA ATUAL` (count, state, density label, plosive/glide bars) · `BANCO FONÉTICO` (badge + chips) · `FAMÍLIAS DE RIMA` (dot, family, count, word list) (278 px) | 1120–1420 |
| Status bar (28 px) | `Ln 1, Col 1`, `N barras`, highlight-mode text (accent), `Salvo` flash, `F1 Atalhos` | 1426–1480 |
| Overlays | F1 shortcuts popup (14 rows; 16 with ADR 002), unsaved-changes dialog (Cancelar / Descartar / Salvar) | 1487–1628 |

## 2. What competes for attention

1. **Two always-on structure bands** (song map + transport) sit above the editor before a single
   word is typed; the strip stack grows taller on the branch that adds playback.
2. **Colour says everything and therefore nothing.** Rhyme families use 4–6 hues, syllable density
   uses green → amber → red, the active bar head is accent, the banner is red, the mode label is
   accent. No colour keeps one meaning, so none can be used as a signal.
3. **The toolbar asks for decisions mid-writing**: 12 interactive controls of equal weight one tap
   from the cursor, from `Abrir` to `Tatuar`; `Tatuar` (trace) and `Decalque` (stencil) sit beside
   `Rimas` as jargon peers.
4. **The editor is not the largest thing on screen.** With stencil + inspector open (screenshot 3)
   the side panes take ~48 % of the window width and the lyric column gets ~37 %; the inspector's
   boxed cards and chips carry more visual mass than the line being written.
5. **Chrome owns the edges, not the time.** Map, inspector, BPM and mode controls are used
   occasionally; they sit permanently in the reading path.
6. **Minimum size is already a constraint to defend** (ADR 001 §7, ADR 002 §7: "editor keeps usable
   height/width at 760×500 with stencil + inspector open"). Today it only fits because panes are
   toggled off.

## 3. What the redesign must protect

- **The active line and the next one** — never moved, never below 18 px, syllable count always beside it.
- **Typing without surprises** — no edit, plan event or playback event may open, resize, reflow or
  steal focus; summoned surfaces overlay instead of pushing (where the direction allows).
- **Rhyme and syllable feedback legible *while* typing**, read in one pass — a signal, not a puzzle.
- **Structure answerable in one gesture**: where am I, how many bars are left, jump there.
- **Keyboard-first** — every action without a pointer; all README shortcuts preserved; new keys listed in F1.
- **Data safety** — plan/playback/theme events never touch text, dirty flag or file path.
- **pt-BR voice** — `barras`, `sílabas`, `mapa`, `rimas`, `salvo`; short, direct, no English leakage (catalog test enforces).
- **Live Omarchy light/dark + Hyprland rounding** — only `theme.{accent,background,foreground,muted}` derived tones, nothing hard-coded.

## 4. Principles held in all three directions

- **Typography carries hierarchy.** One reading face for lyrics (18–19 px, 1.75–1.85 line-height);
  mono only for numbers, times and URLs; micro-labels 9.5–10.5 px, uppercase, 0.14–0.2 em tracking.
- **Space is structure.** 600–660 px measure, 64–104 px top air, 1 px hairline separators instead
  of boxes, cards and nested radii. Panels are summoned, not parked.
- **Colour discipline — the accent means "here/now".** One accent (`theme.accent`) for the active
  line, active section marker and playback position only. Everything else is neutral ink:
  - rhyme family = **form**, not hue: solid underline + faint wash vs dotted underline;
  - syllable density = **weight** (muted → foreground), not green/red;
  - section state = tick / count / text, never colour alone.
- **Progressive disclosure, reversible.** Resting state = writing. Map, inspector, transport
  URL/volume/loop and help open on an explicit shortcut or click; each shows its own close key;
  Esc returns focus to the editor.
- **Keyboard-first with visible recall.** `Ctrl` held or F1 reveals hints; no bare letter is captured globally.
- **Quiet surfaces.** One surface tone + hairlines; elevation (shadow + hairline, 8–10 px radius)
  reserved for summoned layers.
- **States are designed, not omitted.** Empty plan, invalid plan, playing/paused/loading, unsaved,
  saved flash, 0-bar section, excess lines each have a home (see the state vignettes in `directions.html`).

## 5. Verified vs inferred

- Verified: element inventory and anchors, shortcuts, pane widths (320 / 278), 28 px status bar,
  760×500 minimum, pt-BR catalog keys, theme reload, ADR placement constraints.
- Inferred (put to the user in `questions.md`): which panes are used while writing, whether the map
  must be always visible, appetite for a summoned transport, taste on accent frequency.
