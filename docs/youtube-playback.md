# Product contract — YouTube playback alongside the lyrics (v1 transport)
Status: product contract for the YouTube playback feature, branch `feat/youtube-playback`. Product behaviour is fixed here; engine details, field limits, error codes, module boundaries and layout belong to the architecture ADR. Only `.bars.json`'s `youtube` field, the shortcuts and the visible outcomes are fixed here.

## 1. Outcome and target user
**Target user:** a rapper writing bars to a beat that lives on YouTube.
**Outcome:** today the writer plays the beat in a browser tab and alternates windows to hear where a line lands. With this feature the writer pastes the link into Bars and controls the music without leaving the window: play/pause, seek, volume, loop the whole track, and a live position/duration read out beside the lyrics. Success: the writer never needs a second window or player to write to the beat. Playback needs `mpv` and `yt-dlp` on the system (Bars neither bundles nor installs them) and never risks the lyrics.

## 2. User stories
- As a rapper, I want to paste a YouTube URL into Bars and start the beat, so the music plays while I write in the same window.
- As a rapper, I want play/pause, seek, volume, loop-the-track and live position/duration, so I can rehearse a line or repeat the beat without touching a browser.
- As a rapper whose `.bars.json` already names the beat, I want the URL field filled from the plan without audio starting by itself, so opening a song never surprises me.
- As a writer with a bad link, a missing tool or a failed stream, I want a clear translated message in the window and my lyrics exactly as they were.
- As a keyboard user, I want one shortcut to the URL field and one for play/pause, with no collision and no bare letter key.

## 3. Acceptance criteria

### 3.1 Entering a URL and starting playback
- Given an idle window, when the writer enters or pastes an accepted YouTube URL (`youtube.com`/`www.`/`m.`/`music.youtube.com` watch links, `youtu.be/ID`, `shorts/`, `embed/`, `live/`) and presses Enter or Play, playback starts from 0:00. Surrounding spaces are ignored; extra parameters (`list=`, `t=`, `si=`) are kept with the URL for playback.
- Given the entry is empty, not http(s), not a YouTube host, or has no video id, when the writer submits it, Play is refused with a clear translated in-window message saying a YouTube link is required; nothing is spawned, current playback continues untouched, and the lyrics are unchanged.

### 3.2 Transport while writing
- **Play/pause:** one toggle starts (from idle/stopped with a valid URL), pauses while playing and resumes from the same position while paused. Pressing pause while still loading cancels the load and returns to idle. Pressing play after an error retries.
- **Seek:** a position slider shows the current point; dragging previews the target time, releasing seeks there. Unavailable while no track is loaded or the duration is unknown.
- **Volume:** 0–100, applied immediately, kept for the session across tracks; launch restores full volume.
- **Loop whole track:** a toggle, off by default, kept for the session.
- **Position/duration:** shown `m:ss` (minutes may exceed 59, e.g. `65:03`); position advances once per second while playing and freezes when paused. Unknown duration shows `--:--` and disables seeking.
- **Track end, loop off:** playback stops, position resets to `0:00` (duration still shown), the control shows Play, and Play restarts the track from 0:00. **Loop on:** playback restarts from 0:00 automatically and keeps looping.

### 3.3 Changing, clearing and failing during playback
- Editing the URL text without submitting changes nothing. Submitting a changed URL while playing stops the old track and starts the new one from 0:00 if valid; if the new URL is invalid, the message from 3.1 shows and the old track keeps playing. Submitting the same URL again restarts it from 0:00 (never two processes or overlapping audio).
- Clearing the URL (empty entry submitted, or the field's clear action) stops playback immediately, resets position/duration to `0:00` / `--:--`, returns to idle and clears the message. The field never writes to disk: `.bars.json` stays authored by the chat AI and read by Bars.
- If the track fails mid-play (player process exits, stream fails), playback stops, a translated in-window message says the track could not be played, position resets, retry is available, and lyrics, dirty flag and file path are untouched.

### 3.4 Missing tools and network failures
- Given `mpv` or `yt-dlp` is not installed, when playback is requested nothing is spawned; a translated in-window message names the missing tool(s), the transport shows playback unavailable and the editor keeps working normally.
- Given the stream fails (video unavailable, private, no connection, extraction error), a translated in-window message says the track could not be played, the app never crashes, the lyrics are untouched, and both retry and a different URL work.

### 3.5 The `.bars.json` `youtube` field (optional)
- The schema stays `bars.structure-plan/v1` and gains one optional string field `youtube` holding a YouTube URL (bounded length set by the ADR). A plan without it stays valid; the chat-AI prompt emits it only when the conversation gives a YouTube link.
- A plan whose `youtube` is present but not an accepted YouTube URL is rejected like any other invalid plan: same translated error channel naming the file and the offending `youtube` field; previous plan (if any), URL field and playback stay as they were.

| Event | Track URL field | Playback |
| --- | --- | --- |
| Open a document with a valid sidecar plan | `youtube` if present, else empty | stopped; never autoplays |
| Explicit load of a valid plan | `youtube` if present, else empty | any playback stopped; no autoplay |
| Explicit load of an invalid plan / invalid sidecar | unchanged (no plan adopted) | unchanged |
| Clear the plan | cleared | stopped |
| Open another document | `youtube` of the new document's plan, else empty | stopped |
| New document | cleared | stopped |

- Loading, replacing or clearing a plan never autoplays audio. Saving or editing lyrics never changes the URL field or stops playback.

### 3.6 Keyboard
- `Ctrl+L` focuses the track URL field with its text selected; `Esc` returns focus to the editor. `Ctrl+Shift+Space` toggles play/pause from anywhere in the window.
- Neither collides with existing shortcuts: `F1`, `Ctrl+?`, `Ctrl+O`, `Ctrl+P`, `Ctrl+M`, `Ctrl+S`, `Ctrl+Shift+S`, `Ctrl+N`, `Ctrl+Q`, `Ctrl+H`, `Ctrl+D`, `Ctrl+Shift+D`, `Ctrl+R`, `Ctrl+Space`, `Ctrl+T`, `Ctrl+Up`, `Ctrl+Down`, `Ctrl+=`, `Ctrl++`, `Ctrl+-`, `Ctrl+0`, `Alt+Z`. Both appear in the F1 / Ctrl+? help overlay and the README table.

### 3.7 Data safety
- Nothing in playback (start, pause, seek, volume, loop, URL change, errors, missing tools, track end) edits lyric text, marks the document dirty, changes the file path or triggers the unsaved-changes prompt. Open, save, save-as, new, the unsaved prompt, song map, rhyme highlighting, stencil, BPM/metronome and inspector behave as before.

### 3.8 Visual and i18n bar
- At 760×500 minimum, in dark and light Omarchy themes with stencil split and inspector open, the transport strip is legible; URL field, controls, time and loop state are never clipped, never overlap editor, song map or status bar, and never squeeze the editor below usable width.
- Every visible string (labels, placeholders, states, errors, actions) is translated through the existing Translator in en, pt-BR, da and ar; pt-BR is default; ar mirrors the strip right-to-left and text stays readable. No QML warnings on load or interaction.

## 4. Out of scope for v1
- Looping the cursor's song-map section, or any tie between playback position and song-map sections, BPM, beat pulse or metronome.
- Video display, thumbnails, playlist/browse management, search, recommendations, history, download/offline caching, audio-reactive visuals, per-track BPM or beat detection.
- Editing or writing `.bars.json` from the UI, changing `schema`, extra plan metadata.
- Multiple simultaneous tracks, crossfade, speed/pitch, equaliser, keyboard media keys, background playback after Bars closes.
- Bundling, installing or auto-detecting installs of `mpv`/`yt-dlp`; macOS/Windows support.

## 5. Edge cases the contract settles

| Case | Required behaviour |
| --- | --- |
| No URL submitted | Play refused, translated "YouTube link" message, nothing spawned. |
| URL with playlist/time params | Accepted, params kept; starts at the link's start time if the player honours it. |
| Very long URL / surrounding spaces | Trimmed; beyond the ADR length cap → same invalid-URL message, nothing spawned. |
| Non-YouTube or non-http(s) URL | Rejected with translated message, nothing spawned, current playback untouched. |
| Live stream / no duration | Position counts up, duration `--:--`, slider disabled, loop toggle has no effect. |
| Seek before duration known | Slider disabled until duration is known; no seek issued. |
| Pause at end / seek to end | Same as track end per 3.2 (loop off: stopped at 0:00; loop on: restarts). |
| Loop toggled before playback / mid-track | Stored, starts nothing, applies at the next track end. |
| URL changed while playing | Old track stops, valid new track starts at 0:00; invalid keeps old playing. |
| Same URL submitted again | Restarts from 0:00; never two processes or overlapping audio. |
| Track fails mid-play (player exits) | Stops, translated message, position reset, retry works, lyrics untouched. |
| Missing mpv / yt-dlp | No spawn; translated message names the missing tool(s); editor keeps working. |
| Plan `youtube` invalid / too long | Plan rejected naming the field; previous plan, URL field and playback unchanged. |
| Plan without `youtube` | Valid; URL field empty; playback stopped. |

## 6. Validation claims this feature must prove
- **Functional:** URL entry and validation, play/pause, seek, volume, loop toggle, position/duration and track end with loop off and on, URL change, clear, mid-play failure.
- **Data safety:** after every playback action and error path, lyric text, dirty flag, file path and unsaved prompt are unchanged; save/open/new keep working; no crash.
- **Real-world playback:** one real YouTube link resolves and plays audio through `mpv` + `yt-dlp` on the dev machine, seek and duration are correct, track end behaves as specified.
- **Missing-tool behaviour:** with each of `mpv` and `yt-dlp` hidden, no process spawns, the message names the tool, and the editor keeps writing and saving.
- **UX/visual:** transport legible, unclipped and non-overlapping at 760×500 in dark and light themes with all panes open; error and missing-tool notices readable and dismissible.
- **i18n:** new strings pass en/pt-BR/da/ar catalog tests; pt-BR default; ar RTL mirrored, unclipped, ungarbled.
- **Schema compatibility:** existing v1 plans without `youtube` validate and behave identically; a valid `youtube` loads and fills the field with no autoplay; an invalid `youtube` is rejected by both the app and `bars plan-validate`. `./bin/test` stays green.

## 7. Acceptance checklist
- [ ] Valid YouTube URL starts playback; empty/invalid/non-YouTube URL is refused with a translated message and nothing is spawned.
- [ ] Play/pause, seek, volume, loop toggle and live `m:ss` position/duration behave per 3.2, including track end with loop off (stops at 0:00) and loop on (restarts).
- [ ] Unsubmitted URL edits do nothing; new valid URL restarts; invalid stops nothing; clear stops and resets; mid-play failure shows a translated message and stays retryable.
- [ ] Missing `mpv`/`yt-dlp` and stream/network errors show translated in-window messages; no crash; editor keeps working.
- [ ] `.bars.json` `youtube`: valid plan fills the field with no autoplay; absent leaves it empty; invalid plan rejected naming the field; clear/replace/open-other/new match 3.5.
- [ ] Track URL edits never write the plan file, lyrics, dirty flag, file path or unsaved prompt; save/open/new/plan-validate unchanged.
- [ ] `Ctrl+L` focuses the URL field (`Esc` returns to editor); `Ctrl+Shift+Space` toggles play/pause; no collision; both in F1 overlay and README table.
- [ ] Transport legible at 760×500 dark/light with all panes open; pt-BR/en/da/ar translated, ar mirrored; no QML warnings.
- [ ] Real link plays end-to-end with `mpv` + `yt-dlp`; `./bin/test` green without them.
