// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects

Rectangle {
    id: root
    objectName: "transportStrip"
    Accessible.name: qsTr("Transport")

    property var ytPlayer: null
    property bool ready: false
    property bool rightToLeft: false
    property bool compact: width < 980
    property real dragMs: 0

    readonly property var player: root.ytPlayer !== null && root.ytPlayer !== undefined
                                 ? root.ytPlayer : null

    signal escapeRequested()

    function playbackState() {
        return root.player ? root.player.playbackState : "idle"
    }

    function trackUrl() {
        return root.player ? root.player.trackUrl : ""
    }

    function positionMs() {
        return root.player ? root.player.positionMs : 0
    }

    function durationMs() {
        return root.player ? root.player.durationMs : -1
    }

    function volume() {
        return root.player ? root.player.volume : 100
    }

    function loopEnabled() {
        return root.player ? root.player.loopEnabled : false
    }

    function playerError() {
        return root.player ? root.player.playerError : ""
    }

    function urlWidth() {
        const fw = controlsFlow ? controlsFlow.width : 0
        if (fw <= 0)
            return 240
        if (root.compact)
            return Math.min(560, Math.max(240, fw))
        const fixed = 1 + 56 + root.seekWidth() + 66 + 50 + 132 + 78 + 7 * 14
        return Math.min(560, Math.max(240, fw - fixed))
    }

    function seekWidth() {
        const fw = controlsFlow ? controlsFlow.width : 0
        if (fw <= 0)
            return 140
        if (root.compact)
            return Math.min(320, Math.max(140, fw - 374))
        return Math.min(320, Math.max(140, fw * 0.22))
    }

    function formatTime(ms) {
        if (!(ms >= 0))
            return "--:--"
        const totalSeconds = Math.floor(ms / 1000)
        const minutes = Math.floor(totalSeconds / 60)
        const seconds = totalSeconds % 60
        return minutes + ":" + (seconds < 10 ? "0" : "") + seconds
    }

    function focusUrl() {
        trackUrlField.forceActiveFocus()
        trackUrlField.selectAll()
    }

    function togglePlayback() {
        if (!root.player)
            return
        const state = root.playbackState()
        if (state === "playing" || state === "paused" || state === "loading")
            root.player.togglePause()
        else
            root.player.playUrl(trackUrlField.text)
    }

    function clearUrl() {
        const hadTrack = root.player && root.player.trackUrl !== ""
        trackUrlField.text = ""
        if (!root.player)
            return
        if (hadTrack)
            root.player.playUrl("")
        else
            root.player.stopTrack()
    }

    width: parent && parent.width > 0 ? parent.width : 1200
    height: (root.compact ? 90 : 56) + (root.playerError() !== "" ? 28 : 0)
    implicitHeight: height
    color: "transparent"
    z: 10
    LayoutMirroring.enabled: root.rightToLeft
    LayoutMirroring.childrenInherit: true

    NadaTokens { id: tk }

    Component.onCompleted: {
        trackUrlField.text = root.trackUrl()
        volumeSlider.value = root.volume()
        loopButton.checked = root.loopEnabled()
        root.ready = true
    }

    onYtPlayerChanged: {
        if (root.ready && root.ytPlayer) {
            trackUrlField.text = root.ytPlayer.trackUrl || ""
            volumeSlider.value = root.ytPlayer.volume
            loopButton.checked = root.ytPlayer.loopEnabled
        }
    }

    Keys.onEscapePressed: function(event) {
        root.escapeRequested()
        event.accepted = true
    }

    Rectangle {
        anchors.fill: parent
        color: tk.panel
        radius: tk.panelRadius
        border.width: 1
        border.color: tk.ink14
        layer.enabled: true
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowBlur: 1.0
            blurMax: 32
            shadowVerticalOffset: 6
            shadowColor: theme.light ? Qt.rgba(0.1, 0.08, 0.05, 0.16) : Qt.rgba(0, 0, 0, 0.55)
        }
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: 1
        color: tk.ink14
    }

    Item {
        id: content
        anchors.fill: parent
        anchors.leftMargin: 20
        anchors.rightMargin: 20
        anchors.topMargin: root.compact ? 10 : 13
        anchors.bottomMargin: root.compact ? 10 : 13

        Flow {
            id: controlsFlow
            width: parent.width
            spacing: 14

            Item {
                id: urlBox
                width: root.urlWidth()
                height: 28

                TextField {
                    id: trackUrlField
                    objectName: "trackUrlField"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    height: 28
                    placeholderText: qsTr("Paste a YouTube link")
                    placeholderTextColor: tk.ink45
                    color: tk.ink85
                    selectionColor: tk.sel
                    selectedTextColor: tk.fg
                    font.family: "JetBrainsMono Nerd Font"
                    font.pixelSize: 12
                    verticalAlignment: TextInput.AlignVCenter
                    leftPadding: 0
                    rightPadding: 20
                    topPadding: 0
                    bottomPadding: 0
                    selectByMouse: true
                    activeFocusOnTab: true
                    Accessible.name: qsTr("Paste a YouTube link")

                    background: Rectangle {
                        color: "transparent"
                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 1
                            color: trackUrlField.activeFocus ? tk.accent : tk.ink14
                        }
                    }

                    onAccepted: {
                        if (root.player)
                            root.player.playUrl(trackUrlField.text)
                        root.escapeRequested()
                    }
                    Keys.onEscapePressed: function(event) {
                        root.escapeRequested()
                        event.accepted = true
                    }
                }

                Label {
                    id: trackUrlClearButton
                    objectName: "trackUrlClearButton"
                    visible: trackUrlField.text !== ""
                    anchors.right: parent.right
                    anchors.rightMargin: 2
                    anchors.verticalCenter: parent.verticalCenter
                    width: 18
                    height: 18
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: "×"
                    font.pixelSize: 12
                    color: clearHover.hovered ? tk.ink100 : tk.ink45
                    activeFocusOnTab: true
                    Accessible.name: qsTr("Clear")
                    Accessible.role: Accessible.Button

                    Rectangle {
                        anchors.fill: parent
                        color: "transparent"
                        border.width: 1
                        border.color: tk.accent
                        radius: tk.chipRadius
                        visible: trackUrlClearButton.activeFocus
                    }
                    HoverHandler { id: clearHover }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.clearUrl()
                    }
                    Keys.onReturnPressed: function(event) { root.clearUrl(); event.accepted = true }
                    Keys.onEnterPressed: function(event) { root.clearUrl(); event.accepted = true }
                    Keys.onSpacePressed: function(event) { root.clearUrl(); event.accepted = true }
                    Keys.onEscapePressed: function(event) { root.escapeRequested(); event.accepted = true }
                }
            }

            Item {
                width: 1
                height: 28

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1
                    height: 16
                    color: tk.ink14
                }
            }

            Item {
                id: playPauseButton
                objectName: "playPauseButton"
                width: 56
                height: 28
                activeFocusOnTab: true
                readonly property bool playing: root.playbackState() === "playing"
                readonly property string text: root.playbackState() === "playing"
                                                ? qsTr("Pause")
                                                : (root.playbackState() === "loading" ? qsTr("Cancel") : qsTr("Play"))
                Accessible.name: text
                Accessible.role: Accessible.Button

                Label {
                    id: playLabel
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.verticalCenter: parent.verticalCenter
                    text: playPauseButton.text
                    font.pixelSize: 12
                    color: playPauseButton.playing ? tk.accent : (playHover.hovered ? tk.ink100 : tk.ink85)
                }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: playLabel.bottom
                    anchors.topMargin: 2
                    width: playLabel.implicitWidth
                    height: 1
                    color: tk.accent
                    visible: playPauseButton.playing
                }
                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: 1
                    border.color: tk.accent
                    radius: tk.chipRadius
                    visible: playPauseButton.activeFocus
                }
                HoverHandler { id: playHover }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.togglePlayback()
                }
                Keys.onReturnPressed: function(event) { root.togglePlayback(); event.accepted = true }
                Keys.onEnterPressed: function(event) { root.togglePlayback(); event.accepted = true }
                Keys.onSpacePressed: function(event) { root.togglePlayback(); event.accepted = true }
                Keys.onEscapePressed: function(event) { root.escapeRequested(); event.accepted = true }
            }

            Slider {
                id: seekSlider
                objectName: "seekSlider"
                width: root.seekWidth()
                height: 28
                from: 0
                to: Math.max(1, root.durationMs())
                stepSize: 1000
                enabled: root.durationMs() > 0
                         && (root.playbackState() === "playing" || root.playbackState() === "paused")
                value: seekSlider.pressed ? root.dragMs : Math.min(root.positionMs(), seekSlider.to)
                padding: 0
                leftPadding: 4
                rightPadding: 4
                topPadding: 0
                bottomPadding: 0
                hoverEnabled: true
                activeFocusOnTab: true
                Accessible.name: qsTr("Track position")
                Accessible.role: Accessible.Slider

                onPressedChanged: {
                    if (seekSlider.pressed) {
                        root.dragMs = root.positionMs()
                    } else if (root.player) {
                        root.player.seekToMs(Math.round(root.dragMs))
                    }
                }
                onMoved: root.dragMs = seekSlider.value

                background: Rectangle {
                    x: seekSlider.leftPadding
                    y: seekSlider.topPadding + seekSlider.availableHeight / 2 - height / 2
                    width: seekSlider.availableWidth
                    height: 2
                    radius: 1
                    color: tk.ink12

                    Rectangle {
                        x: 0
                        y: 0
                        width: seekSlider.visualPosition * parent.width
                        height: parent.height
                        radius: 1
                        color: tk.accent
                    }
                }

                handle: Rectangle {
                    x: seekSlider.leftPadding
                       + seekSlider.visualPosition * (seekSlider.availableWidth - width)
                    y: seekSlider.topPadding + seekSlider.availableHeight / 2 - height / 2
                    width: 8
                    height: 8
                    radius: 4
                    color: seekSlider.enabled ? tk.ink85 : tk.ink45
                    border.width: 1
                    border.color: tk.bg
                }
            }

            Item {
                id: timeBox
                width: timeRow.implicitWidth
                height: 28
                LayoutMirroring.enabled: false

                Row {
                    id: timeRow
                    anchors.verticalCenter: parent.verticalCenter
                    LayoutMirroring.enabled: false
                    spacing: 4

                    Label {
                        id: positionLabel
                        objectName: "positionLabel"
                        text: root.formatTime(seekSlider.pressed ? root.dragMs : root.positionMs())
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 11
                        color: tk.ink85
                        verticalAlignment: Text.AlignVCenter
                    }
                    Label {
                        text: "/"
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 11
                        color: tk.ink45
                        verticalAlignment: Text.AlignVCenter
                    }
                    Label {
                        id: durationLabel
                        objectName: "durationLabel"
                        text: root.formatTime(root.durationMs())
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 11
                        color: tk.ink45
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }

            Item {
                id: loopButton
                objectName: "loopButton"
                property bool checked: false
                readonly property string text: qsTr("Loop")
                width: 50
                height: 28
                activeFocusOnTab: true
                Accessible.name: qsTr("Loop")
                Accessible.role: Accessible.Button

                Label {
                    id: loopLabel
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.verticalCenter: parent.verticalCenter
                    text: loopButton.text
                    font.pixelSize: 12
                    color: loopButton.checked ? tk.ink85 : tk.ink45
                }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: loopLabel.bottom
                    anchors.topMargin: 2
                    width: loopLabel.implicitWidth
                    height: 1
                    color: tk.ink85
                    visible: loopButton.checked
                }
                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: 1
                    border.color: tk.accent
                    radius: tk.chipRadius
                    visible: loopButton.activeFocus
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        loopButton.checked = !loopButton.checked
                        if (root.player)
                            root.player.setLoopEnabled(loopButton.checked)
                    }
                }
                Keys.onPressed: function(event) {
                    if (event.key === Qt.Key_Escape) {
                        root.escapeRequested()
                        event.accepted = true
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                               || event.key === Qt.Key_Space) {
                        loopButton.checked = !loopButton.checked
                        if (root.player)
                            root.player.setLoopEnabled(loopButton.checked)
                        event.accepted = true
                    }
                }
            }

            Row {
                height: 28
                spacing: 6

                Label {
                    objectName: "volumeLabel"
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Volume")
                    font.pixelSize: 10
                    color: tk.ink45
                    verticalAlignment: Text.AlignVCenter
                }

                Slider {
                    id: volumeSlider
                    objectName: "volumeSlider"
                    width: 80
                    height: 28
                    from: 0
                    to: 100
                    stepSize: 5
                    padding: 0
                    leftPadding: 4
                    rightPadding: 4
                    topPadding: 0
                    bottomPadding: 0
                    hoverEnabled: true
                    activeFocusOnTab: true
                    Accessible.name: qsTr("Volume")
                    Accessible.role: Accessible.Slider
                    ToolTip.text: qsTr("Volume")
                    ToolTip.visible: volumeSlider.hovered

                    onMoved: if (root.player) root.player.setVolumePercent(Math.round(volumeSlider.value))

                    background: Rectangle {
                        x: volumeSlider.leftPadding
                        y: volumeSlider.topPadding + volumeSlider.availableHeight / 2 - height / 2
                        width: volumeSlider.availableWidth
                        height: 2
                        radius: 1
                        color: tk.ink12

                        Rectangle {
                            x: 0
                            y: 0
                            width: volumeSlider.visualPosition * parent.width
                            height: parent.height
                            radius: 1
                            color: tk.accent
                        }
                    }

                    handle: Rectangle {
                        x: volumeSlider.leftPadding
                           + volumeSlider.visualPosition * (volumeSlider.availableWidth - width)
                        y: volumeSlider.topPadding + volumeSlider.availableHeight / 2 - height / 2
                        width: 8
                        height: 8
                        radius: 4
                        color: tk.ink85
                        border.width: 1
                        border.color: tk.bg
                    }
                }
            }

            Label {
                height: 28
                LayoutMirroring.enabled: false
                text: qsTr("Esc closes")
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 10
                color: tk.ink45
                verticalAlignment: Text.AlignVCenter
            }
        }

        Item {
            id: errorRow
            objectName: "transportErrorRow"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 22
            visible: root.playerError() !== ""

            RowLayout {
                anchors.fill: parent
                spacing: 8

                Label {
                    id: transportError
                    objectName: "transportError"
                    visible: root.playerError() !== ""
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumHeight: 38
                    text: root.playerError()
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    font.pixelSize: 11
                    color: tk.danger
                    verticalAlignment: Text.AlignVCenter
                }

                Item {
                    id: transportErrorDismiss
                    objectName: "transportErrorDismiss"
                    readonly property string text: "×"
                    Layout.preferredWidth: 18
                    Layout.preferredHeight: 18
                    Layout.alignment: Qt.AlignVCenter
                    activeFocusOnTab: true
                    Accessible.name: qsTr("Close")
                    Accessible.role: Accessible.Button

                    Text {
                        anchors.centerIn: parent
                        text: transportErrorDismiss.text
                        font.pixelSize: 12
                        color: errorDismissHover.hovered ? tk.ink100 : tk.ink45
                    }
                    Rectangle {
                        anchors.fill: parent
                        color: "transparent"
                        border.width: 1
                        border.color: tk.accent
                        radius: tk.chipRadius
                        visible: transportErrorDismiss.activeFocus
                    }
                    HoverHandler { id: errorDismissHover }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: if (root.player) root.player.clearError()
                    }
                    Keys.onReturnPressed: function(event) {
                        if (root.player) root.player.clearError()
                        event.accepted = true
                    }
                    Keys.onEnterPressed: function(event) {
                        if (root.player) root.player.clearError()
                        event.accepted = true
                    }
                    Keys.onSpacePressed: function(event) {
                        if (root.player) root.player.clearError()
                        event.accepted = true
                    }
                    Keys.onEscapePressed: function(event) {
                        root.escapeRequested()
                        event.accepted = true
                    }
                }
            }
        }
    }

    Connections {
        target: root.player

        function onTrackUrlChanged() {
            if (root.player)
                trackUrlField.text = root.player.trackUrl
        }

        function onVolumeChanged() {
            if (root.player && Math.round(volumeSlider.value) !== root.player.volume)
                volumeSlider.value = root.player.volume
        }

        function onLoopEnabledChanged() {
            if (root.player)
                loopButton.checked = root.player.loopEnabled
        }
    }
}
