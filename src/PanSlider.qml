import QtQuick
import QtQuick.Controls

// Left to right, filled from the middle towards the louder side. It always
// reads left to right: the sides are the listener's, not the text's.
Item {
    id: slider

    property real pan: 0
    signal moved(real pan)

    readonly property real travel: Math.max(1, width - knob.width)

    function panText() {
        const amount = Math.round(Math.abs(pan) * 100)
        return amount === 0 ? qsTr("Center") : (pan < 0 ? qsTr("L %1") : qsTr("R %1")).arg(amount)
    }

    implicitWidth: 84
    implicitHeight: 32
    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: true
    Accessible.role: Accessible.Slider
    Accessible.name: qsTr("Balance") + ", " + panText()
    ToolTip.visible: area.containsMouse || area.pressed
    ToolTip.delay: area.pressed ? 0 : 500
    ToolTip.text: qsTr("Balance") + ": " + panText()

    Rectangle {
        anchors.centerIn: parent
        width: parent.width
        height: 2
        color: theme.track
    }
    Rectangle {
        anchors.centerIn: parent
        width: 2
        height: 8
        color: theme.track
    }
    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        x: Math.min(slider.width / 2, knob.x + knob.width / 2)
        width: Math.abs(slider.width / 2 - knob.x - knob.width / 2)
        height: 2
        color: theme.soft
    }
    Rectangle {
        id: knob
        x: (slider.pan + 1) / 2 * slider.travel
        anchors.verticalCenter: parent.verticalCenter
        width: 8
        height: 8
        radius: 4
        color: slider.pan === 0 ? theme.soft : theme.foreground
    }
    MouseArea {
        id: area
        property real lastX: 0
        property real at: 0

        anchors.fill: parent
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.PointingHandCursor
        onPressed: mouse => { lastX = mouse.x; at = slider.pan }
        onPositionChanged: mouse => {
            if (!pressed)
                return
            const step = (mouse.x - lastX) / slider.travel * 2
            lastX = mouse.x
            if (step === 0)
                return
            at = Math.max(-1, Math.min(1, at + step))
            slider.moved(Math.abs(at) < 0.06 ? 0 : at)
        }
        onDoubleClicked: slider.moved(0)
    }
}
