import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// YouTube Music-inspired expandable Now Playing + Stylized Queue sheet that rises from the bottom player bar.
Rectangle {
    id: root

    property color appBackground: theme.background
    property color panelColor: theme.background
    property color surfaceColor: theme.background
    property color borderColor: Qt.alpha(theme.colors.selection, 0.75)
    property color appAccent: theme.accent
    property color appAccentForeground: theme.accentForeground
    property color appForeground: theme.foreground
    property color mutedColor: theme.colors.muted
    property bool appLight: theme.light
    property bool compactLayout: false
    property int activeTab: 0 // 0 = Up next, 1 = Lyrics

    signal closeRequested()
    signal openEqRequested()
    signal openInfoRequested(real trackId)
    signal openArtistRequested(string artist)
    signal openAlbumRequested(string title, string artist)
    signal contextMenuRequested()

    readonly property color heroAccent: backend.currentArtworkAccent !== "" ? backend.currentArtworkAccent : root.appAccent

    color: root.appBackground
    clip: true

    // Swallow background clicks so they never pass through to the library underneath
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
    }

    // Subtle artwork-tinted ambient backdrop
    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.alpha(root.heroAccent, 0.16) }
            GradientStop { position: 0.45; color: Qt.alpha(root.heroAccent, 0.05) }
            GradientStop { position: 1.0; color: "transparent" }
        }
    }

    // Top hairline separator
    Rectangle {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 1
        color: root.borderColor
    }

    function formatTime(seconds) {
        if (seconds === undefined || seconds === null || seconds < 0 || isNaN(seconds))
            return ""
        const total = Math.floor(seconds)
        const mins = Math.floor(total / 60)
        const secs = total % 60
        return mins + ":" + (secs < 10 ? "0" + secs : "" + secs)
    }

    function centerActiveLyricLine(animated) {
        if (root.activeTab !== 1 || !sheetLyricsList.visible)
            return
        const idx = backend.lyricsModel.activeIndex
        if (idx < 0 || idx >= sheetLyricsList.count)
            return
        const item = sheetLyricsList.itemAtIndex(idx)
        if (item) {
            const desiredY = item.y + item.height * 0.5 - sheetLyricsList.height * 0.38
            if (animated && !backend.reducedMotion)
                sheetLyricsScroll.scrollTo(desiredY, 380)
            else
                sheetLyricsScroll.scrollTo(desiredY, 0)
        } else {
            sheetLyricsScroll.cancel()
            sheetLyricsList.positionViewAtIndex(idx, ListView.Center)
        }
    }

    onActiveTabChanged: {
        if (activeTab === 1)
            Qt.callLater(() => root.centerActiveLyricLine(false))
    }

    Connections {
        target: backend.lyricsModel
        function onActiveIndexChanged() {
            if (root.visible && root.activeTab === 1)
                root.centerActiveLyricLine(true)
        }
        function onChanged() {
            if (root.visible && root.activeTab === 1)
                Qt.callLater(() => root.centerActiveLyricLine(false))
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: root.compactLayout ? 16 : 28
        spacing: root.compactLayout ? 14 : 20

        // Sheet header bar
        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Label {
                text: qsTr("Now playing")
                font.pixelSize: 15
                font.bold: true
                color: root.appForeground
            }

            Rectangle {
                visible: backend.activeMixId !== ""
                radius: 10
                color: Qt.alpha(root.appAccent, 0.18)
                border.width: 1
                border.color: Qt.alpha(root.appAccent, 0.40)
                implicitWidth: mixPillLbl.implicitWidth + 16
                implicitHeight: 22
                Label {
                    id: mixPillLbl
                    anchors.centerIn: parent
                    text: backend.activeMixId === "supermix" ? qsTr("Supermix")
                        : (backend.activeMixId === "replay" ? qsTr("Replay Mix") : qsTr("Discover Mix"))
                    font.pixelSize: 11
                    font.bold: true
                    color: root.appAccent
                }
            }

            Item { Layout.fillWidth: true }

            SleekButton {
                text: qsTr("Equalizer")
                iconName: "eq"
                variant: "subtle"
                active: backend.eqEnabled
                focusPolicy: Qt.TabFocus
                activeFocusOnTab: true
                accentColor: root.appAccent
                accentForeground: root.appAccentForeground
                foregroundColor: root.appForeground
                mutedColor: root.mutedColor
                reducedMotion: backend.reducedMotion
                onClicked: root.openEqRequested()
            }

            SleekIconButton {
                Layout.preferredWidth: 32
                Layout.preferredHeight: 32
                enabled: backend.hasCurrentTrack
                focusPolicy: Qt.TabFocus
                iconName: "info"
                iconSize: 15
                tooltipText: qsTr("Track info & tags")
                accentColor: root.appAccent
                foregroundColor: root.appForeground
                mutedColor: root.mutedColor
                reducedMotion: backend.reducedMotion
                onClicked: root.openInfoRequested(backend.currentTrackId)
            }

            SleekIconButton {
                Layout.preferredWidth: 32
                Layout.preferredHeight: 32
                focusPolicy: Qt.TabFocus
                iconName: "close"
                iconSize: 15
                tooltipText: qsTr("Close")
                accentColor: root.appAccent
                foregroundColor: root.appForeground
                mutedColor: root.mutedColor
                reducedMotion: backend.reducedMotion
                onClicked: root.closeRequested()
            }
        }

        // Main split stage: Hero Artwork (left) + Stylized Queue & Lyrics (right)
        GridLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            columns: root.width >= 760 ? 2 : 1
            columnSpacing: 32
            rowSpacing: 20

            // Left: Focal Album Art + Track Details
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: root.width >= 760
                Layout.preferredWidth: root.width >= 760 ? root.width * 0.48 : root.width
                spacing: 16

                Item { Layout.fillHeight: root.width >= 760 }

                CoverArt {
                    id: heroArt
                    Layout.alignment: Qt.AlignHCenter
                    readonly property real artSize: root.width >= 760
                        ? Math.max(200, Math.min(360, root.height - 230, root.width * 0.36))
                        : Math.max(150, Math.min(220, root.height * 0.28))
                    Layout.preferredWidth: artSize
                    Layout.preferredHeight: artSize
                    artworkUrl: backend.currentArtworkUrl
                    accentColor: backend.currentArtworkAccent
                    fallbackAccent: root.appAccent
                    cornerRadius: 14
                    glyphSize: 64
                    decodeSize: 512

                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.RightButton
                        onClicked: root.contextMenuRequested()
                    }
                }

                ColumnLayout {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: Math.min(380, parent.width)
                    Layout.fillWidth: root.width < 760
                    spacing: 4

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Label {
                            Layout.fillWidth: true
                            text: backend.hasCurrentTrack ? backend.currentTitle : qsTr("Nothing playing")
                            font.pixelSize: 20
                            font.bold: true
                            color: root.appForeground
                            elide: Text.ElideRight
                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.RightButton
                                onClicked: root.contextMenuRequested()
                            }
                        }

                        SleekIconButton {
                            objectName: "nowPlayingFavoriteButton"
                            Layout.preferredWidth: 34
                            Layout.preferredHeight: 34
                            enabled: backend.currentTrackInLibrary
                            focusPolicy: Qt.TabFocus
                            iconName: backend.currentTrackFavorite ? "heart-filled" : "heart"
                            iconSize: 17
                            active: backend.currentTrackFavorite
                            tooltipText: active ? qsTr("Remove from favorites") : qsTr("Add to favorites")
                            Accessible.name: tooltipText
                            accentColor: root.appAccent
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: backend.reducedMotion
                            onClicked: backend.toggleFavorite(backend.currentTrackId)
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Label {
                            text: backend.hasCurrentTrack
                                  ? (backend.currentArtist !== "" ? backend.currentArtist : qsTr("Unknown artist"))
                                  : qsTr("Choose a track from your library")
                            font.pixelSize: 14
                            color: artistHover.hovered && backend.currentArtist !== "" ? root.appAccent : root.mutedColor
                            elide: Text.ElideRight
                            Layout.maximumWidth: 220
                            HoverHandler { id: artistHover; cursorShape: backend.currentArtist !== "" ? Qt.PointingHandCursor : Qt.ArrowCursor }
                            TapHandler {
                                enabled: backend.currentArtist !== ""
                                onTapped: {
                                    root.openArtistRequested(backend.currentArtist)
                                    root.closeRequested()
                                }
                            }
                        }

                        Label {
                            visible: backend.hasCurrentTrack && backend.currentAlbum !== ""
                            text: "·"
                            font.pixelSize: 14
                            color: root.mutedColor
                        }

                        Label {
                            visible: backend.hasCurrentTrack && backend.currentAlbum !== ""
                            Layout.fillWidth: true
                            text: backend.currentAlbum
                            font.pixelSize: 14
                            color: albumHover.hovered ? root.appAccent : root.mutedColor
                            elide: Text.ElideRight
                            HoverHandler { id: albumHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler {
                                onTapped: {
                                    root.openAlbumRequested(backend.currentAlbum, backend.currentArtist)
                                    root.closeRequested()
                                }
                            }
                        }
                    }

                    RowLayout {
                        visible: backend.hasCurrentTrack && backend.currentAudioBadge !== ""
                        Layout.topMargin: 4
                        spacing: 8

                        Rectangle {
                            implicitWidth: npBadgeLbl.implicitWidth + 14
                            implicitHeight: 22
                            radius: 11
                            color: backend.currentIsLossless
                                   ? Qt.alpha(root.appAccent, 0.16)
                                   : Qt.alpha(root.appForeground, 0.08)
                            border.width: 1
                            border.color: backend.currentIsLossless
                                          ? Qt.alpha(root.appAccent, 0.36)
                                          : Qt.alpha(root.appForeground, 0.12)
                            Label {
                                id: npBadgeLbl
                                anchors.centerIn: parent
                                text: backend.currentAudioBadge
                                font.pixelSize: 10
                                font.bold: true
                                color: backend.currentIsLossless ? root.appAccent : root.mutedColor
                            }
                        }
                    }

                    Rectangle {
                        visible: backend.activeMixAdaptation !== ""
                        Layout.fillWidth: true
                        Layout.topMargin: 6
                        radius: 8
                        color: Qt.alpha(root.appAccent, 0.14)
                        border.width: 1
                        border.color: Qt.alpha(root.appAccent, 0.32)
                        implicitHeight: sheetAdaptLbl.implicitHeight + 12
                        Label {
                            id: sheetAdaptLbl
                            anchors.fill: parent
                            anchors.margins: 6
                            leftPadding: 4
                            rightPadding: 4
                            text: backend.activeMixAdaptation
                            color: root.appForeground
                            font.pixelSize: 11
                            wrapMode: Text.WordWrap
                        }
                    }
                }

                Item { Layout.fillHeight: root.width >= 760 }
            }

            // Right: Stylized Up Next Queue & Lyrics Panel
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredWidth: root.width >= 760 ? root.width * 0.44 : root.width
                radius: 14
                color: Qt.alpha(root.panelColor, 0.88)
                border.width: 1
                border.color: root.borderColor

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 12

                    // Segmented tab bar (Up next / Lyrics)
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        SleekButton {
                            text: qsTr("Up next") + " (" + backend.queueModel.count + ")"
                            variant: "pill"
                            active: root.activeTab === 0
                            focusPolicy: Qt.TabFocus
                            activeFocusOnTab: true
                            accentColor: root.appAccent
                            accentForeground: root.appAccentForeground
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: backend.reducedMotion
                            onClicked: root.activeTab = 0
                        }

                        SleekButton {
                            text: qsTr("Lyrics")
                            variant: "pill"
                            active: root.activeTab === 1
                            focusPolicy: Qt.TabFocus
                            activeFocusOnTab: true
                            accentColor: root.appAccent
                            accentForeground: root.appAccentForeground
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: backend.reducedMotion
                            onClicked: root.activeTab = 1
                        }

                        Item { Layout.fillWidth: true }

                        SleekButton {
                            visible: root.activeTab === 0 && backend.queueModel.count > 0
                            text: qsTr("Clear")
                            variant: "ghost"
                            focusPolicy: Qt.TabFocus
                            activeFocusOnTab: true
                            accentColor: root.appAccent
                            accentForeground: root.appAccentForeground
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: backend.reducedMotion
                            onClicked: backend.clearQueue()
                        }

                        Rectangle {
                            visible: root.activeTab === 1 && backend.lyricsModel.hasLyrics
                            implicitWidth: sheetSyncLbl.implicitWidth + 14
                            implicitHeight: 22
                            radius: 11
                            color: backend.lyricsModel.synced
                                   ? Qt.alpha(root.appAccent, 0.16)
                                   : Qt.alpha(root.appForeground, 0.08)
                            border.width: 1
                            border.color: backend.lyricsModel.synced
                                          ? Qt.alpha(root.appAccent, 0.38)
                                          : Qt.alpha(root.appForeground, 0.12)
                            Label {
                                id: sheetSyncLbl
                                anchors.centerIn: parent
                                text: backend.lyricsModel.synced ? qsTr("Synced") : qsTr("Plain")
                                font.pixelSize: 10
                                font.bold: true
                                color: backend.lyricsModel.synced ? root.appAccent : root.mutedColor
                            }
                        }

                        SleekIconButton {
                            visible: root.activeTab === 1 && backend.hasCurrentTrack
                            enabled: !backend.fetchingLyrics
                            Layout.preferredWidth: 28
                            Layout.preferredHeight: 28
                            focusPolicy: Qt.TabFocus
                            iconName: "refresh"
                            iconSize: 14
                            tooltipText: qsTr("Fetch synced lyrics")
                            accentColor: root.appAccent
                            foregroundColor: root.appAccent
                            mutedColor: root.mutedColor
                            reducedMotion: backend.reducedMotion
                            onClicked: backend.fetchLyricsForCurrentTrack()
                        }
                    }

                    // Tab 0: Stylized Up Next Queue List
                    ListView {
                        id: sheetQueueList
                        objectName: "nowPlayingQueueList"
                        visible: root.activeTab === 0
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 4
                        cacheBuffer: 480
                        model: backend.queueModel
                        ScrollBar.vertical: LibraryScrollBar {
                            flickable: sheetQueueList
                            accentColor: root.appAccent
                            foregroundColor: root.appForeground
                        }
                        SmoothWheelScroll {
                            flickable: sheetQueueList
                            reducedMotion: backend.reducedMotion
                        }

                        onVisibleChanged: {
                            if (visible && backend.currentQueueIndex >= 0 && backend.currentQueueIndex < count)
                                Qt.callLater(() => positionViewAtIndex(backend.currentQueueIndex, ListView.Center))
                        }

                        delegate: Rectangle {
                            id: qRow
                            required property int index
                            required property var queueItemId
                            required property var trackId
                            required property string title
                            required property string artist
                            required property string artworkUrl
                            required property string artworkAccent
                            required property int durationSeconds
                            readonly property bool isCurrent: qRow.queueItemId === backend.currentQueueItemId

                            width: sheetQueueList.width - 10
                            height: 54
                            radius: 8
                            color: qRow.isCurrent
                                   ? Qt.alpha(root.appAccent, 0.16)
                                   : (qHover.hovered ? root.surfaceColor : "transparent")
                            border.width: qRow.isCurrent ? 1 : 0
                            border.color: Qt.alpha(root.appAccent, 0.36)

                            HoverHandler { id: qHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler {
                                onTapped: backend.playQueueItem(qRow.queueItemId)
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 8
                                spacing: 10

                                CoverArt {
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    artworkUrl: qRow.artworkUrl
                                    accentColor: qRow.artworkAccent
                                    fallbackAccent: root.appAccent
                                    cornerRadius: 6
                                    glyphSize: 14
                                    decodeSize: 76
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1

                                    Label {
                                        Layout.fillWidth: true
                                        text: qRow.title
                                        font.pixelSize: 13
                                        font.bold: qRow.isCurrent
                                        color: qRow.isCurrent ? root.appAccent : root.appForeground
                                        elide: Text.ElideRight
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        text: qRow.artist !== "" ? qRow.artist : qsTr("Unknown artist")
                                        font.pixelSize: 11
                                        color: root.mutedColor
                                        elide: Text.ElideRight
                                    }
                                }

                                Label {
                                    visible: !qHover.hovered
                                    text: root.formatTime(qRow.durationSeconds)
                                    font.pixelSize: 11
                                    color: root.mutedColor
                                }

                                SleekIconButton {
                                    visible: qHover.hovered
                                    Layout.preferredWidth: 26
                                    Layout.preferredHeight: 26
                                    iconName: "close"
                                    iconSize: 12
                                    tooltipText: qsTr("Remove from queue")
                                    accentColor: root.appAccent
                                    foregroundColor: root.appForeground
                                    mutedColor: root.mutedColor
                                    reducedMotion: backend.reducedMotion
                                    onClicked: backend.removeQueueItem(qRow.queueItemId)
                                }
                            }
                        }

                        Label {
                            anchors.centerIn: parent
                            visible: sheetQueueList.count === 0
                            text: qsTr("Your queue is empty")
                            color: root.mutedColor
                            font.pixelSize: 13
                        }
                    }

                    // Tab 1: Full Karaoke Synced Lyrics stage (click any synced line to seek)
                    Item {
                        id: lyricsTabContainer
                        objectName: "lyricsPane"
                        visible: root.activeTab === 1
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ListView {
                            id: sheetLyricsList
                            anchors.fill: parent
                            clip: true
                            spacing: 6
                            topMargin: 24
                            bottomMargin: 64
                            visible: backend.lyricsModel.hasLyrics
                            model: backend.lyricsModel
                            ScrollBar.vertical: LibraryScrollBar {
                                flickable: sheetLyricsList
                                accentColor: root.appAccent
                                foregroundColor: root.appForeground
                            }
                            SmoothWheelScroll {
                                id: sheetLyricsScroll
                                flickable: sheetLyricsList
                                stepSize: 210
                                duration: 170
                                reducedMotion: backend.reducedMotion
                            }

                            delegate: Item {
                                id: lyricRow
                                required property int index
                                required property double timeSeconds
                                required property string text
                                required property bool active

                                readonly property bool synced: backend.lyricsModel.synced
                                readonly property bool isPast: synced && backend.lyricsModel.activeIndex >= 0
                                                               && index < backend.lyricsModel.activeIndex
                                readonly property bool interactive: timeSeconds >= 0

                                width: sheetLyricsList.width - 12
                                height: lyricLineLbl.implicitHeight + 16

                                Rectangle {
                                    anchors.fill: parent
                                    radius: 10
                                    color: lyricHover.hovered && lyricRow.interactive
                                           ? Qt.alpha(root.appForeground, root.appLight ? 0.06 : 0.08)
                                           : "transparent"
                                    Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 140 } }
                                }

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.leftMargin: 2
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 3
                                    height: lyricRow.active ? Math.max(18, lyricLineLbl.implicitHeight - 4) : 0
                                    opacity: lyricRow.active ? 1.0 : 0.0
                                    radius: 1.5
                                    color: root.appAccent
                                    Behavior on height { NumberAnimation { duration: backend.reducedMotion ? 0 : 200; easing.type: Easing.OutCubic } }
                                    Behavior on opacity { NumberAnimation { duration: backend.reducedMotion ? 0 : 180; easing.type: Easing.OutCubic } }
                                }

                                HoverHandler { id: lyricHover }

                                MouseArea {
                                    anchors.fill: parent
                                    enabled: lyricRow.interactive
                                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                    onClicked: backend.seekPlayback(lyricRow.timeSeconds)
                                }

                                Label {
                                    id: lyricLineLbl
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: 14
                                    anchors.rightMargin: 12
                                    text: lyricRow.text
                                    wrapMode: Text.Wrap
                                    lineHeight: 1.24
                                    font.pixelSize: lyricRow.active ? 22 : 17
                                    font.weight: lyricRow.active ? Font.Bold : Font.DemiBold
                                    color: lyricRow.active ? root.appAccent : root.appForeground
                                    opacity: {
                                        if (!lyricRow.synced)
                                            return 0.88
                                        if (lyricRow.active)
                                            return 1.0
                                        if (lyricHover.hovered)
                                            return 0.85
                                        return lyricRow.isPast ? 0.30 : 0.55
                                    }
                                    Behavior on opacity { NumberAnimation { duration: backend.reducedMotion ? 0 : 220; easing.type: Easing.OutCubic } }
                                }
                            }
                        }

                        ColumnLayout {
                            anchors.centerIn: parent
                            visible: !backend.lyricsModel.hasLyrics
                            spacing: 12
                            width: Math.min(parent.width - 32, 320)

                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: backend.fetchingLyrics
                                      ? qsTr("Fetching synced lyrics…")
                                      : qsTr("No lyrics loaded for this track")
                                color: root.mutedColor
                                font.pixelSize: 13
                                wrapMode: Text.WordWrap
                            }

                            SleekButton {
                                visible: backend.hasCurrentTrack && !backend.fetchingLyrics
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("Fetch synced lyrics")
                                iconName: "refresh"
                                variant: "primary"
                                focusPolicy: Qt.TabFocus
                                activeFocusOnTab: true
                                accentColor: root.appAccent
                                accentForeground: root.appAccentForeground
                                foregroundColor: root.appForeground
                                mutedColor: root.mutedColor
                                reducedMotion: backend.reducedMotion
                                onClicked: backend.fetchLyricsForCurrentTrack()
                            }
                        }
                    }
                }
            }
        }
    }
}
