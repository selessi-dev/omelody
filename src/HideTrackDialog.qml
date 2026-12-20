import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    objectName: "hideTrackDialog"
    modal: true
    focus: true
    anchors.centerIn: Overlay.overlay
    width: Math.min(parent ? parent.width - 48 : 540, 540)
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    title: qsTr("Hide track from library")

    property real trackId: 0
    property string trackTitle: ""
    property string trackArtist: ""
    property string trackAlbum: ""
    property string trackPath: ""
    property bool trackInFavorites: false
    property bool trackInQueue: false
    property string previewError: ""

    property color panelColor: theme.background
    property color surfaceColor: theme.background
    property color borderColor: Qt.alpha(theme.colors.selection, 0.72)
    property color appForeground: theme.foreground
    property color appAccent: theme.accent
    property color mutedColor: theme.colors.muted

    function openForTrack(id) {
        const info = backend.hideTrackPreview(id)
        if (!info || info.error) {
            previewError = info && info.error ? info.error : qsTr("Track not found.")
            trackId = 0
            trackTitle = ""
            trackArtist = ""
            trackAlbum = ""
            trackPath = ""
            trackInFavorites = false
            trackInQueue = false
        } else {
            previewError = ""
            trackId = info.trackId || id
            trackTitle = info.title || ""
            trackArtist = info.artist || ""
            trackAlbum = info.album || ""
            trackPath = info.path || ""
            trackInFavorites = Boolean(info.inFavorites)
            trackInQueue = Boolean(info.inQueue)
        }
        open()
    }

    onOpened: {
        if (confirmButton.enabled)
            confirmButton.forceActiveFocus()
        else
            cancelButton.forceActiveFocus()
    }

    background: Rectangle {
        radius: 12
        color: dialog.panelColor
        border.color: dialog.borderColor
        border.width: 1
    }

    contentItem: ColumnLayout {
        spacing: 12
        Accessible.role: Accessible.Dialog
        Accessible.name: dialog.title

        Label {
            objectName: "hideTrackErrorLabel"
            visible: dialog.previewError !== ""
            text: dialog.previewError
            color: Material.accent
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        Rectangle {
            visible: dialog.trackId > 0
            Layout.fillWidth: true
            implicitHeight: trackSummaryCol.implicitHeight + 18
            radius: 8
            color: dialog.surfaceColor
            border.color: dialog.borderColor
            border.width: 1

            ColumnLayout {
                id: trackSummaryCol
                anchors.fill: parent
                anchors.margins: 10
                spacing: 3

                Label {
                    objectName: "hideTrackTitleLabel"
                    text: dialog.trackTitle
                    font.pixelSize: 13
                    font.bold: true
                    color: dialog.appForeground
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }

                Label {
                    text: {
                        const artist = dialog.trackArtist !== "" ? dialog.trackArtist : qsTr("Unknown artist")
                        return dialog.trackAlbum !== "" ? (artist + " · " + dialog.trackAlbum) : artist
                    }
                    font.pixelSize: 12
                    color: dialog.mutedColor
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }

                Label {
                    objectName: "hideTrackPathLabel"
                    text: qsTr("File: %1").arg(dialog.trackPath)
                    font.pixelSize: 11
                    color: dialog.mutedColor
                    wrapMode: Text.WrapAnywhere
                    Layout.fillWidth: true
                }
            }
        }

        Label {
            objectName: "hideTrackFileNotice"
            text: qsTr("Your audio file will not be modified, moved, or deleted.")
            font.pixelSize: 12
            font.bold: true
            color: dialog.appForeground
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        Label {
            objectName: "hideTrackConsequencesLabel"
            text: qsTr("This track will be hidden from library browsing, search, Home recommendations, and newly generated collections. Existing queue entries, current playback, playlists, Favorites, and listening history are kept; playlist and Favorites entries will show a Hidden from library badge.")
            font.pixelSize: 12
            color: dialog.appForeground
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        Label {
            objectName: "hideTrackPathLimitsLabel"
            text: qsTr("Exclusions are stored by file path. Renaming or moving the file may make it appear as a new track, and replacing the file at the same path may leave the replacement hidden. You can restore it anytime from Hidden tracks.")
            font.pixelSize: 11
            color: dialog.mutedColor
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        Label {
            objectName: "hideTrackBusyLabel"
            visible: backend.exclusionsBusy
            text: qsTr("Wait for the current library scan or import to finish before hiding tracks.")
            font.pixelSize: 12
            font.bold: true
            color: dialog.appAccent
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Item { Layout.fillWidth: true }

            Button {
                id: cancelButton
                objectName: "hideTrackCancelButton"
                text: qsTr("Cancel")
                Accessible.name: text
                onClicked: dialog.close()
            }

            Button {
                id: confirmButton
                objectName: "hideTrackConfirmButton"
                highlighted: true
                enabled: dialog.trackId > 0 && dialog.previewError === "" && !backend.exclusionsBusy
                text: qsTr("Hide from library")
                Accessible.name: text
                onClicked: {
                    if (backend.hideTrackFromLibrary(dialog.trackId))
                        dialog.close()
                }
            }
        }
    }
}
