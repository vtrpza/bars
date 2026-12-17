# PoC contract — AI structure plan file + song map timeline

Status: product contract for the structure-cues PoC. Product behaviour is fixed here;
field names, marker syntax, limits, file discovery and CLI output shape belong to the
architecture ADR that follows. Only `.bars.json` and `bars plan-validate` are named here.

## 1. Outcome and target user
**Target user:** a pt-BR rapper writing lyrics over a structure agreed with an AI chat
(Intro, Verso, Refrão, Ponte, Outro ...).

**Outcome:** today Bars highlights rhymes, syllables and BPM, but cannot answer "where am
I in the song, how long is this section, how much is written". With this PoC the writer
brings the `.bars.json` structure file produced by the chat AI, sees a song map of every
section with its target bars and how many bars are written, sees the section the cursor is
in, and jumps to any section in one click. Success: the writer knows where they are and
what remains from the map alone, without counting lines or keeping the AI's plan in a
second window.

## 2. User stories
- As a rapper with an AI-generated plan, I want Bars to pick up the `.bars.json` beside my
  lyric file — and to load, replace or clear a plan explicitly — so the song's shape is
  visible without retyping it.
- As a rapper writing, I want each section to show label, target bars, filled bars and
  state, updating as I type, so I know what is left; and when I move through the song, I
  want the section at my cursor marked and a click on a section to move my cursor there.
- As a keyboard user, I want a shortcut and help-overlay entry to load a plan without
  losing any existing shortcut.
- As a writer with a broken plan file, I want a clear translated error that leaves my
  lyrics exactly as they were; as a chat AI, I want `bars plan-validate` to say what is
  wrong with a file before the human opens it.

## 3. Acceptance criteria

### 3.1 Loading, replacing, clearing a plan
- Given a valid sibling `.bars.json`, when the lyric file is opened, the song map shows
  with no manual step. When the user loads a valid plan via the load action, the new plan
  replaces any previous plan immediately. When the user clears the plan, the map returns to
  the empty state; the plan file on disk is not deleted.
- Loading, replacing or clearing never edits lyric text, marks the document dirty, changes
  the lyric file path, or triggers the unsaved-changes prompt.
- Product requires one load action, one clear action, and automatic pickup of the plan
  associated with the opened lyric file; exact association and UI mechanics are the ADR's.

### 3.2 What the song map shows
One entry per plan section, in plan order, each with:
- **Label** exactly as written in the plan (accents, spacing, unicode preserved).
- **Target bars** (plan count) and **filled bars**.
- **State**: *Empty* (0 filled), *In progress* (some filled, below target), *Complete*
  (fills target; lines beyond target add an excess indicator, e.g. "+2"), or *No bars*
  (target 0: neutral 0/0 divider, never complete or in progress).
- Progress is also shown visually (fill/progress mark), not by colour or number alone.

**Filled rule:** one bar slot is one lyric line, counted filled when its mapped line has at
least one non-whitespace lyric character. Blank/whitespace-only and section-marker lines
fill no slot. Filled never exceeds target; extra lines show as excess. A blank gap inside a
section is an unfilled slot (progress is not "furthest line"). Mapping lines to sections —
with and without markers — must be deterministic; marker syntax and fallback are the ADR's.

### 3.3 Live updates while typing
- Given a plan is active, typing or deleting updates filled counts and states without
  saving, reopening or leaving the editor; clearing a line moves a slot back to unfilled.
- The same refresh happens when another lyric file or a new document opens.

### 3.4 Active section tied to the cursor
- When the cursor is on a line belonging to a section (lyric or marker), that one section
  is marked *active*; on a line mapped to no section, none is active.
- The active indication is distinguishable in dark and light themes and not by colour only.

### 3.5 Activating a section
- Clicking a section moves the editor cursor to the section's first bar slot (marker line
  if present, else its first line), scrolls it into view and keeps editor focus. Lyric text
  is unchanged, the document is not dirty, metronome state is unchanged.
- A *No bars* section is still activatable and jumps to its label line.
- Section entries are reachable and activatable from the keyboard when the map has focus;
  no bare letter key is captured globally.

### 3.6 Empty state
- With no plan, the map area shows a compact placeholder: one translated line explaining
  that a structure plan can be loaded, plus a visible load action. The editor works as
  before; no fake sections appear.

### 3.7 Error state
- A missing, unreadable, malformed, incomplete or out-of-range plan shows a dismissible,
  non-modal, translated error naming the file and pointing to the first offending part;
  the app never crashes.
- Lyric text, dirty state and file path are untouched. An invalid explicit load leaves the
  previous plan as it was; an invalid sibling plan at lyric-file open leaves the empty
  state. Writing and saving continue normally.
- App and `bars plan-validate` apply the same rules: rejected by one means rejected by both.

### 3.8 Keyboard access and existing shortcuts
- One app-level shortcut loads a plan and collides with nothing in the `README.md`
  shortcut list. It is listed in the F1 / Ctrl+? help overlay and the README table is
  updated. Every existing shortcut keeps working.

### 3.9 Visual and i18n bar
- At 760x500 minimum size in dark and light Omarchy themes, labels and counts are not
  clipped and the map never overlaps editor, gutter, stencil pane or inspector, including
  with stencil split and inspector open. Long plans scroll/wrap inside the map's own area,
  the active section is always brought into view, and the editor is never squeezed below
  usable width.
- Every visible string (placeholder, states, errors, actions) is translated through the
  existing Translator in en, pt-BR, da and ar; pt-BR is default. In ar the map mirrors
  layout and order to right-to-left and text stays readable.
- Long labels truncate with an ellipsis and expose the full label (tooltip/accessible
  name); accented and unicode characters render without mojibake.

### 3.10 No regressions
- Open/save/save-as/new and the unsaved prompt, rhyme highlighting, stencil pin/trace, BPM
  gutter and metronome, rhyme inspector, zoom, word wrap and F1 help behave as before.
  `./bin/test` stays green, including the translation-catalog completeness test.

## 4. Out of scope for this PoC
- Per-bar gutter targets, per-bar hint cards, lyric-sheet scaffolding/template generation.
- Rendering optional plan metadata beyond structure (hints, mood, notes): the format may
  carry it, Bars does not display it.
- Generating or editing plans inside Bars and any network/LLM call in the app: plans come
  from the user's chat AI via the copy-paste prompt template.
- Multiple plans at once, plan merging, reordering/renumbering sections in the UI, plan
  migration (unsupported files are rejected with a clear error).
- Audio, recording, export, sharing, cloud sync, Omarchy shell-plugin integration.

## 5. Edge cases the contract settles

| Case | Required behaviour |
| --- | --- |
| 1-section plan | Normal; one entry; active marking and jump work. |
| Duplicate labels | Allowed; plan order kept; addressed by position, never merged. |
| Section with 0 bars | Neutral *No bars* 0/0 divider; never complete/in progress; jumpable to its label line. |
| Fewer document lines than target | Remaining slots unfilled; section *In progress*. |
| More lines than target (or after last section) | Filled caps at target, excess shown as "+N"; text never altered or hidden. |
| Empty document | All sections *Empty*; map still shows the plan; no crash. |
| Long plan (e.g. 12 sections) | Usable at 760x500 via internal scroll/wrap; active section visible; editor unaffected. |
| Accented / unicode pt-BR labels | Preserved verbatim; marker matching tolerates accents/case/whitespace per ADR; no mojibake in any catalog or RTL rendering. |

## 6. Validation claims this PoC must prove
- **Functional:** load/replace/clear, progress and states, live typing refresh, active
  section follows cursor, click and keyboard jump, load shortcut in help overlay.
- **Data safety:** any plan failure (bad JSON, missing file, out-of-range content) never
  crashes and never changes lyric text, dirty state or save path; CLI and app reject the
  same files.
- **UX/visual:** legible, non-overlapping and readable at 760x500 in dark and light themes
  with all panes open; filled-vs-target readable at a glance; active state not colour-only.
- **i18n:** new strings pass the en/pt-BR/da/ar catalog tests; pt-BR default; ar mirrors
  correctly without clipped text.
- **AI round-trip:** with only the schema docs and prompt template, an off-the-shelf chat AI
  turns a short pt-BR song conversation into a `.bars.json` accepted by `bars plan-validate`
  in one attempt; a malformed file is rejected with a comprehensible location; the CLI runs
  headless with scriptable exit codes.

## 7. Acceptance checklist
- [ ] Sibling `.bars.json` loads with the lyric file; explicit load replaces; clear returns
      to empty state; none edit or dirty the lyric document.
- [ ] Each section shows label, filled/target and state per 3.2; gaps count unfilled; excess
      shows "+N"; 0-bar sections are neutral dividers.
- [ ] Map refreshes while typing and when another file/document opens.
- [ ] Exactly the section at the cursor is active; activation jumps, scrolls, focuses the
      editor and leaves text, dirty state and metronome untouched.
- [ ] Empty state explains how to load a plan; invalid plan shows a dismissible translated
      error with file and location, no crash, previous state intact.
- [ ] Load-plan action + shortcut + help-overlay entry present; prior shortcuts work.
- [ ] Legible at 760x500 in dark/light, pt-BR/en/da/ar incl. RTL; long labels truncate with
      full text accessible; long plans scroll without squeezing the editor.
- [ ] `bars plan-validate` shares app rules, runs headless, gives scriptable exit codes.
- [ ] Prompt template + schema docs yield a first-try valid file from a chat AI.
- [ ] `./bin/test` green; save/open, rhyme highlighting, stencil, metronome, inspector and
      F1 help unchanged.
- [ ] Out-of-scope cue types are not rendered (no per-bar hints, gutter targets, scaffolding).
