import QtQuick

Rectangle {
    id: root

    property string artworkUrl: ""
    property string accentColor: ""
    property color fallbackAccent: theme.accent
    property real cornerRadius: 6
    property int glyphSize: 16
    property int decodeSize: 128

    radius: cornerRadius
    clip: true
    color: {
        if (accentColor !== "")
            return Qt.darker(accentColor, 1.8)
        return theme.light ? Qt.darker(theme.background, 1.08) : Qt.lighter(theme.background, 1.35)
    }
    border.color: Qt.alpha(accentColor !== "" ? accentColor : fallbackAccent, 0.28)
    border.width: 1

    Icon {
        anchors.centerIn: parent
        visible: root.artworkUrl === "" || coverImage.status === Image.Error || coverImage.status === Image.Null
        name: "music"
        size: root.glyphSize
        color: root.accentColor !== "" ? root.accentColor : root.fallbackAccent
    }

    Image {
        id: coverImage
        anchors.fill: parent
        source: root.artworkUrl
        asynchronous: true
        cache: true
        fillMode: Image.PreserveAspectCrop
        sourceSize.width: root.decodeSize
        sourceSize.height: root.decodeSize
        visible: status === Image.Ready
    }
}
