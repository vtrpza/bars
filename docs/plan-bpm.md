# Product contract — plan `bpm` sets the editor working BPM

Status: product contract for applying a structure plan's optional `bpm` to the editor's working BPM, branch `feat/plan-bpm`. Product behaviour is fixed here; module boundaries, parsing, signals and call ordering belong to the architecture ADR (`docs/adr-structure-plan.md`, amended for this contract). Only the observable outcome, the precedence rules and the per-event table are fixed here.

## 1. Outcome and target user

**Target user:** a rapper writing bars to a beat whose tempo is already written in the song's structure plan (`.bars.json`), usually produced by the chat-AI prompt or typed once by hand.

**Outcome:** today a lyric with a sibling sidecar carrying `"bpm": 92` opens with the bottom line still showing `125 BPM`; the writer has to remember the tempo and retype it with taps or `Ctrl+Up`. With this feature, adopting a plan that names a tempo sets the editor's working BPM to that tempo — the bottom line, the syllable-density gutter, the song map and a running metronome/pulse all work at the plan's BPM immediately. Success: opening a lyric with its plan (or loading a plan with `Ctrl+P`) puts the editor at the song's tempo without the writer touching the BPM controls, while the plan file stays read-only and the lyric document is never dirtied.

The plan's `bpm` is an already validated integer in 60–220 (`share/structure-plan.schema.json`); absent means "no opinion" (`Plan::bpm = 0`). The editor's working BPM remains a session setting: clearing the plan, starting a new document, or editing the tempo by hand never writes it back to the plan file.

## 2. User stories

- As a rapper whose sidecar plan carries `"bpm": 92`, I want the lyric to open already at 92 BPM, so the gutter density, song map and pulse match the beat I am writing to.
- As a rapper, I want `Ctrl+P` loading a plan with a tempo to set the working BPM too, so an explicit plan and a sidecar plan behave the same.
- As a rapper, I want a plan without `bpm` to leave my current working tempo alone, so a bare structure-only plan never resets my session.
- As a rapper, I want my manual tempo change (tap, `Ctrl+Up`/`Ctrl+Down`, popover ±) to stick while I work, so I can rehearse at another tempo without the plan fighting me; and I want reopening the file or loading the plan again to bring the authored tempo back.
- As a writer whose sidecar or plan is invalid, I want an error message naming the file and field and my current BPM exactly as it was.
- As a keyboard user, I want adoption to change only the BPM number — no panel opens, focus does not move, nothing is marked unsaved.

## 3. Settled product decisions

All seven recommendations from the task card are **confirmed as written**, with one carve-out recorded for D2/D3 so the existing open-time lyric-sheet BPM header behaviour stays intact. The implementer follows these verbatim.

| # | Decision | Settled answer |
| --- | --- | --- |
| D1 | Adopting a plan that carries `bpm` sets the editor BPM, on both the sidecar auto-adopt (`openPath`) and explicit `Ctrl+P` `loadPlan` success. | **Confirmed — yes, both paths.** The value is already validated 60–220, so it is applied exactly; no clamp message. |
| D2 | A plan without `bpm` leaves the current editor BPM unchanged. | **Confirmed for plan adoption — yes.** Carve-out: opening a lyric still runs the existing inline lyric-sheet BPM header rule (`- BPM exato : 128 BPM` in the lyric text sets 128 on open, tested today). The plan has no opinion; the document's own header rule is unchanged (§3.1). |
| D3 | `clearPlan()`, `newDocument()`, and opening another lyrics file with no sidecar leave the current editor BPM unchanged (BPM is a working setting, not plan-owned — unlike `youtube`, which is track-owned and cleared). | **Confirmed — yes, leave unchanged by the plan.** Same carve-out as D2: when opening another lyric file, its own inline BPM header (if any) still applies on open as it does today; otherwise the current BPM carries over. |
| D4 | A manual BPM change after a plan load sticks until the next plan adoption; reopening the file or loading the plan again re-applies the plan `bpm`. | **Confirmed — yes.** Includes loading the same plan again when the plan content did not change (the plan-equality check must not suppress re-applying `bpm`). |
| D5 | Failure paths (invalid sidecar, invalid explicit load) never change BPM — keep the existing invariant. | **Confirmed — yes.** |
| D6 | If the metronome/pulse is running when a plan with `bpm` is adopted it retimes to the new interval; the document is never marked dirty; no panel opens and focus does not move. | **Confirmed — yes.** |
| D7 | No new UI in v1: the bottom line simply shows the new number; nothing surfaces "bpm from plan". | **Confirmed — yes.** No new strings, no new controls, no new shortcuts; stated as out of scope. |

### 3.1 Precedence of BPM sources (settles the D2/D3 carve-out)

Three things can set the editor's working BPM. When two apply to the same moment, the higher wins:

1. **Adopted plan `bpm`** — highest. A valid plan carrying `bpm` sets the working BPM on adoption, even if the lyric text carries a different inline BPM header (e.g. text says `128 BPM`, sidecar says `92` → editor BPM is 92).
2. **Inline lyric-sheet BPM header** — existing behaviour, unchanged. On `openPath`, if no adopted plan `bpm` applies (sidecar missing, invalid, or valid without `bpm`), an inline annotation in the lyric text (`125.0 BPM`, `- BPM exato : 128 BPM`) still sets the working BPM exactly as it does today, at the same point in the open flow (after the lyrics are loaded and the first analysis runs).
3. **Previous working BPM** — otherwise carried over untouched (initial default stays 125).

A manual change is not in this list: it overrides the current value for the session and is never overwritten until the next plan adoption (D4) or, on open, the header rule above. This carve-out keeps the existing, tested open behaviour (`backendSavesAtomicallyAndBuildsTraceStencil`: opening a 128 BPM header sheet yields 128) and is explicitly out of scope to change.

## 4. Acceptance criteria

### 4.1 Adopting a plan that carries `bpm`

- Given a lyric document is open (or being opened) and the editor BPM is `X`, when a valid sibling sidecar (`.bars.json`) carrying `bpm = N` is auto-adopted by `openPath`, then the editor's working BPM becomes `N`; the bottom-line BPM chip shows `N BPM`; the syllable-density gutter and song map are recomputed at `N`; and `bpmChanged` is reported to the window.
- Given any document state, when a valid plan carrying `bpm = N` is loaded explicitly (`Ctrl+P`, plan picker, or the map's load action → `loadPlan(path)` success), then the editor's working BPM becomes `N` with the same observable effects as the sidecar adopt.
- Given the editor BPM is already `N` and a plan carrying `bpm = N` is adopted, then nothing visible changes and no `bpmChanged` is emitted.
- Given the lyric text carries an inline BPM header with a different value (`128 BPM`) and the adopted plan carries `bpm = 92`, then the editor BPM is `92` (the plan wins, §3.1).
- Changing BPM to the adopted value never edits the lyric text, never marks the document dirty (an already-dirty document stays dirty), never clears the dirty flag, never changes the file path and never triggers the unsaved-changes prompt.

### 4.2 A plan without `bpm`

- Given a valid plan without `bpm` is adopted by `openPath` (valid sidecar without `bpm`) or by explicit `loadPlan(path)` success, then the plan changes nothing about the editor's working BPM: on explicit load the current BPM is kept (whatever a previous plan or a manual change set it to); on `openPath` the existing inline lyric-sheet header rule (§3.1) still applies if the text carries one, otherwise the previous BPM is kept.
- A plan without `bpm` never resets the working BPM to the initial default 125 and never reverts a value set by a previous plan with `bpm`.

### 4.3 Metronome and pulse while adopting

- Given the visual metronome/pulse is running at `X` when a plan carrying `bpm = N` is adopted, then the pulse keeps running and its timer interval becomes the interval for `N` (the same interval the existing BPM control would set); it does not stop, restart or reset its beat count.
- Given the pulse is stopped when the plan is adopted, then it stays stopped; the next start uses the new BPM.
- Given the pulse is running and the adopted plan carries no `bpm` (or the plan event is a clear, new document or failure), then its running state and interval are untouched.

### 4.4 Manual BPM changes and persistence

- **Before any plan load (or when the last adopted plan had no `bpm`):** the existing controls behave as today — `Ctrl+Up` / `Ctrl+Down` change BPM by +1 / −1 clamped to 60–220, `Ctrl+T` tap tempo (existing multi-tap window) and the BPM popover's −/+ buttons and Tap button set BPM through the same clamps and intervals. The chosen value sticks until a plan carrying `bpm` is adopted.
- **After a plan load:** the same manual controls change the working BPM and **override** the plan's value for the session; the plan file is not rewritten. The manual value sticks through further edits, cursor moves, saves, panel toggles and playback, and through loading a plan that carries no `bpm`.
- **Re-application:** reopening the lyric file (sidecar re-resolution) or loading the plan again (`loadPlan(path)` success, including the *same* plan whose content did not change) re-applies the plan's `bpm`, discarding the manual override for that value.
- A manual BPM change never marks the document dirty or clean and never writes the plan file.

### 4.5 Clearing, new document, other documents, failures

- **`clearPlan()`** — the editor BPM is left exactly as it is (BPM is a working setting, not plan-owned; unlike the `youtube` field it is not cleared). The pulse keeps its state and interval.
- **`newDocument()`** — the editor BPM is left as it is; the pulse keeps its state and interval.
- **Opening another lyric file** — the new document re-resolves its plan per ADR-001: a valid sidecar with `bpm` sets BPM (§4.1); a valid sidecar without `bpm`, a missing sidecar or an invalid sidecar leave the plan's effect on BPM as in §4.2/§4.6, with the new lyric's own inline header rule still applying.
- **Invalid sidecar / invalid explicit load / failed `openPath`** — the editor BPM is untouched; the invalid plan is never adopted; the error banner names the file and first offending field (e.g. `$.bpm: must be between 60 and 220`); the previous plan, if any, survives an invalid explicit load.

### 4.6 No unexpected BPM changes

- Saving, save-as, typing/editing lyrics, cursor movement, section jump from the song map, stencil pin/toggle/trace-sheet creation, opening/closing the song map or inspector, and every playback action (URL entry, play, pause, seek, volume, loop, track end, playback errors) leave the editor BPM unchanged. Editing text that contains a BPM number does not change the working BPM until the file is reopened.
- Clearing the error banner, changing language, zoom or word wrap leave the editor BPM unchanged.

### 4.7 Focus, panels, dirty flag and data safety

- Plan adoption (sidecar or explicit) never opens or closes a panel and never moves focus: no panel appears, the editor/panel focus stays where it was, the song map and bottom-line chip simply refresh to the new number.
- If the BPM popover is open while a plan carrying `bpm` is adopted, the popover stays open and its displayed value and the bottom-line chip update live to the new BPM; focus stays on the popover control that had it.
- No BPM change caused by a plan adoption ever edits lyric text, changes the file path, marks the document dirty/clean, or triggers the unsaved-changes prompt.
- **The plan file is never written** by any event in this contract (adoption, clear, manual BPM change, save, save-as, edits). Only the chat AI / the user edits `.bars.json`; this feature adds no new write path and no schema change.

### 4.8 Visual and i18n bar

- No new visible strings, controls, shortcuts, badges or layout. The bottom-line BPM chip shows the new `N BPM` using the existing translated format and starts/stops nothing. Nothing labels the value as coming from the plan (out of scope, D7).
- Dark/light themes, RTL (`ar`), stencil split and inspector open keep rendering as before; no QML warnings on plan load with the popover open or closed.

## 5. Per-event table

Columns: editor BPM before → after; metronome/pulse; document dirty flag; focus and panels; plan file on disk. "Header rule" means the existing inline lyric-sheet BPM annotation on `openPath` (§3.1). "Retimes" means the pulse keeps running at the interval for the new BPM without stopping or resetting its beat count.

| Event | Editor BPM before → after | Metronome / pulse | Document dirty flag | Focus / panels | Plan file on disk |
| --- | --- | --- | --- | --- | --- |
| `openPath(P)` success + valid sidecar with `bpm = N` | before `X` → `N` (plan wins over any inline header; if `X == N` no change and no signal) | running: retimes to `N`; stopped: stays stopped | file load sets clean (`false`); plan adoption changes nothing | no panel opens/closes; focus unchanged; chip and map refresh to `N` | never written |
| `openPath(P)` success + valid sidecar without `bpm` | plan leaves BPM unchanged; header rule may set the lyric's inline value; otherwise stays `X` | retimes only if the header rule changed BPM; running state unchanged | clean (`false`) as on any successful open | unchanged | never written |
| `openPath(P)` success + sidecar invalid | plan changes nothing; header rule may still apply as today; otherwise stays `X` | unchanged (retimes only if header rule changed BPM) | clean (`false`); error banner names sidecar + first error | unchanged; error banner shown | never written |
| `openPath(P)` success + no sidecar (includes opening another lyric file) | plan cleared; BPM unchanged by the plan (header rule may apply to the new lyric); otherwise stays `X` | running state unchanged; retimes only if header rule changed BPM | clean (`false`) | unchanged | never written |
| `openPath(P)` failed (unreadable) | unchanged (`X`) | unchanged | unchanged | unchanged; previous document/plan stay | never written |
| `loadPlan(path)` success with `bpm = N` | before `X` → `N` (also when the same plan is loaded again) | running: retimes to `N`; stopped: stays stopped | unchanged (dirty stays dirty, clean stays clean) | no panel opens/closes; focus unchanged | never written |
| `loadPlan(path)` success without `bpm` | unchanged (`X`; does not revert to 125) | unchanged | unchanged | unchanged | never written |
| `loadPlan(path)` failure | unchanged (`X`) | unchanged | unchanged | unchanged; error banner shown; previous plan survives | never written |
| `clearPlan()` | unchanged (`X`; BPM not plan-owned) | unchanged (keeps running at same interval) | unchanged | map empties per existing behaviour; no BPM focus/panel change | never written |
| `newDocument()` | unchanged (`X`; does not reset to 125) | unchanged | clean (`false`) as on new document | unchanged | never written |
| Manual change before a plan load: `Ctrl+Up` / `Ctrl+Down` (+1/−1, clamped 60–220) | `X` → clamped `X±1` | running: retimes; stopped: stays stopped | unchanged (not dirtied) | focus stays in editor; popover (if open) updates live | never written |
| Manual change before a plan load: `Ctrl+T` tap tempo | `X` → tapped tempo per existing tap window, clamped 60–220 | running: retimes; stopped: stays stopped | unchanged | focus stays in editor | never written |
| Manual change before a plan load: popover −/+ or Tap | `X` → result, clamped 60–220 | running: retimes; stopped: stays stopped | unchanged | popover stays open; focus stays in popover | never written |
| Manual change after a plan load | `X` → manual result, clamped 60–220; overrides the plan value and sticks until the next plan adoption | running: retimes; stopped: stays stopped | unchanged | focus unchanged; popover (if open) updates live | never written (plan keeps its authored `bpm`) |
| Re-open the file or `loadPlan` the same plan after a manual change | manual value → plan's `bpm` (per rows above; header/presence rules apply) | running: retimes; stopped: stays stopped | per the open/load row (clean on open; unchanged on explicit load) | per the open/load row | never written |
| BPM popover open while a plan loads | `X` → plan `bpm` (or unchanged per the row above) | per the load row (running: retimes to new BPM) | per the load row | popover stays open, value and chip update live; focus stays where it was; no panel opens/closes | never written |
| Save (`Ctrl+S`) | unchanged (`X`) | unchanged | dirty → clean per existing save behaviour | unchanged | plan not written |
| Save-as (`Ctrl+Shift+S`) | unchanged (`X`) | unchanged | per existing save-as behaviour | dialog behaviour unchanged | plan not written |
| Edit lyric text (typing, paste, undo/redo) | unchanged (`X`); an inline BPM number typed into the text has no effect until reopened | unchanged | becomes dirty (`true`) per existing edit | unchanged | never written |
| Cursor move / section jump from the song map | unchanged (`X`) | unchanged | unchanged | existing jump focuses the editor and scrolls; no panel/overlay change from BPM | never written |
| Stencil pin / toggle / trace-sheet creation | unchanged (`X`) | unchanged | per existing stencil behaviour | per existing stencil behaviour | never written |
| Song map open/close (`Ctrl+M`, click) / navigate | unchanged (`X`) | unchanged | unchanged | per existing song-map behaviour | never written |
| Inspector open/close (`Ctrl+R`) / word pick | unchanged (`X`) | unchanged | unchanged | per existing inspector behaviour | never written |
| Playback events: URL entry, play, pause, cancel, seek, volume, loop, track end, playback error/dismiss | unchanged (`X`) | unchanged (pulse is not tied to playback in v1) | unchanged | per existing transport behaviour | never written |
| Plan validation CLI (`bars plan-validate [--json]`) | not applicable (no editor) | not applicable | not applicable | not applicable | read-only, never written |

- In every row — including every failure path — a plan event never edits lyric text, never triggers the unsaved-changes prompt and never writes the plan file. Non-BPM plan fields (`title`, `youtube`, `sections`, `hint`) keep the behaviour fixed by ADR-001 and ADR-002.
- Plan adoption order (observable): the plan is adopted, the song map updates, the URL field updates per ADR-002, and the BPM is applied; the BPM application must follow the plan adoption and must not be suppressed by a plan-equality check or overwritten by the `openPath` header rule when the plan carries `bpm`.

## 6. Edge cases the contract settles

| Case | Required behaviour |
| --- | --- |
| Plan `bpm` equals current editor BPM | No visible change, no `bpmChanged`; running pulse keeps its interval. |
| Plan `bpm` at boundaries 60 or 220 | Applied exactly as authored. |
| Plan `bpm` invalid (`59`, `221`, `300`, non-integer) | Plan rejected like any invalid plan (`out_of_range` / `invalid_type` at `$.bpm`); editor BPM unchanged; previous plan survives explicit load. |
| Plan carries `bpm` and lyric text carries a different inline BPM header | Plan `bpm` wins on open (§3.1). |
| Plan without `bpm` loaded after a plan that set 92 | Editor BPM stays 92 (or the manual value); never resets to 125. |
| `clearPlan()` after a plan set 92 | Editor BPM stays 92; pulse keeps running at 92 if it was running. |
| `newDocument()` after a plan set 92 | Editor BPM stays 92. |
| Manual change after plan load, then `Ctrl+P` load of the *same* plan | Plan `bpm` is re-applied even though the plan content did not change. |
| Manual change after plan load, then file reopened | Sidecar `bpm` re-applied. |
| Loading a plan with `bpm` while the document is dirty | BPM changes; document stays dirty; no save prompt appears. |
| BPM popover open during plan load | Popover stays open with the new value and chip; focus stays; no re-open animation required beyond existing binding refresh. |
| Pulse running during adoption | Keeps running; interval becomes the new BPM's interval; beat count not reset. |
| Sidecar edited on disk while the lyric stays open | Not re-read until the file is reopened or the plan is loaded again (no watching, per ADR-001). |
| Invalid sidecar on open | Plan not adopted; editor BPM follows only the existing header rule; error banner names the sidecar and field. |
| `openPath` failure | Everything unchanged, including BPM and the previous document/plan. |
| `bars plan-validate --json` on a plan with `bpm` | Reports the authored `bpm` (unchanged behaviour); writes nothing. |

## 7. Out of scope for v1

- Any UI that surfaces the plan as the BPM's source: badges, "BPM from plan" labels, "restore plan BPM" actions, BPM-conflict prompts or notifications. The bottom line just shows the new number (D7).
- Writing the working BPM (or manual changes to it) back to `.bars.json`; any new plan write path; changing the schema or its `bpm` description ("Optional target BPM" stays in `share/structure-plan.schema.json`).
- Changing the existing inline lyric-sheet BPM header rule or the initial default 125 BPM.
- New shortcuts, new i18n strings, BPM popover or bottom-line layout changes, metronome/pulse changes beyond retiming at the adopted BPM.
- Tying playback position or the metronome to the plan (ADR-002's out-of-scope rules still hold); per-section or per-bar BPM; beat detection from audio.
- Re-applying the plan BPM when the sidecar changes on disk without reopen; multiple simultaneous plans; per-document BPM persistence across app launches.

## 8. Validation claims this feature must prove

- **Functional:** sidecar with `bpm` sets the editor BPM on open; explicit `loadPlan` success with `bpm` sets it; plan without `bpm` leaves it unchanged; invalid sidecar and invalid explicit load leave it unchanged with the existing error message; `clearPlan`, `newDocument` and opening another file leave it unchanged; manual changes before and after load stick and are overridden by the next adoption (including re-loading the same plan); boundaries 60 and 220 apply and 59/221 are rejected.
- **Precedence:** text header 128 + sidecar 92 → 92; text header 128 + sidecar without `bpm` → 128; text header 128 + invalid sidecar → existing header behaviour; `loadPlan` with `bpm` over a manual value sets the plan value; `loadPlan` without `bpm` keeps the manual value.
- **Metronome/pulse:** running pulse retimes to the new BPM's interval on adoption without stopping or resetting the beat; stopped pulse stays stopped; unchanged BPM leaves the interval alone.
- **Data safety:** after every event in §5, lyric text, file path, unsaved prompt and the plan file on disk are unchanged; dirty flag only changes where the existing open/save/new/edit behaviour already changes it; `./bin/test` stays green (including the existing `backendSavesAtomicallyAndBuildsTraceStencil` 128 BPM open test).
- **Focus/panels/QML:** no panel opens or closes and focus does not move on plan adoption; the bottom-line chip and an open BPM popover update live to the new BPM; `qmllint` clean if any QML is touched; no QML warnings on load.

## 9. Acceptance checklist

- [ ] Opening a lyric with a sibling sidecar carrying `bpm = 92` shows `92 BPM` in the bottom line; the gutter density and song map use 92; the lyric opens normally and clean.
- [ ] `Ctrl+P` loading a valid plan with `bpm` sets the editor BPM; loading one without `bpm` leaves it unchanged.
- [ ] A plan `bpm` wins over an inline lyric-sheet BPM header; with no plan `bpm` the existing header rule applies as before.
- [ ] An invalid sidecar or invalid explicit load shows the existing `Invalid plan …` error and leaves the editor BPM, previous plan and dirty flag untouched.
- [ ] `clearPlan()`, `newDocument()` and opening another lyric file do not reset or clear the working BPM (header rule excepted).
- [ ] Manual `Ctrl+Up`/`Ctrl+Down`, `Ctrl+T` tap and popover −/+/Tap change BPM and stick after a plan load until the next plan adoption; reopening the file or loading the same plan re-applies the plan `bpm`.
- [ ] A running metronome/pulse keeps running and retimes to the adopted `bpm`; a stopped one stays stopped.
- [ ] Save, save-as, edits, cursor/section jumps, stencil, song map, inspector and all playback events never change the working BPM.
- [ ] An open BPM popover stays open, its value and the chip update live, focus does not move, no panel opens/closes, and the document is never dirtied by any plan adoption.
- [ ] The plan file is never written by any event; no new UI, strings, shortcuts or schema changes; `./bin/test` remains green.
