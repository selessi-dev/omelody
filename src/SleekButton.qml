import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Sleek, low-profile button with zero Material insets, crisp hairline borders,
// centered icon/label/swatch content, and smooth hover & press animations.
AbstractButton {
    id: root

    // "subtle" | "primary" | "pill" | "ghost"
    property string variant: "subtle"
    property bool active: false
    property string iconName: ""
    property int iconSize: 14
    property color iconColor: resolvedContentColor
    property bool useCustomIconColor: false
    property int fontSize: variant === "pill" ? 12 : 12
    property bool boldText: active || variant === "primary"
    property string tooltipText: ""
    property int cornerRadius: variant === "pill" ? Math.round(height / 2) : 8

    // Optional two-stop circular swatch (used by Visualizer Studio palette pills & accent picker)
    property bool showSwatch: false
    property color swatchStart: accentColor
    property color swatchEnd: accentColor

    property color accentColor: theme.accent
    property color accentForeground: theme.accentForeground
    property color foregroundColor: theme.foreground
    property color mutedColor: theme.colors.muted
    property bool reducedMotion: backend ? backend.reducedMotion : false

    readonly property bool isHighlighted: root.active || root.variant === "primary"
    readonly property int animDuration: root.reducedMotion ? 0 : 140
    readonly property color resolvedContentColor: {
        if (root.isHighlighted)
            return root.accentForeground
        if (root.variant === "ghost")
            return root.hovered ? root.foregroundColor : root.mutedColor
        return root.foregroundColor
    }
    readonly property color resolvedFillColor: {
        if (root.isHighlighted) {
            if (root.down)
                return Qt.darker(root.accentColor, 1.12)
            if (root.hovered)
                return Qt.lighter(root.accentColor, 1.08)
            return root.accentColor
        }
        if (root.variant === "ghost") {
            if (root.down)
                return Qt.alpha(root.foregroundColor, 0.13)
            if (root.hovered)
                return Qt.alpha(root.foregroundColor, 0.08)
            return "transparent"
        }
        if (root.variant === "pill") {
            if (root.down)
                return Qt.alpha(root.foregroundColor, 0.14)
            if (root.hovered)
                return Qt.alpha(root.foregroundColor, 0.10)
            return Qt.alpha(root.foregroundColor, 0.05)
        }
        // subtle
        if (root.down)
            return Qt.alpha(root.foregroundColor, 0.15)
        if (root.hovered)
            return Qt.alpha(root.foregroundColor, 0.11)
        return Qt.alpha(root.foregroundColor, 0.065)
    }
    readonly property color resolvedBorderColor: {
        if (root.isHighlighted)
            return Qt.alpha(root.accentColor, root.hovered ? 0.95 : 0.75)
        if (root.variant === "ghost")
            return root.hovered ? Qt.alpha(root.foregroundColor, 0.10) : "transparent"
        return Qt.alpha(root.foregroundColor, root.hovered ? 0.22 : 0.11)
    }

    focusPolicy: Qt.NoFocus
    hoverEnabled: true
    topInset: 0
    bottomInset: 0
    leftInset: 0
    rightInset: 0
    padding: 0
    horizontalPadding: root.variant === "pill" ? 11 : (root.variant === "ghost" ? 8 : 12)
    verticalPadding: 0
    implicitHeight: root.variant === "pill" ? 30 : (root.variant === "ghost" ? 28 : 32)
    implicitWidth: root.leftPadding + root.rightPadding
                   + (root.showSwatch ? 11 : 0)
                   + (root.iconName !== "" ? root.iconSize : 0)
                   + (root.text !== "" ? labelText.implicitWidth : 0)
                   + ((root.showSwatch ? 1 : 0) + (root.iconName !== "" ? 1 : 0) + (root.text !== "" ? 1 : 0) > 1
                      ? ((root.showSwatch ? 1 : 0) + (root.iconName !== "" ? 1 : 0) + (root.text !== "" ? 1 : 0) - 1) * 6
                      : 0)
    opacity: root.enabled ? 1.0 : 0.42

    scale: (!root.reducedMotion && root.down && root.enabled) ? 0.96 : 1.0
    Behavior on scale {
        NumberAnimation {
            duration: root.reducedMotion ? 0 : 110
            easing.type: Easing.OutCubic
        }
    }
    Behavior on opacity {
        NumberAnimation {
            duration: root.animDuration
            easing.type: Easing.OutCubic
        }
    }

    ToolTip.visible: root.hovered && root.tooltipText !== ""
    ToolTip.delay: 420
    ToolTip.text: root.tooltipText

    HoverHandler {
        cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    Keys.onReturnPressed: if (root.enabled) root.clicked()
    Keys.onSpacePressed: if (root.enabled) root.clicked()
    Keys.onShortcutOverride: function(event) {
        if (event.key === Qt.Key_Space && root.activeFocus)
            event.accepted = true
    }

    background: Rectangle {
        radius: root.cornerRadius
        color: root.resolvedFillColor
        border.width: root.activeFocus ? 2 : (root.variant === "ghost" && !root.hovered ? 0 : 1)
        border.color: root.activeFocus
                      ? (root.isHighlighted ? root.foregroundColor : root.accentColor)
                      : root.resolvedBorderColor

        Behavior on color {
            ColorAnimation {
                duration: root.animDuration
                easing.type: Easing.OutCubic
            }
        }
        Behavior on border.color {
            ColorAnimation {
                duration: root.animDuration
                easing.type: Easing.OutCubic
            }
        }
    }

    contentItem: Item {
        implicitWidth: contentRow.implicitWidth
        implicitHeight: contentRow.implicitHeight

        Row {
            id: contentRow
            anchors.centerIn: parent
            spacing: 6

            Rectangle {
                visible: root.showSwatch
                anchors.verticalCenter: parent.verticalCenter
                width: 11
                height: 11
                radius: 5.5
                border.width: 1
                border.color: root.isHighlighted ? Qt.alpha(root.accentForeground, 0.7) : Qt.alpha(root.foregroundColor, 0.25)
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: root.swatchStart }
                    GradientStop { position: 1.0; color: root.swatchEnd }
                }
            }

            Icon {
                visible: root.iconName !== ""
                anchors.verticalCenter: parent.verticalCenter
                name: root.iconName
                size: root.iconSize
                color: root.useCustomIconColor ? root.iconColor : root.resolvedContentColor
            }

            Label {
                id: labelText
                visible: root.text !== ""
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, Math.max(0, root.width - root.leftPadding - root.rightPadding
                                                        - (root.iconName !== "" ? root.iconSize + 6 : 0)
                                                        - (root.showSwatch ? 17 : 0)))
                text: root.text
                font.pixelSize: root.fontSize
                font.weight: root.boldText ? Font.DemiBold : Font.Medium
                color: root.resolvedContentColor
                elide: Text.ElideRight

                Behavior on color {
                    ColorAnimation {
                        duration: root.animDuration
                        easing.type: Easing.OutCubic
                    }
                }
            }
        }
    }
}
