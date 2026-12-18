// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    objectName: "nadaStatusLine"

    property string fileName: ""
    property bool dirty: false
    property bool hasPlan: false
    property string sectionLabel: ""
    property string sectionCount: ""
    property int excessBars: 0
    property string lineCol: ""
    property var planModel: []
    property string planTitle: ""
    property string bpmText: ""
    property string modeText: ""
    property bool showMode: false
    property string playbackState: "idle"
    property bool hasTrack: false
    property string positionText: "0:00"
    property string durationText: "--:--"
    property real seekRatio: 0
    property bool seekEnabled: false
    property bool pulseRunning: false
    property int currentBeat: 0
    property string planErrorText: ""
    property string playerErrorText: ""
    property bool savedFlash: false

    signal seekPressed(real ratio)
    signal seekMoved(real ratio)
    signal seekReleased(real ratio)
    signal playClicked()
    signal timeClicked()
    signal bpmClicked()
    signal modeClicked()
    signal planClicked()
    signal clearPlanError()
    signal clearPlayerError()

    readonly property bool trackVisible: root.hasTrack || root.playerErrorText !== ""
    readonly property bool mirrored: LayoutMirroring.enabled
    // Keep the error label's max width independent of the left row's own width
    // so Layout doesn't re-enter polish recursively at narrow widths.
    readonly property real errorMaxWidth: Math.min(560, Math.max(120, root.width - 560))
    readonly property real effectiveSeekRatio: root.playerErrorText !== ""
                                                     ? 0
                                                     : Math.max(0, Math.min(1, root.seekRatio))
    property real pressedSeekRatio: 0
    property real savedOpacity: 0

    width: parent && parent.width > 0 ? parent.width : 1200
    height: 30
    implicitHeight: 30
    color: tk.bg
    z: 20
    clip: true

    NadaTokens { id: tk }

    onSavedFlashChanged: {
        if (root.savedFlash) {
            savedFade.stop()
            root.savedOpacity = 1
        } else if (root.savedOpacity > 0) {
            savedFade.restart()
        }
    }

    NumberAnimation {
        id: savedFade
        target: root
        property: "savedOpacity"
        to: 0
        duration: tk.savedFadeMs
        easing.type: Easing.Linear
    }

    function segmentWeight(entry) {
        const bars = Number(entry && entry.targetBars) || 0
        return bars > 0 ? bars : 1.6
    }

    function planTotalWeight() {
        let total = 0
        const entries = root.planModel || []
        for (let i = 0; i < entries.length; ++i)
            total += root.segmentWeight(entries[i])
        return total
    }

    function hairlineTooltip() {
        let filled = 0
        let target = 0
        const entries = root.planModel || []
        for (let i = 0; i < entries.length; ++i) {
            const row = entries[i] || {}
            filled += Number(row.filledBars) || 0
            target += Number(row.targetBars) || 0
        }
        const bars = qsTr("%1/%2 bars").arg(filled).arg(target)
        return (root.planTitle !== "" ? root.planTitle : qsTr("Song progress")) + " · " + bars
    }

    function countLabel() {
        const raw = String(root.sectionCount || "")
        if (raw === "")
            return ""
        const parts = raw.split("/")
        if (parts.length === 2
                && parts[0].trim() !== "" && parts[1].trim() !== ""
                && !isNaN(Number(parts[0].trim())) && !isNaN(Number(parts[1].trim()))) {
            return qsTr("%1/%2 bars").arg(parts[0].trim()).arg(parts[1].trim())
        }
        return raw
    }

    // Top edge rule / seek track.
    Rectangle {
        id: topRule
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: root.trackVisible ? 2 : 1
        radius: root.trackVisible ? 1 : 0
        color: root.trackVisible ? tk.ink12 : tk.ink10

        Rectangle {
            x: root.mirrored ? parent.width - width : 0
            y: 0
            height: parent.height
            width: parent.width * (seekMouse.pressed ? root.pressedSeekRatio : root.effectiveSeekRatio)
            radius: root.trackVisible ? 1 : 0
            color: tk.accent
            visible: root.trackVisible
        }

    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 20
        anchors.rightMargin: 20
        spacing: 9
        // Keep hit targets above the full-width seek band so its 12 px top
        // overlay never swallows clicks inside the controls' own hit areas.
        z: 6

        RowLayout {
            id: leftRow
            Layout.alignment: Qt.AlignVCenter
            spacing: 9

            Item {
                id: hairline
                objectName: "nadaPlanHairline"
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: 56
                implicitHeight: 2
                visible: root.hasPlan && root.planErrorText === ""
                         && root.planModel && root.planModel.length > 0
                Accessible.name: qsTr("Song progress")
                Accessible.role: Accessible.Slider

                Row {
                    anchors.fill: parent
                    spacing: 2

                    Repeater {
                        model: root.planModel
                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            readonly property real weight: root.segmentWeight(modelData)
                            readonly property real total: Math.max(0.001, root.planTotalWeight())
                            readonly property int count: root.planModel ? root.planModel.length : 0
                            readonly property real share: Math.max(1,
                                (56 - 2 * Math.max(0, count - 1)) * weight / total)
                            readonly property bool active: modelData && modelData.active === true
                            readonly property int targetBars: Number(modelData && modelData.targetBars) || 0
                            readonly property int filledBars: Number(modelData && modelData.filledBars) || 0
                            readonly property bool done: !active && targetBars > 0 && filledBars >= targetBars
                            readonly property real fraction: targetBars > 0
                                                             ? Math.max(0, Math.min(1, filledBars / targetBars))
                                                             : 0

                            width: share
                            height: 2
                            radius: 1
                            color: done ? tk.ink30 : tk.ink12

                            Rectangle {
                                x: root.mirrored ? parent.width - width : 0
                                y: 0
                                height: parent.height
                                width: parent.width * parent.fraction
                                radius: 1
                                color: tk.accent
                                visible: parent.active
                            }
                        }
                    }
                }

                MouseArea {
                    id: hairMouse
                    x: 0
                    y: -10
                    width: parent.width
                    height: 22
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.planClicked()
                }

                ToolTip.visible: hairMouse.containsMouse
                ToolTip.text: root.hairlineTooltip()
            }

            Rectangle {
                objectName: "nadaPlanSeparator"
                Layout.preferredWidth: 2
                Layout.preferredHeight: 2
                radius: 1
                color: tk.ink30
                visible: hairline.visible
            }

            Label {
                objectName: "nadaFileName"
                Layout.alignment: Qt.AlignVCenter
                Layout.maximumWidth: root.width < 900 ? 120 : 180
                text: (root.fileName !== "" ? root.fileName : qsTr("Untitled"))
                      + (root.dirty ? " ●" : "")
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 10
                color: tk.ink72
                elide: Text.ElideMiddle
                verticalAlignment: Text.AlignVCenter
            }

            Rectangle {
                objectName: "nadaErrorSeparator"
                Layout.preferredWidth: 2
                Layout.preferredHeight: 2
                radius: 1
                color: tk.ink30
                visible: root.planErrorText !== ""
            }

            Label {
                objectName: "errorText"
                Layout.alignment: Qt.AlignVCenter
                Layout.maximumWidth: root.errorMaxWidth
                visible: root.planErrorText !== ""
                text: root.planErrorText !== "" ? "! " + root.planErrorText : ""
                font.pixelSize: 11
                color: tk.danger
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
                ToolTip.text: root.planErrorText
                ToolTip.visible: errorHover.hovered

                HoverHandler { id: errorHover }
            }

            Label {
                objectName: "errorDismissButton"
                Layout.alignment: Qt.AlignVCenter
                Layout.minimumWidth: 22
                Layout.preferredWidth: 22
                Layout.minimumHeight: 22
                Layout.preferredHeight: 22
                visible: root.planErrorText !== ""
                text: "×"
                font.pixelSize: 12
                color: dismissPlanHover.hovered ? tk.ink100 : tk.ink45
                Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                Accessible.name: qsTr("Close")
                Accessible.role: Accessible.Button

                HoverHandler { id: dismissPlanHover }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.clearPlanError()
                }
            }

            Rectangle {
                objectName: "nadaSectionSeparator"
                Layout.preferredWidth: 2
                Layout.preferredHeight: 2
                radius: 1
                color: tk.ink30
                visible: sectionLabel.visible
            }

            Label {
                id: sectionLabel
                objectName: "nadaSection"
                Layout.alignment: Qt.AlignVCenter
                Layout.maximumWidth: root.width < 900 ? 110 : 160
                Layout.minimumWidth: 22
                Layout.preferredWidth: Math.min(root.width < 900 ? 110 : 160,
                                                Math.max(implicitWidth, 22))
                Layout.minimumHeight: 22
                Layout.preferredHeight: 22
                visible: root.hasPlan && root.planErrorText === "" && root.sectionLabel !== ""
                text: root.sectionLabel
                font.pixelSize: 11
                color: tk.ink85
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
                Accessible.name: text
                Accessible.role: Accessible.Button

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.planClicked()
                }
            }

            Rectangle {
                objectName: "nadaCountSeparator"
                Layout.preferredWidth: 2
                Layout.preferredHeight: 2
                radius: 1
                color: tk.ink30
                visible: sectionCountRoot.visible
            }

            Item {
                id: sectionCountRoot
                objectName: "nadaSectionCount"
                Layout.alignment: Qt.AlignVCenter
                LayoutMirroring.enabled: false
                visible: root.hasPlan && root.planErrorText === ""
                implicitWidth: sectionCountRow.implicitWidth
                implicitHeight: 22
                readonly property string text: root.countLabel()
                                                + (root.excessBars > 0 ? " +" + root.excessBars : "")

                Row {
                    id: sectionCountRow
                    anchors.verticalCenter: parent.verticalCenter
                    LayoutMirroring.enabled: false
                    spacing: 4

                    Label {
                        text: root.countLabel()
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 10
                        color: tk.ink72
                        verticalAlignment: Text.AlignVCenter
                    }
                    Label {
                        visible: root.excessBars > 0
                        text: root.excessBars > 0 ? qsTr("+%1").arg(root.excessBars) : ""
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 10
                        font.weight: 600
                        color: tk.ink100
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }

        Item { Layout.fillWidth: true }

        RowLayout {
            id: rightRow
            Layout.alignment: Qt.AlignVCenter
            spacing: 9

            Label {
                objectName: "nadaLnCol"
                Layout.alignment: Qt.AlignVCenter
                LayoutMirroring.enabled: false
                visible: root.lineCol !== ""
                text: root.lineCol
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 10
                color: tk.ink72
                verticalAlignment: Text.AlignVCenter
            }

            Rectangle {
                Layout.preferredWidth: 2
                Layout.preferredHeight: 2
                radius: 1
                color: tk.ink30
                visible: root.pulseRunning || root.bpmText !== ""
            }

            RowLayout {
                Layout.alignment: Qt.AlignVCenter
                spacing: 7

                Row {
                    objectName: "nadaPulseDots"
                    Layout.alignment: Qt.AlignVCenter
                    visible: root.pulseRunning
                    spacing: 3
                    Accessible.ignored: true

                    Repeater {
                        model: 4
                        delegate: Rectangle {
                            required property int index
                            width: 3
                            height: 3
                            radius: 1.5
                            color: index === root.currentBeat
                                   ? (index === 2 ? tk.accent : tk.ink100)
                                   : tk.ink30
                        }
                    }
                }

                Item {
                    id: bpmChip
                    objectName: "nadaBpmChip"
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredWidth: bpmLabel.implicitWidth + 8
                    Layout.preferredHeight: 24
                    Layout.minimumHeight: 24
                    visible: root.bpmText !== ""
                    implicitWidth: bpmLabel.implicitWidth + 8
                    implicitHeight: 24
                    readonly property string text: root.bpmText
                    Accessible.name: qsTr("Adjust BPM")
                    Accessible.role: Accessible.Button
                    ToolTip.text: qsTr("Open BPM controls")
                    ToolTip.visible: bpmHover.hovered

                    HoverHandler { id: bpmHover }

                    Label {
                        id: bpmLabel
                        anchors.centerIn: parent
                        text: root.bpmText
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 10
                        color: bpmHover.hovered ? tk.ink100 : tk.ink72
                        Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                        LayoutMirroring.enabled: false
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.bpmClicked()
                    }
                }
            }

            Rectangle {
                Layout.preferredWidth: 2
                Layout.preferredHeight: 2
                radius: 1
                color: tk.ink30
                visible: modeSegment.visible
            }

            Label {
                id: modeSegment
                objectName: "nadaModeSegment"
                Layout.alignment: Qt.AlignVCenter
                Layout.minimumWidth: 22
                Layout.preferredWidth: Math.max(implicitWidth, 22)
                Layout.minimumHeight: 22
                Layout.preferredHeight: 22
                visible: root.showMode && root.modeText !== ""
                text: root.modeText
                font.pixelSize: 10
                color: tk.ink45
                verticalAlignment: Text.AlignVCenter
                Accessible.name: text
                Accessible.role: Accessible.Button

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.modeClicked()
                }
            }

            Rectangle {
                Layout.preferredWidth: 2
                Layout.preferredHeight: 2
                radius: 1
                color: tk.ink30
                visible: root.trackVisible
            }

            Item {
                id: playState
                objectName: "nadaPlayState"
                Layout.alignment: Qt.AlignVCenter
                visible: root.trackVisible
                implicitWidth: 22
                implicitHeight: 22
                readonly property color glyphColor: root.playbackState === "playing"
                                                    ? tk.accent
                                                    : (root.playbackState === "paused" || root.playbackState === "error"
                                                       ? tk.ink85 : (root.playbackState === "loading"
                                                                     ? tk.ink85 : tk.ink72))
                Accessible.name: root.playbackState === "playing"
                                 ? qsTr("Pause")
                                 : (root.playbackState === "loading" ? qsTr("Cancel") : qsTr("Play"))
                Accessible.role: Accessible.Button

                Text {
                    anchors.centerIn: parent
                    visible: root.playbackState !== "playing" && root.playbackState !== "loading"
                    text: "▶"
                    font.pixelSize: 9
                    color: playState.glyphColor
                }

                Row {
                    anchors.centerIn: parent
                    visible: root.playbackState === "playing"
                    spacing: 3
                    Rectangle {
                        width: 2
                        height: 10
                        radius: 0.5
                        color: playState.glyphColor
                    }
                    Rectangle {
                        width: 2
                        height: 10
                        radius: 0.5
                        color: playState.glyphColor
                    }
                }

                Row {
                    anchors.centerIn: parent
                    visible: root.playbackState === "loading"
                    spacing: 3
                    Repeater {
                        model: 3
                        delegate: Rectangle {
                            width: 2
                            height: 2
                            radius: 1
                            color: tk.ink85
                        }
                    }
                }

                PropertyAnimation {
                    id: playPulseAnim
                    target: playState
                    property: "opacity"
                    from: 0.35
                    to: 1.0
                    duration: tk.tapPulseMs
                    easing.type: Easing.OutCubic
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        playPulseAnim.restart()
                        root.playClicked()
                    }
                }
            }

            Item {
                id: timeRoot
                objectName: "nadaTime"
                Layout.alignment: Qt.AlignVCenter
                LayoutMirroring.enabled: false
                visible: root.trackVisible && root.playerErrorText === ""
                implicitWidth: timeRow.implicitWidth
                implicitHeight: 22
                readonly property string text: root.positionText + " / " + root.durationText
                Accessible.name: qsTr("Open transport")
                Accessible.role: Accessible.Button

                Row {
                    id: timeRow
                    anchors.verticalCenter: parent.verticalCenter
                    LayoutMirroring.enabled: false
                    spacing: 4

                    Label {
                        text: root.positionText
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 10
                        color: tk.ink85
                        verticalAlignment: Text.AlignVCenter
                    }
                    Label {
                        text: "/"
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 10
                        color: tk.ink45
                        verticalAlignment: Text.AlignVCenter
                    }
                    Label {
                        text: root.durationText
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 10
                        color: tk.ink45
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.timeClicked()
                }
            }

            Item {
                id: transportErrorRoot
                objectName: "nadaTransportError"
                Layout.alignment: Qt.AlignVCenter
                visible: root.trackVisible && root.playerErrorText !== ""
                readonly property real maxTextWidth: Math.max(120,
                    Math.min(320, root.width - leftRow.width - 300))
                readonly property string text: "! " + root.playerErrorText
                implicitWidth: transportErrorRow.implicitWidth
                implicitHeight: 22

                Row {
                    id: transportErrorRow
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4

                    Label {
                        width: Math.min(implicitWidth, transportErrorRoot.maxTextWidth)
                        text: "! " + root.playerErrorText
                        font.pixelSize: 11
                        color: tk.danger
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.timeClicked()
                        }
                    }

                    Label {
                        objectName: "nadaTransportErrorDismiss"
                        text: "×"
                        font.pixelSize: 12
                        color: transportDismissHover.hovered ? tk.ink100 : tk.ink45
                        Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                        width: 18
                        height: 18
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        Accessible.name: qsTr("Close")
                        Accessible.role: Accessible.Button

                        HoverHandler { id: transportDismissHover }

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.clearPlayerError()
                        }
                    }
                }
            }

            Rectangle {
                objectName: "nadaSavedSeparator"
                Layout.preferredWidth: 2
                Layout.preferredHeight: 2
                radius: 1
                color: tk.ink30
                visible: root.savedOpacity > 0
                opacity: root.savedOpacity
            }

            Label {
                objectName: "nadaSavedFlash"
                Layout.alignment: Qt.AlignVCenter
                visible: root.savedOpacity > 0
                opacity: root.savedOpacity
                text: qsTr("Saved")
                font.pixelSize: 10
                font.weight: 600
                color: tk.ink85
                verticalAlignment: Text.AlignVCenter
            }
        }
    }

    MouseArea {
        id: seekMouse
        x: 0
        y: 0
        width: parent.width
        height: 12
        z: 5
        visible: root.trackVisible
        enabled: root.seekEnabled
        acceptedButtons: Qt.LeftButton
        cursorShape: root.seekEnabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        Accessible.name: qsTr("Track position")
        Accessible.role: Accessible.Slider

        function ratioAt(mouseX) {
            if (width <= 0)
                return 0
            if (root.mirrored)
                return Math.max(0, Math.min(1, (width - mouseX) / width))
            return Math.max(0, Math.min(1, mouseX / width))
        }
        onPressed: function(mouse) {
            const ratio = ratioAt(mouse.x)
            root.pressedSeekRatio = ratio
            root.seekPressed(ratio)
        }
        onPositionChanged: function(mouse) {
            if (!pressed)
                return
            const ratio = ratioAt(mouse.x)
            root.pressedSeekRatio = ratio
            root.seekMoved(ratio)
        }
        onReleased: function(mouse) {
            const ratio = ratioAt(mouse.x)
            root.pressedSeekRatio = ratio
            root.seekReleased(ratio)
        }
    }
}
