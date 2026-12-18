// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects

Rectangle {
    id: root
    objectName: "discardDialog"

    property string message: qsTr("Save your changes before continuing?")

    signal accepted()
    signal discarded()
    signal cancelled()

    function focusables() {
        return [discardCancel, discardDiscard, discardSave]
    }

    function cycleFocus(step) {
        const items = root.focusables()
        let index = -1
        for (let i = 0; i < items.length; ++i) {
            if (items[i].activeFocus) {
                index = i
                break
            }
        }
        let next = index + step
        if (index < 0)
            next = step > 0 ? 0 : items.length - 1
        if (next < 0)
            next = items.length - 1
        if (next >= items.length)
            next = 0
        items[next].forceActiveFocus()
    }

    function ensureHitFocus() {
        const items = root.focusables()
        for (let i = 0; i < items.length; ++i) {
            if (items[i].activeFocus)
                return
        }
        discardSave.forceActiveFocus()
    }

    width: 380
    height: contentLayout.implicitHeight + 40
    implicitWidth: 380
    implicitHeight: height
    color: "transparent"
    focus: true
    activeFocusOnTab: false
    z: 50

    NadaTokens { id: tk }

    onVisibleChanged: if (visible) Qt.callLater(function() {
        if (root && root.visible)
            discardSave.forceActiveFocus()
    })
    Component.onCompleted: if (visible) Qt.callLater(function() {
        if (root && root.visible)
            discardSave.forceActiveFocus()
    })

    Keys.onEscapePressed: function(event) {
        root.cancelled()
        event.accepted = true
    }
    Keys.onReturnPressed: function(event) {
        root.accepted()
        event.accepted = true
    }
    Keys.onEnterPressed: function(event) {
        root.accepted()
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
        anchors.topMargin: 22
        anchors.bottomMargin: 18
        spacing: 0

        Label {
            Layout.fillWidth: true
            text: qsTr("Unsaved changes")
            font.pixelSize: 9
            font.weight: 600
            font.letterSpacing: 1.7
            font.capitalization: Font.AllUppercase
            color: tk.ink72
            elide: Text.ElideRight
        }

        Label {
            Layout.fillWidth: true
            Layout.topMargin: 12
            text: root.message !== "" ? root.message : qsTr("Save your changes before continuing?")
            font.pixelSize: 12
            color: tk.ink85
            wrapMode: Text.Wrap
            lineHeight: 1.5
            lineHeightMode: Text.ProportionalHeight
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 18
            spacing: 24

            Item { Layout.fillWidth: true }

            Item {
                id: discardCancel
                objectName: "discardCancel"
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: cancelLabel.implicitWidth
                Layout.preferredHeight: 24
                activeFocusOnTab: true
                readonly property string text: qsTr("Cancel")
                Accessible.name: text
                Accessible.role: Accessible.Button

                Label {
                    id: cancelLabel
                    anchors.centerIn: parent
                    text: discardCancel.text
                    font.pixelSize: 11
                    color: cancelHover.hovered ? tk.ink72 : tk.ink45
                    Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                    verticalAlignment: Text.AlignVCenter
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -4
                    color: "transparent"
                    border.width: 1
                    border.color: tk.accent
                    radius: tk.chipRadius
                    visible: discardCancel.activeFocus
                }
                HoverHandler { id: cancelHover }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.cancelled()
                }
                Keys.onPressed: function(event) {
                    const plain = (event.modifiers & (Qt.ControlModifier | Qt.AltModifier
                                                     | Qt.MetaModifier)) === 0
                    if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                        const back = event.key === Qt.Key_Backtab
                                     || (event.modifiers & Qt.ShiftModifier) !== 0
                        root.cycleFocus(back ? -1 : 1)
                        event.accepted = true
                    } else if (plain && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                        root.accepted()
                        event.accepted = true
                    } else if (plain && event.key === Qt.Key_Space) {
                        root.cancelled()
                        event.accepted = true
                    } else if (event.key === Qt.Key_Escape) {
                        root.cancelled()
                        event.accepted = true
                    }
                }
            }

            Item {
                id: discardDiscard
                objectName: "discardDiscard"
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: discardLabel.implicitWidth
                Layout.preferredHeight: 24
                activeFocusOnTab: true
                readonly property string text: qsTr("Discard")
                Accessible.name: text
                Accessible.role: Accessible.Button

                Label {
                    id: discardLabel
                    anchors.centerIn: parent
                    text: discardDiscard.text
                    font.pixelSize: 11
                    color: discardHover.hovered ? tk.ink85 : tk.ink72
                    Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                    verticalAlignment: Text.AlignVCenter
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -4
                    color: "transparent"
                    border.width: 1
                    border.color: tk.accent
                    radius: tk.chipRadius
                    visible: discardDiscard.activeFocus
                }
                HoverHandler { id: discardHover }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.discarded()
                }
                Keys.onPressed: function(event) {
                    const plain = (event.modifiers & (Qt.ControlModifier | Qt.AltModifier
                                                     | Qt.MetaModifier)) === 0
                    if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                        const back = event.key === Qt.Key_Backtab
                                     || (event.modifiers & Qt.ShiftModifier) !== 0
                        root.cycleFocus(back ? -1 : 1)
                        event.accepted = true
                    } else if (plain && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                        root.accepted()
                        event.accepted = true
                    } else if (plain && event.key === Qt.Key_Space) {
                        root.discarded()
                        event.accepted = true
                    } else if (event.key === Qt.Key_Escape) {
                        root.cancelled()
                        event.accepted = true
                    }
                }
            }

            Item {
                id: discardSave
                objectName: "discardSave"
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: saveLabel.implicitWidth
                Layout.preferredHeight: 24
                activeFocusOnTab: true
                readonly property string text: qsTr("Save")
                Accessible.name: text
                Accessible.role: Accessible.Button

                Label {
                    id: saveLabel
                    anchors.centerIn: parent
                    anchors.verticalCenterOffset: -1
                    text: discardSave.text
                    font.pixelSize: 11
                    font.weight: 600
                    color: saveHover.hovered ? tk.ink100 : tk.ink100
                    Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                    verticalAlignment: Text.AlignVCenter
                }
                Rectangle {
                    anchors.horizontalCenter: saveLabel.horizontalCenter
                    anchors.top: saveLabel.bottom
                    anchors.topMargin: 1
                    width: saveLabel.implicitWidth
                    height: 1
                    color: tk.accent
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -4
                    color: "transparent"
                    border.width: 1
                    border.color: tk.accent
                    radius: tk.chipRadius
                    visible: discardSave.activeFocus
                }
                HoverHandler { id: saveHover }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.accepted()
                }
                Keys.onPressed: function(event) {
                    const plain = (event.modifiers & (Qt.ControlModifier | Qt.AltModifier
                                                     | Qt.MetaModifier)) === 0
                    if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                        const back = event.key === Qt.Key_Backtab
                                     || (event.modifiers & Qt.ShiftModifier) !== 0
                        root.cycleFocus(back ? -1 : 1)
                        event.accepted = true
                    } else if (plain && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                        root.accepted()
                        event.accepted = true
                    } else if (plain && event.key === Qt.Key_Space) {
                        root.accepted()
                        event.accepted = true
                    } else if (event.key === Qt.Key_Escape) {
                        root.cancelled()
                        event.accepted = true
                    }
                }
            }
        }
    }
}
