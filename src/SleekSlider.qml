import QtQuick
import QtQuick.Controls

// Spotify / Apple Music-inspired sleek slider with accent highlight and hover-revealed handle.
Slider {
    id: control

    property color accentColor: theme.accent
    property color trackColor: Qt.alpha(theme.foreground, 0.16)
    property color handleBorderColor: Qt.alpha(theme.background, 0.65)

    implicitHeight: 20
    topPadding: 2
    bottomPadding: 2
    leftPadding: 6
    rightPadding: 6

    HoverHandler {
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    background: Rectangle {
        x: control.leftPadding
        y: control.topPadding + control.availableHeight / 2 - height / 2
        width: control.availableWidth
        height: control.hovered || control.pressed || control.activeFocus ? 5 : 3.5
        radius: height / 2
        color: control.trackColor

        Rectangle {
            width: control.visualPosition * parent.width
            height: parent.height
            radius: parent.radius
            color: control.enabled ? control.accentColor : Qt.alpha(control.accentColor, 0.35)
        }
    }

    handle: Rectangle {
        x: control.leftPadding + control.visualPosition * (control.availableWidth - width)
        y: control.topPadding + control.availableHeight / 2 - height / 2
        implicitWidth: 12
        implicitHeight: 12
        radius: 6
        color: control.accentColor
        border.color: control.activeFocus ? theme.foreground : control.handleBorderColor
        border.width: control.activeFocus ? 2 : 1
        visible: control.enabled && (control.hovered || control.pressed || control.activeFocus)
    }
}
