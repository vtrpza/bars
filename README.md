# Bars

A native Omarchy rap lyric studio and phonetic rhyme editor built with C++ and Qt Quick.

## Features

- **Live PT-BR phonetic rhyme engine**: automatically detects stressed syllables and multisyllabic vowel assonance families across lines and highlights matching rhymes as you type.
- **Tattoo stencil (decalque) mode**: pin any reference sheet on the left pane (`Ctrl+Shift+D`) while writing your own bars over a synchronized section/bar skeleton on the right.
- **BPM-calibrated syllable gutter**: live spoken Portuguese syllable counter (with sinalefa and ad-lib stripping) color-coded by density against the active BPM, plus a visual half-time beat pulse (`1 | 2 | 3* [CLAP] | 4`) with tap tempo.
- **Live flow & rhyme inspector**: summoned with `Ctrl+R`, shows active bar syllable count, plosive-vs-glide consonant balance, clickable phonetic word bank, and active rhyme families in the document.
- **Song map / section timeline**: auto-discovers a sibling `.bars.json` structure plan (or load one with `Ctrl+P`), shows its hairline, active section and bar count in the bottom line, and summons the full section timeline with `Ctrl+M` to jump to any section with a click or the keyboard; clear the plan without touching the lyrics.
- **YouTube playback**: play a beat from YouTube alongside the lyrics using `mpv` and `yt-dlp`; the bottom line carries the play glyph, live time and seek rule, while `Ctrl+L` summons the transport panel (track URL filled from the optional plan `youtube` field without autoplaying, play/pause, seek, volume, whole-track loop and errors); `Ctrl+Shift+Space` toggles playback anywhere.
- **Native Omarchy integration**: follows the Omarchy theme (light and dark), Hyprland corner rounding, and desktop language live, with atomic saves via `QSaveFile` and native xdg-desktop-portal file dialogs.

## Keyboard shortcuts

| Shortcut | Action |
| --- | --- |
| `Ctrl+O` / `Ctrl+S` | Open / Save file |
| `Ctrl+Shift+S` | Save As |
| `Ctrl+N` | New lyric sheet |
| `Ctrl+P` | Load a structure plan (`.bars.json`) |
| `Ctrl+M` | Open or close the song map (press again or `Esc` to return to the editor) |
| `Ctrl+H` | Cycle highlight mode (Auto / Rhymes / Clean) |
| `Ctrl+D` | Open or close the stencil |
| `Ctrl+Shift+D` | Pin current file as stencil & trace over |
| `Ctrl+R` | Open or close the inspector |
| `Ctrl+B` | Open BPM controls (press again or `Esc` to close) |
| `Ctrl+Space` | Start or stop the visual BPM pulse |
| `Ctrl+L` | Open the transport and focus the track URL field (`Esc` closes panels and returns to the editor) |
| `Ctrl+Shift+Space` | Play or pause the track (works with no panel open) |
| `Ctrl+T` | Tap tempo BPM |
| `Ctrl+Up` / `Ctrl+Down` | Adjust BPM (+1 / -1) |
| `Ctrl++` / `Ctrl+-` / `Ctrl+0` | Zoom text |
| `Alt+Z` | Toggle word wrap |
| `F1` / `Ctrl+?` | Open or close the shortcuts |
| `Esc` | Close panels and return to the editor |
| `Ctrl+Q` | Quit |

## Structure plan (`.bars.json`)

Bars can show progress through a small JSON structure plan from the bottom
line and a summoned song-map panel. The format and behaviour are specified in
[`docs/adr-structure-plan.md`](docs/adr-structure-plan.md); the machine-readable
schema is [`share/structure-plan.schema.json`](share/structure-plan.schema.json).

- **Bottom line at rest:** a plan contributes a 56 px progress hairline,
  the active section name and `filled/target bars` to the bottom line. The full
  map only appears when summoned with `Ctrl+M` (or by clicking the hairline or
  section name); it overlays the text without reflowing it and closes with
  `Ctrl+M` or `Esc`.
- **Sidecar auto-discovery:** opening a lyrics file `/path/song.txt`
  automatically loads `/path/song.txt.bars.json` if it exists. A missing
  sidecar is silent; an invalid sidecar shows a dismissible error in the bottom
  line naming the file and the first offending field while the lyrics still open
  normally.
- **Explicit load / clear:** press `Ctrl+P` (or use the load action in the song
  map) to pick any `.bars.json`; the chosen plan replaces the sidecar plan for
  the current document. Clearing the plan from the map keeps the map open in its
  empty state (until `Esc` or `Ctrl+M`) and removes the hairline, section name
  and bar count from the bottom line without touching the lyrics or deleting
  the plan file. Opening
  another lyrics file or creating a new document re-resolves the plan from the
  new document.
- **Validation CLI:** the same parser validates plans headlessly, without a
  display or window:

  ```bash
  bars plan-validate song.txt.bars.json
  bars plan-validate song.txt.bars.json --json
  ```

  Exit codes: `0` valid, `1` invalid plan, `2` usage error. The `--json` output
  is one compact JSON line for scripts; without it, success prints
  `OK: <title> (<N> sections)` and errors name the file and first field path
  (e.g. `$.sections[0].bars`). `bars --help` and `bars --version` also run
  without a GUI.
- **Generating a plan with a chat AI:** copy the prompt in
  [`share/agent-structure-prompt.md`](share/agent-structure-prompt.md) into the
  conversation about the song. It asks the AI to reply with only the JSON plan
  in the schema above, ready to save as `<lyrics file>.bars.json`.

## YouTube playback

Play a beat from YouTube alongside the lyrics. Bars does not bundle or install
its dependencies: `mpv` and `yt-dlp` must be installed on the system.

- **At rest:** the bottom line shows the play glyph and `m:ss / m:ss`; its top
  2 px edge is the seek track, and transport errors replace the time readout.
- **Summoned transport:** `Ctrl+L` opens the bottom transport sheet and focuses
  the track URL field (`Enter` plays and closes, `Esc` closes and returns to the
  editor). The sheet holds the URL field, play/pause/cancel, seek slider, volume,
  whole-track loop toggle, and error row. `Ctrl+Shift+Space` toggles playback
  from anywhere, even with no panel open.
- **Where the URL lives:** an optional `youtube` string in the sibling
  `.bars.json` structure plan (or in a plan loaded explicitly with `Ctrl+P`).
  Loading a plan fills the track URL without autoplaying, and editing the URL
  field never writes to the plan file.

## Build and test

```bash
bin/build
bin/test
cmake --install build --prefix ~/.local
```
