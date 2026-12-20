import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// First-run setup walkthrough: music library folder, opt-in online lookups, and appearance/playback preferences.
Item {
    id: root

    property bool appLight: false
    property color appBackground: "#101015"
    property color panelColor: "#14141a"
    property color surfaceColor: "#1b1b23"
    property color borderColor: "#2a2a36"
    property color appAccent: "#f472b6"
    property color appAccentForeground: "#101015"
    property color appForeground: "#f3f4f6"
    property color mutedColor: "#9ca3af"
    property color selectionColor: "#272733"
    property bool rightToLeft: false

    property int step: 0

    signal finished()

    LayoutMirroring.enabled: root.rightToLeft
    LayoutMirroring.childrenInherit: true

    Component.onCompleted: {
        if (!backend.reducedMotion)
            openAnim.restart()
    }

    ParallelAnimation {
        id: openAnim
        NumberAnimation { target: scrim; property: "opacity"; from: 0.0; to: 1.0; duration: 180; easing.type: Easing.OutCubic }
        NumberAnimation { target: card; property: "opacity"; from: 0.0; to: 1.0; duration: 220; easing.type: Easing.OutCubic }
        NumberAnimation { target: card; property: "scale"; from: 0.96; to: 1.0; duration: 220; easing.type: Easing.OutCubic }
    }

    Rectangle {
        id: scrim
        anchors.fill: parent
        color: Qt.alpha("#000000", root.appLight ? 0.36 : 0.62)

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onClicked: {} // Modal — use Skip / Start listening / Esc
        }
    }

    Rectangle {
        id: card
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 660)
        height: Math.min(parent.height - 56, 560)
        radius: 16
        clip: true
        color: root.appBackground
        border.color: root.borderColor
        border.width: 1

        // Subtle ambient top wash (rounded to match card's top corners cleanly)
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 1
            height: 180
            radius: Math.max(0, card.radius - 1)
            gradient: Gradient {
                GradientStop { position: 0.0; color: Qt.alpha(root.appAccent, root.appLight ? 0.10 : 0.16) }
                GradientStop { position: 1.0; color: "transparent" }
            }
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Top step indicator bar
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: 62

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 26
                    anchors.rightMargin: 22
                    spacing: 10

                    Image {
                        source: "qrc:/omelody.svg"
                        sourceSize.width: 24
                        sourceSize.height: 24
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                    }

                    Label {
                        text: qsTr("Quick setup")
                        font.pixelSize: 15
                        font.bold: true
                        color: root.appForeground
                    }

                    Item { Layout.fillWidth: true }

                    // 3-step pills
                    RowLayout {
                        spacing: 6
                        Repeater {
                            model: [
                                qsTr("Library"),
                                qsTr("Privacy"),
                                qsTr("Preferences")
                            ]
                            delegate: Rectangle {
                                required property int index
                                required property string modelData
                                readonly property bool current: root.step === index
                                readonly property bool completed: root.step > index
                                implicitHeight: 26
                                implicitWidth: stepPillRow.implicitWidth + 18
                                radius: 13
                                color: current
                                    ? Qt.alpha(root.appAccent, 0.20)
                                    : (completed ? Qt.alpha(root.appAccent, 0.10) : Qt.alpha(root.appForeground, 0.05))
                                border.width: 1
                                border.color: current ? Qt.alpha(root.appAccent, 0.55) : "transparent"

                                RowLayout {
                                    id: stepPillRow
                                    anchors.centerIn: parent
                                    spacing: 5
                                    Icon {
                                        visible: completed
                                        name: "check"
                                        size: 11
                                        color: root.appAccent
                                    }
                                    Label {
                                        text: completed ? modelData : ((index + 1) + ". " + modelData)
                                        font.pixelSize: 11
                                        font.bold: current
                                        color: current || completed ? root.appAccent : root.mutedColor
                                    }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.step = index
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: root.borderColor
                }
            }

            // Step content area
            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: root.step

                // STEP 0: Welcome & Music Folder
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 28
                        spacing: 18

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label {
                                text: qsTr("Welcome to Omelody")
                                font.pixelSize: 26
                                font.bold: true
                                color: root.appForeground
                            }
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("A fast, native, offline-first music player built for your local library.")
                                font.pixelSize: 14
                                color: root.mutedColor
                                wrapMode: Text.WordWrap
                            }
                        }

                        // Compact feature highlights (wraps gracefully on narrower widths or longer translations)
                        Flow {
                            id: featurePillsFlow
                            Layout.fillWidth: true
                            spacing: 8
                            Repeater {
                                model: [
                                    { icon: "shield", label: qsTr("100% offline by default") },
                                    { icon: "disc", label: qsTr("Lossless & gapless") },
                                    { icon: "waveform", label: qsTr("Live visualizer & lyrics") }
                                ]
                                delegate: Rectangle {
                                    required property var modelData
                                    width: Math.min(featurePillsFlow.width, featurePillRow.implicitWidth + 24)
                                    height: 38
                                    radius: 10
                                    clip: true
                                    color: root.surfaceColor
                                    border.color: root.borderColor
                                    border.width: 1

                                    RowLayout {
                                        id: featurePillRow
                                        anchors.fill: parent
                                        anchors.leftMargin: 12
                                        anchors.rightMargin: 12
                                        spacing: 7
                                        Icon { name: modelData.icon; size: 15; color: root.appAccent }
                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.label
                                            font.pixelSize: 12
                                            font.bold: true
                                            color: root.appForeground
                                            elide: Text.ElideRight
                                        }
                                    }
                                }
                            }
                        }

                        // Music folder card
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: folderCardCol.implicitHeight + 44
                            radius: 12
                            color: root.panelColor
                            border.color: backend.sourcesModel.count > 0 ? Qt.alpha(root.appAccent, 0.45) : root.borderColor
                            border.width: 1

                            ColumnLayout {
                                id: folderCardCol
                                anchors.fill: parent
                                anchors.margins: 22
                                spacing: 16

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 12

                                    Rectangle {
                                        Layout.preferredWidth: 42
                                        Layout.preferredHeight: 42
                                        radius: 10
                                        color: Qt.alpha(root.appAccent, 0.14)
                                        Icon {
                                            anchors.centerIn: parent
                                            name: backend.sourcesModel.count > 0 ? "check" : "folder-plus"
                                            size: 20
                                            color: root.appAccent
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        Label {
                                            text: qsTr("Point Omelody to your music")
                                            font.pixelSize: 15
                                            font.bold: true
                                            color: root.appForeground
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: backend.scanning
                                                ? qsTr("Scanning your music folder…")
                                                : (backend.sourcesModel.count > 0
                                                    ? qsTr("%Ln folders ready", "", backend.sourcesModel.count) + " · " + qsTr("%Ln tracks", "", backend.totalTrackCount)
                                                    : qsTr("Supports FLAC, MP3, Opus, OGG, M4A, WAV, and ALAC. Your files are never modified."))
                                            font.pixelSize: 12
                                            color: backend.sourcesModel.count > 0 ? root.appAccent : root.mutedColor
                                            wrapMode: Text.WordWrap
                                        }
                                    }
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 10

                                    SleekButton {
                                        variant: "primary"
                                        iconName: "folder-plus"
                                        iconSize: 15
                                        text: backend.scanning ? qsTr("Scanning…") : qsTr("Choose music folder")
                                        enabled: !backend.scanning
                                        implicitHeight: 38
                                        cornerRadius: 10
                                        fontSize: 13
                                        boldText: true
                                        accentColor: root.appAccent
                                        accentForeground: root.appAccentForeground
                                        foregroundColor: root.appForeground
                                        mutedColor: root.mutedColor
                                        reducedMotion: backend.reducedMotion
                                        onClicked: backend.chooseFolder()
                                    }

                                    Label {
                                        visible: backend.sourcesModel.count === 0 && !backend.scanning
                                        text: qsTr("You can also add folders anytime from the sidebar.")
                                        font.pixelSize: 12
                                        color: root.mutedColor
                                    }
                                }
                            }
                        }

                        Item { Layout.fillHeight: true }
                    }
                }

                // STEP 1: Privacy & Opt-In Online Lookups
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 28
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label {
                                text: qsTr("Privacy & online lookups")
                                font.pixelSize: 22
                                font.bold: true
                                color: root.appForeground
                            }
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Omelody stays completely offline unless you turn these on. Online lookups use keyless public HTTPS APIs — no accounts, no tracking, and your audio files never leave your computer.")
                                font.pixelSize: 13
                                color: root.mutedColor
                                wrapMode: Text.WordWrap
                            }
                        }

                        // Toggle Card 1: Auto-fetch artwork & metadata on launch
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: metaRow.implicitHeight + 32
                            radius: 12
                            color: root.panelColor
                            border.color: backend.autoFetchMissingOnLaunch ? Qt.alpha(root.appAccent, 0.45) : root.borderColor
                            border.width: 1

                            RowLayout {
                                id: metaRow
                                anchors.fill: parent
                                anchors.margins: 16
                                spacing: 14

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Label {
                                        text: qsTr("Auto-fetch missing album art & metadata on launch")
                                        font.pixelSize: 14
                                        font.bold: true
                                        color: root.appForeground
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: qsTr("Queries Deezer and iTunes over HTTPS for missing album covers and untagged track albums. Skips untagged raw filenames in background batches.")
                                        font.pixelSize: 12
                                        color: root.mutedColor
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                Switch {
                                    checked: backend.autoFetchMissingOnLaunch
                                    focusPolicy: Qt.NoFocus
                                    onToggled: backend.setAutoFetchMissingOnLaunch(checked)
                                }
                            }
                        }

                        // Toggle Card 2: Auto-fetch synced lyrics
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: lyricsRow.implicitHeight + 32
                            radius: 12
                            color: root.panelColor
                            border.color: backend.autoFetchLyrics ? Qt.alpha(root.appAccent, 0.45) : root.borderColor
                            border.width: 1

                            RowLayout {
                                id: lyricsRow
                                anchors.fill: parent
                                anchors.margins: 16
                                spacing: 14

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Label {
                                        text: qsTr("Auto-fetch synchronized karaoke lyrics")
                                        font.pixelSize: 14
                                        font.bold: true
                                        color: root.appForeground
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: qsTr("Queries LRCLIB over HTTPS when local .lrc or embedded lyrics are missing, and caches results locally for offline reuse.")
                                        font.pixelSize: 12
                                        color: root.mutedColor
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                Switch {
                                    checked: backend.autoFetchLyrics
                                    focusPolicy: Qt.NoFocus
                                    onToggled: backend.setAutoFetchLyrics(checked)
                                }
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: 38
                            radius: 9
                            color: Qt.alpha(root.appAccent, 0.08)
                            border.color: Qt.alpha(root.appAccent, 0.22)
                            border.width: 1

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                spacing: 8
                                Icon { name: "shield"; size: 15; color: root.appAccent }
                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("All listening stats and playback history stay 100% local in SQLite.")
                                    font.pixelSize: 12
                                    color: root.appForeground
                                    elide: Text.ElideRight
                                }
                            }
                        }

                        Item { Layout.fillHeight: true }
                    }
                }

                // STEP 2: Look & Playback Preferences
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 28
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label {
                                text: qsTr("Make it yours")
                                font.pixelSize: 22
                                font.bold: true
                                color: root.appForeground
                            }
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Pick your appearance and playback defaults. Everything can be adjusted anytime in Settings (Ctrl+,).")
                                font.pixelSize: 13
                                color: root.mutedColor
                                wrapMode: Text.WordWrap
                            }
                        }

                        // Theme mode picker
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: themeCol.implicitHeight + 28
                            radius: 12
                            color: root.panelColor
                            border.color: root.borderColor
                            border.width: 1

                            ColumnLayout {
                                id: themeCol
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: 10

                                Label {
                                    text: qsTr("Theme")
                                    font.pixelSize: 13
                                    font.bold: true
                                    color: root.appForeground
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Repeater {
                                        model: [
                                            { id: "desktop", label: qsTr("Follow desktop") },
                                            { id: "dark", label: qsTr("Dark") },
                                            { id: "amoled", label: qsTr("AMOLED") },
                                            { id: "light", label: qsTr("Light") }
                                        ]
                                        delegate: SleekButton {
                                            required property var modelData
                                            Layout.fillWidth: true
                                            variant: "pill"
                                            active: backend.themeMode === modelData.id
                                            text: modelData.label
                                            implicitHeight: 34
                                            fontSize: 12
                                            boldText: active
                                            accentColor: root.appAccent
                                            accentForeground: root.appAccentForeground
                                            foregroundColor: root.appForeground
                                            mutedColor: root.mutedColor
                                            reducedMotion: backend.reducedMotion
                                            onClicked: backend.setThemeMode(modelData.id)
                                        }
                                    }
                                }
                            }
                        }

                        // Compact playback/look toggles
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: prefCol.implicitHeight + 28
                            radius: 12
                            color: root.panelColor
                            border.color: root.borderColor
                            border.width: 1

                            ColumnLayout {
                                id: prefCol
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: 10

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 14
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 1
                                        Label { Layout.fillWidth: true; text: qsTr("Ambient album glow"); font.pixelSize: 13; font.bold: true; color: root.appForeground; wrapMode: Text.WordWrap }
                                        Label { Layout.fillWidth: true; text: qsTr("Subtly tints the workspace with the active track's artwork"); font.pixelSize: 11; color: root.mutedColor; wrapMode: Text.WordWrap }
                                    }
                                    Switch {
                                        checked: backend.ambientGlow
                                        focusPolicy: Qt.NoFocus
                                        onToggled: backend.setAmbientGlow(checked)
                                    }
                                }

                                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.borderColor }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 14
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 1
                                        Label { Layout.fillWidth: true; text: qsTr("Gapless playback"); font.pixelSize: 13; font.bold: true; color: root.appForeground; wrapMode: Text.WordWrap }
                                        Label { Layout.fillWidth: true; text: qsTr("Seamless transitions for live albums and continuous mixes"); font.pixelSize: 11; color: root.mutedColor; wrapMode: Text.WordWrap }
                                    }
                                    Switch {
                                        checked: backend.gapless
                                        focusPolicy: Qt.NoFocus
                                        onToggled: backend.setGapless(checked)
                                    }
                                }

                                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.borderColor }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 14
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 1
                                        Label { Layout.fillWidth: true; text: qsTr("Desktop track notifications"); font.pixelSize: 13; font.bold: true; color: root.appForeground; wrapMode: Text.WordWrap }
                                        Label { Layout.fillWidth: true; text: qsTr("Show a brief notification when tracks change in the background"); font.pixelSize: 11; color: root.mutedColor; wrapMode: Text.WordWrap }
                                    }
                                    Switch {
                                        checked: backend.notificationsEnabled
                                        focusPolicy: Qt.NoFocus
                                        onToggled: backend.setNotificationsEnabled(checked)
                                    }
                                }
                            }
                        }

                        Item { Layout.fillHeight: true }
                    }
                }
            }

            // Footer action bar
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: 64

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 1
                    color: root.borderColor
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 24
                    anchors.rightMargin: 24
                    spacing: 10

                    SleekButton {
                        variant: "ghost"
                        text: root.step === 0 ? qsTr("Skip setup") : qsTr("Back")
                        implicitHeight: 36
                        cornerRadius: 9
                        fontSize: 13
                        accentColor: root.appAccent
                        accentForeground: root.appAccentForeground
                        foregroundColor: root.mutedColor
                        mutedColor: root.mutedColor
                        reducedMotion: backend.reducedMotion
                        onClicked: {
                            if (root.step === 0) {
                                backend.completeOnboarding()
                                root.finished()
                            } else {
                                root.step -= 1
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    SleekButton {
                        objectName: "onboardingNextBtn"
                        variant: "primary"
                        text: root.step < 2 ? qsTr("Continue") : qsTr("Start listening")
                        implicitHeight: 36
                        cornerRadius: 9
                        fontSize: 13
                        boldText: true
                        accentColor: root.appAccent
                        accentForeground: root.appAccentForeground
                        foregroundColor: root.appForeground
                        mutedColor: root.mutedColor
                        reducedMotion: backend.reducedMotion
                        onClicked: {
                            if (root.step < 2) {
                                root.step += 1
                            } else {
                                backend.completeOnboarding()
                                if (backend.autoFetchMissingOnLaunch && backend.totalTrackCount > 0)
                                    backend.checkMissingDataOnLaunch()
                                root.finished()
                            }
                        }
                    }
                }
            }
        }
    }
}
