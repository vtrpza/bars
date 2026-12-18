# Guided step 1 — questions to steer step 2

Look at `directions.html` first (three tabs, dark/light toggle, state vignettes under each hero).
One line per question is enough — e.g. `2: one key away; 8: Estúdio, with Papel's bottom pill`.
If you have no preference, say "default" and I'll take the first option.

1. **Which pane do you actually use while writing — stencil (decalque), rhyme inspector, both, or
   neither?** Default: both become summoned overlays, closed while writing. If you write over a
   stencil most of the time, the side-by-side pane stays and the layout must budget for it.

2. **Must the song map be visible without a gesture, or is "one key away" enough?**
   (a) always visible as Estúdio's 88 px rail · (b) one key (Ctrl+M) as in Papel/Nada · (c) only
   the thin progress hairline, map on demand. This is the biggest structural fork.

3. **How often do you touch BPM, pulse, tap or highlight mode while writing — once per song, or
   mid-verse?** If once per song, those controls move behind a summon (e.g. a BPM chip in the
   status line opening a tiny popover); if mid-verse, the pulse/tap pair must stay visible.

4. **Where should the transport sit, and what do you need to see of it while writing?**
   Default: a minimal play/pause + `1:24 / 3:07` + hairline seek (Papel pill, Estúdio bottom line,
   Nada status line); URL/volume/loop summoned with Ctrl+L. Would you rather see nothing at all
   until called, or is a subtle play state + time useful?

5. **Accent usage: is "accent = here/now only" right?** That is: the single accent colour marks
   the active line, active section and playback position; rhyme families become solid vs dotted
   neutral underlines and syllable density becomes weight, not green/red. Or do you want the
   active rhyme family to keep some warm colour? Default: neutral ink + accent as reserved.

6. **How should the song map read?** (a) Estúdio's bar ticks (one tick per bar, sections
   stacked, counts only in the summoned panel) · (b) Papel's summoned list: name + `6/8` +
   hairline + state word · (c) something else. And at a glance, do you want *filled vs target per
   section*, *bars left in the whole song*, or just *where am I*?

7. **Density and measure: centred 600–660 px column at 18 px / 32 px line height (Papel,
   Estúdio), or full-bleed wide lines at 19 px / 34 px (Nada)?** Also: fine to drop line numbers
   and keep only syllable counts in the gutter, or do you reference line numbers when talking to
   the AI about a verse?

8. **Which direction is the base — Papel, Estúdio or Nada — and which single element from another
   direction should it borrow?** Default proposal if you want my pick: Estúdio's rail for the map
   + Papel's bottom pill for the transport, with Nada's status line as the single home for
   file · section · time. Step 2 will turn the choice into an implementation-ready spec.
