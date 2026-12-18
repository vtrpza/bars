# ADR 002 — YouTube playback: YtPlayer/mpv IPC, URL validation, `youtube` plan field, transport UI

Status: accepted for the YouTube-playback feature, branch `feat/youtube-playback`. Product contract: `docs/youtube-playback.md`. Amends ADR 001 (`docs/adr-structure-plan.md`) §1, §3, §5, §7 as listed in §5.4. Implementer cards quote this document verbatim.

## 1. Modules and dependency direction

```
YouTubeUrl::validate            src/youtubeurl.{h,cpp}   QtCore only (QString, QUrl)
   ▲                ▲                    ▲
StructurePlan::parse*   Backend (plan events)   YtPlayer (UI entry + recheck)
   │                                         │
Plan.youtube ─► Backend::openPath/loadPlan/clearPlan/newDocument ─► YtPlayer::setTrackUrl  (no autoplay)
YtPlayer (QtCore + QtNetwork) ── QProcess (mpv) + QLocalSocket (--input-ipc-server) ──► mpv + yt-dlp
main.cpp: context properties translator, theme, backend, ytPlayer (= backend.player())
Main.qml ─► TransportStrip.qml (bindings + invokables only)
```

- `src/youtubeurl.{h,cpp}` is pure and QtCore-only; source code includes it only via `structureplan.h` (ADR 001 §3) and `ytplayer.cpp`; `backend.cpp`, `main.cpp`, QML and GUI code never include it directly.
- `src/ytplayer.{h,cpp}` depends on QtCore + QtNetwork + `youtubeurl.h` only. Never includes `backend.h`, `structureplan.h`, Gui/Quick/Qml or QTextDocument. No QML, no JSON plan knowledge.
- `Backend` owns `YtPlayer *m_player = new YtPlayer(this)` (constructed at the top of the `Backend` ctor) and exposes `YtPlayer *player() const`. No new `Backend` Q_PROPERTY.
- `main.cpp` adds `engine.rootContext()->setContextProperty("ytPlayer", backend.player())`. QML touches only the `ytPlayer` context property; it never spawns processes, emits IPC or validates URLs.

## 2. URL validation — `namespace YouTubeUrl`

```cpp
// src/youtubeurl.h — QtCore only.
namespace YouTubeUrl {
inline constexpr int kMaxUrlChars = 2048;
struct Result { bool ok = false; QString url; }; // url = trimmed input verbatim when ok, else ""
Result validate(const QString &input);
}
```

One pure function, `YouTubeUrl::validate`, shared by the plan parser and `YtPlayer::playUrl`:

1. The length cap applies to the **raw** input string, matching JSON Schema `maxLength`: reject when `input.toUcs4().size() > kMaxUrlChars` before trimming (surrounding spaces count toward the cap). Then `trimmed = input.trimmed()`; reject when empty.
2. Parse `QUrl(trimmed, QUrl::StrictMode)`; require `isValid()`, scheme `http` or `https` (case-insensitive), non-empty host, no `userInfo`, no explicit port (`port() == -1`).
3. Host, lowercased, must be exactly one of:
   - `youtu.be`, `www.youtu.be`: path `/ID` (one optional trailing `/`) → `ID`.
   - `youtube.com`, `www.youtube.com`, `m.youtube.com`, `music.youtube.com`: path `/watch` or `/watch/` with query parameter `v=ID`; or path `/shorts/ID`, `/embed/ID`, `/live/ID` (one optional trailing `/`).
   - `youtube-nocookie.com`, `www.youtube-nocookie.com`: path `/embed/ID` (one optional trailing `/`) only.
   - Any other host or subdomain is rejected.
4. Video id: exactly 11 characters, each in `[A-Za-z0-9_-]`.
5. Query string and fragment are not filtered or rewritten: `list`, `t`, `si`, `start`, … and fragments are preserved verbatim because the whole trimmed input goes to `mpv loadfile`. Only `v` on `/watch` is inspected (first `v` item).
6. `Result.url` is the trimmed input, never canonicalized. Rejection returns `{false, ""}`; each caller owns its message: plan → `$.youtube: must be a YouTube URL`, UI → `A YouTube link is required.`

## 3. YtPlayer public API (`src/ytplayer.h`)

```cpp
class YtPlayer : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString trackUrl READ trackUrl NOTIFY trackUrlChanged)          // submitted/plan URL, "" none
    Q_PROPERTY(QString playbackState READ playbackState NOTIFY playbackStateChanged) // idle|loading|playing|paused|error
    Q_PROPERTY(int positionMs READ positionMs NOTIFY positionChanged)          // 0..durationMs
    Q_PROPERTY(int durationMs READ durationMs NOTIFY durationChanged)          // < 0 = unknown (--:--)
    Q_PROPERTY(int volume READ volume NOTIFY volumeChanged)                    // 0..100, default 100
    Q_PROPERTY(bool loopEnabled READ loopEnabled NOTIFY loopEnabledChanged)    // default false
    Q_PROPERTY(QString playerError READ playerError NOTIFY playerErrorChanged) // "" or translated message
public:
    explicit YtPlayer(QObject *parent = nullptr);
    ~YtPlayer() override;
    // plain getters for each READ above
    Q_INVOKABLE bool playUrl(const QString &url);
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void stopTrack();
    Q_INVOKABLE void setTrackUrl(const QString &url); // populate without autoplay; always stops playback
    Q_INVOKABLE void seekToMs(int ms);
    Q_INVOKABLE void setVolumePercent(int percent);
    Q_INVOKABLE void setLoopEnabled(bool enabled);
    Q_INVOKABLE void clearError();
signals:
    void trackUrlChanged();
    void playbackStateChanged();
    void positionChanged();
    void durationChanged();
    void volumeChanged();
    void loopEnabledChanged();
    void playerErrorChanged();
};
```

- `trackUrl` is the submitted/plan URL; unsubmitted text in the QML field is never `trackUrl`.
- `playbackState` is the exact lowercase string `idle`, `loading`, `playing`, `paused`, `error`.
- `playerError` is the sole playback error surface (QML strip). `playUrl` returns `true` only when a valid URL was accepted and handed to (or queued for) mpv; `false` when refused (invalid/empty idle entry, missing tools, spawn/handshake failure).

## 4. mpv integration

### 4.1 Binaries, test overrides, spawn argv

Resolution on every play attempt (so tests can change env): `resolve(envVar, defaultName)` — value containing `/` must exist and be executable; otherwise `QStandardPaths::findExecutable(value)`.
- `BARS_MPV_BIN` (default `mpv`), `BARS_YTDLP_BIN` (default `yt-dlp`), `BARS_MPV_CONNECT_TIMEOUT_MS` (default `3000`). Test-only; production ignores them.
Missing either tool → §4.6, nothing spawned.

Exact argv (each array element one `QProcess` argument; no shell):
```cpp
{ mpvPath, "--no-config", "--no-video", "--no-terminal", "--msg-level=all=warn",
  "--idle=yes", "--force-window=no", "--audio-display=no", "--ytdl-format=bestaudio",
  "--script-opts=ytdl_hook-ytdl_path=" + ytdlpPath,
  "--input-ipc-server=" + socketPath,
  "--volume=" + QString::number(volume),
  "--loop-file=" + (loopEnabled ? QStringLiteral("inf") : QStringLiteral("no")),
  "--pause=no" }
```
No `--load-scripts=no` (ytdl_hook must load). One `QProcess` per `YtPlayer`, spawned lazily on first valid `playUrl`, reused between tracks (`--idle=yes`). Separate channels; last 4 KiB of stderr kept as diagnostic only (never shown in UI; `qWarning()` on failure). On Linux set child modifier `prctl(PR_SET_PDEATHSIG, SIGTERM)`.

### 4.2 Socket path and handshake

- `base` = `XDG_RUNTIME_DIR` when set and an existing directory, else `QDir::tempPath()`; if the resulting path would exceed 100 bytes, use `QDir::tempPath()`, then `/tmp`.
- `socketPath = base + "/bars-mpv-" + QCoreApplication::applicationPid() + "-" + <static atomic counter starting at 1> + ".sock"` (e.g. `/run/user/1000/bars-mpv-12345-1.sock`). Remove any stale file before spawn; remove it after mpv exits and in `~YtPlayer`.
- Handshake: after `start()`, retry `QLocalSocket::connectToServer(socketPath)` every 50 ms until connected or the timeout elapses (default 3000 ms). On timeout or process exit before connect → error `Could not start the audio player.` and kill/reset the process. On connect: send `observe_property` ids 1–6 once, then `set_property` loop-file and volume, then the pending `loadfile` followed by `set_property pause false`. A disconnected socket means a dead process; the next play spawns a fresh mpv.

### 4.3 IPC framing and commands

Newline-delimited compact UTF-8 JSON objects. Every command carries monotonic `"request_id"` (from 1); `QHash<int, QString>` maps id → command name until the reply. Reply `{"error":"success",...}` clears; a non-success reply to `loadfile` → error state; non-success to any other command is ignored (`qWarning`). Messages with `"event"` are events.

| Action | JSON command |
| --- | --- |
| load URL | `{"command":["loadfile","<url>","replace"],"request_id":N}` |
| observe (once per spawn) | `{"command":["observe_property",id,"<name>"]}`: 1 `time-pos`, 2 `duration`, 3 `pause`, 4 `idle-active`, 5 `eof-reached`, 6 `volume` |
| pause | `{"command":["set_property","pause",true\|false],"request_id":N}` |
| volume | `{"command":["set_property","volume",<0..100>],"request_id":N}` |
| loop | `{"command":["set_property","loop-file","inf"\|"no"],"request_id":N}` |
| seek | `{"command":["seek",<seconds>,"absolute+exact"],"request_id":N}` (`seconds = ms/1000.0`, 3 decimals) |
| stop / unload | `{"command":["stop"],"request_id":N}` |
| quit (destructor only, best effort) | `{"command":["quit"]}` |

Every `loadfile` is followed by `set_property pause false` because mpv's `pause` is a global property that persists across `loadfile replace` without emitting a pause property-change; without it a URL submitted while paused would show `playing` while remaining silent.

Events: `file-loaded`; `end-file` (`reason`); `property-change` (`id`, `data`). Property mapping: id 1 number → `positionMs = max(0, qRound(sec*1000))`, null ignored; id 2 number > 0 → `durationMs = qRound(sec*1000)`, missing/null or ≤ 0 → `durationMs = -1` only while `loading`/`playing`/`paused`, ignored in `idle`/`error` so the last known duration survives `end-file` EOF and the trailing duration-unavailable event real mpv emits on unload; id 3 bool → sync playing↔paused when in those states; id 4 bool → §4.6; id 5 bool → stored `m_eofReached`; id 6 number → sync local volume (our own echo equals the local value and is ignored). No polling timer: mpv pushes `time-pos`; the QML formatter floors to seconds, giving the 1 s display cadence.

### 4.4 State machine (states: `idle`, `loading`, `playing`, `paused`, `error`)

Defaults: `idle`, `trackUrl=""`, `positionMs=0`, `durationMs=-1`, `volume=100`, `loopEnabled=false`, `playerError=""`. `playerError` is cleared on a valid start, `stopTrack()`, `setTrackUrl()`, `clearError()`.

| From | Trigger | To | Effects / rule |
| --- | --- | --- | --- |
| idle | `playUrl("")` with `trackUrl==""` | idle | `playerError = A YouTube link is required.`; false; nothing spawns |
| loading/playing/paused/error | `playUrl("")` | idle | clear gesture: `stopTrack()`, `trackUrl=""`, pos 0, dur -1, error ""; false |
| any | `playUrl(non-empty invalid)` | unchanged | `playerError = A YouTube link is required.`; nothing spawned/sent; false |
| any | `playUrl(valid)` | loading | `trackUrl = validate().url`; pos 0; dur -1; error ""; pre-check tools (missing → reset/stop any live process, then error below, no spawn); spawn/handshake if needed; send loop-file, volume, `loadfile <url> replace`, then `set_property pause false`; true once accepted |
| loading | `file-loaded` (or first non-null time-pos) | playing (paused if pause observed true) | |
| loading | `togglePause()` | idle | cancel load: send `stop`; pos 0; dur -1; error ""; `trackUrl` kept |
| playing | `togglePause()` | paused | optimistic state; send pause true |
| paused | `togglePause()` | playing | optimistic state; send pause false |
| idle | `togglePause()` | — | if `trackUrl != ""` → `playUrl(trackUrl)` (restart 0:00); else `playerError = A YouTube link is required.` |
| error | `togglePause()` | — | if `trackUrl != ""` → `playUrl(trackUrl)` (retry); else URL-required message |
| loading/playing/paused | `end-file` reason `eof` | loop off: idle; loop on: unchanged | ignored when a new load is pending/not yet accepted (`m_hasPendingLoad`/`!m_loadAccepted`/state `loading`), so a stale old-track EOF cannot strand the new load; otherwise loop off: pos 0, dur kept, `trackUrl` kept; loop on: mpv restarts (ignore) |
| loading/playing/paused | `end-file` reason `error` or any reason other than `eof`/`stop` | error | pos 0; dur -1; `playerError = The track could not be played.`; kill/reset process; `trackUrl` kept |
| loading/playing/paused | `end-file` reason `stop` | unchanged | we already set the target state before sending `stop` |
| playing/paused | `idle-active == true` | `m_eofReached` ? (eof rule above) : error | backup classification for a trailing idle notification; ignored while loading |
| loading/playing/paused | mpv process `finished`/crashed | error | pos 0; dur -1; `playerError = The track could not be played.`; drop socket, remove file, keep `trackUrl` |
| any | `stopTrack()` | idle | send `stop` (best effort); pos 0; dur -1; error ""; `trackUrl` kept |
| any | `setTrackUrl(url)` | idle | `stopTrack()`, then `trackUrl = url.trimmed()` (verbatim, unvalidated, no autoplay, no tool check) |
| error | `clearError()` | idle | clears `playerError`; in other states only clears `playerError` |
| any | `seekToMs(ms)` | unchanged | only in playing/paused with `durationMs > 0`; clamp to `[0, durationMs]`; set `positionMs` immediately; send `seek` |
| any | `setVolumePercent(p)` | unchanged | clamp 0..100; emit; send `set_property volume` if connected (also used in spawn argv) |
| any | `setLoopEnabled(b)` | unchanged | emit; send `set_property loop-file` if connected; never starts/stops playback |

Error messages (translated in `YtPlayer`, `Q_DECLARE_TR_FUNCTIONS(YtPlayer)`): `A YouTube link is required.` · `Playback unavailable: missing %1.` (`%1` = `mpv`, `yt-dlp`, or `mpv, yt-dlp`, fixed order, comma-joined) · `Could not start the audio player.` · `The track could not be played.`

### 4.5 Lifecycle

`~YtPlayer`: disconnect socket, best-effort `quit`, `terminate()` + `waitForFinished(300)`, then `kill()` + `waitForFinished(1000)`, remove socket file. Since `YtPlayer` is a `Backend` child, this runs on every normal app exit; `PR_SET_PDEATHSIG` covers a crashed process. `Backend` never touches `QProcess` or sockets.

## 5. Plan schema `youtube` field and ADR-001 amendment

### 5.1 Parser
- `src/structureplan.h` includes `youtubeurl.h`; `Plan` gains `QString youtube;` (`""` = absent); add `inline constexpr int kMaxYoutubeChars = YouTubeUrl::kMaxUrlChars;` (2048).
- Root allowed keys add `youtube`; `planEqual` compares `youtube`.
- Validation order: unknown root keys (alphabetical) → missing required (`schema`, `title`, `sections`) → `schema` → `title` → `bpm` (if present) → `youtube` (if present) → `sections`.

| Input | `code` | `fieldPath` | Exact `message` |
| --- | --- | --- | --- |
| absent | — | — | valid; `Plan::youtube = ""` |
| `"youtube": 7` | `invalid_type` | `$.youtube` | `$.youtube: must be a string` |
| raw string with 2049 code points (including surrounding spaces) | `out_of_range` | `$.youtube` | `$.youtube: must be at most 2048 characters` |
| blank, non-http(s), non-YouTube host, bad/missing id | `invalid_value` | `$.youtube` | `$.youtube: must be a YouTube URL` |
| valid | — | — | stored as `validate(raw).url` (trimmed verbatim) |

The 2048 code-point cap is applied to the raw JSON string before trimming, matching JSON Schema `maxLength`; `YouTubeUrl::validate` enforces the same raw cap before trimming.

### 5.2 CLI
`bars plan-validate <path> --json` success output gains `"youtube": <string|null>` (null when absent). Success keys: `ok`, `title`, `bpm`, `sections`, `youtube`. Non-JSON success line and failure JSON keys (`ok`, `code`, `path`, `message`) unchanged.

### 5.3 Schema and prompt
- `share/structure-plan.schema.json`: add optional `youtube` property (`type: "string"`, `maxLength: 2048`, host/shape `pattern`, description naming `YouTubeUrl::validate` in the app/CLI as authoritative).
- `share/agent-structure-prompt.md`: add a `youtube` rule bullet — optional; emit only when the conversation contains a YouTube link; copy the link verbatim (keep parameters, no rewriting); accepted shapes listed; omit otherwise. Update the "não invente campos além de …" sentence to include `youtube`.

### 5.4 Strictly-needed ADR-001 edits (no rewrite)
Status line → reference ADR 002; §1 field table → `youtube` row after `bpm` + validation-order note; §1 error table → three `$.youtube` rows from §5.1; §3 locked names → `Plan::youtube`, `kMaxYoutubeChars`, note dependency on `YouTubeUrl`; §5 CLI → success JSON key `youtube` + example; §7 → note `Ctrl+L`/`Ctrl+Shift+Space` from ADR 002; §8 → note the ADR 002 test slots.

## 6. Backend wiring and error channel

Backend calls only `m_player->setTrackUrl(...)` (never `playUrl`/`togglePause`), so plan events never autoplay. Exact event table:

| Event | Player call | Playback |
| --- | --- | --- |
| `openPath(P)` success, sidecar valid | `setTrackUrl(plan.youtube)` | stopped |
| `openPath(P)` success, sidecar missing | `setTrackUrl("")` | stopped |
| `openPath(P)` success, sidecar invalid | none (URL field and playback unchanged; plan still clears per ADR-001) | unchanged |
| `openPath(P)` failed | none | unchanged |
| `loadPlan(path)` success | `setTrackUrl(plan.youtube)` | stopped |
| `loadPlan(path)` failure | none | unchanged |
| `clearPlan()` | `setTrackUrl("")` | stopped |
| `newDocument()` | `setTrackUrl("")` | stopped |
| save, save-as, edit, cursor move, BPM, stencil, song map, inspector | none | unchanged |

**Error channel:** playback, URL-entry and missing-tool failures surface only in `YtPlayer::playerError` (transport strip). File/plan/portal errors stay in `Backend::errorMessage` (banner). A plan with an invalid `youtube` fails through the existing `Invalid plan %1: %2` path, yielding e.g. `Invalid plan x.bars.json: $.youtube: must be a YouTube URL`.

## 7. QML boundary, placement, shortcuts, i18n


> **Update (Nada UI):** `src/NadaTransportPanel.qml` (root `objectName: "transportStrip"`) supersedes the `TransportStrip.qml` strip layout described below. It preserves the locked objectNames, properties, signals, player bindings and behaviour, but is summoned from the bottom line with `Ctrl+L` (and `Esc`/`Enter` close it) instead of always being visible; `src/TransportStrip.qml` is removed. The play/pause, seek, volume, loop, error, URL and shortcut contracts in this section are unchanged.

**Files:** new `src/TransportStrip.qml` (root `Rectangle`, `objectName: "transportStrip"`), added to `src/resources.qrc`; instantiated once in `Main.qml` inside the centre pane (`Item` holding `songMapStrip`), `anchors.top: songMapStrip.bottom`, `anchors.left/right: parent.left/right`, above the gutter+editor `RowLayout` (whose `anchors.top` becomes `transportStrip.bottom`). Always visible, centre column only — never overlaps stencil, inspector, error banner or status bar. Height implicit with an adaptive wrap (compact multi-row flow when the centre column is narrow) so at 760×500 with stencil (320 px) + inspector (278 px) open nothing clips and the editor keeps usable height. Required properties from `Main.qml`: `surfaceColor`, `elevatedColor`, `borderColor`, `mutedColor`, `rightToLeft`; root functions `focusUrl()`, `togglePlayback()`, signal `escapeRequested()`; `LayoutMirroring.enabled: rightToLeft`.

**Controls (locked objectNames):** `trackUrlField` (TextField, placeholder `Paste a YouTube link`; Enter → `ytPlayer.playUrl(text)` then `escapeRequested()` so focus returns to the editor; Esc → `escapeRequested()`; text synced imperatively in `onTrackUrlChanged`/`Component.onCompleted` from `ytPlayer.trackUrl`, never two-way bound); `playPauseButton` (text: playing → `Pause`, loading → `Cancel`, paused/idle/error → `Play`; `onClicked: togglePlayback()`); `seekSlider` (enabled only when `durationMs > 0` and state is `playing`/`paused`); `positionLabel` + `durationLabel`; `volumeSlider` (0–100, `onMoved` → `setVolumePercent(Math.round(value))`, `Accessible.name: qsTr("Volume")`); `loopButton` (text `Loop`, `checked: ytPlayer.loopEnabled`, `onClicked: ytPlayer.setLoopEnabled(checked)`); `transportError` (Label, visible when `playerError !== ""`, wraps, red) + `transportErrorDismiss` (`×`, `onClicked: ytPlayer.clearError()`).
`togglePlayback()`: state `playing`/`paused`/`loading` → `ytPlayer.togglePause()`; `idle`/`error` → `ytPlayer.playUrl(trackUrlField.text)`.

**Slider semantics:** `property real dragMs`; `value: seekSlider.pressed ? seekSlider.dragMs : Math.min(ytPlayer.positionMs, seekSlider.to)`; on press `dragMs = ytPlayer.positionMs`; `onMoved: dragMs = value`; on release `ytPlayer.seekToMs(Math.round(dragMs))`. No seek on `valueChanged`; `positionLabel` shows `dragMs` while pressed.

**Time formatting:** `function formatTime(ms)` in `TransportStrip.qml` root: `ms < 0` → `"--:--"`; else `m:ss` with unlimited minutes and two-digit seconds (`65:03`). Formatting stays in QML (presentation); C++ exposes milliseconds only.

**Shortcuts (exact, unused):** existing evidence list is `F1`, `Ctrl+?`, `Ctrl+O`, `Ctrl+P`, `Ctrl+M`, `Ctrl+S`, `Ctrl+Shift+S`, `Ctrl+N`, `Ctrl+Q`, `Ctrl+H`, `Ctrl+D`, `Ctrl+Shift+D`, `Ctrl+R`, `Ctrl+Space`, `Ctrl+T`, `Ctrl+Up`, `Ctrl+Down`, `Ctrl+=`, `Ctrl++`, `Ctrl+-`, `Ctrl+0`, `Alt+Z`. Add in `Main.qml`: `Shortcut { sequence: "Ctrl+L"; onActivated: transportStrip.focusUrl() }` and `Shortcut { sequence: "Ctrl+Shift+Space"; onActivated: transportStrip.togglePlayback() }`; connect `transportStrip.escapeRequested` → `win.returnFocusToEditor()`. Add both rows to the F1/Ctrl+? overlay Repeater and the README shortcut table.

**i18n:** new visible literals (keys verbatim in `src/i18n/{en,pt-BR,da,ar}.json`; existing catalog tests enforce):
- `YtPlayer`: `A YouTube link is required.`, `Playback unavailable: missing %1.`, `Could not start the audio player.`, `The track could not be played.`
- `StructurePlan`: `%1: must be a YouTube URL`
- `TransportStrip.qml` / `Main.qml`: `Paste a YouTube link`, `Play`, `Pause`, `Cancel`, `Loop`, `Volume`, `Focus the track URL field`, `Play or pause the track`
Tool names `mpv`, `yt-dlp` and symbols (`×`, `--:--`) are not translated. Plan error codes stay ASCII; plan messages carry the field path (`$.youtube`).

## 8. Test plan (each slot RED first; existing slots + catalog tests stay green)

**Fake player** (`tests/fake_mpv.cpp`, built as `fake_mpv`, not installed; `bars_tests` selects it via env `BARS_MPV_BIN=<build>/fake_mpv`, `BARS_YTDLP_BIN=<build>/fake_mpv`, `BARS_MPV_CONNECT_TIMEOUT_MS=200`; no mpv, no yt-dlp, no network):
- Ignores all argv except `--input-ipc-server=<path>`, listens on exactly that path with `QLocalServer` (exit 2 on failure). If `BARS_FAKE_MPV_ARGV_LOG` is set, writes argv one per line at startup; if `BARS_FAKE_MPV_LOG` is set, appends every received IPC line.
- Newline JSON: replies `{"error":"success","request_id":N}` (or without `request_id`) to every command; on `observe_property` first sends the current property-change (`time-pos` 0, `duration` null, `pause` false, `idle-active` true, `eof-reached` false, `volume` 100).
- `loadfile url replace`: sends `file-loaded`, then property-changes `idle-active` false, `duration` = `BARS_FAKE_MPV_DURATION_MS` (default 180000)/1000, `time-pos` 0; `pause` is a global property that persists across `loadfile` and emits no pause event; advances `time-pos` by 100 ms every 100 ms wall clock while unpaused.
- `set_property` `pause`/`volume`/`loop-file`: stores and echoes property-change (`time-pos` frozen while paused). `seek sec absolute+exact`: `time-pos = clamp(sec*1000, 0, duration)`, sends property-change. `stop`: sends `end-file` reason `stop`, `time-pos` 0, `eof-reached` false, `idle-active` true. `quit`: exits 0.
- Track end (time-pos ≥ duration): sends `end-file` reason `eof`; loop-file `inf` → `time-pos` 0 + `file-loaded`; loop-file `no` → sends duration-unavailable and time-pos-unavailable property-changes (no `data`) after `end-file` like real mpv, then `time-pos` 0, `eof-reached` true, `idle-active` true.
- Fault env: `BARS_FAKE_MPV_FAIL=1` → after `loadfile` sends `end-file` reason `error` (error `fake failure`) + `idle-active` true, stays alive; `BARS_FAKE_MPV_EXIT_AFTER_LOAD=1` → exits 1 100 ms after `file-loaded`; `BARS_FAKE_MPV_NO_SOCKET=1` → never listens, stays alive; `BARS_FAKE_MPV_STALE_EOF_ON_RELOAD=1` → sends a queued old-track `end-file` `eof` after the second `loadfile` reply; `BARS_FAKE_MPV_LOAD_REPLY_FAIL=1` → replies error to `loadfile`; `BARS_FAKE_MPV_SPLIT_FRAMING=1` → splits and combines JSON lines across socket writes.

**Slots:**
- URL: `youtubeUrlAcceptsCanonicalShapes`, `youtubeUrlPreservesQueryAndTrims`, `youtubeUrlRejectsNonYouTubeAndBadIds`, `youtubeUrlEnforcesLengthCap`.
- YtPlayer/fake: `ytPlayerSpawnsFakePlayerWithLockedArgv`, `ytPlayerStreamsStateAndPositionFromIpcEvents`, `ytPlayerPauseSeekVolumeLoopCommands`, `ytPlayerHandlesTrackEndWithLoopOffAndOn`, `ytPlayerCancelsLoadingOnToggleAndRestartsOnSameUrl`, `ytPlayerReportsLoadErrorAndRetries`, `ytPlayerReportsMidPlayProcessExit`, `ytPlayerReportsMissingToolsWithoutSpawning`, `ytPlayerReportsHandshakeTimeout`, `ytPlayerStopsProcessAndRemovesSocketOnDestroy`, `ytPlayerIgnoresInvalidSubmitAndSeek`, `ytPlayerPreservesDurationAfterEofUnavailableEvent`, `ytPlayerReplacingPausedTrackResumesPlaying`, `ytPlayerMissingToolsStopsExistingPlayer`, `ytPlayerIgnoresStaleEofWhileReplacingTrack`, `ytPlayerReportsLoadfileReplyError`, `ytPlayerHandlesPartialAndMultipleJsonLinesPerRead`, `fakeMpvMatchesRealMpvEofDurationAndPausePersistence`.
- Parser: `structurePlanParsesYoutubeField`, `structurePlanRejectsInvalidYoutubeField` (non-string, blank, non-YouTube, >2048; code/path/message; order bpm → youtube → sections).
- CLI: `cliPlanValidateReportsYoutubeField` (JSON success string/null; invalid `youtube` exit 1 with `invalid_value`, `$.youtube`, `$.youtube: must be a YouTube URL`; plain stderr).
- Backend: `backendPlanLoadFillsTrackUrlWithoutAutoplay`, `backendPlanEventsSetOrClearTrackUrlAndStopPlayback` (clearPlan, loadPlan, openPath other/invalid sidecar/newDocument), `backendSaveAndEditNeverTouchPlayer`.
- Window/QML (test loader adds the 4th context property `ytPlayer = backend.player()` and collects `QQmlEngine::warnings`): `transportWindowShowsStripAndControlsPlayback`, `transportWindowSeekDragReleaseAndLoop`, `transportWindowShowsPlayerErrors`, `transportWindowClearActionPlaceholderAndErrorClearing`, `transportWindowShortcutsFocusUrlAndTogglePlayback`, `transportWindowLoadsWithoutQmlWarnings`.
- i18n: covered by existing `englishCatalogListsEveryString` and `catalogsMatchTheEnglishOne` once the literals from §7 are in all four catalogs.

**CMakeLists:** only add the `fake_mpv` test executable (`add_executable(fake_mpv tests/fake_mpv.cpp)` + `target_link_libraries(fake_mpv PRIVATE Qt6::Core Qt6::Network)`, not installed). `bars_core` globs `src/*.cpp`, so `ytplayer.cpp`/`youtubeurl.cpp` need no build edit; `Qt6::Network` is already linked. `src/resources.qrc` adds `TransportStrip.qml`.

## 9. Alternatives rejected, invariants, revisit

- **QMediaPlayer / Qt Multimedia** — no YouTube extraction; would need yt-dlp anyway. **Linking libmpv** — new build dependency and CI Qt/libmpv coupling; IPC is version-agnostic and testable with a fake. **Extracting stream URLs with yt-dlp ourselves** — duplicates yt-dlp lifecycle/auth and breaks with signature changes; mpv's ytdl_hook owns it. **Polling `time-pos` on a timer** — observation is push-based and exact. **Validating URLs in QML** — would diverge from `plan-validate`. **Playback errors in `Backend::errorMessage`** — that banner belongs to document/plan I/O; transport errors must be inline and dismissible without touching dirty state. **Autoplay on plan load** — surprise audio; explicitly forbidden.
- **Invariants:** every playback action and error path leaves lyric text, dirty flag, file path, BPM, metronome and unsaved prompt untouched; plan load never autoplays; invalid URL/plan changes neither URL field nor playback; one mpv process per `YtPlayer`; all visible strings translated; CI runs without mpv, yt-dlp or network.
- **Revisit when:** video display or song-map-section looping is wanted; multiple simultaneous players/queues appear; mpv's IPC or `ytdl_hook` options change; plan files need more playback metadata than one URL.
