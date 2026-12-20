import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    objectName: "hiddenTracksDialog"
    modal: true
    focus: true
    Overlay.modal: Rectangle { color: Qt.alpha("#000000", (dialog.panelColor.r * 0.299 + dialog.panelColor.g * 0.587 + dialog.panelColor.b * 0.114) > 0.5 ? 0.34 : 0.60) }
    anchors.centerIn: Overlay.overlay
    width: Math.min(parent ? parent.width - 48 : 680, 680)
    height: Math.min(parent ? parent.height - 64 : 560, 560)
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    title: qsTr("Hidden tracks")

    property color panelColor: theme.background
    property color surfaceColor: theme.background
    property color borderColor: Qt.alpha(theme.colors.selection, 0.72)
    property color appForeground: theme.foreground
    property color appAccent: theme.accent
    property color mutedColor: theme.colors.muted

    function openPanel() {
        backend.refreshHiddenTracks()
        open()
    }

    onOpened: refreshButton.forceActiveFocus()

    background: Rectangle {
        radius: 12
        color: dialog.panelColor
        border.color: dialog.borderColor
        border.width: 1
    }

    contentItem: ColumnLayout {
        spacing: 10
        Accessible.role: Accessible.Dialog
        Accessible.name: dialog.title

        Label {
            objectName: "hiddenTracksDescription"
            text: qsTr("Hidden tracks are excluded from library browsing, search, and Home recommendations while keeping audio files untouched and retaining existing playlists, Favorites, queue entries, and listening history. Exclusions follow file paths: renaming or moving a file may add it as a new track, and replacing a file at the same path may keep it hidden.")
            font.pixelSize: 12
            color: dialog.mutedColor
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        Label {
            objectName: "hiddenTracksBusyLabel"
            visible: backend.exclusionsBusy
            text: qsTr("Wait for the current library scan or import to finish before restoring tracks.")
            font.pixelSize: 12
            font.bold: true
            color: dialog.appAccent
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        Label {
            objectName: "hiddenTracksEmptyLabel"
            visible: backend.hiddenTrackCount === 0
            text: qsTr("No hidden tracks.")
            font.pixelSize: 13
            color: dialog.mutedColor
            Layout.fillWidth: true
            Layout.topMargin: 12
            Layout.bottomMargin: 12
        }

        ListView {
            id: hiddenList
            objectName: "hiddenTracksList"
            visible: backend.hiddenTrackCount > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            model: backend.hiddenTracks

            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Rectangle {
                id: rowCard
                objectName: "hiddenTrackRow"
                required property var modelData
                required property int index

                readonly property bool isAvailable: Boolean(modelData.restorable)
                readonly property string statusKey: modelData.status || "missing_file"

                width: hiddenList.width
                implicitHeight: rowLayout.implicitHeight + 20
                radius: 8
                color: dialog.surfaceColor
                border.color: dialog.borderColor
                border.width: 1

                RowLayout {
                    id: rowLayout
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 10

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3

                        Label {
                            objectName: "hiddenRowTitle"
                            text: rowCard.modelData.title || qsTr("Untitled")
                            font.pixelSize: 13
                            font.bold: true
                            color: dialog.appForeground
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }

                        Label {
                            text: {
                                const artist = rowCard.modelData.artist ? rowCard.modelData.artist : qsTr("Unknown artist")
                                return rowCard.modelData.album ? (artist + " · " + rowCard.modelData.album) : artist
                            }
                            font.pixelSize: 11
                            color: dialog.mutedColor
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }

                        Label {
                            text: rowCard.modelData.path || ""
                            font.pixelSize: 11
                            color: dialog.mutedColor
                            wrapMode: Text.WrapAnywhere
                            Layout.fillWidth: true
                        }

                        Label {
                            objectName: "hiddenRowAvailability"
                            text: rowCard.isAvailable
                                  ? qsTr("Available to restore")
                                  : (rowCard.statusKey === "missing_file"
                                     ? qsTr("File missing or unreadable — not playable")
                                     : qsTr("Folder not in library — add or rescan folder to restore"))
                            font.pixelSize: 11
                            font.bold: true
                            color: rowCard.isAvailable ? dialog.appAccent : dialog.mutedColor
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                    }

                    Button {
                        objectName: "hiddenTrackRestoreButton"
                        enabled: rowCard.isAvailable && !backend.exclusionsBusy
                        text: qsTr("Restore")
                        Accessible.name: qsTr("Restore %1").arg(rowCard.modelData.title || "")
                        onClicked: backend.restoreHiddenTrack(rowCard.modelData.trackId)
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Button {
                id: refreshButton
                objectName: "hiddenTracksRefreshButton"
                text: qsTr("Refresh")
                Accessible.name: text
                onClicked: backend.refreshHiddenTracks()
            }

            Item { Layout.fillWidth: true }

            Button {
                id: closeButton
                objectName: "hiddenTracksCloseButton"
                text: qsTr("Close")
                Accessible.name: text
                onClicked: dialog.close()
            }
        }
    }
}
