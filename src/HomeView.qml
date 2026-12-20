import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Omelody 1.0

Item {
    id: root
    objectName: "homeView"
    property color appForeground
    property color appBackground
    property color mutedColor
    property color panelColor
    property color surfaceColor
    property color borderColor: Qt.alpha(appForeground, 0.14)
    property color selectionColor: Qt.alpha(appForeground, 0.12)
    property color appAccent
    property color appAccentForeground
    property bool appLight: false
    property bool compactLayout: false
    property bool reducedMotion: false
    property bool windowActive: true
    property bool playerDocked: true
    property string playerVisualMode: "artwork"
    property bool queueOpen: false
    property bool nowPlayingOpen: false
    property bool lyricsOpen: false
    property bool visualizerOpen: false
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
    function formatPlayerTime(seconds) {
        if (seconds === undefined || seconds === null || seconds < 0 || isNaN(seconds))
            return "—:—"
        const total = Math.floor(seconds)
        const mins = Math.floor(total / 60)
        const secs = total % 60
        return mins + ":" + (secs < 10 ? "0" + secs : "" + secs)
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
    signal visualizerRequested()
    signal eqRequested()
    signal miniPlayerRequested()
    signal queueRequested()
    signal currentTrackMenuRequested()
    signal playerVisualModeSelected(string mode)
    property bool customizing: false
    readonly property var preferences: backend.homePreferences
    readonly property bool compact: preferences.density === "compact"
    readonly property bool allSectionsHidden: !preferences.sections.some(s => s.visible)
    readonly property bool continueSectionVisible: {
        const sections = preferences && preferences.sections ? preferences.sections : []
        for (let i = 0; i < sections.length; ++i)
            if (sections[i].id === "continue")
                return Boolean(sections[i].visible)
        return true
    }
    property bool heroScrolledOut: false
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
        if (sections[index].id === "continue" && field === "pinned") return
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
                || target < 0 || target >= sections.length
                || sections[index].id === "continue" || sections[target].id === "continue"
                || sections[index].pinned !== sections[target].pinned)
            return
        const item = sections.splice(index, 1)[0]
        sections.splice(target, 0, item)
        backend.setHomePreferences({ version: 3, density: preferences.density, sections: sections })
    }
    function displayedSections() {
        const sections = preferences.sections.slice()
        const cont = sections.filter(s => s.id === "continue").map(s => ({ id: s.id, visible: s.visible, pinned: true }))
        const others = sections.filter(s => s.id !== "continue")
        return cont.concat(others.filter(s => s.pinned)).concat(others.filter(s => !s.pinned))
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

        onHeightChanged: {
            if (root.customizing && focusScrollTimer.target && focusScrollTimer.target.activeFocus)
                focusScrollTimer.restart()
        }
        onContentYChanged: {
            if (!root.continueSectionVisible) {
                root.heroScrolledOut = false
                return
            }
            const showThreshold = Math.max(96, heroCard.height * 0.65)
            const hideThreshold = Math.max(52, heroCard.height * 0.42)
            if (!root.heroScrolledOut && contentY > showThreshold)
                root.heroScrolledOut = true
            else if (root.heroScrolledOut && contentY < hideThreshold)
                root.heroScrolledOut = false
        }

        ColumnLayout {
            id: content
            x: 28
            y: 22
            width: Math.max(0, scroller.width - 56)
            spacing: 22

            // Central Home Player Hero: lives at the top of Home and scrolls naturally away,
            // handing off smoothly to the regular bottom player bar once scrolled out of view.
            Rectangle {
                id: heroCard
                objectName: "homePlayerPane"
                visible: root.continueSectionVisible
                Layout.fillWidth: true
                readonly property color heroAccent: backend.currentArtworkAccent !== "" ? backend.currentArtworkAccent : root.appAccent
                readonly property bool visualIsVisualizer: root.playerVisualMode === "visualizer"
                readonly property bool narrowCard: width < 660
                readonly property bool compactTools: width < 680
                readonly property bool ribbonAvailable: visible && !visualIsVisualizer && root.playerDocked && root.windowActive && !root.visualizerOpen
                readonly property bool ribbonLive: ribbonAvailable && backend.playing
                readonly property bool stageVizLive: visible && visualIsVisualizer && root.playerDocked && root.windowActive && !root.visualizerOpen && backend.playing
                property bool ribbonSettling: false
                onRibbonLiveChanged: {
                    if (!ribbonLive && ribbonAvailable && backend.playbackStatus === "paused" && !root.reducedMotion) {
                        ribbonSettling = true
                        homeRibbonSettleTimer.restart()
                    } else {
                        homeRibbonSettleTimer.stop()
                        ribbonSettling = false
                    }
                }
                implicitHeight: heroOuterCol.implicitHeight + (heroCard.narrowCard ? 24 : (root.compact ? 26 : 36))
                radius: heroCard.narrowCard ? 14 : 18
                color: root.panelColor
                border.width: 1
                border.color: Qt.alpha(heroAccent, 0.34)
                clip: true

                Timer {
                    id: homeRibbonSettleTimer
                    interval: 360
                    onTriggered: heroCard.ribbonSettling = false
                }

                // Subtle ambient artwork-tinted wash
                Rectangle {
                    anchors.fill: parent
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.0; color: Qt.alpha(heroCard.heroAccent, 0.20) }
                        GradientStop { position: 0.55; color: Qt.alpha(heroCard.heroAccent, 0.05) }
                        GradientStop { position: 1.0; color: "transparent" }
                    }
                }

                // Paused subtle baseline ribbon (Artwork mode, mirrors bottom playerBar)
                Row {
                    id: homePausedRibbon
                    objectName: "homePausedPlayerRibbon"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 2
                    opacity: heroCard.ribbonAvailable && backend.playbackStatus === "paused"
                             && backend.hasCurrentTrack ? (root.appLight ? 0.24 : 0.36) : 0
                    visible: opacity > 0.001
                    Behavior on opacity {
                        NumberAnimation { duration: root.reducedMotion ? 0 : 360; easing.type: Easing.OutCubic }
                    }
                    Repeater {
                        model: 48
                        delegate: Item {
                            required property int index
                            width: homePausedRibbon.width / 48
                            height: homePausedRibbon.height
                            Rectangle {
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: Math.max(2, parent.width * 0.52)
                                height: parent.height
                                radius: 1
                                color: homeMiniRibbon.primaryColor
                                opacity: 0.28 * (0.25 + 0.75 * Math.cos(Math.abs(index - 23.5) / 23.5 * 1.38))
                            }
                        }
                    }
                }

                // Live subtle spectrum ribbon along bottom edge in Artwork mode
                VisualizerView {
                    id: homeMiniRibbon
                    objectName: "homeMiniBarVisualizer"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 42
                    miniMode: true
                    engine: backend.audioEngine
                    accent: backend.visualizerPalette === "theme"
                            ? root.appAccent
                            : heroCard.heroAccent
                    background: "transparent"
                    colorPalette: backend.visualizerPalette
                    customColor: backend.visualizerCustomColor
                    sensitivity: backend.visualizerSensitivity
                    reducedMotion: root.reducedMotion
                    active: heroCard.ribbonLive || heroCard.ribbonSettling
                    opacity: heroCard.ribbonLive ? (root.appLight ? 0.24 : 0.36) : 0.0
                    visible: opacity > 0.01

                    Behavior on opacity {
                        NumberAnimation {
                            duration: root.reducedMotion ? 0 : 360
                            easing.type: Easing.OutCubic
                        }
                    }
                }

                ColumnLayout {
                    id: heroOuterCol
                    anchors.fill: parent
                    anchors.margins: heroCard.narrowCard ? 12 : (root.compact ? 14 : 18)
                    spacing: heroCard.narrowCard ? 10 : 14

                    // Top tier: Visual Stage (Artwork / Visualizer) + Metadata & Seek Bar
                    RowLayout {
                        id: heroOuterRow
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: heroCard.narrowCard ? 12 : (root.compact ? 16 : 22)

                        // Left visual stage: scales gracefully across wide, medium, and narrow widths
                        Item {
                            id: heroVisualStage
                            objectName: "homePlayerVisualStage"
                            readonly property int stageH: heroCard.narrowCard
                                                          ? 92
                                                          : Math.min(root.compact ? 132 : 164, Math.max(104, Math.round(root.height * 0.27)))
                            Layout.preferredWidth: heroCard.visualIsVisualizer
                                                   ? (heroCard.narrowCard
                                                      ? 144
                                                      : Math.min(root.compact ? 250 : 320, Math.max(180, Math.round(heroCard.width * 0.34))))
                                                   : stageH
                            Layout.preferredHeight: stageH
                            Layout.alignment: Qt.AlignVCenter

                            Behavior on Layout.preferredWidth {
                                NumberAnimation {
                                    duration: root.reducedMotion ? 0 : 180
                                    easing.type: Easing.OutCubic
                                }
                            }

                            CoverArt {
                                objectName: "homePlayerCoverArt"
                                anchors.fill: parent
                                visible: !heroCard.visualIsVisualizer
                                artworkUrl: backend.currentArtworkUrl
                                accentColor: backend.currentArtworkAccent
                                fallbackAccent: root.appAccent
                                cornerRadius: heroCard.narrowCard ? 10 : 13
                                glyphSize: heroCard.narrowCard ? 30 : 44
                                decodeSize: 360

                                MouseArea {
                                    anchors.fill: parent
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: function(mouse) {
                                        if (mouse.button === Qt.RightButton && backend.hasCurrentTrack)
                                            root.currentTrackMenuRequested()
                                        else
                                            root.nowPlayingRequested()
                                    }
                                }
                            }

                            Rectangle {
                                id: heroVizFrame
                                objectName: "homePlayerVisualizerFrame"
                                anchors.fill: parent
                                visible: heroCard.visualIsVisualizer
                                radius: heroCard.narrowCard ? 10 : 13
                                clip: true
                                color: root.appBackground
                                border.width: 1
                                border.color: Qt.alpha(homeStageViz.primaryColor, 0.42)

                                VisualizerView {
                                    id: homeStageViz
                                    objectName: "homeStageVisualizer"
                                    anchors.fill: parent
                                    engine: backend.audioEngine
                                    accent: backend.visualizerPalette === "theme"
                                            ? root.appAccent
                                            : heroCard.heroAccent
                                    background: root.appBackground
                                    mode: backend.visualizerMode
                                    reducedMotion: root.reducedMotion
                                    colorPalette: backend.visualizerPalette
                                    customColor: backend.visualizerCustomColor
                                    sensitivity: backend.visualizerSensitivity
                                    barStyle: backend.visualizerBarStyle
                                    peakCaps: backend.visualizerPeakCaps
                                    showGrid: backend.visualizerShowGrid
                                    bloomSpin: backend.visualizerBloomSpin
                                    trackTitle: backend.hasCurrentTrack ? backend.currentTitle : ""
                                    trackArtist: backend.hasCurrentTrack ? backend.currentArtist : ""
                                    hideCenterBanner: true
                                    active: heroCard.stageVizLive
                                    visible: backend.visualizerMode !== 4 && backend.visualizerMode !== 5
                                }

                                Loader {
                                    anchors.fill: parent
                                    active: heroCard.visualIsVisualizer
                                            && (backend.visualizerMode === 4 || backend.visualizerMode === 5)
                                            && root.playerDocked && root.windowActive && !root.visualizerOpen
                                    sourceComponent: ShaderEffect {
                                        property real uTime: homeStageViz.shaderTime
                                        property real uBass: homeStageViz.bassLevel
                                        property real uMid: homeStageViz.midLevel
                                        property real uTreble: homeStageViz.trebleLevel
                                        property real uRms: homeStageViz.rmsLevel
                                        property real uAspect: height > 0 ? width / height : 1.0
                                        property color uAccent: homeStageViz.primaryColor
                                        property color uBg: root.appBackground
                                        fragmentShader: backend.visualizerMode === 4
                                                        ? "qrc:/shaders/nebula.frag.qsb"
                                                        : "qrc:/shaders/tunnel.frag.qsb"
                                    }
                                }

                                Rectangle {
                                    anchors.fill: parent
                                    visible: !backend.playing
                                    color: Qt.alpha(root.appBackground, 0.48)
                                    Row {
                                        anchors.centerIn: parent
                                        spacing: 6
                                        Icon {
                                            anchors.verticalCenter: parent.verticalCenter
                                            name: "waveform"
                                            size: 16
                                            color: root.appAccent
                                        }
                                        Label {
                                            visible: !heroCard.narrowCard
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: backend.hasCurrentTrack ? qsTr("Paused") : qsTr("Visualizer")
                                            font.pixelSize: 11
                                            font.bold: true
                                            color: root.appForeground
                                        }
                                    }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.visualizerRequested()
                                }
                            }
                        }

                        // Right metadata + seek column
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.alignment: Qt.AlignVCenter
                            spacing: heroCard.narrowCard ? 5 : (root.compact ? 7 : 9)

                            // Status badge + Artwork/Visualizer selector
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 8

                                Label {
                                    text: backend.playing
                                          ? qsTr("NOW PLAYING")
                                          : (backend.hasCurrentTrack ? qsTr("CONTINUE LISTENING") : qsTr("READY TO PLAY"))
                                    color: root.appAccent
                                    font.pixelSize: 10
                                    font.bold: true
                                    font.letterSpacing: 1
                                    elide: Text.ElideRight
                                    Layout.minimumWidth: 0
                                }

                                Rectangle {
                                    visible: !heroCard.narrowCard && backend.hasCurrentTrack && backend.currentAudioBadge !== ""
                                    radius: 8
                                    color: backend.currentIsLossless
                                           ? Qt.alpha(root.appAccent, 0.16)
                                           : Qt.alpha(root.appForeground, 0.08)
                                    border.color: backend.currentIsLossless
                                                  ? Qt.alpha(root.appAccent, 0.36)
                                                  : Qt.alpha(root.appForeground, 0.12)
                                    implicitWidth: heroCodecLbl.implicitWidth + 12
                                    implicitHeight: 18
                                    Label {
                                        id: heroCodecLbl
                                        anchors.centerIn: parent
                                        text: backend.currentCodec !== "" ? backend.currentCodec.toUpperCase() : backend.currentAudioBadge
                                        font.pixelSize: 9
                                        font.bold: true
                                        color: backend.currentIsLossless ? root.appAccent : root.panelSecondaryText
                                    }
                                }

                                Item { Layout.fillWidth: true }

                                // Segmented visual selector: full labels on wide/medium, compact icons on narrow
                                Rectangle {
                                    radius: 14
                                    color: Qt.alpha(root.appForeground, 0.06)
                                    border.width: 1
                                    border.color: root.borderColor
                                    implicitWidth: modeSegRow.implicitWidth + 4
                                    implicitHeight: 28

                                    RowLayout {
                                        id: modeSegRow
                                        anchors.centerIn: parent
                                        spacing: 2

                                        SleekButton {
                                            objectName: "homePlayerArtBtn"
                                            variant: "pill"
                                            iconName: "disc"
                                            iconSize: 12
                                            text: heroCard.narrowCard ? "" : qsTr("Artwork")
                                            tooltipText: qsTr("Artwork")
                                            active: !heroCard.visualIsVisualizer
                                            implicitHeight: 24
                                            fontSize: 11
                                            horizontalPadding: heroCard.narrowCard ? 8 : 9
                                            focusPolicy: Qt.TabFocus
                                            activeFocusOnTab: true
                                            accentColor: root.appAccent
                                            accentForeground: root.appAccentForeground
                                            foregroundColor: root.appForeground
                                            mutedColor: root.mutedColor
                                            reducedMotion: root.reducedMotion
                                            onClicked: root.playerVisualModeSelected("artwork")
                                        }

                                        SleekButton {
                                            objectName: "homePlayerVizBtn"
                                            variant: "pill"
                                            iconName: "waveform"
                                            iconSize: 12
                                            text: heroCard.narrowCard ? "" : qsTr("Visualizer")
                                            tooltipText: qsTr("Visualizer")
                                            active: heroCard.visualIsVisualizer
                                            implicitHeight: 24
                                            fontSize: 11
                                            horizontalPadding: heroCard.narrowCard ? 8 : 9
                                            focusPolicy: Qt.TabFocus
                                            activeFocusOnTab: true
                                            accentColor: root.appAccent
                                            accentForeground: root.appAccentForeground
                                            foregroundColor: root.appForeground
                                            mutedColor: root.mutedColor
                                            reducedMotion: root.reducedMotion
                                            onClicked: root.playerVisualModeSelected("visualizer")
                                        }
                                    }
                                }
                            }

                            // Track identity + Favorite button
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 10

                                CoverArt {
                                    visible: heroCard.visualIsVisualizer && !heroCard.narrowCard
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    artworkUrl: backend.currentArtworkUrl
                                    accentColor: backend.currentArtworkAccent
                                    fallbackAccent: root.appAccent
                                    cornerRadius: 6
                                    glyphSize: 14
                                    decodeSize: 80
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: root.nowPlayingRequested()
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 2

                                    Label {
                                        text: backend.hasCurrentTrack ? backend.currentTitle : qsTr("Nothing playing")
                                        color: root.appForeground
                                        font.pixelSize: heroCard.narrowCard ? 16 : (root.compact ? 19 : 22)
                                        font.bold: true
                                        elide: Text.ElideRight
                                        horizontalAlignment: Text.AlignLeft
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0

                                        MouseArea {
                                            anchors.fill: parent
                                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                                            cursorShape: backend.hasCurrentTrack ? Qt.PointingHandCursor : Qt.ArrowCursor
                                            onClicked: function(mouse) {
                                                if (!backend.hasCurrentTrack)
                                                    return
                                                if (mouse.button === Qt.RightButton)
                                                    root.currentTrackMenuRequested()
                                                else
                                                    root.nowPlayingRequested()
                                            }
                                        }
                                    }

                                    Label {
                                        text: backend.hasCurrentTrack
                                              ? (backend.currentAlbum !== ""
                                                 ? ((backend.currentArtist !== "" ? backend.currentArtist : qsTr("Unknown artist")) + " · " + backend.currentAlbum)
                                                 : (backend.currentArtist !== "" ? backend.currentArtist : qsTr("Unknown artist")))
                                              : qsTr("Choose a track from your library")
                                        color: root.panelSecondaryText
                                        font.pixelSize: heroCard.narrowCard ? 12 : 14
                                        elide: Text.ElideRight
                                        horizontalAlignment: Text.AlignLeft
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0

                                        MouseArea {
                                            anchors.fill: parent
                                            enabled: backend.hasCurrentTrack && backend.currentAlbum !== ""
                                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                            onClicked: root.albumRequested(backend.currentAlbum, backend.currentArtist)
                                        }
                                    }
                                }

                                SleekIconButton {
                                    objectName: "homePlayerFavoriteBtn"
                                    Layout.preferredWidth: 34
                                    Layout.preferredHeight: 34
                                    enabled: backend.currentTrackInLibrary
                                    focusPolicy: Qt.TabFocus
                                    iconName: backend.currentTrackFavorite ? "heart-filled" : "heart"
                                    iconSize: 16
                                    active: backend.currentTrackFavorite
                                    tooltipText: active ? qsTr("Remove from favorites") : qsTr("Add to favorites")
                                    Accessible.name: tooltipText
                                    accentColor: root.appAccent
                                    foregroundColor: root.appForeground
                                    mutedColor: root.mutedColor
                                    reducedMotion: root.reducedMotion
                                    onClicked: backend.toggleFavorite(backend.currentTrackId)
                                }
                            }

                            // Seek bar
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 8

                                Label {
                                    Layout.preferredWidth: 36
                                    horizontalAlignment: Text.AlignRight
                                    verticalAlignment: Text.AlignVCenter
                                    text: root.formatPlayerTime(homeSeekSlider.pressed ? homeSeekSlider.value : backend.positionSeconds)
                                    font.pixelSize: 11
                                    color: root.panelSecondaryText
                                }

                                SleekSlider {
                                    id: homeSeekSlider
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 60
                                    Layout.preferredHeight: 20
                                    accentColor: root.appAccent
                                    trackColor: Qt.alpha(root.appForeground, 0.16)
                                    from: 0
                                    to: Math.max(1, backend.durationSeconds)
                                    enabled: backend.hasCurrentTrack && backend.durationSeconds > 0
                                    focusPolicy: Qt.NoFocus
                                    value: pressed ? value : backend.positionSeconds
                                    onPressedChanged: {
                                        if (!pressed && enabled)
                                            backend.seekPlayback(value)
                                    }
                                }

                                Label {
                                    Layout.preferredWidth: 36
                                    verticalAlignment: Text.AlignVCenter
                                    text: root.formatPlayerTime(backend.durationSeconds > 0 ? backend.durationSeconds : -1)
                                    font.pixelSize: 11
                                    color: root.panelSecondaryText
                                }
                            }
                        }
                    }

                    // Bottom tier: Full-width transport + stage/output controls (never overflows at narrow widths)
                    RowLayout {
                        id: heroControlsRow
                        objectName: "homePlayerControlsRow"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: heroCard.compactTools ? 4 : 8

                        SleekIconButton {
                            Layout.preferredWidth: heroCard.compactTools ? 30 : 32
                            Layout.preferredHeight: Layout.preferredWidth
                            iconName: "shuffle"
                            iconSize: 15
                            active: backend.shuffle
                            tooltipText: qsTr("Shuffle")
                            accentColor: root.appAccent
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: root.reducedMotion
                            onClicked: backend.toggleShuffle()
                        }

                        SleekIconButton {
                            Layout.preferredWidth: heroCard.compactTools ? 30 : 32
                            Layout.preferredHeight: Layout.preferredWidth
                            enabled: backend.hasCurrentTrack
                            iconName: "prev"
                            iconSize: 15
                            tooltipText: qsTr("Previous")
                            accentColor: root.appAccent
                            foregroundColor: root.appForeground
                            mutedColor: root.appForeground
                            reducedMotion: root.reducedMotion
                            onClicked: backend.previousTrack()
                        }

                        AbstractButton {
                            id: homePlayPauseBtn
                            objectName: "homeResumeButton"
                            implicitWidth: heroCard.compactTools ? 36 : 40
                            implicitHeight: implicitWidth
                            Layout.minimumWidth: implicitWidth
                            Layout.preferredWidth: implicitWidth
                            Layout.maximumWidth: implicitWidth
                            Layout.preferredHeight: implicitWidth
                            enabled: backend.hasCurrentTrack || backend.totalTrackCount > 0
                            focusPolicy: Qt.TabFocus
                            hoverEnabled: true
                            Accessible.name: backend.playing ? qsTr("Pause") : qsTr("Resume")
                            scale: down && enabled ? 0.92 : (hovered && enabled ? 1.06 : 1.0)
                            Behavior on scale {
                                NumberAnimation {
                                    duration: root.reducedMotion ? 0 : 120
                                    easing.type: Easing.OutCubic
                                }
                            }
                            HoverHandler { cursorShape: homePlayPauseBtn.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
                            background: Rectangle {
                                radius: Math.round(width / 2)
                                border.width: homePlayPauseBtn.activeFocus ? 2 : 0
                                border.color: root.appForeground
                                color: homePlayPauseBtn.enabled
                                       ? (homePlayPauseBtn.hovered ? Qt.lighter(root.appAccent, 1.08) : root.appAccent)
                                       : root.selectionColor
                                Behavior on color { ColorAnimation { duration: root.reducedMotion ? 0 : 130 } }
                            }
                            contentItem: Item {
                                Icon {
                                    anchors.centerIn: parent
                                    anchors.horizontalCenterOffset: backend.playing ? 0 : 1
                                    name: backend.playing ? "pause" : "play"
                                    size: heroCard.compactTools ? 15 : 17
                                    color: homePlayPauseBtn.enabled ? root.appAccentForeground : root.mutedColor
                                }
                            }
                            onClicked: {
                                if (backend.hasCurrentTrack)
                                    backend.playing ? backend.pausePlayback() : backend.resumePlayback()
                                else
                                    backend.togglePlayback()
                            }
                        }

                        SleekIconButton {
                            Layout.preferredWidth: heroCard.compactTools ? 30 : 32
                            Layout.preferredHeight: Layout.preferredWidth
                            enabled: backend.hasCurrentTrack
                            iconName: "next"
                            iconSize: 15
                            tooltipText: qsTr("Next")
                            accentColor: root.appAccent
                            foregroundColor: root.appForeground
                            mutedColor: root.appForeground
                            reducedMotion: root.reducedMotion
                            onClicked: backend.nextTrack()
                        }

                        SleekIconButton {
                            Layout.preferredWidth: heroCard.compactTools ? 30 : 32
                            Layout.preferredHeight: Layout.preferredWidth
                            iconName: backend.repeatMode === "one" ? "repeat-one" : "repeat"
                            iconSize: 15
                            active: backend.repeatMode !== "off"
                            tooltipText: qsTr("Repeat")
                            accentColor: root.appAccent
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: root.reducedMotion
                            onClicked: backend.cycleRepeat()
                        }

                        Item { Layout.fillWidth: true }

                        SleekIconButton {
                            Layout.preferredWidth: heroCard.compactTools ? 30 : 32
                            Layout.preferredHeight: Layout.preferredWidth
                            iconName: "lyrics"
                            iconSize: 15
                            active: root.lyricsOpen
                            tooltipText: qsTr("Lyrics") + " (L)"
                            accentColor: root.appAccent
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: root.reducedMotion
                            onClicked: root.lyricsRequested()
                        }

                        SleekIconButton {
                            Layout.preferredWidth: heroCard.compactTools ? 30 : 32
                            Layout.preferredHeight: Layout.preferredWidth
                            iconName: "waveform"
                            iconSize: 15
                            active: root.visualizerOpen
                            tooltipText: qsTr("Visualizer") + " (V)"
                            accentColor: root.appAccent
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: root.reducedMotion
                            onClicked: root.visualizerRequested()
                        }

                        SleekIconButton {
                            Layout.preferredWidth: heroCard.compactTools ? 30 : 32
                            Layout.preferredHeight: Layout.preferredWidth
                            iconName: "eq"
                            iconSize: 15
                            active: backend.eqEnabled
                            tooltipText: qsTr("Equalizer")
                            accentColor: root.appAccent
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: root.reducedMotion
                            onClicked: root.eqRequested()
                        }

                        SleekIconButton {
                            Layout.preferredWidth: heroCard.compactTools ? 30 : 32
                            Layout.preferredHeight: Layout.preferredWidth
                            iconName: "mini"
                            iconSize: 15
                            tooltipText: qsTr("Mini-player")
                            accentColor: root.appAccent
                            foregroundColor: root.appAccent
                            mutedColor: root.mutedColor
                            reducedMotion: root.reducedMotion
                            onClicked: root.miniPlayerRequested()
                        }

                        Rectangle {
                            visible: !heroCard.compactTools
                            Layout.preferredWidth: 1
                            Layout.preferredHeight: 18
                            color: root.borderColor
                        }

                        SleekIconButton {
                            Layout.preferredWidth: heroCard.compactTools ? 30 : 32
                            Layout.preferredHeight: Layout.preferredWidth
                            iconName: backend.muted || backend.volume <= 0.001 ? "volume-muted" : "volume"
                            iconSize: 15
                            tooltipText: backend.muted ? qsTr("Unmute") : qsTr("Mute")
                            accentColor: root.appAccent
                            foregroundColor: root.appForeground
                            mutedColor: backend.muted ? root.mutedColor : root.appForeground
                            reducedMotion: root.reducedMotion
                            onClicked: backend.toggleMute()
                        }

                        SleekSlider {
                            visible: !heroCard.compactTools
                            Layout.preferredWidth: 84
                            Layout.maximumWidth: 96
                            Layout.minimumWidth: 54
                            accentColor: root.appAccent
                            trackColor: Qt.alpha(root.appForeground, 0.16)
                            from: 0
                            to: 1
                            focusPolicy: Qt.NoFocus
                            value: pressed ? value : (backend.muted ? 0 : backend.volume)
                            onMoved: backend.setVolume(value)
                        }

                        SleekButton {
                            objectName: "homeQueueBtn"
                            variant: "pill"
                            active: root.queueOpen || root.nowPlayingOpen
                            iconName: "queue"
                            iconSize: 13
                            text: String(backend.queueModel.count)
                            implicitHeight: 28
                            fontSize: 11
                            horizontalPadding: 10
                            accentColor: root.appAccent
                            accentForeground: root.appAccentForeground
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: root.reducedMotion
                            onClicked: root.queueRequested()
                        }
                    }
                }
            }

            RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    Label {
                        objectName: "homeSelectionNotice"
                        visible: !root.allSectionsHidden && (backend.homeRecommendationsState === "ready" || root.hasSnapshot)
                        text: qsTr("Home shows limited selections; earlier visible sections take priority. Rediscovery and Daily Mix use samples.")
                        color: root.secondaryText
                        font.pixelSize: 12
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    Item {
                        visible: !(!root.allSectionsHidden && (backend.homeRecommendationsState === "ready" || root.hasSnapshot))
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
                            if (!target.enabled)
                                target = visibilityCheck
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
                            text: modelData.id === "continue" ? qsTr("Pinned at top") : qsTr("Pin")
                            Accessible.name: modelData.id === "continue" ? qsTr("Pinned at top") : qsTr("Pin %1").arg(root.sectionTitle(modelData.id))
                            checked: modelData.id === "continue" ? true : modelData.pinned
                            enabled: modelData.id !== "continue"
                            onClicked: { if (activeFocus) root.restoreCustomizationFocus(modelData.id, "pinned"); root.updateSection(index, "pinned", checked) }
                        }
                        SleekButton {
                            id: upButton
                            objectName: "homeSectionUp_" + modelData.id
                            text: qsTr("Up")
                            variant: "subtle"
                            implicitHeight: 30
                            horizontalPadding: 10
                            focusPolicy: Qt.TabFocus
                            activeFocusOnTab: true
                            accentColor: root.appAccent
                            accentForeground: root.appAccentForeground
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: root.reducedMotion
                            enabled: modelData.id !== "continue" && index > 0 && root.displayedSections()[index - 1].id !== "continue" && root.displayedSections()[index - 1].pinned === modelData.pinned
                            Accessible.name: qsTr("Move %1 up").arg(root.sectionTitle(modelData.id))
                            onClicked: { if (activeFocus) root.restoreCustomizationFocus(modelData.id, "up"); root.moveSection(index, -1) }
                        }
                        SleekButton {
                            id: downButton
                            objectName: "homeSectionDown_" + modelData.id
                            text: qsTr("Down")
                            variant: "subtle"
                            implicitHeight: 30
                            horizontalPadding: 10
                            focusPolicy: Qt.TabFocus
                            activeFocusOnTab: true
                            accentColor: root.appAccent
                            accentForeground: root.appAccentForeground
                            foregroundColor: root.appForeground
                            mutedColor: root.mutedColor
                            reducedMotion: root.reducedMotion
                            enabled: modelData.id !== "continue" && index + 1 < root.displayedSections().length && root.displayedSections()[index + 1].pinned === modelData.pinned
                            Accessible.name: qsTr("Move %1 down").arg(root.sectionTitle(modelData.id))
                            onClicked: { if (activeFocus) root.restoreCustomizationFocus(modelData.id, "down"); root.moveSection(index, 1) }
                        }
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
                visible: backend.homeRecommendationsState === "error" || (!root.allSectionsHidden && backend.homeRecommendationsState !== "ready" && !root.hasSnapshot)
                text: backend.homeRecommendationsState === "error" ? qsTr("Home recommendations could not be loaded. Select Retry to try again.") : qsTr("Loading Home recommendations…")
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
                    visible: modelData.visible && modelData.id !== "continue"
                    Layout.fillWidth: true
                    spacing: 10
                    GridLayout {
                        visible: modelData.id !== "continue"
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
                        visible: modelData.id !== "milestones" && modelData.id !== "continue" && root.showSnapshot && items.length === 0
                        text: root.emptyMessage(modelData.id)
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
                                                color: Qt.alpha(root.appForeground, 0.74)
                                                font.pixelSize: 12
                                                wrapMode: Text.WordWrap
                                                maximumLineCount: 2
                                                elide: Text.ElideRight
                                                Layout.fillWidth: true
                                            }
                                            Label {
                                                id: mixReasonLbl
                                                objectName: mixCard.isEligible ? ("homeMixReason_" + mixCard.modelData.id) : ("homeMixLocked_" + mixCard.modelData.id)
                                                text: mixCard.isEligible ? mixCard.modelData.reason : mixCard.modelData.unlockHint
                                                color: mixCard.isEligible
                                                       ? Qt.alpha(root.appAccent, 0.90)
                                                       : root.panelSecondaryText
                                                font.pixelSize: 11
                                                font.weight: mixCard.isEligible ? Font.Medium : Font.Normal
                                                wrapMode: Text.WordWrap
                                                maximumLineCount: 2
                                                elide: Text.ElideRight
                                                Layout.fillWidth: true
                                                Layout.topMargin: 2
                                                ToolTip.visible: mixReasonHover.hovered && truncated
                                                ToolTip.delay: 350
                                                ToolTip.text: text
                                                HoverHandler { id: mixReasonHover }
                                            }
                                        }
                                    }
                                    RowLayout {
                                        visible: mixCard.isEligible
                                        Layout.fillWidth: true
                                        spacing: 8
                                        RowLayout {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            spacing: 6
                                            Rectangle {
                                                visible: mixCard.isActiveMix && backend.activeMixAdaptation !== ""
                                                Layout.preferredWidth: 6
                                                Layout.preferredHeight: 6
                                                radius: 3
                                                color: root.appAccent
                                            }
                                            Label {
                                                id: mixFooterStatus
                                                objectName: "homeMixAdaptation_" + mixCard.modelData.id
                                                readonly property bool hasAdaptation: mixCard.isActiveMix && backend.activeMixAdaptation !== ""
                                                text: hasAdaptation
                                                      ? backend.activeMixAdaptation
                                                      : (mixCard.modelData.id === "supermix"
                                                         ? qsTr("Endless mix")
                                                         : qsTr("%1 tracks").arg(mixCard.modelData.trackCount || 0))
                                                color: hasAdaptation
                                                       ? root.appAccent
                                                       : (mixCardHover.hovered ? root.surfaceSecondaryText : root.panelSecondaryText)
                                                font.pixelSize: 11
                                                elide: Text.ElideRight
                                                Layout.fillWidth: true
                                                Layout.minimumWidth: 0
                                                ToolTip.visible: adaptFooterHover.hovered && hasAdaptation
                                                ToolTip.delay: 350
                                                ToolTip.text: backend.activeMixAdaptation
                                                HoverHandler { id: adaptFooterHover }
                                            }
                                        }
                                        SleekButton {
                                            objectName: "homeMixPreview_" + mixCard.modelData.id
                                            text: qsTr("Preview")
                                            variant: "subtle"
                                            horizontalPadding: root.compact || root.width < 660 ? 9 : 12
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
                                            horizontalPadding: root.compact || root.width < 660 ? 9 : 12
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
        Overlay.modal: Rectangle {
            color: Qt.alpha("#000000", root.appLight ? 0.34 : 0.60)
        }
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
