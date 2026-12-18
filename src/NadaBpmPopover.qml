// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects

Rectangle {
    id: root
    objectName: "nadaBpmPopover"

    property int bpm: 92
    property bool pulseRunning: false
    property int currentBeat: 0
    property int highlightMode: 0
    property string modeFullLabel: ""
    property bool rightToLeft: false

    signal adjust(int delta)
    signal pulseToggled()
    signal tapRequested()
    signal modeCycled()
    signal escapeRequested()

    function defaultModeLabel(mode) {
        const lang = translator.language
        if (mode === 0)
            return qsTr("Auto: Stencil + Rhymes")
        if (mode === 1)
            return qsTr("Rhymes only")
        return qsTr("Clean notepad")
    }

    function modeText() {
        return root.modeFullLabel !== "" ? root.modeFullLabel : root.defaultModeLabel(root.highlightMode)
    }

    width: 248
    height: contentColumn.implicitHeight + 26
    implicitHeight: height
    color: "transparent"
    focus: true
    activeFocusOnTab: false
    LayoutMirroring.enabled: root.rightToLeft
    LayoutMirroring.childrenInherit: true
    x: root.rightToLeft ? 20 : Math.max(20, (parent && parent.width > 0 ? parent.width - 268 : 20))
    y: parent && parent.height > 0 ? parent.height - height - 38 : 0
    z: 30

    NadaTokens { id: tk }

    onVisibleChanged: if (visible) Qt.callLater(function() {
        if (root && root.visible)
            bpmPopoverMinus.forceActiveFocus()
    })
    Component.onCompleted: if (visible) Qt.callLater(function() {
        if (root && root.visible)
            bpmPopoverMinus.forceActiveFocus()
    })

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

    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Up) {
            root.adjust(1)
            event.accepted = true
        } else if (event.key === Qt.Key_Down) {
            root.adjust(-1)
            event.accepted = true
        } else if (event.key === Qt.Key_Escape) {
            root.escapeRequested()
            event.accepted = true
        }
    }

    ColumnLayout {
        id: contentColumn
        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        anchors.topMargin: 14
        anchors.bottomMargin: 12
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Item {
                id: bpmPopoverMinus
                objectName: "bpmPopoverMinus"
                Layout.preferredWidth: 22
                Layout.preferredHeight: 22
                Layout.alignment: Qt.AlignVCenter
                activeFocusOnTab: true
                readonly property string text: "−"
                Accessible.name: "−"
                Accessible.role: Accessible.Button

                Text {
                    anchors.centerIn: parent
                    text: "−"
                    font.pixelSize: 13
                    color: minusHover.hovered ? tk.ink100 : tk.ink72
                    Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                }
                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: 1
                    border.color: tk.accent
                    radius: tk.chipRadius
                    visible: bpmPopoverMinus.activeFocus
                }
                HoverHandler { id: minusHover }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.adjust(-1)
                }
                Keys.onReturnPressed: function(event) { root.adjust(-1); event.accepted = true }
                Keys.onEnterPressed: function(event) { root.adjust(-1); event.accepted = true }
                Keys.onSpacePressed: function(event) { root.adjust(-1); event.accepted = true }
            }

            Label {
                objectName: "bpmPopoverValue"
                Layout.minimumWidth: 84
                Layout.alignment: Qt.AlignVCenter
                LayoutMirroring.enabled: false
                text: qsTr("%1 BPM").arg(root.bpm)
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 12
                color: tk.ink100
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }

            Item {
                id: bpmPopoverPlus
                objectName: "bpmPopoverPlus"
                Layout.preferredWidth: 22
                Layout.preferredHeight: 22
                Layout.alignment: Qt.AlignVCenter
                activeFocusOnTab: true
                readonly property string text: "+"
                Accessible.name: "+"
                Accessible.role: Accessible.Button

                Text {
                    anchors.centerIn: parent
                    text: "+"
                    font.pixelSize: 13
                    color: plusHover.hovered ? tk.ink100 : tk.ink72
                    Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                }
                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: 1
                    border.color: tk.accent
                    radius: tk.chipRadius
                    visible: bpmPopoverPlus.activeFocus
                }
                HoverHandler { id: plusHover }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.adjust(1)
                }
                Keys.onReturnPressed: function(event) { root.adjust(1); event.accepted = true }
                Keys.onEnterPressed: function(event) { root.adjust(1); event.accepted = true }
                Keys.onSpacePressed: function(event) { root.adjust(1); event.accepted = true }
            }

            Label {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                LayoutMirroring.enabled: false
                text: "Ctrl+↑↓"
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 10
                color: tk.ink45
                horizontalAlignment: Text.AlignRight
                verticalAlignment: Text.AlignVCenter
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Item {
                id: pulseToggle
                objectName: "pulseToggle"
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: pulseLabel.implicitWidth
                Layout.preferredHeight: 22
                activeFocusOnTab: true
                readonly property string text: qsTr("Pulse")
                Accessible.name: qsTr("Pulse")
                Accessible.role: Accessible.Button

                Label {
                    id: pulseLabel
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Pulse")
                    font.pixelSize: 11
                    color: root.pulseRunning ? tk.ink85 : tk.ink45
                    Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                }
                Rectangle {
                    anchors.left: pulseLabel.left
                    anchors.right: pulseLabel.right
                    anchors.bottom: pulseLabel.bottom
                    anchors.bottomMargin: -2
                    height: 1
                    color: tk.ink85
                    visible: root.pulseRunning
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -3
                    color: "transparent"
                    border.width: 1
                    border.color: tk.accent
                    radius: tk.chipRadius
                    visible: pulseToggle.activeFocus
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.pulseToggled()
                }
                Keys.onReturnPressed: function(event) { root.pulseToggled(); event.accepted = true }
                Keys.onEnterPressed: function(event) { root.pulseToggled(); event.accepted = true }
                Keys.onSpacePressed: function(event) { root.pulseToggled(); event.accepted = true }
            }

            Row {
                objectName: "nadaPopoverDots"
                Layout.alignment: Qt.AlignVCenter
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

            Label {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                LayoutMirroring.enabled: false
                text: "Ctrl+Space"
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 10
                color: tk.ink45
                horizontalAlignment: Text.AlignRight
                verticalAlignment: Text.AlignVCenter
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Item {
                id: tapTempoButton
                objectName: "tapTempoButton"
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: tapLabel.implicitWidth
                Layout.preferredHeight: 22
                activeFocusOnTab: true
                readonly property string text: qsTr("Tap")
                Accessible.name: qsTr("Tap")
                Accessible.role: Accessible.Button

                Label {
                    id: tapLabel
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Tap")
                    font.pixelSize: 11
                    color: tapHover.hovered ? tk.ink100 : tk.ink72
                    Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -3
                    color: "transparent"
                    border.width: 1
                    border.color: tk.accent
                    radius: tk.chipRadius
                    visible: tapTempoButton.activeFocus
                }
                PropertyAnimation {
                    id: tapPulseAnim
                    target: tapLabel
                    property: "opacity"
                    from: 0.35
                    to: 1.0
                    duration: tk.tapPulseMs
                    easing.type: Easing.OutCubic
                }
                function triggerTap() {
                    tapPulseAnim.restart()
                    root.tapRequested()
                }
                HoverHandler { id: tapHover }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: tapTempoButton.triggerTap()
                }
                Keys.onReturnPressed: function(event) { tapTempoButton.triggerTap(); event.accepted = true }
                Keys.onEnterPressed: function(event) { tapTempoButton.triggerTap(); event.accepted = true }
                Keys.onSpacePressed: function(event) { tapTempoButton.triggerTap(); event.accepted = true }
            }

            Label {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                LayoutMirroring.enabled: false
                text: "Ctrl+T"
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 10
                color: tk.ink45
                horizontalAlignment: Text.AlignRight
                verticalAlignment: Text.AlignVCenter
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: tk.ink08
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Label {
                objectName: "bpmHighlightLabel"
                Layout.alignment: Qt.AlignVCenter
                text: qsTr("Highlight")
                font.pixelSize: 9
                font.weight: 600
                font.letterSpacing: 1.7
                font.capitalization: Font.AllUppercase
                color: tk.ink72
                verticalAlignment: Text.AlignVCenter
            }
            Label {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                LayoutMirroring.enabled: false
                text: "Ctrl+H"
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 10
                color: tk.ink45
                horizontalAlignment: Text.AlignRight
                verticalAlignment: Text.AlignVCenter
            }
        }

        Item {
            id: highlightModeButton
            objectName: "highlightModeButton"
            Layout.fillWidth: true
            Layout.preferredHeight: 22
            activeFocusOnTab: true
            readonly property string text: root.modeText()
            Accessible.name: text
            Accessible.role: Accessible.Button

            Label {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width
                text: highlightModeButton.text
                font.pixelSize: 11
                color: modeHover.hovered ? tk.ink100 : tk.ink85
                Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                elide: Text.ElideRight
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: -3
                color: "transparent"
                border.width: 1
                border.color: tk.accent
                radius: tk.chipRadius
                visible: highlightModeButton.activeFocus
            }
            HoverHandler { id: modeHover }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: root.modeCycled()
            }
            Keys.onReturnPressed: function(event) { root.modeCycled(); event.accepted = true }
            Keys.onEnterPressed: function(event) { root.modeCycled(); event.accepted = true }
            Keys.onSpacePressed: function(event) { root.modeCycled(); event.accepted = true }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: tk.ink08
        }

        Label {
            Layout.fillWidth: true
            Layout.topMargin: -2
            LayoutMirroring.enabled: false
            text: qsTr("%1 closes").arg("Ctrl+B") + " · " + qsTr("Esc closes")
            font.family: "JetBrainsMono Nerd Font"
            font.pixelSize: 10
            color: tk.ink45
            wrapMode: Text.NoWrap
            elide: Text.ElideRight
        }
    }
}
