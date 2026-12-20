import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    objectName: "hideTrackDialog"
    modal: true
    focus: true
    Overlay.modal: Rectangle { color: Qt.alpha("#000000", theme.light ? 0.34 : 0.60) }
    anchors.centerIn: Overlay.overlay
    width: Math.min(parent ? parent.width - 48 : 560, 560)
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    title: dialog.isBulk
           ? qsTr("Hide %Ln tracks from library", "", dialog.selectedTracks.length)
           : qsTr("Hide track from library")

    property var selectedTracks: []
    property real trackId: 0
    property string trackTitle: ""
    property string trackArtist: ""
    property string trackAlbum: ""
    property string trackPath: ""
    property bool trackInFavorites: false
    property bool trackInQueue: false
    property string previewError: ""
    property bool moveToTrash: false
    property var operationFailures: []

    readonly property bool isBulk: selectedTracks.length > 1

    property color panelColor: theme.background
    property color surfaceColor: theme.background
    property color borderColor: Qt.alpha(theme.colors.selection, 0.72)
    property color appForeground: theme.foreground
    property color appAccent: theme.accent
    property color mutedColor: theme.colors.muted

    function openForTrack(id) {
        moveToTrash = false
        operationFailures = []
        const info = backend.hideTrackPreview(id)
        if (!info || info.error) {
            previewError = info && info.error ? info.error : qsTr("Track not found.")
            selectedTracks = []
            trackId = 0
            trackTitle = ""
            trackArtist = ""
            trackAlbum = ""
            trackPath = ""
            trackInFavorites = false
            trackInQueue = false
        } else {
            previewError = ""
            selectedTracks = [info]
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

    function openForTracks(ids) {
        moveToTrash = false
        operationFailures = []
        if (!ids || ids.length === 0) {
            openForTrack(0)
            return
        }
        if (ids.length === 1) {
            openForTrack(ids[0])
            return
        }
        const info = backend.hideTracksPreview(ids)
        if (!info || info.error) {
            previewError = info && info.error ? info.error : qsTr("Track not found.")
            selectedTracks = []
            trackId = 0
            trackTitle = ""
            trackArtist = ""
            trackAlbum = ""
            trackPath = ""
            trackInFavorites = false
            trackInQueue = false
        } else {
            previewError = ""
            selectedTracks = info.tracks || []
            trackId = selectedTracks.length > 0 ? (selectedTracks[0].trackId || 0) : 0
            trackTitle = ""
            trackArtist = ""
            trackAlbum = ""
            trackPath = ""
            trackInFavorites = false
            trackInQueue = false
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
            color: theme.colors.red
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        // Single-track summary
        Rectangle {
            visible: !dialog.isBulk && dialog.trackId > 0
            Layout.fillWidth: true
            implicitHeight: trackSummaryCol.implicitHeight + 20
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

        // Multi-track scrollable preview list
        ListView {
            objectName: "hideTracksPreviewList"
            visible: dialog.isBulk
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(180, dialog.selectedTracks.length * 52)
            clip: true
            spacing: 6
            model: dialog.isBulk ? dialog.selectedTracks : []
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width
                implicitHeight: bulkRowCol.implicitHeight + 12
                radius: 6
                color: dialog.surfaceColor
                border.color: dialog.borderColor
                border.width: 1

                ColumnLayout {
                    id: bulkRowCol
                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 2

                    Label {
                        text: (modelData.title || qsTr("Untitled"))
                              + " — "
                              + (modelData.artist || qsTr("Unknown artist"))
                        font.pixelSize: 12
                        font.bold: true
                        color: dialog.appForeground
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    Label {
                        text: modelData.path || ""
                        font.pixelSize: 10
                        color: dialog.mutedColor
                        wrapMode: Text.WrapAnywhere
                        Layout.fillWidth: true
                    }
                }
            }
        }

        CheckBox {
            id: moveToTrashCheck
            objectName: "moveToTrashCheckBox"
            visible: dialog.selectedTracks.length > 0 && dialog.previewError === ""
            checked: dialog.moveToTrash
            text: dialog.isBulk
                  ? qsTr("Also move audio files to Trash")
                  : qsTr("Also move the audio file to Trash")
            Accessible.name: text
            onToggled: dialog.moveToTrash = checked
        }

        Label {
            objectName: "hideTrackFileNotice"
            text: dialog.moveToTrash
                  ? qsTr("Selected audio files will be moved to your desktop Trash (reversible, never permanently deleted). If a file cannot be moved to Trash, that track stays in your library and is reported below.")
                  : qsTr("Your audio file will not be modified, moved, or deleted.")
            font.pixelSize: 12
            font.bold: true
            color: dialog.moveToTrash ? dialog.appAccent : dialog.appForeground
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

        ListView {
            objectName: "hideTrackFailuresList"
            visible: dialog.operationFailures.length > 0
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(130, dialog.operationFailures.length * 46)
            clip: true
            spacing: 4
            model: dialog.operationFailures
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width
                implicitHeight: failCol.implicitHeight + 12
                radius: 6
                color: dialog.surfaceColor
                border.color: theme.colors.red
                border.width: 1

                ColumnLayout {
                    id: failCol
                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 2

                    Label {
                        text: (modelData.title ? (modelData.title + ": ") : "") + (modelData.error || "")
                        font.pixelSize: 11
                        font.bold: true
                        color: dialog.appForeground
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    Label {
                        visible: Boolean(modelData.path)
                        text: modelData.path || ""
                        font.pixelSize: 10
                        color: dialog.mutedColor
                        wrapMode: Text.WrapAnywhere
                        Layout.fillWidth: true
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Item { Layout.fillWidth: true }

            Button {
                id: cancelButton
                objectName: "hideTrackCancelButton"
                text: dialog.operationFailures.length > 0 ? qsTr("Close") : qsTr("Cancel")
                Accessible.name: text
                onClicked: dialog.close()
            }

            Button {
                id: confirmButton
                objectName: "hideTrackConfirmButton"
                highlighted: true
                enabled: dialog.selectedTracks.length > 0 && dialog.previewError === "" && !backend.exclusionsBusy
                text: dialog.moveToTrash
                      ? (dialog.isBulk
                         ? qsTr("Move %Ln files to Trash & hide", "", dialog.selectedTracks.length)
                         : qsTr("Move to Trash & hide"))
                      : (dialog.isBulk
                         ? qsTr("Hide %Ln tracks from library", "", dialog.selectedTracks.length)
                         : qsTr("Hide from library"))
                Accessible.name: text
                onClicked: {
                    const ids = []
                    for (let i = 0; i < dialog.selectedTracks.length; ++i)
                        ids.push(dialog.selectedTracks[i].trackId)
                    const result = backend.removeTracksFromLibrary(ids, dialog.moveToTrash)
                    if (result && result.ok) {
                        dialog.close()
                    } else if (result) {
                        dialog.operationFailures = result.failures || []
                        if (result.error && dialog.operationFailures.length === 0)
                            dialog.previewError = result.error
                    }
                }
            }
        }
    }
}
