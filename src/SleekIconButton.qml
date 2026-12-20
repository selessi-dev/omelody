import QtQuick
import QtQuick.Controls

// Compact circular/rounded icon button with smooth hover fill and tactile press animation.
AbstractButton {
    id: root

    property string iconName: ""
    property int iconSize: 15
    property bool active: false
    property string tooltipText: ""
    property int cornerRadius: Math.round(Math.min(width, height) / 2)
    property color accentColor: theme.accent
    property color foregroundColor: theme.foreground
    property color mutedColor: theme.colors.muted
    property color customIconColor: "transparent"
    property bool reducedMotion: backend ? backend.reducedMotion : false

    readonly property int animDuration: root.reducedMotion ? 0 : 130
    readonly property color resolvedIconColor: {
        if (root.customIconColor.a > 0)
            return root.customIconColor
        if (root.active)
            return root.accentColor
        return root.hovered ? root.foregroundColor : root.mutedColor
    }

    focusPolicy: Qt.NoFocus
    hoverEnabled: true
    topInset: 0
    bottomInset: 0
    leftInset: 0
    rightInset: 0
    padding: 0
    implicitWidth: 30
    implicitHeight: 30
    opacity: root.enabled ? 1.0 : 0.4

    scale: (!root.reducedMotion && root.down && root.enabled) ? 0.90 : 1.0
    Behavior on scale {
        NumberAnimation {
            duration: root.reducedMotion ? 0 : 100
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
        border.width: root.activeFocus ? 2 : 0
        border.color: root.accentColor
        color: {
            if (root.down)
                return root.active ? Qt.alpha(root.accentColor, 0.24) : Qt.alpha(root.foregroundColor, 0.14)
            if (root.hovered)
                return root.active ? Qt.alpha(root.accentColor, 0.18) : Qt.alpha(root.foregroundColor, 0.09)
            return root.active ? Qt.alpha(root.accentColor, 0.12) : "transparent"
        }

        Behavior on color {
            ColorAnimation {
                duration: root.animDuration
                easing.type: Easing.OutCubic
            }
        }
    }

    contentItem: Item {
        Icon {
            anchors.centerIn: parent
            name: root.iconName
            size: root.iconSize
            color: root.resolvedIconColor
        }
    }
}
