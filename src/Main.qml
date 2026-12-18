// qmllint disable import missing-property
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Bars 1.0

ApplicationWindow {
    id: win
    objectName: "win"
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
    // Start guarded until Component.onCompleted finishes the initial document sync.
    property bool syncingEditor: true
    property bool syncingStencil: false
    property string pendingAction: ""
    property bool savedFlash: false
    property string activeOverlay: ""
    property string fadingOverlay: ""
    property bool helpOpen: false
    property bool fadingHelp: false
    property bool dialogOpen: false
    property bool fadingDialog: false
    readonly property bool modalOpen: win.dialogOpen || win.helpOpen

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
        if (!editor)
            return
        const overlayAtCall = win.activeOverlay
        editor.forceActiveFocus()
        // Disabling a fading panel can clear focus later in the same event;
        // restore it once that polish has settled if the surface did not change.
        Qt.callLater(function() {
            if (editor && !win.modalOpen && win.activeOverlay === overlayAtCall)
                editor.forceActiveFocus()
        })
    }

    function setOverlay(name) {
        if (win.modalOpen)
            return
        if (win.activeOverlay === name)
            return
        const previous = win.activeOverlay
        if (win.activeOverlay === "inspector" && backend.inspectorOpen)
            backend.toggleInspector()
        if (win.activeOverlay === "stencil" && backend.splitStencil)
            backend.toggleSplitStencil()
        win.activeOverlay = name
        if (previous !== "" && previous !== name) {
            win.fadingOverlay = previous
            overlayFadeTimer.restart()
        } else if (previous === "" && name !== "") {
            win.fadingOverlay = ""
            overlayFadeTimer.stop()
        }
        if (name === "inspector") {
            if (!backend.inspectorOpen)
                backend.toggleInspector()
        } else if (name === "stencil") {
            if (!backend.splitStencil)
                backend.toggleSplitStencil()
        }
        if (name !== "" && win.helpOpen) {
            win.fadingHelp = true
            helpFadeTimer.restart()
            win.helpOpen = false
        }
    }

    function closeOverlayToEditor() {
        win.setOverlay("")
        win.returnFocusToEditor()
    }

    function toggleMap() {
        if (win.modalOpen)
            return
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
        if (win.modalOpen)
            return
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
        if (win.modalOpen)
            return
        if (win.activeOverlay === "stencil") {
            win.closeOverlayToEditor()
            return
        }
        win.setOverlay("stencil")
        win.returnFocusToEditor()
    }

    function toggleTransport() {
        if (win.modalOpen)
            return
        if (win.activeOverlay === "transport") {
            win.closeOverlayToEditor()
            return
        }
        win.setOverlay("transport")
        transportPanel.focusUrl()
    }

    function toggleBpm() {
        if (win.modalOpen)
            return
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
            win.closeHelp()
            return
        }
        win.setOverlay("")
        win.fadingHelp = false
        helpFadeTimer.stop()
        win.helpOpen = true
        Qt.callLater(function() {
            if (win.helpOpen)
                helpOverlay.forceActiveFocus()
        })
    }

    function handleEscape() {
        if (win.dialogOpen) {
            win.cancelDiscard()
            return true
        }
        if (win.helpOpen) {
            win.closeHelp()
            return true
        }
        if (win.activeOverlay !== "") {
            if (win.activeOverlay === "bpm") {
                win.closeOverlayToEditor()
                return true
            }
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
        if (win.helpOpen) {
            win.fadingHelp = true
            helpFadeTimer.restart()
        }
        win.helpOpen = false
        win.returnFocusToEditor()
    }

    function cancelDiscard() {
        win.pendingAction = ""
        if (win.dialogOpen) {
            win.fadingDialog = true
            dialogFadeTimer.restart()
        }
        win.dialogOpen = false
        win.returnFocusToEditor()
    }

    function discardPending() {
        const act = win.pendingAction
        win.pendingAction = ""
        if (win.dialogOpen) {
            win.fadingDialog = true
            dialogFadeTimer.restart()
        }
        win.dialogOpen = false
        backend.discardChanges()
        if (act === "quit")
            win.close()
        win.runPendingAction(act)
        win.returnFocusToEditor()
    }

    function acceptDiscard() {
        const act = win.pendingAction
        win.pendingAction = ""
        if (win.dialogOpen) {
            win.fadingDialog = true
            dialogFadeTimer.restart()
        }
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
        if (win.helpOpen) {
            win.fadingHelp = true
            helpFadeTimer.restart()
        }
        win.helpOpen = false
        win.fadingDialog = false
        dialogFadeTimer.stop()
        win.dialogOpen = true
        Qt.callLater(function() {
            if (win.dialogOpen)
                discardDialog.ensureHitFocus()
        })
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
        // The document text was replaced under the syncing guard; schedule
        // the live analysis pass for the freshly loaded text.
        backend.onDocumentEdited()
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
        interval: tk.savedHoldMs
        onTriggered: win.savedFlash = false
    }

    Timer {
        id: overlayFadeTimer
        interval: tk.panelOutMs
        onTriggered: win.fadingOverlay = ""
    }

    Timer {
        id: helpFadeTimer
        interval: tk.panelOutMs
        onTriggered: win.fadingHelp = false
    }

    Timer {
        id: dialogFadeTimer
        interval: tk.panelOutMs
        onTriggered: win.fadingDialog = false
    }

    // Keyboard-first shortcuts designed for an editor (no bare letter keys stolen).
    Shortcut { sequence: "F1"; enabled: !win.modalOpen; onActivated: win.toggleHelp() }
    Shortcut { sequence: "Ctrl+?"; enabled: !win.modalOpen; onActivated: win.toggleHelp() }
    Shortcut { sequence: "Ctrl+O"; enabled: !win.modalOpen; onActivated: win.guardDirty("open") }
    Shortcut { sequence: "Ctrl+P"; enabled: !win.modalOpen; onActivated: backend.requestLoadPlan() }
    Shortcut { sequence: "Ctrl+M"; enabled: !win.modalOpen; onActivated: win.toggleMap() }
    Shortcut { sequence: "Ctrl+S"; enabled: !win.modalOpen; onActivated: backend.save() }
    Shortcut { sequence: "Ctrl+Shift+S"; enabled: !win.modalOpen; onActivated: backend.requestSaveAs() }
    Shortcut { sequence: "Ctrl+N"; enabled: !win.modalOpen; onActivated: win.guardDirty("new") }
    Shortcut { sequence: "Ctrl+Q"; enabled: !win.modalOpen; onActivated: win.guardDirty("quit") }
    Shortcut { sequence: "Ctrl+H"; enabled: !win.modalOpen; onActivated: backend.cycleHighlightMode() }
    Shortcut { sequence: "Ctrl+D"; enabled: !win.modalOpen; onActivated: win.toggleStencil() }
    Shortcut { sequence: "Ctrl+Shift+D"; enabled: !win.modalOpen; onActivated: win.guardDirty("trace") }
    Shortcut { sequence: "Ctrl+R"; enabled: !win.modalOpen; onActivated: win.toggleInspector() }
    Shortcut { sequence: "Ctrl+Space"; enabled: !win.modalOpen; onActivated: backend.toggleMetronome() }
    Shortcut { sequence: "Ctrl+B"; enabled: !win.modalOpen; onActivated: win.toggleBpm() }
    Shortcut { sequence: "Ctrl+L"; enabled: !win.modalOpen; onActivated: win.toggleTransport() }
    Shortcut { sequence: "Ctrl+Shift+Space"; enabled: !win.modalOpen; onActivated: win.togglePlayback() }
    Shortcut { sequence: "Ctrl+T"; enabled: !win.modalOpen; onActivated: backend.tapTempo() }
    Shortcut { sequence: "Ctrl+Up"; enabled: !win.modalOpen; onActivated: backend.adjustBpm(1) }
    Shortcut { sequence: "Ctrl+Down"; enabled: !win.modalOpen; onActivated: backend.adjustBpm(-1) }
    Shortcut { sequence: "Ctrl+="; enabled: !win.modalOpen; onActivated: backend.zoomIn() }
    Shortcut { sequence: "Ctrl++"; enabled: !win.modalOpen; onActivated: backend.zoomIn() }
    Shortcut { sequence: "Ctrl+-"; enabled: !win.modalOpen; onActivated: backend.zoomOut() }
    Shortcut { sequence: "Ctrl+0"; enabled: !win.modalOpen; onActivated: backend.resetZoom() }
    Shortcut { sequence: "Alt+Z"; enabled: !win.modalOpen; onActivated: win.wordWrap = !win.wordWrap }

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

                    LyricTextEdit {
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
                        lineHeight: win.lyricLineHeight
                        lineHeightMode: LyricTextEdit.FixedHeight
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
                            if (activeFocus && !win.modalOpen
                                    && (win.activeOverlay === "map" || win.activeOverlay === "bpm"))
                                win.closeOverlayToEditor()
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
                visible: win.activeOverlay === "map" || win.fadingOverlay === "map"
                enabled: win.activeOverlay === "map" || win.fadingOverlay !== "map"
                opacity: win.activeOverlay === "map" ? 1 : 0
                Behavior on opacity {
                    NumberAnimation {
                        duration: win.activeOverlay === "map" ? tk.panelInMs : tk.panelOutMs
                        easing.type: Easing.OutCubic
                    }
                }
                transform: Translate {
                    y: win.activeOverlay === "map" ? 0 : -tk.panelShift
                    Behavior on y {
                        NumberAnimation {
                            duration: win.activeOverlay === "map" ? tk.panelInMs : tk.panelOutMs
                            easing.type: Easing.OutCubic
                        }
                    }
                }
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
                onClearRequested: {
                    backend.clearPlan()
                    Qt.callLater(function() {
                        if (win.activeOverlay === "map")
                            mapPanel.focusLoadButton()
                    })
                }
                onEscapeRequested: win.handleEscape()
            }

            NadaInspector {
                id: inspectorPane
                anchors.top: parent.top
                anchors.right: parent.right
                visible: win.activeOverlay === "inspector" || win.fadingOverlay === "inspector"
                enabled: win.activeOverlay === "inspector" || win.fadingOverlay !== "inspector"
                opacity: win.activeOverlay === "inspector" ? 1 : 0
                Behavior on opacity {
                    NumberAnimation {
                        duration: win.activeOverlay === "inspector" ? tk.panelInMs : tk.panelOutMs
                        easing.type: Easing.OutCubic
                    }
                }
                transform: Translate {
                    y: win.activeOverlay === "inspector" ? 0 : -tk.panelShift
                    Behavior on y {
                        NumberAnimation {
                            duration: win.activeOverlay === "inspector" ? tk.panelInMs : tk.panelOutMs
                            easing.type: Easing.OutCubic
                        }
                    }
                }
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
                onEscapeRequested: win.handleEscape()
            }

            NadaTransportPanel {
                id: transportPanel
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 30
                visible: win.activeOverlay === "transport" || win.fadingOverlay === "transport"
                enabled: win.activeOverlay === "transport" || win.fadingOverlay !== "transport"
                opacity: win.activeOverlay === "transport" ? 1 : 0
                Behavior on opacity {
                    NumberAnimation {
                        duration: win.activeOverlay === "transport" ? tk.panelInMs : tk.panelOutMs
                        easing.type: Easing.OutCubic
                    }
                }
                transform: Translate {
                    y: win.activeOverlay === "transport" ? 0 : tk.panelShift
                    Behavior on y {
                        NumberAnimation {
                            duration: win.activeOverlay === "transport" ? tk.panelInMs : tk.panelOutMs
                            easing.type: Easing.OutCubic
                        }
                    }
                }
                ytPlayer: win.player
                rightToLeft: win.rightToLeft
                compact: win.width < 980

                onEscapeRequested: win.handleEscape()
            }

            NadaStencilPane {
                id: stencilPane
                anchors.top: parent.top
                anchors.left: parent.left
                visible: win.activeOverlay === "stencil" || win.fadingOverlay === "stencil"
                enabled: win.activeOverlay === "stencil" || win.fadingOverlay !== "stencil"
                opacity: win.activeOverlay === "stencil" ? 1 : 0
                Behavior on opacity {
                    NumberAnimation {
                        duration: win.activeOverlay === "stencil" ? tk.panelInMs : tk.panelOutMs
                        easing.type: Easing.OutCubic
                    }
                }
                transform: Translate {
                    y: win.activeOverlay === "stencil" ? 0 : -tk.panelShift
                    Behavior on y {
                        NumberAnimation {
                            duration: win.activeOverlay === "stencil" ? tk.panelInMs : tk.panelOutMs
                            easing.type: Easing.OutCubic
                        }
                    }
                }
                stencilTitle: backend.stencilTitle
                hasStencil: backend.hasStencil
                rightToLeft: win.rightToLeft
                Accessible.name: qsTr("Stencil")

                onEscapeRequested: win.handleEscape()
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
            visible: win.activeOverlay === "bpm" || win.fadingOverlay === "bpm"
            enabled: win.activeOverlay === "bpm" || win.fadingOverlay !== "bpm"
            opacity: win.activeOverlay === "bpm" ? 1 : 0
            Behavior on opacity {
                NumberAnimation {
                    duration: win.activeOverlay === "bpm" ? tk.panelInMs : tk.panelOutMs
                    easing.type: Easing.OutCubic
                }
            }
            transform: Translate {
                y: win.activeOverlay === "bpm" ? 0 : tk.panelShift
                Behavior on y {
                    NumberAnimation {
                        duration: win.activeOverlay === "bpm" ? tk.panelInMs : tk.panelOutMs
                        easing.type: Easing.OutCubic
                    }
                }
            }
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
            onEscapeRequested: win.handleEscape()
        }

        // Modal scrim: blocks pointer input behind help/dialog and keeps focus
        // on the modal panel without ever focusing the editor behind it.
        Rectangle {
            id: modalScrim
            objectName: "modalScrim"
            anchors.fill: parent
            z: 50
            color: "transparent"
            visible: win.helpOpen || win.dialogOpen

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                hoverEnabled: true
                onPressed: function(mouse) {
                    if (win.helpOpen)
                        helpOverlay.forceActiveFocus()
                    else if (win.dialogOpen)
                        discardDialog.ensureHitFocus()
                    mouse.accepted = true
                }
                onClicked: function(mouse) { mouse.accepted = true }
                onWheel: function(wheel) { wheel.accepted = true }
            }
        }

        NadaHelpOverlay {
            id: helpOverlay
            anchors.centerIn: parent
            visible: win.helpOpen || win.fadingHelp
            enabled: win.helpOpen || !win.fadingHelp
            opacity: win.helpOpen ? 1 : 0
            Behavior on opacity {
                NumberAnimation {
                    duration: win.helpOpen ? tk.panelInMs : tk.panelOutMs
                    easing.type: Easing.OutCubic
                }
            }
            transform: Translate {
                y: win.helpOpen ? 0 : tk.panelShift
                Behavior on y {
                    NumberAnimation {
                        duration: win.helpOpen ? tk.panelInMs : tk.panelOutMs
                        easing.type: Easing.OutCubic
                    }
                }
            }
            Accessible.name: qsTr("Keyboard shortcuts")
            onEscapeRequested: win.handleEscape()
        }

        NadaConfirmDialog {
            id: discardDialog
            anchors.centerIn: parent
            visible: win.dialogOpen || win.fadingDialog
            enabled: win.dialogOpen || !win.fadingDialog
            opacity: win.dialogOpen ? 1 : 0
            Behavior on opacity {
                NumberAnimation {
                    duration: win.dialogOpen ? tk.panelInMs : tk.panelOutMs
                    easing.type: Easing.OutCubic
                }
            }
            transform: Translate {
                y: win.dialogOpen ? 0 : tk.panelShift
                Behavior on y {
                    NumberAnimation {
                        duration: win.dialogOpen ? tk.panelInMs : tk.panelOutMs
                        easing.type: Easing.OutCubic
                    }
                }
            }
            message: win.syncSavedPrompt()

            onAccepted: win.acceptDiscard()
            onDiscarded: win.discardPending()
            onCancelled: win.cancelDiscard()
        }
    }
}
