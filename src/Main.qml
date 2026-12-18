// qmllint disable import missing-property
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Bars 1.0

ApplicationWindow {
    id: win
    width: 1240
    height: 780
    minimumWidth: 760
    minimumHeight: 500
    visible: true
    title: (backend.dirty ? "● " : "")
           + (backend.fileName !== "" ? backend.fileName : qsTr("Untitled"))
           + " — Bars"
    color: tk.bg

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    NadaTokens { id: tk }

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property string monoFont: "JetBrainsMono Nerd Font"
    readonly property var player: ytPlayer
    readonly property bool narrow: width < 900
    readonly property bool shortWin: height < 560
    readonly property int marginX: narrow ? 36 : 64
    readonly property int gutterWidth: 30
    readonly property int gutterGap: narrow ? 14 : 22
    readonly property int topAir: shortWin ? 40 : 64
    readonly property int rightAir: narrow ? 40 : Math.max(84, width - 64 - 30 - 22 - 1240)
    readonly property int overlayInset: activeOverlay === "inspector" ? 320 : 0
    readonly property int lyricPx: backend.fontSize
    readonly property int lyricLineHeight: Math.round(lyricPx * 34 / 19)
    readonly property real columnWidth: Math.max(0, editorFlick.width - rightAir)

    property bool wordWrap: false
    property bool syncingEditor: false
    property bool syncingStencil: false
    property string pendingAction: ""
    property bool savedFlash: false
    property string activeOverlay: ""
    property bool helpOpen: false
    property bool dialogOpen: false

    function labelForDensity(level) {
        const lang = translator.language
        if (level === 1)
            return qsTr("Airy / Melodic")
        if (level === 2)
            return qsTr("Conversational")
        if (level === 3)
            return qsTr("Technical burst")
        if (level === 4)
            return qsTr("Dense / Over bar")
        return qsTr("Idle")
    }

    function labelForTexture(kind) {
        const lang = translator.language
        if (kind === 1)
            return qsTr("Percussive (plosives)")
        if (kind === 2)
            return qsTr("Smooth (melodic glide)")
        return qsTr("Balanced")
    }

    function labelForHighlightMode(mode) {
        const lang = translator.language
        if (mode === 0)
            return qsTr("Auto: Stencil + Rhymes")
        if (mode === 1)
            return qsTr("Rhymes only")
        return qsTr("Clean notepad")
    }

    function shortHighlightMode(mode) {
        const lang = translator.language
        if (mode === 0)
            return qsTr("Auto")
        if (mode === 1)
            return qsTr("Rhymes")
        return qsTr("Clean")
    }

    function labelForState(state) {
        const lang = translator.language
        if (state === "empty")
            return qsTr("Empty")
        if (state === "in_progress")
            return qsTr("In progress")
        if (state === "complete")
            return qsTr("Complete")
        if (state === "no_bars")
            return qsTr("No bars")
        return ""
    }

    function bpmText() {
        const lang = translator.language
        return qsTr("%1 BPM").arg(backend.bpm.toLocaleString(Qt.locale(), 'f', 0))
    }

    function lineColText() {
        const lang = translator.language
        return qsTr("Ln %1, Col %2").arg(backend.cursorLine + 1).arg(backend.cursorColumn + 1)
    }

    function activeSectionRow() {
        const rows = backend.songMap || []
        const index = backend.activeSectionIndex
        if (index < 0 || index >= rows.length)
            return null
        return rows[index] || null
    }

    function sectionLabel() {
        const row = activeSectionRow()
        return row ? String(row.label || "") : ""
    }

    function sectionCount() {
        const row = activeSectionRow()
        if (!row)
            return ""
        return String(Number(row.filledBars) || 0) + "/" + String(Number(row.targetBars) || 0)
    }

    function excessBars() {
        const row = activeSectionRow()
        return row ? (Number(row.excessBars) || 0) : 0
    }

    function formatTime(ms) {
        if (!(ms >= 0))
            return "--:--"
        const totalSeconds = Math.floor(ms / 1000)
        const minutes = Math.floor(totalSeconds / 60)
        const seconds = totalSeconds % 60
        return minutes + ":" + (seconds < 10 ? "0" : "") + seconds
    }

    function activateSection(index) {
        const position = backend.sectionStartPosition(index)
        if (position < 0)
            return
        editor.deselect()
        editor.cursorPosition = position
        editor.forceActiveFocus()
        editorFlick.ensureCursorVisible(editor.cursorRectangle)
        backend.updateCursorPosition(position)
    }

    function returnFocusToEditor() {
        if (editor)
            editor.forceActiveFocus()
    }

    function setOverlay(name) {
        if (win.activeOverlay === name)
            return
        if (win.activeOverlay === "inspector" && backend.inspectorOpen)
            backend.toggleInspector()
        if (win.activeOverlay === "stencil" && backend.splitStencil)
            backend.toggleSplitStencil()
        win.activeOverlay = name
        if (name === "inspector") {
            if (!backend.inspectorOpen)
                backend.toggleInspector()
        } else if (name === "stencil") {
            if (!backend.splitStencil)
                backend.toggleSplitStencil()
        }
        if (name !== "" && win.helpOpen)
            win.helpOpen = false
    }

    function closeOverlayToEditor() {
        win.setOverlay("")
        win.returnFocusToEditor()
    }

    function toggleMap() {
        if (win.activeOverlay === "map") {
            win.closeOverlayToEditor()
            return
        }
        win.setOverlay("map")
        Qt.callLater(function() {
            if (win.activeOverlay !== "map")
                return
            mapPanel.focusActive()
            if (!backend.hasPlan)
                mapPanel.cycleFocus(1)
        })
    }

    function toggleInspector() {
        if (win.activeOverlay === "inspector") {
            win.closeOverlayToEditor()
            return
        }
        win.setOverlay("inspector")
        Qt.callLater(function() {
            if (win.activeOverlay === "inspector")
                inspectorPane.forceActiveFocus()
        })
    }

    function toggleStencil() {
        if (win.activeOverlay === "stencil") {
            win.closeOverlayToEditor()
            return
        }
        win.setOverlay("stencil")
        win.returnFocusToEditor()
    }

    function toggleTransport() {
        if (win.activeOverlay === "transport") {
            win.closeOverlayToEditor()
            return
        }
        win.setOverlay("transport")
        transportPanel.focusUrl()
    }

    function toggleBpm() {
        if (win.activeOverlay === "bpm") {
            win.closeOverlayToEditor()
            return
        }
        win.setOverlay("bpm")
    }

    function toggleHelp() {
        if (win.dialogOpen)
            return
        if (win.helpOpen) {
            win.helpOpen = false
            win.returnFocusToEditor()
            return
        }
        win.setOverlay("")
        win.helpOpen = true
    }

    function handleEscape() {
        if (win.helpOpen) {
            win.helpOpen = false
            win.returnFocusToEditor()
            return true
        }
        if (win.activeOverlay !== "") {
            win.closeOverlayToEditor()
            return true
        }
        win.returnFocusToEditor()
        return true
    }

    function togglePlayback() {
        if (transportPanel)
            transportPanel.togglePlayback()
    }

    function closeHelp() {
        win.helpOpen = false
        win.returnFocusToEditor()
    }

    function cancelDiscard() {
        win.pendingAction = ""
        win.dialogOpen = false
        win.returnFocusToEditor()
    }

    function discardPending() {
        const act = win.pendingAction
        win.pendingAction = ""
        win.dialogOpen = false
        win.runPendingAction(act)
        win.returnFocusToEditor()
    }

    function acceptDiscard() {
        const act = win.pendingAction
        win.pendingAction = ""
        win.dialogOpen = false
        if (backend.save())
            win.runPendingAction(act)
        win.returnFocusToEditor()
    }

    function guardDirty(actionName) {
        if (!backend.dirty) {
            win.runPendingAction(actionName)
            return
        }
        win.pendingAction = actionName
        win.setOverlay("")
        win.helpOpen = false
        win.dialogOpen = true
    }

    function runPendingAction(actionName) {
        if (actionName === "open") {
            backend.requestOpen()
        } else if (actionName === "new") {
            backend.newDocument()
        } else if (actionName === "trace") {
            win.setOverlay("")
            backend.pinCurrentAsStencil(true)
            if (backend.splitStencil)
                win.activeOverlay = "stencil"
            win.returnFocusToEditor()
        } else if (actionName === "quit") {
            Qt.quit()
        }
    }

    function insertWord(word) {
        if (!word || word.length === 0)
            return
        const pos = editor.cursorPosition
        const before = pos > 0 ? editor.getText(pos - 1, pos) : ""
        const needSpace = before.length > 0 && before !== " " && before !== "\n" && before !== "\t"
        editor.insert(pos, (needSpace ? " " : "") + word)
        editor.forceActiveFocus()
    }

    function syncEditorFromBackend() {
        win.syncingEditor = true
        editor.text = backend.loadedText
        editor.cursorPosition = 0
        editorFlick.contentX = 0
        editorFlick.contentY = 0
        win.syncingEditor = false
        backend.updateCursorPosition(0)
        gutter.update()
    }

    function syncStencilFromBackend() {
        win.syncingStencil = true
        stencilPane.stencilText = backend.stencilText
        win.syncingStencil = false
    }

    function syncSavedPrompt() {
        const lang = translator.language
        return qsTr("Save your changes before continuing?")
    }

    function lyricLinesLabel() {
        const lang = translator.language
        return qsTr("%Ln lyric lines", "", backend.totalLyricLines)
    }

    onClosing: function(close) {
        if (backend.dirty) {
            close.accepted = false
            guardDirty("quit")
        }
    }

    Component.onCompleted: {
        backend.attachDocument(editor.textDocument)
        backend.attachStencilDocument(stencilPane.stencilTextDocument)
        syncEditorFromBackend()
        syncStencilFromBackend()
        editor.forceActiveFocus()
    }

    Connections {
        target: backend
        function onDocumentReloaded() { win.syncEditorFromBackend() }
        function onStencilChanged() {
            if (stencilPane.stencilText !== backend.stencilText)
                win.syncStencilFromBackend()
        }
        function onSavedNotice() {
            win.savedFlash = true
            savedTimer.restart()
        }
    }

    Timer {
        id: savedTimer
        interval: 1950
        onTriggered: win.savedFlash = false
    }

    // Keyboard-first shortcuts designed for an editor (no bare letter keys stolen).
    Shortcut { sequence: "F1"; onActivated: win.toggleHelp() }
    Shortcut { sequence: "Ctrl+?"; onActivated: win.toggleHelp() }
    Shortcut { sequence: "Ctrl+O"; onActivated: win.guardDirty("open") }
    Shortcut { sequence: "Ctrl+P"; onActivated: backend.requestLoadPlan() }
    Shortcut { sequence: "Ctrl+M"; onActivated: win.toggleMap() }
    Shortcut { sequence: "Ctrl+S"; onActivated: backend.save() }
    Shortcut { sequence: "Ctrl+Shift+S"; onActivated: backend.requestSaveAs() }
    Shortcut { sequence: "Ctrl+N"; onActivated: win.guardDirty("new") }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.guardDirty("quit") }
    Shortcut { sequence: "Ctrl+H"; onActivated: backend.cycleHighlightMode() }
    Shortcut { sequence: "Ctrl+D"; onActivated: win.toggleStencil() }
    Shortcut { sequence: "Ctrl+Shift+D"; onActivated: win.guardDirty("trace") }
    Shortcut { sequence: "Ctrl+R"; onActivated: win.toggleInspector() }
    Shortcut { sequence: "Ctrl+Space"; onActivated: backend.toggleMetronome() }
    Shortcut { sequence: "Ctrl+B"; onActivated: win.toggleBpm() }
    Shortcut { sequence: "Ctrl+L"; onActivated: win.toggleTransport() }
    Shortcut { sequence: "Ctrl+Shift+Space"; onActivated: win.togglePlayback() }
    Shortcut { sequence: "Ctrl+T"; onActivated: backend.tapTempo() }
    Shortcut { sequence: "Ctrl+Up"; onActivated: backend.adjustBpm(1) }
    Shortcut { sequence: "Ctrl+Down"; onActivated: backend.adjustBpm(-1) }
    Shortcut { sequence: "Ctrl+="; onActivated: backend.zoomIn() }
    Shortcut { sequence: "Ctrl++"; onActivated: backend.zoomIn() }
    Shortcut { sequence: "Ctrl+-"; onActivated: backend.zoomOut() }
    Shortcut { sequence: "Ctrl+0"; onActivated: backend.resetZoom() }
    Shortcut { sequence: "Alt+Z"; onActivated: win.wordWrap = !win.wordWrap }

    Item {
        id: rootItem
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        // ----------------------------------------------------------------
        // RESTING EDITOR — full-bleed, with syllable gutter
        // ----------------------------------------------------------------
        Item {
            id: editorHost
            anchors.fill: parent
            anchors.bottomMargin: 30

            RowLayout {
                id: editorRow
                anchors.fill: parent
                anchors.leftMargin: win.marginX
                spacing: win.gutterGap

                GutterItem {
                    id: gutter
                    objectName: "gutter"
                    Layout.preferredWidth: win.gutterWidth
                    Layout.fillHeight: true
                    document: editor.textDocument
                    lineMetrics: backend.lineMetrics
                    themeObject: theme
                    contentY: editorFlick.contentY
                    topPadding: win.topAir
                    cursorLine: backend.cursorLine
                    fontSize: backend.fontSize
                    fontFamily: win.monoFont
                    rightToLeft: win.rightToLeft
                    lineHeight: win.lyricLineHeight
                }

                Flickable {
                    id: editorFlick
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    contentWidth: win.wordWrap
                                  ? editorFlick.width + win.overlayInset
                                  : Math.max(editorFlick.width,
                                             editor.paintedWidth + win.rightAir + win.overlayInset)
                    contentHeight: Math.max(editorFlick.height, editor.paintedHeight + win.topAir + 48)
                    boundsBehavior: Flickable.StopAtBounds

                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    ScrollBar.horizontal: ScrollBar {
                        policy: win.wordWrap ? ScrollBar.AlwaysOff : ScrollBar.AsNeeded
                    }

                    function ensureCursorVisible(rect) {
                        if (contentX >= rect.x)
                            contentX = Math.max(0, rect.x - 16)
                        else if (contentX + width <= rect.x + rect.width + win.rightAir + win.overlayInset)
                            contentX = rect.x + rect.width - width + win.rightAir + win.overlayInset
                        if (contentY >= rect.y)
                            contentY = Math.max(0, rect.y - 24)
                        else if (contentY + height <= rect.y + rect.height + 32)
                            contentY = rect.y + rect.height - height + 32
                    }

                    TextEdit {
                        id: editor
                        objectName: "editor"
                        x: win.rightToLeft ? Math.max(0, editorFlick.width - width) : 0
                        y: win.topAir
                        width: win.wordWrap
                               ? Math.max(200, editorFlick.width - win.rightAir)
                               : Math.max(editorFlick.width - win.rightAir, paintedWidth)
                        height: Math.max(editorFlick.height - win.topAir, paintedHeight + 40)
                        selectByMouse: true
                        persistentSelection: true
                        wrapMode: win.wordWrap ? TextEdit.Wrap : TextEdit.NoWrap
                        font.pixelSize: backend.fontSize
                        color: tk.ink100
                        selectionColor: tk.sel
                        selectedTextColor: tk.fg
                        tabStopDistance: 32
                        horizontalAlignment: win.rightToLeft
                                             ? (TextEdit.AlignRight | Qt.AlignAbsolute)
                                             : TextEdit.AlignLeft
                        Accessible.description: win.lyricLinesLabel()

                        onTextChanged: {
                            if (!win.syncingEditor)
                                backend.onDocumentEdited()
                        }
                        onCursorPositionChanged: backend.updateCursorPosition(cursorPosition)
                        onCursorRectangleChanged: editorFlick.ensureCursorVisible(cursorRectangle)
                        onActiveFocusChanged: {
                            if (activeFocus && (win.activeOverlay === "map" || win.activeOverlay === "bpm"))
                                win.setOverlay("")
                        }
                        Keys.onEscapePressed: function(event) {
                            if (win.handleEscape())
                                event.accepted = true
                        }
                    }

                    Label {
                        x: 0
                        y: win.topAir
                        width: editor.width
                        visible: editor.length === 0
                        color: tk.ink30
                        font.pixelSize: backend.fontSize
                        horizontalAlignment: win.rightToLeft
                                             ? (Text.AlignRight | Qt.AlignAbsolute)
                                             : Text.AlignLeft
                        wrapMode: Text.Wrap
                        text: qsTr("Write your bars here — vowel rhymes & syllables highlight live (Ctrl+O to open)")
                    }
                }
            }
        }

        // ----------------------------------------------------------------
        // SUMMONED SURFACES — one at a time, never reflow the editor
        // ----------------------------------------------------------------
        Item {
            id: overlayHost
            anchors.fill: parent
            z: 10

            NadaMapPanel {
                id: mapPanel
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                visible: win.activeOverlay === "map"
                model: backend.songMap
                activeIndex: backend.activeSectionIndex
                planTitle: backend.planTitle
                hasPlan: backend.hasPlan
                rightToLeft: win.rightToLeft

                onSectionActivated: function(planIndex) {
                    win.setOverlay("")
                    win.activateSection(planIndex)
                }
                onLoadRequested: backend.requestLoadPlan()
                onClearRequested: backend.clearPlan()
                onEscapeRequested: win.closeOverlayToEditor()
            }

            NadaInspector {
                id: inspectorPane
                anchors.top: parent.top
                anchors.right: parent.right
                visible: win.activeOverlay === "inspector"
                syllables: (backend.activeLineStats.syllables || 0)
                density: (backend.activeLineStats.density || 0)
                densityLabel: win.labelForDensity(backend.activeLineStats.density || 0)
                textureLabel: win.labelForTexture(backend.activeLineStats.texture || 0)
                plosives: (backend.activeLineStats.plosives || 0)
                liquids: (backend.activeLineStats.liquids || 0)
                focusWord: (backend.activeLineStats.focusWord || "")
                focusSyllables: (backend.activeLineStats.focusSyllables || 0)
                families: backend.rhymeFamilies
                bank: backend.wordSuggestions
                activeFamily: backend.activeRhymeFamily

                onWordChosen: function(word) { win.insertWord(word) }
                onEscapeRequested: win.closeOverlayToEditor()
            }

            NadaTransportPanel {
                id: transportPanel
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 30
                visible: win.activeOverlay === "transport"
                ytPlayer: win.player
                rightToLeft: win.rightToLeft
                compact: win.width < 980

                onEscapeRequested: win.closeOverlayToEditor()
            }

            NadaStencilPane {
                id: stencilPane
                anchors.top: parent.top
                anchors.left: parent.left
                visible: win.activeOverlay === "stencil"
                stencilTitle: backend.stencilTitle
                hasStencil: backend.hasStencil
                rightToLeft: win.rightToLeft
                Accessible.name: qsTr("Stencil")

                onEscapeRequested: win.closeOverlayToEditor()
            }
        }

        NadaStatusLine {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            fileName: backend.fileName
            dirty: backend.dirty
            hasPlan: backend.hasPlan
            sectionLabel: win.sectionLabel()
            sectionCount: win.sectionCount()
            excessBars: win.excessBars()
            lineCol: win.lineColText()
            planModel: backend.songMap
            planTitle: backend.planTitle
            bpmText: win.bpmText()
            modeText: win.shortHighlightMode(backend.highlightMode)
            showMode: backend.highlightMode !== 0
            playbackState: win.player ? win.player.playbackState : "idle"
            hasTrack: win.player ? win.player.trackUrl !== "" : false
            positionText: win.formatTime(win.player ? win.player.positionMs : 0)
            durationText: win.formatTime(win.player ? win.player.durationMs : -1)
            seekRatio: {
                const p = win.player
                if (!p || !(p.durationMs > 0))
                    return 0
                return Math.max(0, Math.min(1, p.positionMs / p.durationMs))
            }
            seekEnabled: {
                const p = win.player
                return !!p && p.durationMs > 0
                        && (p.playbackState === "playing" || p.playbackState === "paused")
            }
            pulseRunning: backend.metronomeRunning
            currentBeat: backend.currentBeat
            planErrorText: backend.errorMessage
            playerErrorText: win.player ? win.player.playerError : ""
            savedFlash: win.savedFlash

            onSeekPressed: function(ratio) { }
            onSeekMoved: function(ratio) { }
            onSeekReleased: function(ratio) {
                const p = win.player
                if (!p || !(p.durationMs > 0))
                    return
                if (p.playbackState !== "playing" && p.playbackState !== "paused")
                    return
                p.seekToMs(Math.round(Math.max(0, Math.min(1, ratio)) * p.durationMs))
            }
            onPlayClicked: win.togglePlayback()
            onTimeClicked: win.toggleTransport()
            onBpmClicked: win.toggleBpm()
            onModeClicked: backend.cycleHighlightMode()
            onPlanClicked: win.toggleMap()
            onClearPlanError: backend.clearError()
            onClearPlayerError: if (win.player) win.player.clearError()
        }

        NadaBpmPopover {
            id: bpmPopover
            visible: win.activeOverlay === "bpm"
            bpm: backend.bpm
            pulseRunning: backend.metronomeRunning
            currentBeat: backend.currentBeat
            highlightMode: backend.highlightMode
            modeFullLabel: win.labelForHighlightMode(backend.highlightMode)
            rightToLeft: win.rightToLeft

            onAdjust: function(delta) { backend.adjustBpm(delta) }
            onPulseToggled: backend.toggleMetronome()
            onTapRequested: backend.tapTempo()
            onModeCycled: backend.cycleHighlightMode()
            onEscapeRequested: win.closeOverlayToEditor()
        }

        NadaHelpOverlay {
            id: helpOverlay
            anchors.centerIn: parent
            visible: win.helpOpen
            Accessible.name: qsTr("Keyboard shortcuts")
            onEscapeRequested: win.closeHelp()
        }

        NadaConfirmDialog {
            id: discardDialog
            anchors.centerIn: parent
            visible: win.dialogOpen
            message: win.syncSavedPrompt()

            onAccepted: win.acceptDiscard()
            onDiscarded: win.discardPending()
            onCancelled: win.cancelDiscard()
        }
    }
}
