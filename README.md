# Bars

A native Omarchy rap lyric studio and phonetic rhyme editor built with C++ and Qt Quick.

## Features

- **Live PT-BR phonetic rhyme engine**: automatically detects stressed syllables and multisyllabic vowel assonance families across lines and highlights matching rhymes as you type.
- **Tattoo stencil (decalque) mode**: pin any reference sheet on the left pane (`Ctrl+Shift+D`) while writing your own bars over a synchronized section/bar skeleton on the right.
- **BPM-calibrated syllable gutter**: live spoken Portuguese syllable counter (with sinalefa and ad-lib stripping) color-coded by density against the active BPM, plus a visual half-time beat pulse (`1 | 2 | 3* [CLAP] | 4`) with tap tempo.
- **Live flow & rhyme inspector**: shows active bar syllable count, plosive-vs-glide consonant balance, clickable phonetic word bank, and active rhyme families in the document.
- **Native Omarchy integration**: follows the Omarchy theme (light and dark), Hyprland corner rounding, and desktop language live, with atomic saves via `QSaveFile` and native xdg-desktop-portal file dialogs.

## Keyboard shortcuts

| Shortcut | Action |
| --- | --- |
| `Ctrl+O` / `Ctrl+S` | Open / Save file |
| `Ctrl+Shift+S` | Save As |
| `Ctrl+N` | New lyric sheet |
| `Ctrl+H` | Cycle highlight mode (Auto / Rhymes / Clean) |
| `Ctrl+D` | Show or hide the stencil pane |
| `Ctrl+Shift+D` | Pin current file as stencil & trace over |
| `Ctrl+R` | Show or hide the rhyme inspector |
| `Ctrl+Space` | Start or stop the visual BPM pulse |
| `Ctrl+T` | Tap tempo BPM |
| `Ctrl+Up` / `Ctrl+Down` | Adjust BPM (+1 / -1) |
| `Ctrl++` / `Ctrl+-` / `Ctrl+0` | Zoom text |
| `Alt+Z` | Toggle word wrap |
| `F1` / `Ctrl+?` | Show or hide keyboard shortcuts |
| `Ctrl+Q` | Quit |

## Build and test

```bash
bin/build
bin/test
cmake --install build --prefix ~/.local
```
