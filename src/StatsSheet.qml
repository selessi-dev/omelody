import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Private, 100% local Listening Stats modal sheet ("Your Wrapped, Anytime").
Item {
    id: root

    property bool open: false
    property bool appLight: theme.light
    property color appBackground: theme.background
    property color panelColor: theme.background
    property color surfaceColor: theme.background
    property color borderColor: Qt.alpha(theme.colors.selection, 0.72)
    property color appAccent: theme.accent
    property color appAccentForeground: theme.accentForeground
    property color appForeground: theme.foreground
    property color mutedColor: theme.colors.muted
    property color selectionColor: theme.colors.selection
    property bool rightToLeft: false

    signal closeRequested()
    signal playTrackRequested(real trackId)
    signal openArtistRequested(string artistName)
    signal openAlbumRequested(string albumTitle, string albumArtist)

    readonly property var stats: backend.statsData || ({})
    readonly property int totalPlays: stats.totalPlays || 0
    readonly property int totalMinutes: stats.totalMinutes || 0
    readonly property int uniqueTracks: stats.uniqueTracks || 0
    readonly property int uniqueArtists: stats.uniqueArtists || 0
    readonly property int streakDays: stats.streakDays || 0
    readonly property var topTracks: stats.topTracks || []
    readonly property var topArtists: stats.topArtists || []
    readonly property var topAlbums: stats.topAlbums || []
    readonly property var dailyActivity: stats.dailyActivity || []
    readonly property bool compactCard: modalCard.width < 660

    function formatListeningTime(minutes) {
        if (minutes >= 60) {
            const hrs = Math.floor(minutes / 60)
            const rem = minutes % 60
            return rem > 0 ? qsTr("%1h %2m").arg(hrs).arg(rem) : qsTr("%1h").arg(hrs)
        }
        return qsTr("%1 min").arg(minutes)
    }

    visible: root.open
    LayoutMirroring.enabled: root.rightToLeft
    LayoutMirroring.childrenInherit: true

    Component.onCompleted: {
        if (visible) {
            backend.loadListeningStats(backend.statsRange)
            if (!backend.reducedMotion)
                openAnim.restart()
        }
    }

    onVisibleChanged: {
        if (visible) {
            backend.loadListeningStats(backend.statsRange)
            if (!backend.reducedMotion)
                openAnim.restart()
        }
    }

    ParallelAnimation {
        id: openAnim
        NumberAnimation { target: scrim; property: "opacity"; from: 0.0; to: 1.0; duration: 160; easing.type: Easing.OutCubic }
        NumberAnimation { target: modalCard; property: "opacity"; from: 0.0; to: 1.0; duration: 180; easing.type: Easing.OutCubic }
        NumberAnimation { target: modalCard; property: "scale"; from: 0.96; to: 1.0; duration: 180; easing.type: Easing.OutCubic }
    }

    Rectangle {
        id: scrim
        anchors.fill: parent
        color: Qt.alpha("#000000", root.appLight ? 0.34 : 0.58)

        MouseArea {
            anchors.fill: parent
            onClicked: root.closeRequested()
        }
    }

    Rectangle {
        id: modalCard
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 860)
        height: Math.min(parent.height - 56, 700)
        radius: 14
        clip: true
        color: root.appBackground
        border.color: root.borderColor
        border.width: 1

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Sticky header with range pills
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 22
                Layout.rightMargin: 16
                Layout.topMargin: 16
                Layout.bottomMargin: 14
                spacing: 10

                Icon {
                    name: "chart"
                    size: 18
                    color: root.appAccent
                }

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Listening stats")
                    font.pixelSize: 18
                    font.bold: true
                    color: root.appForeground
                    elide: Text.ElideRight
                }

                Row {
                    spacing: 5
                    Repeater {
                        model: [
                            { id: "week", label: qsTr("This week") },
                            { id: "month", label: qsTr("This month") },
                            { id: "all", label: qsTr("All time") }
                        ]
                        delegate: SleekButton {
                            required property var modelData
                            variant: "pill"
                            text: modelData.label
                            active: backend.statsRange === modelData.id
                            implicitHeight: 28
                            fontSize: 11
                            horizontalPadding: 11
                            accentColor: root.appAccent
                            accentForeground: root.appAccentForeground
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: backend.reducedMotion
                            onClicked: backend.loadListeningStats(modelData.id)
                        }
                    }
                }

                SleekIconButton {
                    Layout.preferredWidth: 30
                    Layout.preferredHeight: 30
                    iconName: "close"
                    iconSize: 15
                    tooltipText: qsTr("Close") + " (Esc)"
                    accentColor: root.appAccent
                    foregroundColor: root.appForeground
                    mutedColor: root.mutedColor
                    reducedMotion: backend.reducedMotion
                    onClicked: root.closeRequested()
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: root.borderColor
            }

            Flickable {
                id: statsFlickable
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.margins: root.compactCard ? 14 : 20
                contentWidth: width
                contentHeight: statsCol.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                SmoothWheelScroll {
                    flickable: statsFlickable
                    stepSize: 220
                    duration: 165
                    reducedMotion: backend.reducedMotion
                }

                ColumnLayout {
                    id: statsCol
                    width: parent.width
                    spacing: 16

                    Label {
                        visible: (root.stats.unmeasuredPlays || 0) > 0
                        Layout.fillWidth: true
                        text: qsTr("Listening time includes measured playback only. Older plays remain in your history.")
                        wrapMode: Text.WordWrap
                        color: root.mutedColor
                        font.pixelSize: 12
                    }

                    // Empty state when no listening history yet
                    Rectangle {
                        visible: root.totalPlays === 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: 180
                        radius: 12
                        color: root.panelColor
                        border.color: root.borderColor

                        ColumnLayout {
                            anchors.centerIn: parent
                            spacing: 8

                            Icon {
                                Layout.alignment: Qt.AlignHCenter
                                name: "chart"
                                size: 30
                                color: Qt.alpha(root.mutedColor, 0.7)
                            }
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("No listening activity in this period yet")
                                font.pixelSize: 14
                                font.bold: true
                                color: root.appForeground
                            }
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("Play a few tracks and Omelody will build your private listening recap locally.")
                                font.pixelSize: 12
                                color: root.mutedColor
                            }
                        }
                    }

                    // 4 Hero KPI cards
                    GridLayout {
                        visible: root.totalPlays > 0
                        Layout.fillWidth: true
                        columns: root.compactCard ? 2 : 4
                        columnSpacing: 10
                        rowSpacing: 10

                        Repeater {
                            model: [
                                {
                                    title: qsTr("Listening time"),
                                    value: root.formatListeningTime(root.totalMinutes),
                                    sub: root.streakDays > 0 ? qsTr("%Ln-day streak", "", root.streakDays) : qsTr("100% local"),
                                    accent: true
                                },
                                {
                                    title: qsTr("Total plays"),
                                    value: String(root.totalPlays),
                                    sub: qsTr("%Ln unique tracks", "", root.uniqueTracks),
                                    accent: false
                                },
                                {
                                    title: qsTr("Artists played"),
                                    value: String(root.uniqueArtists),
                                    sub: root.topArtists.length > 0 ? root.topArtists[0].name : "—",
                                    accent: false
                                },
                                {
                                    title: qsTr("Top track"),
                                    value: root.topTracks.length > 0 ? qsTr("%Ln plays", "", root.topTracks[0].plays) : "0",
                                    sub: root.topTracks.length > 0 ? root.topTracks[0].title : "—",
                                    accent: false
                                }
                            ]
                            delegate: Rectangle {
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.preferredHeight: 84
                                radius: 10
                                color: modelData.accent ? Qt.alpha(root.appAccent, root.appLight ? 0.13 : 0.16) : root.panelColor
                                border.color: modelData.accent ? Qt.alpha(root.appAccent, 0.45) : root.borderColor

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 12
                                    spacing: 3

                                    Label {
                                        Layout.fillWidth: true
                                        text: modelData.title
                                        font.pixelSize: 11
                                        font.bold: true
                                        color: modelData.accent ? root.appAccent : root.mutedColor
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: modelData.value
                                        font.pixelSize: 21
                                        font.bold: true
                                        color: root.appForeground
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: modelData.sub
                                        font.pixelSize: 10
                                        color: root.mutedColor
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }
                    }

                    // Daily activity cadence mini-chart
                    Rectangle {
                        visible: root.totalPlays > 0 && root.dailyActivity.length > 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: 136
                        radius: 10
                        color: root.panelColor
                        border.color: root.borderColor

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 10

                            Label {
                                text: qsTr("Recent activity")
                                font.pixelSize: 13
                                font.bold: true
                                color: root.appForeground
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                spacing: 6

                                Repeater {
                                    model: root.dailyActivity
                                    delegate: ColumnLayout {
                                        id: barCol
                                        required property var modelData
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        spacing: 4

                                        Item {
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true

                                            HoverHandler { id: barHover }

                                            Rectangle {
                                                anchors.horizontalCenter: parent.horizontalCenter
                                                anchors.bottom: parent.bottom
                                                width: Math.min(26, Math.max(8, parent.width * 0.56))
                                                height: barCol.modelData.plays > 0
                                                        ? Math.max(6, Math.round(parent.height * Math.max(0.12, barCol.modelData.ratio)))
                                                        : 3
                                                radius: 4
                                                color: barCol.modelData.plays > 0
                                                       ? (barHover.hovered ? Qt.lighter(root.appAccent, 1.12) : root.appAccent)
                                                       : Qt.alpha(root.appForeground, 0.12)
                                                Behavior on height { NumberAnimation { duration: backend.reducedMotion ? 0 : 220; easing.type: Easing.OutCubic } }
                                            }

                                            ToolTip.visible: barHover.hovered && barCol.modelData.plays > 0
                                            ToolTip.text: barCol.modelData.label + " · " + qsTr("%Ln plays", "", barCol.modelData.plays)
                                        }

                                        Label {
                                            Layout.alignment: Qt.AlignHCenter
                                            text: barCol.modelData.label
                                            font.pixelSize: 9
                                            color: barCol.modelData.plays > 0 ? root.appForeground : root.mutedColor
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Top Tracks (clickable to play!)
                    Rectangle {
                        visible: root.topTracks.length > 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: topTracksCol.implicitHeight + 28
                        radius: 10
                        color: root.panelColor
                        border.color: root.borderColor

                        ColumnLayout {
                            id: topTracksCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 6

                            Label {
                                text: qsTr("Top tracks")
                                font.pixelSize: 14
                                font.bold: true
                                color: root.appForeground
                                Layout.bottomMargin: 4
                            }

                            Repeater {
                                model: root.topTracks
                                delegate: Rectangle {
                                    id: tStatRow
                                    required property int index
                                    required property var modelData
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 46
                                    radius: 8
                                    color: tStatHover.hovered ? Qt.alpha(root.selectionColor, 0.45) : "transparent"
                                    Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 120 } }

                                    HoverHandler { id: tStatHover }
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: root.playTrackRequested(tStatRow.modelData.id)
                                    }

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 8
                                        anchors.rightMargin: 10
                                        spacing: 10

                                        Label {
                                            Layout.preferredWidth: 20
                                            horizontalAlignment: Text.AlignHCenter
                                            text: String(tStatRow.index + 1)
                                            font.pixelSize: 12
                                            font.bold: true
                                            color: tStatRow.index === 0 ? root.appAccent : root.mutedColor
                                        }

                                        CoverArt {
                                            Layout.preferredWidth: 34
                                            Layout.preferredHeight: 34
                                            artworkUrl: tStatRow.modelData.artworkUrl
                                            accentColor: tStatRow.modelData.artworkAccent
                                            fallbackAccent: root.appAccent
                                            cornerRadius: 5
                                            glyphSize: 13
                                            decodeSize: 72
                                        }

                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 1
                                            Label {
                                                Layout.fillWidth: true
                                                text: tStatRow.modelData.title
                                                font.pixelSize: 12
                                                font.bold: true
                                                color: root.appForeground
                                                elide: Text.ElideRight
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                text: tStatRow.modelData.artist !== "" ? tStatRow.modelData.artist : qsTr("Unknown artist")
                                                font.pixelSize: 10
                                                color: root.mutedColor
                                                elide: Text.ElideRight
                                            }
                                        }

                                        // Proportional play bar
                                        Rectangle {
                                            visible: !root.compactCard
                                            Layout.preferredWidth: 96
                                            Layout.preferredHeight: 6
                                            radius: 3
                                            color: Qt.alpha(root.appForeground, 0.08)

                                            Rectangle {
                                                width: Math.max(8, Math.round(parent.width * tStatRow.modelData.ratio))
                                                height: parent.height
                                                radius: 3
                                                color: root.appAccent
                                            }
                                        }

                                        Label {
                                            Layout.minimumWidth: 64
                                            Layout.preferredWidth: Math.max(64, implicitWidth)
                                            horizontalAlignment: Text.AlignRight
                                            text: qsTr("%Ln plays", "", tStatRow.modelData.plays)
                                            font.pixelSize: 11
                                            font.bold: true
                                            color: root.appAccent
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Two-column Top Artists & Top Albums (stacks cleanly on compact widths)
                    GridLayout {
                        visible: root.topArtists.length > 0 || root.topAlbums.length > 0
                        Layout.fillWidth: true
                        columns: root.compactCard ? 1 : 2
                        columnSpacing: 14
                        rowSpacing: 14

                        // Top Artists
                        Rectangle {
                            visible: root.topArtists.length > 0
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignTop
                            Layout.preferredHeight: topArtistsCol.implicitHeight + 28
                            radius: 10
                            color: root.panelColor
                            border.color: root.borderColor

                            ColumnLayout {
                                id: topArtistsCol
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: 6

                                Label {
                                    text: qsTr("Top artists")
                                    font.pixelSize: 14
                                    font.bold: true
                                    color: root.appForeground
                                    Layout.bottomMargin: 4
                                }

                                Repeater {
                                    model: root.topArtists
                                    delegate: Rectangle {
                                        id: aStatRow
                                        required property int index
                                        required property var modelData
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 42
                                        radius: 8
                                        color: aStatHover.hovered ? Qt.alpha(root.selectionColor, 0.45) : "transparent"
                                        Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 120 } }

                                        HoverHandler { id: aStatHover }
                                        MouseArea {
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: root.openArtistRequested(aStatRow.modelData.name)
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 8
                                            anchors.rightMargin: 10
                                            spacing: 10

                                            Label {
                                                Layout.preferredWidth: 18
                                                horizontalAlignment: Text.AlignHCenter
                                                text: String(aStatRow.index + 1)
                                                font.pixelSize: 11
                                                font.bold: true
                                                color: aStatRow.index === 0 ? root.appAccent : root.mutedColor
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                text: aStatRow.modelData.name
                                                font.pixelSize: 12
                                                font.bold: true
                                                color: root.appForeground
                                                elide: Text.ElideRight
                                            }
                                            Label {
                                                text: qsTr("%Ln plays", "", aStatRow.modelData.plays)
                                                font.pixelSize: 11
                                                color: root.mutedColor
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // Top Albums
                        Rectangle {
                            visible: root.topAlbums.length > 0
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignTop
                            Layout.preferredHeight: topAlbumsCol.implicitHeight + 28
                            radius: 10
                            color: root.panelColor
                            border.color: root.borderColor

                            ColumnLayout {
                                id: topAlbumsCol
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: 6

                                Label {
                                    text: qsTr("Top albums")
                                    font.pixelSize: 14
                                    font.bold: true
                                    color: root.appForeground
                                    Layout.bottomMargin: 4
                                }

                                Repeater {
                                    model: root.topAlbums
                                    delegate: Rectangle {
                                        id: albStatRow
                                        required property int index
                                        required property var modelData
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 42
                                        radius: 8
                                        color: albStatHover.hovered ? Qt.alpha(root.selectionColor, 0.45) : "transparent"
                                        Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 120 } }

                                        HoverHandler { id: albStatHover }
                                        MouseArea {
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: root.openAlbumRequested(albStatRow.modelData.title, albStatRow.modelData.artist)
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 8
                                            anchors.rightMargin: 10
                                            spacing: 10

                                            CoverArt {
                                                Layout.preferredWidth: 30
                                                Layout.preferredHeight: 30
                                                artworkUrl: albStatRow.modelData.artworkUrl
                                                accentColor: albStatRow.modelData.artworkAccent
                                                fallbackAccent: root.appAccent
                                                cornerRadius: 4
                                                glyphSize: 12
                                                decodeSize: 64
                                            }
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 0
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: albStatRow.modelData.title
                                                    font.pixelSize: 12
                                                    font.bold: true
                                                    color: root.appForeground
                                                    elide: Text.ElideRight
                                                }
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: albStatRow.modelData.artist
                                                    font.pixelSize: 10
                                                    color: root.mutedColor
                                                    elide: Text.ElideRight
                                                }
                                            }
                                            Label {
                                                text: qsTr("%Ln plays", "", albStatRow.modelData.plays)
                                                font.pixelSize: 11
                                                color: root.mutedColor
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
