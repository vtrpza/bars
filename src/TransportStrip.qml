import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: root
    objectName: "transportStrip"

    property color surfaceColor: theme.background
    property color elevatedColor: theme.background
    property color borderColor: Qt.alpha(theme.foreground, 0.22)
    property color mutedColor: Qt.alpha(theme.foreground, 0.62)
    property bool rightToLeft: false
    property real dragMs: 0

    readonly property real cornerRadius: Math.min(6, Math.max(2, theme.radius))
    readonly property string monoFont: "JetBrainsMono Nerd Font"

    color: root.surfaceColor
    implicitHeight: stripColumn.implicitHeight + 12
    height: implicitHeight

    LayoutMirroring.enabled: root.rightToLeft
    LayoutMirroring.childrenInherit: true

    signal escapeRequested()

    function formatTime(ms) {
        if (ms < 0)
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
        const state = ytPlayer.playbackState
        if (state === "playing" || state === "paused" || state === "loading")
            ytPlayer.togglePause()
        else
            ytPlayer.playUrl(trackUrlField.text)
    }

    function syncSeekValue() {
        if (seekSlider.pressed)
            return
        const target = Math.min(ytPlayer.positionMs, Math.max(1, ytPlayer.durationMs))
        if (seekSlider.value !== target)
            seekSlider.value = target
    }

    ColumnLayout {
        id: stripColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        anchors.topMargin: 6
        spacing: 4

        RowLayout {
            Layout.fillWidth: true
            spacing: 4

            TextField {
                id: trackUrlField
                objectName: "trackUrlField"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                implicitHeight: 26
                placeholderText: ""
                color: theme.foreground
                selectionColor: theme.accent
                selectedTextColor: theme.accentForeground
                font.pixelSize: 12
                verticalAlignment: TextInput.AlignVCenter
                leftPadding: 8
                rightPadding: 6
                topPadding: 0
                bottomPadding: 0
                selectByMouse: true
                property int elide: Text.ElideRight
                clip: true

                background: Rectangle {
                    radius: root.cornerRadius
                    color: root.elevatedColor
                    border.width: 1
                    border.color: trackUrlField.activeFocus ? theme.accent : root.borderColor

                    Label {
                        objectName: "trackUrlPlaceholder"
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        visible: trackUrlField.text === ""
                        text: qsTr("Paste a YouTube link")
                        color: root.mutedColor
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                        enabled: false
                    }
                }

                Component.onCompleted: trackUrlField.text = ytPlayer.trackUrl

                onAccepted: {
                    ytPlayer.playUrl(trackUrlField.text)
                    root.escapeRequested()
                }

                Keys.onEscapePressed: function(event) {
                    root.escapeRequested()
                    event.accepted = true
                }
            }

            ToolButton {
                id: trackUrlClearButton
                objectName: "trackUrlClearButton"
                visible: trackUrlField.text !== ""
                text: "×"
                implicitWidth: 22
                implicitHeight: 22
                padding: 0
                font.pixelSize: 13
                Material.roundedScale: root.cornerRadius
                focusPolicy: Qt.NoFocus
                Layout.alignment: Qt.AlignVCenter
                onClicked: {
                    const hadTrack = ytPlayer.trackUrl !== ""
                    trackUrlField.text = ""
                    if (hadTrack)
                        ytPlayer.playUrl("")
                }
            }
        }

        Flow {
            id: controlsFlow
            Layout.fillWidth: true
            spacing: 6

            Button {
                id: playPauseButton
                objectName: "playPauseButton"
                readonly property bool active: ytPlayer.playbackState === "playing"
                                                || ytPlayer.playbackState === "paused"
                                                || ytPlayer.playbackState === "loading"
                text: ytPlayer.playbackState === "playing"
                      ? qsTr("Pause")
                      : (ytPlayer.playbackState === "loading" ? qsTr("Cancel") : qsTr("Play"))
                implicitHeight: 26
                implicitWidth: Math.max(58, playLabel.implicitWidth + 20)
                padding: 0
                font.pixelSize: 11
                font.bold: playPauseButton.active
                Material.roundedScale: root.cornerRadius
                focusPolicy: Qt.NoFocus
                onClicked: root.togglePlayback()

                contentItem: Label {
                    id: playLabel
                    text: playPauseButton.text
                    font: playPauseButton.font
                    color: playPauseButton.active ? theme.accentForeground : theme.foreground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }

                background: Rectangle {
                    radius: root.cornerRadius
                    color: playPauseButton.active
                           ? theme.accent
                           : (playPauseButton.hovered
                              ? Qt.alpha(theme.accent, 0.14)
                              : root.elevatedColor)
                    border.width: 1
                    border.color: playPauseButton.active ? theme.accent : root.borderColor
                }
            }

            ToolButton {
                id: loopButton
                objectName: "loopButton"
                text: qsTr("Loop")
                checkable: true
                checked: false
                implicitHeight: 26
                implicitWidth: Math.max(46, loopLabel.implicitWidth + 18)
                padding: 0
                font.pixelSize: 11
                font.bold: loopButton.checked
                Material.roundedScale: root.cornerRadius
                focusPolicy: Qt.NoFocus

                contentItem: Label {
                    id: loopLabel
                    text: loopButton.text
                    font: loopButton.font
                    color: loopButton.checked ? theme.accent : theme.foreground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }

                background: Rectangle {
                    radius: root.cornerRadius
                    color: loopButton.checked
                           ? Qt.alpha(theme.accent, 0.22)
                           : (loopButton.hovered
                              ? Qt.alpha(theme.accent, 0.14)
                              : root.elevatedColor)
                    border.width: 1
                    border.color: loopButton.checked ? theme.accent : root.borderColor
                }

                Component.onCompleted: loopButton.checked = ytPlayer.loopEnabled
                onClicked: ytPlayer.setLoopEnabled(loopButton.checked)
            }

            RowLayout {
                spacing: 4
                Layout.alignment: Qt.AlignVCenter

                Label {
                    objectName: "volumeLabel"
                    text: qsTr("Volume")
                    font.pixelSize: 10
                    color: root.mutedColor
                    verticalAlignment: Text.AlignVCenter
                    Layout.alignment: Qt.AlignVCenter
                }

                Slider {
                    id: volumeSlider
                    objectName: "volumeSlider"
                    implicitWidth: 80
                    implicitHeight: 24
                    from: 0
                    to: 100
                    stepSize: 1
                    padding: 0
                    hoverEnabled: true
                    Accessible.name: qsTr("Volume")
                    ToolTip.text: qsTr("Volume")
                    ToolTip.visible: volumeSlider.hovered

                    onMoved: ytPlayer.setVolumePercent(Math.round(volumeSlider.value))
                    Component.onCompleted: volumeSlider.value = ytPlayer.volume

                    background: Rectangle {
                        x: volumeSlider.leftPadding
                        y: volumeSlider.topPadding + volumeSlider.availableHeight / 2 - height / 2
                        implicitWidth: 100
                        implicitHeight: 4
                        width: volumeSlider.availableWidth
                        height: implicitHeight
                        radius: 2
                        color: Qt.alpha(theme.foreground, 0.16)

                        Rectangle {
                            width: volumeSlider.visualPosition * parent.width
                            height: parent.height
                            radius: 2
                            color: theme.accent
                        }
                    }

                    handle: Rectangle {
                        x: volumeSlider.leftPadding
                           + volumeSlider.visualPosition * (volumeSlider.availableWidth - width)
                        y: volumeSlider.topPadding + volumeSlider.availableHeight / 2 - height / 2
                        implicitWidth: 12
                        implicitHeight: 12
                        width: 12
                        height: 12
                        radius: 6
                        color: theme.accent
                        border.width: 1
                        border.color: root.surfaceColor
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Slider {
                id: seekSlider
                objectName: "seekSlider"
                Layout.fillWidth: true
                Layout.minimumWidth: 56
                Layout.preferredHeight: 24
                from: 0
                to: Math.max(1, ytPlayer.durationMs)
                enabled: ytPlayer.durationMs > 0
                         && (ytPlayer.playbackState === "playing"
                             || ytPlayer.playbackState === "paused")
                value: seekSlider.pressed ? root.dragMs : Math.min(ytPlayer.positionMs, seekSlider.to)
                padding: 0
                hoverEnabled: true

                onPressedChanged: {
                    if (seekSlider.pressed)
                        root.dragMs = ytPlayer.positionMs
                    else
                        ytPlayer.seekToMs(Math.round(root.dragMs))
                }
                onMoved: root.dragMs = seekSlider.value

                background: Rectangle {
                    x: seekSlider.leftPadding
                    y: seekSlider.topPadding + seekSlider.availableHeight / 2 - height / 2
                    implicitWidth: 100
                    implicitHeight: 4
                    width: seekSlider.availableWidth
                    height: implicitHeight
                    radius: 2
                    color: Qt.alpha(theme.foreground, 0.16)

                    Rectangle {
                        width: seekSlider.visualPosition * parent.width
                        height: parent.height
                        radius: 2
                        color: seekSlider.enabled ? theme.accent : Qt.alpha(root.mutedColor, 0.5)
                    }
                }

                handle: Rectangle {
                    x: seekSlider.leftPadding
                       + seekSlider.visualPosition * (seekSlider.availableWidth - width)
                    y: seekSlider.topPadding + seekSlider.availableHeight / 2 - height / 2
                    implicitWidth: 12
                    implicitHeight: 12
                    width: 12
                    height: 12
                    radius: 6
                    color: seekSlider.enabled ? theme.accent : root.mutedColor
                    border.width: 1
                    border.color: root.surfaceColor
                }
            }

            RowLayout {
                spacing: 3
                Layout.alignment: Qt.AlignVCenter
                LayoutMirroring.enabled: false

                Label {
                    id: positionLabel
                    objectName: "positionLabel"
                    text: root.formatTime(seekSlider.pressed ? root.dragMs : ytPlayer.positionMs)
                    font.family: root.monoFont
                    font.pixelSize: 11
                    color: theme.foreground
                }

                Label {
                    objectName: "timeSeparator"
                    text: "/"
                    font.family: root.monoFont
                    font.pixelSize: 11
                    color: root.mutedColor
                }

                Label {
                    id: durationLabel
                    objectName: "durationLabel"
                    text: root.formatTime(ytPlayer.durationMs)
                    font.family: root.monoFont
                    font.pixelSize: 11
                    color: root.mutedColor
                }
            }
        }

        RowLayout {
            objectName: "transportErrorRow"
            visible: ytPlayer.playerError !== ""
            Layout.fillWidth: true
            spacing: 4

            Label {
                id: transportError
                objectName: "transportError"
                visible: ytPlayer.playerError !== ""
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: ytPlayer.playerError
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                font.pixelSize: 11
                color: theme.colors.red || "#f7768e"
            }

            ToolButton {
                id: transportErrorDismiss
                objectName: "transportErrorDismiss"
                text: "×"
                implicitWidth: 22
                implicitHeight: 22
                padding: 0
                font.pixelSize: 13
                focusPolicy: Qt.NoFocus
                onClicked: ytPlayer.clearError()
            }
        }
    }

    Connections {
        target: ytPlayer

        function onTrackUrlChanged() {
            trackUrlField.text = ytPlayer.trackUrl
        }

        function onVolumeChanged() {
            if (Math.round(volumeSlider.value) !== ytPlayer.volume)
                volumeSlider.value = ytPlayer.volume
        }

        function onLoopEnabledChanged() {
            loopButton.checked = ytPlayer.loopEnabled
        }

        function onPositionChanged() {
            root.syncSeekValue()
        }

        function onDurationChanged() {
            root.syncSeekValue()
        }
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: root.borderColor
    }
}
