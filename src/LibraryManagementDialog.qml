import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    objectName: "libraryManagementDialog"
    modal: true
    focus: true
    Overlay.modal: Rectangle { color: Qt.alpha("#000000", (dialog.panelColor.r * 0.299 + dialog.panelColor.g * 0.587 + dialog.panelColor.b * 0.114) > 0.5 ? 0.34 : 0.60) }
    anchors.centerIn: Overlay.overlay
    width: Math.min(parent ? parent.width - 48 : 560, 560)
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    title: qsTr("Library management")

    property color panelColor: theme.background
    property color surfaceColor: theme.background
    property color borderColor: Qt.alpha(theme.colors.selection, 0.72)
    property color appForeground: theme.foreground
    property color appAccent: theme.accent
    property color mutedColor: theme.colors.muted

    signal splitAlbumsRequested()
    signal duplicateReviewRequested()
    signal hiddenTracksRequested()

    onOpened: splitAlbumsCardBtn.forceActiveFocus()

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
            text: qsTr("Organize split albums, review duplicate candidates, and manage hidden tracks without interrupting playback or modifying your audio files unless you explicitly choose to.")
            font.pixelSize: 12
            color: dialog.mutedColor
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        Label {
            objectName: "libraryManagementBusyLabel"
            visible: backend.exclusionsBusy
            text: qsTr("A library scan or import is currently in progress. Some actions will wait until it finishes.")
            font.pixelSize: 12
            font.bold: true
            color: dialog.appAccent
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        // Card 1: Split albums
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: splitCol.implicitHeight + 24
            radius: 10
            color: dialog.surfaceColor
            border.color: dialog.borderColor
            border.width: 1

            RowLayout {
                id: splitCol
                anchors.fill: parent
                anchors.margins: 12
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3

                    Label {
                        text: qsTr("Find split albums")
                        font.pixelSize: 13
                        font.bold: true
                        color: dialog.appForeground
                        Layout.fillWidth: true
                    }
                    Label {
                        text: qsTr("Review conservative suggestions for albums split by collaboration credits. Library-only overrides never edit audio tags.")
                        font.pixelSize: 11
                        color: dialog.mutedColor
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }

                Button {
                    id: splitAlbumsCardBtn
                    objectName: "hubSplitAlbumsButton"
                    text: qsTr("Open")
                    Accessible.name: qsTr("Find split albums")
                    onClicked: {
                        dialog.close()
                        dialog.splitAlbumsRequested()
                    }
                }
            }
        }

        // Card 2: Duplicate review
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: dupCol.implicitHeight + 24
            radius: 10
            color: dialog.surfaceColor
            border.color: dialog.borderColor
            border.width: 1

            RowLayout {
                id: dupCol
                anchors.fill: parent
                anchors.margins: 12
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3

                    Label {
                        text: qsTr("Review duplicate candidates")
                        font.pixelSize: 13
                        font.bold: true
                        color: dialog.appForeground
                        Layout.fillWidth: true
                    }
                    Label {
                        text: qsTr("Inspect matching titles and artists side by side, optionally verify byte-identical files with SHA-256, and hide extra copies safely.")
                        font.pixelSize: 11
                        color: dialog.mutedColor
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }

                Button {
                    objectName: "hubDuplicateReviewButton"
                    text: qsTr("Open")
                    Accessible.name: qsTr("Review duplicate candidates")
                    onClicked: {
                        dialog.close()
                        dialog.duplicateReviewRequested()
                    }
                }
            }
        }

        // Card 3: Hidden tracks
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: hiddenCol.implicitHeight + 24
            radius: 10
            color: dialog.surfaceColor
            border.color: dialog.borderColor
            border.width: 1

            RowLayout {
                id: hiddenCol
                anchors.fill: parent
                anchors.margins: 12
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3

                    Label {
                        text: backend.hiddenTrackCount > 0
                              ? qsTr("Hidden tracks (%1)").arg(backend.hiddenTrackCount)
                              : qsTr("Hidden tracks")
                        font.pixelSize: 13
                        font.bold: true
                        color: dialog.appForeground
                        Layout.fillWidth: true
                    }
                    Label {
                        text: qsTr("Inspect tracks hidden from library browsing, check whether their files and folders are available, and restore them anytime.")
                        font.pixelSize: 11
                        color: dialog.mutedColor
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }

                Button {
                    objectName: "hubHiddenTracksButton"
                    text: qsTr("Open")
                    Accessible.name: qsTr("Hidden tracks")
                    onClicked: {
                        dialog.close()
                        dialog.hiddenTracksRequested()
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            Button {
                objectName: "libraryManagementCloseButton"
                text: qsTr("Close")
                Accessible.name: text
                onClicked: dialog.close()
            }
        }
    }
}
