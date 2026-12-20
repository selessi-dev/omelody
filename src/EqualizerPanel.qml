import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ColumnLayout {
    id: root
    spacing: 12

    property color appAccent: theme.accent
    property color mutedColor: theme.colors.muted

    readonly property var bandLabels: ["29", "59", "119", "237", "474", "947", "1.8k", "3.7k", "7.5k", "15k"]

    RowLayout {
        Layout.fillWidth: true
        spacing: 10

        Label {
            text: qsTr("10-band equalizer")
            font.pixelSize: 15
            font.bold: true
        }

        Switch {
            id: eqToggle
            objectName: "eqSwitch"
            checked: backend.eqEnabled
            focusPolicy: Qt.TabFocus
            onToggled: backend.setEqEnabled(checked)
        }

        Item { Layout.fillWidth: true }

        ComboBox {
            id: presetBox
            Layout.preferredWidth: 156
            model: backend.eqPresetNames
            currentIndex: Math.max(0, backend.eqPresetNames.indexOf(backend.eqPreset))
            focusPolicy: Qt.TabFocus
            Material.roundedScale: theme.radius
            onActivated: index => backend.applyEqPreset(backend.eqPresetNames[index])
        }

        SleekButton {
            variant: "ghost"
            text: qsTr("Reset")
            implicitHeight: 28
            cornerRadius: 14
            fontSize: 12
            accentColor: root.appAccent
            mutedColor: root.mutedColor
            reducedMotion: backend.reducedMotion
            onClicked: backend.resetEqualizer()
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.preferredHeight: 168
        spacing: 6
        opacity: backend.eqEnabled ? 1.0 : 0.45

        Repeater {
            model: 10
            delegate: ColumnLayout {
                id: bandCol
                required property int index
                readonly property double bandValue: index < backend.eqBands.length ? backend.eqBands[index] : 0.0

                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 4

                Label {
                    Layout.alignment: Qt.AlignHCenter
                    text: (bandCol.bandValue > 0.05 ? "+" : "") + bandCol.bandValue.toFixed(1)
                    font.pixelSize: 10
                    color: Math.abs(bandCol.bandValue) > 0.05 && backend.eqEnabled ? root.appAccent : root.mutedColor
                }

                Slider {
                    id: bandSlider
                    Layout.alignment: Qt.AlignHCenter
                    Layout.fillHeight: true
                    orientation: Qt.Vertical
                    from: -12
                    to: 12
                    stepSize: 0.5
                    enabled: backend.eqEnabled
                    focusPolicy: Qt.TabFocus
                    value: pressed ? value : bandCol.bandValue
                    onMoved: backend.setEqBand(bandCol.index, value)
                }

                Label {
                    Layout.alignment: Qt.AlignHCenter
                    text: root.bandLabels[bandCol.index]
                    font.pixelSize: 10
                    color: root.mutedColor
                }
            }
        }
    }
}
