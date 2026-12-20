import QtQuick
import QtQuick.Layouts
import Quickshell.Services.Mpris
import qs.Commons
import qs.Commons as Commons
import qs.Ui

BarWidget {
  id: root
  moduleName: "selessi.omelody"

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  // Preview properties allow `omarchy agent look plugin --set ...` inspection without a live player.
  property bool previewRunning: false
  property bool previewPlaying: false
  property string previewTitle: ""
  property string previewArtist: ""
  property string previewAlbum: ""
  property string previewArtUrl: ""
  property real previewPosition: 42
  property real previewLength: 161
  property bool previewFavorite: false
  property bool previewShuffle: false
  property string previewRepeatMode: "off" // "off" | "all" | "one"
  property bool popupOpen: false
  property real livePosition: 0

  readonly property var players: Mpris.players ? Mpris.players.values : []
  readonly property var omelodyPlayer: {
    for (var i = 0; i < players.length; i++) {
      var p = players[i]
      if (!p) continue
      var entry = String(p.desktopEntry || "").toLowerCase()
      var ident = String(p.identity || "").toLowerCase()
      var dbus = String(p.dbusName || "").toLowerCase()
      if (entry === "omelody" || ident === "omelody" || dbus.indexOf("org.mpris.mediaplayer2.omelody") === 0) {
        return p
      }
    }
    return null
  }

  readonly property bool previewOverride: previewRunning || previewTitle !== ""
  readonly property var activePlayer: previewOverride ? null : omelodyPlayer

  readonly property bool isRunning: activePlayer !== null || previewRunning
  readonly property bool isPlaying: activePlayer ? !!activePlayer.isPlaying : previewPlaying
  readonly property string trackTitle: activePlayer ? String(activePlayer.trackTitle || "") : previewTitle
  readonly property string trackArtist: activePlayer ? String(activePlayer.trackArtist || "") : previewArtist
  readonly property string trackAlbum: activePlayer ? String(activePlayer.trackAlbum || "") : previewAlbum
  readonly property string rawArtUrl: activePlayer ? String(activePlayer.trackArtUrl || "") : previewArtUrl
  // Only allow local file:// artwork URLs (never remote fetches inside shell).
  readonly property string safeArtUrl: rawArtUrl.indexOf("file://") === 0 ? rawArtUrl : ""
  readonly property real trackLength: activePlayer ? Math.max(0, Number(activePlayer.length) || 0) : Math.max(0, previewLength)
  readonly property real displayPosition: activePlayer ? Math.max(0, Math.min(livePosition, trackLength || livePosition)) : Math.max(0, previewPosition)
  readonly property int maxLabelWidth: Math.max(80, Math.min(360, Number(root.settings && root.settings.maxLabelWidth) || 180))

  readonly property var playerMeta: activePlayer && activePlayer.metadata ? activePlayer.metadata : null
  readonly property bool isFavorite: playerMeta && playerMeta["omelody:favorite"] !== undefined
                                     ? Boolean(playerMeta["omelody:favorite"])
                                     : previewFavorite
  readonly property bool canFavorite: activePlayer
                                      ? (playerMeta && playerMeta["omelody:inLibrary"] !== undefined
                                         ? Boolean(playerMeta["omelody:inLibrary"])
                                         : trackTitle !== "")
                                      : previewRunning
  readonly property bool isShuffle: activePlayer ? Boolean(activePlayer.shuffle) : previewShuffle
  readonly property string repeatMode: {
    if (!activePlayer) return previewRepeatMode
    if (activePlayer.loopState === MprisLoopState.Track) return "one"
    if (activePlayer.loopState === MprisLoopState.Playlist) return "all"
    return "off"
  }

  function close() { popupOpen = false }

  // Neutralize angle-bracket markup before passing untrusted track metadata to shared Omarchy components.
  function sanitizeText(s) {
    var str = String(s || "").replace(/[\r\n\t]+/g, " ").trim()
    if (str.length > 160) str = str.slice(0, 157) + "…"
    return str.replace(/</g, "‹").replace(/>/g, "›")
  }

  function compactBarText() {
    var glyph = isPlaying ? "󰎆" : "󰏤"
    if (!trackTitle) return glyph + " Omelody"
    var shortTitle = trackTitle.length > 26 ? trackTitle.slice(0, 25) + "…" : trackTitle
    return glyph + " " + sanitizeText(shortTitle)
  }

  function formatDuration(secs) {
    if (!isFinite(secs) || secs <= 0) return "0:00"
    var total = Math.floor(secs)
    var mins = Math.floor(total / 60)
    var rem = total % 60
    return Commons.I18n.formatNumber(mins) + ":" + (rem < 10 ? "0" : "") + Commons.I18n.formatNumber(rem)
  }

  function syncPosition() {
    if (omelodyPlayer) {
      livePosition = Math.max(0, Number(omelodyPlayer.position) || 0)
    } else {
      livePosition = previewPosition
    }
  }

  function togglePlayPause() {
    if (!omelodyPlayer) return
    if (omelodyPlayer.canTogglePlaying) omelodyPlayer.togglePlaying()
    else if (omelodyPlayer.isPlaying && omelodyPlayer.canPause) omelodyPlayer.pause()
    else if (!omelodyPlayer.isPlaying && omelodyPlayer.canPlay) omelodyPlayer.play()
  }

  function nextTrack() {
    if (omelodyPlayer && omelodyPlayer.canGoNext) omelodyPlayer.next()
  }

  function previousTrack() {
    if (omelodyPlayer && omelodyPlayer.canGoPrevious) omelodyPlayer.previous()
  }

  function toggleFavorite() {
    if (!canFavorite) return
    if (omelodyPlayer && root.bar) {
      root.bar.run("omelody favorite")
    } else {
      previewFavorite = !previewFavorite
    }
  }

  function toggleShuffle() {
    if (omelodyPlayer && omelodyPlayer.canControl) {
      omelodyPlayer.shuffle = !omelodyPlayer.shuffle
    } else {
      previewShuffle = !previewShuffle
    }
  }

  function cycleRepeat() {
    if (omelodyPlayer && omelodyPlayer.canControl) {
      if (omelodyPlayer.loopState === MprisLoopState.None)
        omelodyPlayer.loopState = MprisLoopState.Playlist
      else if (omelodyPlayer.loopState === MprisLoopState.Playlist)
        omelodyPlayer.loopState = MprisLoopState.Track
      else
        omelodyPlayer.loopState = MprisLoopState.None
    } else {
      previewRepeatMode = previewRepeatMode === "off" ? "all" : (previewRepeatMode === "all" ? "one" : "off")
    }
  }

  function openOmelody() {
    popupOpen = false
    if (omelodyPlayer && omelodyPlayer.canRaise) {
      omelodyPlayer.raise()
    } else if (root.bar) {
      root.bar.run("omelody")
    }
  }

  onIsRunningChanged: {
    if (!isRunning) popupOpen = false
    syncPosition()
  }
  onPopupOpenChanged: if (popupOpen) syncPosition()
  onTrackTitleChanged: syncPosition()

  // Runs only while the popup is open AND Omelody is actively playing (0 timers when idle).
  Timer {
    interval: 1000
    repeat: true
    running: root.popupOpen && root.isPlaying && root.omelodyPlayer !== null
    onTriggered: root.syncPosition()
  }

  // Completely hidden from the bar whenever Omelody is not running.
  visible: isRunning
  implicitWidth: isRunning ? Math.min(button.implicitWidth, root.maxLabelWidth + Style.space(36)) : 0
  implicitHeight: isRunning ? button.implicitHeight : 0

  WidgetButton {
    id: button
    anchors.fill: parent
    visible: root.isRunning
    bar: root.bar
    active: root.isPlaying
    activeColor: Commons.Color.accent
    text: root.compactBarText()
    tooltipText: {
      var head = root.trackTitle
        ? (root.trackArtist ? (root.sanitizeText(root.trackTitle) + " — " + root.sanitizeText(root.trackArtist)) : root.sanitizeText(root.trackTitle))
        : "Omelody"
      return head + "\n" + strings.t("tooltip.controls")
    }
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton) {
        root.togglePlayPause()
      } else if (mouseButton === Qt.MiddleButton) {
        root.nextTrack()
      } else {
        root.popupOpen = !root.popupOpen
      }
    }
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen && root.isRunning
    contentWidth: popup.fittedContentWidth(Style.space(340))
    contentHeight: popup.fittedContentHeight(contentColumn.implicitHeight)

    ColumnLayout {
      id: contentColumn
      width: parent.width
      spacing: Style.space(12)

      // Track header with album art, metadata, and quick favorite toggle
      RowLayout {
        Layout.fillWidth: true
        spacing: Style.space(12)

        Rectangle {
          Layout.preferredWidth: Style.space(64)
          Layout.preferredHeight: Style.space(64)
          radius: Style.space(8)
          clip: true
          color: Qt.alpha(Commons.Color.popups.text, 0.08)
          border.width: 1
          border.color: Qt.alpha(Commons.Color.popups.text, 0.14)

          Image {
            anchors.fill: parent
            visible: root.safeArtUrl !== ""
            source: root.safeArtUrl
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            cache: true
            sourceSize.width: 128
            sourceSize.height: 128
          }

          Text {
            anchors.centerIn: parent
            visible: root.safeArtUrl === ""
            textFormat: Text.PlainText
            text: "󰝚"
            color: Commons.Color.accent
            font.family: Style.font.family
            font.pixelSize: Style.font.iconLarge
          }
        }

        ColumnLayout {
          Layout.fillWidth: true
          spacing: Style.space(2)

          Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            text: (root.isPlaying ? strings.t("status.playing") : (root.trackTitle ? strings.t("status.paused") : strings.t("status.stopped"))).toUpperCase()
            color: root.isPlaying ? Commons.Color.accent : Qt.alpha(Commons.Color.popups.text, 0.55)
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            font.bold: true
            elide: Text.ElideRight
          }

          Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            text: root.trackTitle || strings.t("track.nothing")
            color: Commons.Color.popups.text
            font.family: Style.font.family
            font.pixelSize: Style.font.subtitle
            font.bold: true
            elide: Text.ElideRight
          }

          Text {
            Layout.fillWidth: true
            visible: root.trackArtist !== ""
            textFormat: Text.PlainText
            text: root.trackArtist
            color: Qt.alpha(Commons.Color.popups.text, 0.78)
            font.family: Style.font.family
            font.pixelSize: Style.font.bodySmall
            elide: Text.ElideRight
          }

          Text {
            Layout.fillWidth: true
            visible: root.trackAlbum !== ""
            textFormat: Text.PlainText
            text: root.trackAlbum
            color: Qt.alpha(Commons.Color.popups.text, 0.55)
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            elide: Text.ElideRight
          }
        }

        Button {
          enabled: root.canFavorite
          iconText: root.isFavorite ? "󰋑" : "󰋕"
          foreground: root.isFavorite ? Commons.Color.accent : Qt.alpha(Commons.Color.popups.text, 0.65)
          onClicked: root.toggleFavorite()
        }
      }

      // Progress bar & timestamps
      ColumnLayout {
        Layout.fillWidth: true
        visible: root.trackLength > 0
        spacing: Style.space(4)

        Rectangle {
          Layout.fillWidth: true
          height: Style.space(4)
          radius: Style.space(2)
          color: Qt.alpha(Commons.Color.popups.text, 0.16)

          Rectangle {
            width: root.trackLength > 0 ? parent.width * Math.max(0, Math.min(1, root.displayPosition / root.trackLength)) : 0
            height: parent.height
            radius: parent.radius
            color: Commons.Color.accent
            Behavior on width {
              NumberAnimation { duration: Style.duration(180); easing.type: Easing.OutCubic }
            }
          }
        }

        RowLayout {
          Layout.fillWidth: true
          Text {
            textFormat: Text.PlainText
            text: root.formatDuration(root.displayPosition)
            color: Qt.alpha(Commons.Color.popups.text, 0.65)
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
          }
          Item { Layout.fillWidth: true }
          Text {
            textFormat: Text.PlainText
            text: root.formatDuration(root.trackLength)
            color: Qt.alpha(Commons.Color.popups.text, 0.65)
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
          }
        }
      }

      // Transport + Shuffle / Repeat + Open Omelody
      RowLayout {
        Layout.fillWidth: true
        spacing: Style.space(4)

        Button {
          iconText: root.isShuffle ? "󰒟" : "󰒞"
          foreground: root.isShuffle ? Commons.Color.accent : Qt.alpha(Commons.Color.popups.text, 0.58)
          onClicked: root.toggleShuffle()
        }

        Button {
          iconText: Commons.I18n.rightToLeft ? "󰒭" : "󰒮"
          foreground: Commons.Color.popups.text
          onClicked: root.previousTrack()
        }

        Button {
          iconText: root.isPlaying ? "󰏤" : "󰐊"
          foreground: Commons.Color.accent
          iconSize: Style.font.iconLarge
          onClicked: root.togglePlayPause()
        }

        Button {
          iconText: Commons.I18n.rightToLeft ? "󰒮" : "󰒭"
          foreground: Commons.Color.popups.text
          onClicked: root.nextTrack()
        }

        Button {
          iconText: root.repeatMode === "one" ? "󰑘" : (root.repeatMode === "all" ? "󰑖" : "󰑗")
          foreground: root.repeatMode !== "off" ? Commons.Color.accent : Qt.alpha(Commons.Color.popups.text, 0.58)
          onClicked: root.cycleRepeat()
        }

        Item { Layout.fillWidth: true }

        Button {
          text: strings.t("action.open")
          foreground: Commons.Color.popups.text
          onClicked: root.openOmelody()
        }
      }
    }
  }
}
