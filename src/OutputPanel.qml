import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// What reaches the headphones and the speakers: one of them on the dial, the
// other a click away with its level still in sight.
Rectangle {
    id: panel

    property var selected
    // The output on the dial; stays when a channel is selected.
    property var control: backend.headphones
    property var levelText
    signal picked(var control)

    onSelectedChanged: if (selected === backend.headphones || selected === backend.speakers) control = selected
    color: theme.panel

    component OutputTab: AbstractButton {
        id: tab
        property var output
        property string drawing
        readonly property bool shown: panel.control === output

        Layout.fillWidth: true
        Layout.preferredWidth: 60
        implicitHeight: 52
        padding: 0
        leftPadding: 6
        rightPadding: 2
        focusPolicy: Qt.NoFocus
        Accessible.role: Accessible.PageTab
        Accessible.name: text
        onClicked: panel.picked(output)

        contentItem: RowLayout {
            spacing: 10
            LineIcon {
                name: tab.output.muted ? "muted" : tab.drawing
                color: tab.output.muted ? theme.colors.red : tab.shown ? theme.accent : theme.soft
            }
            ColumnLayout {
                spacing: 1
                Label {
                    Layout.fillWidth: true
                    text: tab.text
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    color: tab.shown || tab.hovered ? theme.foreground : theme.soft
                }
                Label {
                    Layout.fillWidth: true
                    text: panel.levelText(tab.output)
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    font.pixelSize: 11
                    color: theme.soft
                }
            }
        }
        background: Item {
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: tab.shown ? 2 : 1
                color: tab.shown ? theme.accent : theme.track
            }
        }
    }
    component OutputSwitch: FlatKey {
        Layout.fillWidth: true
        // The same for all, so they share the width equally.
        Layout.preferredWidth: 40
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        anchors.topMargin: 8
        spacing: 14

        RowLayout {
            Layout.fillWidth: true
            spacing: 0
            OutputTab {
                objectName: "headphones"
                text: qsTr("Headphones")
                drawing: "headphones"
                output: backend.headphones
            }
            OutputTab {
                objectName: "speakers"
                text: qsTr("Speakers")
                drawing: "speakers"
                output: backend.speakers
            }
        }
        Item {
            id: room
            Layout.fillWidth: true
            Layout.fillHeight: true

            LevelDial {
                id: dial
                objectName: "dial"
                anchors.centerIn: parent
                width: Math.max(60, Math.min(room.width - 8, room.height, 320))
                height: width
                position: panel.control.position
                known: panel.control.known
                muted: panel.control.muted
                selected: panel.selected === panel.control
                onPicked: panel.picked(panel.control)
                onMoved: position => panel.control.moveTo(position)
                onNudged: db => { panel.picked(panel.control); panel.control.nudge(db) }

                Label {
                    readonly property bool number: panel.control.known
                    objectName: "dialLevel"
                    anchors.centerIn: parent
                    width: dial.width * 0.56
                    height: dial.width * 0.3
                    text: number ? panel.levelText(panel.control, true) : panel.levelText(panel.control)
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    fontSizeMode: Text.Fit
                    wrapMode: number ? Text.NoWrap : Text.Wrap
                    minimumPixelSize: 9
                    font.pixelSize: Math.max(10, Math.round(dial.width * (number ? 0.16 : 0.08)))
                    font.weight: number ? Font.Light : Font.Normal
                    color: panel.control.muted || !number ? theme.soft : theme.foreground
                }
                Label {
                    visible: panel.control.known && dial.width > 120
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: dial.width * 0.6
                    text: "dB"
                    font.pixelSize: Math.max(10, Math.round(dial.width * 0.045))
                    color: theme.soft
                }
                // In the dial's open end.
                FlatKey {
                    objectName: "outputMute"
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    // A small dial has less room there than the button needs.
                    anchors.bottomMargin: Math.min(0, dial.width * 0.12 - height - 2)
                    captioned: dial.width >= 180
                    width: Math.min(implicitWidth, dial.width * 0.6)
                    height: dial.width >= 260 ? 32 : 26
                    text: qsTr("Mute")
                    drawing: panel.control.muted ? "muted" : "sound"
                    surface: theme.panel
                    lit: theme.colors.red
                    on: panel.control.muted
                    onClicked: { panel.picked(panel.control); panel.control.toggleMute() }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 2

            OutputSwitch {
                objectName: "dim"
                text: qsTr("Dim")
                tip: qsTr("Turn the sound down for a moment")
                on: backend.dim
                onClicked: backend.toggleDim()
            }
            OutputSwitch {
                text: qsTr("Mono")
                tip: qsTr("Play left and right together on both sides")
                on: backend.mono
                onClicked: backend.toggleMono()
            }
            OutputSwitch {
                text: qsTr("Phase")
                tip: qsTr("Invert one side, to check how a mix holds up")
                on: backend.phase
                onClicked: backend.togglePhase()
            }
            OutputSwitch {
                text: qsTr("Alt")
                tip: qsTr("Switch to a second pair of speakers")
                on: backend.alt
                onClicked: backend.toggleAlt()
            }
            OutputSwitch {
                text: qsTr("Talk")
                tip: qsTr("Send the talkback mic to the cue mixes")
                on: backend.talk
                onClicked: backend.toggleTalk()
            }
        }
    }
}
