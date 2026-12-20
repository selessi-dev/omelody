import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Omelody 1.0

ApplicationWindow {
    id: win
    width: 1220
    height: 780
    minimumWidth: 780
    minimumHeight: 560
    visible: true
    title: "Omelody"
    color: win.appBackground

    // Resolved appearance & custom accent layer (defaults cleanly to live Omarchy desktop palette)
    readonly property bool appLight: {
        if (backend.themeMode === "light")
            return true
        if (backend.themeMode === "dark" || backend.themeMode === "amoled")
            return false
        return theme.light
    }
    readonly property color appBackground: {
        if (backend.themeMode === "amoled")
            return "#000000"
        if (backend.themeMode === "dark")
            return "#121212"
        if (backend.themeMode === "light")
            return "#f6f7f9"
        return theme.background
    }
    readonly property color appForeground: {
        if (backend.themeMode === "amoled" || backend.themeMode === "dark")
            return "#f2f3f5"
        if (backend.themeMode === "light")
            return "#14161a"
        return theme.foreground
    }
    function linearChannel(c) {
        return c <= 0.03928 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4)
    }
    function relativeLuminance(col) {
        const c = Qt.color(col)
        return 0.2126 * linearChannel(c.r) + 0.7152 * linearChannel(c.g) + 0.0722 * linearChannel(c.b)
    }
    function contrastRatio(a, b) {
        const la = relativeLuminance(a)
        const lb = relativeLuminance(b)
        return (Math.max(la, lb) + 0.05) / (Math.min(la, lb) + 0.05)
    }
    function ensureAaMuted(baseMuted, fg, bg) {
        const start = Qt.color(baseMuted)
        if (contrastRatio(start, bg) >= 4.5)
            return start
        const target = Qt.color(fg)
        let lo = 0.0
        let hi = 1.0
        for (let i = 0; i < 12; ++i) {
            const mid = (lo + hi) * 0.5
            const cand = Qt.rgba(start.r + (target.r - start.r) * mid,
                                 start.g + (target.g - start.g) * mid,
                                 start.b + (target.b - start.b) * mid, 1.0)
            if (contrastRatio(cand, bg) >= 4.5)
                hi = mid
            else
                lo = mid
        }
        return Qt.rgba(start.r + (target.r - start.r) * hi,
                       start.g + (target.g - start.g) * hi,
                       start.b + (target.b - start.b) * hi, 1.0)
    }

    function ensureAaAccent(baseAccent, bg) {
        const start = Qt.color(baseAccent)
        if (!appLight || contrastRatio(start, bg) >= 4.6)
            return start
        let lo = 0.0
        let hi = 1.0
        for (let i = 0; i < 14; ++i) {
            const mid = (lo + hi) * 0.5
            const scale = 1.0 - mid * 0.72
            const cand = Qt.rgba(start.r * scale, start.g * scale, start.b * scale, 1.0)
            if (contrastRatio(cand, bg) >= 4.6)
                hi = mid
            else
                lo = mid
        }
        const finalScale = 1.0 - hi * 0.72
        return Qt.rgba(start.r * finalScale, start.g * finalScale, start.b * finalScale, 1.0)
    }

    readonly property color rawAccent: backend.customAccent !== "" ? backend.customAccent : theme.accent
    readonly property color appAccent: ensureAaAccent(rawAccent, appBackground)
    readonly property color appAccentForeground: {
        const lum = relativeLuminance(appAccent)
        return (lum + 0.05) / 0.05 >= 1.05 / (lum + 0.05) ? "#111111" : "#ffffff"
    }
    readonly property color panelColor: {
        if (backend.themeMode === "amoled")
            return "#09090b"
        if (backend.themeMode === "dark")
            return "#18181b"
        if (backend.themeMode === "light")
            return "#eceef2"
        return theme.light ? Qt.darker(theme.background, 1.04) : Qt.lighter(theme.background, 1.12)
    }
    readonly property color surfaceColor: {
        if (backend.themeMode === "amoled")
            return "#141418"
        if (backend.themeMode === "dark")
            return "#222227"
        if (backend.themeMode === "light")
            return "#e3e6ec"
        return theme.light ? Qt.darker(theme.background, 1.07) : Qt.lighter(theme.background, 1.22)
    }
    readonly property color cardColor: {
        if (backend.themeMode === "amoled")
            return "#111115"
        if (backend.themeMode === "dark")
            return "#1c1c21"
        if (backend.themeMode === "light")
            return "#ffffff"
        return theme.light ? Qt.lighter(theme.background, 1.03) : Qt.lighter(theme.background, 1.16)
    }
    readonly property color mutedColor: {
        let base = theme.colors.muted
        if (backend.themeMode === "amoled" || backend.themeMode === "dark")
            base = "#9ca3af"
        else if (backend.themeMode === "light")
            base = "#5a6270"
        return ensureAaMuted(base, appForeground, surfaceColor)
    }
    readonly property color selectionColor: {
        if (backend.themeMode === "amoled")
            return "#202028"
        if (backend.themeMode === "dark")
            return "#2a2a32"
        if (backend.themeMode === "light")
            return "#dce1ea"
        return theme.colors.selection
    }
    readonly property color borderColor: Qt.alpha(selectionColor, 0.72)
    readonly property color errorColor: win.appLight ? "#b91c1c" : "#f87171"
    readonly property color ambientTint: backend.currentArtworkAccent !== "" ? backend.currentArtworkAccent : win.appAccent

    Material.theme: win.appLight ? Material.Light : Material.Dark
    Material.accent: win.appAccent
    Material.background: win.appBackground
    Material.foreground: win.appForeground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool compactLayout: win.width < 940
    readonly property bool mediumLayout: win.width < 1140
    property bool sidebarCollapsed: false
    readonly property int sidebarWidth: sidebarCollapsed ? 64 : (win.width < 880 ? 184 : (win.width < 1120 ? 206 : 228))
    readonly property int rightPaneWidth: win.width < 940 ? 248 : (win.width < 1200 ? 276 : 300)
    readonly property int uiAnimMs: backend.reducedMotion ? 0 : 180

    // 0: All songs, 1: Albums, 2: Artists, 3: Favorites, 4: Playlists, 5: Home, 6: Library management
    property int currentView: 5
    property int libraryManagementTab: 0
    property bool queueOpen: false
    property bool nowPlayingOpen: false
    property int nowPlayingTab: 0 // 0 = Up next, 1 = Lyrics
    property bool nowPlayingVisualizer: false
    readonly property bool lyricsOpen: nowPlayingOpen && nowPlayingTab === 1
    property bool visualizerOpen: false
    property bool settingsOpen: false
    property bool statsOpen: false
    property bool onboardingOpen: !backend.onboardingCompleted
    property bool settingsHexFocused: false
    property bool vizHexFocused: false
    property bool visualizerCustomizeOpen: false
    property bool miniPlayer: false
    property bool fullscreenVisualizer: false
    property string homePlayerVisualMode: "artwork" // "artwork" | "visualizer"
    readonly property bool homeContinueVisible: {
        const prefs = backend.homePreferences
        const sections = prefs && prefs.sections ? prefs.sections : []
        for (let i = 0; i < sections.length; ++i) {
            if (sections[i].id === "continue")
                return Boolean(sections[i].visible)
        }
        return true
    }
    readonly property bool homeHeroScrolledOut: homeViewLoader.item ? Boolean(homeViewLoader.item.heroScrolledOut) : false
    readonly property bool homePlayerDocked: win.effectivePage === 7
                                             && win.homeContinueVisible
                                             && !win.homeHeroScrolledOut
                                             && !win.nowPlayingOpen
                                             && !win.visualizerOpen
                                             && !win.fullscreenVisualizer
    property real pendingPlaylistTrackId: 0
    property var pendingPlaylistTrackIds: []
    property real renamePlaylistId: 0
    property string renamePlaylistInitial: ""

    function startTrackDrag(ids, label, sceneX, sceneY, playlistReorder) {
        dragGhost.dragTrackIds = ids
        dragGhost.primaryTrackId = ids.length > 0 ? ids[0] : 0
        dragGhost.dragQueueItemId = 0
        dragGhost.dragLabel = label
        dragGhost.dragKey = playlistReorder ? "playlist-track" : "tracks"
        dragGhost.x = sceneX - dragGhost.width * 0.5
        dragGhost.y = sceneY - dragGhost.height * 0.5
        dragGhost.activeDrag = true
    }

    function startQueueDrag(queueItemId, label, sceneX, sceneY) {
        dragGhost.dragTrackIds = []
        dragGhost.primaryTrackId = 0
        dragGhost.dragQueueItemId = queueItemId
        dragGhost.dragLabel = label
        dragGhost.dragKey = "queue-item"
        dragGhost.x = sceneX - dragGhost.width * 0.5
        dragGhost.y = sceneY - dragGhost.height * 0.5
        dragGhost.activeDrag = true
    }

    function moveDrag(sceneX, sceneY) {
        if (!dragGhost.activeDrag)
            return
        dragGhost.x = sceneX - dragGhost.width * 0.5
        dragGhost.y = sceneY - dragGhost.height * 0.5
    }

    function endDrag() {
        if (!dragGhost.activeDrag)
            return
        dragGhost.Drag.drop()
        dragGhost.activeDrag = false
    }

    function openSidebarPlaylist(playlistId) {
        fullscreenVisualizer = false
        visualizerOpen = false
        nowPlayingOpen = false
        settingsOpen = false
        if (backend.searchActive)
            backend.clearSearch()
        currentView = 4
        backend.selectPlaylist(playlistId)
    }

    function goToAlbum(albumTitle, albumArtist) {
        fullscreenVisualizer = false
        visualizerOpen = false
        nowPlayingOpen = false
        settingsOpen = false
        if (backend.searchActive)
            backend.clearSearch()
        currentView = 1
        backend.openAlbum(albumTitle, albumArtist)
    }

    function goToTrackAlbum(trackId) {
        if (!backend.openAlbumForTrack(trackId))
            return
        fullscreenVisualizer = false
        visualizerOpen = false
        nowPlayingOpen = false
        settingsOpen = false
        if (backend.searchActive)
            backend.clearSearch()
        currentView = 1
    }

    function goToArtist(artistName) {
        fullscreenVisualizer = false
        visualizerOpen = false
        nowPlayingOpen = false
        settingsOpen = false
        if (backend.searchActive)
            backend.clearSearch()
        currentView = 2
        backend.openArtist(artistName)
    }

    function enterMiniPlayer() {
        if (miniPlayer)
            return
        fullscreenVisualizer = false
        settingsOpen = false
        miniPlayer = true
        miniWindow.show()
        miniWindow.raise()
        miniWindow.requestActivate()
        backend.pinMiniPlayerWindow()
        win.hide()
    }

    function exitMiniPlayer() {
        if (!miniPlayer)
            return
        miniPlayer = false
        win.show()
        win.raise()
        win.requestActivate()
        miniWindow.hide()
    }

    function toggleMiniPlayer() {
        if (miniPlayer)
            exitMiniPlayer()
        else
            enterMiniPlayer()
    }

    function toggleVisualizer() {
        if (fullscreenVisualizer) {
            fullscreenVisualizer = false
            visualizerOpen = false
        } else if (nowPlayingOpen) {
            nowPlayingVisualizer = !nowPlayingVisualizer
        } else {
            settingsOpen = false
            visualizerOpen = !visualizerOpen
        }
    }

    function toggleSettings() {
        fullscreenVisualizer = false
        statsOpen = false
        settingsOpen = !settingsOpen
        if (settingsOpen)
            backend.refreshOutputDevices()
    }

    function toggleStats() {
        fullscreenVisualizer = false
        settingsOpen = false
        statsOpen = !statsOpen
    }

    function toggleQueue() {
        queueOpen = !queueOpen
        if (queueOpen) {
            nowPlayingOpen = false
        }
    }

    function toggleLyrics() {
        if (nowPlayingOpen && nowPlayingTab === 1) {
            nowPlayingOpen = false
            return
        }
        visualizerOpen = false
        fullscreenVisualizer = false
        settingsOpen = false
        queueOpen = false
        nowPlayingTab = 1
        nowPlayingOpen = true
    }

    function toggleNowPlaying() {
        if (nowPlayingOpen && nowPlayingTab === 0) {
            nowPlayingOpen = false
            return
        }
        visualizerOpen = false
        fullscreenVisualizer = false
        settingsOpen = false
        queueOpen = false
        nowPlayingTab = 0
        nowPlayingOpen = true
    }

    // Centralized modal guard so shortcuts cannot leak behind any open dialog/popup.
    readonly property bool anyModalOpen: win.onboardingOpen
                                         || groupingDialog.opened || albumSuggestionsDialog.opened
                                         || hideTrackDialog.opened || hiddenTracksDialog.opened
                                         || duplicateReviewDialog.opened || libraryManagementDialog.opened
                                         || newPlaylistDialog.opened || renamePlaylistDialog.opened
                                         || youtubeImportDialog.opened || youtubeFailuresDialog.opened
                                         || playlistPickerPopup.opened || eqPopup.opened
                                         || trackInfoDialog.opened || helpPopup.opened
                                         || (homeViewLoader.item ? homeViewLoader.item.mixPreviewOpen : false)

    // Single-key shortcuts are disabled while typing in search, theme hex input, or dialogs.
    readonly property bool typing: searchField.activeFocus || win.settingsHexFocused || win.vizHexFocused
                                   || win.anyModalOpen

    readonly property int effectivePage: {
        if (backend.totalTrackCount === 0 && backend.hiddenTrackCount === 0 && !backend.scanning)
            return 0 // Empty welcome state
        if (backend.searchActive)
            return 1 // Live search results
        if (currentView === 5)
            return 7 // Home
        if (currentView === 0)
            return 2 // All songs
        if (currentView === 1)
            return 3 // Albums / album detail
        if (currentView === 2)
            return 4 // Artists / artist detail
        if (currentView === 3)
            return 5 // Favorites
        if (currentView === 6)
            return 8 // Library management
        return 6     // Playlists
    }

    function formatTime(seconds) {
        if (seconds === undefined || seconds === null || seconds < 0 || isNaN(seconds))
            return "—:—"
        const total = Math.floor(seconds)
        const mins = Math.floor(total / 60)
        const secs = total % 60
        return mins + ":" + (secs < 10 ? "0" + secs : "" + secs)
    }

    function selectView(index) {
        fullscreenVisualizer = false
        visualizerOpen = false
        nowPlayingOpen = false
        settingsOpen = false
        currentView = index
        if (backend.searchActive)
            backend.clearSearch()
        if (index !== 1)
            backend.closeAlbum()
        if (index !== 2)
            backend.closeArtist()
    }

    function openLibraryManagement(tabIndex) {
        libraryManagementTab = tabIndex
        selectView(6)
        if (libraryManagementLoader.item)
            libraryManagementLoader.item.selectTab(tabIndex)
    }

    function openPlaylistPicker(trackId) {
        pendingPlaylistTrackId = trackId
        pendingPlaylistTrackIds = trackId > 0 ? [trackId] : []
        playlistPickerPopup.open()
    }

    function openBulkPlaylistPicker(trackIds) {
        pendingPlaylistTrackIds = trackIds && trackIds.length > 0 ? trackIds : []
        pendingPlaylistTrackId = pendingPlaylistTrackIds.length > 0 ? pendingPlaylistTrackIds[0] : 0
        playlistPickerPopup.open()
    }

    // Keyboard shortcuts
    Shortcut {
        sequence: "Space"
        enabled: !win.typing
                 && (!win.activeFocusItem || (win.activeFocusItem.objectName !== "playerFavoriteButton"
                                               && win.activeFocusItem.objectName !== "nowPlayingFavoriteButton"))
        onActivated: backend.togglePlayback()
    }
    Shortcut { sequence: "Left"; enabled: !win.typing; onActivated: backend.seekRelative(-5) }
    Shortcut { sequence: "Right"; enabled: !win.typing; onActivated: backend.seekRelative(5) }
    Shortcut { sequence: "Ctrl+Left"; enabled: !win.anyModalOpen && !searchField.activeFocus && !win.settingsHexFocused && !win.vizHexFocused; onActivated: backend.previousTrack() }
    Shortcut { sequence: "Ctrl+Right"; enabled: !win.anyModalOpen && !searchField.activeFocus && !win.settingsHexFocused && !win.vizHexFocused; onActivated: backend.nextTrack() }
    Shortcut { sequence: "Ctrl+M"; enabled: !win.anyModalOpen; onActivated: backend.toggleMute() }
    Shortcut { sequence: "Ctrl+,"; enabled: !win.anyModalOpen; onActivated: { if (!win.miniPlayer) win.toggleSettings() } }
    Shortcut { sequence: "S"; enabled: !win.typing && !win.miniPlayer && !win.settingsOpen; onActivated: win.toggleStats() }
    Shortcut { sequence: "Ctrl+F"; enabled: !win.anyModalOpen; onActivated: { win.fullscreenVisualizer = false; win.visualizerOpen = false; win.nowPlayingOpen = false; win.settingsOpen = false; searchField.forceActiveFocus(); searchField.selectAll() } }
    Shortcut { sequence: "0"; enabled: !win.typing && !win.settingsOpen; onActivated: win.selectView(5) }
    Shortcut { sequence: "1"; enabled: !win.typing && !win.settingsOpen; onActivated: win.selectView(0) }
    Shortcut { sequence: "2"; enabled: !win.typing && !win.settingsOpen; onActivated: win.selectView(1) }
    Shortcut { sequence: "3"; enabled: !win.typing && !win.settingsOpen; onActivated: win.selectView(2) }
    Shortcut { sequence: "4"; enabled: !win.typing && !win.settingsOpen; onActivated: win.selectView(3) }
    Shortcut { sequence: "5"; enabled: !win.typing && !win.settingsOpen; onActivated: win.selectView(4) }
    Shortcut { sequence: "6"; enabled: !win.typing && !win.settingsOpen; onActivated: win.selectView(6) }
    Shortcut { sequence: "V"; enabled: !win.typing && !win.miniPlayer && !win.settingsOpen; onActivated: win.toggleVisualizer() }
    Shortcut { sequence: "C"; enabled: !win.typing && !win.miniPlayer && win.visualizerOpen && !win.fullscreenVisualizer; onActivated: win.visualizerCustomizeOpen = !win.visualizerCustomizeOpen }
    Shortcut { sequence: "["; enabled: !win.typing && !win.miniPlayer && (win.visualizerOpen || win.fullscreenVisualizer); onActivated: backend.setVisualizerMode((backend.visualizerMode + 10) % 11) }
    Shortcut { sequence: "]"; enabled: !win.typing && !win.miniPlayer && (win.visualizerOpen || win.fullscreenVisualizer); onActivated: backend.setVisualizerMode((backend.visualizerMode + 1) % 11) }
    Shortcut { sequence: "U"; enabled: !win.typing && !win.miniPlayer; onActivated: win.toggleQueue() }
    Shortcut { sequence: "L"; enabled: !win.typing && !win.miniPlayer; onActivated: win.toggleLyrics() }
    Shortcut { sequence: "N"; enabled: !win.typing && !win.miniPlayer; onActivated: win.toggleNowPlaying() }
    Shortcut { sequence: "M"; enabled: !win.typing; onActivated: win.toggleMiniPlayer() }
    Shortcut { sequence: "E"; enabled: !win.typing; onActivated: eqPopup.opened ? eqPopup.close() : eqPopup.open() }
    Shortcut { sequence: "I"; enabled: !win.typing && backend.hasCurrentTrack; onActivated: trackInfoDialog.openForTrack(backend.currentTrackId) }
    Shortcut {
        sequence: "F"
        enabled: !win.typing && !win.miniPlayer && !win.settingsOpen
        onActivated: {
            if (win.fullscreenVisualizer) {
                win.fullscreenVisualizer = false
            } else {
                win.nowPlayingOpen = false
                win.visualizerOpen = true
                win.fullscreenVisualizer = true
            }
        }
    }
    Shortcut {
        sequence: "Escape"
        enabled: !win.anyModalOpen || win.onboardingOpen
        onActivated: {
            if (win.onboardingOpen) {
                backend.completeOnboarding()
                win.onboardingOpen = false
            } else if (win.miniPlayer) {
                win.toggleMiniPlayer()
            } else if (win.settingsOpen) {
                win.settingsOpen = false
            } else if (win.statsOpen) {
                win.statsOpen = false
            } else if (win.fullscreenVisualizer) {
                win.fullscreenVisualizer = false
            } else if (win.visualizerOpen) {
                win.visualizerOpen = false
            } else if (searchField.activeFocus || backend.searchActive) {
                backend.clearSearch()
                searchField.focus = false
            } else if (backend.selectedAlbumTitle !== "") {
                backend.closeAlbum()
            } else if (backend.selectedArtistName !== "") {
                backend.closeArtist()
            } else if (win.queueOpen) {
                win.queueOpen = false
            } else if (win.nowPlayingOpen) {
                win.nowPlayingOpen = false
            }
        }
    }
    Shortcut { sequence: "?"; enabled: !win.typing || helpPopup.opened; onActivated: helpPopup.opened ? helpPopup.close() : helpPopup.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Top workspace: Sidebar + Content + Right Drawer (Now Playing / Lyrics / Queue)
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // Left Navigation Sidebar
                Rectangle {
                    id: sidebar
                    objectName: "librarySidebar"
                    visible: !win.fullscreenVisualizer
                    clip: true
                    Layout.preferredWidth: win.sidebarWidth
                    Layout.minimumWidth: Layout.preferredWidth
                    Layout.maximumWidth: Layout.preferredWidth
                    Layout.fillHeight: true
                    color: win.panelColor

                    Behavior on Layout.preferredWidth {
                        NumberAnimation {
                            duration: win.uiAnimMs
                            easing.type: Easing.OutCubic
                        }
                    }

                    Rectangle {
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.right: parent.right
                        width: 1
                        color: win.borderColor
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: win.sidebarCollapsed ? 10 : 16
                        spacing: 5

                        Rectangle {
                            objectName: "collapsedSidebarLogo"
                            visible: win.sidebarCollapsed
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: 30
                            Layout.preferredHeight: 30
                            Layout.bottomMargin: 4
                            radius: 15
                            color: Qt.alpha(win.appAccent, 0.16)
                            border.color: Qt.alpha(win.appAccent, 0.45)
                            border.width: 1
                            Icon { anchors.centerIn: parent; name: "disc"; size: 18; color: win.appAccent }
                        }

                        // Brand header
                        RowLayout {
                            objectName: "sidebarHeader"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.leftMargin: win.sidebarCollapsed ? 0 : 6
                            Layout.bottomMargin: win.height < 640 ? 10 : 18
                            spacing: win.sidebarCollapsed ? 0 : 10

                            Rectangle {
                                visible: !win.sidebarCollapsed
                                Layout.preferredWidth: 30
                                Layout.preferredHeight: 30
                                radius: 15
                                color: Qt.alpha(win.appAccent, 0.16)
                                border.color: Qt.alpha(win.appAccent, 0.45)
                                border.width: 1

                                Icon {
                                    anchors.centerIn: parent
                                    name: "disc"
                                    size: 18
                                    color: win.appAccent
                                }
                            }
                            Label {
                                visible: !win.sidebarCollapsed
                                text: "omelody"
                                font.pixelSize: 19
                                font.bold: true
                                font.letterSpacing: -0.3
                                color: win.appForeground
                            }
                            Item { Layout.fillWidth: true }
                            SleekIconButton {
                                objectName: "sidebarToggle"
                                Layout.preferredWidth: 30
                                Layout.preferredHeight: 30
                                iconName: win.sidebarCollapsed ? "chevron-right" : "chevron-left"
                                tooltipText: win.sidebarCollapsed ? qsTr("Expand sidebar") : qsTr("Collapse sidebar")
                                Accessible.name: tooltipText
                                focusPolicy: Qt.TabFocus
                                accentColor: win.appAccent
                                foregroundColor: win.appForeground
                                mutedColor: win.mutedColor
                                reducedMotion: backend.reducedMotion
                                onClicked: win.sidebarCollapsed = !win.sidebarCollapsed
                            }
                            Item { visible: win.sidebarCollapsed; Layout.fillWidth: true }
                        }

                        Label {
                            visible: !win.sidebarCollapsed
                            text: qsTr("LIBRARY")
                            font.pixelSize: 10
                            font.bold: true
                            font.letterSpacing: 1.2
                            color: win.mutedColor
                            Layout.leftMargin: 10
                            Layout.bottomMargin: 4
                        }

                        Repeater {
                            model: [
                                { idx: 5, icon: "home", label: qsTr("Home") },
                                { idx: 0, icon: "music", label: qsTr("All songs") },
                                { idx: 1, icon: "disc", label: qsTr("Albums") },
                                { idx: 2, icon: "artist", label: qsTr("Artists") },
                                { idx: 3, icon: "heart", label: qsTr("Favorites") },
                                { idx: 4, icon: "playlist", label: qsTr("Playlists") },
                                { idx: 6, icon: "library-manage", label: qsTr("Manage library") }
                            ]
                            delegate: Rectangle {
                                id: navItem
                                required property var modelData
                                objectName: "sidebarNav_" + modelData.idx
                                readonly property bool active: win.currentView === modelData.idx && !win.visualizerOpen && !win.lyricsOpen && !win.settingsOpen

                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredHeight: win.height < 640 ? 32 : 36
                                radius: 8
                                border.width: activeFocus ? 1 : 0
                                border.color: win.appAccent
                                color: active ? Qt.alpha(win.appAccent, win.appLight ? 0.14 : 0.16)
                                              : (navHover.hovered ? Qt.alpha(win.selectionColor, 0.55) : "transparent")

                                Behavior on color {
                                    ColorAnimation {
                                        duration: backend.reducedMotion ? 0 : 130
                                        easing.type: Easing.OutCubic
                                    }
                                }

                                HoverHandler { id: navHover }
                                ToolTip.visible: win.sidebarCollapsed && (navHover.hovered || navItem.activeFocus)
                                ToolTip.delay: 400
                                ToolTip.text: navItem.modelData.label
                                Accessible.role: Accessible.Button
                                Accessible.name: navItem.modelData.label
                                Accessible.onPressAction: win.selectView(navItem.modelData.idx)
                                activeFocusOnTab: true
                                Keys.onReturnPressed: win.selectView(navItem.modelData.idx)
                                Keys.onSpacePressed: win.selectView(navItem.modelData.idx)
                                Keys.onShortcutOverride: function(event) {
                                    if (event.key === Qt.Key_Space)
                                        event.accepted = true
                                }

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 3
                                    height: navItem.active ? 18 : 0
                                    opacity: navItem.active ? 1.0 : 0.0
                                    radius: 1.5
                                    color: win.appAccent

                                    Behavior on height {
                                        NumberAnimation {
                                            duration: backend.reducedMotion ? 0 : 160
                                            easing.type: Easing.OutCubic
                                        }
                                    }
                                    Behavior on opacity {
                                        NumberAnimation {
                                            duration: backend.reducedMotion ? 0 : 140
                                            easing.type: Easing.OutCubic
                                        }
                                    }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: win.selectView(navItem.modelData.idx)
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: win.sidebarCollapsed ? 0 : 12
                                    anchors.rightMargin: win.sidebarCollapsed ? 0 : 10
                                    spacing: win.sidebarCollapsed ? 0 : 11

                                    Item { visible: win.sidebarCollapsed; Layout.fillWidth: true }
                                    Icon {
                                        name: navItem.modelData.icon
                                        size: 17
                                        strokeWidth: navItem.active ? 2.1 : 1.75
                                        color: navItem.active ? win.appAccent : win.mutedColor
                                    }
                                    Item { visible: win.sidebarCollapsed; Layout.fillWidth: true }
                                    Label {
                                        visible: !win.sidebarCollapsed
                                        Layout.fillWidth: true
                                        text: navItem.modelData.label
                                        font.pixelSize: 13
                                        font.bold: navItem.active
                                        color: navItem.active ? win.appForeground : Qt.alpha(win.appForeground, 0.82)
                                        elide: Text.ElideRight
                                    }
                                    Rectangle {
                                        visible: !win.sidebarCollapsed && navItem.modelData.idx === 6 && backend.hiddenTrackCount > 0
                                        Layout.preferredWidth: Math.max(20, hiddenBadgeLbl.implicitWidth + 10)
                                        Layout.preferredHeight: 18
                                        radius: 9
                                        color: navItem.active ? win.appAccent : Qt.alpha(win.appAccent, 0.18)
                                        Label {
                                            id: hiddenBadgeLbl
                                            anchors.centerIn: parent
                                            text: backend.hiddenTrackCount > 99 ? "99+" : String(backend.hiddenTrackCount)
                                            font.pixelSize: 10
                                            font.bold: true
                                            color: navItem.active ? win.appAccentForeground : win.appAccent
                                        }
                                    }
                                }
                            }
                        }

                        // Scrollable middle section for Playlists & Folders so the footer stays pinned even at 780x560
                        Flickable {
                            id: sidebarMiddleFlickable
                            visible: !win.sidebarCollapsed
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.minimumHeight: 0
                            contentWidth: width
                            contentHeight: sidebarMiddleCol.implicitHeight
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds

                            SmoothWheelScroll {
                                flickable: sidebarMiddleFlickable
                                stepSize: 150
                                duration: 155
                                reducedMotion: backend.reducedMotion
                            }

                            ColumnLayout {
                                id: sidebarMiddleCol
                                width: sidebarMiddleFlickable.width
                                spacing: 2

                                // 1-Click Sidebar Playlists (also drag-and-drop targets for tracks!)
                                Label {
                                    visible: backend.playlistsModel.count > 0
                                    text: qsTr("PLAYLISTS")
                                    font.pixelSize: 10
                                    font.bold: true
                                    font.letterSpacing: 1.2
                                    color: win.mutedColor
                                    Layout.leftMargin: 10
                                    Layout.topMargin: 12
                                    Layout.bottomMargin: 2
                                }

                                ListView {
                                    id: sidebarPlaylistsList
                                    visible: backend.playlistsModel.count > 0
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: count > 0 ? count * 32 - 2 : 0
                                    interactive: false
                                    clip: true
                                    model: backend.playlistsModel
                                    spacing: 2

                                    delegate: Rectangle {
                                        id: sidePlRow
                                        required property var playlistId
                                        required property string name
                                        required property int trackCount

                                        readonly property bool isActive: win.currentView === 4 && !win.visualizerOpen && !win.lyricsOpen
                                                                         && !win.settingsOpen && backend.selectedPlaylistId === playlistId

                                        width: ListView.view.width
                                        height: 30
                                        radius: 7
                                        color: sidePlDrop.containsDrag
                                               ? Qt.alpha(win.appAccent, 0.24)
                                               : (isActive ? Qt.alpha(win.appAccent, 0.14)
                                                           : (sidePlHover.hovered ? Qt.alpha(win.selectionColor, 0.48) : "transparent"))
                                        border.width: sidePlDrop.containsDrag ? 1 : 0
                                        border.color: sidePlDrop.containsDrag ? win.appAccent : "transparent"

                                        Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 120 } }

                                        HoverHandler { id: sidePlHover }

                                        DropArea {
                                            id: sidePlDrop
                                            anchors.fill: parent
                                            keys: ["tracks", "playlist-track"]
                                            onDropped: function(drop) {
                                                if (drop.source && drop.source.dragTrackIds && drop.source.dragTrackIds.length > 0)
                                                    backend.addTracksToPlaylist(sidePlRow.playlistId, drop.source.dragTrackIds)
                                                drop.accept()
                                            }
                                        }

                                        MouseArea {
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: win.openSidebarPlaylist(sidePlRow.playlistId)
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 8
                                            spacing: 8

                                            Icon {
                                                name: "playlist"
                                                size: 13
                                                color: sidePlDrop.containsDrag || sidePlRow.isActive ? win.appAccent : win.mutedColor
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                text: sidePlRow.name
                                                font.pixelSize: 12
                                                font.bold: sidePlRow.isActive || sidePlDrop.containsDrag
                                                color: sidePlRow.isActive || sidePlDrop.containsDrag ? win.appForeground : Qt.alpha(win.appForeground, 0.82)
                                                elide: Text.ElideRight
                                            }
                                            Label {
                                                text: String(sidePlRow.trackCount)
                                                font.pixelSize: 10
                                                color: win.mutedColor
                                            }
                                        }
                                    }
                                }

                                // Music library folders list (1-click filters All songs to that folder)
                                Label {
                                    visible: backend.sourcesModel.count > 0
                                    text: qsTr("FOLDERS")
                                    font.pixelSize: 10
                                    font.bold: true
                                    font.letterSpacing: 1.2
                                    color: win.mutedColor
                                    Layout.leftMargin: 10
                                    Layout.topMargin: 12
                                    Layout.bottomMargin: 2
                                }

                                ListView {
                                    id: sidebarSourcesList
                                    visible: backend.sourcesModel.count > 0
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: count > 0 ? count * 38 - 2 : 0
                                    interactive: false
                                    clip: true
                                    model: backend.sourcesModel
                                    spacing: 2

                                    delegate: Rectangle {
                                        id: srcRow
                                        required property var sourceId
                                        required property string name
                                        required property string path
                                        required property int trackCount

                                        readonly property bool folderActive: backend.activeSourceId === sourceId

                                        width: ListView.view.width
                                        height: 36
                                        radius: 7
                                        color: folderActive ? Qt.alpha(win.appAccent, 0.14)
                                                            : (srcHover.hovered ? Qt.alpha(win.selectionColor, 0.45) : "transparent")
                                        Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 120 } }

                                        HoverHandler { id: srcHover }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 4
                                            spacing: 4

                                            Item {
                                                Layout.fillWidth: true
                                                Layout.fillHeight: true

                                                MouseArea {
                                                    anchors.fill: parent
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: {
                                                        backend.openSourceFolder(srcRow.sourceId)
                                                        win.selectView(0)
                                                    }
                                                }

                                                ColumnLayout {
                                                    anchors.fill: parent
                                                    spacing: 0

                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: srcRow.name
                                                        font.pixelSize: 12
                                                        font.bold: srcRow.folderActive
                                                        color: srcRow.folderActive ? win.appAccent : win.appForeground
                                                        elide: Text.ElideRight
                                                    }
                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: qsTr("%Ln tracks", "", srcRow.trackCount)
                                                        font.pixelSize: 10
                                                        color: win.mutedColor
                                                        elide: Text.ElideRight
                                                    }
                                                }
                                            }

                                            SleekIconButton {
                                                id: srcRescanBtn
                                                Layout.preferredWidth: 26
                                                Layout.preferredHeight: 26
                                                iconName: "refresh"
                                                iconSize: 13
                                                tooltipText: qsTr("Rescan folder")
                                                accentColor: win.appAccent
                                                foregroundColor: win.appAccent
                                                mutedColor: win.mutedColor
                                                reducedMotion: backend.reducedMotion
                                                onClicked: backend.rescanSource(srcRow.sourceId)
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        Item { visible: win.sidebarCollapsed; Layout.fillHeight: true }

                        GridLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.topMargin: 6
                            columns: win.sidebarCollapsed ? 1 : (win.sidebarWidth < 196 ? 2 : 3)
                            columnSpacing: 6
                            rowSpacing: 6

                            SleekButton {
                                id: addFolderSidebarBtn
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.columnSpan: (!win.sidebarCollapsed && win.sidebarWidth < 196) ? 2 : 1
                                variant: "subtle"
                                iconName: "folder-plus"
                                iconSize: 14
                                text: win.sidebarCollapsed ? "" : (backend.scanning ? qsTr("Scanning…") : qsTr("Add folder"))
                                tooltipText: qsTr("Add music folder")
                                implicitHeight: 34
                                horizontalPadding: 10
                                cornerRadius: 8
                                fontSize: 12
                                boldText: true
                                enabled: !backend.scanning
                                accentColor: win.appAccent
                                accentForeground: win.appAccentForeground
                                foregroundColor: win.appForeground
                                mutedColor: win.mutedColor
                                reducedMotion: backend.reducedMotion
                                onClicked: backend.chooseFolder()
                            }

                            SleekButton {
                                id: statsFooterBtn
                                objectName: "statsBtn"
                                Layout.fillWidth: win.sidebarCollapsed || win.sidebarWidth < 196
                                Layout.minimumWidth: 0
                                variant: "subtle"
                                active: win.statsOpen
                                iconName: "chart"
                                iconSize: 15
                                tooltipText: qsTr("Listening stats") + " (S)"
                                implicitWidth: 34
                                implicitHeight: 34
                                horizontalPadding: 0
                                cornerRadius: 8
                                accentColor: win.appAccent
                                accentForeground: win.appAccentForeground
                                foregroundColor: win.appForeground
                                mutedColor: win.mutedColor
                                reducedMotion: backend.reducedMotion
                                onClicked: win.toggleStats()
                            }

                            SleekButton {
                                id: settingsFooterBtn
                                objectName: "settingsBtn"
                                Layout.fillWidth: win.sidebarCollapsed || win.sidebarWidth < 196
                                Layout.minimumWidth: 0
                                variant: "subtle"
                                active: win.settingsOpen
                                iconName: "settings"
                                iconSize: 15
                                tooltipText: qsTr("Settings") + " (Ctrl+,)"
                                implicitWidth: 34
                                implicitHeight: 34
                                horizontalPadding: 0
                                cornerRadius: 8
                                accentColor: win.appAccent
                                accentForeground: win.appAccentForeground
                                foregroundColor: win.appForeground
                                mutedColor: win.mutedColor
                                reducedMotion: backend.reducedMotion
                                onClicked: win.toggleSettings()
                            }
                        }
                    }
                }

                // Center Content Area (with subtle Spotify/Apple-style ambient album-art glow)
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    Rectangle {
                        anchors.fill: parent
                        visible: backend.ambientGlow && !win.fullscreenVisualizer
                        gradient: Gradient {
                            GradientStop {
                                position: 0.0
                                color: Qt.alpha(win.ambientTint, win.appLight ? 0.14 : 0.22)
                            }
                            GradientStop {
                                position: 0.36
                                color: Qt.alpha(win.ambientTint, win.appLight ? 0.03 : 0.05)
                            }
                            GradientStop {
                                position: 0.62
                                color: "transparent"
                            }
                        }
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 0

                        // Top bar
                        RowLayout {
                            visible: !win.fullscreenVisualizer
                            Layout.fillWidth: true
                            Layout.leftMargin: win.compactLayout ? 16 : 24
                            Layout.rightMargin: win.compactLayout ? 16 : 24
                            Layout.topMargin: win.compactLayout ? 14 : 18
                            Layout.bottomMargin: 12
                            spacing: 14

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Label {
                                    text: qsTr("YOUR LIBRARY")
                                    font.pixelSize: 10
                                    font.bold: true
                                    font.letterSpacing: 1.2
                                    color: win.mutedColor
                                }
                                Label {
                                    objectName: "viewHeading"
                                    text: {
                                        if (backend.searchActive)
                                            return qsTr("Search")
                                        if (win.currentView === 5)
                                            return qsTr("Home")
                                        if (win.currentView === 0)
                                            return qsTr("All songs")
                                        if (win.currentView === 1)
                                            return backend.selectedAlbumTitle !== "" ? backend.selectedAlbumTitle : qsTr("Albums")
                                        if (win.currentView === 2)
                                            return backend.selectedArtistName !== "" ? backend.selectedArtistName : qsTr("Artists")
                                        if (win.currentView === 3)
                                            return qsTr("Favorites")
                                        if (win.currentView === 6)
                                            return qsTr("Library management")
                                        return qsTr("Playlists")
                                    }
                                    font.pixelSize: 28
                                    font.bold: true
                                    color: win.appForeground
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                            }

                            SleekButton {
                                objectName: "importYoutubeButton"
                                variant: "pill"
                                iconName: backend.youtubeImporting ? "close" : "arrow-down"
                                iconSize: 13
                                text: backend.youtubeImporting ? qsTr("Cancel import") : qsTr("Import")
                                tooltipText: backend.youtubeImporting ? backend.youtubeImportProgress : qsTr("Import from YouTube")
                                implicitHeight: 36
                                horizontalPadding: 14
                                fontSize: 12
                                focusPolicy: Qt.TabFocus
                                activeFocusOnTab: true
                                accentColor: win.appAccent
                                accentForeground: win.appAccentForeground
                                foregroundColor: win.appForeground
                                mutedColor: win.mutedColor
                                reducedMotion: backend.reducedMotion
                                onClicked: {
                                    if (backend.youtubeImporting)
                                        backend.cancelYoutubeImport()
                                    else
                                        youtubeImportDialog.open()
                                }
                            }

                            SleekButton {
                                objectName: "importReportButton"
                                visible: !backend.youtubeImporting && backend.youtubeImportFailures !== ""
                                variant: "pill"
                                iconName: "info"
                                iconSize: 13
                                text: qsTr("Import report")
                                implicitHeight: 36
                                horizontalPadding: 14
                                fontSize: 12
                                focusPolicy: Qt.TabFocus
                                activeFocusOnTab: true
                                accentColor: win.appAccent
                                accentForeground: win.appAccentForeground
                                foregroundColor: win.appForeground
                                mutedColor: win.mutedColor
                                reducedMotion: backend.reducedMotion
                                onClicked: youtubeFailuresDialog.open()
                            }

                            // Pill search box
                            Rectangle {
                                Layout.preferredWidth: Math.max(190, Math.min(340, win.width * 0.30))
                                Layout.preferredHeight: 36
                                radius: 18
                                color: win.surfaceColor
                                border.color: searchField.activeFocus ? win.appAccent : win.borderColor
                                border.width: 1

                                Behavior on border.color {
                                    ColorAnimation { duration: backend.reducedMotion ? 0 : 140 }
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 12
                                    anchors.rightMargin: 6
                                    spacing: 8

                                    Icon {
                                        name: "search"
                                        size: 15
                                        color: searchField.activeFocus ? win.appAccent : win.mutedColor
                                    }

                                    TextField {
                                        id: searchField
                                        objectName: "searchField"
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        Accessible.name: qsTr("Search songs, albums, artists")
                                        color: win.appForeground
                                        font.pixelSize: 13
                                        text: backend.searchQuery
                                        verticalAlignment: Text.AlignVCenter
                                        background: Item {}
                                        leftPadding: 0
                                        rightPadding: 0
                                        topPadding: 0
                                        bottomPadding: 0
                                        onTextEdited: backend.setSearchQuery(text)

                                        Label {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.verticalCenter: parent.verticalCenter
                                            visible: searchField.text.length === 0 && !searchField.preeditText
                                            text: qsTr("Search songs, albums, artists")
                                            color: win.mutedColor
                                            font.pixelSize: 13
                                            elide: Text.ElideRight
                                        }
                                    }

                                    SleekIconButton {
                                        visible: backend.searchActive
                                        Layout.preferredWidth: 26
                                        Layout.preferredHeight: 26
                                        iconName: "close"
                                        iconSize: 13
                                        tooltipText: qsTr("Clear search")
                                        accentColor: win.appAccent
                                        foregroundColor: win.appForeground
                                        mutedColor: win.mutedColor
                                        reducedMotion: backend.reducedMotion
                                        onClicked: {
                                            backend.clearSearch()
                                            searchField.focus = false
                                        }
                                    }
                                }
                            }
                        }

                        ImportProgressCard {
                            visible: !win.fullscreenVisualizer && backend.youtubeImporting
                            Layout.fillWidth: true
                            Layout.leftMargin: win.compactLayout ? 16 : 24
                            Layout.rightMargin: win.compactLayout ? 16 : 24
                            Layout.bottomMargin: 12
                            status: backend.youtubeImportProgress
                            foregroundColor: win.appForeground
                            surfaceColor: win.surfaceColor
                            accentColor: win.appAccent
                            reducedMotion: backend.reducedMotion
                        }

                        // Status / error banners
                        Rectangle {
                            visible: !win.fullscreenVisualizer && backend.errorMessage !== ""
                            Layout.fillWidth: true
                            Layout.leftMargin: 24
                            Layout.rightMargin: 24
                            Layout.bottomMargin: 8
                            Layout.preferredHeight: 40
                            radius: 8
                            color: Qt.alpha(theme.colors.red, 0.16)
                            border.color: Qt.alpha(theme.colors.red, 0.45)

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 8
                                spacing: 8

                                Label {
                                    Layout.fillWidth: true
                                    text: backend.errorMessage
                                    color: win.appForeground
                                    font.pixelSize: 12
                                    elide: Text.ElideRight
                                }
                                SleekIconButton {
                                    Layout.preferredWidth: 26
                                    Layout.preferredHeight: 26
                                    iconName: "close"
                                    iconSize: 13
                                    accentColor: win.appAccent
                                    foregroundColor: win.appForeground
                                    mutedColor: win.mutedColor
                                    reducedMotion: backend.reducedMotion
                                    onClicked: backend.dismissMessages()
                                }
                            }
                        }

                        Rectangle {
                            id: statusBanner
                            visible: !win.fullscreenVisualizer && backend.statusMessage !== "" && backend.errorMessage === ""
                            onVisibleChanged: {
                                if (visible)
                                    statusDismissTimer.restart()
                                else
                                    statusDismissTimer.stop()
                            }
                            Layout.fillWidth: true
                            Layout.leftMargin: win.compactLayout ? 16 : 24
                            Layout.rightMargin: win.compactLayout ? 16 : 24
                            Layout.bottomMargin: 8
                            Layout.preferredHeight: 38
                            radius: 8
                            color: Qt.alpha(theme.colors.green, 0.15)
                            border.color: Qt.alpha(theme.colors.green, 0.4)

                            Timer {
                                id: statusDismissTimer
                                interval: 5000
                                onTriggered: {
                                    if (statusBanner.visible)
                                        backend.dismissMessages()
                                }
                            }

                            Connections {
                                target: backend
                                function onMessagesChanged() {
                                    if (statusBanner.visible)
                                        statusDismissTimer.restart()
                                }
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 8
                                spacing: 8

                                Label {
                                    Layout.fillWidth: true
                                    text: backend.statusMessage
                                    color: win.appForeground
                                    font.pixelSize: 12
                                    elide: Text.ElideRight
                                }
                                SleekIconButton {
                                    Layout.preferredWidth: 26
                                    Layout.preferredHeight: 26
                                    iconName: "close"
                                    iconSize: 13
                                    accentColor: win.appAccent
                                    foregroundColor: win.appForeground
                                    mutedColor: win.mutedColor
                                    reducedMotion: backend.reducedMotion
                                    onClicked: backend.dismissMessages()
                                }
                            }
                        }

                        Rectangle {
                            visible: !win.fullscreenVisualizer
                            Layout.fillWidth: true
                            Layout.preferredHeight: 1
                            color: win.borderColor
                        }

                        // Page stack with gentle crossfade on view switch
                        StackLayout {
                            id: pageStack
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            currentIndex: win.effectivePage

                            onCurrentIndexChanged: {
                                if (!backend.reducedMotion)
                                    pageFadeAnim.restart()
                            }

                            NumberAnimation {
                                id: pageFadeAnim
                                target: pageStack
                                property: "opacity"
                                from: 0.72
                                to: 1.0
                                duration: 150
                                easing.type: Easing.OutCubic
                            }

                            // Page 0: Empty welcome state
                            Item {
                                ColumnLayout {
                                    anchors.centerIn: parent
                                    width: Math.min(parent.width - 48, 440)
                                    spacing: 14

                                    Rectangle {
                                        Layout.alignment: Qt.AlignHCenter
                                        Layout.preferredWidth: 96
                                        Layout.preferredHeight: 96
                                        radius: 48
                                        color: win.surfaceColor
                                        border.color: Qt.alpha(win.appAccent, 0.55)
                                        border.width: 2

                                        Icon {
                                            anchors.centerIn: parent
                                            name: "disc"
                                            size: 46
                                            color: win.appAccent
                                        }
                                    }

                                    Label {
                                        Layout.alignment: Qt.AlignHCenter
                                        text: qsTr("Your music belongs here.")
                                        font.pixelSize: 24
                                        font.bold: true
                                        color: win.appForeground
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.Wrap
                                        text: qsTr("Choose a local music folder and Omelody will privately index it. Nothing is uploaded or modified.")
                                        color: win.mutedColor
                                        font.pixelSize: 13
                                    }

                                    SleekButton {
                                        id: emptyChooseBtn
                                        objectName: "emptyChooseBtn"
                                        Layout.alignment: Qt.AlignHCenter
                                        Layout.topMargin: 8
                                        variant: "primary"
                                        iconName: "folder-plus"
                                        iconSize: 15
                                        text: qsTr("Choose music folder")
                                        implicitHeight: 36
                                        cornerRadius: 18
                                        fontSize: 13
                                        horizontalPadding: 18
                                        accentColor: win.appAccent
                                        accentForeground: win.appAccentForeground
                                        foregroundColor: win.appForeground
                                        mutedColor: win.mutedColor
                                        reducedMotion: backend.reducedMotion
                                        onClicked: backend.chooseFolder()
                                    }
                                }
                            }

                            // Page 1: Search results
                            Item {
                                ColumnLayout {
                                    id: searchResultsCol
                                    anchors.fill: parent
                                    anchors.margins: 20
                                    spacing: 12

                                    Label {
                                        objectName: "searchGenreNotice"
                                        text: qsTr("Search covers all genres and clears the genre filter.")
                                        color: win.mutedColor
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        visible: backend.searchAlbumsModel.count > 0 || backend.searchArtistsModel.count > 0
                                        spacing: 16

                                        ColumnLayout {
                                            visible: backend.searchAlbumsModel.count > 0
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            spacing: 6

                                            Label {
                                                text: qsTr("Albums")
                                                font.pixelSize: 12
                                                font.bold: true
                                                color: win.mutedColor
                                            }

                                            ListView {
                                                id: srAlbumsList
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 62
                                                orientation: ListView.Horizontal
                                                boundsBehavior: Flickable.StopAtBounds
                                                spacing: 10
                                                clip: true
                                                model: backend.searchAlbumsModel

                                                SmoothWheelScroll {
                                                    flickable: srAlbumsList
                                                    orientation: Qt.Horizontal
                                                    stepSize: 240
                                                    duration: 165
                                                    reducedMotion: backend.reducedMotion
                                                }
                                                delegate: Rectangle {
                                                    id: srAlbum
                                                    required property string title
                                                    required property string artist
                                                    required property string artworkUrl
                                                    required property string artworkAccent

                                                    width: 214
                                                    height: 58
                                                    radius: 8
                                                    color: win.surfaceColor
                                                    border.color: win.borderColor

                                                    MouseArea {
                                                        anchors.fill: parent
                                                        cursorShape: Qt.PointingHandCursor
                                                        onClicked: {
                                                            backend.clearSearch()
                                                            win.currentView = 1
                                                            backend.openAlbum(srAlbum.title, srAlbum.artist)
                                                        }
                                                    }

                                                    RowLayout {
                                                        anchors.fill: parent
                                                        anchors.margins: 6
                                                        spacing: 8

                                                        CoverArt {
                                                            Layout.preferredWidth: 44
                                                            Layout.preferredHeight: 44
                                                            artworkUrl: srAlbum.artworkUrl
                                                            accentColor: srAlbum.artworkAccent
                                                            fallbackAccent: win.appAccent
                                                            decodeSize: 96
                                                        }
                                                        ColumnLayout {
                                                            Layout.fillWidth: true
                                                            spacing: 2
                                                            Label {
                                                                Layout.fillWidth: true
                                                                text: srAlbum.title
                                                                font.pixelSize: 12
                                                                font.bold: true
                                                                color: win.appForeground
                                                                elide: Text.ElideRight
                                                            }
                                                            Label {
                                                                Layout.fillWidth: true
                                                                text: srAlbum.artist
                                                                font.pixelSize: 11
                                                                color: win.mutedColor
                                                                elide: Text.ElideRight
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        ColumnLayout {
                                            visible: backend.searchArtistsModel.count > 0
                                            Layout.fillWidth: backend.searchAlbumsModel.count === 0
                                            Layout.minimumWidth: 0
                                            Layout.preferredWidth: backend.searchAlbumsModel.count > 0
                                                                   ? Math.min(280, Math.round(searchResultsCol.width * 0.35))
                                                                   : 280
                                            spacing: 6

                                            Label {
                                                text: qsTr("Artists")
                                                font.pixelSize: 12
                                                font.bold: true
                                                color: win.mutedColor
                                            }

                                            ListView {
                                                id: srArtistsList
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 62
                                                orientation: ListView.Horizontal
                                                boundsBehavior: Flickable.StopAtBounds
                                                spacing: 8
                                                clip: true
                                                model: backend.searchArtistsModel

                                                SmoothWheelScroll {
                                                    flickable: srArtistsList
                                                    orientation: Qt.Horizontal
                                                    stepSize: 220
                                                    duration: 165
                                                    reducedMotion: backend.reducedMotion
                                                }
                                                delegate: SleekButton {
                                                    id: srArtist
                                                    required property string name
                                                    variant: "pill"
                                                    text: srArtist.name
                                                    implicitHeight: 30
                                                    fontSize: 12
                                                    accentColor: win.appAccent
                                                    accentForeground: win.appAccentForeground
                                                    foregroundColor: win.appForeground
                                                    mutedColor: win.mutedColor
                                                    reducedMotion: backend.reducedMotion
                                                    onClicked: {
                                                        backend.clearSearch()
                                                        win.currentView = 2
                                                        backend.openArtist(srArtist.name)
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    Label {
                                        text: qsTr("Songs")
                                        font.pixelSize: 12
                                        font.bold: true
                                        color: win.mutedColor
                                    }

                                    TrackListView {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        model: backend.searchTracksModel
                                        currentTrackId: backend.currentTrackId
                                        isPlaying: backend.playing
                                        appLight: win.appLight
                                        appAccent: win.appAccent
                                        appAccentForeground: win.appAccentForeground
                                        appForeground: win.appForeground
                                        panelColor: win.panelColor
                                        borderColor: win.borderColor
                                        mutedColor: win.mutedColor
                                        selectionColor: win.selectionColor
                                        emptyText: qsTr("No matching tracks found")
                                        onPlayRequested: trackId => backend.playTrack(trackId)
                                        onFavoriteToggled: trackId => backend.toggleFavorite(trackId)
                                        onPlaylistPickerRequested: trackId => win.openPlaylistPicker(trackId)
                                        onBulkPlaylistPickerRequested: ids => win.openBulkPlaylistPicker(ids)
                                        onEnqueueRequested: trackId => backend.enqueueTrack(trackId, false)
                                        onInfoRequested: trackId => trackInfoDialog.openForTrack(trackId)
                                        onContextMenuRequested: (ids, tid, t, a, alb, fav, inPl, plId) =>
                                            trackContextMenu.openForTracks(ids, tid, t, a, alb, fav, inPl, plId)
                                        onTrackDragStart: (ids, label, sx, sy, plReorder) => win.startTrackDrag(ids, label, sx, sy, plReorder)
                                        onTrackDragMove: (sx, sy) => win.moveDrag(sx, sy)
                                        onTrackDragEnd: win.endDrag()
                                    }
                                }
                            }

                            // Page 2: All songs + Smart views + Sorting
                            Item {
                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 20
                                    anchors.rightMargin: 20
                                    anchors.topMargin: 12
                                    anchors.bottomMargin: 8
                                    spacing: 10

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8

                                        Flow {
                                            Layout.fillWidth: true
                                            Layout.alignment: Qt.AlignVCenter
                                            spacing: 5

                                            Repeater {
                                                model: [
                                                    { id: "all", label: qsTr("All") },
                                                    { id: "recent", label: qsTr("Recently played") },
                                                    { id: "most_played", label: qsTr("Most played") },
                                                    { id: "added", label: qsTr("Recently added") },
                                                    { id: "duplicates", label: qsTr("Duplicates") }
                                                ]
                                                delegate: SleekButton {
                                                    required property var modelData
                                                    variant: "pill"
                                                    text: modelData.label
                                                    active: backend.smartFilter === modelData.id
                                                    implicitHeight: 28
                                                    fontSize: 11
                                                    horizontalPadding: 11
                                                    accentColor: win.appAccent
                                                    accentForeground: win.appAccentForeground
                                                    foregroundColor: win.appForeground
                                                    mutedColor: win.mutedColor
                                                    reducedMotion: backend.reducedMotion
                                                    onClicked: backend.setSmartFilter(modelData.id)
                                                }
                                            }

                                            SleekButton {
                                                visible: backend.genreFilter !== ""
                                                variant: "pill"
                                                active: true
                                                iconName: "close"
                                                iconSize: 11
                                                text: qsTr("Genre tag: %1").arg(backend.genreFilter)
                                                implicitHeight: 28
                                                fontSize: 11
                                                horizontalPadding: 10
                                                accentColor: win.appAccent
                                                accentForeground: win.appAccentForeground
                                                foregroundColor: win.appForeground
                                                mutedColor: win.mutedColor
                                                reducedMotion: backend.reducedMotion
                                                onClicked: backend.setGenreFilter("")
                                            }
                                            SleekButton {
                                                visible: backend.activeSourceId > 0
                                                variant: "pill"
                                                active: true
                                                iconName: "close"
                                                iconSize: 11
                                                text: backend.activeSourceName
                                                implicitHeight: 28
                                                fontSize: 11
                                                horizontalPadding: 10
                                                accentColor: win.appAccent
                                                accentForeground: win.appAccentForeground
                                                foregroundColor: win.appForeground
                                                mutedColor: win.mutedColor
                                                reducedMotion: backend.reducedMotion
                                                onClicked: backend.closeSourceFolder()
                                            }
                                        }

                                        Label {
                                            text: qsTr("%Ln tracks", "", backend.tracksModel.count)
                                            font.pixelSize: 11
                                            color: win.mutedColor
                                        }

                                        ComboBox {
                                            id: sortCombo
                                            visible: backend.smartFilter === "all"
                                            Layout.preferredWidth: win.compactLayout ? 124 : 144
                                            implicitHeight: 30
                                            readonly property var keys: ["title", "artist", "album", "year", "duration", "added", "plays"]
                                            model: [
                                                qsTr("Sort: Title"),
                                                qsTr("Sort: Artist"),
                                                qsTr("Sort: Album"),
                                                qsTr("Sort: Year"),
                                                qsTr("Sort: Time"),
                                                qsTr("Sort: Added"),
                                                qsTr("Sort: Plays")
                                            ]
                                            currentIndex: Math.max(0, keys.indexOf(backend.trackSortBy))
                                            focusPolicy: Qt.NoFocus
                                            Material.roundedScale: Material.SmallScale
                                            onActivated: index => backend.setTrackSort(keys[index], backend.trackSortAscending)
                                        }

                                        SleekIconButton {
                                            id: sortDirBtn
                                            visible: backend.smartFilter === "all"
                                            Layout.preferredWidth: 28
                                            Layout.preferredHeight: 28
                                            iconName: backend.trackSortAscending ? "arrow-up" : "arrow-down"
                                            iconSize: 14
                                            tooltipText: qsTr("Toggle sort direction")
                                            accentColor: win.appAccent
                                            foregroundColor: win.appAccent
                                            mutedColor: win.mutedColor
                                            reducedMotion: backend.reducedMotion
                                            onClicked: backend.setTrackSort(backend.trackSortBy, !backend.trackSortAscending)
                                        }
                                    }

                                    TrackListView {
                                        objectName: "allSongsList"
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        model: backend.tracksModel
                                        sortEnabled: backend.smartFilter === "all"
                                        sortBy: backend.trackSortBy
                                        sortAscending: backend.trackSortAscending
                                        currentTrackId: backend.currentTrackId
                                        isPlaying: backend.playing
                                        appLight: win.appLight
                                        appAccent: win.appAccent
                                        appAccentForeground: win.appAccentForeground
                                        appForeground: win.appForeground
                                        panelColor: win.panelColor
                                        borderColor: win.borderColor
                                        mutedColor: win.mutedColor
                                        selectionColor: win.selectionColor
                                        emptyText: backend.smartFilter === "duplicates"
                                                   ? qsTr("No duplicate tracks found")
                                                   : qsTr("No tracks in this view yet")
                                        onPlayRequested: trackId => backend.playLibraryTrack(trackId)
                                        onFavoriteToggled: trackId => backend.toggleFavorite(trackId)
                                        onPlaylistPickerRequested: trackId => win.openPlaylistPicker(trackId)
                                        onBulkPlaylistPickerRequested: ids => win.openBulkPlaylistPicker(ids)
                                        onEnqueueRequested: trackId => backend.enqueueTrack(trackId, false)
                                        onInfoRequested: trackId => trackInfoDialog.openForTrack(trackId)
                                        onSortRequested: col => backend.toggleTrackSort(col)
                                        onContextMenuRequested: (ids, tid, t, a, alb, fav, inPl, plId) =>
                                            trackContextMenu.openForTracks(ids, tid, t, a, alb, fav, inPl, plId)
                                        onTrackDragStart: (ids, label, sx, sy, plReorder) => win.startTrackDrag(ids, label, sx, sy, plReorder)
                                        onTrackDragMove: (sx, sy) => win.moveDrag(sx, sy)
                                        onTrackDragEnd: win.endDrag()
                                    }
                                }
                            }

                            // Page 3: Albums grid (hover play overlay) + Album detail (gradient hero)
                            Item {
                                StackLayout {
                                    anchors.fill: parent
                                    currentIndex: backend.selectedAlbumTitle === "" ? 0 : 1

                                    // Albums grid
                                    Item {
                                        SleekButton {
                                            id: findAlbumSplits
                                            objectName: "findAlbumSplits"
                                            anchors.top: parent.top
                                            anchors.right: parent.right
                                            anchors.topMargin: 10
                                            anchors.rightMargin: win.compactLayout ? 14 : 20
                                            text: qsTr("Find split albums")
                                            implicitHeight: 34
                                            accentColor: win.appAccent
                                            accentForeground: win.appAccentForeground
                                            foregroundColor: win.appForeground
                                            mutedColor: win.mutedColor
                                            reducedMotion: backend.reducedMotion
                                            onClicked: {
                                                albumSuggestionsDialog.completionNotice = ""
                                                albumSuggestionsDialog.open()
                                                backend.findAlbumGroupingSuggestions()
                                            }
                                        }
                                        GridView {
                                            id: albumGrid
                                            objectName: "albumGrid"
                                            readonly property int columns: Math.max(2, Math.floor(width / 196))
                                            anchors.fill: parent
                                            anchors.margins: win.compactLayout ? 14 : 20
                                            anchors.topMargin: 52
                                            clip: true
                                            cacheBuffer: 640
                                            boundsBehavior: Flickable.StopAtBounds
                                            cellWidth: Math.floor(width / columns)
                                            cellHeight: Math.round(cellWidth * 1.24)
                                            model: backend.albumsModel
                                            ScrollBar.vertical: LibraryScrollBar {
                                                objectName: "albumScrollBar"
                                                flickable: albumGrid
                                                foregroundColor: win.mutedColor
                                                accentColor: win.appAccent
                                                reducedMotion: backend.reducedMotion
                                                wheelHandler: albumWheel
                                            }

                                            SmoothWheelScroll {
                                                id: albumWheel
                                                flickable: albumGrid
                                                stepSize: 240
                                                duration: 165
                                                reducedMotion: backend.reducedMotion
                                            }

                                            delegate: Item {
                                                id: albumCard
                                                required property string title
                                                required property string artist
                                                required property int trackCount
                                                required property int totalDurationSeconds
                                                required property string artworkUrl
                                                required property string artworkAccent

                                                width: albumGrid.cellWidth
                                                height: albumGrid.cellHeight

                                                Rectangle {
                                                    anchors.fill: parent
                                                    anchors.margins: 7
                                                    radius: 10
                                                    color: cardHover.hovered ? win.surfaceColor : win.cardColor
                                                    border.color: cardHover.hovered ? Qt.alpha(win.appAccent, 0.35) : Qt.alpha(win.borderColor, 0.6)
                                                    border.width: 1

                                                    Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 140 } }
                                                    Behavior on border.color { ColorAnimation { duration: backend.reducedMotion ? 0 : 140 } }

                                                    HoverHandler { id: cardHover }

                                                    MouseArea {
                                                        anchors.fill: parent
                                                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                                                        cursorShape: Qt.PointingHandCursor
                                                        onClicked: mouse => {
                                                            if (mouse.button === Qt.RightButton) {
                                                                albumContextMenu.albumTitle = albumCard.title
                                                                albumContextMenu.albumArtist = albumCard.artist
                                                                albumContextMenu.popup()
                                                            } else {
                                                                backend.openAlbum(albumCard.title, albumCard.artist)
                                                            }
                                                        }
                                                    }

                                                    ColumnLayout {
                                                        anchors.fill: parent
                                                        anchors.margins: 10
                                                        spacing: 7

                                                        Item {
                                                            Layout.fillWidth: true
                                                            Layout.preferredHeight: Math.max(120, albumGrid.cellWidth - 34)

                                                            CoverArt {
                                                                anchors.fill: parent
                                                                artworkUrl: albumCard.artworkUrl
                                                                accentColor: albumCard.artworkAccent
                                                                fallbackAccent: win.appAccent
                                                                cornerRadius: 8
                                                                glyphSize: 38
                                                                decodeSize: 320
                                                            }

                                                            // Spotify-style hover-revealed circular Play overlay button
                                                            Rectangle {
                                                                id: cardPlayFab
                                                                width: 42
                                                                height: 42
                                                                radius: 21
                                                                anchors.right: parent.right
                                                                anchors.bottom: parent.bottom
                                                                anchors.rightMargin: 8
                                                                anchors.bottomMargin: cardHover.hovered ? 8 : 2
                                                                opacity: cardHover.hovered ? 1.0 : 0.0
                                                                visible: opacity > 0.01
                                                                color: win.appAccent
                                                                border.color: Qt.alpha(win.appBackground, 0.45)
                                                                border.width: 1

                                                                Behavior on opacity { NumberAnimation { duration: backend.reducedMotion ? 0 : 140 } }
                                                                Behavior on anchors.bottomMargin { NumberAnimation { duration: backend.reducedMotion ? 0 : 140 } }

                                                                Icon {
                                                                    anchors.centerIn: parent
                                                                    anchors.horizontalCenterOffset: 1
                                                                    name: "play"
                                                                    size: 16
                                                                    color: win.appAccentForeground
                                                                }

                                                                MouseArea {
                                                                    anchors.fill: parent
                                                                    cursorShape: Qt.PointingHandCursor
                                                                    onClicked: mouse => {
                                                                        mouse.accepted = true
                                                                        backend.playAlbum(albumCard.title, albumCard.artist)
                                                                    }
                                                                }
                                                            }
                                                        }

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: albumCard.title
                                                            font.pixelSize: 13
                                                            font.bold: true
                                                            color: win.appForeground
                                                            elide: Text.ElideRight
                                                        }

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: albumCard.artist
                                                            font.pixelSize: 11
                                                            color: win.mutedColor
                                                            elide: Text.ElideRight
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    // Album detail with gradient Hero Header
                                    Item {
                                        ColumnLayout {
                                            anchors.fill: parent
                                            anchors.margins: 20
                                            spacing: 14

                                            Rectangle {
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 176
                                                radius: 12
                                                border.color: win.borderColor
                                                border.width: 1
                                                gradient: Gradient {
                                                    orientation: Gradient.Vertical
                                                    GradientStop {
                                                        position: 0.0
                                                        color: Qt.alpha(backend.selectedAlbumAccent !== "" ? backend.selectedAlbumAccent : win.appAccent, win.appLight ? 0.22 : 0.30)
                                                    }
                                                    GradientStop {
                                                        position: 1.0
                                                        color: win.panelColor
                                                    }
                                                }

                                                RowLayout {
                                                    anchors.fill: parent
                                                    anchors.margins: 16
                                                    spacing: 18

                                                    CoverArt {
                                                        Layout.preferredWidth: win.compactLayout ? 112 : 142
                                                        Layout.preferredHeight: win.compactLayout ? 112 : 142
                                                        artworkUrl: backend.selectedAlbumArtworkUrl
                                                        accentColor: backend.selectedAlbumAccent
                                                        fallbackAccent: win.appAccent
                                                        cornerRadius: 10
                                                        glyphSize: 42
                                                        decodeSize: 320
                                                    }

                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 5

                                                        SleekButton {
                                                            variant: "ghost"
                                                            iconName: "back"
                                                            iconSize: 13
                                                            text: qsTr("All albums")
                                                            implicitHeight: 26
                                                            horizontalPadding: 6
                                                            fontSize: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.closeAlbum()
                                                        }

                                                        Label {
                                                            text: qsTr("ALBUM")
                                                            font.pixelSize: 10
                                                            font.bold: true
                                                            font.letterSpacing: 1.2
                                                            color: win.mutedColor
                                                        }

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: backend.selectedAlbumTitle
                                                            font.pixelSize: win.compactLayout ? 20 : 26
                                                            font.bold: true
                                                            color: win.appForeground
                                                            elide: Text.ElideRight
                                                        }

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: backend.selectedAlbumArtist + " · " + qsTr("%Ln tracks", "", backend.detailTracksModel.count)
                                                            font.pixelSize: 13
                                                            color: win.mutedColor
                                                            elide: Text.ElideRight
                                                        }
                                                    }

                                                    ColumnLayout {
                                                        Layout.alignment: Qt.AlignBottom
                                                        spacing: 6

                                                        SleekButton {
                                                            id: playAlbumBtn
                                                            variant: "primary"
                                                            iconName: "play"
                                                            iconSize: 13
                                                            text: qsTr("Play album")
                                                            implicitHeight: 34
                                                            cornerRadius: 17
                                                            fontSize: 12
                                                            horizontalPadding: 14
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.playAlbum(backend.selectedAlbumTitle, backend.selectedAlbumArtist)
                                                        }

                                                        SleekButton {
                                                            Layout.fillWidth: true
                                                            variant: "subtle"
                                                            text: qsTr("Set cover")
                                                            implicitHeight: 28
                                                            cornerRadius: 14
                                                            fontSize: 11
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.chooseAlbumCover(backend.selectedAlbumTitle, backend.selectedAlbumArtist)
                                                        }
                                                    }
                                                }
                                            }

                                            TrackListView {
                                                Layout.fillWidth: true
                                                Layout.fillHeight: true
                                                model: backend.detailTracksModel
                                                showAlbumColumn: false
                                                currentTrackId: backend.currentTrackId
                                                isPlaying: backend.playing
                                                appLight: win.appLight
                                                appAccent: win.appAccent
                                                appAccentForeground: win.appAccentForeground
                                                appForeground: win.appForeground
                                                panelColor: win.panelColor
                                                borderColor: win.borderColor
                                                mutedColor: win.mutedColor
                                                selectionColor: win.selectionColor
                                                onPlayRequested: trackId => backend.playDetailTrack(trackId)
                                                onFavoriteToggled: trackId => backend.toggleFavorite(trackId)
                                                onPlaylistPickerRequested: trackId => win.openPlaylistPicker(trackId)
                                                onBulkPlaylistPickerRequested: ids => win.openBulkPlaylistPicker(ids)
                                                onEnqueueRequested: trackId => backend.enqueueTrack(trackId, false)
                                                onInfoRequested: trackId => trackInfoDialog.openForTrack(trackId)
                                                onContextMenuRequested: (ids, tid, t, a, alb, fav, inPl, plId) =>
                                                    trackContextMenu.openForTracks(ids, tid, t, a, alb, fav, inPl, plId)
                                                onTrackDragStart: (ids, label, sx, sy, plReorder) => win.startTrackDrag(ids, label, sx, sy, plReorder)
                                                onTrackDragMove: (sx, sy) => win.moveDrag(sx, sy)
                                                onTrackDragEnd: win.endDrag()
                                            }
                                        }
                                    }
                                }
                            }

                            // Page 4: Artists grid + Artist detail (gradient hero)
                            Item {
                                StackLayout {
                                    anchors.fill: parent
                                    currentIndex: backend.selectedArtistName === "" ? 0 : 1

                                    // Artists grid
                                    Item {
                                        GridView {
                                            id: artistGrid
                                            objectName: "artistGrid"
                                            readonly property int columns: Math.max(2, Math.floor(width / 188))
                                            anchors.fill: parent
                                            anchors.margins: win.compactLayout ? 14 : 20
                                            clip: true
                                            cacheBuffer: 640
                                            boundsBehavior: Flickable.StopAtBounds
                                            cellWidth: Math.floor(width / columns)
                                            cellHeight: 160
                                            model: backend.artistsModel
                                            ScrollBar.vertical: LibraryScrollBar {
                                                objectName: "artistScrollBar"
                                                flickable: artistGrid
                                                foregroundColor: win.mutedColor
                                                accentColor: win.appAccent
                                                reducedMotion: backend.reducedMotion
                                                wheelHandler: artistWheel
                                            }

                                            SmoothWheelScroll {
                                                id: artistWheel
                                                flickable: artistGrid
                                                stepSize: 240
                                                duration: 165
                                                reducedMotion: backend.reducedMotion
                                            }

                                            delegate: Item {
                                                id: artistCard
                                                required property string name
                                                required property int albumCount
                                                required property int trackCount

                                                width: artistGrid.cellWidth
                                                height: artistGrid.cellHeight

                                                Rectangle {
                                                    anchors.fill: parent
                                                    anchors.margins: 7
                                                    radius: 10
                                                    color: artistHover.hovered ? win.surfaceColor : win.cardColor
                                                    border.color: artistHover.hovered ? Qt.alpha(win.appAccent, 0.35) : Qt.alpha(win.borderColor, 0.6)
                                                    border.width: 1

                                                    Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 140 } }
                                                    Behavior on border.color { ColorAnimation { duration: backend.reducedMotion ? 0 : 140 } }

                                                    HoverHandler { id: artistHover }

                                                    MouseArea {
                                                        anchors.fill: parent
                                                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                                                        cursorShape: Qt.PointingHandCursor
                                                        onClicked: mouse => {
                                                            if (mouse.button === Qt.RightButton) {
                                                                artistContextMenu.artistName = artistCard.name
                                                                artistContextMenu.popup()
                                                            } else {
                                                                backend.openArtist(artistCard.name)
                                                            }
                                                        }
                                                    }

                                                    ColumnLayout {
                                                        anchors.fill: parent
                                                        anchors.margins: 14
                                                        spacing: 7

                                                        Rectangle {
                                                            Layout.preferredWidth: 58
                                                            Layout.preferredHeight: 58
                                                            radius: 29
                                                            color: Qt.alpha(win.appAccent, 0.16)
                                                            border.color: Qt.alpha(win.appAccent, 0.45)

                                                            Label {
                                                                anchors.centerIn: parent
                                                                text: artistCard.name.length > 0 ? artistCard.name.charAt(0).toUpperCase() : "A"
                                                                font.pixelSize: 22
                                                                font.bold: true
                                                                color: win.appAccent
                                                            }
                                                        }

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: artistCard.name
                                                            font.pixelSize: 13
                                                            font.bold: true
                                                            color: win.appForeground
                                                            elide: Text.ElideRight
                                                        }

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: qsTr("%Ln tracks", "", artistCard.trackCount)
                                                            font.pixelSize: 11
                                                            color: win.mutedColor
                                                            elide: Text.ElideRight
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    // Artist detail hero
                                    Item {
                                        ColumnLayout {
                                            anchors.fill: parent
                                            anchors.margins: 20
                                            spacing: 14

                                            Rectangle {
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 140
                                                radius: 12
                                                border.color: win.borderColor
                                                border.width: 1
                                                gradient: Gradient {
                                                    GradientStop { position: 0.0; color: Qt.alpha(win.appAccent, win.appLight ? 0.18 : 0.25) }
                                                    GradientStop { position: 1.0; color: win.panelColor }
                                                }

                                                RowLayout {
                                                    anchors.fill: parent
                                                    anchors.margins: 16
                                                    spacing: 16

                                                    Rectangle {
                                                        Layout.preferredWidth: 96
                                                        Layout.preferredHeight: 96
                                                        radius: 48
                                                        color: Qt.alpha(win.appAccent, 0.20)
                                                        border.color: Qt.alpha(win.appAccent, 0.55)
                                                        border.width: 2

                                                        Label {
                                                            anchors.centerIn: parent
                                                            text: backend.selectedArtistName.length > 0 ? backend.selectedArtistName.charAt(0).toUpperCase() : "A"
                                                            font.pixelSize: 36
                                                            font.bold: true
                                                            color: win.appAccent
                                                        }
                                                    }

                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 4

                                                        SleekButton {
                                                            variant: "ghost"
                                                            iconName: "back"
                                                            iconSize: 13
                                                            text: qsTr("All artists")
                                                            implicitHeight: 26
                                                            horizontalPadding: 6
                                                            fontSize: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.closeArtist()
                                                        }

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: backend.selectedArtistName
                                                            font.pixelSize: win.compactLayout ? 20 : 26
                                                            font.bold: true
                                                            color: win.appForeground
                                                            elide: Text.ElideRight
                                                        }

                                                        Label {
                                                            text: qsTr("%Ln tracks", "", backend.detailTracksModel.count)
                                                            font.pixelSize: 12
                                                            color: win.mutedColor
                                                        }
                                                    }

                                                    SleekButton {
                                                        id: playArtistBtn
                                                        Layout.alignment: Qt.AlignBottom
                                                        variant: "primary"
                                                        iconName: "play"
                                                        iconSize: 13
                                                        text: qsTr("Play artist")
                                                        implicitHeight: 34
                                                        cornerRadius: 17
                                                        fontSize: 12
                                                        horizontalPadding: 14
                                                        accentColor: win.appAccent
                                                        accentForeground: win.appAccentForeground
                                                        foregroundColor: win.appForeground
                                                        mutedColor: win.mutedColor
                                                        reducedMotion: backend.reducedMotion
                                                        onClicked: backend.playArtist(backend.selectedArtistName)
                                                    }
                                                }
                                            }

                                            TrackListView {
                                                Layout.fillWidth: true
                                                Layout.fillHeight: true
                                                model: backend.detailTracksModel
                                                currentTrackId: backend.currentTrackId
                                                isPlaying: backend.playing
                                                appLight: win.appLight
                                                appAccent: win.appAccent
                                                appAccentForeground: win.appAccentForeground
                                                appForeground: win.appForeground
                                                panelColor: win.panelColor
                                                borderColor: win.borderColor
                                                mutedColor: win.mutedColor
                                                selectionColor: win.selectionColor
                                                onPlayRequested: trackId => backend.playDetailTrack(trackId)
                                                onFavoriteToggled: trackId => backend.toggleFavorite(trackId)
                                                onPlaylistPickerRequested: trackId => win.openPlaylistPicker(trackId)
                                                onBulkPlaylistPickerRequested: ids => win.openBulkPlaylistPicker(ids)
                                                onEnqueueRequested: trackId => backend.enqueueTrack(trackId, false)
                                                onInfoRequested: trackId => trackInfoDialog.openForTrack(trackId)
                                                onContextMenuRequested: (ids, tid, t, a, alb, fav, inPl, plId) =>
                                                    trackContextMenu.openForTracks(ids, tid, t, a, alb, fav, inPl, plId)
                                                onTrackDragStart: (ids, label, sx, sy, plReorder) => win.startTrackDrag(ids, label, sx, sy, plReorder)
                                                onTrackDragMove: (sx, sy) => win.moveDrag(sx, sy)
                                                onTrackDragEnd: win.endDrag()
                                            }
                                        }
                                    }
                                }
                            }

                            // Page 5: Favorites
                            Item {
                                TrackListView {
                                    objectName: "favoritesTrackList"
                                    anchors.fill: parent
                                    anchors.margins: 20
                                    model: backend.favoritesModel
                                    sortEnabled: true
                                    sortBy: backend.trackSortBy
                                    sortAscending: backend.trackSortAscending
                                    currentTrackId: backend.currentTrackId
                                    isPlaying: backend.playing
                                    appLight: win.appLight
                                    appAccent: win.appAccent
                                    appAccentForeground: win.appAccentForeground
                                    appForeground: win.appForeground
                                    panelColor: win.panelColor
                                    borderColor: win.borderColor
                                    mutedColor: win.mutedColor
                                    selectionColor: win.selectionColor
                                    emptyText: qsTr("Click the heart icon on any song to collect your favorites here")
                                    onPlayRequested: trackId => backend.playFavoriteTrack(trackId)
                                    onFavoriteToggled: trackId => backend.toggleFavorite(trackId)
                                    onPlaylistPickerRequested: trackId => win.openPlaylistPicker(trackId)
                                    onBulkPlaylistPickerRequested: ids => win.openBulkPlaylistPicker(ids)
                                    onEnqueueRequested: trackId => backend.enqueueTrack(trackId, false)
                                    onInfoRequested: trackId => trackInfoDialog.openForTrack(trackId)
                                    onSortRequested: col => backend.toggleTrackSort(col)
                                    onContextMenuRequested: (ids, tid, t, a, alb, fav, inPl, plId) =>
                                        trackContextMenu.openForTracks(ids, tid, t, a, alb, fav, inPl, plId)
                                    onTrackDragStart: (ids, label, sx, sy, plReorder) => win.startTrackDrag(ids, label, sx, sy, plReorder)
                                    onTrackDragMove: (sx, sy) => win.moveDrag(sx, sy)
                                    onTrackDragEnd: win.endDrag()
                                }
                            }

                            // Page 6: Playlists (with 2x2 cover collages, rename, M3U import/export, gradient hero)
                            Item {
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.margins: 20
                                    spacing: 20

                                    // Left playlist list (responsive width)
                                    ColumnLayout {
                                        Layout.fillWidth: false
                                        Layout.minimumWidth: 190
                                        Layout.preferredWidth: Math.max(196, Math.min(256, Math.round(parent.width * 0.28)))
                                        Layout.maximumWidth: 264
                                        Layout.fillHeight: true
                                        spacing: 10

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 6

                                            SleekButton {
                                                id: newPlaylistBtn
                                                Layout.fillWidth: true
                                                variant: "primary"
                                                text: qsTr("+ New playlist")
                                                implicitHeight: 32
                                                fontSize: 12
                                                accentColor: win.appAccent
                                                accentForeground: win.appAccentForeground
                                                foregroundColor: win.appForeground
                                                mutedColor: win.mutedColor
                                                reducedMotion: backend.reducedMotion
                                                onClicked: newPlaylistDialog.open()
                                            }

                                            SleekButton {
                                                variant: "subtle"
                                                text: qsTr("Import")
                                                tooltipText: qsTr("Import M3U/M3U8 playlist")
                                                implicitHeight: 32
                                                fontSize: 12
                                                accentColor: win.appAccent
                                                accentForeground: win.appAccentForeground
                                                foregroundColor: win.appForeground
                                                mutedColor: win.mutedColor
                                                reducedMotion: backend.reducedMotion
                                                onClicked: backend.chooseImportPlaylist()
                                            }
                                        }

                                        ListView {
                                            id: playlistsList
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            clip: true
                                            boundsBehavior: Flickable.StopAtBounds
                                            spacing: 4
                                            model: backend.playlistsModel

                                            SmoothWheelScroll {
                                                flickable: playlistsList
                                                stepSize: 200
                                                duration: 165
                                                reducedMotion: backend.reducedMotion
                                            }
                                            delegate: Rectangle {
                                                id: plItem
                                                required property var playlistId
                                                required property string name
                                                required property int trackCount
                                                required property string cover0
                                                required property string cover1
                                                required property string cover2
                                                required property string cover3
                                                readonly property bool selected: playlistId === backend.selectedPlaylistId
                                                readonly property var coverList: [cover0, cover1, cover2, cover3].filter(c => c !== "")

                                                width: ListView.view.width
                                                height: 54
                                                radius: 8
                                                color: selected ? Qt.alpha(win.appAccent, win.appLight ? 0.14 : 0.16)
                                                                : (plHover.hovered ? Qt.alpha(win.selectionColor, 0.5) : "transparent")

                                                HoverHandler { id: plHover }

                                                RowLayout {
                                                    anchors.fill: parent
                                                    anchors.leftMargin: 8
                                                    anchors.rightMargin: 4
                                                    spacing: 8

                                                    PlaylistCollage {
                                                        Layout.preferredWidth: 38
                                                        Layout.preferredHeight: 38
                                                        covers: plItem.coverList
                                                        appAccent: win.appAccent
                                                    }

                                                    Item {
                                                        Layout.fillWidth: true
                                                        Layout.fillHeight: true

                                                        MouseArea {
                                                            anchors.fill: parent
                                                            cursorShape: Qt.PointingHandCursor
                                                            onClicked: backend.selectPlaylist(plItem.playlistId)
                                                        }

                                                        ColumnLayout {
                                                            anchors.fill: parent
                                                            spacing: 1

                                                            Label {
                                                                Layout.fillWidth: true
                                                                text: plItem.name
                                                                font.pixelSize: 13
                                                                font.bold: plItem.selected
                                                                color: plItem.selected ? win.appAccent : win.appForeground
                                                                elide: Text.ElideRight
                                                            }
                                                            Label {
                                                                Layout.fillWidth: true
                                                                text: qsTr("%Ln tracks", "", plItem.trackCount)
                                                                font.pixelSize: 10
                                                                color: win.mutedColor
                                                            }
                                                        }
                                                    }

                                                    SleekIconButton {
                                                        Layout.preferredWidth: 26
                                                        Layout.preferredHeight: 26
                                                        iconName: "edit"
                                                        iconSize: 13
                                                        tooltipText: qsTr("Rename playlist")
                                                        accentColor: win.appAccent
                                                        foregroundColor: win.appForeground
                                                        mutedColor: win.mutedColor
                                                        reducedMotion: backend.reducedMotion
                                                        onClicked: {
                                                            win.renamePlaylistId = plItem.playlistId
                                                            win.renamePlaylistInitial = plItem.name
                                                            renamePlaylistDialog.open()
                                                        }
                                                    }

                                                    SleekIconButton {
                                                        Layout.preferredWidth: 26
                                                        Layout.preferredHeight: 26
                                                        iconName: "close"
                                                        iconSize: 13
                                                        tooltipText: qsTr("Delete playlist")
                                                        accentColor: win.appAccent
                                                        foregroundColor: win.appForeground
                                                        mutedColor: win.mutedColor
                                                        reducedMotion: backend.reducedMotion
                                                        onClicked: backend.deletePlaylist(plItem.playlistId)
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    // Right playlist detail
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        spacing: 14

                                        Rectangle {
                                            visible: backend.selectedPlaylistId > 0
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 136
                                            radius: 12
                                            border.color: win.borderColor
                                            border.width: 1
                                            gradient: Gradient {
                                                GradientStop { position: 0.0; color: Qt.alpha(win.appAccent, win.appLight ? 0.16 : 0.22) }
                                                GradientStop { position: 1.0; color: win.panelColor }
                                            }

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.margins: 16
                                                spacing: 16

                                                PlaylistCollage {
                                                    Layout.preferredWidth: 102
                                                    Layout.preferredHeight: 102
                                                    covers: backend.selectedPlaylistCovers
                                                    appAccent: win.appAccent
                                                    cornerRadius: 8
                                                }

                                                ColumnLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 4

                                                    Label {
                                                        text: qsTr("PLAYLIST")
                                                        font.pixelSize: 10
                                                        font.bold: true
                                                        font.letterSpacing: 1.2
                                                        color: win.mutedColor
                                                    }
                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: backend.selectedPlaylistName
                                                        font.pixelSize: 24
                                                        font.bold: true
                                                        color: win.appForeground
                                                        elide: Text.ElideRight
                                                    }
                                                    Label {
                                                        text: qsTr("%Ln tracks", "", backend.playlistTracksModel.count)
                                                        font.pixelSize: 12
                                                        color: win.mutedColor
                                                    }
                                                }

                                                SleekButton {
                                                    Layout.alignment: Qt.AlignBottom
                                                    variant: "subtle"
                                                    text: qsTr("Export M3U8")
                                                    enabled: backend.playlistTracksModel.count > 0
                                                    implicitHeight: 32
                                                    cornerRadius: 16
                                                    fontSize: 12
                                                    accentColor: win.appAccent
                                                    accentForeground: win.appAccentForeground
                                                    foregroundColor: win.appForeground
                                                    mutedColor: win.mutedColor
                                                    reducedMotion: backend.reducedMotion
                                                    onClicked: backend.chooseExportPlaylist(backend.selectedPlaylistId)
                                                }

                                                SleekButton {
                                                    id: playPlaylistBtn
                                                    Layout.alignment: Qt.AlignBottom
                                                    variant: "primary"
                                                    iconName: "play"
                                                    iconSize: 13
                                                    text: qsTr("Play playlist")
                                                    enabled: backend.playlistTracksModel.count > 0
                                                    implicitHeight: 34
                                                    cornerRadius: 17
                                                    fontSize: 12
                                                    horizontalPadding: 14
                                                    accentColor: win.appAccent
                                                    accentForeground: win.appAccentForeground
                                                    foregroundColor: win.appForeground
                                                    mutedColor: win.mutedColor
                                                    reducedMotion: backend.reducedMotion
                                                    onClicked: backend.playPlaylist(backend.selectedPlaylistId)
                                                }
                                            }
                                        }

                                        TrackListView {
                                            visible: backend.selectedPlaylistId > 0
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            model: backend.playlistTracksModel
                                            playlistMode: true
                                            playlistId: backend.selectedPlaylistId
                                            currentTrackId: backend.currentTrackId
                                            isPlaying: backend.playing
                                            appLight: win.appLight
                                            appAccent: win.appAccent
                                            appAccentForeground: win.appAccentForeground
                                            appForeground: win.appForeground
                                            panelColor: win.panelColor
                                            borderColor: win.borderColor
                                            mutedColor: win.mutedColor
                                            selectionColor: win.selectionColor
                                            emptyText: qsTr("Use the playlist button on any song to add it here")
                                            onPlayRequested: trackId => backend.playPlaylistTrack(backend.selectedPlaylistId, trackId)
                                            onFavoriteToggled: trackId => backend.toggleFavorite(trackId)
                                            onPlaylistPickerRequested: trackId => win.openPlaylistPicker(trackId)
                                            onBulkPlaylistPickerRequested: ids => win.openBulkPlaylistPicker(ids)
                                            onEnqueueRequested: trackId => backend.enqueueTrack(trackId, false)
                                            onInfoRequested: trackId => trackInfoDialog.openForTrack(trackId)
                                            onMoveRequested: (trackId, toIndex) => backend.movePlaylistTrack(backend.selectedPlaylistId, trackId, toIndex)
                                            onRemoveRequested: trackId => backend.removeFromPlaylist(backend.selectedPlaylistId, trackId)
                                            onContextMenuRequested: (ids, tid, t, a, alb, fav, inPl, plId) =>
                                                trackContextMenu.openForTracks(ids, tid, t, a, alb, fav, inPl, plId)
                                            onTrackDragStart: (ids, label, sx, sy, plReorder) => win.startTrackDrag(ids, label, sx, sy, plReorder)
                                            onTrackDragMove: (sx, sy) => win.moveDrag(sx, sy)
                                            onTrackDragEnd: win.endDrag()
                                        }

                                        Label {
                                            visible: backend.selectedPlaylistId <= 0
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                            text: qsTr("Create or select a playlist")
                                            color: win.mutedColor
                                        }
                                    }
                                }
                            }
                            Loader {
                                id: homeViewLoader
                                active: win.effectivePage === 7
                                sourceComponent: HomeView {
                                    appForeground: win.appForeground
                                    appBackground: win.appBackground
                                    mutedColor: win.mutedColor
                                    panelColor: win.panelColor
                                    surfaceColor: win.surfaceColor
                                    borderColor: win.borderColor
                                    selectionColor: win.selectionColor
                                    appAccent: win.appAccent
                                    appAccentForeground: win.appAccentForeground
                                    appLight: win.appLight
                                    compactLayout: win.compactLayout
                                    reducedMotion: backend.reducedMotion
                                    windowActive: win.visible && !win.miniPlayer
                                    playerDocked: win.homePlayerDocked
                                    playerVisualMode: win.homePlayerVisualMode
                                    queueOpen: win.queueOpen
                                    nowPlayingOpen: win.nowPlayingOpen
                                    lyricsOpen: win.lyricsOpen
                                    visualizerOpen: win.visualizerOpen || win.fullscreenVisualizer
                                    onPlayerVisualModeSelected: function(mode) { win.homePlayerVisualMode = mode }
                                    onAlbumRequested: function(title, artist) { win.goToAlbum(title, artist) }
                                    onGenreRequested: function(tag) {
                                        win.selectView(0)
                                        backend.browseGenre(tag)
                                    }
                                    onBrowseRequested: {
                                        backend.browseGenre("")
                                        win.selectView(0)
                                    }
                                    onNowPlayingRequested: {
                                        if (!win.nowPlayingOpen)
                                            win.toggleNowPlaying()
                                    }
                                    onLyricsRequested: {
                                        if (!win.lyricsOpen)
                                            win.toggleLyrics()
                                    }
                                    onVisualizerRequested: win.toggleVisualizer()
                                    onEqRequested: eqPopup.opened ? eqPopup.close() : eqPopup.open()
                                    onMiniPlayerRequested: win.toggleMiniPlayer()
                                    onQueueRequested: win.toggleQueue()
                                    onCurrentTrackMenuRequested: win.openCurrentTrackMenu()
                                }
                            }
                            Loader {
                                id: libraryManagementLoader
                                active: win.effectivePage === 8
                                sourceComponent: LibraryManagementView {
                                    appBackground: win.appBackground
                                    panelColor: win.panelColor
                                    surfaceColor: win.surfaceColor
                                    borderColor: win.borderColor
                                    appForeground: win.appForeground
                                    appAccent: win.appAccent
                                    appAccentForeground: win.appAccentForeground
                                    mutedColor: win.mutedColor
                                    errorColor: win.errorColor
                                    appLight: win.appLight
                                    reducedMotion: backend.reducedMotion
                                    compactLayout: win.compactLayout
                                    activeTab: win.libraryManagementTab
                                    onActiveTabChanged: win.libraryManagementTab = activeTab
                                    onReviewSuggestionRequested: function(idx) {
                                        const details = backend.albumGroupingSuggestionPreview(idx)
                                        if (details.error) {
                                            splitReviewError = details.error
                                            return
                                        }
                                        splitCompletionNotice = ""
                                        splitReviewError = ""
                                        Qt.callLater(() => groupingDialog.openForSuggestion(idx, details))
                                    }
                                }
                            }
                        }
                    }

                    // Visualizer Stage Overlay (lazily instantiated on demand for fast launch)
                    Loader {
                        id: visualizerOverlay
                        objectName: "visualizerOverlay"
                        anchors.fill: parent
                        z: 5
                        active: win.visualizerOpen || win.fullscreenVisualizer
                        visible: active
                        onActiveChanged: if (!active) win.vizHexFocused = false

                        sourceComponent: Rectangle {
                            id: visualizerOverlayContent
                            anchors.fill: parent
                            color: win.appBackground

                            Component.onCompleted: {
                                if (!backend.reducedMotion)
                                    vizOverlayAnim.restart()
                            }

                            NumberAnimation {
                                id: vizOverlayAnim
                                target: visualizerOverlayContent
                                property: "opacity"
                                from: 0.0
                                to: 1.0
                                duration: 180
                                easing.type: Easing.OutCubic
                            }

                        // Subtle ambient wash matching the rest of the workspace
                        Rectangle {
                            anchors.fill: parent
                            visible: backend.ambientGlow && !win.fullscreenVisualizer
                            gradient: Gradient {
                                GradientStop { position: 0.0; color: Qt.alpha(win.ambientTint, win.appLight ? 0.10 : 0.16) }
                                GradientStop { position: 0.45; color: "transparent" }
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.AllButtons
                        }

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: win.fullscreenVisualizer ? 0 : (win.compactLayout ? 14 : 20)
                            spacing: win.fullscreenVisualizer ? 0 : 12

                            readonly property var vizModes: [
                                { id: 0, label: qsTr("Hybrid"), group: "studio" },
                                { id: 1, label: qsTr("Spectrum"), group: "studio" },
                                { id: 2, label: qsTr("Scope"), group: "studio" },
                                { id: 3, label: qsTr("Bloom"), group: "studio" },
                                { id: 4, label: qsTr("Nebula"), group: "studio" },
                                { id: 5, label: qsTr("Tunnel"), group: "studio" },
                                { id: 6, label: qsTr("Bricks"), group: "retro" },
                                { id: 7, label: qsTr("Nova"), group: "retro" },
                                { id: 8, label: qsTr("TubeAmp"), group: "retro" },
                                { id: 9, label: qsTr("Nightrider"), group: "retro" },
                                { id: 10, label: qsTr("LED Burst"), group: "retro" }
                            ]
                            readonly property var vizPalettes: [
                                { id: "auto", label: qsTr("Album"), c0: win.ambientTint, c1: Qt.lighter(win.ambientTint, 1.35) },
                                { id: "classic", label: qsTr("Classic"), c0: "#f59e0b", c1: "#ef4444" },
                                { id: "theme", label: qsTr("Theme"), c0: win.appAccent, c1: Qt.lighter(win.appAccent, 1.3) },
                                { id: "neon", label: qsTr("Neon"), c0: "#00f5d4", c1: "#f15bb5" },
                                { id: "sunset", label: qsTr("Sunset"), c0: "#ff595e", c1: "#ffca3a" },
                                { id: "aurora", label: qsTr("Aurora"), c0: "#34d399", c1: "#818cf8" },
                                { id: "fire", label: qsTr("Inferno"), c0: "#dc2626", c1: "#fde047" },
                                { id: "ocean", label: qsTr("Ocean"), c0: "#2563eb", c1: "#a5f3fc" },
                                { id: "rainbow", label: qsTr("Prism"), c0: "#ec4899", c1: "#38bdf8" },
                                { id: "custom", label: qsTr("Custom"), c0: backend.visualizerCustomColor, c1: backend.visualizerCustomColor }
                            ]
                            readonly property var activeModeObj: {
                                for (let i = 0; i < vizModes.length; ++i) {
                                    if (vizModes[i].id === backend.visualizerMode)
                                        return vizModes[i]
                                }
                                return vizModes[0]
                            }
                            readonly property var activePaletteObj: {
                                for (let i = 0; i < vizPalettes.length; ++i) {
                                    if (vizPalettes[i].id === backend.visualizerPalette)
                                        return vizPalettes[i]
                                }
                                return vizPalettes[0]
                            }
                            function cyclePalette(delta) {
                                let idx = 0
                                for (let i = 0; i < vizPalettes.length; ++i) {
                                    if (vizPalettes[i].id === backend.visualizerPalette) {
                                        idx = i
                                        break
                                    }
                                }
                                const next = (idx + delta + vizPalettes.length) % vizPalettes.length
                                backend.setVisualizerPalette(vizPalettes[next].id)
                            }
                            id: vizHeaderScope

                                    // Clean, uncluttered Visualizer studio bar: Mode selector (cycle + dropdown),
                                    // Color selector (cycle + dropdown), Studio drawer toggle, Fullscreen, Close.
                                    RowLayout {
                                        visible: !win.fullscreenVisualizer
                                        Layout.fillWidth: true
                                        spacing: 8

                                        // Mode cycle + dropdown pill (fixed width so < / > buttons never shift while cycling)
                                        Rectangle {
                                            id: modePickerAnchor
                                            implicitHeight: 34
                                            Layout.preferredWidth: win.compactLayout ? 182 : 216
                                            radius: 17
                                            color: win.panelColor
                                            border.color: vizModePopup.opened ? Qt.alpha(win.appAccent, 0.55) : win.borderColor
                                            border.width: 1

                                            RowLayout {
                                                id: modePickerRow
                                                anchors.fill: parent
                                                anchors.leftMargin: 4
                                                anchors.rightMargin: 4
                                                spacing: 2

                                                SleekIconButton {
                                                    Layout.preferredWidth: 26
                                                    Layout.preferredHeight: 26
                                                    iconName: "chevron-left"
                                                    iconSize: 13
                                                    tooltipText: qsTr("Previous visualizer") + " ([)"
                                                    accentColor: win.appAccent
                                                    foregroundColor: win.appForeground
                                                    mutedColor: win.mutedColor
                                                    reducedMotion: backend.reducedMotion
                                                    onClicked: backend.setVisualizerMode((backend.visualizerMode + 10) % 11)
                                                }

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 26
                                                    radius: 13
                                                    color: modeBtnArea.containsMouse || vizModePopup.opened
                                                           ? Qt.alpha(win.appAccent, 0.14)
                                                           : "transparent"

                                                    RowLayout {
                                                        id: modeBtnRow
                                                        anchors.centerIn: parent
                                                        spacing: 6

                                                        Icon {
                                                            name: "waveform"
                                                            size: 13
                                                            color: win.appAccent
                                                        }
                                                        Label {
                                                            text: vizHeaderScope.activeModeObj.label
                                                            font.pixelSize: 12
                                                            font.bold: true
                                                            color: win.appForeground
                                                        }
                                                        Label {
                                                            visible: !win.compactLayout
                                                            text: (backend.visualizerMode + 1) + "/11"
                                                            font.pixelSize: 10
                                                            color: win.mutedColor
                                                        }
                                                        Icon {
                                                            name: "chevron-down"
                                                            size: 11
                                                            color: win.mutedColor
                                                        }
                                                    }

                                                    MouseArea {
                                                        id: modeBtnArea
                                                        anchors.fill: parent
                                                        hoverEnabled: true
                                                        cursorShape: Qt.PointingHandCursor
                                                        onClicked: vizModePopup.opened ? vizModePopup.close() : vizModePopup.open()
                                                    }
                                                }

                                                SleekIconButton {
                                                    Layout.preferredWidth: 26
                                                    Layout.preferredHeight: 26
                                                    iconName: "chevron-right"
                                                    iconSize: 13
                                                    tooltipText: qsTr("Next visualizer") + " (])"
                                                    accentColor: win.appAccent
                                                    foregroundColor: win.appForeground
                                                    mutedColor: win.mutedColor
                                                    reducedMotion: backend.reducedMotion
                                                    onClicked: backend.setVisualizerMode((backend.visualizerMode + 1) % 11)
                                                }
                                            }

                                            Popup {
                                                id: vizModePopup
                                                x: 0
                                                y: parent.height + 6
                                                width: 340
                                                padding: 12
                                                closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                                                background: Rectangle {
                                                    color: win.appBackground
                                                    border.color: win.borderColor
                                                    border.width: 1
                                                    radius: 12
                                                }

                                                ColumnLayout {
                                                    anchors.fill: parent
                                                    spacing: 10

                                                    Label {
                                                        text: qsTr("VISUALIZER MODES")
                                                        font.pixelSize: 10
                                                        font.bold: true
                                                        font.letterSpacing: 1.0
                                                        color: win.mutedColor
                                                    }

                                                    GridLayout {
                                                        Layout.fillWidth: true
                                                        columns: 2
                                                        columnSpacing: 6
                                                        rowSpacing: 6

                                                        Repeater {
                                                            model: vizHeaderScope.vizModes
                                                            delegate: SleekButton {
                                                                required property var modelData
                                                                Layout.fillWidth: true
                                                                variant: "pill"
                                                                text: modelData.label
                                                                active: backend.visualizerMode === modelData.id
                                                                implicitHeight: 30
                                                                fontSize: 12
                                                                boldText: active
                                                                accentColor: win.appAccent
                                                                accentForeground: win.appAccentForeground
                                                                foregroundColor: win.appForeground
                                                                mutedColor: win.mutedColor
                                                                reducedMotion: backend.reducedMotion
                                                                onClicked: {
                                                                    backend.setVisualizerMode(modelData.id)
                                                                    vizModePopup.close()
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        // Color palette cycle + dropdown pill (fixed width so < / > buttons stay stationary)
                                        Rectangle {
                                            id: palettePickerAnchor
                                            implicitHeight: 34
                                            Layout.preferredWidth: win.compactLayout ? 148 : 168
                                            radius: 17
                                            color: win.panelColor
                                            border.color: vizPalettePopup.opened ? Qt.alpha(win.appAccent, 0.55) : win.borderColor
                                            border.width: 1

                                            RowLayout {
                                                id: palettePickerRow
                                                anchors.fill: parent
                                                anchors.leftMargin: 4
                                                anchors.rightMargin: 4
                                                spacing: 2

                                                SleekIconButton {
                                                    Layout.preferredWidth: 24
                                                    Layout.preferredHeight: 24
                                                    iconName: "chevron-left"
                                                    iconSize: 12
                                                    tooltipText: qsTr("Previous palette")
                                                    accentColor: win.appAccent
                                                    foregroundColor: win.appForeground
                                                    mutedColor: win.mutedColor
                                                    reducedMotion: backend.reducedMotion
                                                    onClicked: vizHeaderScope.cyclePalette(-1)
                                                }

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 26
                                                    radius: 13
                                                    color: palBtnArea.containsMouse || vizPalettePopup.opened
                                                           ? Qt.alpha(win.appAccent, 0.14)
                                                           : "transparent"

                                                    RowLayout {
                                                        id: palBtnRow
                                                        anchors.centerIn: parent
                                                        spacing: 6

                                                        Rectangle {
                                                            Layout.preferredWidth: 11
                                                            Layout.preferredHeight: 11
                                                            radius: 5.5
                                                            border.width: 1
                                                            border.color: Qt.alpha(win.appForeground, 0.28)
                                                            gradient: Gradient {
                                                                orientation: Gradient.Horizontal
                                                                GradientStop { position: 0.0; color: vizHeaderScope.activePaletteObj.c0 }
                                                                GradientStop { position: 1.0; color: vizHeaderScope.activePaletteObj.c1 }
                                                            }
                                                        }
                                                        Label {
                                                            text: vizHeaderScope.activePaletteObj.label
                                                            font.pixelSize: 12
                                                            font.bold: true
                                                            color: win.appForeground
                                                        }
                                                        Icon {
                                                            name: "chevron-down"
                                                            size: 11
                                                            color: win.mutedColor
                                                        }
                                                    }

                                                    MouseArea {
                                                        id: palBtnArea
                                                        anchors.fill: parent
                                                        hoverEnabled: true
                                                        cursorShape: Qt.PointingHandCursor
                                                        onClicked: vizPalettePopup.opened ? vizPalettePopup.close() : vizPalettePopup.open()
                                                    }
                                                }

                                                SleekIconButton {
                                                    Layout.preferredWidth: 24
                                                    Layout.preferredHeight: 24
                                                    iconName: "chevron-right"
                                                    iconSize: 12
                                                    tooltipText: qsTr("Next palette")
                                                    accentColor: win.appAccent
                                                    foregroundColor: win.appForeground
                                                    mutedColor: win.mutedColor
                                                    reducedMotion: backend.reducedMotion
                                                    onClicked: vizHeaderScope.cyclePalette(1)
                                                }
                                            }

                                            Popup {
                                                id: vizPalettePopup
                                                x: 0
                                                y: parent.height + 6
                                                width: 310
                                                padding: 12
                                                closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                                                background: Rectangle {
                                                    color: win.appBackground
                                                    border.color: win.borderColor
                                                    border.width: 1
                                                    radius: 12
                                                }

                                                ColumnLayout {
                                                    anchors.fill: parent
                                                    spacing: 10

                                                    Label {
                                                        text: qsTr("COLOR PALETTE")
                                                        font.pixelSize: 10
                                                        font.bold: true
                                                        font.letterSpacing: 1.0
                                                        color: win.mutedColor
                                                    }

                                                    GridLayout {
                                                        Layout.fillWidth: true
                                                        columns: 2
                                                        columnSpacing: 6
                                                        rowSpacing: 6

                                                        Repeater {
                                                            model: vizHeaderScope.vizPalettes
                                                            delegate: SleekButton {
                                                                required property var modelData
                                                                Layout.fillWidth: true
                                                                variant: "pill"
                                                                text: modelData.label
                                                                active: backend.visualizerPalette === modelData.id
                                                                showSwatch: true
                                                                swatchStart: modelData.c0
                                                                swatchEnd: modelData.c1
                                                                implicitHeight: 30
                                                                fontSize: 12
                                                                boldText: active
                                                                accentColor: win.appAccent
                                                                accentForeground: win.appAccentForeground
                                                                foregroundColor: win.appForeground
                                                                mutedColor: win.mutedColor
                                                                reducedMotion: backend.reducedMotion
                                                                onClicked: {
                                                                    backend.setVisualizerPalette(modelData.id)
                                                                    if (modelData.id !== "custom")
                                                                        vizPalettePopup.close()
                                                                }
                                                            }
                                                        }
                                                    }

                                                    RowLayout {
                                                        visible: backend.visualizerPalette === "custom"
                                                        Layout.fillWidth: true
                                                        spacing: 6

                                                        TextField {
                                                            id: vizCustomHexField
                                                            Layout.fillWidth: true
                                                            implicitHeight: 30
                                                            onActiveFocusChanged: win.vizHexFocused = activeFocus
                                                            placeholderText: "#00f5d4"
                                                            text: backend.visualizerCustomColor
                                                            font.pixelSize: 12
                                                            topPadding: 4
                                                            bottomPadding: 4
                                                            Material.roundedScale: Material.SmallScale
                                                            onAccepted: {
                                                                backend.setVisualizerCustomColor(text)
                                                                vizPalettePopup.close()
                                                            }
                                                        }

                                                        SleekButton {
                                                            variant: "primary"
                                                            text: qsTr("Apply")
                                                            implicitHeight: 30
                                                            cornerRadius: 8
                                                            fontSize: 12
                                                            horizontalPadding: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: {
                                                                backend.setVisualizerCustomColor(vizCustomHexField.text)
                                                                vizPalettePopup.close()
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        Item { Layout.fillWidth: true }

                                        // Right action group: Studio options, Fullscreen, Close
                                        Row {
                                            Layout.alignment: Qt.AlignVCenter | Qt.AlignRight
                                            spacing: 6

                                            SleekButton {
                                                id: vizCustomizeBtn
                                                variant: "subtle"
                                                active: win.visualizerCustomizeOpen
                                                iconName: "eq"
                                                iconSize: 13
                                                text: win.compactLayout ? "" : qsTr("Options")
                                                tooltipText: qsTr("Customize") + " (C)"
                                                implicitHeight: 34
                                                cornerRadius: 17
                                                fontSize: 12
                                                horizontalPadding: win.compactLayout ? 10 : 13
                                                accentColor: win.appAccent
                                                accentForeground: win.appAccentForeground
                                                foregroundColor: win.appForeground
                                                mutedColor: win.mutedColor
                                                reducedMotion: backend.reducedMotion
                                                onClicked: win.visualizerCustomizeOpen = !win.visualizerCustomizeOpen
                                            }

                                            SleekIconButton {
                                                width: 34
                                                height: 34
                                                iconName: "expand"
                                                iconSize: 14
                                                tooltipText: qsTr("Fullscreen") + " (F)"
                                                accentColor: win.appAccent
                                                foregroundColor: win.appForeground
                                                mutedColor: win.mutedColor
                                                reducedMotion: backend.reducedMotion
                                                onClicked: win.fullscreenVisualizer = true
                                            }

                                            SleekIconButton {
                                                width: 34
                                                height: 34
                                                iconName: "close"
                                                iconSize: 15
                                                tooltipText: qsTr("Close") + " (Esc)"
                                                accentColor: win.appAccent
                                                foregroundColor: win.appForeground
                                                mutedColor: win.mutedColor
                                                reducedMotion: backend.reducedMotion
                                                onClicked: win.visualizerOpen = false
                                            }
                                        }
                                    }

                                    // Smoothly animated collapsible Visualizer Options bar (Style, Reactivity, Peaks, Spin, Stage glow)
                                    Rectangle {
                                        id: vizStudioPanel
                                        objectName: "vizStudioPanel"
                                        readonly property bool expanded: win.visualizerCustomizeOpen && !win.fullscreenVisualizer
                                        visible: opacity > 0.01 && !win.fullscreenVisualizer
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: expanded ? vizStudioCol.implicitHeight + 20 : 0
                                        Layout.topMargin: expanded ? 0 : -12
                                        opacity: expanded ? 1.0 : 0.0
                                        clip: true
                                        radius: 12
                                        color: win.panelColor
                                        border.color: win.borderColor

                                        Behavior on Layout.preferredHeight {
                                            NumberAnimation {
                                                duration: backend.reducedMotion ? 0 : 200
                                                easing.type: Easing.OutCubic
                                            }
                                        }
                                        Behavior on Layout.topMargin {
                                            NumberAnimation {
                                                duration: backend.reducedMotion ? 0 : 200
                                                easing.type: Easing.OutCubic
                                            }
                                        }
                                        Behavior on opacity {
                                            NumberAnimation {
                                                duration: backend.reducedMotion ? 0 : 150
                                                easing.type: Easing.OutCubic
                                            }
                                        }

                                        ColumnLayout {
                                            id: vizStudioCol
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.margins: 10
                                            spacing: 8

                                            // Style + Reactivity + Feature toggle pills (wraps cleanly at any width)
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 10

                                                Label {
                                                    Layout.preferredWidth: 44
                                                    Layout.alignment: Qt.AlignTop
                                                    Layout.topMargin: 5
                                                    text: qsTr("Style")
                                                    font.pixelSize: 11
                                                    font.bold: true
                                                    color: win.mutedColor
                                                }

                                                Flow {
                                                    Layout.fillWidth: true
                                                    spacing: 6

                                                    Repeater {
                                                        model: [
                                                            { id: "bars", label: qsTr("Smooth") },
                                                            { id: "mirror", label: qsTr("Mirror") },
                                                            { id: "led", label: qsTr("LED") },
                                                            { id: "glow", label: qsTr("Neon glow") }
                                                        ]
                                                        delegate: SleekButton {
                                                            required property var modelData
                                                            variant: "pill"
                                                            text: modelData.label
                                                            active: backend.visualizerBarStyle === modelData.id
                                                            implicitHeight: 26
                                                            fontSize: 11
                                                            horizontalPadding: 9
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.setVisualizerBarStyle(modelData.id)
                                                        }
                                                    }

                                                    Row {
                                                        spacing: 6
                                                        height: 26

                                                        Label {
                                                            anchors.verticalCenter: parent.verticalCenter
                                                            text: qsTr("Reactivity")
                                                            font.pixelSize: 11
                                                            color: win.mutedColor
                                                        }

                                                        SleekSlider {
                                                            id: vizSensSlider
                                                            anchors.verticalCenter: parent.verticalCenter
                                                            width: 90
                                                            accentColor: win.appAccent
                                                            trackColor: Qt.alpha(win.appForeground, 0.16)
                                                            from: 0.4
                                                            to: 2.2
                                                            stepSize: 0.1
                                                            focusPolicy: Qt.NoFocus
                                                            value: pressed ? value : backend.visualizerSensitivity
                                                            onMoved: backend.setVisualizerSensitivity(value)
                                                        }

                                                        Label {
                                                            anchors.verticalCenter: parent.verticalCenter
                                                            width: 28
                                                            text: backend.visualizerSensitivity.toFixed(1) + "×"
                                                            font.pixelSize: 11
                                                            color: win.appAccent
                                                        }
                                                    }

                                                    SleekButton {
                                                        variant: "pill"
                                                        text: qsTr("Peaks")
                                                        active: backend.visualizerPeakCaps
                                                        implicitHeight: 26
                                                        fontSize: 11
                                                        horizontalPadding: 9
                                                        accentColor: win.appAccent
                                                        accentForeground: win.appAccentForeground
                                                        foregroundColor: win.appForeground
                                                        mutedColor: win.mutedColor
                                                        reducedMotion: backend.reducedMotion
                                                        onClicked: backend.setVisualizerPeakCaps(!backend.visualizerPeakCaps)
                                                    }

                                                    SleekButton {
                                                        variant: "pill"
                                                        text: qsTr("Spin")
                                                        active: backend.visualizerBloomSpin
                                                        implicitHeight: 26
                                                        fontSize: 11
                                                        horizontalPadding: 9
                                                        accentColor: win.appAccent
                                                        accentForeground: win.appAccentForeground
                                                        foregroundColor: win.appForeground
                                                        mutedColor: win.mutedColor
                                                        reducedMotion: backend.reducedMotion
                                                        onClicked: backend.setVisualizerBloomSpin(!backend.visualizerBloomSpin)
                                                    }

                                                    SleekButton {
                                                        variant: "pill"
                                                        text: qsTr("Stage glow")
                                                        active: backend.visualizerShowGrid
                                                        implicitHeight: 26
                                                        fontSize: 11
                                                        horizontalPadding: 9
                                                        accentColor: win.appAccent
                                                        accentForeground: win.appAccentForeground
                                                        foregroundColor: win.appForeground
                                                        mutedColor: win.mutedColor
                                                        reducedMotion: backend.reducedMotion
                                                        onClicked: backend.setVisualizerShowGrid(!backend.visualizerShowGrid)
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    Rectangle {
                                        id: vizStage
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        radius: win.fullscreenVisualizer ? 0 : 10
                                        clip: true
                                        color: win.appBackground
                                        border.color: win.fullscreenVisualizer ? "transparent" : Qt.alpha(visualizer.primaryColor, 0.42)
                                        border.width: win.fullscreenVisualizer ? 0 : 1

                                        VisualizerView {
                                            id: visualizer
                                            objectName: "visualizer"
                                            anchors.fill: parent
                                            engine: backend.audioEngine
                                            accent: backend.visualizerPalette === "theme"
                                                    ? win.appAccent
                                                    : (backend.currentArtworkAccent !== "" ? backend.currentArtworkAccent : win.appAccent)
                                            background: win.appBackground
                                            mode: backend.visualizerMode
                                            reducedMotion: backend.reducedMotion
                                            colorPalette: backend.visualizerPalette
                                            customColor: backend.visualizerCustomColor
                                            sensitivity: backend.visualizerSensitivity
                                            barStyle: backend.visualizerBarStyle
                                            peakCaps: backend.visualizerPeakCaps
                                            showGrid: backend.visualizerShowGrid
                                            bloomSpin: backend.visualizerBloomSpin
                                            trackTitle: backend.hasCurrentTrack ? backend.currentTitle : ""
                                            trackArtist: backend.hasCurrentTrack ? backend.currentArtist : ""
                                            hideCenterBanner: false
                                            active: (win.visualizerOpen || win.fullscreenVisualizer) && win.visible && !win.miniPlayer && backend.playing
                                            visible: backend.visualizerMode !== 4 && backend.visualizerMode !== 5
                                        }

                                        // GPU RHI fragment shader modes (Nebula & Tunnel)
                                        Loader {
                                            anchors.fill: parent
                                            active: (backend.visualizerMode === 4 || backend.visualizerMode === 5)
                                                    && (win.visualizerOpen || win.fullscreenVisualizer) && win.visible && !win.miniPlayer
                                            sourceComponent: ShaderEffect {
                                                property real uTime: visualizer.shaderTime
                                                property real uBass: visualizer.bassLevel
                                                property real uMid: visualizer.midLevel
                                                property real uTreble: visualizer.trebleLevel
                                                property real uRms: visualizer.rmsLevel
                                                property real uAspect: height > 0 ? width / height : 1.0
                                                property color uAccent: visualizer.primaryColor
                                                property color uBg: win.appBackground
                                                fragmentShader: backend.visualizerMode === 4
                                                                ? "qrc:/shaders/nebula.frag.qsb"
                                                                : "qrc:/shaders/tunnel.frag.qsb"
                                            }
                                        }

                                        // Fullscreen track HUD
                                        Rectangle {
                                            visible: win.fullscreenVisualizer
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.bottom: parent.bottom
                                            anchors.margins: 24
                                            height: 76
                                            radius: 12
                                            color: Qt.alpha(win.appBackground, 0.80)
                                            border.color: Qt.alpha(win.appAccent, 0.35)

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 16
                                                anchors.rightMargin: 16
                                                spacing: 14

                                                CoverArt {
                                                    Layout.preferredWidth: 48
                                                    Layout.preferredHeight: 48
                                                    artworkUrl: backend.currentArtworkUrl
                                                    accentColor: backend.currentArtworkAccent
                                                    fallbackAccent: win.appAccent
                                                    decodeSize: 96
                                                }

                                                ColumnLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 2
                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: backend.hasCurrentTrack ? backend.currentTitle : qsTr("Nothing playing")
                                                        font.pixelSize: 15
                                                        font.bold: true
                                                        color: win.appForeground
                                                        elide: Text.ElideRight
                                                    }
                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: backend.hasCurrentTrack
                                                              ? (backend.currentArtist !== "" ? backend.currentArtist : qsTr("Unknown artist"))
                                                              : ""
                                                        font.pixelSize: 12
                                                        color: win.mutedColor
                                                        elide: Text.ElideRight
                                                    }
                                                }

                                                SleekIconButton {
                                                    Layout.preferredWidth: 32
                                                    Layout.preferredHeight: 32
                                                    enabled: backend.hasCurrentTrack
                                                    iconName: "prev"
                                                    iconSize: 15
                                                    accentColor: win.appAccent
                                                    foregroundColor: win.appForeground
                                                    mutedColor: win.appForeground
                                                    reducedMotion: backend.reducedMotion
                                                    onClicked: backend.previousTrack()
                                                }

                                                AbstractButton {
                                                    id: fsPlayBtn
                                                    implicitWidth: 38
                                                    implicitHeight: 38
                                                    Layout.preferredWidth: 38
                                                    Layout.preferredHeight: 38
                                                    focusPolicy: Qt.NoFocus
                                                    hoverEnabled: true
                                                    scale: down ? 0.92 : (hovered ? 1.05 : 1.0)
                                                    Behavior on scale {
                                                        NumberAnimation {
                                                            duration: backend.reducedMotion ? 0 : 120
                                                            easing.type: Easing.OutCubic
                                                        }
                                                    }
                                                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                                                    background: Rectangle {
                                                        radius: 19
                                                        color: fsPlayBtn.hovered ? Qt.lighter(win.appAccent, 1.08) : win.appAccent
                                                        Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 130 } }
                                                    }
                                                    contentItem: Item {
                                                        Icon {
                                                            anchors.centerIn: parent
                                                            anchors.horizontalCenterOffset: backend.playing ? 0 : 1
                                                            name: backend.playing ? "pause" : "play"
                                                            size: 15
                                                            color: win.appAccentForeground
                                                        }
                                                    }
                                                    onClicked: backend.togglePlayback()
                                                }

                                                SleekIconButton {
                                                    Layout.preferredWidth: 32
                                                    Layout.preferredHeight: 32
                                                    enabled: backend.hasCurrentTrack
                                                    iconName: "next"
                                                    iconSize: 15
                                                    accentColor: win.appAccent
                                                    foregroundColor: win.appForeground
                                                    mutedColor: win.appForeground
                                                    reducedMotion: backend.reducedMotion
                                                    onClicked: backend.nextTrack()
                                                }

                                                SleekButton {
                                                    variant: "subtle"
                                                    text: qsTr("Exit fullscreen (Esc)")
                                                    implicitHeight: 30
                                                    cornerRadius: 15
                                                    fontSize: 11
                                                    accentColor: win.appAccent
                                                    accentForeground: win.appAccentForeground
                                                    foregroundColor: win.appForeground
                                                    mutedColor: win.mutedColor
                                                    reducedMotion: backend.reducedMotion
                                                    onClicked: win.fullscreenVisualizer = false
                                                }
                                            }
                                        }
                                    }
                                }
                        }
                    }

                    // Settings Modal Sheet (lazily instantiated on demand for fast launch)
                    Loader {
                        id: settingsSheet
                        objectName: "settingsSheet"
                        parent: win.contentItem
                        anchors.fill: parent
                        z: 40
                        active: win.settingsOpen
                        visible: active
                        onActiveChanged: if (!active) win.settingsHexFocused = false

                        sourceComponent: Item {
                            anchors.fill: parent
                            LayoutMirroring.enabled: win.rightToLeft
                            LayoutMirroring.childrenInherit: true

                            Component.onCompleted: {
                                if (!backend.reducedMotion)
                                    settingsOpenAnim.restart()
                            }

                        ParallelAnimation {
                            id: settingsOpenAnim
                            NumberAnimation { target: settingsScrim; property: "opacity"; from: 0.0; to: 1.0; duration: 160; easing.type: Easing.OutCubic }
                            NumberAnimation { target: settingsModalCard; property: "opacity"; from: 0.0; to: 1.0; duration: 180; easing.type: Easing.OutCubic }
                            NumberAnimation { target: settingsModalCard; property: "scale"; from: 0.96; to: 1.0; duration: 180; easing.type: Easing.OutCubic }
                        }

                        Rectangle {
                            id: settingsScrim
                            anchors.fill: parent
                            color: Qt.alpha("#000000", win.appLight ? 0.34 : 0.58)

                            MouseArea {
                                anchors.fill: parent
                                onClicked: win.settingsOpen = false
                            }
                        }

                        Rectangle {
                            id: settingsModalCard
                            anchors.centerIn: parent
                            width: Math.min(parent.width - 48, 840)
                            height: Math.min(parent.height - 56, 700)
                            radius: 14
                            clip: true
                            color: win.appBackground
                            border.color: win.borderColor
                            border.width: 1

                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.AllButtons
                            }

                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 0

                                // Sticky sheet header
                                RowLayout {
                                    Layout.fillWidth: true
                                    Layout.leftMargin: 22
                                    Layout.rightMargin: 16
                                    Layout.topMargin: 16
                                    Layout.bottomMargin: 14
                                    spacing: 10

                                    Icon {
                                        name: "settings"
                                        size: 18
                                        color: win.appAccent
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        text: qsTr("Settings")
                                        font.pixelSize: 18
                                        font.bold: true
                                        color: win.appForeground
                                    }

                                    Rectangle {
                                        implicitWidth: shortcutHintLabel.implicitWidth + 14
                                        implicitHeight: 22
                                        radius: 11
                                        color: Qt.alpha(win.appForeground, 0.06)
                                        border.color: win.borderColor

                                        Label {
                                            id: shortcutHintLabel
                                            anchors.centerIn: parent
                                            text: "Ctrl+,"
                                            font.pixelSize: 10
                                            color: win.mutedColor
                                        }
                                    }

                                    SleekIconButton {
                                        Layout.preferredWidth: 30
                                        Layout.preferredHeight: 30
                                        iconName: "close"
                                        iconSize: 15
                                        tooltipText: qsTr("Close") + " (Esc)"
                                        accentColor: win.appAccent
                                        foregroundColor: win.appForeground
                                        mutedColor: win.mutedColor
                                        reducedMotion: backend.reducedMotion
                                        onClicked: win.settingsOpen = false
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 1
                                    color: win.borderColor
                                }

                                Flickable {
                                    id: settingsFlickable
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    Layout.margins: win.compactLayout ? 14 : 20
                                    contentWidth: width
                                    contentHeight: settingsCol.implicitHeight
                                    boundsBehavior: Flickable.StopAtBounds
                                    clip: true
                                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                                    SmoothWheelScroll {
                                        flickable: settingsFlickable
                                        stepSize: 220
                                        duration: 165
                                        reducedMotion: backend.reducedMotion
                                    }

                                    ColumnLayout {
                                        id: settingsCol
                                        width: parent.width
                                        spacing: 16

                                        // Appearance & Theme Customizer Card
                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: themeCard.implicitHeight + 36
                                            radius: 10
                                            color: win.panelColor
                                            border.color: win.borderColor

                                            ColumnLayout {
                                                id: themeCard
                                                anchors.fill: parent
                                                anchors.margins: 18
                                                spacing: 14

                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 12

                                                    Rectangle {
                                                        Layout.preferredWidth: 38
                                                        Layout.preferredHeight: 38
                                                        radius: 19
                                                        color: Qt.alpha(win.appAccent, 0.16)
                                                        border.color: Qt.alpha(win.appAccent, 0.45)

                                                        Icon {
                                                            anchors.centerIn: parent
                                                            name: "palette"
                                                            size: 19
                                                            color: win.appAccent
                                                        }
                                                    }

                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 2

                                                        Label {
                                                            text: qsTr("Appearance & theme")
                                                            font.pixelSize: 16
                                                            font.bold: true
                                                            color: win.appForeground
                                                        }
                                                        Label {
                                                            Layout.fillWidth: true
                                                            wrapMode: Text.Wrap
                                                            text: qsTr("Follow your active desktop palette or customize Omelody's appearance and accent color.")
                                                            font.pixelSize: 12
                                                            color: win.mutedColor
                                                        }
                                                    }
                                                }

                                                // Surface mode selector
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 10

                                                    Label {
                                                        Layout.preferredWidth: 112
                                                        text: qsTr("Mode")
                                                        font.pixelSize: 13
                                                        font.bold: true
                                                        color: win.appForeground
                                                    }

                                                    Flow {
                                                        Layout.fillWidth: true
                                                        spacing: 6
                                                        Repeater {
                                                            model: [
                                                                { id: "desktop", label: qsTr("Desktop") },
                                                                { id: "dark", label: qsTr("Dark") },
                                                                { id: "amoled", label: qsTr("AMOLED") },
                                                                { id: "light", label: qsTr("Light") }
                                                            ]
                                                            delegate: SleekButton {
                                                                required property var modelData
                                                                variant: "pill"
                                                                text: modelData.label
                                                                active: backend.themeMode === modelData.id
                                                                implicitHeight: 30
                                                                fontSize: 12
                                                                horizontalPadding: 12
                                                                accentColor: win.appAccent
                                                                accentForeground: win.appAccentForeground
                                                                foregroundColor: win.appForeground
                                                                mutedColor: win.mutedColor
                                                                reducedMotion: backend.reducedMotion
                                                                onClicked: backend.setThemeMode(modelData.id)
                                                            }
                                                        }
                                                    }
                                                }

                                                // Accent color swatches + custom hex input
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 10

                                                    Label {
                                                        Layout.preferredWidth: 112
                                                        Layout.alignment: Qt.AlignTop
                                                        Layout.topMargin: 8
                                                        text: qsTr("Accent color")
                                                        font.pixelSize: 13
                                                        font.bold: true
                                                        color: win.appForeground
                                                    }

                                                    Flow {
                                                        Layout.fillWidth: true
                                                        spacing: 8

                                                        // Follow desktop accent reset pill
                                                        SleekButton {
                                                            id: desktopAccentBtn
                                                            variant: "pill"
                                                            text: qsTr("Desktop")
                                                            active: backend.customAccent === ""
                                                            showSwatch: true
                                                            swatchStart: theme.accent
                                                            swatchEnd: theme.accent
                                                            implicitHeight: 30
                                                            fontSize: 12
                                                            horizontalPadding: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: {
                                                                backend.setCustomAccent("")
                                                                customHexField.text = ""
                                                            }
                                                        }

                                                        Repeater {
                                                            model: [
                                                                "#1db954",
                                                                "#fa2d48",
                                                                "#a855f7",
                                                                "#38bdf8",
                                                                "#fb923c",
                                                                "#ffd60a",
                                                                "#34d399",
                                                                "#ec4899"
                                                            ]
                                                            delegate: Item {
                                                                id: swatchItem
                                                                required property string modelData
                                                                readonly property bool selected: backend.customAccent.toLowerCase() === modelData.toLowerCase()

                                                                width: 30
                                                                height: 30

                                                                Rectangle {
                                                                    anchors.centerIn: parent
                                                                    width: swatchItem.selected ? 28 : 22
                                                                    height: swatchItem.selected ? 28 : 22
                                                                    radius: width / 2
                                                                    color: swatchItem.modelData
                                                                    border.color: swatchItem.selected ? win.appForeground : Qt.alpha(win.appForeground, 0.25)
                                                                    border.width: swatchItem.selected ? 2.5 : 1

                                                                    Behavior on width { NumberAnimation { duration: backend.reducedMotion ? 0 : 120; easing.type: Easing.OutCubic } }
                                                                    Behavior on height { NumberAnimation { duration: backend.reducedMotion ? 0 : 120; easing.type: Easing.OutCubic } }

                                                                    MouseArea {
                                                                        anchors.fill: parent
                                                                        cursorShape: Qt.PointingHandCursor
                                                                        onClicked: {
                                                                            backend.setCustomAccent(swatchItem.modelData)
                                                                            customHexField.text = swatchItem.modelData
                                                                        }
                                                                    }
                                                                }
                                                            }
                                                        }

                                                        TextField {
                                                            id: customHexField
                                                            width: 98
                                                            implicitHeight: 30
                                                            topPadding: 4
                                                            bottomPadding: 4
                                                            onActiveFocusChanged: win.settingsHexFocused = activeFocus
                                                            placeholderText: "#1db954"
                                                            text: backend.customAccent
                                                            font.pixelSize: 12
                                                            Material.roundedScale: Material.SmallScale
                                                            onAccepted: backend.setCustomAccent(text)
                                                        }

                                                        SleekButton {
                                                            variant: "subtle"
                                                            text: qsTr("Apply")
                                                            implicitHeight: 30
                                                            cornerRadius: 15
                                                            fontSize: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.setCustomAccent(customHexField.text)
                                                        }
                                                    }
                                                }

                                                // Ambient album-art glow toggle
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 10

                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 1
                                                        Label {
                                                            text: qsTr("Album-art ambient glow")
                                                            font.pixelSize: 13
                                                            font.bold: true
                                                            color: win.appForeground
                                                        }
                                                        Label {
                                                            Layout.fillWidth: true
                                                            wrapMode: Text.Wrap
                                                            text: qsTr("Softly tints the library header with the dominant color of the currently playing cover.")
                                                            font.pixelSize: 11
                                                            color: win.mutedColor
                                                        }
                                                    }

                                                    Switch {
                                                        checked: backend.ambientGlow
                                                        focusPolicy: Qt.NoFocus
                                                        onToggled: backend.setAmbientGlow(checked)
                                                    }
                                                }
                                            }
                                        }

                                        // Library folders card
                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: foldersCard.implicitHeight + 36
                                            radius: 10
                                            color: win.panelColor
                                            border.color: win.borderColor

                                            ColumnLayout {
                                                id: foldersCard
                                                anchors.fill: parent
                                                anchors.margins: 18
                                                spacing: 10

                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 2
                                                        Label {
                                                            text: qsTr("Music folders")
                                                            font.pixelSize: 16
                                                            font.bold: true
                                                            color: win.appForeground
                                                        }
                                                        Label {
                                                            Layout.fillWidth: true
                                                            wrapMode: Text.Wrap
                                                            text: qsTr("Folders are indexed read-only and watched automatically. Source files are never modified.")
                                                            font.pixelSize: 12
                                                            color: win.mutedColor
                                                        }
                                                    }
                                                    SleekButton {
                                                        id: settingsAddFolderBtn
                                                        variant: "primary"
                                                        iconName: "folder-plus"
                                                        iconSize: 14
                                                        text: qsTr("Add folder")
                                                        implicitHeight: 32
                                                        cornerRadius: 16
                                                        fontSize: 12
                                                        accentColor: win.appAccent
                                                        accentForeground: win.appAccentForeground
                                                        foregroundColor: win.appForeground
                                                        mutedColor: win.mutedColor
                                                        reducedMotion: backend.reducedMotion
                                                        onClicked: backend.chooseFolder()
                                                    }
                                                }

                                                Repeater {
                                                    model: backend.sourcesModel
                                                    delegate: RowLayout {
                                                        id: settingSrcRow
                                                        required property var sourceId
                                                        required property string name
                                                        required property string path
                                                        required property int trackCount

                                                        Layout.fillWidth: true
                                                        spacing: 8

                                                        ColumnLayout {
                                                            Layout.fillWidth: true
                                                            spacing: 1
                                                            Label {
                                                                Layout.fillWidth: true
                                                                text: settingSrcRow.path
                                                                font.pixelSize: 13
                                                                color: win.appForeground
                                                                elide: Text.ElideMiddle
                                                            }
                                                            Label {
                                                                text: qsTr("%Ln tracks", "", settingSrcRow.trackCount)
                                                                font.pixelSize: 11
                                                                color: win.mutedColor
                                                            }
                                                        }

                                                        SleekButton {
                                                            variant: "subtle"
                                                            text: qsTr("Rescan")
                                                            implicitHeight: 28
                                                            cornerRadius: 14
                                                            fontSize: 11
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.rescanSource(settingSrcRow.sourceId)
                                                        }
                                                        SleekButton {
                                                            variant: "ghost"
                                                            text: qsTr("Remove")
                                                            implicitHeight: 28
                                                            cornerRadius: 14
                                                            fontSize: 11
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.removeSource(settingSrcRow.sourceId)
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        // Metadata, artwork & synced lyrics card
                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: artCard.implicitHeight + 36
                                            radius: 10
                                            color: win.panelColor
                                            border.color: win.borderColor

                                            ColumnLayout {
                                                id: artCard
                                                anchors.fill: parent
                                                anchors.margins: 18
                                                spacing: 14

                                                Label {
                                                    text: qsTr("Metadata, artwork & lyrics")
                                                    font.pixelSize: 16
                                                    font.bold: true
                                                    color: win.appForeground
                                                }

                                                // 0. Automatic check on launch
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 10

                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 1
                                                        Label {
                                                            text: qsTr("Check for missing metadata on launch")
                                                            font.pixelSize: 13
                                                            font.bold: true
                                                            color: win.appForeground
                                                        }
                                                        Label {
                                                            Layout.fillWidth: true
                                                            wrapMode: Text.Wrap
                                                            text: qsTr("Quietly checks on startup for unknown albums, missing covers, and missing synced lyrics, fetching only what is missing.")
                                                            font.pixelSize: 11
                                                            color: win.mutedColor
                                                        }
                                                    }

                                                    Switch {
                                                        checked: backend.autoFetchMissingOnLaunch
                                                        focusPolicy: Qt.NoFocus
                                                        onToggled: backend.setAutoFetchMissingOnLaunch(checked)
                                                    }
                                                }

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 1
                                                    color: Qt.alpha(win.selectionColor, 0.5)
                                                }

                                                // 1. Missing album artwork
                                                ColumnLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 8

                                                    Label {
                                                        text: qsTr("Missing album art")
                                                        font.pixelSize: 13
                                                        font.bold: true
                                                        color: win.appForeground
                                                    }
                                                    Label {
                                                        Layout.fillWidth: true
                                                        wrapMode: Text.Wrap
                                                        text: qsTr("Embedded and local sidecar artwork stay offline. This manual action runs fast parallel lookups across Deezer and iTunes, caching high-resolution covers locally.")
                                                        font.pixelSize: 11
                                                        color: win.mutedColor
                                                    }
                                                    Flow {
                                                        Layout.fillWidth: true
                                                        spacing: 8

                                                        SleekButton {
                                                            id: fetchArtBtn
                                                            variant: "primary"
                                                            text: backend.fetchingArtwork
                                                                  ? qsTr("Fetching %1 / %2…").arg(backend.artworkProgressCurrent).arg(backend.artworkProgressTotal)
                                                                  : qsTr("Fetch missing artwork")
                                                            enabled: !backend.fetchingArtwork && backend.totalTrackCount > 0
                                                            implicitHeight: 32
                                                            cornerRadius: 16
                                                            fontSize: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.fetchMissingArtwork()
                                                        }

                                                        SleekButton {
                                                            visible: backend.fetchingArtwork
                                                            variant: "ghost"
                                                            text: qsTr("Cancel")
                                                            implicitHeight: 32
                                                            cornerRadius: 16
                                                            fontSize: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.cancelArtworkFetch()
                                                        }

                                                        SleekButton {
                                                            variant: "subtle"
                                                            text: qsTr("Clean artwork cache")
                                                            enabled: !backend.fetchingArtwork
                                                            implicitHeight: 32
                                                            cornerRadius: 16
                                                            fontSize: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.pruneArtworkCache()
                                                        }
                                                    }
                                                    ProgressBar {
                                                        visible: backend.fetchingArtwork && backend.artworkProgressTotal > 0
                                                        Layout.fillWidth: true
                                                        from: 0
                                                        to: Math.max(1, backend.artworkProgressTotal)
                                                        value: backend.artworkProgressCurrent
                                                    }
                                                }

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 1
                                                    color: Qt.alpha(win.selectionColor, 0.5)
                                                }

                                                // 2. Unknown album metadata matcher
                                                ColumnLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 8

                                                    Label {
                                                        text: qsTr("Unknown album matching")
                                                        font.pixelSize: 13
                                                        font.bold: true
                                                        color: win.appForeground
                                                    }
                                                    Label {
                                                        Layout.fillWidth: true
                                                        wrapMode: Text.Wrap
                                                        text: qsTr("Links tracks missing album or artist tags to their real album, year, track number, and cover art using duration-verified Deezer & iTunes lookups. Source files stay untouched.")
                                                        font.pixelSize: 11
                                                        color: win.mutedColor
                                                    }
                                                    Flow {
                                                        Layout.fillWidth: true
                                                        spacing: 8

                                                        SleekButton {
                                                            id: matchMetaBtn
                                                            variant: "subtle"
                                                            text: backend.matchingMetadata
                                                                  ? qsTr("Matching %1 / %2…").arg(backend.metadataProgressCurrent).arg(backend.metadataProgressTotal)
                                                                  : qsTr("Match unknown albums")
                                                            enabled: !backend.matchingMetadata && backend.totalTrackCount > 0
                                                            implicitHeight: 32
                                                            cornerRadius: 16
                                                            fontSize: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.matchUnknownAlbums()
                                                        }

                                                        SleekButton {
                                                            visible: backend.matchingMetadata
                                                            variant: "ghost"
                                                            text: qsTr("Cancel")
                                                            implicitHeight: 32
                                                            cornerRadius: 16
                                                            fontSize: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.cancelMetadataMatch()
                                                        }
                                                    }
                                                    ProgressBar {
                                                        visible: backend.matchingMetadata && backend.metadataProgressTotal > 0
                                                        Layout.fillWidth: true
                                                        from: 0
                                                        to: Math.max(1, backend.metadataProgressTotal)
                                                        value: backend.metadataProgressCurrent
                                                    }
                                                }

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 1
                                                    color: Qt.alpha(win.selectionColor, 0.5)
                                                }

                                                // 3. Synced lyrics via LRCLIB
                                                ColumnLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 8

                                                    RowLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 10

                                                        ColumnLayout {
                                                            Layout.fillWidth: true
                                                            spacing: 1
                                                            Label {
                                                                text: qsTr("Auto-fetch synced lyrics")
                                                                font.pixelSize: 13
                                                                font.bold: true
                                                                color: win.appForeground
                                                            }
                                                            Label {
                                                                Layout.fillWidth: true
                                                                wrapMode: Text.Wrap
                                                                text: qsTr("Automatically fetches timestamped live follow-along lyrics from LRCLIB when playing tracks without local .lrc files, caching them locally.")
                                                                font.pixelSize: 11
                                                                color: win.mutedColor
                                                            }
                                                        }

                                                        Switch {
                                                            checked: backend.autoFetchLyrics
                                                            focusPolicy: Qt.NoFocus
                                                            onToggled: backend.setAutoFetchLyrics(checked)
                                                        }
                                                    }

                                                    Flow {
                                                        Layout.fillWidth: true
                                                        spacing: 8

                                                        SleekButton {
                                                            id: fetchLyricsBatchBtn
                                                            variant: "subtle"
                                                            text: backend.fetchingLyricsBatch
                                                                  ? qsTr("Fetching lyrics %1 / %2…").arg(backend.lyricsProgressCurrent).arg(backend.lyricsProgressTotal)
                                                                  : qsTr("Fetch missing lyrics")
                                                            enabled: !backend.fetchingLyricsBatch && backend.totalTrackCount > 0
                                                            implicitHeight: 32
                                                            cornerRadius: 16
                                                            fontSize: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.fetchMissingLyrics()
                                                        }

                                                        SleekButton {
                                                            visible: backend.fetchingLyricsBatch
                                                            variant: "ghost"
                                                            text: qsTr("Cancel")
                                                            implicitHeight: 32
                                                            cornerRadius: 16
                                                            fontSize: 12
                                                            accentColor: win.appAccent
                                                            accentForeground: win.appAccentForeground
                                                            foregroundColor: win.appForeground
                                                            mutedColor: win.mutedColor
                                                            reducedMotion: backend.reducedMotion
                                                            onClicked: backend.cancelLyricsFetch()
                                                        }
                                                    }
                                                    ProgressBar {
                                                        visible: backend.fetchingLyricsBatch && backend.lyricsProgressTotal > 0
                                                        Layout.fillWidth: true
                                                        from: 0
                                                        to: Math.max(1, backend.lyricsProgressTotal)
                                                        value: backend.lyricsProgressCurrent
                                                    }
                                                }
                                            }
                                        }

                                        // Audio playback & output card
                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: audioCard.implicitHeight + 36
                                            radius: 10
                                            color: win.panelColor
                                            border.color: win.borderColor

                                            ColumnLayout {
                                                id: audioCard
                                                anchors.fill: parent
                                                anchors.margins: 18
                                                spacing: 14

                                                Label {
                                                    text: qsTr("Audio & playback")
                                                    font.pixelSize: 16
                                                    font.bold: true
                                                    color: win.appForeground
                                                }

                                                // Output device row
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 10

                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 1
                                                        Label {
                                                            text: qsTr("Output device")
                                                            font.pixelSize: 13
                                                            font.bold: true
                                                            color: win.appForeground
                                                        }
                                                        Label {
                                                            text: qsTr("Switches audio output live via PipeWire or PulseAudio.")
                                                            font.pixelSize: 11
                                                            color: win.mutedColor
                                                        }
                                                    }

                                                    ComboBox {
                                                        id: outputDeviceBox
                                                        Layout.preferredWidth: Math.min(260, Math.max(170, settingsCol.width * 0.34))
                                                        model: backend.outputDevices
                                                        textRole: "name"
                                                        currentIndex: backend.outputDeviceIndex
                                                        focusPolicy: Qt.NoFocus
                                                        Material.roundedScale: Material.SmallScale
                                                        onActivated: index => backend.setOutputDeviceByIndex(index)
                                                    }

                                                    SleekIconButton {
                                                        id: refreshOutBtn
                                                        Layout.preferredWidth: 30
                                                        Layout.preferredHeight: 30
                                                        iconName: "refresh"
                                                        iconSize: 14
                                                        tooltipText: qsTr("Refresh output devices")
                                                        accentColor: win.appAccent
                                                        foregroundColor: win.appAccent
                                                        mutedColor: win.mutedColor
                                                        reducedMotion: backend.reducedMotion
                                                        onClicked: backend.refreshOutputDevices()
                                                    }
                                                }

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 1
                                                    color: Qt.alpha(win.selectionColor, 0.5)
                                                }

                                                // Gapless playback toggle
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 10

                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 1
                                                        Label {
                                                            text: qsTr("Gapless playback")
                                                            font.pixelSize: 13
                                                            font.bold: true
                                                            color: win.appForeground
                                                        }
                                                        Label {
                                                            Layout.fillWidth: true
                                                            wrapMode: Text.Wrap
                                                            text: qsTr("Pre-queues the next track for seamless album transitions. Turning on crossfade disables gapless mode.")
                                                            font.pixelSize: 11
                                                            color: win.mutedColor
                                                        }
                                                    }

                                                    Switch {
                                                        checked: backend.gapless
                                                        focusPolicy: Qt.NoFocus
                                                        onToggled: backend.setGapless(checked)
                                                    }
                                                }

                                                // Crossfade slider
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 10

                                                    Label {
                                                        Layout.preferredWidth: 110
                                                        text: qsTr("Crossfade")
                                                        font.pixelSize: 13
                                                        color: win.appForeground
                                                    }

                                                    SleekSlider {
                                                        id: crossfadeSlider
                                                        Layout.fillWidth: true
                                                        accentColor: win.appAccent
                                                        trackColor: Qt.alpha(win.appForeground, 0.16)
                                                        from: 0
                                                        to: 12
                                                        stepSize: 0.5
                                                        focusPolicy: Qt.NoFocus
                                                        value: pressed ? value : backend.crossfadeSeconds
                                                        onMoved: backend.setCrossfadeSeconds(value)
                                                    }

                                                    Label {
                                                        Layout.preferredWidth: 52
                                                        horizontalAlignment: Text.AlignRight
                                                        text: backend.crossfadeSeconds > 0.1
                                                              ? backend.crossfadeSeconds.toFixed(1) + " s"
                                                              : qsTr("Off")
                                                        font.pixelSize: 12
                                                        color: backend.crossfadeSeconds > 0.1 ? win.appAccent : win.mutedColor
                                                    }
                                                }

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 1
                                                    color: Qt.alpha(win.selectionColor, 0.5)
                                                }

                                                // ReplayGain mode + preamp
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 8

                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 1
                                                        Label {
                                                            text: qsTr("ReplayGain")
                                                            font.pixelSize: 13
                                                            font.bold: true
                                                            color: win.appForeground
                                                        }
                                                        Label {
                                                            text: qsTr("Normalizes loudness using embedded ReplayGain tags with peak limiting.")
                                                            font.pixelSize: 11
                                                            color: win.mutedColor
                                                        }
                                                    }

                                                    Row {
                                                        spacing: 5
                                                        Repeater {
                                                            model: [
                                                                { id: "off", label: qsTr("Off") },
                                                                { id: "track", label: qsTr("Track") },
                                                                { id: "album", label: qsTr("Album") }
                                                            ]
                                                            delegate: SleekButton {
                                                                required property var modelData
                                                                variant: "pill"
                                                                text: modelData.label
                                                                active: backend.replayGainMode === modelData.id
                                                                implicitHeight: 28
                                                                fontSize: 11
                                                                horizontalPadding: 11
                                                                accentColor: win.appAccent
                                                                accentForeground: win.appAccentForeground
                                                                foregroundColor: win.appForeground
                                                                mutedColor: win.mutedColor
                                                                reducedMotion: backend.reducedMotion
                                                                onClicked: backend.setReplayGainMode(modelData.id)
                                                            }
                                                        }
                                                    }
                                                }

                                                RowLayout {
                                                    visible: backend.replayGainMode !== "off"
                                                    Layout.fillWidth: true
                                                    spacing: 10

                                                    Label {
                                                        Layout.preferredWidth: 110
                                                        text: qsTr("Preamp")
                                                        font.pixelSize: 13
                                                        color: win.appForeground
                                                    }

                                                    SleekSlider {
                                                        id: preampSlider
                                                        Layout.fillWidth: true
                                                        accentColor: win.appAccent
                                                        trackColor: Qt.alpha(win.appForeground, 0.16)
                                                        from: -12
                                                        to: 12
                                                        stepSize: 0.5
                                                        focusPolicy: Qt.NoFocus
                                                        value: pressed ? value : backend.replayGainPreamp
                                                        onMoved: backend.setReplayGainPreamp(value)
                                                    }

                                                    Label {
                                                        Layout.preferredWidth: 52
                                                        horizontalAlignment: Text.AlignRight
                                                        text: (backend.replayGainPreamp > 0.05 ? "+" : "") + backend.replayGainPreamp.toFixed(1) + " dB"
                                                        font.pixelSize: 12
                                                        color: win.mutedColor
                                                    }
                                                }
                                            }
                                        }

                                        // Equalizer card
                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: settingsEq.implicitHeight + 36
                                            radius: 10
                                            color: win.panelColor
                                            border.color: win.borderColor

                                            EqualizerPanel {
                                                id: settingsEq
                                                anchors.fill: parent
                                                anchors.margins: 18
                                                appAccent: win.appAccent
                                                mutedColor: win.mutedColor
                                            }
                                        }

                                        // Experience & notifications card
                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: expCard.implicitHeight + 36
                                            radius: 10
                                            color: win.panelColor
                                            border.color: win.borderColor

                                            ColumnLayout {
                                                id: expCard
                                                anchors.fill: parent
                                                anchors.margins: 18
                                                spacing: 12

                                                Label {
                                                    text: qsTr("Experience")
                                                    font.pixelSize: 16
                                                    font.bold: true
                                                    color: win.appForeground
                                                }

                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 10
                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 1
                                                        Label {
                                                            text: qsTr("Desktop notifications")
                                                            font.pixelSize: 13
                                                            font.bold: true
                                                            color: win.appForeground
                                                        }
                                                        Label {
                                                            Layout.fillWidth: true
                                                            wrapMode: Text.Wrap
                                                            text: qsTr("Announces track changes with cover art when Omelody is in the background.")
                                                            font.pixelSize: 11
                                                            color: win.mutedColor
                                                        }
                                                    }
                                                    Switch {
                                                        checked: backend.notificationsEnabled
                                                        focusPolicy: Qt.NoFocus
                                                        onToggled: backend.setNotificationsEnabled(checked)
                                                    }
                                                }

                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 10
                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 1
                                                        Label {
                                                            text: qsTr("Reduced motion")
                                                            font.pixelSize: 13
                                                            font.bold: true
                                                            color: win.appForeground
                                                        }
                                                        Label {
                                                            Layout.fillWidth: true
                                                            wrapMode: Text.Wrap
                                                            text: qsTr("Calms visualizer frame rate and shader animation speed.")
                                                            font.pixelSize: 11
                                                            color: win.mutedColor
                                                        }
                                                    }
                                                    Switch {
                                                        checked: backend.reducedMotion
                                                        focusPolicy: Qt.NoFocus
                                                        onToggled: backend.setReducedMotion(checked)
                                                    }
                                                }

                                                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: win.borderColor }

                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 2
                                                        Label { text: qsTr("Setup walkthrough"); color: win.appForeground; font.bold: true }
                                                        Label {
                                                            text: qsTr("Re-open the quick setup wizard for library, privacy, and theme defaults")
                                                            color: win.mutedColor
                                                            font.pixelSize: 12
                                                            wrapMode: Text.WordWrap
                                                            Layout.fillWidth: true
                                                        }
                                                    }
                                                    SleekButton {
                                                        variant: "subtle"
                                                        text: qsTr("Run setup walkthrough")
                                                        implicitHeight: 32
                                                        cornerRadius: 8
                                                        fontSize: 12
                                                        boldText: true
                                                        accentColor: win.appAccent
                                                        accentForeground: win.appAccentForeground
                                                        foregroundColor: win.appForeground
                                                        mutedColor: win.mutedColor
                                                        reducedMotion: backend.reducedMotion
                                                        onClicked: {
                                                            win.settingsOpen = false
                                                            win.onboardingOpen = true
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

                // Queue side pane
                Rectangle {
                    id: queuePane
                    objectName: "queuePane"
                    visible: win.queueOpen && !win.fullscreenVisualizer
                    Layout.preferredWidth: win.rightPaneWidth
                    Layout.fillHeight: true
                    color: win.panelColor
                    onVisibleChanged: {
                        if (visible) {
                            if (!backend.reducedMotion)
                                queueFadeAnim.restart()
                            if (backend.currentQueueIndex >= 0 && backend.currentQueueIndex < queueList.count)
                                Qt.callLater(() => queueList.positionViewAtIndex(backend.currentQueueIndex, ListView.Beginning))
                        }
                    }
                    NumberAnimation { id: queueFadeAnim; target: queuePane; property: "opacity"; from: 0.0; to: 1.0; duration: 160; easing.type: Easing.OutCubic }
                    Behavior on Layout.preferredWidth { NumberAnimation { duration: win.uiAnimMs; easing.type: Easing.OutCubic } }

                    Rectangle {
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.left: parent.left
                        width: 1
                        color: win.borderColor
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 18
                        spacing: 12

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label {
                                text: qsTr("Up next")
                                font.pixelSize: 15
                                font.bold: true
                                color: win.appForeground
                            }
                            Rectangle {
                                visible: backend.shuffle
                                implicitWidth: shuffleTagLbl.implicitWidth + 12
                                implicitHeight: 20
                                radius: 10
                                color: Qt.alpha(win.appAccent, 0.16)
                                border.color: Qt.alpha(win.appAccent, 0.4)
                                Label {
                                    id: shuffleTagLbl
                                    anchors.centerIn: parent
                                    text: qsTr("Shuffle")
                                    font.pixelSize: 10
                                    font.bold: true
                                    color: win.appAccent
                                }
                            }
                            Item { Layout.fillWidth: true }
                            SleekButton {
                                variant: "ghost"
                                text: qsTr("Clear")
                                enabled: backend.queueModel.count > 0
                                implicitHeight: 26
                                fontSize: 11
                                accentColor: win.appAccent
                                accentForeground: win.appAccentForeground
                                foregroundColor: win.appForeground
                                mutedColor: win.mutedColor
                                reducedMotion: backend.reducedMotion
                                onClicked: backend.clearQueue()
                            }
                            SleekIconButton {
                                Layout.preferredWidth: 26
                                Layout.preferredHeight: 26
                                iconName: "close"
                                iconSize: 14
                                accentColor: win.appAccent
                                foregroundColor: win.appForeground
                                mutedColor: win.mutedColor
                                reducedMotion: backend.reducedMotion
                                onClicked: win.queueOpen = false
                            }
                        }

                        ListView {
                            id: queueList
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            interactive: false
                            boundsBehavior: Flickable.StopAtBounds
                            model: backend.queueModel
                            spacing: 2
                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                            SmoothWheelScroll {
                                flickable: queueList
                                stepSize: 200
                                duration: 165
                                reducedMotion: backend.reducedMotion
                            }

                            delegate: Rectangle {
                                id: qRow
                                required property int index
                                required property var queueItemId
                                required property string title
                                required property string artist
                                readonly property bool current: queueItemId === backend.currentQueueItemId
                                readonly property bool played: backend.currentQueueIndex >= 0 && index < backend.currentQueueIndex

                                width: ListView.view.width
                                height: 48
                                radius: 6
                                opacity: played ? 0.52 : 1.0
                                color: current ? Qt.alpha(win.appAccent, 0.16)
                                               : (qHover.hovered ? Qt.alpha(win.selectionColor, 0.45) : "transparent")
                                Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 120 } }

                                HoverHandler { id: qHover }

                                DropArea {
                                    id: qDrop
                                    anchors.fill: parent
                                    keys: ["queue-item"]
                                    onDropped: function(drop) {
                                        const dragId = drop.source ? drop.source.dragQueueItemId : 0
                                        if (dragId > 0)
                                            backend.moveQueueItem(dragId, qRow.index)
                                        drop.accept()
                                    }
                                }

                                Rectangle {
                                    visible: qDrop.containsDrag
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    height: 2
                                    radius: 1
                                    color: win.appAccent
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 4
                                    spacing: 4

                                    Item {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true

                                        MouseArea {
                                            id: qRowMouse
                                            anchors.fill: parent
                                            preventStealing: true
                                            cursorShape: dragging ? Qt.ClosedHandCursor : Qt.PointingHandCursor
                                            property real pressX: 0
                                            property real pressY: 0
                                            property bool dragging: false
                                            onPressed: mouse => { pressX = mouse.x; pressY = mouse.y; dragging = false }
                                            onPositionChanged: mouse => {
                                                if (!(mouse.buttons & Qt.LeftButton))
                                                    return
                                                const dx = mouse.x - pressX
                                                const dy = mouse.y - pressY
                                                if (!dragging && (dx * dx + dy * dy) > 49) {
                                                    dragging = true
                                                    const pt = qRowMouse.mapToItem(null, mouse.x, mouse.y)
                                                    win.startQueueDrag(qRow.queueItemId, qRow.title, pt.x, pt.y)
                                                }
                                                if (dragging) {
                                                    const pt = qRowMouse.mapToItem(null, mouse.x, mouse.y)
                                                    win.moveDrag(pt.x, pt.y)
                                                }
                                            }
                                            onReleased: {
                                                if (dragging) {
                                                    dragging = false
                                                    win.endDrag()
                                                } else {
                                                    backend.playQueueItem(qRow.queueItemId)
                                                }
                                            }
                                            onCanceled: {
                                                if (dragging) {
                                                    dragging = false
                                                    win.endDrag()
                                                }
                                            }
                                        }

                                        ColumnLayout {
                                            anchors.fill: parent
                                            spacing: 1

                                            Label {
                                                Layout.fillWidth: true
                                                text: qRow.title
                                                font.pixelSize: 12
                                                font.bold: qRow.current
                                                color: qRow.current ? win.appAccent : win.appForeground
                                                elide: Text.ElideRight
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                text: qRow.artist !== "" ? qRow.artist : qsTr("Unknown artist")
                                                font.pixelSize: 10
                                                color: win.mutedColor
                                                elide: Text.ElideRight
                                            }
                                        }
                                    }

                                    SleekIconButton {
                                        Layout.preferredWidth: 24
                                        Layout.preferredHeight: 24
                                        enabled: qRow.index > 0
                                        iconName: "arrow-up"
                                        iconSize: 12
                                        accentColor: win.appAccent
                                        foregroundColor: win.appForeground
                                        mutedColor: win.mutedColor
                                        reducedMotion: backend.reducedMotion
                                        onClicked: backend.moveQueueItem(qRow.queueItemId, qRow.index - 1)
                                    }
                                    SleekIconButton {
                                        Layout.preferredWidth: 24
                                        Layout.preferredHeight: 24
                                        enabled: qRow.index + 1 < queueList.count
                                        iconName: "arrow-down"
                                        iconSize: 12
                                        accentColor: win.appAccent
                                        foregroundColor: win.appForeground
                                        mutedColor: win.mutedColor
                                        reducedMotion: backend.reducedMotion
                                        onClicked: backend.moveQueueItem(qRow.queueItemId, qRow.index + 1)
                                    }
                                    SleekIconButton {
                                        Layout.preferredWidth: 24
                                        Layout.preferredHeight: 24
                                        iconName: "close"
                                        iconSize: 12
                                        accentColor: win.appAccent
                                        foregroundColor: win.appForeground
                                        mutedColor: win.mutedColor
                                        reducedMotion: backend.reducedMotion
                                        onClicked: backend.removeQueueItem(qRow.queueItemId)
                                    }
                                }
                            }
                        }

                        Label {
                            visible: queueList.count === 0
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("Your queue is empty")
                            color: win.mutedColor
                            font.pixelSize: 12
                        }
                    }
                }
            }

            // Bottom player bar (docks into Home's top player pane on Home, pulls back up on other tabs)
            Rectangle {
                id: playerBar
                objectName: "playerBar"
                readonly property bool ribbonAvailable: !win.homePlayerDocked && !win.visualizerOpen && !win.fullscreenVisualizer && !(win.nowPlayingOpen && win.nowPlayingVisualizer) && !win.miniPlayer && win.visible
                readonly property bool ribbonLive: ribbonAvailable && backend.playing
                property bool ribbonSettling: false
                onRibbonLiveChanged: {
                    if (!ribbonLive && ribbonAvailable && backend.playbackStatus === "paused" && !backend.reducedMotion) {
                        ribbonSettling = true
                        ribbonSettleTimer.restart()
                    } else {
                        ribbonSettleTimer.stop()
                        ribbonSettling = false
                    }
                }
                visible: !win.fullscreenVisualizer
                enabled: !win.homePlayerDocked
                z: 10
                Layout.fillWidth: true
                Layout.preferredHeight: win.homePlayerDocked ? 0 : 92
                opacity: win.homePlayerDocked ? 0.0 : 1.0
                clip: true
                color: win.panelColor

                Behavior on Layout.preferredHeight {
                    NumberAnimation {
                        duration: win.uiAnimMs
                        easing.type: Easing.OutCubic
                    }
                }
                Behavior on opacity {
                    NumberAnimation {
                        duration: win.uiAnimMs
                        easing.type: Easing.OutCubic
                    }
                }

                Timer {
                    id: ribbonSettleTimer
                    interval: 360
                    onTriggered: playerBar.ribbonSettling = false
                }

                Row {
                    id: pausedRibbon
                    objectName: "pausedPlayerRibbon"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 2
                    opacity: playerBar.ribbonAvailable && backend.playbackStatus === "paused"
                             && backend.hasCurrentTrack ? (win.appLight ? 0.24 : 0.36) : 0
                    visible: opacity > 0.001
                    Behavior on opacity {
                        NumberAnimation { duration: backend.reducedMotion ? 0 : 360; easing.type: Easing.OutCubic }
                    }
                    Repeater {
                        model: 48
                        delegate: Item {
                            required property int index
                            width: pausedRibbon.width / 48
                            height: pausedRibbon.height
                            Rectangle {
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: Math.max(2, parent.width * 0.52)
                                height: parent.height
                                radius: 1
                                color: miniBarVisualizer.primaryColor
                                opacity: 0.28 * (0.25 + 0.75 * Math.cos(Math.abs(index - 23.5) / 23.5 * 1.38))
                            }
                        }
                    }
                }

                VisualizerView {
                    id: miniBarVisualizer
                    objectName: "miniBarVisualizer"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 36
                    miniMode: true
                    engine: backend.audioEngine
                    accent: backend.visualizerPalette === "theme"
                            ? win.appAccent
                            : (backend.currentArtworkAccent !== "" ? backend.currentArtworkAccent : win.appAccent)
                    background: "transparent"
                    colorPalette: backend.visualizerPalette
                    customColor: backend.visualizerCustomColor
                    sensitivity: backend.visualizerSensitivity
                    reducedMotion: backend.reducedMotion
                    active: playerBar.ribbonLive || playerBar.ribbonSettling
                    opacity: playerBar.ribbonLive ? (win.appLight ? 0.24 : 0.36) : 0.0
                    visible: opacity > 0.01

                    Behavior on opacity {
                        NumberAnimation {
                            duration: backend.reducedMotion ? 0 : 360
                            easing.type: Easing.OutCubic
                        }
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 1
                    color: win.borderColor
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: win.compactLayout ? 12 : 18
                    anchors.rightMargin: win.compactLayout ? 12 : 18
                    spacing: win.compactLayout ? 10 : 18

                    // Now playing clickable area (toggles Now Playing detail pane)
                    Rectangle {
                        Layout.preferredWidth: Math.max(168, Math.min(286, win.width * 0.24))
                        Layout.preferredHeight: 62
                        radius: 8
                        color: npBarHover.hovered ? Qt.alpha(win.selectionColor, 0.4) : "transparent"
                        Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 130 } }

                        HoverHandler { id: npBarHover }
                        MouseArea {
                            anchors.fill: parent
                            objectName: "playerTrackArea"
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            cursorShape: Qt.PointingHandCursor
                            onClicked: mouse => {
                                if (mouse.button === Qt.RightButton)
                                    win.openCurrentTrackMenu()
                                else
                                    win.toggleNowPlaying()
                            }
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 4
                            anchors.rightMargin: 6
                            spacing: 12

                            CoverArt {
                                Layout.preferredWidth: 52
                                Layout.preferredHeight: 52
                                artworkUrl: backend.currentArtworkUrl
                                accentColor: backend.currentArtworkAccent
                                fallbackAccent: win.appAccent
                                cornerRadius: 6
                                glyphSize: 20
                                decodeSize: 104
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Label {
                                    objectName: "nowPlayingTitle"
                                    Layout.fillWidth: true
                                    text: backend.hasCurrentTrack ? backend.currentTitle : qsTr("Nothing playing")
                                    font.pixelSize: 13
                                    font.bold: true
                                    color: win.appForeground
                                    elide: Text.ElideRight
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6

                                    Label {
                                        Layout.fillWidth: true
                                        text: backend.hasCurrentTrack
                                              ? (backend.currentArtist !== "" ? backend.currentArtist : qsTr("Unknown artist"))
                                              : qsTr("Choose a track from your library")
                                        font.pixelSize: 11
                                        color: win.mutedColor
                                        elide: Text.ElideRight
                                    }

                                    Rectangle {
                                        visible: !win.compactLayout && backend.hasCurrentTrack && backend.currentAudioBadge !== ""
                                        implicitWidth: barAudioLbl.implicitWidth + 10
                                        implicitHeight: 16
                                        radius: 8
                                        color: backend.currentIsLossless
                                               ? Qt.alpha(win.appAccent, 0.16)
                                               : Qt.alpha(win.appForeground, 0.08)
                                        border.color: backend.currentIsLossless
                                                      ? Qt.alpha(win.appAccent, 0.36)
                                                      : Qt.alpha(win.appForeground, 0.12)

                                        Label {
                                            id: barAudioLbl
                                            anchors.centerIn: parent
                                            text: backend.currentCodec !== "" ? backend.currentCodec.toUpperCase() : backend.currentAudioBadge
                                            font.pixelSize: 9
                                            font.bold: true
                                            color: backend.currentIsLossless ? win.appAccent : win.mutedColor
                                        }
                                    }
                                }
                            }

                            Icon {
                                visible: backend.hasCurrentTrack
                                name: win.nowPlayingOpen ? "chevron-down" : "chevron-up"
                                size: 15
                                strokeWidth: 2.0
                                color: win.nowPlayingOpen || npBarHover.hovered ? win.appAccent : win.mutedColor
                                Layout.alignment: Qt.AlignVCenter
                                Layout.rightMargin: 2
                            }
                        }
                    }

                    SleekIconButton {
                        objectName: "playerFavoriteButton"
                        Layout.preferredWidth: 32
                        Layout.preferredHeight: 32
                        enabled: backend.currentTrackInLibrary
                        focusPolicy: Qt.TabFocus
                        iconName: backend.currentTrackFavorite ? "heart-filled" : "heart"
                        active: backend.currentTrackFavorite
                        tooltipText: active ? qsTr("Remove from favorites") : qsTr("Add to favorites")
                        Accessible.name: tooltipText
                        accentColor: win.appAccent
                        foregroundColor: win.appForeground
                        mutedColor: win.mutedColor
                        reducedMotion: backend.reducedMotion
                        onClicked: backend.toggleFavorite(backend.currentTrackId)
                    }

                    // Center transport + SleekSlider seek bar
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 8
                        Layout.bottomMargin: 8
                        spacing: 4

                        RowLayout {
                            Layout.alignment: Qt.AlignHCenter
                            spacing: win.compactLayout ? 6 : 10

                            SleekIconButton {
                                id: shuffleBtn
                                Layout.preferredWidth: 32
                                Layout.preferredHeight: 32
                                iconName: "shuffle"
                                iconSize: 15
                                active: backend.shuffle
                                tooltipText: qsTr("Shuffle")
                                accentColor: win.appAccent
                                foregroundColor: win.appForeground
                                mutedColor: win.mutedColor
                                reducedMotion: backend.reducedMotion
                                onClicked: backend.toggleShuffle()
                            }

                            SleekIconButton {
                                id: prevBtn
                                Layout.preferredWidth: 32
                                Layout.preferredHeight: 32
                                enabled: backend.hasCurrentTrack
                                iconName: "prev"
                                iconSize: 15
                                tooltipText: qsTr("Previous")
                                accentColor: win.appAccent
                                foregroundColor: win.appForeground
                                mutedColor: win.appForeground
                                reducedMotion: backend.reducedMotion
                                onClicked: backend.previousTrack()
                            }

                            AbstractButton {
                                id: playPauseBtn
                                objectName: "playPauseBtn"
                                implicitWidth: 38
                                implicitHeight: 38
                                Layout.minimumWidth: 38
                                Layout.preferredWidth: 38
                                Layout.maximumWidth: 38
                                Layout.preferredHeight: 38
                                enabled: backend.hasCurrentTrack || backend.totalTrackCount > 0
                                focusPolicy: Qt.NoFocus
                                hoverEnabled: true
                                scale: down && enabled ? 0.92 : (hovered && enabled ? 1.06 : 1.0)
                                Behavior on scale {
                                    NumberAnimation {
                                        duration: backend.reducedMotion ? 0 : 120
                                        easing.type: Easing.OutCubic
                                    }
                                }
                                HoverHandler { cursorShape: playPauseBtn.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
                                background: Rectangle {
                                    radius: 19
                                    color: playPauseBtn.enabled
                                           ? (playPauseBtn.hovered ? Qt.lighter(win.appAccent, 1.08) : win.appAccent)
                                           : win.selectionColor
                                    Behavior on color { ColorAnimation { duration: backend.reducedMotion ? 0 : 130 } }
                                }
                                contentItem: Item {
                                    Icon {
                                        anchors.centerIn: parent
                                        anchors.horizontalCenterOffset: backend.playing ? 0 : 1
                                        name: backend.playing ? "pause" : "play"
                                        size: 16
                                        color: playPauseBtn.enabled ? win.appAccentForeground : win.mutedColor
                                    }
                                }
                                onClicked: backend.togglePlayback()
                            }

                            SleekIconButton {
                                id: nextBtn
                                Layout.preferredWidth: 32
                                Layout.preferredHeight: 32
                                enabled: backend.hasCurrentTrack
                                iconName: "next"
                                iconSize: 15
                                tooltipText: qsTr("Next")
                                accentColor: win.appAccent
                                foregroundColor: win.appForeground
                                mutedColor: win.appForeground
                                reducedMotion: backend.reducedMotion
                                onClicked: backend.nextTrack()
                            }

                            SleekIconButton {
                                id: repeatBtn
                                Layout.preferredWidth: 32
                                Layout.preferredHeight: 32
                                iconName: backend.repeatMode === "one" ? "repeat-one" : "repeat"
                                iconSize: 15
                                active: backend.repeatMode !== "off"
                                tooltipText: qsTr("Repeat")
                                accentColor: win.appAccent
                                foregroundColor: win.appForeground
                                mutedColor: win.mutedColor
                                reducedMotion: backend.reducedMotion
                                onClicked: backend.cycleRepeat()
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            Label {
                                Layout.preferredWidth: 40
                                horizontalAlignment: Text.AlignRight
                                verticalAlignment: Text.AlignVCenter
                                text: win.formatTime(seekSlider.pressed ? seekSlider.value : backend.positionSeconds)
                                font.pixelSize: 11
                                color: win.mutedColor
                            }

                            SleekSlider {
                                id: seekSlider
                                Layout.fillWidth: true
                                Layout.preferredHeight: 22
                                accentColor: win.appAccent
                                trackColor: Qt.alpha(win.appForeground, 0.16)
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
                                Layout.preferredWidth: 40
                                verticalAlignment: Text.AlignVCenter
                                text: win.formatTime(backend.durationSeconds > 0 ? backend.durationSeconds : -1)
                                font.pixelSize: 11
                                color: win.mutedColor
                            }
                        }
                    }

                    // Right tools: spacious stage controls | output & queue
                    RowLayout {
                        Layout.alignment: Qt.AlignRight
                        spacing: win.compactLayout ? 4 : 8

                        SleekIconButton {
                            id: lyricsBarBtn
                            Layout.preferredWidth: 34
                            Layout.preferredHeight: 34
                            iconName: "lyrics"
                            iconSize: 15
                            active: win.lyricsOpen
                            tooltipText: qsTr("Lyrics") + " (L)"
                            accentColor: win.appAccent
                            foregroundColor: win.appForeground
                            mutedColor: win.mutedColor
                            reducedMotion: backend.reducedMotion
                            onClicked: win.toggleLyrics()
                        }

                        SleekIconButton {
                            id: visualizerBarBtn
                            objectName: "visualizerBarBtn"
                            Layout.preferredWidth: 34
                            Layout.preferredHeight: 34
                            iconName: "waveform"
                            iconSize: 15
                            active: win.visualizerOpen || win.fullscreenVisualizer || (win.nowPlayingOpen && win.nowPlayingVisualizer)
                            tooltipText: qsTr("Visualizer") + " (V)"
                            accentColor: win.appAccent
                            foregroundColor: win.appForeground
                            mutedColor: win.mutedColor
                            reducedMotion: backend.reducedMotion
                            onClicked: win.toggleVisualizer()
                        }

                        SleekIconButton {
                            id: eqBarBtn
                            Layout.preferredWidth: 34
                            Layout.preferredHeight: 34
                            iconName: "eq"
                            iconSize: 15
                            active: backend.eqEnabled
                            tooltipText: qsTr("Equalizer")
                            accentColor: win.appAccent
                            foregroundColor: win.appForeground
                            mutedColor: win.mutedColor
                            reducedMotion: backend.reducedMotion
                            onClicked: eqPopup.opened ? eqPopup.close() : eqPopup.open()
                        }

                        SleekIconButton {
                            id: miniBarBtn
                            Layout.preferredWidth: 34
                            Layout.preferredHeight: 34
                            iconName: "mini"
                            iconSize: 15
                            tooltipText: qsTr("Mini-player")
                            accentColor: win.appAccent
                            foregroundColor: win.appAccent
                            mutedColor: win.mutedColor
                            reducedMotion: backend.reducedMotion
                            onClicked: win.toggleMiniPlayer()
                        }

                        Rectangle {
                            visible: !win.compactLayout
                            Layout.preferredWidth: 1
                            Layout.preferredHeight: 18
                            color: win.borderColor
                        }

                        SleekIconButton {
                            id: muteBtn
                            Layout.preferredWidth: 34
                            Layout.preferredHeight: 34
                            iconName: backend.muted || backend.volume <= 0.001 ? "volume-muted" : "volume"
                            iconSize: 15
                            tooltipText: backend.muted ? qsTr("Unmute") : qsTr("Mute")
                            accentColor: win.appAccent
                            foregroundColor: win.appForeground
                            mutedColor: backend.muted ? win.mutedColor : win.appForeground
                            reducedMotion: backend.reducedMotion
                            onClicked: backend.toggleMute()
                        }

                        SleekSlider {
                            id: volumeSlider
                            Layout.preferredWidth: win.compactLayout ? 64 : 96
                            Layout.maximumWidth: 104
                            Layout.minimumWidth: 56
                            accentColor: win.appAccent
                            trackColor: Qt.alpha(win.appForeground, 0.16)
                            from: 0
                            to: 1
                            focusPolicy: Qt.NoFocus
                            value: pressed ? value : (backend.muted ? 0 : backend.volume)
                            onMoved: backend.setVolume(value)
                        }

                        SleekButton {
                            id: queueBtn
                            objectName: "queueBtn"
                            variant: "pill"
                            active: win.queueOpen || win.nowPlayingOpen
                            iconName: "queue"
                            iconSize: 13
                            text: String(backend.queueModel.count)
                            implicitHeight: 30
                            fontSize: 11
                            horizontalPadding: 11
                            accentColor: win.appAccent
                            accentForeground: win.appAccentForeground
                            foregroundColor: win.appForeground
                            mutedColor: win.mutedColor
                            reducedMotion: backend.reducedMotion
                            onClicked: win.toggleQueue()
                        }
                    }
                }
            }
        }

        // YouTube Music-style expandable Now Playing + Stylized Queue sheet rising smoothly from the bottom player bar
        Loader {
            id: nowPlayingPaneLoader
            objectName: "nowPlayingPane"
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.bottomMargin: playerBar.visible ? playerBar.height : 0
            z: 40
            active: win.nowPlayingOpen && !win.fullscreenVisualizer
            visible: active

            sourceComponent: NowPlayingPane {
                id: nowPlayingPaneItem
                anchors.fill: parent
                appBackground: win.appBackground
                panelColor: win.panelColor
                surfaceColor: win.surfaceColor
                borderColor: win.borderColor
                appAccent: win.appAccent
                appAccentForeground: win.appAccentForeground
                appForeground: win.appForeground
                mutedColor: win.mutedColor
                appLight: win.appLight
                compactLayout: win.compactLayout
                activeTab: win.nowPlayingTab
                onActiveTabChanged: win.nowPlayingTab = activeTab
                visualizerMode: win.nowPlayingVisualizer
                onVisualizerModeChanged: win.nowPlayingVisualizer = visualizerMode
                windowActive: win.visible && !win.miniPlayer
                Component.onCompleted: {
                    if (!backend.reducedMotion) {
                        npSheetAnim.restart()
                    }
                }
                ParallelAnimation {
                    id: npSheetAnim
                    NumberAnimation {
                        target: nowPlayingPaneItem
                        property: "opacity"
                        from: 0.0
                        to: 1.0
                        duration: 200
                        easing.type: Easing.OutCubic
                    }
                    NumberAnimation {
                        target: nowPlayingPaneItem
                        property: "y"
                        from: 48
                        to: 0
                        duration: 240
                        easing.type: Easing.OutCubic
                    }
                }
                onCloseRequested: win.nowPlayingOpen = false
                onOpenEqRequested: eqPopup.open()
                onOpenFullscreenVisualizerRequested: {
                    win.nowPlayingOpen = false
                    win.visualizerOpen = true
                    win.fullscreenVisualizer = true
                }
                onOpenInfoRequested: trackId => trackInfoDialog.openForTrack(trackId)
                onOpenArtistRequested: artist => win.goToArtist(artist)
                onOpenAlbumRequested: (title, artist) => win.goToAlbum(title, artist)
                onContextMenuRequested: win.openCurrentTrackMenu()
            }
        }
    }

    // Add-to-playlist popup
    Popup {
        id: playlistPickerPopup
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        Overlay.modal: Rectangle { color: Qt.alpha("#000000", win.appLight ? 0.34 : 0.60) }
        padding: 18
        background: Rectangle {
            color: win.appBackground
            border.color: win.selectionColor
            radius: Math.max(8, theme.radius)
        }

        ColumnLayout {
            implicitWidth: 280
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Add to playlist")
                font.pixelSize: 16
                font.bold: true
                color: win.appForeground
            }

            ListView {
                id: pickPlaylistList
                visible: backend.playlistsModel.count > 0
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(220, Math.max(44, count * 40))
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: backend.playlistsModel

                SmoothWheelScroll {
                    flickable: pickPlaylistList
                    stepSize: 180
                    duration: 160
                    reducedMotion: backend.reducedMotion
                }
                delegate: SleekButton {
                    id: pickPlBtn
                    required property var playlistId
                    required property string name
                    width: ListView.view.width
                    variant: "ghost"
                    text: pickPlBtn.name
                    implicitHeight: 34
                    fontSize: 12
                    accentColor: win.appAccent
                    accentForeground: win.appAccentForeground
                    foregroundColor: win.appForeground
                    mutedColor: win.appForeground
                    reducedMotion: backend.reducedMotion
                    onClicked: {
                        if (win.pendingPlaylistTrackIds && win.pendingPlaylistTrackIds.length > 0)
                            backend.addTracksToPlaylist(pickPlBtn.playlistId, win.pendingPlaylistTrackIds)
                        else if (win.pendingPlaylistTrackId > 0)
                            backend.addToPlaylist(pickPlBtn.playlistId, win.pendingPlaylistTrackId)
                        playlistPickerPopup.close()
                    }
                }
            }

            Label {
                visible: backend.playlistsModel.count === 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("No playlists yet. Create one first.")
                font.pixelSize: 12
                color: win.mutedColor
            }

            RowLayout {
                Layout.fillWidth: true
                SleekButton {
                    variant: "primary"
                    text: qsTr("+ New playlist")
                    implicitHeight: 30
                    cornerRadius: 15
                    fontSize: 12
                    accentColor: win.appAccent
                    accentForeground: win.appAccentForeground
                    foregroundColor: win.appForeground
                    mutedColor: win.mutedColor
                    reducedMotion: backend.reducedMotion
                    onClicked: {
                        playlistPickerPopup.close()
                        newPlaylistDialog.open()
                    }
                }
                Item { Layout.fillWidth: true }
                SleekButton {
                    variant: "ghost"
                    text: qsTr("Close")
                    implicitHeight: 30
                    cornerRadius: 15
                    fontSize: 12
                    accentColor: win.appAccent
                    accentForeground: win.appAccentForeground
                    foregroundColor: win.appForeground
                    mutedColor: win.mutedColor
                    reducedMotion: backend.reducedMotion
                    onClicked: playlistPickerPopup.close()
                }
            }
        }
    }

    Dialog {
        id: youtubeFailuresDialog
        objectName: "importFailuresDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        Overlay.modal: Rectangle { color: Qt.alpha("#000000", win.appLight ? 0.34 : 0.60) }
        padding: 24
        background: Rectangle {
            color: win.appBackground
            border.color: win.borderColor
            border.width: 1
            radius: Math.max(16, theme.radius)
        }
        ColumnLayout {
            width: Math.max(240, Math.min(600, win.width - 100))
            spacing: 12
            Label { text: qsTr("Import report"); color: win.appForeground; font.pixelSize: 19; font.bold: true }
            Label {
                Layout.fillWidth: true
                text: qsTr("Downloader errors may identify tracks by video ID rather than title. This report stays in memory until the next import or app exit; it may contain private links. Up to 200 errors are shown.")
                wrapMode: Text.WordWrap
                color: win.appForeground
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(100, Math.min(300, win.height - 300))
                clip: true
                TextArea {
                    objectName: "importFailuresText"
                    text: backend.youtubeImportFailures
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    color: win.appForeground
                }
            }
            SleekButton {
                Layout.alignment: Qt.AlignRight
                text: qsTr("Close")
                accentColor: win.appAccent
                accentForeground: win.appAccentForeground
                foregroundColor: win.appForeground
                mutedColor: win.mutedColor
                reducedMotion: backend.reducedMotion
                onClicked: youtubeFailuresDialog.close()
            }
        }
    }

    Dialog {
        id: youtubeImportDialog
        objectName: "youtubeImportDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        Overlay.modal: Rectangle { color: Qt.alpha("#000000", win.appLight ? 0.34 : 0.60) }
        padding: 24
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: win.appBackground
            border.color: win.borderColor
            border.width: 1
            radius: Math.max(16, theme.radius)
        }
        onOpened: {
            youtubeUrlField.text = ""
            youtubeNameField.text = ""
            youtubeFolderField.text = backend.defaultMusicDirectory
            youtubeCreatePlaylist.checked = false
            youtubeUrlField.forceActiveFocus()
        }
        onAccepted: backend.importYoutubePlaylist(youtubeUrlField.text, youtubeNameField.text, youtubeFolderField.text,
                                                  youtubeCreatePlaylist.visible && youtubeCreatePlaylist.checked ? "playlist" : "songs")
        Connections {
            target: backend
            function onYoutubeDestinationChanged() {
                if (youtubeImportDialog.opened)
                    youtubeFolderField.text = backend.youtubeDestination
            }
        }
        ColumnLayout {
            implicitWidth: Math.max(280, Math.min(480, win.width - 100))
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Rectangle {
                    Layout.preferredWidth: 42
                    Layout.preferredHeight: 42
                    radius: 13
                    color: Qt.alpha(win.appAccent, 0.15)
                    Icon {
                        anchors.centerIn: parent
                        name: "music"
                        size: 21
                        color: win.appAccent
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        text: qsTr("Import from YouTube")
                        color: win.appForeground
                        font.pixelSize: 19
                        font.bold: true
                    }
                    Label {
                        text: qsTr("Make it part of your library")
                        color: win.mutedColor
                        font.pixelSize: 12
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Download audio using yt-dlp and ffmpeg. Tracks are grouped using their embedded metadata.")
                wrapMode: Text.Wrap
                color: win.mutedColor
                font.pixelSize: 12
                Layout.bottomMargin: 4
            }
            Label {
                text: qsTr("YouTube URL")
                color: win.appForeground
                font.pixelSize: 12
                font.bold: true
            }
            TextField {
                id: youtubeUrlField
                Layout.fillWidth: true
                placeholderText: qsTr("YouTube URL")
                color: win.appForeground
                selectByMouse: true
                background: Rectangle {
                    radius: 8
                    color: win.surfaceColor
                    border.color: youtubeUrlField.activeFocus ? win.appAccent : win.borderColor
                }
            }
            CheckBox {
                id: youtubeCreatePlaylist
                Layout.fillWidth: true
                visible: /[?&]list=[^&#]+/.test(youtubeUrlField.text)
                text: qsTr("Also create a playlist")
            }
            Label {
                Layout.fillWidth: true
                visible: youtubeCreatePlaylist.visible
                text: qsTr("This link includes a collection; all available tracks will be downloaded.")
                wrapMode: Text.Wrap
                color: win.mutedColor
                font.pixelSize: 12
            }
            TextField {
                id: youtubeNameField
                Layout.fillWidth: true
                visible: youtubeCreatePlaylist.visible && youtubeCreatePlaylist.checked
                placeholderText: qsTr("Playlist name (optional)")
                color: win.appForeground
                selectByMouse: true
                background: Rectangle {
                    radius: 8
                    color: win.surfaceColor
                    border.color: youtubeNameField.activeFocus ? win.appAccent : win.borderColor
                }
            }
            Label {
                text: qsTr("Destination folder")
                color: win.appForeground
                font.pixelSize: 12
                font.bold: true
                Layout.topMargin: 4
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                TextField {
                    id: youtubeFolderField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Destination folder")
                    color: win.appForeground
                    selectByMouse: true
                    background: Rectangle {
                        radius: 8
                        color: win.surfaceColor
                        border.color: youtubeFolderField.activeFocus ? win.appAccent : win.borderColor
                    }
                }
                SleekButton {
                    text: qsTr("Browse")
                    implicitHeight: 40
                    accentColor: win.appAccent
                    accentForeground: win.appAccentForeground
                    foregroundColor: win.appForeground
                    mutedColor: win.mutedColor
                    reducedMotion: backend.reducedMotion
                    onClicked: backend.chooseYoutubeDestination()
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Audio files are saved directly in this folder.")
                color: win.mutedColor
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 8
                Layout.bottomMargin: 4
                implicitHeight: 1
                color: win.borderColor
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                SleekButton {
                    text: qsTr("Cancel")
                    variant: "ghost"
                    implicitHeight: 38
                    accentColor: win.appAccent
                    accentForeground: win.appAccentForeground
                    foregroundColor: win.appForeground
                    mutedColor: win.mutedColor
                    reducedMotion: backend.reducedMotion
                    onClicked: youtubeImportDialog.reject()
                }
                SleekButton {
                    text: qsTr("Download audio")
                    variant: "primary"
                    implicitHeight: 38
                    enabled: youtubeUrlField.text.trim() !== "" && youtubeFolderField.text.trim() !== ""
                    accentColor: win.appAccent
                    accentForeground: win.appAccentForeground
                    foregroundColor: win.appForeground
                    mutedColor: win.mutedColor
                    reducedMotion: backend.reducedMotion
                    onClicked: youtubeImportDialog.accept()
                }
            }
        }
    }

    // New playlist dialog
    Dialog {
        id: newPlaylistDialog
        objectName: "newPlaylistDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        Overlay.modal: Rectangle { color: Qt.alpha("#000000", win.appLight ? 0.34 : 0.60) }
        title: qsTr("New playlist")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: win.appBackground
            border.color: win.selectionColor
            radius: Math.max(8, theme.radius)
        }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            playlistNameField.text = ""
            playlistNameField.forceActiveFocus()
        }
        onAccepted: {
            if (playlistNameField.text.trim() !== "") {
                const createdId = backend.createPlaylist(playlistNameField.text)
                if (createdId > 0 && win.pendingPlaylistTrackIds && win.pendingPlaylistTrackIds.length > 0) {
                    backend.addTracksToPlaylist(createdId, win.pendingPlaylistTrackIds)
                    win.pendingPlaylistTrackIds = []
                }
            }
        }

        Item {
            implicitWidth: 300
            implicitHeight: playlistNameField.implicitHeight
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            TextField {
                id: playlistNameField
                anchors.fill: parent
                placeholderText: qsTr("Playlist name")
                onAccepted: newPlaylistDialog.accept()
            }
        }
    }

    // Rename playlist dialog
    Dialog {
        id: renamePlaylistDialog
        anchors.centerIn: Overlay.overlay
        modal: true
        Overlay.modal: Rectangle { color: Qt.alpha("#000000", win.appLight ? 0.34 : 0.60) }
        title: qsTr("Rename playlist")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: win.appBackground
            border.color: win.selectionColor
            radius: Math.max(8, theme.radius)
        }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            renameField.text = win.renamePlaylistInitial
            renameField.forceActiveFocus()
            renameField.selectAll()
        }
        onAccepted: {
            if (renameField.text.trim() !== "")
                backend.renamePlaylist(win.renamePlaylistId, renameField.text)
        }

        Item {
            implicitWidth: 300
            implicitHeight: renameField.implicitHeight
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            TextField {
                id: renameField
                anchors.fill: parent
                placeholderText: qsTr("Playlist name")
                onAccepted: renamePlaylistDialog.accept()
            }
        }
    }

    Dialog {
        id: albumSuggestionsDialog
        objectName: "albumSuggestionsDialog"
        anchors.centerIn: Overlay.overlay
        width: Math.min(680, win.width - 32)
        modal: true
        focus: true
        Overlay.modal: Rectangle { color: Qt.alpha("#000000", win.appLight ? 0.34 : 0.60) }
        title: qsTr("Find split albums")
        closePolicy: Popup.CloseOnEscape
        property string reviewError: ""
        property string completionNotice: ""
        onOpened: reviewError = ""
        background: Rectangle {
            color: win.appBackground
            border.color: win.selectionColor
            radius: Math.max(8, theme.radius)
        }
        contentItem: ColumnLayout {
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Label {
                Layout.fillWidth: true
                visible: albumSuggestionsDialog.completionNotice !== ""
                text: albumSuggestionsDialog.completionNotice
                color: win.appForeground
                font.bold: true
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Omelody looks for an exact album title with a matching main artist and comma-separated collaboration credits. These are suggestions, not proof of the same release. Nothing changes until you review and approve.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: backend.albumGroupingSuggestionsState !== "ready" || albumSuggestionsDialog.reviewError !== ""
                text: albumSuggestionsDialog.reviewError !== "" ? albumSuggestionsDialog.reviewError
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
                wrapMode: Text.WordWrap
                font.bold: backend.albumGroupingSuggestions.length > 0
                color: backend.albumGroupingSuggestions.length > 0 ? win.appAccent : win.appForeground
            }
            Label {
                Layout.fillWidth: true
                visible: backend.albumGroupingSuggestionsState === "ready" && backend.albumGroupingSuggestions.length >= 100
                text: qsTr("Showing up to 100 suggestions. Review each before applying.")
                color: win.mutedColor
                wrapMode: Text.WordWrap
            }
            ListView {
                id: albumSuggestionsList
                objectName: "albumSuggestionsList"
                Layout.fillWidth: true
                Layout.preferredHeight: count > 0 ? Math.min(340, Math.max(100, win.height - 260), count * 92) : 0
                visible: count > 0
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: backend.albumGroupingSuggestionsState === "ready" ? backend.albumGroupingSuggestions : []
                spacing: 8
                ScrollBar.vertical: LibraryScrollBar {
                    flickable: albumSuggestionsList
                    foregroundColor: win.mutedColor
                    accentColor: win.appAccent
                    reducedMotion: backend.reducedMotion
                }
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    width: Math.max(0, albumSuggestionsList.width - 16)
                    implicitHeight: suggestionRow.implicitHeight + 20
                    radius: 8
                    color: win.surfaceColor
                    border.color: Qt.alpha(win.appAccent, 0.25)
                    border.width: 1
                    RowLayout {
                        id: suggestionRow
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 10
                        Rectangle {
                            Layout.preferredWidth: 36
                            Layout.preferredHeight: 36
                            radius: 18
                            color: Qt.alpha(win.appAccent, 0.14)
                            Icon { anchors.centerIn: parent; name: "disc"; size: 18; color: win.appAccent }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Label { Layout.fillWidth: true; text: modelData.album; font.bold: true; color: win.appForeground; elide: Text.ElideRight }
                            Label { Layout.fillWidth: true; text: modelData.artist; color: win.mutedColor; elide: Text.ElideRight }
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Already grouped: %1 · Suggested: %2").arg(modelData.baselineCount).arg(modelData.collaborationCount)
                                color: win.appForeground
                                wrapMode: Text.WordWrap
                            }
                        }
                        SleekButton {
                            id: reviewSuggestionButton
                            objectName: "reviewAlbumSuggestion"
                            text: qsTr("Review")
                            variant: "primary"
                            implicitHeight: 36
                            accentColor: win.appAccent
                            accentForeground: win.appAccentForeground
                            foregroundColor: win.appForeground
                            mutedColor: win.mutedColor
                            reducedMotion: backend.reducedMotion
                            focusPolicy: Qt.StrongFocus
                            Keys.onReturnPressed: reviewSuggestionButton.clicked()
                            background: Rectangle {
                                radius: Math.min(8, theme.radius)
                                color: reviewSuggestionButton.resolvedFillColor
                                border.width: reviewSuggestionButton.activeFocus ? 2 : 0
                                border.color: win.appForeground
                            }
                            Accessible.name: qsTr("Review suggestion for %1 by %2").arg(modelData.album).arg(modelData.artist)
                            onClicked: {
                                const details = backend.albumGroupingSuggestionPreview(index)
                                if (details.error) {
                                    albumSuggestionsDialog.reviewError = details.error
                                    return
                                }
                                albumSuggestionsDialog.completionNotice = ""
                                albumSuggestionsDialog.close()
                                Qt.callLater(() => groupingDialog.openForSuggestion(index, details))
                            }
                        }
                    }
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    text: qsTr("Check again")
                    visible: backend.albumGroupingSuggestionsState === "stale" || backend.albumGroupingSuggestionsState === "error"
                    onClicked: {
                        albumSuggestionsDialog.reviewError = ""
                        backend.findAlbumGroupingSuggestions()
                    }
                }
                Button { text: qsTr("Close"); onClicked: albumSuggestionsDialog.close() }
            }
        }
    }

    // Unified right-click context menus (tracks, albums, artists)
    Dialog {
        id: groupingDialog
        objectName: "albumArtistGroupingDialog"
        anchors.centerIn: Overlay.overlay
        width: Math.min(680, win.width - 32)
        modal: true
        focus: true
        Overlay.modal: Rectangle { color: Qt.alpha("#000000", win.appLight ? 0.34 : 0.60) }
        title: suggestionIndex >= 0 ? qsTr("Review album grouping") : qsTr("Library album artist grouping")
        closePolicy: groupingDialog.suggestionIndex >= 0 && backend.albumGroupingApprovalState === "running"
                     ? Popup.NoAutoClose : Popup.CloseOnEscape
        property var ids: []
        property var rows: []
        property var destinationRows: []
        property int suggestionIndex: -1
        property string suggestedAlbum: ""
        readonly property var previewEntries: {
            const entries = []
            for (const row of rows)
                entries.push({ kind: "track", data: row })
            if (suggestionIndex >= 0) {
                entries.push({ kind: "heading", text: qsTr("Already in the destination: %1").arg(Number(destinationRows.length).toLocaleString(Qt.locale(), 'f', 0)) })
                for (const row of destinationRows)
                    entries.push({ kind: "track", data: row })
            }
            return entries
        }
        property string previewError: ""
        property string operationError: ""
        function openForTracks(ids) {
            groupingDialog.ids = Array.from(ids)
            suggestionIndex = -1
            destinationRows = []
            suggestedAlbum = ""
            let result = backend.albumArtistGroupingPreview(groupingDialog.ids)
            rows = result.tracks || []
            previewError = result.error || ""
            operationError = ""
            groupingArtist.text = ""
            open()
        }
        function openForSuggestion(index, details) {
            suggestionIndex = index
            suggestedAlbum = details.album
            ids = Array.from(details.ids)
            rows = details.rows || []
            destinationRows = details.destinationRows || []
            previewError = ""
            operationError = ""
            groupingArtist.text = details.artist
            open()
        }
        function applyGrouping(restore) {
            if (suggestionIndex >= 0) {
                operationError = ""
                if (!backend.approveAlbumGroupingSuggestion(suggestionIndex))
                    operationError = backend.errorMessage
                return
            }
            const latest = backend.albumArtistGroupingPreview(ids)
            if (latest.error) {
                previewError = latest.error
                return
            }
            if (JSON.stringify(latest.tracks) !== JSON.stringify(rows)) {
                rows = latest.tracks
                operationError = qsTr("Selected track details changed. Review them again before applying.")
                return
            }
            operationError = ""
            if (backend.setAlbumArtistGrouping(ids, groupingArtist.text, restore))
                close()
            else
                operationError = backend.errorMessage
        }
        background: Rectangle {
            color: win.appBackground
            border.color: win.selectionColor
            radius: Math.max(8, theme.radius)
        }
        Connections {
            target: backend
            function onAlbumGroupingApprovalChanged() {
                if (!groupingDialog.opened || groupingDialog.suggestionIndex < 0)
                    return
                if (backend.albumGroupingApprovalState === "success") {
                    groupingDialog.close()
                    Qt.callLater(() => {
                        albumSuggestionsDialog.completionNotice = qsTr("Grouping applied. Review the remaining suggestions.")
                        albumSuggestionsDialog.open()
                        backend.findAlbumGroupingSuggestions()
                    })
                } else if (backend.albumGroupingApprovalState === "error")
                    groupingDialog.operationError = backend.errorMessage
            }
        }
        contentItem: ColumnLayout {
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Flickable {
                id: groupingFormScroller
                objectName: "groupingFormScroller"
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(groupingForm.implicitHeight, Math.max(100, win.height - 180))
                contentWidth: width
                contentHeight: groupingForm.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                function reveal(item) {
                    const top = item.mapToItem(contentItem, 0, 0).y
                    const bottom = top + item.height
                    if (top < contentY)
                        contentY = Math.max(0, top)
                    else if (bottom > contentY + height)
                        contentY = Math.min(Math.max(0, contentHeight - height), bottom - height)
                }
                ScrollBar.vertical: LibraryScrollBar {
                    flickable: groupingFormScroller
                    foregroundColor: win.mutedColor
                    accentColor: win.appAccent
                    reducedMotion: backend.reducedMotion
                }
                ColumnLayout {
                    id: groupingForm
                    width: Math.max(0, groupingFormScroller.width - 16)
                    spacing: 10
                    Label {
                        Layout.fillWidth: true
                        visible: groupingDialog.suggestionIndex >= 0
                        text: groupingDialog.suggestedAlbum + " · " + groupingArtist.text
                        color: win.appForeground
                        font.pixelSize: 16
                        font.bold: true
                        wrapMode: Text.WordWrap
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Grouping uses the exact album title and the entered artist. Selected tracks may join unselected tracks with the same title and artist, including unrelated editions; different titles do not merge. This correction is lost if a track is removed and reimported. Restore automatic grouping clears the override only for the selected tracks. Audio files, queue and listening history are not changed.")
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Restoring grouping does not undo cover changes made after grouping.")
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: groupingDialog.previewError !== ""
                        wrapMode: Text.Wrap
                        text: groupingDialog.previewError
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: groupingDialog.rows.length > 0
                        text: groupingDialog.suggestionIndex >= 0
                              ? qsTr("Suggested tracks: %1").arg(Number(groupingDialog.rows.length).toLocaleString(Qt.locale(), 'f', 0))
                              : qsTr("Selected tracks: %1").arg(Number(groupingDialog.rows.length).toLocaleString(Qt.locale(), 'f', 0))
                        color: win.appAccent
                        font.bold: true
                    }
                    ListView {
                        id: groupingPreview
                        objectName: "groupingPreview"
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(260, Math.max(80, win.height * 0.26))
                        boundsBehavior: Flickable.StopAtBounds
                        clip: true
                        spacing: 6
                        model: groupingDialog.previewEntries
                        ScrollBar.vertical: LibraryScrollBar {
                            objectName: "groupingPreviewScrollBar"
                            flickable: groupingPreview
                            foregroundColor: win.mutedColor
                            accentColor: win.appAccent
                            reducedMotion: backend.reducedMotion
                        }
                        delegate: Rectangle {
                            objectName: "groupingPreviewRow"
                            required property var modelData
                            readonly property bool heading: modelData.kind === "heading"
                            readonly property var rowData: heading ? ({}) : modelData.data
                            width: Math.max(0, groupingPreview.width - 16)
                            implicitHeight: previewRow.implicitHeight + 16
                            radius: Math.min(8, theme.radius)
                            color: heading ? "transparent" : win.surfaceColor
                            Accessible.role: Accessible.Grouping
                            Accessible.name: heading ? modelData.text
                                : trackTitle.text + ". " + trackArtist.text + ". " + trackAlbum.text
                                  + ". " + trackTags.text + ". " + trackFile.text
                            ColumnLayout {
                                id: previewRow
                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 3
                                Label {
                                    Layout.fillWidth: true
                                    visible: heading
                                    text: heading ? modelData.text : ""
                                    color: win.appAccent
                                    font.bold: true
                                    wrapMode: Text.WordWrap
                                }
                                Label {
                                    id: trackTitle
                                    Layout.fillWidth: true
                                    visible: !heading
                                    text: rowData.title || "—"
                                    color: win.appForeground
                                    font.bold: true
                                    wrapMode: Text.WordWrap
                                }
                                Label {
                                    id: trackArtist
                                    Layout.fillWidth: true
                                    visible: !heading
                                    text: qsTr("Original artist: %1").arg(rowData.artist || "—")
                                    color: win.appForeground
                                    wrapMode: Text.WordWrap
                                }
                                Label {
                                    id: trackAlbum
                                    Layout.fillWidth: true
                                    visible: !heading
                                    text: qsTr("Album: %1 · Disc: %2 · Track: %3 · Year: %4")
                                          .arg(rowData.album || "—").arg(rowData.discNumber || "—")
                                          .arg(rowData.trackNumber || "—").arg(rowData.year || "—")
                                    color: win.appForeground
                                    wrapMode: Text.WordWrap
                                }
                                Label {
                                    id: trackTags
                                    Layout.fillWidth: true
                                    visible: !heading
                                    text: qsTr("Original album artist: %1 · Existing override: %2")
                                          .arg(rowData.albumArtist || "—").arg(rowData.override || "—")
                                    color: win.appForeground
                                    wrapMode: Text.WordWrap
                                }
                                Label {
                                    id: trackFile
                                    Layout.fillWidth: true
                                    visible: !heading
                                    text: qsTr("File: %1").arg(rowData.path || "—")
                                    color: win.appForeground
                                    wrapMode: Text.WrapAnywhere
                                }
                            }
                        }
                    }
                    Label { text: qsTr("Grouping album artist") }
                    TextField {
                        id: groupingArtist
                        objectName: "groupingArtistInput"
                        Layout.fillWidth: true
                        readOnly: groupingDialog.suggestionIndex >= 0
                        Accessible.name: qsTr("Grouping album artist")
                        onActiveFocusChanged: if (activeFocus) Qt.callLater(() => groupingFormScroller.reveal(groupingArtist))
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: groupingDialog.operationError !== ""
                        text: groupingDialog.operationError
                        wrapMode: Text.Wrap
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: groupingDialog.suggestionIndex >= 0
                                 && backend.albumGroupingSuggestionsState === "stale"
                                 && groupingDialog.operationError === ""
                        text: qsTr("Your library changed. Check again for current suggestions.")
                        wrapMode: Text.Wrap
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: groupingDialog.suggestionIndex >= 0 && backend.albumGroupingApprovalState === "running"
                        text: qsTr("Applying grouping…")
                    }
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    objectName: "groupingCancel"
                    text: groupingDialog.suggestionIndex >= 0 ? qsTr("Back to suggestions") : qsTr("Cancel")
                    enabled: backend.albumGroupingApprovalState !== "running"
                    onClicked: {
                        const suggested = groupingDialog.suggestionIndex >= 0
                        groupingDialog.close()
                        if (suggested) {
                            Qt.callLater(() => {
                                albumSuggestionsDialog.open()
                                if (backend.albumGroupingSuggestionsState !== "ready")
                                    backend.findAlbumGroupingSuggestions()
                            })
                        }
                    }
                }
                Button {
                    objectName: "groupingCheckAgain"
                    visible: groupingDialog.suggestionIndex >= 0
                             && backend.albumGroupingSuggestionsState === "stale"
                    enabled: backend.albumGroupingApprovalState !== "running"
                    text: qsTr("Check again")
                    onClicked: {
                        groupingDialog.close()
                        albumSuggestionsDialog.open()
                        backend.findAlbumGroupingSuggestions()
                    }
                }
                Button {
                    objectName: "groupingRestore"
                    text: qsTr("Restore automatic grouping")
                    visible: groupingDialog.suggestionIndex < 0
                    enabled: backend.albumGroupingApprovalState !== "running" && groupingDialog.previewError === "" && groupingDialog.rows.length > 0
                    onClicked: groupingDialog.applyGrouping(true)
                }
                SleekButton {
                    id: applyGroupingButton
                    objectName: "groupingApply"
                    text: qsTr("Apply grouping")
                    variant: "primary"
                    implicitHeight: 36
                    accentColor: win.appAccent
                    accentForeground: win.appAccentForeground
                    foregroundColor: win.appForeground
                    mutedColor: win.mutedColor
                    reducedMotion: backend.reducedMotion
                    focusPolicy: Qt.StrongFocus
                    Keys.onReturnPressed: applyGroupingButton.clicked()
                    background: Rectangle {
                        radius: Math.min(8, theme.radius)
                        color: applyGroupingButton.resolvedFillColor
                        border.width: applyGroupingButton.activeFocus ? 2 : 0
                        border.color: win.appForeground
                    }
                    enabled: backend.albumGroupingApprovalState !== "running"
                             && (groupingDialog.suggestionIndex < 0 || backend.albumGroupingSuggestionsState === "ready")
                             && groupingDialog.previewError === "" && groupingDialog.rows.length > 0 && groupingArtist.text.trim() !== ""
                    onClicked: groupingDialog.applyGrouping(false)
                }
            }
        }
    }

    TrackContextMenu {
        id: trackContextMenu
        appBackground: win.appBackground
        panelColor: win.panelColor
        borderColor: win.borderColor
        appForeground: win.appForeground
        appAccent: win.appAccent
        mutedColor: win.mutedColor
        selectionColor: win.selectionColor
        onPlayRequested: trackId => backend.playTrack(trackId)
        onGoToAlbumRequested: trackId => win.goToTrackAlbum(trackId)
        onGoToArtistRequested: artist => win.goToArtist(artist)
        onInfoRequested: trackId => trackInfoDialog.openForTrack(trackId)
        onGroupingRequested: ids => groupingDialog.openForTracks(ids)
        onHideRequested: trackId => hideTrackDialog.openForTrack(trackId)
        onHideTracksRequested: ids => hideTrackDialog.openForTracks(ids)
        onManageHiddenRequested: win.openLibraryManagement(2)
        onNewPlaylistRequested: ids => {
            win.pendingPlaylistTrackIds = ids
            newPlaylistDialog.open()
        }
    }

    HideTrackDialog {
        id: hideTrackDialog
        panelColor: win.panelColor
        surfaceColor: win.surfaceColor
        borderColor: win.borderColor
        appForeground: win.appForeground
        appAccent: win.appAccent
        mutedColor: win.mutedColor
    }

    HiddenTracksDialog {
        id: hiddenTracksDialog
        panelColor: win.panelColor
        surfaceColor: win.surfaceColor
        borderColor: win.borderColor
        appForeground: win.appForeground
        appAccent: win.appAccent
        mutedColor: win.mutedColor
    }

    DuplicateReviewDialog {
        id: duplicateReviewDialog
        panelColor: win.panelColor
        surfaceColor: win.surfaceColor
        borderColor: win.borderColor
        appForeground: win.appForeground
        appAccent: win.appAccent
        mutedColor: win.mutedColor
    }

    LibraryManagementDialog {
        id: libraryManagementDialog
        panelColor: win.panelColor
        surfaceColor: win.surfaceColor
        borderColor: win.borderColor
        appForeground: win.appForeground
        appAccent: win.appAccent
        mutedColor: win.mutedColor
        onSplitAlbumsRequested: {
            albumSuggestionsDialog.completionNotice = ""
            albumSuggestionsDialog.reviewError = ""
            albumSuggestionsDialog.open()
            backend.findAlbumGroupingSuggestions()
        }
        onDuplicateReviewRequested: duplicateReviewDialog.openReview()
        onHiddenTracksRequested: hiddenTracksDialog.openPanel()
    }

    function openCurrentTrackMenu() {
        if (!backend.currentTrackInLibrary)
            return
        trackContextMenu.openForTracks([backend.currentTrackId], backend.currentTrackId,
                                       backend.currentTitle, backend.currentArtist,
                                       backend.currentAlbum, backend.currentTrackFavorite, false, 0)
    }

    Menu {
        id: albumContextMenu
        property string albumTitle: ""
        property string albumArtist: ""
        width: 196
        padding: 6
        background: Rectangle {
            implicitWidth: 196
            radius: 10
            color: win.panelColor
            border.color: win.borderColor
            border.width: 1
        }
        delegate: MenuItem {
            id: albMenuItem
            implicitHeight: 32
            leftPadding: 10
            rightPadding: 10
            background: Rectangle {
                radius: 6
                color: albMenuItem.highlighted ? Qt.alpha(win.appAccent, 0.16) : "transparent"
            }
            contentItem: Label {
                text: albMenuItem.text
                font.pixelSize: 12
                color: albMenuItem.highlighted ? win.appAccent : win.appForeground
                verticalAlignment: Text.AlignVCenter
            }
        }
        MenuItem {
            text: qsTr("Play album")
            onTriggered: backend.playAlbum(albumContextMenu.albumTitle, albumContextMenu.albumArtist)
        }
        MenuItem {
            text: qsTr("Open album")
            onTriggered: backend.openAlbum(albumContextMenu.albumTitle, albumContextMenu.albumArtist)
        }
        MenuItem {
            text: qsTr("Set cover")
            onTriggered: backend.chooseAlbumCover(albumContextMenu.albumTitle, albumContextMenu.albumArtist)
        }
    }

    Menu {
        id: artistContextMenu
        property string artistName: ""
        width: 184
        padding: 6
        background: Rectangle {
            implicitWidth: 184
            radius: 10
            color: win.panelColor
            border.color: win.borderColor
            border.width: 1
        }
        delegate: MenuItem {
            id: artMenuItem
            implicitHeight: 32
            leftPadding: 10
            rightPadding: 10
            background: Rectangle {
                radius: 6
                color: artMenuItem.highlighted ? Qt.alpha(win.appAccent, 0.16) : "transparent"
            }
            contentItem: Label {
                text: artMenuItem.text
                font.pixelSize: 12
                color: artMenuItem.highlighted ? win.appAccent : win.appForeground
                verticalAlignment: Text.AlignVCenter
            }
        }
        MenuItem {
            text: qsTr("Play artist")
            onTriggered: backend.playArtist(artistContextMenu.artistName)
        }
        MenuItem {
            text: qsTr("Open artist")
            onTriggered: backend.openArtist(artistContextMenu.artistName)
        }
    }

    // Floating drag pill (enables track -> sidebar playlist drops & drag-to-reorder across views)
    Rectangle {
        id: dragGhost
        parent: win.contentItem
        z: 95
        property bool activeDrag: false
        property var dragTrackIds: []
        property real primaryTrackId: 0
        property real dragQueueItemId: 0
        property string dragLabel: ""
        property string dragKey: "tracks"

        visible: activeDrag
        width: Math.min(240, dragGhostRow.implicitWidth + 24)
        height: 32
        radius: 16
        color: win.panelColor
        border.color: win.appAccent
        border.width: 1.5
        opacity: 0.94

        Drag.active: activeDrag
        Drag.keys: [dragKey]
        Drag.hotSpot: Qt.point(width * 0.5, height * 0.5)

        Row {
            id: dragGhostRow
            anchors.centerIn: parent
            spacing: 7

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: dragGhost.dragKey === "queue-item" ? "queue" : "music"
                size: 13
                color: win.appAccent
            }
            Label {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, 190)
                text: dragGhost.dragLabel
                font.pixelSize: 12
                font.bold: true
                color: win.appForeground
                elide: Text.ElideRight
            }
        }
    }

    // Private local Listening Stats sheet (lazily instantiated on demand; shortcut: S)
    Loader {
        id: statsSheetLoader
        objectName: "statsSheet"
        parent: win.contentItem
        anchors.fill: parent
        z: 42
        active: win.statsOpen
        visible: active

        sourceComponent: StatsSheet {
            anchors.fill: parent
            open: win.statsOpen
            appLight: win.appLight
            appBackground: win.appBackground
            panelColor: win.panelColor
            surfaceColor: win.surfaceColor
            borderColor: win.borderColor
            appAccent: win.appAccent
            appAccentForeground: win.appAccentForeground
            appForeground: win.appForeground
            mutedColor: win.mutedColor
            selectionColor: win.selectionColor
            rightToLeft: win.rightToLeft
            onCloseRequested: win.statsOpen = false
            onPlayTrackRequested: trackId => {
                win.statsOpen = false
                backend.playTrack(trackId)
            }
            onOpenArtistRequested: artistName => {
                win.statsOpen = false
                win.goToArtist(artistName)
            }
            onOpenAlbumRequested: (albumTitle, albumArtist) => {
                win.statsOpen = false
                win.goToAlbum(albumTitle, albumArtist)
            }
        }
    }

    // First-run Setup Walkthrough (shown automatically before first setup, or re-run from Settings)
    Loader {
        id: onboardingSheetLoader
        objectName: "onboardingSheet"
        parent: win.contentItem
        anchors.fill: parent
        z: 45
        active: win.onboardingOpen
        visible: active

        sourceComponent: OnboardingSheet {
            anchors.fill: parent
            appLight: win.appLight
            appBackground: win.appBackground
            panelColor: win.panelColor
            surfaceColor: win.surfaceColor
            borderColor: win.borderColor
            appAccent: win.appAccent
            appAccentForeground: win.appAccentForeground
            appForeground: win.appForeground
            mutedColor: win.mutedColor
            selectionColor: win.selectionColor
            rightToLeft: win.rightToLeft
            onFinished: win.onboardingOpen = false
        }
    }

    // Track info & opt-in Tag Editor dialog (shortcut: I)
    TrackInfoDialog {
        id: trackInfoDialog
        appBackground: win.appBackground
        appForeground: win.appForeground
        appAccent: win.appAccent
        appAccentForeground: win.appAccentForeground
        mutedColor: win.mutedColor
        selectionColor: win.selectionColor
    }

    // Quick Equalizer popup (shortcut: E)
    Popup {
        id: eqPopup
        objectName: "eqPopup"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        Overlay.modal: Rectangle { color: Qt.alpha("#000000", win.appLight ? 0.34 : 0.60) }
        padding: 20
        background: Rectangle {
            color: win.appBackground
            border.color: win.selectionColor
            radius: Math.max(8, theme.radius)
        }

        Item {
            implicitWidth: 520
            implicitHeight: eqPopupLoader.item ? eqPopupLoader.item.implicitHeight : 220
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Loader {
                id: eqPopupLoader
                anchors.fill: parent
                active: eqPopup.opened
                sourceComponent: EqualizerPanel {
                    anchors.fill: parent
                    appAccent: win.appAccent
                    mutedColor: win.mutedColor
                }
            }
        }
    }

    // Keyboard shortcuts help popup
    Popup {
        id: helpPopup
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        Overlay.modal: Rectangle { color: Qt.alpha("#000000", win.appLight ? 0.34 : 0.60) }
        padding: 24
        background: Rectangle {
            color: win.appBackground
            border.color: win.selectionColor
            radius: Math.max(8, theme.radius)
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Keyboard shortcuts")
                font.pixelSize: 16
                font.bold: true
                color: win.appForeground
                Layout.bottomMargin: 6
            }

            Repeater {
                model: [
                    { keys: "Space", action: qsTr("Play or pause") },
                    { keys: "← / →", action: qsTr("Seek backward or forward 5 seconds") },
                    { keys: "Ctrl+← / →", action: qsTr("Previous or next track") },
                    { keys: "Ctrl+M", action: qsTr("Mute or unmute") },
                    { keys: "Ctrl+F", action: qsTr("Search library") },
                    { keys: "0 – 6", action: qsTr("Switch library views") },
                    { keys: "V", action: qsTr("Toggle visualizer") },
                    { keys: "F", action: qsTr("Toggle fullscreen visualizer") },
                    { keys: "N", action: qsTr("Show or hide the now playing pane") },
                    { keys: "U", action: qsTr("Show or hide the queue") },
                    { keys: "L", action: qsTr("Show or hide synced lyrics") },
                    { keys: "M", action: qsTr("Toggle compact mini-player") },
                    { keys: "E", action: qsTr("Show or hide the equalizer") },
                    { keys: "I", action: qsTr("Inspect or edit current track tags") },
                    { keys: "S", action: qsTr("Listening stats") },
                    { keys: "Ctrl+,", action: qsTr("Settings") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Rectangle {
                        Layout.preferredWidth: 102
                        Layout.preferredHeight: 24
                        radius: 6
                        color: Qt.alpha(win.appAccent, win.appLight ? 0.12 : 0.14)
                        border.width: 1
                        border.color: Qt.alpha(win.appAccent, 0.28)

                        Label {
                            anchors.centerIn: parent
                            text: modelData.keys
                            color: win.appAccent
                            font.pixelSize: 12
                            font.bold: true
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    Label {
                        text: modelData.action
                        color: win.appForeground
                        Layout.alignment: Qt.AlignVCenter
                    }
                }
            }
        }
    }

    // Pop-out compact mini-player window. Independent Wayland top-level
    // (transientParent: null) with fixed min == max size hints so Hyprland
    // floats it cleanly without fighting a tiled surface.
    ApplicationWindow {
        id: miniWindow
        objectName: "miniWindow"
        transientParent: null
        title: "Omelody Mini"
        flags: Qt.Window | Qt.WindowStaysOnTopHint
        width: 420
        height: 158
        minimumWidth: 420
        minimumHeight: 158
        maximumWidth: 420
        maximumHeight: 158
        visible: false
        color: win.appBackground
        onClosing: function(close) {
            if (win.miniPlayer) {
                close.accepted = false
                win.exitMiniPlayer()
            }
        }

        Material.theme: win.appLight ? Material.Light : Material.Dark
        Material.accent: win.appAccent
        Material.background: win.appBackground
        Material.foreground: win.appForeground

        Loader {
            anchors.fill: parent
            active: miniWindow.visible
            sourceComponent: MiniPlayerView {
                anchors.fill: parent
                appBackground: win.appBackground
                appForeground: win.appForeground
                appAccent: win.appAccent
                appAccentForeground: win.appAccentForeground
                mutedColor: win.mutedColor
                selectionColor: win.selectionColor
                activeWindow: miniWindow.visible
                LayoutMirroring.enabled: win.rightToLeft
                LayoutMirroring.childrenInherit: true
                onExpandRequested: win.exitMiniPlayer()
                onVisualizerRequested: {
                    win.exitMiniPlayer()
                    win.visualizerOpen = true
                }

                Shortcut { sequence: "Space"; enabled: miniWindow.visible; onActivated: backend.togglePlayback() }
                Shortcut { sequence: "Left"; enabled: miniWindow.visible; onActivated: backend.seekRelative(-5) }
                Shortcut { sequence: "Right"; enabled: miniWindow.visible; onActivated: backend.seekRelative(5) }
                Shortcut { sequence: "Ctrl+Left"; enabled: miniWindow.visible; onActivated: backend.previousTrack() }
                Shortcut { sequence: "Ctrl+Right"; enabled: miniWindow.visible; onActivated: backend.nextTrack() }
                Shortcut { sequence: "Ctrl+M"; enabled: miniWindow.visible; onActivated: backend.toggleMute() }
                Shortcut { sequence: "M"; enabled: miniWindow.visible; onActivated: win.exitMiniPlayer() }
                Shortcut { sequence: "Escape"; enabled: miniWindow.visible; onActivated: win.exitMiniPlayer() }
                Shortcut { sequence: "Q"; enabled: miniWindow.visible; onActivated: Qt.quit() }
            }
        }
    }
}
