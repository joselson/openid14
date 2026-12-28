import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One channel in a mix: name, level, balance and mute on one line, or on two
// where that would leave the slider too short.
Rectangle {
    id: row

    required property var control
    property string name
    property string level
    property bool selected: false
    property bool showPhase: false
    property bool compact: false
    signal picked()

    implicitHeight: compact ? 62 : 42
    radius: theme.radius
    color: selected ? theme.panel : "transparent"

    TapHandler { onPressedChanged: if (pressed) row.picked() }
    Rectangle {
        visible: row.selected
        anchors.left: parent.left
        width: 2
        height: parent.height
        color: theme.accent
    }

    GridLayout {
        anchors.verticalCenter: parent.verticalCenter
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: 14
        anchors.rightMargin: 8
        columnSpacing: row.compact ? 6 : 14
        rowSpacing: 0

        LineIcon {
            Layout.row: 0
            Layout.column: 0
            name: row.control.kind
            color: theme.soft
        }
        RowLayout {
            Layout.row: 0
            Layout.column: 1
            Layout.fillWidth: row.compact
            Layout.preferredWidth: row.compact ? 60 : 112
            spacing: 4

            Label {
                Layout.fillWidth: true
                text: row.name
                horizontalAlignment: Text.AlignLeft
                // Shrinks before it is cut off: the number at its end matters.
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 10
                elide: Text.ElideRight
                font.pixelSize: 14
                color: row.control.quiet ? theme.soft : theme.foreground
            }
            FlatKey {
                objectName: "boost"
                visible: row.control.hasBoost
                implicitHeight: 26
                text: "+10"
                tip: qsTr("Boost this mic by 10 dB, in recordings too")
                Accessible.name: tip
                plain: !on
                on: row.control.boost
                onClicked: { row.picked(); row.control.toggleBoost() }
            }
        }
        LevelSlider {
            objectName: "fader"
            Layout.row: row.compact ? 1 : 0
            Layout.column: row.compact ? 0 : 2
            Layout.columnSpan: row.compact ? 2 : 1
            Layout.fillWidth: true
            Accessible.role: Accessible.Slider
            Accessible.name: row.name
            position: row.control.position
            known: row.control.known
            muted: row.control.quiet
            onMoved: position => row.control.moveTo(position)
            onNudged: db => { row.picked(); row.control.nudge(db) }
        }
        Label {
            objectName: "level"
            Layout.row: 0
            Layout.column: row.compact ? 2 : 3
            Layout.preferredWidth: row.compact ? 62 : 72
            text: row.level
            horizontalAlignment: Text.AlignRight
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 9
            font.pixelSize: 13
            font.features: { "tnum": 1 }
            color: row.control.known && !row.control.quiet ? theme.foreground : theme.soft
        }
        PanSlider {
            Layout.row: row.compact ? 1 : 0
            Layout.column: row.compact ? 2 : 4
            Layout.columnSpan: row.compact ? 4 : 1
            Layout.preferredWidth: 84
            Layout.fillWidth: row.compact
            Layout.alignment: Qt.AlignRight
            Layout.maximumWidth: row.compact ? 130 : 84
            pan: row.control.pan
            onMoved: pan => { row.picked(); row.control.setPan(pan) }
        }
        FlatKey {
            visible: row.showPhase
            // Holds its place where there is none, so the columns line up.
            opacity: row.control.hasPhase ? 1 : 0
            enabled: row.control.hasPhase
            Layout.row: 0
            Layout.column: row.compact ? 3 : 5
            plain: true
            captioned: false
            text: qsTr("Phase")
            drawing: "phase"
            on: row.control.phase
            onClicked: { row.picked(); row.control.togglePhase() }
        }
        FlatKey {
            objectName: "solo"
            Layout.row: 0
            Layout.column: row.compact ? 4 : 6
            // The letter every mixer has on this button.
            text: "S"
            tip: qsTr("Hear only this channel")
            Accessible.name: tip
            plain: !on
            lit: theme.colors.yellow
            on: row.control.solo
            onClicked: { row.picked(); row.control.toggleSolo() }
        }
        FlatKey {
            objectName: "mute"
            Layout.row: 0
            Layout.column: row.compact ? 5 : 7
            plain: true
            captioned: false
            text: qsTr("Mute")
            drawing: row.control.muted ? "muted" : "sound"
            lit: theme.colors.red
            on: row.control.muted
            onClicked: { row.picked(); row.control.toggleMute() }
        }
    }
}
