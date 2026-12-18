// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects

Rectangle {
    id: root
    objectName: "help"

    signal escapeRequested()

    function rows() {
        const language = translator.language
        const list = [
            { group: qsTr("File"), keys: "", action: "" },
            { keys: "Ctrl+O / Ctrl+S", action: qsTr("Open / Save file") },
            { keys: "Ctrl+Shift+S", action: qsTr("Save As") },
            { keys: "Ctrl+N", action: qsTr("New lyric sheet") },
            { keys: "Ctrl+Q", action: qsTr("Quit") },
            { group: qsTr("Editing"), keys: "", action: "" },
            { keys: "Ctrl++ / − / 0", action: qsTr("Zoom text") },
            { keys: "Alt+Z", action: qsTr("Toggle word wrap") },
            { group: qsTr("Structure"), keys: "", action: "" },
            { keys: "Ctrl+P", action: qsTr("Load a structure plan (.bars.json)") },
            { keys: "Ctrl+M", action: qsTr("Open or close the song map") },
            { group: qsTr("Playback"), keys: "", action: "" },
            { keys: "Ctrl+L", action: qsTr("Open the transport and focus the track URL field") },
            { keys: "Ctrl+Shift+Space", action: qsTr("Play or pause the track") },
            { group: qsTr("Rhythm"), keys: "", action: "" },
            { keys: "Ctrl+B", action: qsTr("Open BPM controls") },
            { keys: "Ctrl+T", action: qsTr("Tap tempo BPM") },
            { keys: "Ctrl+Up / Down", action: qsTr("Adjust BPM") },
            { keys: "Ctrl+Space", action: qsTr("Start or stop the visual BPM pulse") },
            { keys: "Ctrl+H", action: qsTr("Cycle highlight mode (Auto / Rhymes / Clean)") },
            { group: qsTr("Panes"), keys: "", action: "" },
            { keys: "Ctrl+D", action: qsTr("Open or close the stencil") },
            { keys: "Ctrl+Shift+D", action: qsTr("Pin current file as stencil & trace over") },
            { keys: "Ctrl+R", action: qsTr("Open or close the inspector") },
            { keys: "Esc", action: qsTr("Close panels and return to the editor") },
            { keys: "F1 / Ctrl+?", action: qsTr("Open or close the shortcuts") }
        ]
        for (let i = 0; i < list.length; ++i) {
            list[i].key = list[i].keys
            if (list[i].group !== undefined)
                list[i].label = list[i].group
        }
        return list
    }

    readonly property var rowModel: root.rows()
    readonly property real viewportHeight: root.parent && root.parent.height > 0 ? root.parent.height : 800

    function scrollBody(delta) {
        const maxY = Math.max(0, bodyFlick.contentHeight - bodyFlick.height)
        bodyFlick.contentY = Math.max(0, Math.min(maxY, bodyFlick.contentY + delta))
    }

    function handleOverlayKey(event) {
        if (event.key === Qt.Key_Escape || event.key === Qt.Key_F1) {
            root.escapeRequested()
            return true
        }
        if (event.key === Qt.Key_Question && (event.modifiers & Qt.ControlModifier) !== 0) {
            root.escapeRequested()
            return true
        }
        if (event.key === Qt.Key_Up) {
            root.scrollBody(-48)
            return true
        }
        if (event.key === Qt.Key_Down) {
            root.scrollBody(48)
            return true
        }
        if (event.key === Qt.Key_PageUp) {
            root.scrollBody(-bodyFlick.height * 0.8)
            return true
        }
        if (event.key === Qt.Key_PageDown) {
            root.scrollBody(bodyFlick.height * 0.8)
            return true
        }
        if (event.key === Qt.Key_Home) {
            root.scrollBody(-bodyFlick.contentHeight)
            return true
        }
        if (event.key === Qt.Key_End) {
            root.scrollBody(bodyFlick.contentHeight)
            return true
        }
        return false
    }

    width: Math.min(640, (root.parent && root.parent.width > 0 ? root.parent.width : 760) - 64)
    height: contentLayout.implicitHeight + 38
    implicitHeight: height
    color: "transparent"
    focus: true
    activeFocusOnTab: true
    z: 50

    NadaTokens { id: tk }

    onVisibleChanged: if (visible) Qt.callLater(function() {
        if (root && root.visible)
            root.forceActiveFocus()
    })
    Component.onCompleted: if (visible) Qt.callLater(function() {
        if (root && root.visible)
            root.forceActiveFocus()
    })

    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
            helpClose.forceActiveFocus()
            event.accepted = true
            return
        }
        if (root.handleOverlayKey(event))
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

    ColumnLayout {
        id: contentLayout
        anchors.fill: parent
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.topMargin: 20
        anchors.bottomMargin: 18
        spacing: 14

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 22
            spacing: 10

            Label {
                Layout.alignment: Qt.AlignVCenter
                text: qsTr("Shortcuts")
                font.pixelSize: 9
                font.weight: 600
                font.letterSpacing: 1.7
                font.capitalization: Font.AllUppercase
                color: tk.ink72
                verticalAlignment: Text.AlignVCenter
            }

            Label {
                Layout.alignment: Qt.AlignVCenter
                text: qsTr("Esc closes")
                font.family: "JetBrainsMono Nerd Font"
                font.pixelSize: 10
                color: tk.ink45
                verticalAlignment: Text.AlignVCenter
            }

            Item { Layout.fillWidth: true }

            Item {
                id: helpClose
                objectName: "helpClose"
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: 22
                Layout.preferredHeight: 22
                activeFocusOnTab: true
                Accessible.name: qsTr("Close")
                Accessible.role: Accessible.Button

                Text {
                    anchors.centerIn: parent
                    text: "×"
                    font.pixelSize: 14
                    color: helpCloseHover.hovered ? tk.ink100 : tk.ink45
                    Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                }
                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: 1
                    border.color: tk.accent
                    radius: tk.chipRadius
                    visible: helpClose.activeFocus
                }
                HoverHandler { id: helpCloseHover }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.escapeRequested()
                }
                Keys.onPressed: function(event) {
                    if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                        root.forceActiveFocus()
                        event.accepted = true
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                               || event.key === Qt.Key_Space) {
                        root.escapeRequested()
                        event.accepted = true
                    } else if (root.handleOverlayKey(event)) {
                        event.accepted = true
                    }
                }
            }
        }

        Flickable {
            id: bodyFlick
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(bodyColumn.implicitHeight,
                                             Math.max(120, root.viewportHeight - 180))
            clip: true
            contentWidth: width
            contentHeight: bodyColumn.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            Column {
                id: bodyColumn
                width: bodyFlick.width
                spacing: 0

                Row {
                    id: columnsRow
                    width: parent.width
                    spacing: 32

                    Column {
                        id: leftColumn
                        width: (columnsRow.width - 32) / 2
                        spacing: 0

                        Repeater {
                            model: root.rowModel.slice(0, 14)
                            delegate: Item {
                                id: leftRow
                                required property var modelData
                                readonly property bool isGroup: modelData
                                                                && modelData.group !== undefined
                                                                && modelData.group !== ""
                                width: leftColumn.width
                                height: isGroup ? 25 : Math.max(25, leftAction.implicitHeight + 4)

                                Label {
                                    visible: leftRow.isGroup
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: leftRow.isGroup ? (leftRow.modelData.group || "") : ""
                                    font.pixelSize: 9
                                    font.weight: 600
                                    font.letterSpacing: 1.7
                                    font.capitalization: Font.AllUppercase
                                    color: tk.ink72
                                    elide: Text.ElideRight
                                }

                                RowLayout {
                                    visible: !leftRow.isGroup
                                    anchors.fill: parent
                                    spacing: 10

                                    Label {
                                        Layout.preferredWidth: 124
                                        Layout.alignment: Qt.AlignTop
                                        LayoutMirroring.enabled: false
                                        text: leftRow.isGroup ? "" : (leftRow.modelData.keys || "")
                                        font.family: "JetBrainsMono Nerd Font"
                                        font.pixelSize: 11
                                        font.letterSpacing: 0.22
                                        color: tk.ink85
                                        elide: Text.ElideRight
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                    Label {
                                        id: leftAction
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        Layout.alignment: Qt.AlignVCenter
                                        text: leftRow.isGroup ? "" : (leftRow.modelData.action || "")
                                        font.pixelSize: 11
                                        color: tk.ink72
                                        wrapMode: Text.Wrap
                                        lineHeight: 1.35
                                        lineHeightMode: Text.ProportionalHeight
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                            }
                        }
                    }

                    Column {
                        id: rightColumn
                        width: (columnsRow.width - 32) / 2
                        spacing: 0

                        Repeater {
                            model: root.rowModel.slice(14)
                            delegate: Item {
                                id: rightRow
                                required property var modelData
                                readonly property bool isGroup: modelData
                                                                && modelData.group !== undefined
                                                                && modelData.group !== ""
                                width: rightColumn.width
                                height: isGroup ? 25 : Math.max(25, rightAction.implicitHeight + 4)

                                Label {
                                    visible: rightRow.isGroup
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: rightRow.isGroup ? (rightRow.modelData.group || "") : ""
                                    font.pixelSize: 9
                                    font.weight: 600
                                    font.letterSpacing: 1.7
                                    font.capitalization: Font.AllUppercase
                                    color: tk.ink72
                                    elide: Text.ElideRight
                                }

                                RowLayout {
                                    visible: !rightRow.isGroup
                                    anchors.fill: parent
                                    spacing: 10

                                    Label {
                                        Layout.preferredWidth: 124
                                        Layout.alignment: Qt.AlignTop
                                        LayoutMirroring.enabled: false
                                        text: rightRow.isGroup ? "" : (rightRow.modelData.keys || "")
                                        font.family: "JetBrainsMono Nerd Font"
                                        font.pixelSize: 11
                                        font.letterSpacing: 0.22
                                        color: tk.ink85
                                        elide: Text.ElideRight
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                    Label {
                                        id: rightAction
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        Layout.alignment: Qt.AlignVCenter
                                        text: rightRow.isGroup ? "" : (rightRow.modelData.action || "")
                                        font.pixelSize: 11
                                        color: tk.ink72
                                        wrapMode: Text.Wrap
                                        lineHeight: 1.35
                                        lineHeightMode: Text.ProportionalHeight
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
