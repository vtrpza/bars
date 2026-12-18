# Bars

A native Omarchy rap lyric studio and phonetic rhyme editor built with C++ and Qt Quick.

## Features

- **Live PT-BR phonetic rhyme engine**: automatically detects stressed syllables and multisyllabic vowel assonance families across lines and highlights matching rhymes as you type.
- **Tattoo stencil (decalque) mode**: pin any reference sheet on the left pane (`Ctrl+Shift+D`) while writing your own bars over a synchronized section/bar skeleton on the right.
- **BPM-calibrated syllable gutter**: live spoken Portuguese syllable counter (with sinalefa and ad-lib stripping) color-coded by density against the active BPM, plus a visual half-time beat pulse (`1 | 2 | 3* [CLAP] | 4`) with tap tempo.
- **Live flow & rhyme inspector**: shows active bar syllable count, plosive-vs-glide consonant balance, clickable phonetic word bank, and active rhyme families in the document.
- **Song map / section timeline**: auto-discovers a sibling `.bars.json` structure plan (or load one with `Ctrl+P`) to show every section with its kind cue, filled/target bars, progress bar and live state, highlights the section at the cursor, and jumps to any section with a click or the keyboard; clear the plan without touching the lyrics.
- **YouTube playback**: play a beat from YouTube alongside the lyrics using `mpv` and `yt-dlp`; the transport strip provides the track URL field (filled from the optional plan `youtube` field without autoplaying), play/pause, seek, volume, whole-track loop and live position/duration readout, with `Ctrl+L` and `Ctrl+Shift+Space` shortcuts.
- **Native Omarchy integration**: follows the Omarchy theme (light and dark), Hyprland corner rounding, and desktop language live, with atomic saves via `QSaveFile` and native xdg-desktop-portal file dialogs.

## Keyboard shortcuts

| Shortcut | Action |
| --- | --- |
| `Ctrl+O` / `Ctrl+S` | Open / Save file |
| `Ctrl+Shift+S` | Save As |
| `Ctrl+N` | New lyric sheet |
| `Ctrl+P` | Load a structure plan (`.bars.json`) |
| `Ctrl+M` | Focus the song map (press again or `Esc` to return to the editor) |
| `Ctrl+H` | Cycle highlight mode (Auto / Rhymes / Clean) |
| `Ctrl+D` | Show or hide the stencil pane |
| `Ctrl+Shift+D` | Pin current file as stencil & trace over |
| `Ctrl+R` | Show or hide the rhyme inspector |
| `Ctrl+Space` | Start or stop the visual BPM pulse |
| `Ctrl+L` | Focus the track URL field (`Esc` returns to the editor) |
| `Ctrl+Shift+Space` | Play or pause the track |
| `Ctrl+T` | Tap tempo BPM |
| `Ctrl+Up` / `Ctrl+Down` | Adjust BPM (+1 / -1) |
| `Ctrl++` / `Ctrl+-` / `Ctrl+0` | Zoom text |
| `Alt+Z` | Toggle word wrap |
| `F1` / `Ctrl+?` | Show or hide keyboard shortcuts |
| `Ctrl+Q` | Quit |

## Structure plan (`.bars.json`)

Bars can display a song map from a small JSON structure plan next to the
editor. The format and behaviour are specified in
[`docs/adr-structure-plan.md`](docs/adr-structure-plan.md); the machine-readable
schema is [`share/structure-plan.schema.json`](share/structure-plan.schema.json).

- **Sidecar auto-discovery:** opening a lyrics file `/path/song.txt`
  automatically loads `/path/song.txt.bars.json` if it exists. A missing
  sidecar is silent; an invalid sidecar shows a dismissible error naming the
  file and the first offending field while the lyrics still open normally.
- **Explicit load / clear:** press `Ctrl+P` (or use the song-map load action) to
  pick any `.bars.json`; the chosen plan replaces the sidecar plan for the
  current document. Clearing the plan hides the map without touching the lyrics
  or deleting the plan file. Opening another lyrics file or creating a new
  document re-resolves the plan from the new document.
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

- **Controls:** the track URL field, play/pause, seek slider, volume, whole-track
  loop toggle, and live position/duration readout.
- **Shortcuts:** `Ctrl+L` focuses the track URL field (`Esc` returns focus to the
  editor); `Ctrl+Shift+Space` toggles play/pause.
- **Where the URL lives:** an optional `youtube` string in the sibling
  `.bars.json` structure plan (or in a plan loaded explicitly with `Ctrl+P`).
  Loading a plan fills the URL field without autoplaying, and editing the URL
  field never writes to the plan file.

## Build and test

```bash
bin/build
bin/test
cmake --install build --prefix ~/.local
```
