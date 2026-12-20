import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Unified right-click context menu for single or multi-selected tracks.
Menu {
    id: menu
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
        property color foreground: menu.appForeground
        property color accent: menu.appAccent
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
        color: menu.panelColor
        border.color: menu.borderColor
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
            color: menuItem.enabled && (menuItem.highlighted || menuHover.hovered) ? Qt.alpha(menu.appAccent, 0.24) : "transparent"
        }

        contentItem: RowLayout {
            spacing: 8
            Label {
                Layout.fillWidth: true
                text: menuItem.text
                font.pixelSize: 12
                color: menuItem.enabled && (menuItem.highlighted || menuHover.hovered) ? menu.appAccent : menu.appForeground
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }
            Label {
                visible: menuItem.subMenu !== null
                text: "›"
                font.pixelSize: 14
                color: menuItem.enabled && (menuItem.highlighted || menuHover.hovered) ? menu.appAccent : menu.mutedColor
            }
        }
    }

    StyledMenuItem {
        objectName: "contextPlayNow"
        visible: !menu.isBulk && menu.primaryTrackId > 0
        text: qsTr("Play now")
        onTriggered: menu.playRequested(menu.primaryTrackId)
    }

    StyledMenuItem {
        objectName: "contextPlayNext"
        text: menu.isBulk ? qsTr("Play %Ln tracks next", "", menu.trackCount) : qsTr("Play next")
        onTriggered: backend.enqueueTracks(menu.trackIds, true)
    }

    StyledMenuItem {
        objectName: "contextEnqueue"
        text: menu.isBulk ? qsTr("Add %Ln tracks to queue", "", menu.trackCount) : qsTr("Add to queue")
        onTriggered: backend.enqueueTracks(menu.trackIds, false)
    }

    MenuSeparator {
        padding: 4
        contentItem: Rectangle {
            implicitHeight: 1
            color: menu.borderColor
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
            color: menu.panelColor
            border.color: menu.borderColor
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
                color: subItem.enabled && (subItem.highlighted || subHover.hovered) ? Qt.alpha(menu.appAccent, 0.24) : "transparent"
            }
            contentItem: Label {
                text: subItem.text
                font.pixelSize: 12
                color: subItem.enabled && (subItem.highlighted || subHover.hovered) ? menu.appAccent : menu.appForeground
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
                onTriggered: backend.addTracksToPlaylist(playlistId, menu.trackIds)
            }
            onObjectAdded: (index, object) => playlistSubMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => playlistSubMenu.removeItem(object)
        }

        MenuSeparator {
            visible: backend.playlistsModel.count > 0
            padding: 4
            contentItem: Rectangle {
                implicitHeight: 1
                color: menu.borderColor
            }
        }

        StyledMenuItem {
            text: qsTr("+ New playlist")
            onTriggered: menu.newPlaylistRequested(menu.trackIds)
        }
    }

    StyledMenuItem {
        objectName: "contextFavorite"
        text: menu.isBulk
              ? qsTr("Add to favorites")
              : (menu.primaryFavorite ? qsTr("Remove from favorites") : qsTr("Add to favorites"))
        onTriggered: {
            if (menu.isBulk)
                backend.setTracksFavorite(menu.trackIds, true)
            else
                backend.toggleFavorite(menu.primaryTrackId)
        }
    }

    StyledMenuItem {
        visible: menu.playlistMode && menu.playlistId > 0
        text: qsTr("Remove from playlist")
        onTriggered: {
            for (let i = 0; i < menu.trackIds.length; ++i)
                backend.removeFromPlaylist(menu.playlistId, menu.trackIds[i])
        }
    }

    MenuSeparator {
        visible: !menu.isBulk
        padding: 4
        contentItem: Rectangle {
            implicitHeight: 1
            color: menu.borderColor
        }
    }

    StyledMenuItem {
        objectName: "contextGoToAlbum"
        visible: !menu.isBulk && menu.primaryAlbum !== ""
        text: qsTr("Go to album")
        onTriggered: menu.goToAlbumRequested(menu.primaryTrackId)
    }

    StyledMenuItem {
        visible: !menu.isBulk && menu.primaryArtist !== ""
        text: qsTr("Go to artist")
        onTriggered: menu.goToArtistRequested(menu.primaryArtist)
    }

    StyledMenuItem {
        objectName: "contextAlbumArtistGrouping"
        enabled: menu.trackCount > 0
        text: qsTr("Group album artist…")
        onTriggered: menu.groupingRequested(menu.trackIds.slice())
    }

    StyledMenuItem {
        objectName: "contextTrackInfo"
        visible: !menu.isBulk && menu.primaryTrackId > 0
        text: qsTr("Track info & tags")
        onTriggered: menu.infoRequested(menu.primaryTrackId)
    }

    StyledMenuItem {
        visible: !menu.isBulk && menu.primaryTrackId > 0
        text: qsTr("Show in folder")
        onTriggered: backend.revealTrackInFolder(menu.primaryTrackId)
    }

    MenuSeparator {
        visible: menu.trackCount > 0
        padding: 4
        contentItem: Rectangle {
            implicitHeight: 1
            color: menu.borderColor
        }
    }

    StyledMenuItem {
        objectName: "contextHideFromLibrary"
        visible: (menu.isBulk && menu.trackCount > 1) || (!menu.isBulk && menu.primaryTrackId > 0 && !menu.primaryHidden)
        text: menu.isBulk ? qsTr("Hide %Ln tracks from library…", "", menu.trackCount) : qsTr("Hide from library…")
        onTriggered: {
            if (menu.isBulk)
                menu.hideTracksRequested(menu.trackIds.slice())
            else
                menu.hideRequested(menu.primaryTrackId)
        }
    }

    StyledMenuItem {
        objectName: "contextManageHidden"
        visible: !menu.isBulk && menu.primaryTrackId > 0 && menu.primaryHidden
        text: qsTr("Manage hidden tracks…")
        onTriggered: menu.manageHiddenRequested()
    }
}
