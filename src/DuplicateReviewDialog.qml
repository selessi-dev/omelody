import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    objectName: "duplicateReviewDialog"
    modal: true
    focus: true
    Overlay.modal: Rectangle { color: Qt.alpha("#000000", (dialog.panelColor.r * 0.299 + dialog.panelColor.g * 0.587 + dialog.panelColor.b * 0.114) > 0.5 ? 0.34 : 0.60) }
    anchors.centerIn: Overlay.overlay
    width: Math.min(parent ? parent.width - 48 : 780, 780)
    height: Math.min(parent ? parent.height - 64 : 620, 620)
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    title: qsTr("Review duplicate candidates")

    property color panelColor: theme.background
    property color surfaceColor: theme.background
    property color borderColor: Qt.alpha(theme.colors.selection, 0.72)
    property color appForeground: theme.foreground
    property color appAccent: theme.accent
    property color mutedColor: theme.colors.muted

    // Map of groupKey -> chosen trackId to keep
    property var keepSelection: ({})
    // Pending bulk-hide confirmation state
    property bool confirmingHide: false
    property string confirmGroupTitle: ""
    property var confirmKeepTrack: null
    property var confirmHideTracks: []
    property bool confirmMoveToTrash: false
    property var confirmFailures: []

    function openReview() {
        confirmingHide = false
        keepSelection = ({})
        backend.loadDuplicateReview()
        open()
    }

    function keepIdForGroup(group) {
        if (!group)
            return 0
        const chosen = keepSelection[group.groupKey]
        if (chosen !== undefined && chosen > 0)
            return chosen
        return group.suggestedKeepId || 0
    }

    function setKeepId(groupKey, trackId) {
        const next = Object.assign({}, keepSelection)
        next[groupKey] = trackId
        keepSelection = next
    }

    function beginHideConfirmation(group) {
        const keepId = keepIdForGroup(group)
        const tracks = group.tracks || []
        let kept = null
        const toHide = []
        for (let i = 0; i < tracks.length; ++i) {
            if (tracks[i].trackId === keepId)
                kept = tracks[i]
            else
                toHide.push(tracks[i])
        }
        if (toHide.length === 0)
            return
        confirmGroupTitle = group.title || qsTr("Untitled")
        confirmKeepTrack = kept
        confirmHideTracks = toHide
        confirmMoveToTrash = false
        confirmFailures = []
        confirmingHide = true
    }

    function formatDuration(seconds) {
        if (seconds === undefined || seconds === null || seconds < 0)
            return "—:—"
        const total = Math.floor(seconds)
        const mins = Math.floor(total / 60)
        const secs = total % 60
        return mins + ":" + (secs < 10 ? "0" + secs : "" + secs)
    }

    function formatSize(bytes) {
        if (!bytes || bytes <= 0)
            return qsTr("Unknown size")
        if (bytes >= 1048576)
            return (bytes / 1048576).toFixed(1) + " MB"
        if (bytes >= 1024)
            return Math.round(bytes / 1024) + " KB"
        return bytes + " B"
    }

    function reasonText(key) {
        if (key === "lossless") return qsTr("Lossless format")
        if (key === "bitrate") return qsTr("Higher bitrate")
        if (key === "sample_rate") return qsTr("Higher sample rate")
        if (key === "file_size") return qsTr("Larger file")
        if (key === "plays") return qsTr("More plays")
        return qsTr("Earliest indexed copy")
    }

    function groupVerificationLabel(state) {
        if (state === "identical") return qsTr("Verified byte-identical (SHA-256)")
        if (state === "partial_identical") return qsTr("Some copies byte-identical (SHA-256)")
        if (state === "different") return qsTr("Different files (metadata match only)")
        if (state === "incomplete") return qsTr("Some files missing or unreadable")
        return qsTr("Metadata match — not verified")
    }

    function trackVerificationLabel(status) {
        if (status === "identical") return qsTr("Byte-identical")
        if (status === "different") return qsTr("Different file")
        if (status === "missing") return qsTr("File missing")
        return ""
    }

    onClosed: {
        backend.cancelDuplicateVerification()
        confirmingHide = false
    }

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
            objectName: "duplicateReviewDisclaimer"
            text: qsTr("Groups match by case-insensitive title and artist only — live versions, remasters, and different encodings can match. Verify files locally before assuming copies are identical. Hiding removes copies from the library only; audio files are never modified or deleted, and you can restore them anytime from Hidden tracks.")
            font.pixelSize: 12
            color: dialog.mutedColor
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        // Verification toolbar
        RowLayout {
            visible: !dialog.confirmingHide && backend.duplicateReviewState === "ready" && backend.duplicateGroups.length > 0
            Layout.fillWidth: true
            spacing: 8

            Button {
                objectName: "verifyAllDuplicatesButton"
                visible: !backend.verifyingDuplicates
                text: qsTr("Verify all files")
                Accessible.name: text
                onClicked: backend.verifyAllDuplicates()
            }

            Button {
                objectName: "cancelDuplicateVerifyButton"
                visible: backend.verifyingDuplicates
                text: qsTr("Cancel verification")
                Accessible.name: text
                onClicked: backend.cancelDuplicateVerification()
            }

            Label {
                objectName: "duplicateVerifyProgressLabel"
                visible: backend.verifyingDuplicates
                text: qsTr("Verifying %1 of %2…").arg(backend.duplicateVerifyProgressCurrent).arg(backend.duplicateVerifyProgressTotal)
                font.pixelSize: 12
                color: dialog.appAccent
                Layout.fillWidth: true
            }

            Item { Layout.fillWidth: !backend.verifyingDuplicates }

            Label {
                text: qsTr("Groups: %1").arg(backend.duplicateGroups.length)
                font.pixelSize: 12
                color: dialog.mutedColor
            }
        }

        // Status messages (loading / stale / error / empty)
        Label {
            objectName: "duplicateReviewStatusLabel"
            visible: !dialog.confirmingHide && (backend.duplicateReviewState !== "ready" || backend.duplicateGroups.length === 0)
            text: backend.duplicateReviewState === "loading"
                  ? qsTr("Checking your library for duplicate candidates…")
                  : backend.duplicateReviewState === "stale"
                    ? qsTr("Your library changed. Check again for current duplicate candidates.")
                    : backend.duplicateReviewState === "error"
                      ? qsTr("Could not load duplicate candidates. See the error message.")
                      : qsTr("No duplicate candidates found.")
            font.pixelSize: 13
            color: dialog.mutedColor
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            Layout.topMargin: 8
            Layout.bottomMargin: 8
        }

        // Confirmation view before hiding unselected copies
        ColumnLayout {
            objectName: "duplicateHideConfirmPane"
            visible: dialog.confirmingHide
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 10

            Label {
                text: qsTr("Hide %Ln other copies of \"%1\" from library?", "", dialog.confirmHideTracks.length).arg(dialog.confirmGroupTitle)
                font.pixelSize: 14
                font.bold: true
                color: dialog.appForeground
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            CheckBox {
                objectName: "duplicateMoveToTrashCheckBox"
                checked: dialog.confirmMoveToTrash
                text: qsTr("Also move audio files to Trash")
                Accessible.name: text
                onToggled: dialog.confirmMoveToTrash = checked
            }

            Label {
                text: dialog.confirmMoveToTrash
                      ? qsTr("Selected audio files will be moved to your desktop Trash (reversible, never permanently deleted). If a file cannot be moved to Trash, that track stays in your library and is reported below.")
                      : qsTr("Your audio files will not be modified, moved, or deleted. Existing playlists, Favorites, queue entries, and listening history are preserved.")
                font.pixelSize: 12
                color: dialog.confirmMoveToTrash ? dialog.appAccent : dialog.mutedColor
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            Label {
                objectName: "duplicateTrashFailuresLabel"
                visible: dialog.confirmFailures.length > 0
                text: {
                    const lines = []
                    for (let i = 0; i < dialog.confirmFailures.length; ++i) {
                        const f = dialog.confirmFailures[i]
                        lines.push((f.path || f.title || "") + " — " + (f.error || ""))
                    }
                    return lines.join("\n")
                }
                font.pixelSize: 11
                color: theme.colors.red
                wrapMode: Text.WrapAnywhere
                Layout.fillWidth: true
            }

            Label {
                visible: backend.exclusionsBusy
                text: qsTr("Wait for the current library scan or import to finish before hiding tracks.")
                font.pixelSize: 12
                font.bold: true
                color: dialog.appAccent
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            Label {
                visible: dialog.confirmKeepTrack !== null
                text: dialog.confirmKeepTrack
                      ? qsTr("Keeping: %1").arg(dialog.confirmKeepTrack.path || "")
                      : ""
                font.pixelSize: 11
                font.bold: true
                color: dialog.appAccent
                wrapMode: Text.WrapAnywhere
                Layout.fillWidth: true
            }

            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 6
                model: dialog.confirmHideTracks
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                delegate: Rectangle {
                    required property var modelData
                    width: ListView.view.width
                    implicitHeight: hideRowCol.implicitHeight + 16
                    radius: 6
                    color: dialog.surfaceColor
                    border.color: dialog.borderColor
                    border.width: 1

                    ColumnLayout {
                        id: hideRowCol
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 2

                        Label {
                            text: (modelData.codec ? modelData.codec.toUpperCase() : "—")
                                  + (modelData.bitrate > 0 ? (" · " + modelData.bitrate + " kbps") : "")
                                  + " · " + dialog.formatSize(modelData.fileSize)
                                  + " · " + dialog.formatDuration(modelData.durationSeconds)
                            font.pixelSize: 12
                            font.bold: true
                            color: dialog.appForeground
                            Layout.fillWidth: true
                        }
                        Label {
                            text: modelData.path || ""
                            font.pixelSize: 11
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

                Button {
                    objectName: "duplicateHideBackButton"
                    text: qsTr("Back")
                    onClicked: dialog.confirmingHide = false
                }

                Item { Layout.fillWidth: true }

                Button {
                    objectName: "duplicateHideConfirmButton"
                    highlighted: true
                    enabled: dialog.confirmHideTracks.length > 0 && !backend.exclusionsBusy
                    text: dialog.confirmMoveToTrash
                          ? qsTr("Move %Ln files to Trash & hide", "", dialog.confirmHideTracks.length)
                          : qsTr("Hide %Ln copies from library", "", dialog.confirmHideTracks.length)
                    onClicked: {
                        const ids = []
                        for (let i = 0; i < dialog.confirmHideTracks.length; ++i)
                            ids.push(dialog.confirmHideTracks[i].trackId)
                        const result = backend.removeTracksFromLibrary(ids, dialog.confirmMoveToTrash)
                        if (result && result.ok) {
                            dialog.confirmingHide = false
                            dialog.confirmMoveToTrash = false
                            dialog.confirmFailures = []
                            dialog.keepSelection = ({})
                            backend.loadDuplicateReview()
                        } else if (result) {
                            dialog.confirmFailures = result.failures || []
                            if (result.succeededCount > 0)
                                backend.loadDuplicateReview()
                        }
                    }
                }
            }
        }

        // Candidate groups list
        ListView {
            id: groupsList
            objectName: "duplicateGroupsList"
            visible: !dialog.confirmingHide && backend.duplicateReviewState === "ready" && backend.duplicateGroups.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 12
            model: backend.duplicateReviewState === "ready" ? backend.duplicateGroups : []
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Rectangle {
                id: groupCard
                objectName: "duplicateGroupCard"
                required property var modelData
                required property int index

                readonly property real chosenKeepId: dialog.keepIdForGroup(modelData)

                width: groupsList.width
                implicitHeight: groupCol.implicitHeight + 24
                radius: 10
                color: dialog.surfaceColor
                border.color: dialog.borderColor
                border.width: 1

                ColumnLayout {
                    id: groupCol
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Label {
                                objectName: "duplicateGroupTitle"
                                text: (groupCard.modelData.title || qsTr("Untitled"))
                                      + " — "
                                      + (groupCard.modelData.artist || qsTr("Unknown artist"))
                                font.pixelSize: 13
                                font.bold: true
                                color: dialog.appForeground
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }

                            Label {
                                objectName: "duplicateGroupVerification"
                                text: dialog.groupVerificationLabel(groupCard.modelData.verificationState)
                                font.pixelSize: 11
                                font.bold: groupCard.modelData.verificationState === "identical"
                                           || groupCard.modelData.verificationState === "partial_identical"
                                color: groupCard.modelData.verificationState === "identical"
                                       ? dialog.appAccent : dialog.mutedColor
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        Button {
                            objectName: "verifyGroupButton"
                            enabled: !backend.verifyingDuplicates
                            text: qsTr("Verify files")
                            onClicked: backend.verifyDuplicateGroup(groupCard.index)
                        }

                        Button {
                            objectName: "hideOthersButton"
                            enabled: !backend.exclusionsBusy
                            text: qsTr("Hide others…")
                            onClicked: dialog.beginHideConfirmation(groupCard.modelData)
                        }
                    }

                    Repeater {
                        model: groupCard.modelData.tracks || []
                        delegate: Rectangle {
                            id: copyRow
                            required property var modelData
                            readonly property bool isKept: modelData.trackId === groupCard.chosenKeepId
                            readonly property bool isSuggested: modelData.trackId === groupCard.modelData.suggestedKeepId

                            Layout.fillWidth: true
                            implicitHeight: copyLayout.implicitHeight + 16
                            radius: 7
                            color: isKept ? Qt.alpha(dialog.appAccent, 0.12) : "transparent"
                            border.color: isKept ? Qt.alpha(dialog.appAccent, 0.55) : dialog.borderColor
                            border.width: 1

                            RowLayout {
                                id: copyLayout
                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 8

                                RadioButton {
                                    objectName: "keepCopyRadio"
                                    checked: copyRow.isKept
                                    text: copyRow.isKept ? qsTr("Keep") : qsTr("Hide")
                                    onClicked: dialog.setKeepId(groupCard.modelData.groupKey, copyRow.modelData.trackId)
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2

                                    Label {
                                        text: {
                                            const parts = []
                                            if (copyRow.modelData.album)
                                                parts.push(copyRow.modelData.album)
                                            parts.push(dialog.formatDuration(copyRow.modelData.durationSeconds))
                                            if (copyRow.modelData.codec)
                                                parts.push(copyRow.modelData.codec.toUpperCase())
                                            if (copyRow.modelData.bitrate > 0)
                                                parts.push(copyRow.modelData.bitrate + " kbps")
                                            if (copyRow.modelData.sampleRate > 0)
                                                parts.push((copyRow.modelData.sampleRate / 1000).toFixed(1) + " kHz")
                                            parts.push(dialog.formatSize(copyRow.modelData.fileSize))
                                            if (copyRow.modelData.playCount > 0)
                                                parts.push(qsTr("%Ln plays", "", copyRow.modelData.playCount))
                                            if (copyRow.modelData.favorite)
                                                parts.push(qsTr("Favorite"))
                                            if (copyRow.modelData.playlistCount > 0)
                                                parts.push(qsTr("In %Ln playlists", "", copyRow.modelData.playlistCount))
                                            return parts.join(" · ")
                                        }
                                        font.pixelSize: 11
                                        color: dialog.appForeground
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }

                                    Label {
                                        visible: copyRow.isSuggested || copyRow.modelData.verificationStatus !== "unverified"
                                        text: {
                                            const tags = []
                                            if (copyRow.isSuggested)
                                                tags.push(qsTr("Suggested to keep: %1").arg(dialog.reasonText(groupCard.modelData.suggestedReasonKey)))
                                            const v = dialog.trackVerificationLabel(copyRow.modelData.verificationStatus)
                                            if (v !== "")
                                                tags.push(v)
                                            return tags.join(" · ")
                                        }
                                        font.pixelSize: 11
                                        font.bold: true
                                        color: dialog.appAccent
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }

                                    Label {
                                        text: copyRow.modelData.path || ""
                                        font.pixelSize: 10
                                        color: dialog.mutedColor
                                        wrapMode: Text.WrapAnywhere
                                        Layout.fillWidth: true
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        RowLayout {
            visible: !dialog.confirmingHide
            Layout.fillWidth: true
            spacing: 8

            Button {
                objectName: "duplicateReviewRefreshButton"
                visible: backend.duplicateReviewState === "stale" || backend.duplicateReviewState === "error" || backend.duplicateReviewState === "ready"
                enabled: backend.duplicateReviewState !== "loading"
                text: qsTr("Check again")
                onClicked: backend.loadDuplicateReview()
            }

            Item { Layout.fillWidth: true }

            Button {
                objectName: "duplicateReviewCloseButton"
                text: qsTr("Close")
                onClicked: dialog.close()
            }
        }
    }
}
