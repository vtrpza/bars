// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects

Rectangle {
    id: root
    objectName: "inspectorPane"

    property int syllables: 0
    property int density: 0
    property string densityLabel: ""
    property string textureLabel: ""
    property int plosives: 0
    property int liquids: 0
    property string focusWord: ""
    property int focusSyllables: 0
    property var families: []
    property var bank: []
    property string activeFamily: ""

    signal wordChosen(string word)
    signal escapeRequested()

    function densityText() {
        if (root.densityLabel !== "")
            return root.densityLabel
        const lang = translator.language
        if (root.density === 1)
            return qsTr("Airy / Melodic")
        if (root.density === 2)
            return qsTr("Conversational")
        if (root.density === 3)
            return qsTr("Technical burst")
        if (root.density === 4)
            return qsTr("Dense / Over bar")
        return qsTr("Idle")
    }

    function textureText() {
        if (root.textureLabel !== "")
            return root.textureLabel
        const lang = translator.language
        if (root.plosives + root.liquids >= 4) {
            if (root.plosives >= root.liquids * 0.9)
                return qsTr("Percussive (plosives)")
            if (root.liquids >= root.plosives * 2.0)
                return qsTr("Smooth (melodic glide)")
        }
        return qsTr("Balanced")
    }

    function familyActive(family) {
        if (!family || root.activeFamily === "")
            return false
        return root.activeFamily === family.key
                || root.activeFamily === family.display
                || root.activeFamily === family.displayFamily
    }

    function familyKey(family) {
        if (!family)
            return ""
        if (family.display !== undefined && family.display !== "")
            return String(family.display)
        return family.key !== undefined ? String(family.key) : ""
    }

    function familyWords(family) {
        if (!family || family.words === undefined || family.words === null)
            return ""
        if (family.words.join)
            return family.words.join(" · ")
        return String(family.words)
    }

    function familySlot(family, index) {
        if (family && family.colorSlot !== undefined && family.colorSlot !== null)
            return Number(family.colorSlot)
        if (family && family.slot !== undefined && family.slot !== null)
            return Number(family.slot)
        return index
    }

    function familySolid(family, index) {
        return ((root.familySlot(family, index) % 2) + 2) % 2 === 0
    }

    function splitRatio() {
        const total = root.plosives + root.liquids
        if (total <= 0)
            return 0
        return Math.max(0, Math.min(1, root.plosives / total))
    }

    function bankFocusables() {
        const items = []
        if (bankFlow) {
            for (let i = 0; i < bankFlow.children.length; ++i) {
                const child = bankFlow.children[i]
                if (child && child.objectName === "inspectorChip" && child.visible)
                    items.push(child)
            }
        }
        items.push(inspectorClose)
        return items
    }

    function cycleFocus(step) {
        const items = root.bankFocusables()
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

    width: 320
    height: parent && parent.height > 30 ? parent.height - 30 : 700
    implicitWidth: 320
    implicitHeight: height
    color: "transparent"
    focus: true
    activeFocusOnTab: false
    z: 10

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
            const back = event.key === Qt.Key_Backtab
                         || (event.modifiers & Qt.ShiftModifier) !== 0
            root.cycleFocus(back ? -1 : 1)
            event.accepted = true
        } else if (event.key === Qt.Key_Escape) {
            root.escapeRequested()
            event.accepted = true
        }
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
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 1
        color: tk.ink14
    }

    Item {
        id: bodyArea
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: footer.top
        anchors.topMargin: 20
        anchors.leftMargin: 24
        anchors.rightMargin: 24

        Flickable {
            id: contentFlick
            anchors.fill: parent
            clip: true
            contentWidth: width
            contentHeight: contentColumn.implicitHeight
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: contentColumn
                width: contentFlick.width
                spacing: 0

                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 24
                    spacing: 10

                    Label {
                        Layout.alignment: Qt.AlignVCenter
                        text: qsTr("Inspector")
                        font.pixelSize: 9
                        font.weight: 600
                        font.letterSpacing: 1.7
                        font.capitalization: Font.AllUppercase
                        color: tk.ink72
                        verticalAlignment: Text.AlignVCenter
                    }

                    Label {
                        Layout.alignment: Qt.AlignVCenter
                        LayoutMirroring.enabled: false
                        text: "Ctrl+R"
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 10
                        color: tk.ink45
                        verticalAlignment: Text.AlignVCenter
                    }

                    Item { Layout.fillWidth: true }

                    Item {
                        id: inspectorClose
                        objectName: "inspectorClose"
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
                            color: closeHover.hovered ? tk.ink100 : tk.ink45
                            Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                        }
                        Rectangle {
                            anchors.fill: parent
                            color: "transparent"
                            border.width: 1
                            border.color: tk.accent
                            radius: tk.chipRadius
                            visible: inspectorClose.activeFocus
                        }
                        HoverHandler { id: closeHover }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.escapeRequested()
                        }
                        Keys.onPressed: function(event) {
                            if (event.key === Qt.Key_Escape) {
                                root.escapeRequested()
                                event.accepted = true
                            } else if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                                const back = event.key === Qt.Key_Backtab
                                             || (event.modifiers & Qt.ShiftModifier) !== 0
                                root.cycleFocus(back ? -1 : 1)
                                event.accepted = true
                            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                                       || event.key === Qt.Key_Space) {
                                root.escapeRequested()
                                event.accepted = true
                            }
                        }
                    }
                }

                // 1. ACTIVE BAR
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 22
                    spacing: 0

                    Label {
                        text: qsTr("ACTIVE BAR")
                        font.pixelSize: 9
                        font.weight: 600
                        font.letterSpacing: 1.7
                        font.capitalization: Font.AllUppercase
                        color: tk.ink72
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 12
                        spacing: 12

                        Label {
                            objectName: "activeSyllables"
                            Layout.alignment: Qt.AlignBottom
                            text: root.syllables.toLocaleString(Qt.locale(), 'f', 0)
                            font.family: "JetBrainsMono Nerd Font"
                            font.pixelSize: 28
                            font.weight: 500
                            color: tk.ink100
                            verticalAlignment: Text.AlignBottom
                            readonly property string langHook: translator.language
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignBottom
                            spacing: 2

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("%Ln syllables", "", root.syllables)
                                font.pixelSize: 12
                                color: tk.ink85
                                elide: Text.ElideRight
                            }

                            Label {
                                objectName: "inspectorDensity"
                                Layout.fillWidth: true
                                text: root.densityText()
                                font.pixelSize: 11
                                color: tk.ink72
                                elide: Text.ElideRight
                            }
                        }
                    }

                    Item {
                        objectName: "inspectorScale"
                        Layout.fillWidth: true
                        Layout.preferredHeight: 12
                        Layout.topMargin: 14

                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            y: 5.5
                            height: 1
                            color: tk.ink12
                        }

                        Repeater {
                            model: 4
                            delegate: Rectangle {
                                required property int index
                                x: Math.min(parent.width - width,
                                            Math.max(0, parent.width * (index / 3) - width / 2))
                                y: 3
                                width: 1
                                height: 6
                                color: tk.ink30
                            }
                        }

                        Rectangle {
                            x: Math.min(parent.width - width,
                                        Math.max(0, parent.width * Math.max(0, Math.min(1, (root.density - 1) / 3))
                                                 - width / 2))
                            y: 1
                            width: 2
                            height: 10
                            radius: 1
                            color: tk.ink85
                            visible: root.density > 0
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 2

                        Label {
                            text: qsTr("Sparse")
                            font.family: "JetBrainsMono Nerd Font"
                            font.pixelSize: 9
                            color: tk.ink45
                        }
                        Item { Layout.fillWidth: true }
                        Label {
                            text: qsTr("Over bar")
                            font.family: "JetBrainsMono Nerd Font"
                            font.pixelSize: 9
                            color: tk.ink45
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 14
                        spacing: 8

                        Label {
                            objectName: "inspectorTexture"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: root.textureText()
                            font.pixelSize: 11
                            color: tk.ink72
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }
                        Label {
                            LayoutMirroring.enabled: false
                            text: "P:%1 · G:%2".arg(root.plosives).arg(root.liquids)
                            font.family: "JetBrainsMono Nerd Font"
                            font.pixelSize: 10
                            color: tk.ink45
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 2
                        Layout.topMargin: 8

                        Rectangle {
                            anchors.fill: parent
                            radius: 1
                            color: tk.ink12
                        }
                        Rectangle {
                            x: 0
                            y: 0
                            height: parent.height
                            width: parent.width * root.splitRatio()
                            radius: 1
                            color: tk.ink85
                        }
                    }

                    Label {
                        objectName: "inspectorFocus"
                        Layout.fillWidth: true
                        Layout.topMargin: 10
                        visible: root.focusWord !== ""
                        text: qsTr("Focus: %1 (%2 syl)").arg(root.focusWord).arg(root.focusSyllables)
                        font.family: "JetBrainsMono Nerd Font"
                        font.pixelSize: 11
                        color: tk.ink85
                        elide: Text.ElideRight
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    Layout.topMargin: 20
                    Layout.bottomMargin: 20
                    color: tk.ink08
                }

                // 2. RHYME FAMILIES
                ColumnLayout {
                    objectName: "inspectorFamilies"
                    Layout.fillWidth: true
                    spacing: 0

                    Label {
                        text: qsTr("RHYME FAMILIES")
                        font.pixelSize: 9
                        font.weight: 600
                        font.letterSpacing: 1.7
                        font.capitalization: Font.AllUppercase
                        color: tk.ink72
                    }

                    Label {
                        Layout.fillWidth: true
                        Layout.topMargin: 12
                        visible: !root.families || root.families.length === 0
                        text: qsTr("Type two lines with matching vowels to light up families here.")
                        font.pixelSize: 11
                        color: tk.ink45
                        wrapMode: Text.Wrap
                    }

                    Repeater {
                        model: root.families
                        delegate: RowLayout {
                            required property var modelData
                            required property int index
                            readonly property bool activeFamily: root.familyActive(modelData)

                            Layout.fillWidth: true
                            Layout.topMargin: index === 0 ? 12 : 10
                            spacing: 10

                            Item {
                                Layout.alignment: Qt.AlignTop
                                Layout.preferredWidth: 14
                                Layout.preferredHeight: 14

                                Rectangle {
                                    x: 0
                                    y: 7
                                    width: 14
                                    height: 1
                                    color: tk.ink85
                                    visible: root.familySolid(modelData, index)
                                }
                                Item {
                                    x: 0
                                    y: 7
                                    width: 14
                                    height: 1
                                    clip: true
                                    visible: !root.familySolid(modelData, index)

                                    Row {
                                        spacing: 2
                                        Repeater {
                                            model: 4
                                            delegate: Rectangle {
                                                width: 2
                                                height: 1
                                                color: tk.ink85
                                            }
                                        }
                                    }
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Label {
                                        text: "[" + root.familyKey(modelData) + "]"
                                        font.family: "JetBrainsMono Nerd Font"
                                        font.pixelSize: 11
                                        font.weight: activeFamily ? 600 : 400
                                        color: activeFamily ? tk.ink100 : tk.ink85
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                    }
                                    Label {
                                        text: modelData && modelData.count !== undefined
                                               ? String(modelData.count) : ""
                                        font.family: "JetBrainsMono Nerd Font"
                                        font.pixelSize: 10
                                        color: tk.ink45
                                        Layout.alignment: Qt.AlignTop
                                    }
                                }

                                Label {
                                    Layout.fillWidth: true
                                    text: root.familyWords(modelData)
                                    font.pixelSize: 11
                                    color: activeFamily ? tk.ink72 : tk.ink45
                                    wrapMode: Text.Wrap
                                    lineHeight: 1.6
                                    lineHeightMode: Text.ProportionalHeight
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    Layout.topMargin: 20
                    Layout.bottomMargin: 20
                    color: tk.ink08
                }

                // 3. PHONETIC BANK
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0

                    Label {
                        Layout.fillWidth: true
                        text: qsTr("PHONETIC BANK")
                              + (root.activeFamily !== "" ? " · [" + root.activeFamily + "]" : "")
                        font.pixelSize: 9
                        font.weight: 600
                        font.letterSpacing: 1.7
                        font.capitalization: Font.AllUppercase
                        color: tk.ink72
                        elide: Text.ElideRight
                    }

                    Flow {
                        id: bankFlow
                        objectName: "inspectorBank"
                        Layout.fillWidth: true
                        Layout.topMargin: 12
                        spacing: 6

                        Repeater {
                            model: root.bank
                            delegate: Rectangle {
                                id: chip
                                objectName: "inspectorChip"
                                required property var modelData
                                required property int index
                                readonly property string word: String(modelData)

                                implicitWidth: chipLabel.implicitWidth + 20
                                implicitHeight: chipLabel.implicitHeight + 8
                                radius: 4
                                color: chipMouse.containsMouse ? tk.ink06 : tk.bg
                                Behavior on color { ColorAnimation { duration: tk.hoverMs } }
                                border.width: 1
                                border.color: chip.activeFocus ? tk.accent : tk.ink14
                                activeFocusOnTab: true
                                Accessible.name: word
                                Accessible.role: Accessible.Button

                                Label {
                                    id: chipLabel
                                    anchors.centerIn: parent
                                    text: chip.word
                                    font.pixelSize: 11
                                    color: tk.ink85
                                }
                                MouseArea {
                                    id: chipMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.wordChosen(chip.word)
                                }
                                Keys.onPressed: function(event) {
                                    if (event.key === Qt.Key_Escape) {
                                        root.escapeRequested()
                                        event.accepted = true
                                    } else if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                                        const back = event.key === Qt.Key_Backtab
                                                     || (event.modifiers & Qt.ShiftModifier) !== 0
                                        root.cycleFocus(back ? -1 : 1)
                                        event.accepted = true
                                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                                               || event.key === Qt.Key_Space) {
                                        root.wordChosen(chip.word)
                                        event.accepted = true
                                    }
                                }
                            }
                        }
                    }
                }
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
        anchors.bottomMargin: 8
        height: 28

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 1
            color: tk.ink08
        }

        Label {
            anchors.left: parent.left
            anchors.leftMargin: 0
            anchors.top: parent.top
            anchors.topMargin: 10
            LayoutMirroring.enabled: false
            text: qsTr("%1 closes").arg("Ctrl+R") + " · " + qsTr("Esc closes")
            font.family: "JetBrainsMono Nerd Font"
            font.pixelSize: 10
            color: tk.ink45
            elide: Text.ElideRight
        }
    }
}
