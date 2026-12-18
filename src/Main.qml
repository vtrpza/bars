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
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property string monoFont: "JetBrainsMono Nerd Font"
    readonly property color surfaceColor: theme.colors.dark_background || theme.background
    readonly property color elevatedColor: theme.colors.lighter_background || theme.background
    readonly property color borderColor: theme.colors.selection || Qt.alpha(theme.foreground, 0.22)
    readonly property color mutedColor: theme.colors.dark_foreground || theme.colors.muted
                                          || Qt.alpha(theme.foreground, 0.62)
    readonly property int gutterWidth: 68

    property bool wordWrap: false
    property bool syncingEditor: false
    property bool syncingStencil: false
    property string pendingAction: ""
    property bool savedFlash: false

    readonly property var songMapModel: {
        const rows = backend.songMap
        return win.rightToLeft ? rows.slice().reverse() : rows
    }

    function colorForDensity(level) {
        if (level === 1)
            return theme.colors.cyan || theme.accent
        if (level === 2)
            return theme.colors.green || theme.accent
        if (level === 3)
            return theme.colors.yellow || theme.accent
        if (level === 4)
            return theme.colors.red || theme.accent
        return win.mutedColor
    }

    function labelForDensity(level) {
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
        if (kind === 1)
            return qsTr("Percussive (plosives)")
        if (kind === 2)
            return qsTr("Smooth (melodic glide)")
        return qsTr("Balanced")
    }

    function labelForHighlightMode(mode) {
        if (mode === 0)
            return qsTr("Auto: Stencil + Rhymes")
        if (mode === 1)
            return qsTr("Rhymes only")
        return qsTr("Clean notepad")
    }

    function shortHighlightMode(mode) {
        if (mode === 0)
            return qsTr("Auto")
        if (mode === 1)
            return qsTr("Rhymes")
        return qsTr("Clean")
    }

    function colorForKind(kind) {
        if (kind === "intro")
            return theme.colors.cyan || theme.accent
        if (kind === "verse")
            return theme.colors.blue || theme.colors.magenta || theme.accent
        if (kind === "chorus")
            return theme.colors.green || theme.accent
        if (kind === "bridge")
            return theme.colors.yellow || theme.accent
        if (kind === "interlude")
            return theme.colors.magenta || theme.accent
        if (kind === "outro")
            return theme.colors.red || theme.accent
        return win.mutedColor
    }

    function glyphForKind(kind) {
        if (kind === "intro")
            return "▷"
        if (kind === "verse")
            return "≡"
        if (kind === "chorus")
            return "★"
        if (kind === "bridge")
            return "↔"
        if (kind === "interlude")
            return "◇"
        if (kind === "outro")
            return "■"
        return "•"
    }

    function labelForState(state) {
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

    function colorForState(state) {
        if (state === "complete")
            return theme.colors.green || theme.accent
        if (state === "in_progress")
            return theme.accent
        return win.mutedColor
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

    function focusSongMapEntry(target, remainingAttempts) {
        if (songMapList.currentIndex !== target || target < 0 || target >= songMapList.count)
            return
        const entry = songMapList.itemAtIndex(target)
        if (entry) {
            entry.forceActiveFocus()
            return
        }
        if (remainingAttempts > 0) {
            Qt.callLater(function() {
                win.focusSongMapEntry(target, remainingAttempts - 1)
            })
        }
    }

    function focusAdjacentSection(index, step) {
        const target = index + step
        if (target < 0 || target >= songMapList.count)
            return
        songMapList.currentIndex = target
        songMapList.positionViewAtIndex(target, ListView.Contain)
        Qt.callLater(function() {
            win.focusSongMapEntry(target, 4)
        })
    }

    function toggleSongMapFocus() {
        if (songMapList.activeFocus) {
            editor.forceActiveFocus()
            return
        }
        if (!backend.hasPlan || songMapList.count <= 0)
            return
        let planIndex = backend.activeSectionIndex
        if (planIndex < 0)
            planIndex = 0
        const target = win.rightToLeft ? songMapList.count - 1 - planIndex : planIndex
        if (target < 0 || target >= songMapList.count)
            return
        songMapList.currentIndex = target
        songMapList.positionViewAtIndex(target, ListView.Contain)
        Qt.callLater(function() {
            win.focusSongMapEntry(target, 4)
        })
    }

    function returnFocusToEditor() {
        editor.forceActiveFocus()
    }

    function guardDirty(actionName) {
        if (!backend.dirty) {
            runPendingAction(actionName)
            return
        }
        win.pendingAction = actionName
        discardDialog.open()
    }

    function runPendingAction(actionName) {
        if (actionName === "open") {
            backend.requestOpen()
        } else if (actionName === "new") {
            backend.newDocument()
        } else if (actionName === "trace") {
            backend.pinCurrentAsStencil(true)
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
        stencilEdit.text = backend.stencilText
        stencilFlick.contentX = 0
        stencilFlick.contentY = 0
        win.syncingStencil = false
    }

    onClosing: function(close) {
        if (backend.dirty) {
            close.accepted = false
            guardDirty("quit")
        }
    }

    Component.onCompleted: {
        backend.attachDocument(editor.textDocument)
        backend.attachStencilDocument(stencilEdit.textDocument)
        syncEditorFromBackend()
        syncStencilFromBackend()
        editor.forceActiveFocus()
    }

    Connections {
        target: backend
        function onDocumentReloaded() { win.syncEditorFromBackend() }
        function onStencilChanged() {
            if (stencilEdit.text !== backend.stencilText)
                win.syncStencilFromBackend()
        }
        function onSavedNotice() {
            win.savedFlash = true
            savedTimer.restart()
        }
        function onSongMapChanged() { mapFollowTimer.restart() }
        function onPlanChanged() { mapFollowTimer.restart() }
    }

    Timer {
        id: mapFollowTimer
        interval: 0
        onTriggered: if (backend.hasPlan) songMapList.followActive()
    }

    Timer {
        id: savedTimer
        interval: 1800
        onTriggered: win.savedFlash = false
    }

    // Keyboard-first shortcuts designed for an editor (no bare letter keys stolen).
    Shortcut { sequence: "F1"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+O"; onActivated: win.guardDirty("open") }
    Shortcut { sequence: "Ctrl+P"; onActivated: backend.requestLoadPlan() }
    Shortcut { sequence: "Ctrl+M"; onActivated: win.toggleSongMapFocus() }
    Shortcut { sequence: "Ctrl+S"; onActivated: backend.save() }
    Shortcut { sequence: "Ctrl+Shift+S"; onActivated: backend.requestSaveAs() }
    Shortcut { sequence: "Ctrl+N"; onActivated: win.guardDirty("new") }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.guardDirty("quit") }
    Shortcut { sequence: "Ctrl+H"; onActivated: backend.cycleHighlightMode() }
    Shortcut { sequence: "Ctrl+D"; onActivated: backend.toggleSplitStencil() }
    Shortcut { sequence: "Ctrl+Shift+D"; onActivated: win.guardDirty("trace") }
    Shortcut { sequence: "Ctrl+R"; onActivated: backend.toggleInspector() }
    Shortcut { sequence: "Ctrl+Space"; onActivated: backend.toggleMetronome() }
    Shortcut { sequence: "Ctrl+L"; onActivated: transportStrip.focusUrl() }
    Shortcut { sequence: "Ctrl+Shift+Space"; onActivated: transportStrip.togglePlayback() }
    Shortcut { sequence: "Ctrl+T"; onActivated: backend.tapTempo() }
    Shortcut { sequence: "Ctrl+Up"; onActivated: backend.adjustBpm(1) }
    Shortcut { sequence: "Ctrl+Down"; onActivated: backend.adjustBpm(-1) }
    Shortcut { sequence: "Ctrl+="; onActivated: backend.zoomIn() }
    Shortcut { sequence: "Ctrl++"; onActivated: backend.zoomIn() }
    Shortcut { sequence: "Ctrl+-"; onActivated: backend.zoomOut() }
    Shortcut { sequence: "Ctrl+0"; onActivated: backend.resetZoom() }
    Shortcut { sequence: "Alt+Z"; onActivated: win.wordWrap = !win.wordWrap }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // ================================================================
            // TOP STUDIO BAR
            // ================================================================
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 46
                color: win.surfaceColor

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 8

                    // Left: File badge + Open / Save.
                    Label {
                        objectName: "fileTitle"
                        text: (backend.fileName !== "" ? backend.fileName : qsTr("Untitled"))
                              + (backend.dirty ? " ●" : "")
                        font.bold: true
                        font.pixelSize: 13
                        color: backend.dirty ? theme.accent : theme.foreground
                        elide: Text.ElideMiddle
                        Layout.maximumWidth: 190
                    }

                    Rectangle {
                        visible: backend.detectedKey !== ""
                        implicitHeight: 22
                        implicitWidth: keyLabel.implicitWidth + 12
                        radius: Math.min(4, Math.max(2, theme.radius))
                        color: Qt.alpha(theme.accent, 0.18)
                        border.color: Qt.alpha(theme.accent, 0.45)
                        Label {
                            id: keyLabel
                            anchors.centerIn: parent
                            text: backend.detectedKey
                            font.family: win.monoFont
                            font.pixelSize: 11
                            font.bold: true
                            color: theme.accent
                        }
                    }

                    ToolButton {
                        objectName: "openButton"
                        text: qsTr("Open")
                        font.pixelSize: 12
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: win.guardDirty("open")
                    }

                    Button {
                        id: saveButton
                        objectName: "saveButton"
                        text: qsTr("Save")
                        flat: !backend.dirty
                        highlighted: backend.dirty
                        implicitHeight: 30
                        font.pixelSize: 12
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: backend.save()
                        contentItem: Label {
                            text: saveButton.text
                            font: saveButton.font
                            color: saveButton.highlighted ? theme.accentForeground : theme.foreground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    Item { Layout.fillWidth: true }

                    // Center: Live BPM Metronome & Half-Time Beat Strip.
                    Rectangle {
                        implicitHeight: 32
                        implicitWidth: bpmRow.implicitWidth + 16
                        radius: Math.min(6, Math.max(3, theme.radius))
                        color: win.elevatedColor
                        border.color: backend.metronomeRunning ? theme.accent : win.borderColor

                        RowLayout {
                            id: bpmRow
                            anchors.centerIn: parent
                            spacing: 6

                            ToolButton {
                                objectName: "pulseButton"
                                text: backend.metronomeRunning ? "■" : "▶"
                                implicitWidth: 26
                                implicitHeight: 26
                                padding: 0
                                font.pixelSize: 12
                                Material.roundedScale: theme.radius
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.toggleMetronome()
                            }

                            ToolButton {
                                text: "−"
                                implicitWidth: 22
                                implicitHeight: 24
                                padding: 0
                                font.pixelSize: 13
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.adjustBpm(-1)
                            }

                            Label {
                                objectName: "bpmLabel"
                                text: qsTr("%1 BPM").arg(backend.bpm.toLocaleString(Qt.locale(), 'f', 0))
                                font.family: win.monoFont
                                font.pixelSize: 12
                                font.bold: true
                                color: theme.foreground
                                readonly property string langHook: translator.language
                            }

                            ToolButton {
                                text: "+"
                                implicitWidth: 22
                                implicitHeight: 24
                                padding: 0
                                font.pixelSize: 13
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.adjustBpm(1)
                            }

                            // 4 half-time beats: [1] [2] [3* CLAP] [4]
                            Row {
                                spacing: 4
                                Repeater {
                                    model: 4
                                    delegate: Rectangle {
                                        required property int index
                                        readonly property bool active: backend.metronomeRunning && backend.currentBeat === index
                                        readonly property bool clapBeat: index === 2
                                        width: clapBeat ? 14 : 10
                                        height: 10
                                        radius: 5
                                        color: active
                                               ? (clapBeat ? (theme.colors.red || "#f7768e") : theme.accent)
                                               : (clapBeat ? Qt.alpha(theme.colors.red || "#f7768e", 0.35)
                                                           : Qt.alpha(win.mutedColor, 0.45))
                                    }
                                }
                            }

                            ToolButton {
                                objectName: "tapButton"
                                text: qsTr("Tap")
                                implicitHeight: 24
                                padding: 4
                                font.pixelSize: 11
                                Material.roundedScale: theme.radius
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.tapTempo()
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    // Right: Highlight mode, Stencil split, Tattoo Trace, Inspector, Help.
                    Button {
                        id: modeButton
                        objectName: "modeButton"
                        text: win.shortHighlightMode(backend.highlightMode)
                        flat: true
                        implicitHeight: 30
                        font.pixelSize: 12
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: backend.cycleHighlightMode()
                        contentItem: Label {
                            text: modeButton.text
                            font.pixelSize: 12
                            color: backend.highlightMode === 2 ? win.mutedColor : theme.accent
                            font.bold: backend.highlightMode !== 2
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    ToolButton {
                        objectName: "stencilButton"
                        text: qsTr("Stencil")
                        checked: backend.splitStencil
                        font.pixelSize: 12
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: backend.toggleSplitStencil()
                    }

                    ToolButton {
                        objectName: "traceButton"
                        text: qsTr("Trace over")
                        font.pixelSize: 12
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: win.guardDirty("trace")
                    }

                    ToolButton {
                        objectName: "inspectorButton"
                        text: qsTr("Rhymes")
                        checked: backend.inspectorOpen
                        font.pixelSize: 12
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: backend.toggleInspector()
                    }

                    ToolButton {
                        objectName: "helpButton"
                        text: "?"
                        implicitWidth: 30
                        font.bold: true
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: help.opened ? help.close() : help.open()
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: win.borderColor
                }
            }

            // ================================================================
            // ERROR BANNER (visible only on I/O or portal errors)
            // ================================================================
            Rectangle {
                objectName: "errorBanner"
                visible: backend.errorMessage !== ""
                Layout.fillWidth: true
                Layout.preferredHeight: 34
                color: Qt.alpha(theme.colors.red || "#f7768e", 0.2)

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 8
                    Label {
                        objectName: "errorText"
                        Layout.fillWidth: true
                        text: backend.errorMessage
                        color: theme.colors.red || "#f7768e"
                        font.pixelSize: 12
                        elide: Text.ElideRight
                    }
                    ToolButton {
                        objectName: "errorDismissButton"
                        text: "×"
                        focusPolicy: Qt.NoFocus
                        onClicked: backend.clearError()
                    }
                }
            }

            // ================================================================
            // MAIN WORKSPACE: [STENCIL SPLIT] | [GUTTER + EDITOR] | [INSPECTOR]
            // ================================================================
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // ------------------------------------------------------------
                // LEFT PANE: TATTOO STENCIL / DECALQUE REFERENCE (Optional)
                // ------------------------------------------------------------
                Rectangle {
                    objectName: "stencilPane"
                    visible: backend.splitStencil
                    Layout.preferredWidth: Math.max(320, Math.round(win.width * 0.40))
                    Layout.fillHeight: true
                    color: win.surfaceColor

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 0

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 30
                            color: win.elevatedColor
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 6
                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("STENCIL · %1").arg(backend.stencilTitle !== "" ? backend.stencilTitle : qsTr("Reference"))
                                    font.pixelSize: 11
                                    font.bold: true
                                    color: theme.accent
                                    elide: Text.ElideRight
                                }
                                ToolButton {
                                    text: "×"
                                    implicitWidth: 24
                                    implicitHeight: 24
                                    padding: 0
                                    focusPolicy: Qt.NoFocus
                                    onClicked: backend.toggleSplitStencil()
                                }
                            }
                            Rectangle {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                height: 1
                                color: win.borderColor
                            }
                        }

                        Flickable {
                            id: stencilFlick
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            contentWidth: Math.max(width, stencilEdit.paintedWidth + 28)
                            contentHeight: Math.max(height, stencilEdit.paintedHeight + 36)
                            boundsBehavior: Flickable.StopAtBounds

                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                            ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }

                            TextEdit {
                                id: stencilEdit
                                objectName: "stencilEdit"
                                x: 14
                                y: 12
                                width: Math.max(stencilFlick.width - 28, paintedWidth + 16)
                                height: Math.max(stencilFlick.height - 24, paintedHeight + 24)
                                readOnly: true
                                selectByMouse: true
                                wrapMode: TextEdit.NoWrap
                                font.family: win.monoFont
                                font.pixelSize: Math.max(11, backend.fontSize - 1)
                                color: Qt.alpha(theme.foreground, 0.85)
                                selectionColor: win.borderColor
                                selectedTextColor: theme.foreground
                            }

                            Label {
                                anchors.centerIn: parent
                                width: Math.min(parent.width - 40, 280)
                                visible: !backend.hasStencil
                                wrapMode: Text.Wrap
                                horizontalAlignment: Text.AlignHCenter
                                color: win.mutedColor
                                text: qsTr("Open a stencil file and press Ctrl+Shift+D to pin it here while you write on the right.")
                            }
                        }
                    }

                    Rectangle {
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.right: parent.right
                        width: 1
                        color: win.borderColor
                    }
                }

                // ------------------------------------------------------------
                // CENTER PANE: LIVE GUTTER + ANABOLIC RAP EDITOR
                // ------------------------------------------------------------
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    // Always-present song map strip directly above gutter + editor.
                    Rectangle {
                        id: songMapStrip
                        objectName: "songMap"
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        height: songMapColumn.implicitHeight + 12
                        color: win.surfaceColor

                        ColumnLayout {
                            id: songMapColumn
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            anchors.topMargin: 6
                            spacing: 5

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 4

                                Label {
                                    objectName: "songMapHeading"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("SONG MAP")
                                    font.pixelSize: 10
                                    font.bold: true
                                    font.letterSpacing: 0.6
                                    color: Qt.alpha(theme.foreground, 0.60)
                                    elide: Text.ElideRight
                                }

                                Label {
                                    objectName: "songMapTitle"
                                    visible: backend.hasPlan && songMapStrip.width > 330
                                    Layout.maximumWidth: 220
                                    Layout.minimumWidth: 0
                                    text: backend.planTitle
                                    font.pixelSize: 11
                                    color: theme.foreground
                                    elide: Text.ElideRight
                                }

                                ToolButton {
                                    objectName: "loadPlanButton"
                                    text: qsTr("Load plan")
                                    implicitHeight: 22
                                    leftPadding: 4
                                    rightPadding: 4
                                    topPadding: 0
                                    bottomPadding: 0
                                    font.pixelSize: 10
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: backend.requestLoadPlan()
                                }

                                ToolButton {
                                    objectName: "clearPlanButton"
                                    visible: backend.hasPlan
                                    text: qsTr("Clear")
                                    implicitHeight: 22
                                    leftPadding: 4
                                    rightPadding: 4
                                    topPadding: 0
                                    bottomPadding: 0
                                    font.pixelSize: 10
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: backend.clearPlan()
                                }
                            }

                            ListView {
                                id: songMapList
                                objectName: "songMapList"
                                visible: backend.hasPlan
                                Layout.fillWidth: true
                                Layout.preferredHeight: 58
                                orientation: ListView.Horizontal
                                spacing: 4
                                clip: true
                                boundsBehavior: Flickable.StopAtBounds
                                LayoutMirroring.enabled: false
                                model: win.songMapModel
                                ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
                                onCountChanged: mapFollowTimer.restart()
                                onWidthChanged: if (visible) mapFollowTimer.restart()
                                Component.onCompleted: mapFollowTimer.restart()

                                function followActive() {
                                    if (!backend.hasPlan || count <= 0)
                                        return
                                    let index = backend.activeSectionIndex
                                    if (index < 0)
                                        index = win.rightToLeft ? count - 1 : 0
                                    else if (win.rightToLeft)
                                        index = count - 1 - index
                                    if (index >= count)
                                        index = count - 1
                                    positionViewAtIndex(index, ListView.Contain)
                                }

                                delegate: Rectangle {
                                    id: sectionCard
                                    objectName: "songMapEntry"
                                    required property var modelData
                                    required property int index
                                    readonly property string entryLabel: modelData.label || ""
                                    readonly property string kindKey: modelData.kind || ""
                                    readonly property string stateKey: modelData.state || ""
                                    readonly property int targetBars: modelData.targetBars || 0
                                    readonly property int filledBars: modelData.filledBars || 0
                                    readonly property int excessBars: modelData.excessBars || 0
                                    readonly property bool active: modelData.active === true
                                    readonly property int planIndex: win.rightToLeft
                                                                            ? backend.songMap.length - 1 - index
                                                                            : index
                                    readonly property color kindColor: win.colorForKind(kindKey)
                                    readonly property color stateColor: win.colorForState(stateKey)

                                    width: 150
                                    height: 52
                                    radius: Math.min(6, Math.max(2, theme.radius))
                                    color: active
                                           ? Qt.alpha(theme.accent, theme.light ? 0.13 : 0.20)
                                           : (sectionMouse.containsMouse
                                              ? Qt.alpha(theme.accent, theme.light ? 0.07 : 0.10)
                                              : win.elevatedColor)
                                    border.color: active || sectionCard.activeFocus
                                                  ? theme.accent
                                                  : (sectionMouse.containsMouse
                                                     ? Qt.alpha(theme.accent, 0.60)
                                                     : win.borderColor)
                                    border.width: active || sectionCard.activeFocus ? 2 : 1
                                    activeFocusOnTab: true
                                    LayoutMirroring.enabled: win.rightToLeft
                                    LayoutMirroring.childrenInherit: true

                                    Keys.onReturnPressed: win.activateSection(planIndex)
                                    Keys.onEnterPressed: win.activateSection(planIndex)
                                    Keys.onSpacePressed: win.activateSection(planIndex)
                                    Keys.onEscapePressed: function(event) {
                                        win.returnFocusToEditor()
                                        event.accepted = true
                                    }
                                    Keys.onLeftPressed: win.focusAdjacentSection(index, win.rightToLeft ? 1 : -1)
                                    Keys.onRightPressed: win.focusAdjacentSection(index, win.rightToLeft ? -1 : 1)

                                    MouseArea {
                                        id: sectionMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: win.activateSection(sectionCard.planIndex)
                                    }

                                    ToolTip.visible: sectionMouse.containsMouse
                                    ToolTip.text: sectionCard.entryLabel

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 6
                                        anchors.rightMargin: 6
                                        anchors.topMargin: 6
                                        anchors.bottomMargin: 6
                                        spacing: 4

                                        Rectangle {
                                            Layout.preferredWidth: 3
                                            Layout.fillHeight: true
                                            radius: 1.5
                                            color: sectionCard.active ? theme.accent : "transparent"
                                        }

                                        Rectangle {
                                            Layout.preferredWidth: 18
                                            Layout.preferredHeight: 18
                                            Layout.alignment: Qt.AlignVCenter
                                            radius: Math.min(4, Math.max(2, theme.radius))
                                            color: Qt.alpha(sectionCard.kindColor, theme.light ? 0.16 : 0.22)

                                            Label {
                                                anchors.centerIn: parent
                                                text: win.glyphForKind(sectionCard.kindKey)
                                                font.pixelSize: 11
                                                font.bold: true
                                                color: sectionCard.kindColor
                                            }
                                        }

                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            spacing: 1

                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 3

                                                Label {
                                                    objectName: "sectionEntryLabel"
                                                    Layout.fillWidth: true
                                                    Layout.minimumWidth: 0
                                                    text: sectionCard.entryLabel
                                                    elide: Text.ElideRight
                                                    font.pixelSize: 11
                                                    font.bold: sectionCard.active
                                                    color: theme.foreground
                                                }

                                                Label {
                                                    objectName: "sectionEntryExcess"
                                                    visible: sectionCard.excessBars > 0 && sectionCard.targetBars > 0
                                                    text: qsTr("+%1").arg(sectionCard.excessBars)
                                                    font.family: win.monoFont
                                                    font.pixelSize: 9
                                                    font.bold: true
                                                    color: theme.colors.yellow || theme.accent
                                                }

                                                Label {
                                                    objectName: "sectionEntryActiveMarker"
                                                    visible: sectionCard.active
                                                    text: win.rightToLeft ? "◀" : "▶"
                                                    font.pixelSize: 9
                                                    color: theme.accent
                                                }
                                            }

                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 4

                                                Label {
                                                    objectName: "sectionEntryCounts"
                                                    text: qsTr("%1/%2 bars")
                                                          .arg(sectionCard.filledBars)
                                                          .arg(sectionCard.targetBars)
                                                    font.family: win.monoFont
                                                    font.pixelSize: 9
                                                    color: Qt.alpha(theme.foreground, 0.68)
                                                }
                                            }

                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 4

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 4
                                                    Layout.alignment: Qt.AlignVCenter
                                                    radius: 2
                                                    color: Qt.alpha(theme.foreground, 0.18)

                                                    Rectangle {
                                                        objectName: "sectionEntryProgress"
                                                        x: win.rightToLeft ? parent.width - width : 0
                                                        width: sectionCard.targetBars > 0
                                                               ? parent.width * Math.min(1,
                                                                   sectionCard.filledBars / sectionCard.targetBars)
                                                               : 0
                                                        height: parent.height
                                                        radius: 2
                                                        color: sectionCard.stateColor
                                                    }
                                                }

                                                Label {
                                                    objectName: "sectionEntryState"
                                                    text: win.labelForState(sectionCard.stateKey)
                                                    font.pixelSize: 9
                                                    color: sectionCard.active
                                                           ? theme.accent
                                                           : (sectionCard.stateKey === "complete"
                                                              ? (theme.colors.green || theme.accent)
                                                              : (sectionCard.stateKey === "in_progress"
                                                                 ? theme.accent
                                                                 : Qt.alpha(theme.foreground, 0.55)))
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            Label {
                                objectName: "songMapEmpty"
                                visible: !backend.hasPlan
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                font.pixelSize: 11
                                color: Qt.alpha(theme.foreground, 0.72)
                                text: qsTr("No structure plan loaded — press Ctrl+P or click Load plan.")
                            }
                        }

                    Rectangle {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        height: 1
                        color: win.borderColor
                    }
                }

                TransportStrip {
                    id: transportStrip
                    anchors.top: songMapStrip.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    surfaceColor: win.surfaceColor
                    elevatedColor: win.elevatedColor
                    borderColor: win.borderColor
                    mutedColor: win.mutedColor
                    rightToLeft: win.rightToLeft
                    onEscapeRequested: win.returnFocusToEditor()
                }

                RowLayout {
                    anchors.top: transportStrip.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    spacing: 0

                        // High-FPS C++ painted gutter synced to editorFlick.contentY.
                        GutterItem {
                            id: gutter
                            objectName: "gutter"
                            Layout.preferredWidth: win.gutterWidth
                            Layout.fillHeight: true
                            document: editor.textDocument
                            lineMetrics: backend.lineMetrics
                            themeObject: theme
                            contentY: editorFlick.contentY
                            topPadding: 12
                            cursorLine: backend.cursorLine
                            fontSize: backend.fontSize
                            fontFamily: win.monoFont
                        }

                        // Main editable Flickable canvas.
                        Flickable {
                            id: editorFlick
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            contentWidth: win.wordWrap ? width : Math.max(width, editor.paintedWidth + 48)
                            contentHeight: Math.max(height, editor.paintedHeight + 96)
                            boundsBehavior: Flickable.StopAtBounds

                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                            ScrollBar.horizontal: ScrollBar { policy: win.wordWrap ? ScrollBar.AlwaysOff : ScrollBar.AsNeeded }

                            function ensureCursorVisible(rect) {
                                if (contentX >= rect.x)
                                    contentX = Math.max(0, rect.x - 16)
                                else if (contentX + width <= rect.x + rect.width + 24)
                                    contentX = rect.x + rect.width - width + 24
                                if (contentY >= rect.y)
                                    contentY = Math.max(0, rect.y - 24)
                                else if (contentY + height <= rect.y + rect.height + 32)
                                    contentY = rect.y + rect.height - height + 32
                            }

                            // Subtle active-line highlight band behind the cursor.
                            Rectangle {
                                x: 0
                                y: 12 + editor.cursorRectangle.y
                                width: Math.max(editorFlick.width, editorFlick.contentWidth)
                                height: Math.max(20, editor.cursorRectangle.height)
                                color: Qt.alpha(win.borderColor, theme.light ? 0.35 : 0.45)
                            }

                            TextEdit {
                                id: editor
                                objectName: "editor"
                                x: 14
                                y: 12
                                width: win.wordWrap ? Math.max(200, editorFlick.width - 28)
                                                    : Math.max(editorFlick.width - 28, paintedWidth + 32)
                                height: Math.max(editorFlick.height - 24, paintedHeight + 80)
                                selectByMouse: true
                                persistentSelection: true
                                wrapMode: win.wordWrap ? TextEdit.Wrap : TextEdit.NoWrap
                                font.family: win.monoFont
                                font.pixelSize: backend.fontSize
                                color: theme.foreground
                                selectionColor: win.borderColor
                                selectedTextColor: theme.foreground
                                tabStopDistance: 32

                                onTextChanged: {
                                    if (!win.syncingEditor)
                                        backend.onDocumentEdited()
                                }
                                onCursorPositionChanged: backend.updateCursorPosition(cursorPosition)
                                onCursorRectangleChanged: editorFlick.ensureCursorVisible(cursorRectangle)
                            }

                            // Non-blocking empty-sheet guidance.
                            Label {
                                anchors.left: parent.left
                                anchors.top: parent.top
                                anchors.leftMargin: 16
                                anchors.topMargin: 14
                                visible: editor.length === 0
                                color: win.mutedColor
                                font.family: win.monoFont
                                font.pixelSize: backend.fontSize
                                text: qsTr("Write your bars here — vowel rhymes & syllables highlight live (Ctrl+O to open)")
                            }
                        }
                    }
                }

                // ------------------------------------------------------------
                // RIGHT DRAWER: LIVE RHYME & FLOW INSPECTOR
                // ------------------------------------------------------------
                Rectangle {
                    objectName: "inspectorPane"
                    visible: backend.inspectorOpen
                    Layout.preferredWidth: 278
                    Layout.fillHeight: true
                    color: win.surfaceColor

                    Rectangle {
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.left: parent.left
                        width: 1
                        color: win.borderColor
                    }

                    Flickable {
                        anchors.fill: parent
                        anchors.margins: 12
                        clip: true
                        contentWidth: width
                        contentHeight: inspectorCol.implicitHeight + 12
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                        ColumnLayout {
                            id: inspectorCol
                            width: parent.width
                            spacing: 14

                            // CARD 1: ACTIVE LINE FLOW TELEMETRY
                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: activeCol.implicitHeight + 20
                                radius: Math.min(6, Math.max(3, theme.radius))
                                color: win.elevatedColor
                                border.color: win.borderColor

                                ColumnLayout {
                                    id: activeCol
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: 10
                                    spacing: 8

                                    Label {
                                        text: qsTr("ACTIVE BAR")
                                        font.pixelSize: 10
                                        font.bold: true
                                        color: win.mutedColor
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 10

                                        Label {
                                            objectName: "activeSyllables"
                                            readonly property int syl: backend.activeLineStats.syllables || 0
                                            text: syl.toLocaleString(Qt.locale(), 'f', 0)
                                            font.family: win.monoFont
                                            font.pixelSize: 28
                                            font.bold: true
                                            color: win.colorForDensity(backend.activeLineStats.density || 0)
                                            readonly property string langHook: translator.language
                                        }

                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 2
                                            Label {
                                                text: qsTr("%Ln syllables", "", backend.activeLineStats.syllables || 0)
                                                font.pixelSize: 12
                                                font.bold: true
                                                color: theme.foreground
                                            }
                                            Label {
                                                text: win.labelForDensity(backend.activeLineStats.density || 0)
                                                font.pixelSize: 11
                                                color: win.colorForDensity(backend.activeLineStats.density || 0)
                                                elide: Text.ElideRight
                                                Layout.fillWidth: true
                                            }
                                        }
                                    }

                                    // Consonant texture bar (Plosives vs Liquids/Nasals).
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 4
                                        readonly property int pCount: backend.activeLineStats.plosives || 0
                                        readonly property int lCount: backend.activeLineStats.liquids || 0
                                        readonly property int totalC: Math.max(1, pCount + lCount)

                                        RowLayout {
                                            Layout.fillWidth: true
                                            Label {
                                                Layout.fillWidth: true
                                                text: win.labelForTexture(backend.activeLineStats.texture || 0)
                                                font.pixelSize: 11
                                                color: win.mutedColor
                                                elide: Text.ElideRight
                                            }
                                            Label {
                                                text: "P:%1 · G:%2"
                                                      .arg(backend.activeLineStats.plosives || 0)
                                                      .arg(backend.activeLineStats.liquids || 0)
                                                font.family: win.monoFont
                                                font.pixelSize: 10
                                                color: win.mutedColor
                                            }
                                        }

                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 6
                                            radius: 3
                                            color: Qt.alpha(theme.colors.cyan || theme.accent, 0.25)

                                            Rectangle {
                                                width: parent.width * ((backend.activeLineStats.plosives || 0)
                                                                       / Math.max(1, (backend.activeLineStats.plosives || 0)
                                                                                     + (backend.activeLineStats.liquids || 0)))
                                                height: parent.height
                                                radius: 3
                                                color: theme.colors.yellow || theme.accent
                                            }
                                        }
                                    }

                                    Label {
                                        visible: (backend.activeLineStats.focusWord || "") !== ""
                                        Layout.fillWidth: true
                                        text: qsTr("Focus: %1 (%2 syl)")
                                              .arg(backend.activeLineStats.focusWord || "")
                                              .arg(backend.activeLineStats.focusSyllables || 0)
                                        font.family: win.monoFont
                                        font.pixelSize: 11
                                        color: theme.foreground
                                        elide: Text.ElideRight
                                    }
                                }
                            }

                            // CARD 2: INSTANT PHONETIC BANK (CLICK TO INSERT)
                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: bankCol.implicitHeight + 20
                                radius: Math.min(6, Math.max(3, theme.radius))
                                color: win.elevatedColor
                                border.color: win.borderColor

                                ColumnLayout {
                                    id: bankCol
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: 10
                                    spacing: 8

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("PHONETIC BANK")
                                            font.pixelSize: 10
                                            font.bold: true
                                            color: win.mutedColor
                                        }
                                        Rectangle {
                                            visible: backend.activeRhymeFamily !== ""
                                            implicitHeight: 20
                                            implicitWidth: famLbl.implicitWidth + 10
                                            radius: Math.min(4, Math.max(2, theme.radius))
                                            color: Qt.alpha(backend.activeRhymeColor, 0.22)
                                            Label {
                                                id: famLbl
                                                anchors.centerIn: parent
                                                text: "[" + backend.activeRhymeFamily + "]"
                                                font.family: win.monoFont
                                                font.pixelSize: 11
                                                font.bold: true
                                                color: backend.activeRhymeColor
                                            }
                                        }
                                    }

                                    Flow {
                                        Layout.fillWidth: true
                                        spacing: 5
                                        Repeater {
                                            model: backend.wordSuggestions
                                            delegate: Rectangle {
                                                required property string modelData
                                                implicitHeight: 24
                                                implicitWidth: chipTxt.implicitWidth + 12
                                                radius: Math.min(4, Math.max(2, theme.radius))
                                                color: chipArea.containsMouse
                                                       ? Qt.alpha(backend.activeRhymeColor, 0.28)
                                                       : Qt.alpha(win.borderColor, 0.65)
                                                border.color: chipArea.containsMouse
                                                              ? backend.activeRhymeColor : "transparent"

                                                Label {
                                                    id: chipTxt
                                                    anchors.centerIn: parent
                                                    text: modelData
                                                    font.family: win.monoFont
                                                    font.pixelSize: 11
                                                    color: theme.foreground
                                                }
                                                MouseArea {
                                                    id: chipArea
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: win.insertWord(modelData)
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            // CARD 3: ACTIVE RHYME FAMILIES IN DOCUMENT
                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: famCol.implicitHeight + 20
                                radius: Math.min(6, Math.max(3, theme.radius))
                                color: win.elevatedColor
                                border.color: win.borderColor

                                ColumnLayout {
                                    id: famCol
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: 10
                                    spacing: 8

                                    Label {
                                        text: qsTr("RHYME FAMILIES")
                                        font.pixelSize: 10
                                        font.bold: true
                                        color: win.mutedColor
                                    }

                                    Label {
                                        visible: backend.rhymeFamilies.length === 0
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        font.pixelSize: 11
                                        color: win.mutedColor
                                        text: qsTr("Type two lines with matching vowels to light up families here.")
                                    }

                                    Repeater {
                                        model: backend.rhymeFamilies
                                        delegate: ColumnLayout {
                                            required property var modelData
                                            Layout.fillWidth: true
                                            spacing: 2

                                            RowLayout {
                                                Layout.fillWidth: true
                                                Rectangle {
                                                    Layout.preferredWidth: 8
                                                    Layout.preferredHeight: 8
                                                    radius: 4
                                                    color: modelData.color
                                                }
                                                Label {
                                                    text: "[" + modelData.display + "]"
                                                    font.family: win.monoFont
                                                    font.pixelSize: 12
                                                    font.bold: true
                                                    color: modelData.color
                                                }
                                                Item { Layout.fillWidth: true }
                                                Label {
                                                    text: String(modelData.count)
                                                    font.family: win.monoFont
                                                    font.pixelSize: 11
                                                    color: win.mutedColor
                                                }
                                            }

                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.words.join(" · ")
                                                font.pixelSize: 11
                                                color: win.mutedColor
                                                wrapMode: Text.Wrap
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // ================================================================
            // BOTTOM STATUS STRIP
            // ================================================================
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 28
                color: win.surfaceColor

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 1
                    color: win.borderColor
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 14

                    Label {
                        text: qsTr("Ln %1, Col %2").arg(backend.cursorLine + 1).arg(backend.cursorColumn + 1)
                        font.family: win.monoFont
                        font.pixelSize: 11
                        color: win.mutedColor
                    }

                    Label {
                        text: qsTr("%Ln lyric lines", "", backend.totalLyricLines)
                        font.pixelSize: 11
                        color: win.mutedColor
                    }

                    Label {
                        text: win.labelForHighlightMode(backend.highlightMode)
                        font.pixelSize: 11
                        color: theme.accent
                    }

                    Item { Layout.fillWidth: true }

                    Label {
                        visible: win.savedFlash
                        text: qsTr("Saved")
                        font.pixelSize: 11
                        font.bold: true
                        color: theme.colors.green || theme.accent
                    }

                    Label {
                        text: qsTr("F1 Shortcuts")
                        font.pixelSize: 11
                        color: win.mutedColor
                    }
                }
            }
        }
    }

    // ========================================================================
    // KEYBOARD SHORTCUTS OVERLAY (F1 / Ctrl+?)
    // ========================================================================
    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 22
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Keyboard shortcuts")
                font.pixelSize: 16
                font.bold: true
                color: theme.foreground
            }

            Repeater {
                model: [
                    { keys: "Ctrl+O / Ctrl+S", action: qsTr("Open / Save file") },
                    { keys: "Ctrl+P", action: qsTr("Load a structure plan (.bars.json)") },
                    { keys: "Ctrl+M", action: qsTr("Focus the song map") },
                    { keys: "Ctrl+H", action: qsTr("Cycle highlight mode (Auto / Rhymes / Clean)") },
                    { keys: "Ctrl+D", action: qsTr("Show or hide the stencil pane") },
                    { keys: "Ctrl+Shift+D", action: qsTr("Pin current file as stencil & trace over") },
                    { keys: "Ctrl+R", action: qsTr("Show or hide the rhyme inspector") },
                    { keys: "Ctrl+Space", action: qsTr("Start or stop the visual BPM pulse") },
                    { keys: "Ctrl+L", action: qsTr("Focus the track URL field") },
                    { keys: "Ctrl+Shift+Space", action: qsTr("Play or pause the track") },
                    { keys: "Ctrl+T", action: qsTr("Tap tempo BPM") },
                    { keys: "Ctrl+Up / Down", action: qsTr("Adjust BPM") },
                    { keys: "Ctrl++ / − / 0", action: qsTr("Zoom text") },
                    { keys: "Alt+Z", action: qsTr("Toggle word wrap") },
                    { keys: "F1 / Ctrl+?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Ctrl+Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 20

                    Label {
                        Layout.preferredWidth: 130
                        text: modelData.keys
                        color: theme.accent
                        font.family: win.monoFont
                        font.pixelSize: 12
                        font.bold: true
                    }
                    Label {
                        text: modelData.action
                        font.pixelSize: 12
                        color: theme.foreground
                    }
                }
            }
        }
    }

    // ========================================================================
    // UNSAVED CHANGES GUARD DIALOG
    // ========================================================================
    Dialog {
        id: discardDialog
        objectName: "discardDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        title: qsTr("Unsaved changes")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }

        ColumnLayout {
            implicitWidth: 360
            spacing: 14
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Save your changes before continuing?")
                color: theme.foreground
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }

                Button {
                    text: qsTr("Cancel")
                    flat: true
                    Material.roundedScale: theme.radius
                    onClicked: {
                        win.pendingAction = ""
                        discardDialog.close()
                    }
                }
                Button {
                    text: qsTr("Discard")
                    flat: true
                    Material.roundedScale: theme.radius
                    onClicked: {
                        const act = win.pendingAction
                        win.pendingAction = ""
                        discardDialog.close()
                        win.runPendingAction(act)
                    }
                }
                Button {
                    id: saveDialogBtn
                    text: qsTr("Save")
                    highlighted: true
                    Material.roundedScale: theme.radius
                    onClicked: {
                        const act = win.pendingAction
                        win.pendingAction = ""
                        discardDialog.close()
                        if (backend.save())
                            win.runPendingAction(act)
                    }
                    contentItem: Label {
                        text: saveDialogBtn.text
                        font: saveDialogBtn.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }
}
