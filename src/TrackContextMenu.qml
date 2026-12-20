import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Unified right-click context menu for single or multi-selected tracks.
Menu {
    id: root
    objectName: "trackContextMenu"

    property var trackIds: []
    property real primaryTrackId: 0
    property string primaryTitle: ""
    property string primaryArtist: ""
    property string primaryAlbum: ""
    property bool primaryFavorite: false
    property bool primaryHidden: false
    property bool playlistMode: false
    property real playlistId: 0

    property color appBackground: theme.background
    property color panelColor: theme.background
    property color borderColor: Qt.alpha(theme.colors.selection, 0.72)
    property color appForeground: theme.foreground
    property color appAccent: theme.accent
    property color mutedColor: theme.colors.muted
    property color selectionColor: theme.colors.selection

    QtObject {
        id: trackMenuPalette
        property color foreground: root.appForeground
        property color accent: root.appAccent
    }

    signal playRequested(real trackId)
    signal goToAlbumRequested(real trackId)
    signal goToArtistRequested(string artist)
    signal infoRequested(real trackId)
    signal newPlaylistRequested(var trackIds)
    signal groupingRequested(var trackIds)
    signal hideRequested(real trackId)
    signal hideTracksRequested(var trackIds)
    signal manageHiddenRequested()

    readonly property bool isBulk: trackIds.length > 1
    readonly property int trackCount: trackIds.length > 0 ? trackIds.length : (primaryTrackId > 0 ? 1 : 0)

    function openForTracks(ids, trackId, title, artist, album, favorite, inPlaylist, plId) {
        trackIds = (ids && ids.length > 0) ? ids : (trackId > 0 ? [trackId] : [])
        primaryTrackId = trackId
        primaryTitle = title || ""
        primaryArtist = artist || ""
        primaryAlbum = album || ""
        primaryFavorite = favorite
        primaryHidden = trackId > 0 && backend.isTrackHidden(trackId)
        playlistMode = inPlaylist
        playlistId = plId || 0
        popup()
    }

    width: 226
    padding: 6
    topPadding: 6
    bottomPadding: 6

    background: Rectangle {
        implicitWidth: 226
        radius: 10
        color: root.panelColor
        border.color: root.borderColor
        border.width: 1
    }

    component StyledMenuItem: MenuItem {
        id: actionItem
        implicitHeight: visible ? 32 : 0
        height: visible ? 32 : 0
        leftPadding: 10
        rightPadding: 10
        topPadding: 0
        bottomPadding: 0
        HoverHandler {
            id: actionHover
            objectName: "contextActionHover"
            cursorShape: actionItem.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }
        background: Rectangle {
            radius: 6
            color: actionItem.enabled && (actionItem.highlighted || actionHover.hovered)
                   ? Qt.alpha(trackMenuPalette.accent, 0.24) : "transparent"
        }
        contentItem: Label {
            text: actionItem.text
            font.pixelSize: 12
            color: actionItem.enabled && (actionItem.highlighted || actionHover.hovered)
                   ? trackMenuPalette.accent : trackMenuPalette.foreground
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }
    }

    delegate: MenuItem {
        id: menuItem
        implicitHeight: visible ? 32 : 0
        height: visible ? 32 : 0
        leftPadding: 10
        rightPadding: 10
        topPadding: 0
        bottomPadding: 0
        font.pixelSize: 12
        HoverHandler {
            id: menuHover
            objectName: "contextSubmenuHover"
            cursorShape: menuItem.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }

        background: Rectangle {
            radius: 6
            color: menuItem.enabled && (menuItem.highlighted || menuHover.hovered) ? Qt.alpha(root.appAccent, 0.24) : "transparent"
        }

        contentItem: RowLayout {
            spacing: 8
            Label {
                Layout.fillWidth: true
                text: menuItem.text
                font.pixelSize: 12
                color: menuItem.enabled && (menuItem.highlighted || menuHover.hovered) ? root.appAccent : root.appForeground
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }
            Label {
                visible: menuItem.subMenu !== null
                text: "›"
                font.pixelSize: 14
                color: menuItem.enabled && (menuItem.highlighted || menuHover.hovered) ? root.appAccent : root.mutedColor
            }
        }
    }

    StyledMenuItem {
        objectName: "contextPlayNow"
        visible: !root.isBulk && root.primaryTrackId > 0
        text: qsTr("Play now")
        onTriggered: root.playRequested(root.primaryTrackId)
    }

    StyledMenuItem {
        objectName: "contextPlayNext"
        text: root.isBulk ? qsTr("Play %Ln tracks next", "", root.trackCount) : qsTr("Play next")
        onTriggered: backend.enqueueTracks(root.trackIds, true)
    }

    StyledMenuItem {
        objectName: "contextEnqueue"
        text: root.isBulk ? qsTr("Add %Ln tracks to queue", "", root.trackCount) : qsTr("Add to queue")
        onTriggered: backend.enqueueTracks(root.trackIds, false)
    }

    MenuSeparator {
        padding: 4
        contentItem: Rectangle {
            implicitHeight: 1
            color: root.borderColor
        }
    }

    Menu {
        id: playlistSubMenu
        title: qsTr("Add to playlist")
        width: 210
        padding: 6

        background: Rectangle {
            implicitWidth: 210
            radius: 10
            color: root.panelColor
            border.color: root.borderColor
            border.width: 1
        }

        delegate: MenuItem {
            id: subItem
            implicitHeight: 30
            leftPadding: 10
            rightPadding: 10
            HoverHandler { id: subHover; cursorShape: subItem.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
            background: Rectangle {
                radius: 6
                color: subItem.enabled && (subItem.highlighted || subHover.hovered) ? Qt.alpha(root.appAccent, 0.24) : "transparent"
            }
            contentItem: Label {
                text: subItem.text
                font.pixelSize: 12
                color: subItem.enabled && (subItem.highlighted || subHover.hovered) ? root.appAccent : root.appForeground
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }
        }

        Instantiator {
            model: backend.playlistsModel
            delegate: StyledMenuItem {
                required property var playlistId
                required property string name
                text: name
                onTriggered: backend.addTracksToPlaylist(playlistId, root.trackIds)
            }
            onObjectAdded: (index, object) => playlistSubMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => playlistSubMenu.removeItem(object)
        }

        MenuSeparator {
            visible: backend.playlistsModel.count > 0
            padding: 4
            contentItem: Rectangle {
                implicitHeight: 1
                color: root.borderColor
            }
        }

        StyledMenuItem {
            text: qsTr("+ New playlist")
            onTriggered: root.newPlaylistRequested(root.trackIds)
        }
    }

    StyledMenuItem {
        objectName: "contextFavorite"
        text: root.isBulk
              ? qsTr("Add to favorites")
              : (root.primaryFavorite ? qsTr("Remove from favorites") : qsTr("Add to favorites"))
        onTriggered: {
            if (root.isBulk)
                backend.setTracksFavorite(root.trackIds, true)
            else
                backend.toggleFavorite(root.primaryTrackId)
        }
    }

    StyledMenuItem {
        visible: root.playlistMode && root.playlistId > 0
        text: qsTr("Remove from playlist")
        onTriggered: {
            for (let i = 0; i < root.trackIds.length; ++i)
                backend.removeFromPlaylist(root.playlistId, root.trackIds[i])
        }
    }

    MenuSeparator {
        visible: !root.isBulk
        padding: 4
        contentItem: Rectangle {
            implicitHeight: 1
            color: root.borderColor
        }
    }

    StyledMenuItem {
        objectName: "contextGoToAlbum"
        visible: !root.isBulk && root.primaryAlbum !== ""
        text: qsTr("Go to album")
        onTriggered: root.goToAlbumRequested(root.primaryTrackId)
    }

    StyledMenuItem {
        visible: !root.isBulk && root.primaryArtist !== ""
        text: qsTr("Go to artist")
        onTriggered: root.goToArtistRequested(root.primaryArtist)
    }

    StyledMenuItem {
        objectName: "contextAlbumArtistGrouping"
        enabled: root.trackCount > 0
        text: qsTr("Group album artist…")
        onTriggered: root.groupingRequested(root.trackIds.slice())
    }

    StyledMenuItem {
        objectName: "contextTrackInfo"
        visible: !root.isBulk && root.primaryTrackId > 0
        text: qsTr("Track info & tags")
        onTriggered: root.infoRequested(root.primaryTrackId)
    }

    StyledMenuItem {
        visible: !root.isBulk && root.primaryTrackId > 0
        text: qsTr("Show in folder")
        onTriggered: backend.revealTrackInFolder(root.primaryTrackId)
    }

    MenuSeparator {
        visible: root.trackCount > 0
        padding: 4
        contentItem: Rectangle {
            implicitHeight: 1
            color: root.borderColor
        }
    }

    StyledMenuItem {
        objectName: "contextHideFromLibrary"
        visible: (root.isBulk && root.trackCount > 1) || (!root.isBulk && root.primaryTrackId > 0 && !root.primaryHidden)
        text: root.isBulk ? qsTr("Hide %Ln tracks from library…", "", root.trackCount) : qsTr("Hide from library…")
        onTriggered: {
            if (root.isBulk)
                root.hideTracksRequested(root.trackIds.slice())
            else
                root.hideRequested(root.primaryTrackId)
        }
    }

    StyledMenuItem {
        objectName: "contextManageHidden"
        visible: !root.isBulk && root.primaryTrackId > 0 && root.primaryHidden
        text: qsTr("Manage hidden tracks…")
        onTriggered: root.manageHiddenRequested()
    }
}
