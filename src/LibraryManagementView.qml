import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root
    objectName: "libraryManagementView"

    property color appBackground: theme.background
    property color panelColor: theme.background
    property color surfaceColor: theme.background
    property color borderColor: Qt.alpha(theme.colors.selection, 0.72)
    property color appForeground: theme.foreground
    property color appAccent: theme.accent
    property color appAccentForeground: "#ffffff"
    property color mutedColor: theme.colors.muted
    property color errorColor: theme.colors.red
    property bool appLight: theme.light
    property bool reducedMotion: backend.reducedMotion
    property bool compactLayout: false

    // 0 = Split albums, 1 = Duplicate review, 2 = Hidden tracks
    property int activeTab: 0
    property string splitCompletionNotice: ""
    property string splitReviewError: ""

    // Duplicate review state
    property var keepSelection: ({})
    property bool confirmingHide: false
    property string confirmGroupTitle: ""
    property var confirmKeepTrack: null
    property var confirmHideTracks: []
    property bool confirmMoveToTrash: false
    property var confirmFailures: []

    signal reviewSuggestionRequested(int index)

    function selectTab(index) {
        if (activeTab === 1 && index !== 1) {
            backend.cancelDuplicateVerification()
            confirmingHide = false
        }
        activeTab = index
        if (index === 0) {
            splitReviewError = ""
            if (backend.albumGroupingSuggestionsState === "idle" || backend.albumGroupingSuggestionsState === "stale")
                backend.findAlbumGroupingSuggestions()
        } else if (index === 1) {
            confirmingHide = false
            keepSelection = ({})
            if (backend.duplicateReviewState === "idle" || backend.duplicateReviewState === "stale")
                backend.loadDuplicateReview()
        } else if (index === 2) {
            backend.refreshHiddenTracks()
        }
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

    Component.onCompleted: selectTab(activeTab)

    onVisibleChanged: {
        if (!visible) {
            backend.cancelDuplicateVerification()
            confirmingHide = false
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: root.compactLayout ? 14 : 24
        anchors.rightMargin: root.compactLayout ? 14 : 24
        anchors.topMargin: 12
        anchors.bottomMargin: 14
        spacing: 12

        // Intro subtitle
        Label {
            text: qsTr("Organize split albums, review duplicate candidates, and manage hidden tracks without interrupting playback or modifying your audio files unless you explicitly choose to.")
            font.pixelSize: 12
            color: root.mutedColor
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        // Global busy notice during scan/import
        Rectangle {
            objectName: "libraryManagementBusyBanner"
            visible: backend.exclusionsBusy
            Layout.fillWidth: true
            implicitHeight: busyLabel.implicitHeight + 16
            radius: 8
            color: Qt.alpha(root.appAccent, root.appLight ? 0.10 : 0.14)
            border.color: Qt.alpha(root.appAccent, 0.35)
            border.width: 1

            Label {
                id: busyLabel
                objectName: "libraryManagementBusyLabel"
                anchors.fill: parent
                anchors.margins: 8
                text: qsTr("A library scan or import is currently in progress. Some actions will wait until it finishes.")
                font.pixelSize: 12
                font.bold: true
                color: root.appForeground
                wrapMode: Text.WordWrap
            }
        }

        // Segmented section bar
        Flow {
            Layout.fillWidth: true
            spacing: 8

            SleekButton {
                objectName: "libraryTabSplitAlbums"
                variant: "pill"
                active: root.activeTab === 0
                text: qsTr("Find split albums")
                iconName: "disc"
                iconSize: 13
                implicitHeight: 32
                fontSize: 12
                horizontalPadding: 14
                focusPolicy: Qt.TabFocus
                accentColor: root.appAccent
                accentForeground: root.appAccentForeground
                foregroundColor: root.appForeground
                mutedColor: root.mutedColor
                reducedMotion: root.reducedMotion
                Accessible.name: text
                onClicked: root.selectTab(0)
            }

            SleekButton {
                objectName: "libraryTabDuplicates"
                variant: "pill"
                active: root.activeTab === 1
                text: qsTr("Review duplicates")
                iconName: "shield"
                iconSize: 13
                implicitHeight: 32
                fontSize: 12
                horizontalPadding: 14
                focusPolicy: Qt.TabFocus
                accentColor: root.appAccent
                accentForeground: root.appAccentForeground
                foregroundColor: root.appForeground
                mutedColor: root.mutedColor
                reducedMotion: root.reducedMotion
                Accessible.name: text
                onClicked: root.selectTab(1)
            }

            SleekButton {
                objectName: "libraryTabHiddenTracks"
                variant: "pill"
                active: root.activeTab === 2
                text: backend.hiddenTrackCount > 0
                      ? qsTr("Hidden tracks (%1)").arg(backend.hiddenTrackCount)
                      : qsTr("Hidden tracks")
                iconName: "music"
                iconSize: 13
                implicitHeight: 32
                fontSize: 12
                horizontalPadding: 14
                focusPolicy: Qt.TabFocus
                accentColor: root.appAccent
                accentForeground: root.appAccentForeground
                foregroundColor: root.appForeground
                mutedColor: root.mutedColor
                reducedMotion: root.reducedMotion
                Accessible.name: text
                onClicked: root.selectTab(2)
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: root.borderColor
            opacity: 0.6
        }

        // Content Stack
        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: root.activeTab

            // =====================================================================
            // Tab 0: Split Albums
            // =====================================================================
            ColumnLayout {
                objectName: "librarySplitAlbumsPane"
                spacing: 10

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        font.pixelSize: 12
                        color: root.mutedColor
                        text: qsTr("Omelody looks for an exact album title with a matching main artist and comma-separated collaboration credits. These are suggestions, not proof of the same release. Nothing changes until you review and approve.")
                    }

                    SleekButton {
                        objectName: "librarySplitRefreshButton"
                        variant: "subtle"
                        text: qsTr("Check again")
                        iconName: "refresh"
                        iconSize: 13
                        implicitHeight: 32
                        fontSize: 12
                        focusPolicy: Qt.TabFocus
                        enabled: backend.albumGroupingSuggestionsState !== "loading"
                        accentColor: root.appAccent
                        accentForeground: root.appAccentForeground
                        foregroundColor: root.appForeground
                        mutedColor: root.mutedColor
                        reducedMotion: root.reducedMotion
                        onClicked: {
                            root.splitCompletionNotice = ""
                            root.splitReviewError = ""
                            backend.findAlbumGroupingSuggestions()
                        }
                    }
                }

                Label {
                    Layout.fillWidth: true
                    visible: root.splitCompletionNotice !== ""
                    text: root.splitCompletionNotice
                    color: root.appAccent
                    font.pixelSize: 12
                    font.bold: true
                    wrapMode: Text.WordWrap
                }

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: 12
                    color: root.splitReviewError !== "" ? root.errorColor : root.mutedColor
                    visible: backend.albumGroupingSuggestionsState !== "ready" || root.splitReviewError !== ""
                    text: root.splitReviewError !== "" ? root.splitReviewError
                          : backend.albumGroupingSuggestionsState === "loading" ? qsTr("Checking your library…")
                          : backend.albumGroupingSuggestionsState === "stale" ? qsTr("Your library changed. Check again for current suggestions.")
                          : backend.albumGroupingSuggestionsState === "error" ? qsTr("Could not check the library. See the error message.")
                          : ""
                }

                Label {
                    Layout.fillWidth: true
                    visible: backend.albumGroupingSuggestionsState === "ready"
                    text: backend.albumGroupingSuggestions.length === 0
                          ? qsTr("No likely splits found with these conservative rules.")
                          : qsTr("Suggestions: %1").arg(Number(backend.albumGroupingSuggestions.length).toLocaleString(Qt.locale(), 'f', 0))
                    font.pixelSize: 12
                    font.bold: backend.albumGroupingSuggestions.length > 0
                    color: backend.albumGroupingSuggestions.length > 0 ? root.appAccent : root.mutedColor
                    wrapMode: Text.WordWrap
                }

                Label {
                    Layout.fillWidth: true
                    visible: backend.albumGroupingSuggestionsState === "ready" && backend.albumGroupingSuggestions.length >= 100
                    text: qsTr("Showing up to 100 suggestions. Review each before applying.")
                    font.pixelSize: 11
                    color: root.mutedColor
                    wrapMode: Text.WordWrap
                }

                ListView {
                    id: splitList
                    objectName: "librarySplitSuggestionsList"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 8
                    boundsBehavior: Flickable.StopAtBounds
                    model: backend.albumGroupingSuggestionsState === "ready" ? backend.albumGroupingSuggestions : []
                    ScrollBar.vertical: LibraryScrollBar {
                        flickable: splitList
                        foregroundColor: root.mutedColor
                        accentColor: root.appAccent
                        reducedMotion: root.reducedMotion
                    }

                    delegate: Rectangle {
                        id: splitCard
                        required property var modelData
                        required property int index
                        width: Math.max(0, splitList.width - (splitList.contentHeight > splitList.height ? 14 : 0))
                        implicitHeight: splitRow.implicitHeight + 24
                        radius: 10
                        color: root.surfaceColor
                        border.color: root.borderColor
                        border.width: 1

                        RowLayout {
                            id: splitRow
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 12

                            Rectangle {
                                Layout.preferredWidth: 36
                                Layout.preferredHeight: 36
                                radius: 18
                                color: Qt.alpha(root.appAccent, 0.14)
                                Icon { anchors.centerIn: parent; name: "disc"; size: 18; color: root.appAccent }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Label {
                                    Layout.fillWidth: true
                                    text: splitCard.modelData.album || qsTr("Unknown album")
                                    font.pixelSize: 13
                                    font.bold: true
                                    color: root.appForeground
                                    elide: Text.ElideRight
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: splitCard.modelData.artist || qsTr("Unknown artist")
                                    font.pixelSize: 12
                                    color: root.mutedColor
                                    elide: Text.ElideRight
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Already grouped: %1 · Suggested: %2").arg(splitCard.modelData.baselineCount).arg(splitCard.modelData.collaborationCount)
                                    font.pixelSize: 11
                                    color: root.appForeground
                                    wrapMode: Text.WordWrap
                                }
                            }

                            SleekButton {
                                objectName: "libraryReviewSplitButton"
                                variant: "primary"
                                text: qsTr("Review")
                                implicitHeight: 32
                                fontSize: 12
                                focusPolicy: Qt.TabFocus
                                accentColor: root.appAccent
                                accentForeground: root.appAccentForeground
                                foregroundColor: root.appForeground
                                mutedColor: root.mutedColor
                                reducedMotion: root.reducedMotion
                                onClicked: root.reviewSuggestionRequested(splitCard.index)
                            }
                        }
                    }
                }
            }

            // =====================================================================
            // Tab 1: Duplicate Candidates Review
            // =====================================================================
            ColumnLayout {
                objectName: "libraryDuplicatesPane"
                spacing: 10

                Label {
                    objectName: "duplicateReviewDisclaimer"
                    text: qsTr("Groups match by case-insensitive title and artist only — live versions, remasters, and different encodings can match. Verify files locally before assuming copies are identical. Hiding removes copies from the library only; audio files are never modified or deleted, and you can restore them anytime from Hidden tracks.")
                    font.pixelSize: 12
                    color: root.mutedColor
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }

                // Verification toolbar
                RowLayout {
                    visible: !root.confirmingHide && backend.duplicateReviewState === "ready" && backend.duplicateGroups.length > 0
                    Layout.fillWidth: true
                    spacing: 8

                    SleekButton {
                        objectName: "verifyAllDuplicatesButton"
                        visible: !backend.verifyingDuplicates
                        variant: "subtle"
                        text: qsTr("Verify all files")
                        iconName: "shield"
                        iconSize: 13
                        implicitHeight: 32
                        fontSize: 12
                        focusPolicy: Qt.TabFocus
                        accentColor: root.appAccent
                        accentForeground: root.appAccentForeground
                        foregroundColor: root.appForeground
                        mutedColor: root.mutedColor
                        reducedMotion: root.reducedMotion
                        Accessible.name: text
                        onClicked: backend.verifyAllDuplicates()
                    }

                    SleekButton {
                        objectName: "cancelDuplicateVerifyButton"
                        visible: backend.verifyingDuplicates
                        variant: "subtle"
                        text: qsTr("Cancel verification")
                        iconName: "close"
                        iconSize: 13
                        implicitHeight: 32
                        fontSize: 12
                        focusPolicy: Qt.TabFocus
                        accentColor: root.appAccent
                        accentForeground: root.appAccentForeground
                        foregroundColor: root.appForeground
                        mutedColor: root.mutedColor
                        reducedMotion: root.reducedMotion
                        Accessible.name: text
                        onClicked: backend.cancelDuplicateVerification()
                    }

                    Label {
                        objectName: "duplicateVerifyProgressLabel"
                        visible: backend.verifyingDuplicates
                        text: qsTr("Verifying %1 of %2…").arg(backend.duplicateVerifyProgressCurrent).arg(backend.duplicateVerifyProgressTotal)
                        font.pixelSize: 12
                        font.bold: true
                        color: root.appAccent
                        Layout.fillWidth: true
                    }

                    Item { Layout.fillWidth: !backend.verifyingDuplicates }

                    Label {
                        text: qsTr("Groups: %1").arg(backend.duplicateGroups.length)
                        font.pixelSize: 12
                        color: root.mutedColor
                    }

                    SleekButton {
                        objectName: "duplicateReviewRefreshButton"
                        variant: "ghost"
                        text: qsTr("Check again")
                        iconName: "refresh"
                        iconSize: 13
                        implicitHeight: 32
                        fontSize: 12
                        focusPolicy: Qt.TabFocus
                        enabled: backend.duplicateReviewState !== "loading"
                        accentColor: root.appAccent
                        accentForeground: root.appAccentForeground
                        foregroundColor: root.appForeground
                        mutedColor: root.mutedColor
                        reducedMotion: root.reducedMotion
                        onClicked: backend.loadDuplicateReview()
                    }
                }

                // Status when loading/stale/error/empty
                RowLayout {
                    visible: !root.confirmingHide && (backend.duplicateReviewState !== "ready" || backend.duplicateGroups.length === 0)
                    Layout.fillWidth: true
                    spacing: 10

                    Label {
                        objectName: "duplicateReviewStatusLabel"
                        text: backend.duplicateReviewState === "loading"
                              ? qsTr("Checking your library for duplicate candidates…")
                              : backend.duplicateReviewState === "stale"
                                ? qsTr("Your library changed. Check again for current duplicate candidates.")
                                : backend.duplicateReviewState === "error"
                                  ? qsTr("Could not load duplicate candidates. See the error message.")
                                  : qsTr("No duplicate candidates found.")
                        font.pixelSize: 13
                        color: root.mutedColor
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    SleekButton {
                        visible: backend.duplicateReviewState === "stale" || backend.duplicateReviewState === "error" || backend.duplicateReviewState === "ready"
                        enabled: backend.duplicateReviewState !== "loading"
                        variant: "subtle"
                        text: qsTr("Check again")
                        iconName: "refresh"
                        iconSize: 13
                        implicitHeight: 32
                        fontSize: 12
                        focusPolicy: Qt.TabFocus
                        accentColor: root.appAccent
                        accentForeground: root.appAccentForeground
                        foregroundColor: root.appForeground
                        mutedColor: root.mutedColor
                        reducedMotion: root.reducedMotion
                        onClicked: backend.loadDuplicateReview()
                    }
                }

                // Inline bulk-hide confirmation pane
                ColumnLayout {
                    objectName: "duplicateHideConfirmPane"
                    visible: root.confirmingHide
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 10

                    Label {
                        text: qsTr("Hide %Ln other copies of \"%1\" from library?", "", root.confirmHideTracks.length).arg(root.confirmGroupTitle)
                        font.pixelSize: 15
                        font.bold: true
                        color: root.appForeground
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    CheckBox {
                        objectName: "duplicateMoveToTrashCheckBox"
                        checked: root.confirmMoveToTrash
                        text: qsTr("Also move audio files to Trash")
                        Accessible.name: text
                        onToggled: root.confirmMoveToTrash = checked
                    }

                    Label {
                        text: root.confirmMoveToTrash
                              ? qsTr("Selected audio files will be moved to your desktop Trash (reversible, never permanently deleted). If a file cannot be moved to Trash, that track stays in your library and is reported below.")
                              : qsTr("Your audio files will not be modified, moved, or deleted. Existing playlists, Favorites, queue entries, and listening history are preserved.")
                        font.pixelSize: 12
                        color: root.confirmMoveToTrash ? root.appAccent : root.mutedColor
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    Label {
                        objectName: "duplicateTrashFailuresLabel"
                        visible: root.confirmFailures.length > 0
                        text: {
                            const lines = []
                            for (let i = 0; i < root.confirmFailures.length; ++i) {
                                const f = root.confirmFailures[i]
                                lines.push((f.path || f.title || "") + " — " + (f.error || ""))
                            }
                            return lines.join("\n")
                        }
                        font.pixelSize: 11
                        font.bold: true
                        color: root.errorColor
                        wrapMode: Text.WrapAnywhere
                        Layout.fillWidth: true
                    }

                    Label {
                        visible: backend.exclusionsBusy
                        text: qsTr("Wait for the current library scan or import to finish before hiding tracks.")
                        font.pixelSize: 12
                        font.bold: true
                        color: root.appAccent
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    Label {
                        visible: root.confirmKeepTrack !== null
                        text: root.confirmKeepTrack
                              ? qsTr("Keeping: %1").arg(root.confirmKeepTrack.path || "")
                              : ""
                        font.pixelSize: 11
                        font.bold: true
                        color: root.appAccent
                        wrapMode: Text.WrapAnywhere
                        Layout.fillWidth: true
                    }

                    ListView {
                        id: confirmList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 6
                        boundsBehavior: Flickable.StopAtBounds
                        model: root.confirmHideTracks
                        ScrollBar.vertical: LibraryScrollBar {
                            flickable: confirmList
                            foregroundColor: root.mutedColor
                            accentColor: root.appAccent
                            reducedMotion: root.reducedMotion
                        }

                        delegate: Rectangle {
                            required property var modelData
                            width: Math.max(0, confirmList.width - (confirmList.contentHeight > confirmList.height ? 14 : 0))
                            implicitHeight: hideRowCol.implicitHeight + 16
                            radius: 8
                            color: root.surfaceColor
                            border.color: root.borderColor
                            border.width: 1

                            ColumnLayout {
                                id: hideRowCol
                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 2

                                Label {
                                    text: (modelData.codec ? modelData.codec.toUpperCase() : "—")
                                          + (modelData.bitrate > 0 ? (" · " + modelData.bitrate + " kbps") : "")
                                          + " · " + root.formatSize(modelData.fileSize)
                                          + " · " + root.formatDuration(modelData.durationSeconds)
                                    font.pixelSize: 12
                                    font.bold: true
                                    color: root.appForeground
                                    Layout.fillWidth: true
                                }
                                Label {
                                    text: modelData.path || ""
                                    font.pixelSize: 11
                                    color: root.mutedColor
                                    wrapMode: Text.WrapAnywhere
                                    Layout.fillWidth: true
                                }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        SleekButton {
                            objectName: "duplicateHideBackButton"
                            variant: "subtle"
                            text: qsTr("Back")
                            iconName: "back"
                            iconSize: 13
                            implicitHeight: 34
                            fontSize: 12
                            focusPolicy: Qt.TabFocus
                            accentColor: root.appAccent
                            accentForeground: root.appAccentForeground
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: root.reducedMotion
                            onClicked: root.confirmingHide = false
                        }

                        Item { Layout.fillWidth: true }

                        SleekButton {
                            objectName: "duplicateHideConfirmButton"
                            variant: "primary"
                            implicitHeight: 34
                            fontSize: 12
                            focusPolicy: Qt.TabFocus
                            enabled: root.confirmHideTracks.length > 0 && !backend.exclusionsBusy
                            accentColor: root.appAccent
                            accentForeground: root.appAccentForeground
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: root.reducedMotion
                            text: root.confirmMoveToTrash
                                  ? qsTr("Move %Ln files to Trash & hide", "", root.confirmHideTracks.length)
                                  : qsTr("Hide %Ln copies from library", "", root.confirmHideTracks.length)
                            onClicked: {
                                const ids = []
                                for (let i = 0; i < root.confirmHideTracks.length; ++i)
                                    ids.push(root.confirmHideTracks[i].trackId)
                                const result = backend.removeTracksFromLibrary(ids, root.confirmMoveToTrash)
                                if (result && result.ok) {
                                    root.confirmingHide = false
                                    root.confirmMoveToTrash = false
                                    root.confirmFailures = []
                                    root.keepSelection = ({})
                                    backend.loadDuplicateReview()
                                } else if (result) {
                                    root.confirmFailures = result.failures || []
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
                    visible: !root.confirmingHide && backend.duplicateReviewState === "ready" && backend.duplicateGroups.length > 0
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 12
                    boundsBehavior: Flickable.StopAtBounds
                    model: backend.duplicateReviewState === "ready" ? backend.duplicateGroups : []
                    ScrollBar.vertical: LibraryScrollBar {
                        flickable: groupsList
                        foregroundColor: root.mutedColor
                        accentColor: root.appAccent
                        reducedMotion: root.reducedMotion
                    }

                    delegate: Rectangle {
                        id: groupCard
                        objectName: "duplicateGroupCard"
                        required property var modelData
                        required property int index

                        readonly property real chosenKeepId: root.keepIdForGroup(modelData)

                        width: Math.max(0, groupsList.width - (groupsList.contentHeight > groupsList.height ? 14 : 0))
                        implicitHeight: groupCol.implicitHeight + 24
                        radius: 10
                        color: root.surfaceColor
                        border.color: root.borderColor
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
                                        color: root.appForeground
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }

                                    Label {
                                        objectName: "duplicateGroupVerification"
                                        text: root.groupVerificationLabel(groupCard.modelData.verificationState)
                                        font.pixelSize: 11
                                        font.bold: groupCard.modelData.verificationState === "identical"
                                                   || groupCard.modelData.verificationState === "partial_identical"
                                        color: groupCard.modelData.verificationState === "identical"
                                               ? root.appAccent : root.mutedColor
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                }

                                SleekButton {
                                    objectName: "verifyGroupButton"
                                    variant: "subtle"
                                    implicitHeight: 30
                                    fontSize: 11
                                    focusPolicy: Qt.TabFocus
                                    enabled: !backend.verifyingDuplicates
                                    accentColor: root.appAccent
                                    accentForeground: root.appAccentForeground
                                    foregroundColor: root.appForeground
                                    mutedColor: root.mutedColor
                                    reducedMotion: root.reducedMotion
                                    text: qsTr("Verify files")
                                    onClicked: backend.verifyDuplicateGroup(groupCard.index)
                                }

                                SleekButton {
                                    objectName: "hideOthersButton"
                                    variant: "primary"
                                    implicitHeight: 30
                                    fontSize: 11
                                    focusPolicy: Qt.TabFocus
                                    enabled: !backend.exclusionsBusy
                                    accentColor: root.appAccent
                                    accentForeground: root.appAccentForeground
                                    foregroundColor: root.appForeground
                                    mutedColor: root.mutedColor
                                    reducedMotion: root.reducedMotion
                                    text: qsTr("Hide others…")
                                    onClicked: root.beginHideConfirmation(groupCard.modelData)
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
                                    radius: 8
                                    color: isKept ? Qt.alpha(root.appAccent, root.appLight ? 0.10 : 0.14) : "transparent"
                                    border.color: isKept ? Qt.alpha(root.appAccent, 0.55) : root.borderColor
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
                                            onClicked: root.setKeepId(groupCard.modelData.groupKey, copyRow.modelData.trackId)
                                        }

                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 2

                                            Label {
                                                text: {
                                                    const parts = []
                                                    if (copyRow.modelData.album)
                                                        parts.push(copyRow.modelData.album)
                                                    parts.push(root.formatDuration(copyRow.modelData.durationSeconds))
                                                    if (copyRow.modelData.codec)
                                                        parts.push(copyRow.modelData.codec.toUpperCase())
                                                    if (copyRow.modelData.bitrate > 0)
                                                        parts.push(copyRow.modelData.bitrate + " kbps")
                                                    if (copyRow.modelData.sampleRate > 0)
                                                        parts.push((copyRow.modelData.sampleRate / 1000).toFixed(1) + " kHz")
                                                    parts.push(root.formatSize(copyRow.modelData.fileSize))
                                                    if (copyRow.modelData.playCount > 0)
                                                        parts.push(qsTr("%Ln plays", "", copyRow.modelData.playCount))
                                                    if (copyRow.modelData.favorite)
                                                        parts.push(qsTr("Favorite"))
                                                    if (copyRow.modelData.playlistCount > 0)
                                                        parts.push(qsTr("In %Ln playlists", "", copyRow.modelData.playlistCount))
                                                    return parts.join(" · ")
                                                }
                                                font.pixelSize: 11
                                                color: root.appForeground
                                                wrapMode: Text.WordWrap
                                                Layout.fillWidth: true
                                            }

                                            Label {
                                                visible: copyRow.isSuggested || copyRow.modelData.verificationStatus !== "unverified"
                                                text: {
                                                    const tags = []
                                                    if (copyRow.isSuggested)
                                                        tags.push(qsTr("Suggested to keep: %1").arg(root.reasonText(groupCard.modelData.suggestedReasonKey)))
                                                    const v = root.trackVerificationLabel(copyRow.modelData.verificationStatus)
                                                    if (v !== "")
                                                        tags.push(v)
                                                    return tags.join(" · ")
                                                }
                                                font.pixelSize: 11
                                                font.bold: true
                                                color: root.appAccent
                                                wrapMode: Text.WordWrap
                                                Layout.fillWidth: true
                                            }

                                            Label {
                                                text: copyRow.modelData.path || ""
                                                font.pixelSize: 10
                                                color: root.mutedColor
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
            }

            // =====================================================================
            // Tab 2: Hidden Tracks
            // =====================================================================
            ColumnLayout {
                objectName: "libraryHiddenTracksPane"
                spacing: 10

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    Label {
                        objectName: "hiddenTracksDescription"
                        text: qsTr("Hidden tracks are excluded from library browsing, search, and Home recommendations while keeping audio files untouched and retaining existing playlists, Favorites, queue entries, and listening history. Exclusions follow file paths: renaming or moving a file may add it as a new track, and replacing a file at the same path may keep it hidden.")
                        font.pixelSize: 12
                        color: root.mutedColor
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    SleekButton {
                        objectName: "hiddenTracksRefreshButton"
                        variant: "subtle"
                        text: qsTr("Refresh")
                        iconName: "refresh"
                        iconSize: 13
                        implicitHeight: 32
                        fontSize: 12
                        focusPolicy: Qt.TabFocus
                        accentColor: root.appAccent
                        accentForeground: root.appAccentForeground
                        foregroundColor: root.appForeground
                        mutedColor: root.mutedColor
                        reducedMotion: root.reducedMotion
                        Accessible.name: text
                        onClicked: backend.refreshHiddenTracks()
                    }
                }

                Label {
                    objectName: "hiddenTracksBusyLabel"
                    visible: backend.exclusionsBusy
                    text: qsTr("Wait for the current library scan or import to finish before restoring tracks.")
                    font.pixelSize: 12
                    font.bold: true
                    color: root.appAccent
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }

                Label {
                    objectName: "hiddenTracksEmptyLabel"
                    visible: backend.hiddenTrackCount === 0
                    text: qsTr("No hidden tracks.")
                    font.pixelSize: 13
                    color: root.mutedColor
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
                    boundsBehavior: Flickable.StopAtBounds
                    model: backend.hiddenTracks
                    ScrollBar.vertical: LibraryScrollBar {
                        flickable: hiddenList
                        foregroundColor: root.mutedColor
                        accentColor: root.appAccent
                        reducedMotion: root.reducedMotion
                    }

                    delegate: Rectangle {
                        id: rowCard
                        objectName: "hiddenTrackRow"
                        required property var modelData
                        required property int index

                        readonly property bool isAvailable: Boolean(modelData.restorable)
                        readonly property string statusKey: modelData.status || "missing_file"

                        width: Math.max(0, hiddenList.width - (hiddenList.contentHeight > hiddenList.height ? 14 : 0))
                        implicitHeight: rowLayout.implicitHeight + 24
                        radius: 10
                        color: root.surfaceColor
                        border.color: root.borderColor
                        border.width: 1

                        RowLayout {
                            id: rowLayout
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 12

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 3

                                Label {
                                    objectName: "hiddenRowTitle"
                                    text: rowCard.modelData.title || qsTr("Untitled")
                                    font.pixelSize: 13
                                    font.bold: true
                                    color: root.appForeground
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }

                                Label {
                                    text: {
                                        const artist = rowCard.modelData.artist ? rowCard.modelData.artist : qsTr("Unknown artist")
                                        return rowCard.modelData.album ? (artist + " · " + rowCard.modelData.album) : artist
                                    }
                                    font.pixelSize: 11
                                    color: root.mutedColor
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }

                                Label {
                                    text: rowCard.modelData.path || ""
                                    font.pixelSize: 11
                                    color: root.mutedColor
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
                                    color: rowCard.isAvailable ? root.appAccent : root.mutedColor
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }
                            }

                            SleekButton {
                                objectName: "hiddenTrackRestoreButton"
                                variant: "primary"
                                implicitHeight: 32
                                fontSize: 12
                                focusPolicy: Qt.TabFocus
                                enabled: rowCard.isAvailable && !backend.exclusionsBusy
                                accentColor: root.appAccent
                                accentForeground: root.appAccentForeground
                                foregroundColor: root.appForeground
                                mutedColor: root.mutedColor
                                reducedMotion: root.reducedMotion
                                text: qsTr("Restore")
                                Accessible.name: qsTr("Restore %1").arg(rowCard.modelData.title || "")
                                onClicked: backend.restoreHiddenTrack(rowCard.modelData.trackId)
                            }
                        }
                    }
                }
            }
        }
    }
}
