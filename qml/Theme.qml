pragma Singleton
import QtQuick

// Colours, fonts and metrics for the whole UI. Follows the system colour scheme.
QtObject {
    readonly property bool dark: Application.styleHints.colorScheme === Qt.Dark

    readonly property color bg: dark ? "#14161a" : "#f3f4f7"
    readonly property color canvas: dark ? "#101216" : "#fafbfc"
    readonly property color grid: dark ? "#2a2f39" : "#d9dde5"
    readonly property color surface: dark ? "#1c1f25" : "#ffffff"
    readonly property color surfaceAlt: dark ? "#252932" : "#eef0f4"
    readonly property color border: dark ? "#323743" : "#d5d9e0"
    readonly property color text: dark ? "#e6e8ec" : "#1b1f27"
    readonly property color textMuted: dark ? "#8b93a3" : "#667085"
    readonly property color accent: dark ? "#4c9aff" : "#2563eb"
    readonly property color accentText: "#ffffff"
    readonly property color ok: dark ? "#3ecf8e" : "#16a34a"
    readonly property color bad: dark ? "#ff5c5c" : "#dc2626"
    readonly property color warn: dark ? "#f5a623" : "#d97706"

    // Packet kinds
    readonly property color arp: warn
    readonly property color icmp: ok
    readonly property color icmpError: bad
    readonly property color dhcp: dark ? "#a78bfa" : "#7c3aed"

    // Device kinds
    readonly property color router: accent
    readonly property color sw: dark ? "#2dd4bf" : "#0d9488"
    readonly property color pc: dark ? "#a5b0c5" : "#475569"
    readonly property color l3: dark ? "#a78bfa" : "#7c3aed"

    // Cable media
    readonly property color fibre: dark ? "#fb923c" : "#ea580c"
    readonly property color serial: dark ? "#f472b6" : "#db2777"

    readonly property string mono: Qt.platform.os === "osx" ? "Menlo" : (Qt.platform.os === "windows" ? "Consolas" : "monospace")
    readonly property int fontSize: 13
    readonly property int smallFont: 11
    readonly property int radius: 6
    readonly property int spacing: 8

    function kindColor(kind) {
        return kind === "arp" ? arp : kind === "error" ? icmpError : kind === "dhcp" ? dhcp : icmp
    }
    // `icon` is one of pc | laptop | server | hub | switch | l3switch | router.
    function deviceColor(icon) {
        return icon === "router" ? router : icon === "l3switch" ? l3
             : (icon === "switch" || icon === "hub" || icon === "accesspoint") ? sw
             : icon === "placeholder" ? textMuted : pc
    }
    function cableColor(cable) {
        return cable === "fiber" ? fibre : cable === "serial" ? serial : textMuted
    }
}
