import QtQuick
import QtQuick.Shapes

// Unified 24x24 Lucide-style monochrome vector icon system.
// Renders crisp, DPI-independent stroke/fill paths without emoji or font mismatches.
Item {
    id: root

    property string name: "music"
    property color color: theme.foreground
    property real size: 18
    property real strokeWidth: 1.85

    implicitWidth: size
    implicitHeight: size
    width: size
    height: size

    readonly property var filledIcons: ["play", "pause", "heart-filled", "prev", "next"]
    readonly property bool isFilled: filledIcons.indexOf(name) >= 0

    readonly property string svgPath: {
        switch (name) {
        case "music":
            return "M9 18V5l12-2v13 M6 18a3 3 0 1 0 6 0a3 3 0 1 0 -6 0 M18 16a3 3 0 1 0 6 0a3 3 0 1 0 -6 0"
        case "home":
            return "M3 10.5L12 3l9 7.5 M5 9.5V20a1 1 0 0 0 1 1h4v-6h4v6h4a1 1 0 0 0 1-1V9.5"
        case "library-manage":
            return "M4 6h16 M4 12h10 M4 18h7 M17 12l2 2l4-4 M15 18h6"
        case "disc":
            return "M12 2a10 10 0 1 0 0 20a10 10 0 1 0 0 -20 M12 9a3 3 0 1 0 0 6a3 3 0 1 0 0 -6"
        case "artist":
            return "M12 3a4 4 0 1 0 0 8a4 4 0 1 0 0 -8 M4 20c0-3.8 3.6-6 8-6s8 2.2 8 6"
        case "heart":
        case "heart-filled":
            return "M12 20.4l-1.45-1.32C5.4 14.36 2 11.28 2 7.5A4.5 4.5 0 0 1 6.5 3c1.74 0 3.41.81 4.5 2.09C12.09 3.81 13.76 3 15.5 3A4.5 4.5 0 0 1 20 7.5c0 3.78-3.4 6.86-8.55 11.54z"
        case "playlist":
            return "M4 6h12 M4 11h12 M4 16h8 M17 16v-6l4-1v5 M15.5 16.5a1.5 1.5 0 1 0 3 0a1.5 1.5 0 1 0 -3 0"
        case "waveform":
            return "M3 12v0 M7 8v8 M11 4v16 M15 7v10 M19 10v4 M21 12v0"
        case "settings":
            return "M12 9a3 3 0 1 0 0 6a3 3 0 1 0 0 -6 M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33a1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09a1.65 1.65 0 0 0-1-1.51a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82a1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09a1.65 1.65 0 0 0 1.51-1a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33h.08a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51a1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82v.08a1.65 1.65 0 0 0 1.51 1H21a2 2 0 1 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z"
        case "play":
            return "M7 4.5v15l13-7.5z"
        case "pause":
            return "M6 4h4v16H6z M14 4h4v16h-4z"
        case "prev":
            return "M6 5h2v14H6z M19 5l-10 7l10 7z"
        case "next":
            return "M16 5h2v14h-2z M5 5l10 7l-10 7z"
        case "shuffle":
            return "M16 3h5v5 M4 20L21 3 M21 16v5h-5 M15 15l6 6 M4 4l5 5"
        case "repeat":
            return "M17 2l4 4l-4 4 M3 11V9a4 4 0 0 1 4-4h14 M7 22l-4-4l4-4 M21 13v2a4 4 0 0 1-4 4H3"
        case "repeat-one":
            return "M17 2l4 4l-4 4 M3 11V9a4 4 0 0 1 4-4h14 M7 22l-4-4l4-4 M21 13v2a4 4 0 0 1-4 4H3 M12 9v6 M10.5 10.5L12 9"
        case "volume":
            return "M11 5L6 9H2v6h4l5 4V5z M15.54 8.46a5 5 0 0 1 0 7.07 M19.07 4.93a10 10 0 0 1 0 14.14"
        case "volume-muted":
            return "M11 5L6 9H2v6h4l5 4V5z M22 9l-6 6 M16 9l6 6"
        case "eq":
            return "M4 21v-7 M4 10V3 M12 21v-9 M12 8V3 M20 21v-5 M20 12V3 M2 14h4 M10 8h4 M18 16h4"
        case "lyrics":
            return "M4 6h16 M4 11h12 M4 16h8 M17 14v5 M17 19a2 2 0 1 1-4 0a2 2 0 1 1 4 0"
        case "queue":
            return "M3 6h14 M3 12h14 M3 18h10 M19 15l3 3l-3 3"
        case "mini":
            return "M3 5a2 2 0 0 1 2-2h14a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z M12 12h7v5h-7z"
        case "expand":
            return "M15 3h6v6 M9 21H3v-6 M21 3l-7 7 M3 21l7-7"
        case "search":
            return "M11 3a8 8 0 1 0 0 16a8 8 0 1 0 0 -16 M21 21l-4.35-4.35"
        case "folder-plus":
            return "M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z M12 11v6 M9 14h6"
        case "refresh":
            return "M21 12a9 9 0 1 1-2.64-6.36L21 8 M21 3v5h-5"
        case "plus":
            return "M12 5v14 M5 12h14"
        case "info":
            return "M12 2a10 10 0 1 0 0 20a10 10 0 1 0 0 -20 M12 16v-4 M12 8h.01"
        case "edit":
            return "M12 20h9 M16.5 3.5a2.12 2.12 0 0 1 3 3L7 19l-4 1l1-4z"
        case "close":
            return "M18 6L6 18 M6 6l12 12"
        case "back":
            return "M19 12H5 M12 19l-7-7l7-7"
        case "arrow-up":
            return "M12 19V5 M6 11l6-6l6 6"
        case "arrow-down":
            return "M12 5v14 M6 13l6 6l6-6"
        case "palette":
            return "M12 2a10 10 0 0 0 0 20a2 2 0 0 0 2-2a2 2 0 0 1 2-2h1.5a4.5 4.5 0 0 0 0-9A10 10 0 0 0 12 2z M7.5 10.5h.01 M10.5 7.5h.01 M15 8h.01"
        case "nowplaying":
            return "M4 4h16a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2z M14 4v16"
        case "chart":
            return "M4 20h16 M7 20v-7 M12 20V6 M17 20v-11"
        case "shield":
            return "M12 22s8-4 8-10V5l-8-3l-8 3v7c0 6 8 10 8 10z M9 12l2 2l4-4"
        case "check":
            return "M20 6L9 17l-5-5"
        case "chevron-left":
            return "M15 18l-6-6l6-6"
        case "chevron-right":
            return "M9 18l6-6l-6-6"
        case "chevron-down":
            return "M6 9l6 6l6-6"
        case "chevron-up":
            return "M18 15l-6-6l-6 6"
        default:
            return "M12 2a10 10 0 1 0 0 20a10 10 0 1 0 0 -20"
        }
    }

    Shape {
        anchors.centerIn: parent
        width: 24
        height: 24
        scale: root.size / 24.0
        antialiasing: true
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            strokeColor: root.isFilled ? "transparent" : root.color
            fillColor: root.isFilled ? root.color : "transparent"
            strokeWidth: root.isFilled ? 0 : root.strokeWidth
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin

            PathSvg { path: root.svgPath }
        }
    }
}
