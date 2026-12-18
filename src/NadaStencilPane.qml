// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import Bars 1.0

Rectangle {
    id: root
    objectName: "stencilPane"

    property string stencilTitle: ""
    property bool hasStencil: false
    property bool rightToLeft: false
    property alias stencilText: stencilEdit.text
    // Not a property alias: stencilEdit.textDocument is a revisioned inherited
    // QQuickTextEdit property, and the Qt 6.12 QML disk-cache alias resolver
    // loops forever if it cannot resolve that alias target.
    readonly property var stencilTextDocument: stencilEdit.textDocument

    signal escapeRequested()

    width: parent && parent.width > 0 ? Math.min(560, Math.max(320, parent.width * 0.4)) : 400
    height: parent && parent.height > 30 ? parent.height - 30 : 700
    implicitHeight: height
    color: "transparent"
    z: 10
    LayoutMirroring.enabled: root.rightToLeft
    LayoutMirroring.childrenInherit: true

    NadaTokens { id: tk }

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
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 1
        color: tk.ink14
    }

    Item {
        id: topRow
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.topMargin: 24
        height: 20

        Label {
            anchors.left: parent.left
            anchors.right: stencilClose.left
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("STENCIL · %1").arg(root.stencilTitle !== ""
                                           ? root.stencilTitle : qsTr("Reference"))
            font.family: "JetBrainsMono Nerd Font"
            font.pixelSize: 9
            font.weight: 600
            font.letterSpacing: 1.7
            color: tk.ink72
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }

        Item {
            id: stencilClose
            objectName: "stencilClose"
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            width: 22
            height: 22
            Accessible.name: qsTr("Close")
            Accessible.role: Accessible.Button

            Text {
                anchors.centerIn: parent
                text: "×"
                font.pixelSize: 14
                color: stencilCloseHover.hovered ? tk.ink100 : tk.ink45
                Behavior on color { ColorAnimation { duration: tk.hoverMs } }
            }
            HoverHandler { id: stencilCloseHover }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: root.escapeRequested()
            }
        }
    }

    Item {
        id: footer
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.bottomMargin: 16
        height: 24

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 1
            color: tk.ink08
        }

        Label {
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.topMargin: 8
            LayoutMirroring.enabled: false
            text: qsTr("%1 closes").arg("Ctrl+D")
            font.family: "JetBrainsMono Nerd Font"
            font.pixelSize: 10
            color: tk.ink45
            elide: Text.ElideRight
        }
    }

    Flickable {
        id: stencilFlick
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: topRow.bottom
        anchors.bottom: footer.top
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.topMargin: 16
        anchors.bottomMargin: 8
        clip: true
        contentWidth: Math.max(width, stencilEdit.paintedWidth)
        contentHeight: Math.max(height, stencilEdit.paintedHeight)
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }

        LyricTextEdit {
            id: stencilEdit
            objectName: "stencilEdit"
            width: Math.max(stencilFlick.width, paintedWidth)
            height: Math.max(stencilFlick.height, paintedHeight)
            readOnly: true
            selectByMouse: true
            wrapMode: TextEdit.NoWrap
            clip: true
            activeFocusOnTab: false
            font.family: "JetBrainsMono Nerd Font"
            font.pixelSize: 12
            lineHeight: 26
            lineHeightMode: LyricTextEdit.FixedHeight
            color: tk.ink85
            selectionColor: tk.sel
            selectedTextColor: tk.fg

            Keys.onEscapePressed: function(event) {
                root.escapeRequested()
                event.accepted = true
            }
            Keys.onUpPressed: function(event) {
                stencilFlick.contentY = Math.max(0, stencilFlick.contentY - 26)
                event.accepted = true
            }
            Keys.onDownPressed: function(event) {
                stencilFlick.contentY = Math.min(
                    Math.max(0, stencilFlick.contentHeight - stencilFlick.height),
                    stencilFlick.contentY + 26)
                event.accepted = true
            }
        }

        Label {
            id: stencilEmpty
            objectName: "stencilEmpty"
            anchors.centerIn: parent
            width: Math.min(parent.width - 40, 280)
            visible: !root.hasStencil
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Open a stencil file and press Ctrl+Shift+D to pin it here while you write on the right.")
            font.pixelSize: 11
            color: tk.ink45
        }
    }
}
