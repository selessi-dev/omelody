import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    objectName: "homeView"
    property color appForeground
    property color appBackground
    property color mutedColor
    property color panelColor
    property color surfaceColor
    property color appAccent
    property color appAccentForeground
    property bool reducedMotion: false
    property var recent: []
    property var added: []
    // View-only: selecting a period never changes saved Home preferences.
    property string addedPeriod: "all"
    property var discovery: []
    property var dailyMix: []
    property var onThisDay: []
    property var favorites: []
    property var forgotten: []
    property var rotationTracks: []
    property var unplayedAlbums: []
    property var favoriteAlbums: []
    property var suggestedAlbums: []
    property string previewMixId: ""
    readonly property bool mixPreviewOpen: mixPreviewPopup.opened
    readonly property var previewMix: {
        const list = backend.homeMixes || []
        for (let i = 0; i < list.length; ++i)
            if (list[i].id === previewMixId)
                return list[i]
        return null
    }
    function openMixPreview(mixId) {
        previewMixId = mixId
        mixPreviewPopup.open()
    }
    function formatTrackDuration(seconds) {
        if (!seconds || seconds <= 0)
            return ""
        const total = Math.floor(seconds)
        const mins = Math.floor(total / 60)
        const secs = total % 60
        return mins + ":" + (secs < 10 ? "0" + secs : secs)
    }
    signal browseRequested()
    signal albumRequested(string title, string artist)
    signal genreRequested(string tag)
    signal nowPlayingRequested()
    signal lyricsRequested()
    property bool customizing: false
    readonly property var preferences: backend.homePreferences
    readonly property bool compact: preferences.density === "compact"
    readonly property bool allSectionsHidden: !preferences.sections.some(s => s.visible)
    property var refreshedCurrentTrackId: 0
    property bool showContinue: false
    property bool snapshotApplied: false
    readonly property bool hasSnapshot: backend.homeRecommendations._day !== undefined
    readonly property bool showSnapshot: snapshotApplied && (backend.homeRecommendationsState === "ready"
        || (backend.homeRecommendationsState === "loading" && hasSnapshot))
    // Snapshot data can be absent, stale, loading or failed. Never make
    // playback controls depend on recommendation availability.
    readonly property bool continueAvailable: backend.hasCurrentTrack
        && (backend.homeRecommendationsState !== "ready"
            || refreshedCurrentTrackId !== backend.currentTrackId || showContinue)
    // Preserve the theme's secondary hue where possible, but ensure body text
    // remains readable against the actual surface on which it is drawn.
    // Main's window background is opaque: theme files accept #RRGGBB only,
    // and the built-in modes also use opaque colors. Cards are drawn directly
    // over that background, not over another panel.
    function overBackground(color) {
        return Qt.rgba(color.r * color.a + appBackground.r * (1 - color.a),
                       color.g * color.a + appBackground.g * (1 - color.a),
                       color.b * color.a + appBackground.b * (1 - color.a), 1)
    }
    function readableSecondary(bg) {
        function linear(c) { return c <= 0.04045 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4) }
        function luminance(c) { return 0.2126 * linear(c.r) + 0.7152 * linear(c.g) + 0.0722 * linear(c.b) }
        function contrast(a, b) {
            const x = luminance(a), y = luminance(b)
            return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05)
        }
        const base = Qt.rgba(mutedColor.r * mutedColor.a + bg.r * (1 - mutedColor.a),
                             mutedColor.g * mutedColor.a + bg.g * (1 - mutedColor.a),
                             mutedColor.b * mutedColor.a + bg.b * (1 - mutedColor.a), 1)
        if (contrast(base, bg) >= 4.5) return base
        const black = Qt.rgba(0, 0, 0, 1), white = Qt.rgba(1, 1, 1, 1)
        const target = contrast(black, bg) > contrast(white, bg) ? black : white
        let low = 0, high = 1
        for (let i = 0; i < 16; ++i) {
            const t = (low + high) / 2
            const color = Qt.rgba(base.r * (1 - t) + target.r * t, base.g * (1 - t) + target.g * t, base.b * (1 - t) + target.b * t, 1)
            if (contrast(color, bg) >= 4.51) high = t
            else low = t
        }
        return Qt.rgba(base.r * (1 - high) + target.r * high, base.g * (1 - high) + target.g * high, base.b * (1 - high) + target.b * high, 1)
    }
    readonly property color secondaryText: readableSecondary(appBackground)
    readonly property color panelSecondaryText: readableSecondary(overBackground(panelColor))
    readonly property color surfaceSecondaryText: readableSecondary(overBackground(surfaceColor))

    function sectionTitle(id) {
        switch (id) {
        case "continue": return qsTr("Continue listening")
        case "mixes": return qsTr("Made for you")
        case "recent": return qsTr("Recently played")
        case "added": return qsTr("Recently added")
        case "discover": return qsTr("Rediscover your library")
        case "dailyMix": return qsTr("Daily Mix")
        case "onThisDay": return qsTr("On this day")
        case "favorites": return qsTr("Your favorites")
        case "forgotten": return qsTr("Forgotten favorites")
        case "rotation": return qsTr("Heavy rotation")
        case "unplayedAlbums": return qsTr("Albums with no recorded plays")
        case "favoriteAlbums": return qsTr("Albums containing favorites")
        case "suggestedAlbums": return qsTr("Albums sharing a library artist group with a favorite track")
        case "milestones": return qsTr("Listening milestones")
        case "genres": return qsTr("Explore your genres")
        }
        return ""
    }
    function sectionDescription(id) {
        switch (id) {
        case "mixes": return qsTr("Local mixes built from your library and listening history. Refreshing or previewing never changes your queue.")
        case "favorites": return qsTr("Tracks you marked as favorites.")
        case "forgotten": return qsTr("Favorites not played in over 30 days.")
        case "rotation": return qsTr("Most played in the last 30 days, based on recorded plays.")
        case "discover": return qsTr("A selection of tracks with few or no recorded plays.")
        case "dailyMix": return qsTr("A daily selection from your local library, changing at midnight UTC. Tracks shown in earlier sections are omitted.")
        case "onThisDay": return qsTr("Recorded plays on this local calendar date in the previous 100 years.")
        case "unplayedAlbums": return qsTr("Every track in these album groups has no recorded plays.")
        case "favoriteAlbums": return qsTr("Album groups with at least one favorite track.")
        case "suggestedAlbums": return qsTr("Uses the exact library artist grouping of an album containing a favorite track. The grouping uses album artist when present, otherwise track artist. Compilation groups may include unrelated performers.")
        case "genres": return qsTr("Exact genre tag groups from your library; combined tags are shown as stored.")
        }
        return ""
    }
    function cardReason(id) {
        switch (id) {
        case "recent": return qsTr("Recently recorded play")
        case "added": return qsTr("Recently added with a known import date")
        case "favorites": return qsTr("Saved as a favorite")
        case "forgotten": return qsTr("Favorite last played over 30 days ago")
        case "rotation": return qsTr("Recorded plays in the last 30 days")
        case "discover": return qsTr("Few or no recorded plays")
        case "dailyMix": return qsTr("Selected for today's deterministic Daily Mix")
        case "onThisDay": return qsTr("Recorded play on this date in a previous year")
        case "unplayedAlbums": return qsTr("No recorded plays in this album group")
        case "favoriteAlbums": return qsTr("Contains a favorite track")
        case "suggestedAlbums": return qsTr("Shares a library artist group with an album containing a favorite track.")
        }
        return ""
    }
    function emptyMessage(id) {
        const key = id === "added" && addedPeriod !== "all" ? "added_" + addedPeriod : id
        if ((backend.homeRecommendations[key] || []).length > 0)
            return qsTr("Items in this selection are already shown in earlier Home sections.")
        switch (id) {
        case "mixes": return qsTr("No local mixes available yet.")
        case "recent": return qsTr("No recorded listening history yet.")
        case "added": return addedPeriod === "all"
                    ? qsTr("No recent additions to show.")
                    : qsTr("No additions with a known import date in this period.")
        case "discover": return qsTr("No tracks found in this rediscovery sample.")
        case "dailyMix": return qsTr("No tracks found in today's Daily Mix sample.")
        case "onThisDay": return qsTr("No recorded plays on this date in previous years.")
        case "favorites": return qsTr("No favorite tracks yet.")
        case "forgotten": return qsTr("No favorites qualify for this section yet.")
        case "rotation": return qsTr("No tracks qualify based on recorded plays in the last 30 days.")
        case "unplayedAlbums": return qsTr("No album groups without recorded plays found.")
        case "favoriteAlbums": return qsTr("No album groups containing favorites found.")
        case "suggestedAlbums": return qsTr("No eligible albums share a library artist group with an album containing a favorite track.")
        case "genres": return qsTr("No genre tags found in your library.")
        }
        return ""
    }
    function updateSection(index, field, value) {
        const sections = displayedSections().map(s => ({ id: s.id, visible: s.visible, pinned: s.pinned }))
        if (index < 0 || index >= sections.length) return
        sections[index][field] = value
        if (field === "pinned") {
            const item = sections.splice(index, 1)[0]
            const firstUnpinned = sections.findIndex(s => !s.pinned)
            sections.splice(value && firstUnpinned !== -1 ? firstUnpinned : sections.length, 0, item)
        }
        backend.setHomePreferences({ version: 3, density: preferences.density, sections: sections })
    }
    function moveSection(index, delta) {
        const sections = displayedSections().map(s => ({ id: s.id, visible: s.visible, pinned: s.pinned }))
        const target = index + delta
        if (index < 0 || index >= sections.length || Math.abs(delta) !== 1
                || target < 0 || target >= sections.length || sections[index].pinned !== sections[target].pinned)
            return
        const item = sections.splice(index, 1)[0]
        sections.splice(target, 0, item)
        backend.setHomePreferences({ version: 3, density: preferences.density, sections: sections })
    }
    function displayedSections() {
        const sections = preferences.sections.slice()
        return sections.filter(s => s.pinned).concat(sections.filter(s => !s.pinned))
    }
    function restoreCustomizationFocus(sectionId, control) {
        Qt.callLater(function() {
            for (let i = 0; i < sectionEditor.count; ++i) {
                const row = sectionEditor.itemAt(i)
                if (row && row.modelData.id === sectionId) {
                    focusScrollTimer.target = row.focusControl(control)
                    focusScrollTimer.restart()
                    return
                }
            }
        })
    }

    function refresh() {
        backend.requestHomeRecommendations()
    }
    function applyRecommendations() {
        snapshotApplied = true
        const seen = {}
        const seenAlbums = new Set()
        const sections = displayedSections()
        refreshedCurrentTrackId = backend.hasCurrentTrack ? backend.currentTrackId : 0
        let continueShown = false
        function unique(items, maximum) {
            const result = []
            for (let i = 0; i < items.length && result.length < maximum; ++i) {
                const item = items[i]
                if (!seen[item.id]) {
                    seen[item.id] = true
                    result.push(item)
                }
            }
            return result
        }
        const results = { recent: [], added: [], dailyMix: [], onThisDay: [], favorites: [], forgotten: [], rotation: [], discover: [], unplayedAlbums: [], favoriteAlbums: [], suggestedAlbums: [] }
        // Visible sections claim tracks in their actual pinned-first display order.
        for (let i = 0; i < sections.length; ++i) {
            const s = sections[i]
            if (!s.visible)
                continue
            if (s.id === "continue") {
                if (refreshedCurrentTrackId && !seen[refreshedCurrentTrackId]) {
                    seen[refreshedCurrentTrackId] = true
                    continueShown = true
                }
                continue
            }
            if (s.id === "mixes" || s.id === "milestones" || s.id === "genres")
                continue
            if (s.id === "unplayedAlbums" || s.id === "favoriteAlbums" || s.id === "suggestedAlbums") {
                if (s.visible) {
                    const albums = backend.homeRecommendations[s.id] || []
                    for (let j = 0; j < albums.length && results[s.id].length < 6; ++j) {
                        const key = JSON.stringify([albums[j].title, albums[j].artist])
                        if (!seenAlbums.has(key)) {
                            seenAlbums.add(key)
                            results[s.id].push(albums[j])
                        }
                    }
                }
                continue
            }
            const key = s.id === "added" && addedPeriod !== "all" ? "added_" + addedPeriod : s.id
            results[s.id] = unique(backend.homeRecommendations[key] || [], s.id === "discover" || s.id === "dailyMix" ? 8 : 6)
        }
        showContinue = continueShown
        recent = results.recent
        added = results.added
        favorites = results.favorites
        forgotten = results.forgotten
        rotationTracks = results.rotation
        discovery = results.discover
        dailyMix = results.dailyMix
        onThisDay = results.onThisDay
        unplayedAlbums = results.unplayedAlbums
        favoriteAlbums = results.favoriteAlbums
        suggestedAlbums = results.suggestedAlbums
    }
    Component.onCompleted: refresh()
    onAddedPeriodChanged: applyRecommendations()
    Timer { id: refreshTimer; interval: 100; repeat: false; onTriggered: root.refresh() }
    Timer {
        id: focusScrollTimer
        property var target: null
        // Allow the rebuilt editor's layouts to settle before measuring.
        interval: 50
        repeat: false
        onTriggered: {
            if (!target || !target.activeFocus) return
            const row = target.parent
            const top = row.mapToItem(scroller.contentItem, 0, 0).y
            const bottom = top + row.height
            let y = scroller.contentY
            if (top < y) y = top
            else if (bottom > y + scroller.height) y = bottom - scroller.height
            scroller.contentY = Math.max(0, Math.min(y, Math.max(0, scroller.contentHeight - scroller.height)))
        }
    }
    Connections {
        target: backend
        function onLibraryChanged() { refreshTimer.restart() }
        function onHomeHistoryChanged() { refreshTimer.restart() }
        function onHomePreferencesChanged() { refreshTimer.restart() }
        function onHomeRecommendationsChanged() { root.applyRecommendations() }
        function onPlaybackChanged() {
            if ((backend.hasCurrentTrack ? backend.currentTrackId : 0) !== root.refreshedCurrentTrackId)
                refreshTimer.restart()
        }
    }

    Flickable {
        id: scroller
        objectName: "homeScroller"
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: content.implicitHeight + 64
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { }
        SmoothWheelScroll { flickable: scroller; reducedMotion: root.reducedMotion }

        ColumnLayout {
            id: content
            x: 28
            y: 28
            width: Math.max(0, scroller.width - 56)
            spacing: 22
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Label {
                    objectName: "homeSelectionNotice"
                    visible: !root.allSectionsHidden && backend.homeRecommendationsState === "ready"
                    text: qsTr("Home shows limited selections; earlier visible sections take priority. Rediscovery and Daily Mix use samples.")
                    color: root.secondaryText
                    font.pixelSize: 12
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                Item {
                    visible: !(!root.allSectionsHidden && backend.homeRecommendationsState === "ready")
                    Layout.fillWidth: true
                }
                SleekButton {
                    objectName: "homeRefreshButton"
                    text: backend.homeRecommendationsState === "error" ? qsTr("Retry") : qsTr("Refresh")
                    variant: "subtle"
                    focusPolicy: Qt.TabFocus
                    activeFocusOnTab: true
                    accentColor: root.appAccent
                    accentForeground: root.appAccentForeground
                    foregroundColor: root.appForeground
                    mutedColor: root.mutedColor
                    reducedMotion: root.reducedMotion
                    onClicked: root.refresh()
                }
                SleekButton {
                    objectName: "homeCustomizeButton"
                    text: root.customizing ? qsTr("Done") : qsTr("Customize")
                    variant: root.customizing ? "primary" : "subtle"
                    focusPolicy: Qt.TabFocus
                    activeFocusOnTab: true
                    accentColor: root.appAccent
                    accentForeground: root.appAccentForeground
                    foregroundColor: root.appForeground
                    mutedColor: root.mutedColor
                    reducedMotion: root.reducedMotion
                    onClicked: root.customizing = !root.customizing
                }
            }
            ColumnLayout {
                visible: root.customizing
                Layout.fillWidth: true
                Keys.onShortcutOverride: function(event) {
                    if (event.key === Qt.Key_Space)
                        event.accepted = true
                }
                Label { text: qsTr("Pinned sections appear first. Reorder sections within each group."); color: root.secondaryText; wrapMode: Text.Wrap; Layout.fillWidth: true }
                Repeater {
                    id: sectionEditor
                    model: root.displayedSections()
                    delegate: RowLayout {
                        required property var modelData
                        required property int index
                        function focusControl(control) {
                            let target = control === "visible" ? visibilityCheck
                                       : control === "pinned" ? pinCheck
                                       : control === "up" ? upButton : downButton
                            if (!target.enabled)
                                target = control === "up" ? downButton : upButton
                            if (!target.enabled)
                                target = pinCheck
                            target.forceActiveFocus()
                            return target
                        }
                        Layout.fillWidth: true
                        CheckBox {
                            id: visibilityCheck
                            objectName: "homeSectionVisible_" + modelData.id
                            text: root.sectionTitle(modelData.id)
                            checked: modelData.visible
                            Layout.fillWidth: true
                            onClicked: { if (activeFocus) root.restoreCustomizationFocus(modelData.id, "visible"); root.updateSection(index, "visible", checked) }
                        }
                        CheckBox {
                            id: pinCheck
                            objectName: "homeSectionPin_" + modelData.id
                            text: qsTr("Pin")
                            Accessible.name: qsTr("Pin %1").arg(root.sectionTitle(modelData.id))
                            checked: modelData.pinned
                            onClicked: { if (activeFocus) root.restoreCustomizationFocus(modelData.id, "pinned"); root.updateSection(index, "pinned", checked) }
                        }
                        Button { id: upButton; objectName: "homeSectionUp_" + modelData.id; text: qsTr("Up"); enabled: index > 0 && root.displayedSections()[index - 1].pinned === modelData.pinned; Accessible.name: qsTr("Move %1 up").arg(root.sectionTitle(modelData.id)); onClicked: { if (activeFocus) root.restoreCustomizationFocus(modelData.id, "up"); root.moveSection(index, -1) } }
                        Button { id: downButton; objectName: "homeSectionDown_" + modelData.id; text: qsTr("Down"); enabled: index + 1 < root.displayedSections().length && root.displayedSections()[index + 1].pinned === modelData.pinned; Accessible.name: qsTr("Move %1 down").arg(root.sectionTitle(modelData.id)); onClicked: { if (activeFocus) root.restoreCustomizationFocus(modelData.id, "down"); root.moveSection(index, 1) } }
                    }
                }
                RowLayout {
                    Label { text: qsTr("Density"); color: root.appForeground }
                    ComboBox {
                        objectName: "homeDensity"
                        model: [qsTr("Comfortable"), qsTr("Compact")]
                        currentIndex: root.compact ? 1 : 0
                        onActivated: backend.setHomePreferences({ version: 3, density: currentIndex === 1 ? "compact" : "comfortable", sections: root.preferences.sections })
                    }
                    SleekButton {
                        objectName: "homeResetButton"
                        text: qsTr("Reset Home")
                        variant: "subtle"
                        focusPolicy: Qt.TabFocus
                        activeFocusOnTab: true
                        accentColor: root.appAccent
                        accentForeground: root.appAccentForeground
                        foregroundColor: root.appForeground
                        mutedColor: root.mutedColor
                        reducedMotion: root.reducedMotion
                        onClicked: backend.resetHomePreferences()
                    }
                }
            }
            ColumnLayout {
                visible: root.allSectionsHidden
                Layout.fillWidth: true
                Label { objectName: "homeAllHidden"; text: qsTr("All Home sections are hidden."); color: root.secondaryText; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                SleekButton {
                    objectName: "homeShowCustomization"
                    text: qsTr("Customize")
                    variant: "subtle"
                    focusPolicy: Qt.TabFocus
                    activeFocusOnTab: true
                    accentColor: root.appAccent
                    accentForeground: root.appAccentForeground
                    foregroundColor: root.appForeground
                    mutedColor: root.mutedColor
                    reducedMotion: root.reducedMotion
                    onClicked: root.customizing = true
                }
            }
            Label {
                objectName: "homeSnapshotStatus"
                visible: backend.homeRecommendationsState === "error" || (!root.allSectionsHidden && backend.homeRecommendationsState !== "ready")
                text: backend.homeRecommendationsState === "error" ? qsTr("Home recommendations could not be loaded. Select Retry to try again.") : backend.homeRecommendations._day !== undefined ? qsTr("Refreshing Home recommendations…") : qsTr("Loading Home recommendations…")
                color: root.secondaryText
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Repeater {
                model: root.displayedSections()
                delegate: ColumnLayout {
                    required property var modelData
                    readonly property string shelfId: modelData.id
                    readonly property bool albumShelf: modelData.id === "unplayedAlbums" || modelData.id === "favoriteAlbums" || modelData.id === "suggestedAlbums"
                    readonly property var items: modelData.id === "mixes" ? (backend.homeMixes || []) : modelData.id === "genres" ? (backend.homeRecommendations.genres || []) : modelData.id === "recent" ? root.recent : modelData.id === "added" ? root.added : modelData.id === "onThisDay" ? root.onThisDay : modelData.id === "dailyMix" ? root.dailyMix : modelData.id === "favorites" ? root.favorites : modelData.id === "forgotten" ? root.forgotten : modelData.id === "rotation" ? root.rotationTracks : modelData.id === "discover" ? root.discovery : modelData.id === "unplayedAlbums" ? root.unplayedAlbums : modelData.id === "favoriteAlbums" ? root.favoriteAlbums : modelData.id === "suggestedAlbums" ? root.suggestedAlbums : []
                    visible: modelData.visible
                    Layout.fillWidth: true
                    spacing: 10
                    Rectangle {
                        id: heroCard
                        visible: modelData.id === "continue" && root.continueAvailable
                        readonly property color heroAccent: backend.currentArtworkAccent !== "" ? backend.currentArtworkAccent : root.appAccent
                        Layout.fillWidth: true
                        implicitHeight: heroRow.implicitHeight + (root.compact ? 22 : 32)
                        radius: 14
                        color: root.panelColor
                        border.width: 1
                        border.color: Qt.alpha(heroAccent, 0.28)
                        clip: true

                        Rectangle {
                            anchors.fill: parent
                            gradient: Gradient {
                                orientation: Gradient.Horizontal
                                GradientStop { position: 0.0; color: Qt.alpha(heroCard.heroAccent, 0.16) }
                                GradientStop { position: 0.55; color: Qt.alpha(heroCard.heroAccent, 0.04) }
                                GradientStop { position: 1.0; color: "transparent" }
                            }
                        }

                        RowLayout {
                            id: heroRow
                            anchors.fill: parent
                            anchors.margins: root.compact ? 11 : 16
                            spacing: 18

                            CoverArt {
                                Layout.preferredWidth: root.compact ? 68 : 96
                                Layout.preferredHeight: Layout.preferredWidth
                                artworkUrl: backend.currentArtworkUrl
                                accentColor: backend.currentArtworkAccent
                                fallbackAccent: root.appAccent
                                cornerRadius: 10
                                glyphSize: 32
                                decodeSize: 200
                                HoverHandler { cursorShape: Qt.PointingHandCursor }
                                TapHandler { onTapped: root.nowPlayingRequested() }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 5

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Label {
                                        text: backend.playing ? qsTr("NOW PLAYING") : qsTr("CONTINUE LISTENING")
                                        color: root.appAccent
                                        font.pixelSize: 10
                                        font.bold: true
                                        font.letterSpacing: 1
                                    }
                                    Rectangle {
                                        visible: backend.currentAudioBadge !== ""
                                        radius: 8
                                        color: Qt.alpha(root.appForeground, 0.08)
                                        implicitWidth: heroCodecLbl.implicitWidth + 12
                                        implicitHeight: 18
                                        Label {
                                            id: heroCodecLbl
                                            anchors.centerIn: parent
                                            text: backend.currentAudioBadge
                                            font.pixelSize: 9
                                            font.bold: true
                                            color: root.panelSecondaryText
                                        }
                                    }
                                    Item { Layout.fillWidth: true }
                                }

                                Label {
                                    text: backend.currentTitle
                                    color: root.appForeground
                                    font.pixelSize: root.compact ? 16 : 20
                                    font.bold: true
                                    elide: Text.ElideRight
                                    horizontalAlignment: Text.AlignLeft
                                    Layout.fillWidth: true
                                }

                                Label {
                                    text: backend.currentAlbum !== ""
                                          ? (backend.currentArtist + " · " + backend.currentAlbum)
                                          : backend.currentArtist
                                    color: root.panelSecondaryText
                                    font.pixelSize: 13
                                    elide: Text.ElideRight
                                    horizontalAlignment: Text.AlignLeft
                                    Layout.fillWidth: true
                                }

                                Flow {
                                    Layout.fillWidth: true
                                    Layout.topMargin: 4
                                    spacing: 8

                                    SleekButton {
                                        objectName: "homeResumeButton"
                                        text: backend.playing ? qsTr("Pause") : qsTr("Resume")
                                        iconName: backend.playing ? "pause" : "play"
                                        variant: "primary"
                                        focusPolicy: Qt.TabFocus
                                        activeFocusOnTab: true
                                        accentColor: root.appAccent
                                        accentForeground: root.appAccentForeground
                                        foregroundColor: root.appForeground
                                        mutedColor: root.mutedColor
                                        reducedMotion: root.reducedMotion
                                        onClicked: backend.playing ? backend.pausePlayback() : backend.resumePlayback()
                                    }

                                    SleekButton {
                                        objectName: "homeHeroOpenPlayer"
                                        text: qsTr("Open player")
                                        iconName: "queue"
                                        variant: "subtle"
                                        focusPolicy: Qt.TabFocus
                                        activeFocusOnTab: true
                                        accentColor: root.appAccent
                                        accentForeground: root.appAccentForeground
                                        foregroundColor: root.appForeground
                                        mutedColor: root.mutedColor
                                        reducedMotion: root.reducedMotion
                                        onClicked: root.nowPlayingRequested()
                                    }

                                    SleekButton {
                                        text: qsTr("Lyrics")
                                        iconName: "lyrics"
                                        variant: "subtle"
                                        focusPolicy: Qt.TabFocus
                                        activeFocusOnTab: true
                                        accentColor: root.appAccent
                                        accentForeground: root.appAccentForeground
                                        foregroundColor: root.appForeground
                                        mutedColor: root.mutedColor
                                        reducedMotion: root.reducedMotion
                                        onClicked: root.lyricsRequested()
                                    }

                                    SleekButton {
                                        visible: backend.currentAlbum !== ""
                                        text: qsTr("Go to album")
                                        variant: "subtle"
                                        focusPolicy: Qt.TabFocus
                                        activeFocusOnTab: true
                                        accentColor: root.appAccent
                                        accentForeground: root.appAccentForeground
                                        foregroundColor: root.appForeground
                                        mutedColor: root.mutedColor
                                        reducedMotion: root.reducedMotion
                                        onClicked: root.albumRequested(backend.currentAlbum, backend.currentArtist)
                                    }

                                    SleekIconButton {
                                        width: 32
                                        height: 32
                                        enabled: backend.currentTrackInLibrary
                                        focusPolicy: Qt.TabFocus
                                        iconName: backend.currentTrackFavorite ? "heart-filled" : "heart"
                                        active: backend.currentTrackFavorite
                                        tooltipText: active ? qsTr("Remove from favorites") : qsTr("Add to favorites")
                                        accentColor: root.appAccent
                                        foregroundColor: root.appForeground
                                        mutedColor: root.mutedColor
                                        reducedMotion: root.reducedMotion
                                        onClicked: backend.toggleFavorite(backend.currentTrackId)
                                    }
                                }
                            }
                        }
                    }
                    GridLayout {
                        visible: modelData.id !== "continue" || !root.continueAvailable
                        Layout.fillWidth: true
                        columns: width < 450 ? 1 : 2
                        Label { text: root.sectionTitle(modelData.id); color: root.appForeground; font.pixelSize: 19; font.bold: true; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        ComboBox {
                            id: addedPeriodBox
                            objectName: modelData.id === "added" ? "homeAddedPeriod" : ""
                            visible: modelData.id === "added"
                            model: [qsTr("All recent additions"), qsTr("Today"), qsTr("This week"), qsTr("This month")]
                            Layout.minimumWidth: Math.max(periodMetrics.width, todayMetrics.width, weekMetrics.width, monthMetrics.width) + leftPadding + rightPadding + 36
                            Layout.preferredWidth: Layout.minimumWidth
                            TextMetrics { id: periodMetrics; font: addedPeriodBox.font; text: qsTr("All recent additions") }
                            TextMetrics { id: todayMetrics; font: addedPeriodBox.font; text: qsTr("Today") }
                            TextMetrics { id: weekMetrics; font: addedPeriodBox.font; text: qsTr("This week") }
                            TextMetrics { id: monthMetrics; font: addedPeriodBox.font; text: qsTr("This month") }
                            currentIndex: ["all", "today", "week", "month"].indexOf(root.addedPeriod)
                            Accessible.name: qsTr("Recently added period")
                            onActivated: root.addedPeriod = ["all", "today", "week", "month"][currentIndex]
                        }
                    }
                    Label {
                        objectName: "homeEmpty_" + modelData.id
                        visible: modelData.id !== "milestones" && (modelData.id === "continue" ? !root.continueAvailable : root.showSnapshot && items.length === 0)
                        text: modelData.id === "continue" ? (backend.hasCurrentTrack ? qsTr("Matching items are already shown in other Home sections.") : qsTr("Nothing to resume yet.")) : root.emptyMessage(modelData.id)
                        color: root.secondaryText
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    Label { visible: modelData.id !== "continue" && root.showSnapshot && items.length > 0 && root.sectionDescription(modelData.id) !== ""; text: root.sectionDescription(modelData.id); color: root.secondaryText; font.pixelSize: 12; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                    GridLayout {
                        visible: modelData.id === "mixes" && root.showSnapshot && items.length > 0
                        Layout.fillWidth: true
                        columns: width >= 840 ? 3 : (width >= 540 ? 2 : 1)
                        columnSpacing: 12
                        rowSpacing: 12
                        Repeater {
                            model: shelfId === "mixes" ? items : []
                            delegate: Rectangle {
                                id: mixCard
                                required property var modelData
                                readonly property bool isEligible: Boolean(modelData.eligible)
                                readonly property bool isActiveMix: backend.activeMixId === modelData.id
                                readonly property string mixAccent: modelData.accent || root.appAccent
                                objectName: "homeMixCard_" + modelData.id
                                Layout.fillWidth: true
                                implicitHeight: mixCardLayout.implicitHeight + (root.compact ? 20 : 26)
                                radius: 12
                                color: mixCardHover.hovered && isEligible ? root.surfaceColor : root.panelColor
                                border.width: activeFocus ? 2 : (isActiveMix ? 1.5 : 1)
                                border.color: activeFocus || isActiveMix
                                              ? root.appAccent
                                              : Qt.alpha(root.appForeground, isEligible ? 0.10 : 0.06)
                                activeFocusOnTab: isEligible
                                HoverHandler { id: mixCardHover }
                                Accessible.role: Accessible.Button
                                Accessible.name: isEligible
                                                 ? (modelData.title + ". " + modelData.reason)
                                                 : (modelData.title + ". " + modelData.unlockHint)
                                Accessible.onPressAction: if (isEligible) root.openMixPreview(modelData.id)
                                Keys.onReturnPressed: if (isEligible) root.openMixPreview(modelData.id)
                                Keys.onSpacePressed: if (isEligible) root.openMixPreview(modelData.id)
                                Keys.onShortcutOverride: function(event) {
                                    if (event.key === Qt.Key_Space && mixCard.activeFocus)
                                        event.accepted = true
                                }
                                ColumnLayout {
                                    id: mixCardLayout
                                    anchors.fill: parent
                                    anchors.margins: root.compact ? 10 : 13
                                    spacing: 10
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 12
                                        PlaylistCollage {
                                            Layout.preferredWidth: root.compact ? 60 : 78
                                            Layout.preferredHeight: Layout.preferredWidth
                                            covers: mixCard.isEligible ? (mixCard.modelData.coverUrls || []) : []
                                            appAccent: mixCard.mixAccent
                                            cornerRadius: 8
                                            opacity: mixCard.isEligible ? 1.0 : 0.55
                                        }
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 3
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 6
                                                Label {
                                                    text: mixCard.modelData.title
                                                    color: root.appForeground
                                                    font.pixelSize: 15
                                                    font.bold: true
                                                    elide: Text.ElideRight
                                                    Layout.fillWidth: true
                                                }
                                                Rectangle {
                                                    visible: mixCard.isActiveMix || !mixCard.isEligible
                                                    radius: 4
                                                    color: mixCard.isActiveMix
                                                           ? root.appAccent
                                                           : Qt.alpha(root.appForeground, 0.09)
                                                    implicitWidth: badgeLabel.implicitWidth + 10
                                                    implicitHeight: badgeLabel.implicitHeight + 4
                                                    Label {
                                                        id: badgeLabel
                                                        anchors.centerIn: parent
                                                        text: mixCard.isActiveMix ? qsTr("Playing") : qsTr("Locked")
                                                        color: mixCard.isActiveMix
                                                               ? root.appAccentForeground
                                                               : (mixCardHover.hovered && mixCard.isEligible ? root.surfaceSecondaryText : root.panelSecondaryText)
                                                        font.pixelSize: 10
                                                        font.bold: true
                                                    }
                                                }
                                            }
                                            Label {
                                                text: mixCard.modelData.subtitle
                                                color: mixCardHover.hovered && mixCard.isEligible ? root.surfaceSecondaryText : root.panelSecondaryText
                                                font.pixelSize: 12
                                                wrapMode: Text.WordWrap
                                                maximumLineCount: 2
                                                elide: Text.ElideRight
                                                Layout.fillWidth: true
                                            }
                                            Label {
                                                objectName: mixCard.isEligible ? ("homeMixReason_" + mixCard.modelData.id) : ("homeMixLocked_" + mixCard.modelData.id)
                                                text: mixCard.isEligible ? mixCard.modelData.reason : mixCard.modelData.unlockHint
                                                color: mixCardHover.hovered && mixCard.isEligible ? root.surfaceSecondaryText : root.panelSecondaryText
                                                font.pixelSize: 11
                                                wrapMode: Text.WordWrap
                                                maximumLineCount: 2
                                                elide: Text.ElideRight
                                                Layout.fillWidth: true
                                            }
                                        }
                                    }
                                    Rectangle {
                                        visible: mixCard.isActiveMix && backend.activeMixAdaptation !== ""
                                        objectName: "homeMixAdaptation_" + mixCard.modelData.id
                                        Layout.fillWidth: true
                                        radius: 6
                                        color: Qt.alpha(root.appAccent, 0.14)
                                        border.width: 1
                                        border.color: Qt.alpha(root.appAccent, 0.35)
                                        implicitHeight: adaptLabel.implicitHeight + 8
                                        Label {
                                            id: adaptLabel
                                            anchors.fill: parent
                                            anchors.margins: 4
                                            leftPadding: 4
                                            rightPadding: 4
                                            text: backend.activeMixAdaptation
                                            color: root.appForeground
                                            font.pixelSize: 11
                                            wrapMode: Text.WordWrap
                                        }
                                    }
                                    RowLayout {
                                        visible: mixCard.isEligible
                                        Layout.fillWidth: true
                                        spacing: 8
                                        Label {
                                            text: qsTr("%1 tracks").arg(mixCard.modelData.trackCount || 0)
                                            color: mixCardHover.hovered ? root.surfaceSecondaryText : root.panelSecondaryText
                                            font.pixelSize: 11
                                            Layout.fillWidth: true
                                        }
                                        SleekButton {
                                            objectName: "homeMixPreview_" + mixCard.modelData.id
                                            text: qsTr("Preview")
                                            variant: "subtle"
                                            focusPolicy: Qt.TabFocus
                                            activeFocusOnTab: true
                                            accentColor: root.appAccent
                                            accentForeground: root.appAccentForeground
                                            foregroundColor: root.appForeground
                                            mutedColor: root.mutedColor
                                            reducedMotion: root.reducedMotion
                                            onClicked: root.openMixPreview(mixCard.modelData.id)
                                        }
                                        SleekButton {
                                            objectName: "homeMixPlay_" + mixCard.modelData.id
                                            text: qsTr("Play")
                                            iconName: "play"
                                            variant: "primary"
                                            focusPolicy: Qt.TabFocus
                                            activeFocusOnTab: true
                                            accentColor: root.appAccent
                                            accentForeground: root.appAccentForeground
                                            foregroundColor: root.appForeground
                                            mutedColor: root.mutedColor
                                            reducedMotion: root.reducedMotion
                                            onClicked: backend.playMix(mixCard.modelData.id)
                                        }
                                    }
                                }
                            }
                        }
                    }
                    ColumnLayout {
                        id: milestonePanel
                        objectName: modelData.id === "milestones" ? "homeMilestones" : ""
                        visible: modelData.id === "milestones" && root.showSnapshot
                        Layout.fillWidth: true
                        readonly property var stats: backend.homeRecommendations.milestones || ({ starts: 0, milliseconds: 0 })
                        function target(value, levels) {
                            for (let i = 0; i < levels.length; ++i)
                                if (value < levels[i]) return levels[i]
                            return levels[levels.length - 1]
                        }
                        Label {
                            text: qsTr("Private, retained local history. Plays are starts, not completed listens; time is measured since tracking began. Removing tracks can reduce totals.")
                            color: root.secondaryText
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                        Label {
                            id: startsLabel
                            objectName: modelData.id === "milestones" ? "homeMilestoneStarts" : ""
                            text: parent.stats.starts >= 1000
                                  ? qsTr("Play starts: %1 — final milestone reached").arg(Number(parent.stats.starts).toLocaleString(Qt.locale(), 'f', 0))
                                  : qsTr("Play starts: %1 / %2").arg(Number(parent.stats.starts).toLocaleString(Qt.locale(), 'f', 0)).arg(parent.target(parent.stats.starts, [1, 10, 50, 100, 500, 1000]).toLocaleString(Qt.locale(), 'f', 0))
                            color: root.appForeground
                            Layout.fillWidth: true
                        }
                        ProgressBar { objectName: modelData.id === "milestones" ? "homeMilestoneStartsProgress" : ""; Layout.fillWidth: true; Accessible.name: startsLabel.text; from: 0; to: milestonePanel.target(milestonePanel.stats.starts, [1, 10, 50, 100, 500, 1000]); value: Math.min(to, milestonePanel.stats.starts) }
                        Label {
                            id: timeLabel
                            objectName: modelData.id === "milestones" ? "homeMilestoneTime" : ""
                            text: parent.stats.milliseconds >= 360000000
                                  ? qsTr("Measured minutes: %1 — final milestone reached").arg(Math.floor(parent.stats.milliseconds / 60000).toLocaleString(Qt.locale(), 'f', 0))
                                  : qsTr("Measured minutes: %1 / %2").arg(Math.floor(parent.stats.milliseconds / 60000).toLocaleString(Qt.locale(), 'f', 0)).arg((parent.target(parent.stats.milliseconds, [60000, 600000, 3600000, 36000000, 360000000]) / 60000).toLocaleString(Qt.locale(), 'f', 0))
                            color: root.appForeground
                            Layout.fillWidth: true
                        }
                        ProgressBar { objectName: modelData.id === "milestones" ? "homeMilestoneTimeProgress" : ""; Layout.fillWidth: true; Accessible.name: timeLabel.text; from: 0; to: milestonePanel.target(milestonePanel.stats.milliseconds, [60000, 600000, 3600000, 36000000, 360000000]) / 60000; value: Math.min(to, milestonePanel.stats.milliseconds / 60000) }
                    }
                    GridLayout {
                        visible: modelData.id !== "continue" && modelData.id !== "mixes" && modelData.id !== "milestones" && modelData.id !== "genres" && root.showSnapshot
                        Layout.fillWidth: true
                        columns: Math.max(1, Math.floor(width / 220))
                        columnSpacing: 10
                        rowSpacing: 10
                        Repeater {
                            model: (shelfId === "genres" || shelfId === "mixes") ? [] : items
                            delegate: Rectangle {
                                id: card
                                required property var modelData
                                readonly property bool albumCard: albumShelf
                                readonly property string reason: root.cardReason(shelfId)
                                function activate() {
                                    if (!root.showSnapshot) return
                                    if (albumCard) root.albumRequested(modelData.title, modelData.artist)
                                    else backend.playTrack(modelData.id)
                                }
                                objectName: albumCard ? "homeAlbumCard" : "homeTrackCard"
                                Layout.fillWidth: true
                                implicitHeight: root.compact ? 68 : 80
                                radius: 8
                                color: cardHover.hovered ? root.surfaceColor : root.panelColor
                                HoverHandler { id: cardHover }
                                Accessible.role: Accessible.Button
                                Accessible.onPressAction: activate()
                                Accessible.name: modelData.title + " — " + modelData.artist + ". " + reason
                                ToolTip {
                                    visible: cardHover.hovered || card.activeFocus
                                    delay: 420
                                    text: card.reason
                                }
                                activeFocusOnTab: true
                                border.width: activeFocus ? 2 : 0
                                border.color: root.appAccent
                                Keys.onReturnPressed: activate()
                                Keys.onSpacePressed: activate()
                                Keys.onShortcutOverride: function(event) {
                                    if (event.key === Qt.Key_Space)
                                        event.accepted = true
                                }
                                TapHandler { onTapped: activate() }
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.margins: 8
                                    spacing: 10
                                    CoverArt { Layout.preferredWidth: root.compact ? 36 : 50; Layout.preferredHeight: Layout.preferredWidth; artworkUrl: modelData.artwork; accentColor: modelData.accent }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 3
                                        Label { text: modelData.title; color: root.appForeground; font.bold: true; font.pixelSize: 12; elide: Text.ElideRight; Layout.fillWidth: true }
                                        Label { text: modelData.artist; color: cardHover.hovered ? root.surfaceSecondaryText : root.panelSecondaryText; font.pixelSize: 12; elide: Text.ElideRight; Layout.fillWidth: true }
                                        Label { objectName: "homeCardReason"; text: card.reason; color: cardHover.hovered ? root.surfaceSecondaryText : root.panelSecondaryText; font.pixelSize: 11; elide: Text.ElideRight; Layout.fillWidth: true }
                                    }
                                }
                            }
                        }
                    }
                    Flow {
                        visible: modelData.id === "genres" && root.showSnapshot
                        Layout.fillWidth: true
                        spacing: 8
                        Repeater {
                            model: shelfId === "genres" ? items : []
                            delegate: Button {
                                required property var modelData
                                objectName: "homeGenreCard"
                                text: modelData.tag
                                Accessible.name: qsTr("Browse genre tag: %1").arg(modelData.tag)
                                onClicked: root.genreRequested(modelData.tag)
                            }
                        }
                    }
                }
            }
            SleekButton {
                objectName: "homeBrowseButton"
                text: qsTr("Browse all songs")
                variant: "subtle"
                focusPolicy: Qt.TabFocus
                activeFocusOnTab: true
                accentColor: root.appAccent
                accentForeground: root.appAccentForeground
                foregroundColor: root.appForeground
                mutedColor: root.mutedColor
                reducedMotion: root.reducedMotion
                onClicked: root.browseRequested()
            }
        }
    }

    Popup {
        id: mixPreviewPopup
        objectName: "homeMixPreviewPopup"
        parent: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        width: Math.min(620, parent ? Math.max(320, parent.width - 48) : 620)
        height: Math.min(560, parent ? Math.max(300, parent.height - 64) : 560)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0
        padding: 20

        background: Rectangle {
            radius: 14
            color: root.panelColor
            border.width: 1
            border.color: Qt.alpha(root.appForeground, 0.14)
        }

        contentItem: ColumnLayout {
            LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
            LayoutMirroring.childrenInherit: true
            spacing: 14
            RowLayout {
                Layout.fillWidth: true
                spacing: 14
                PlaylistCollage {
                    Layout.preferredWidth: 64
                    Layout.preferredHeight: 64
                    covers: root.previewMix ? (root.previewMix.coverUrls || []) : []
                    appAccent: root.previewMix && root.previewMix.accent ? root.previewMix.accent : root.appAccent
                    cornerRadius: 8
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Label {
                        objectName: "homeMixPreviewTitle"
                        text: root.previewMix ? root.previewMix.title : ""
                        color: root.appForeground
                        font.pixelSize: 18
                        font.bold: true
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    Label {
                        text: root.previewMix ? root.previewMix.subtitle : ""
                        color: root.panelSecondaryText
                        font.pixelSize: 12
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    Label {
                        text: root.previewMix ? qsTr("%1 tracks").arg(root.previewMix.trackCount || 0) : ""
                        color: root.panelSecondaryText
                        font.pixelSize: 11
                    }
                }
                SleekButton {
                    objectName: "homeMixPreviewClose"
                    text: qsTr("Close")
                    variant: "ghost"
                    focusPolicy: Qt.TabFocus
                    activeFocusOnTab: true
                    accentColor: root.appAccent
                    accentForeground: root.appAccentForeground
                    foregroundColor: root.appForeground
                    mutedColor: root.mutedColor
                    reducedMotion: root.reducedMotion
                    onClicked: mixPreviewPopup.close()
                }
            }
            Rectangle {
                Layout.fillWidth: true
                radius: 8
                color: root.surfaceColor
                implicitHeight: reasonCol.implicitHeight + 16
                ColumnLayout {
                    id: reasonCol
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 4
                    Label {
                        objectName: "homeMixPreviewReason"
                        text: root.previewMix ? (root.previewMix.eligible ? root.previewMix.reason : root.previewMix.unlockHint) : ""
                        color: root.surfaceSecondaryText
                        font.pixelSize: 12
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    Label {
                        visible: root.previewMix !== null && backend.activeMixId === root.previewMix.id && backend.activeMixAdaptation !== ""
                        text: backend.activeMixAdaptation
                        color: root.appForeground
                        font.pixelSize: 12
                        font.bold: true
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                SleekButton {
                    objectName: "homeMixPreviewPlay"
                    text: qsTr("Play mix")
                    iconName: "play"
                    variant: "primary"
                    enabled: root.previewMix !== null && Boolean(root.previewMix.eligible)
                    focusPolicy: Qt.TabFocus
                    activeFocusOnTab: true
                    accentColor: root.appAccent
                    accentForeground: root.appAccentForeground
                    foregroundColor: root.appForeground
                    mutedColor: root.mutedColor
                    reducedMotion: root.reducedMotion
                    onClicked: {
                        backend.playMix(root.previewMixId)
                        mixPreviewPopup.close()
                    }
                }
                SleekButton {
                    objectName: "homeMixPreviewRefresh"
                    text: qsTr("Refresh mix")
                    variant: "subtle"
                    focusPolicy: Qt.TabFocus
                    activeFocusOnTab: true
                    accentColor: root.appAccent
                    accentForeground: root.appAccentForeground
                    foregroundColor: root.appForeground
                    mutedColor: root.mutedColor
                    reducedMotion: root.reducedMotion
                    onClicked: backend.refreshMix(root.previewMixId)
                }
                SleekButton {
                    objectName: "homeMixPreviewSave"
                    text: qsTr("Save as playlist")
                    variant: "subtle"
                    enabled: root.previewMix !== null && Boolean(root.previewMix.eligible)
                    focusPolicy: Qt.TabFocus
                    activeFocusOnTab: true
                    accentColor: root.appAccent
                    accentForeground: root.appAccentForeground
                    foregroundColor: root.appForeground
                    mutedColor: root.mutedColor
                    reducedMotion: root.reducedMotion
                    onClicked: backend.saveMixAsPlaylist(root.previewMixId)
                }
                Item { Layout.fillWidth: true }
            }
            ListView {
                id: mixTrackList
                objectName: "homeMixPreviewTracks"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 4
                model: root.previewMix ? (root.previewMix.tracks || []) : []
                ScrollBar.vertical: ScrollBar { }
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    width: mixTrackList.width - 8
                    height: 48
                    radius: 8
                    color: rowHover.hovered ? root.surfaceColor : "transparent"
                    HoverHandler { id: rowHover }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        spacing: 10
                        Label {
                            text: String(index + 1)
                            color: root.panelSecondaryText
                            font.pixelSize: 11
                            Layout.preferredWidth: 22
                            horizontalAlignment: Text.AlignRight
                        }
                        CoverArt {
                            Layout.preferredWidth: 34
                            Layout.preferredHeight: 34
                            artworkUrl: modelData.artwork || ""
                            accentColor: modelData.accent || root.appAccent
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Label {
                                text: modelData.title || ""
                                color: root.appForeground
                                font.pixelSize: 12
                                font.bold: true
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Label {
                                text: modelData.genre ? (modelData.artist + " · " + modelData.genre) : (modelData.artist || "")
                                color: rowHover.hovered ? root.surfaceSecondaryText : root.panelSecondaryText
                                font.pixelSize: 11
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }
                        Label {
                            text: root.formatTrackDuration(modelData.duration)
                            color: rowHover.hovered ? root.surfaceSecondaryText : root.panelSecondaryText
                            font.pixelSize: 11
                        }
                    }
                }
            }
        }
    }
}
