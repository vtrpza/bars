// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects

Rectangle {
    id: root
    objectName: "nadaMapPanel"

    property var model: []
    property int activeIndex: -1
    property string planTitle: ""
    property bool hasPlan: false
    property bool rightToLeft: false

    signal sectionActivated(int planIndex)
    signal loadRequested()
    signal clearRequested()
    signal escapeRequested()

    readonly property real marginX: width < 900 ? 36 : 64
    readonly property real listOrigin: root.marginX + 52
    readonly property int entryCount: root.model ? root.model.length : 0

    width: parent && parent.width > 0 ? parent.width : 1200
    height: 72
    implicitHeight: 72
    color: "transparent"
    LayoutMirroring.enabled: root.rightToLeft
    LayoutMirroring.childrenInherit: true
    z: 10

    NadaTokens { id: tk }

    function displayModel() {
        const entries = root.model || []
        return root.rightToLeft ? entries.slice().reverse() : entries
    }

    function planIndexFor(visualIndex) {
        const n = root.entryCount
        return root.rightToLeft ? n - 1 - visualIndex : visualIndex
    }

    function stateLabel(stateKey) {
        const lang = translator.language
        if (stateKey === "empty")
            return qsTr("Empty")
        if (stateKey === "complete")
            return qsTr("Complete")
        if (stateKey === "no_bars")
            return qsTr("No bars")
        return ""
    }

    function entryFlex(entry) {
        const bars = Number(entry && entry.targetBars) || 0
        return bars > 0 ? Math.max(1, bars) : 1.6
    }

    function totalFlex() {
        let total = 0
        const entries = root.model || []
        for (let i = 0; i < entries.length; ++i)
            total += root.entryFlex(entries[i])
        return total
    }

    function entryWidth(flex) {
        const total = Math.max(0.001, root.totalFlex())
        const available = Math.max(0, songMapList ? songMapList.width : root.width - root.listOrigin - 200)
        return Math.max(132, Math.floor(flex / total * available))
    }

    function entryIsActive(visualIndex, modelData) {
        if (modelData && modelData.active === true)
            return true
        if (root.activeIndex >= 0)
            return root.planIndexFor(visualIndex) === root.activeIndex
        return false
    }

    function focusEntry(target, remainingAttempts) {
        if (!songMapList || target < 0 || target >= songMapList.count)
            return
        const entry = songMapList.itemAtIndex(target)
        if (entry) {
            entry.forceActiveFocus()
            return
        }
        if (remainingAttempts > 0) {
            Qt.callLater(function() {
                root.focusEntry(target, remainingAttempts - 1)
            })
        }
    }

    function activeVisualIndex() {
        if (root.entryCount <= 0)
            return -1
        let planIndex = root.activeIndex
        if (planIndex < 0) {
            const entries = root.model || []
            for (let i = 0; i < entries.length; ++i) {
                if (entries[i] && entries[i].active === true) {
                    planIndex = i
                    break
                }
            }
        }
        if (planIndex < 0)
            planIndex = 0
        let visual = root.rightToLeft ? root.entryCount - 1 - planIndex : planIndex
        if (visual < 0 || visual >= root.entryCount)
            visual = root.rightToLeft ? root.entryCount - 1 : 0
        return visual
    }

    function focusActive() {
        if (!songMapList || songMapList.count <= 0)
            return
        const target = root.activeVisualIndex()
        if (target < 0 || target >= songMapList.count)
            return
        songMapList.currentIndex = target
        songMapList.positionViewAtIndex(target, ListView.Contain)
        root.focusEntry(target, 4)
    }

    function focusAdjacent(index, step) {
        root.focusIndex(index + step)
    }

    function focusIndex(target) {
        if (!songMapList || target < 0 || target >= songMapList.count)
            return
        songMapList.currentIndex = target
        songMapList.positionViewAtIndex(target, ListView.Contain)
        root.focusEntry(target, 4)
    }

    function focusFirst() {
        root.focusIndex(root.rightToLeft ? songMapList.count - 1 : 0)
    }

    function focusLast() {
        root.focusIndex(root.rightToLeft ? 0 : songMapList.count - 1)
    }

    function focusLoadButton() {
        if (loadPlanButton.visible)
            loadPlanButton.forceActiveFocus()
    }

    function entryFocusables() {
        const items = []
        if (songMapList) {
            for (let i = 0; i < songMapList.count; ++i) {
                const entry = songMapList.itemAtIndex(i)
                if (entry)
                    items.push(entry)
            }
        }
        items.push(loadPlanButton)
        if (clearPlanButton.visible)
            items.push(clearPlanButton)
        return items
    }

    function cycleFocus(step) {
        const items = root.entryFocusables()
        if (items.length === 0)
            return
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

    Label {
        objectName: "songMapHeading"
        x: root.rightToLeft ? root.width - width - 20 : 20
        anchors.verticalCenter: parent.verticalCenter
        width: 44
        text: qsTr("SONG MAP")
        font.pixelSize: 9
        font.weight: 600
        font.letterSpacing: 1.7
        font.capitalization: Font.AllUppercase
        color: tk.ink72
        verticalAlignment: Text.AlignVCenter
    }

    Label {
        id: hintLabel
        x: root.rightToLeft ? 20 : root.width - implicitWidth - 20
        anchors.verticalCenter: parent.verticalCenter
        text: qsTr("%1 closes").arg("Ctrl+M")
        font.family: "JetBrainsMono Nerd Font"
        font.pixelSize: 10
        color: tk.ink45
        LayoutMirroring.enabled: false
    }

    Row {
        id: actionsRow
        x: {
            if (root.hasPlan)
                return root.rightToLeft ? hintLabel.x + hintLabel.implicitWidth + 20
                                        : hintLabel.x - 20 - actionsRow.width
            if (root.rightToLeft)
                return (root.width - root.listOrigin) - songMapEmpty.width - 18 - actionsRow.width
            return root.listOrigin + songMapEmpty.width + 18
        }
        y: (root.height - height) / 2
        spacing: 14

        Label {
            id: loadPlanButton
            objectName: "loadPlanButton"
            text: qsTr("Load plan")
            font.pixelSize: 11
            color: loadHover.hovered ? tk.ink100 : tk.ink72
            Behavior on color { ColorAnimation { duration: tk.hoverMs } }
            height: 24
            verticalAlignment: Text.AlignVCenter
            activeFocusOnTab: true
            Accessible.name: text
            Accessible.role: Accessible.Button

            Rectangle {
                anchors.fill: parent
                anchors.margins: -3
                color: "transparent"
                border.width: 1
                border.color: tk.accent
                radius: tk.chipRadius
                visible: loadPlanButton.activeFocus
            }
            HoverHandler { id: loadHover }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: root.loadRequested()
            }
            Keys.onPressed: function(event) {
                if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                    const back = event.key === Qt.Key_Backtab
                                 || (event.modifiers & Qt.ShiftModifier) !== 0
                    root.cycleFocus(back ? -1 : 1)
                    event.accepted = true
                } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                           || event.key === Qt.Key_Space) {
                    root.loadRequested()
                    event.accepted = true
                } else if (event.key === Qt.Key_Escape) {
                    root.escapeRequested()
                    event.accepted = true
                } else if (event.key === Qt.Key_Home) {
                    root.focusFirst()
                    event.accepted = true
                } else if (event.key === Qt.Key_End) {
                    root.focusLast()
                    event.accepted = true
                }
            }
        }

        Label {
            id: clearPlanButton
            objectName: "clearPlanButton"
            visible: root.hasPlan
            text: qsTr("Clear")
            font.pixelSize: 11
            color: clearHover.hovered ? tk.ink100 : tk.ink72
            Behavior on color { ColorAnimation { duration: tk.hoverMs } }
            height: 24
            verticalAlignment: Text.AlignVCenter
            activeFocusOnTab: true
            Accessible.name: text
            Accessible.role: Accessible.Button

            Rectangle {
                anchors.fill: parent
                anchors.margins: -3
                color: "transparent"
                border.width: 1
                border.color: tk.accent
                radius: tk.chipRadius
                visible: clearPlanButton.activeFocus
            }
            HoverHandler { id: clearHover }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: root.clearRequested()
            }
            Keys.onPressed: function(event) {
                if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                    const back = event.key === Qt.Key_Backtab
                                 || (event.modifiers & Qt.ShiftModifier) !== 0
                    root.cycleFocus(back ? -1 : 1)
                    event.accepted = true
                } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                           || event.key === Qt.Key_Space) {
                    root.clearRequested()
                    event.accepted = true
                } else if (event.key === Qt.Key_Escape) {
                    root.escapeRequested()
                    event.accepted = true
                } else if (event.key === Qt.Key_Home) {
                    root.focusFirst()
                    event.accepted = true
                } else if (event.key === Qt.Key_End) {
                    root.focusLast()
                    event.accepted = true
                }
            }
        }
    }

    Label {
        id: songMapEmpty
        objectName: "songMapEmpty"
        visible: !root.hasPlan
        x: root.rightToLeft ? (root.width - root.listOrigin) - width : root.listOrigin
        y: (root.height - height) / 2
        width: Math.min(implicitWidth, Math.max(120, root.width * 0.5))
        text: qsTr("No structure plan loaded — press Ctrl+P or click Load plan.")
        font.pixelSize: 12
        color: tk.ink72
        wrapMode: Text.Wrap
        verticalAlignment: Text.AlignVCenter
    }

    ListView {
        id: songMapList
        objectName: "songMapList"
        visible: root.hasPlan
        x: {
            if (!root.rightToLeft)
                return root.listOrigin
            return root.hasPlan ? actionsRow.x + actionsRow.width + 20 : hintLabel.x + hintLabel.implicitWidth + 20
        }
        width: {
            if (root.rightToLeft)
                return Math.max(0, (root.width - root.listOrigin) - x)
            const rightEdge = root.hasPlan ? actionsRow.x - 20 : hintLabel.x - 20
            return Math.max(0, rightEdge - x)
        }
        y: (root.height - height) / 2
        height: 40
        orientation: ListView.Horizontal
        spacing: 0
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        LayoutMirroring.enabled: false
        model: root.displayModel()
        ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
        onWidthChanged: if (visible) forceLayout()

        delegate: Rectangle {
            id: entry
            objectName: "songMapEntry"
            required property var modelData
            required property int index
            readonly property int planIndex: root.planIndexFor(index)
            readonly property string entryLabel: modelData && modelData.label !== undefined
                                                  ? String(modelData.label) : ""
            readonly property string kindKey: modelData && modelData.kind !== undefined
                                               ? String(modelData.kind) : ""
            readonly property string stateKey: modelData && modelData.state !== undefined
                                                ? String(modelData.state) : ""
            readonly property int targetBars: Number(modelData && modelData.targetBars) || 0
            readonly property int filledBars: Number(modelData && modelData.filledBars) || 0
            readonly property int excessBars: Number(modelData && modelData.excessBars) || 0
            readonly property bool zero: targetBars <= 0
            readonly property bool active: root.entryIsActive(index, modelData)
            readonly property real flex: root.entryFlex(modelData)
            readonly property real fraction: targetBars > 0
                                             ? Math.max(0, Math.min(1, filledBars / targetBars))
                                             : 0
            readonly property string stateText: root.stateLabel(stateKey)

            width: root.entryWidth(flex)
            height: 40
            clip: true
            color: entryMouse.containsMouse || entry.activeFocus ? tk.ink06 : "transparent"
            activeFocusOnTab: true
            LayoutMirroring.enabled: root.rightToLeft
            LayoutMirroring.childrenInherit: true
            Accessible.name: entryLabel
            Accessible.role: Accessible.Button

            Rectangle {
                x: root.rightToLeft ? parent.width - width : 0
                y: 0
                width: 1
                height: parent.height
                color: tk.ink08
                visible: entry.index > 0
            }

            Rectangle {
                objectName: "sectionEntryActiveMarker"
                x: root.rightToLeft ? parent.width - 2 : 0
                y: (parent.height - 28) / 2
                width: 2
                height: 28
                radius: 1
                color: tk.accent
                visible: entry.active
            }

            Rectangle {
                anchors.fill: parent
                color: "transparent"
                border.width: entry.activeFocus ? 1 : 0
                border.color: tk.accent
                radius: 0
            }

            Column {
                x: root.rightToLeft ? 16 : 16
                y: (parent.height - height) / 2
                width: Math.max(0, parent.width - 32)
                spacing: 8

                RowLayout {
                    width: parent.width
                    spacing: 6

                    Label {
                        objectName: "sectionEntryLabel"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.alignment: Qt.AlignVCenter
                        text: entry.entryLabel
                        font.pixelSize: 12
                        font.weight: entry.active ? 500 : 400
                        color: entry.active ? tk.accent : (entry.zero ? tk.ink45 : tk.ink85)
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                    Label {
                        objectName: "sectionEntryCounts"
                        visible: !entry.zero
                        Layout.minimumWidth: implicitWidth
                        Layout.preferredWidth: implicitWidth
                        Layout.alignment: Qt.AlignVCenter
                        LayoutMirroring.enabled: false
                        text: qsTr("%1/%2 bars").arg(entry.filledBars).arg(entry.targetBars)
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 9
                        color: entry.zero ? tk.ink45 : tk.ink72
                        verticalAlignment: Text.AlignVCenter
                    }
                    Label {
                        objectName: "sectionEntryExcess"
                        visible: entry.excessBars > 0 && entry.targetBars > 0
                        Layout.minimumWidth: implicitWidth
                        Layout.preferredWidth: implicitWidth
                        Layout.alignment: Qt.AlignVCenter
                        LayoutMirroring.enabled: false
                        text: entry.excessBars > 0 ? qsTr("+%1").arg(entry.excessBars) : ""
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 9
                        font.weight: 600
                        color: tk.ink100
                        verticalAlignment: Text.AlignVCenter
                    }
                    Label {
                        objectName: "sectionEntryState"
                        visible: entry.stateText !== ""
                        Layout.minimumWidth: implicitWidth
                        Layout.preferredWidth: implicitWidth
                        Layout.alignment: Qt.AlignVCenter
                        LayoutMirroring.enabled: false
                        text: entry.stateText
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 9
                        color: tk.ink45
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                Item {
                    width: parent.width
                    height: 2

                    Rectangle {
                        id: normalTrack
                        anchors.fill: parent
                        visible: !entry.zero
                        radius: 1
                        color: tk.ink12

                        Rectangle {
                            objectName: "sectionEntryProgress"
                            x: root.rightToLeft ? parent.width - width : 0
                            y: 0
                            width: parent.width * entry.fraction
                            height: parent.height
                            radius: 1
                            color: entry.active ? tk.accent : tk.ink45
                        }
                    }

                    Item {
                        id: zeroTrack
                        anchors.fill: parent
                        visible: entry.zero
                        clip: true

                        Row {
                            spacing: 4
                            Repeater {
                                model: Math.ceil((zeroTrack.width + 4) / 7)
                                delegate: Rectangle {
                                    width: 3
                                    height: 2
                                    radius: 1
                                    color: tk.ink30
                                }
                            }
                        }
                    }
                }
            }

            MouseArea {
                id: entryMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.sectionActivated(entry.planIndex)
            }

            Keys.onPressed: function(event) {
                if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                    const back = event.key === Qt.Key_Backtab
                                 || (event.modifiers & Qt.ShiftModifier) !== 0
                    root.cycleFocus(back ? -1 : 1)
                    event.accepted = true
                } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                           || event.key === Qt.Key_Space) {
                    root.sectionActivated(entry.planIndex)
                    event.accepted = true
                } else if (event.key === Qt.Key_Escape) {
                    root.escapeRequested()
                    event.accepted = true
                } else if (event.key === Qt.Key_Home) {
                    root.focusFirst()
                    event.accepted = true
                } else if (event.key === Qt.Key_End) {
                    root.focusLast()
                    event.accepted = true
                } else if (event.key === Qt.Key_Left) {
                    root.focusAdjacent(entry.index, -1)
                    event.accepted = true
                } else if (event.key === Qt.Key_Right) {
                    root.focusAdjacent(entry.index, 1)
                    event.accepted = true
                }
            }
        }
    }
}
