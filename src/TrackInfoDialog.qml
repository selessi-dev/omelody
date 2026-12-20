import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dlg
    objectName: "trackInfoDialog"
    anchors.centerIn: Overlay.overlay
    width: Math.min(parent ? parent.width - 48 : 548, 548)
    modal: true
    Overlay.modal: Rectangle { color: Qt.alpha("#000000", (dlg.appBackground.r * 0.299 + dlg.appBackground.g * 0.587 + dlg.appBackground.b * 0.114) > 0.5 ? 0.34 : 0.60) }
    title: qsTr("Track info")
    property color appBackground: theme.background
    property color appForeground: theme.foreground
    property color appAccent: theme.accent
    property color appAccentForeground: theme.accentForeground
    property color mutedColor: theme.colors.muted
    property color selectionColor: theme.colors.selection

    Material.roundedScale: theme.radius
    background: Rectangle {
        color: dlg.appBackground
        border.color: dlg.selectionColor
        radius: Math.max(8, theme.radius)
    }

    property bool editMode: false

    Connections {
        target: backend
        function onInspectedTrackChanged() {
            if (dlg.opened && !dlg.editMode)
                dlg.syncFields()
        }
    }

    function openForTrack(trackId) {
        backend.inspectTrack(trackId)
        editMode = false
        syncFields()
        open()
    }

    function syncFields() {
        const t = backend.inspectedTrack
        titleField.text = t.title || ""
        artistField.text = t.artist || ""
        albumArtistField.text = t.albumArtist || ""
        albumField.text = t.album || ""
        genreField.text = t.genre || ""
        yearField.text = t.year > 0 ? String(t.year) : ""
        trackNumField.text = t.trackNumber > 0 ? String(t.trackNumber) : ""
        discNumField.text = t.discNumber > 0 ? String(t.discNumber) : ""
    }

    function techSummary() {
        const t = backend.inspectedTrack
        let parts = []
        if (t.codec)
            parts.push(t.codec)
        if (t.bitrate > 0)
            parts.push(t.bitrate + " kbps")
        if (t.sampleRate > 0)
            parts.push((t.sampleRate / 1000.0).toFixed(1) + " kHz")
        if (t.playCount > 0)
            parts.push(qsTr("%Ln plays", "", t.playCount))
        return parts.join(" · ")
    }

    Item {
        implicitWidth: 500
        implicitHeight: infoCol.implicitHeight
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            id: infoCol
            anchors.fill: parent
            spacing: 12

            // Header with cover art and technical audio specs
            RowLayout {
                Layout.fillWidth: true
                spacing: 14

                CoverArt {
                    Layout.preferredWidth: 72
                    Layout.preferredHeight: 72
                    artworkUrl: backend.inspectedTrack.artworkUrl || ""
                    accentColor: backend.inspectedTrack.artworkAccent || ""
                    fallbackAccent: dlg.appAccent
                    glyphSize: 26
                    decodeSize: 144
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3

                    Label {
                        Layout.fillWidth: true
                        text: backend.inspectedTrack.title || ""
                        font.pixelSize: 16
                        font.bold: true
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: backend.inspectedTrack.artist || qsTr("Unknown artist")
                        font.pixelSize: 12
                        color: dlg.mutedColor
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: dlg.techSummary()
                        font.pixelSize: 11
                        color: dlg.appAccent
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: backend.inspectedTrack.path || ""
                        font.pixelSize: 10
                        color: dlg.mutedColor
                        elide: Text.ElideMiddle
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    text: qsTr("Edit tags")
                    font.pixelSize: 13
                    font.bold: true
                }
                Switch {
                    id: editSwitch
                    checked: dlg.editMode
                    focusPolicy: Qt.NoFocus
                    onToggled: {
                        dlg.editMode = checked
                        if (checked)
                            titleField.forceActiveFocus()
                    }
                }
                Label {
                    Layout.fillWidth: true
                    visible: dlg.editMode
                    text: qsTr("Saving writes metadata directly to the audio file.")
                    font.pixelSize: 11
                    color: theme.colors.orange
                    wrapMode: Text.Wrap
                }
            }

            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 12
                rowSpacing: 8

                TextField {
                    id: titleField
                    Layout.fillWidth: true
                    Layout.columnSpan: 2
                    placeholderText: qsTr("Title")
                    readOnly: !dlg.editMode
                    Material.roundedScale: theme.radius
                }
                TextField {
                    id: artistField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Artist")
                    readOnly: !dlg.editMode
                    Material.roundedScale: theme.radius
                }
                TextField {
                    id: albumArtistField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Album artist")
                    readOnly: !dlg.editMode
                    Material.roundedScale: theme.radius
                }
                TextField {
                    id: albumField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Album")
                    readOnly: !dlg.editMode
                    Material.roundedScale: theme.radius
                }
                TextField {
                    id: genreField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Genre")
                    readOnly: !dlg.editMode
                    Material.roundedScale: theme.radius
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                TextField {
                    id: yearField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Year")
                    readOnly: !dlg.editMode
                    Material.roundedScale: theme.radius
                }
                TextField {
                    id: trackNumField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Track #")
                    readOnly: !dlg.editMode
                    Material.roundedScale: theme.radius
                }
                TextField {
                    id: discNumField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Disc #")
                    readOnly: !dlg.editMode
                    Material.roundedScale: theme.radius
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 8

                SleekButton {
                    variant: "subtle"
                    text: backend.matchingMetadata ? qsTr("Matching…") : qsTr("Match album online")
                    enabled: !backend.matchingMetadata && (backend.inspectedTrack.id || 0) > 0
                    implicitHeight: 30
                    cornerRadius: 15
                    fontSize: 12
                    accentColor: dlg.appAccent
                    accentForeground: dlg.appAccentForeground
                    foregroundColor: dlg.appForeground
                    mutedColor: dlg.mutedColor
                    reducedMotion: backend.reducedMotion
                    onClicked: backend.matchTrackMetadata(backend.inspectedTrack.id)
                }

                Item { Layout.fillWidth: true }

                SleekButton {
                    variant: "ghost"
                    text: qsTr("Close")
                    implicitHeight: 30
                    cornerRadius: 15
                    fontSize: 12
                    accentColor: dlg.appAccent
                    accentForeground: dlg.appAccentForeground
                    foregroundColor: dlg.appForeground
                    mutedColor: dlg.mutedColor
                    reducedMotion: backend.reducedMotion
                    onClicked: dlg.close()
                }

                SleekButton {
                    id: saveTagsBtn
                    visible: dlg.editMode
                    variant: "primary"
                    text: qsTr("Save tags")
                    implicitHeight: 30
                    cornerRadius: 15
                    fontSize: 12
                    accentColor: dlg.appAccent
                    accentForeground: dlg.appAccentForeground
                    foregroundColor: dlg.appForeground
                    mutedColor: dlg.mutedColor
                    reducedMotion: backend.reducedMotion
                    onClicked: {
                        const ok = backend.saveTrackTags(
                            backend.inspectedTrack.id,
                            titleField.text,
                            artistField.text,
                            albumArtistField.text,
                            albumField.text,
                            genreField.text,
                            parseInt(yearField.text) || 0,
                            parseInt(trackNumField.text) || 0,
                            parseInt(discNumField.text) || 0
                        )
                        if (ok) {
                            dlg.editMode = false
                            dlg.close()
                        }
                    }
                    contentItem: Label {
                        text: saveTagsBtn.text
                        font: saveTagsBtn.font
                        color: dlg.appAccentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }
}
