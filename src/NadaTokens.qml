// qmllint disable unqualified
import QtQuick

// Neutral-ink tokens derived from the live Omarchy theme. Instantiated once in
// Main.qml as `NadaTokens { id: tk }`; component files keep a local instance so
// they can also be loaded and tested on their own.
QtObject {
    id: tk

    readonly property color bg: theme.background
    readonly property color fg: theme.foreground
    readonly property color accent: theme.accent
    readonly property color danger: theme.colors.red || "#f7768e"

    function ink(a) {
        return Qt.rgba(fg.r, fg.g, fg.b, a)
    }

    readonly property color ink100: ink(1.00)
    readonly property color ink85: ink(0.85)
    readonly property color ink72: ink(0.72)
    readonly property color ink45: ink(0.45)
    readonly property color ink30: ink(0.30)
    readonly property color ink14: ink(0.14)
    readonly property color ink10: ink(0.10)
    readonly property color ink08: ink(0.08)
    readonly property color ink06: ink(0.06)
    readonly property color ink12: ink(0.12)

    readonly property color washSolid: ink(0.055)
    readonly property color washHot: ink(0.11)
    readonly property color ulSolid: ink(0.55)
    readonly property color ulHot: ink(0.75)
    readonly property color sel: ink(0.16)

    readonly property color panel: theme.colors.lighter_background
                                     || (theme.light
                                         ? Qt.tint(bg, Qt.rgba(1, 1, 1, 0.55))
                                         : Qt.tint(bg, Qt.rgba(fg.r, fg.g, fg.b, 0.05)))

    readonly property int panelRadius: Math.min(10, Math.max(4, theme.radius))
    readonly property int chipRadius: Math.min(4, Math.max(2, theme.radius))
    readonly property int fieldRadius: Math.min(6, Math.max(3, theme.radius))

    // Motion tokens (spec §1.3): the only timings the Nada chrome animates with.
    readonly property int panelInMs: 120
    readonly property int panelOutMs: 90
    readonly property int panelShift: 4
    readonly property int hoverMs: 90
    readonly property int savedHoldMs: 1700
    readonly property int savedFadeMs: 250
    readonly property int tapPulseMs: 60
}
