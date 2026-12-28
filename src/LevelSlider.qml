import QtQuick

// A level, quiet to loud in reading direction. Dragging moves it from where it
// is, wherever it was grabbed, so a stray click never makes a level jump.
Item {
    id: slider

    property real position: 0
    property bool known: true
    property bool muted: false
    signal moved(real position)
    signal nudged(real db)

    readonly property bool mirrored: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property real travel: Math.max(1, width - thumb.width)
    property real shown: position
    Behavior on shown { enabled: !area.pressed; NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }

    implicitWidth: 160
    implicitHeight: 32
    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: true

    Rectangle {
        id: track
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        height: 6
        radius: Math.min(3, theme.radius)
        color: theme.track

        Rectangle {
            visible: slider.known
            x: slider.mirrored ? parent.width - width : 0
            width: slider.shown * slider.travel + thumb.width / 2
            height: parent.height
            radius: parent.radius
            color: slider.muted ? theme.colors.muted : theme.accent
            Behavior on color { ColorAnimation { duration: 140 } }
        }
    }
    Rectangle {
        id: thumb
        x: (slider.mirrored ? 1 - slider.shown : slider.shown) * slider.travel
        anchors.verticalCenter: parent.verticalCenter
        width: 8
        height: area.pressed || area.containsMouse ? 24 : 20
        radius: Math.min(4, theme.radius)
        // Hollow while the real level isn't known.
        color: slider.known ? (slider.muted ? theme.soft : theme.foreground) : theme.background
        border.width: slider.known ? 0 : 1
        border.color: theme.soft
        Behavior on height { NumberAnimation { duration: 100 } }
    }
    MouseArea {
        id: area
        property real lastX: 0
        property real at: 0

        anchors.fill: parent
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.PointingHandCursor
        onPressed: mouse => { lastX = mouse.x; at = slider.position }
        onPositionChanged: mouse => {
            if (!pressed)
                return
            // Shift moves a tenth as far, for small corrections.
            const step = (mouse.x - lastX) / slider.travel * (slider.mirrored ? -1 : 1)
                       * (mouse.modifiers & Qt.ShiftModifier ? 0.1 : 1)
            lastX = mouse.x
            if (step === 0)
                return
            at = Math.max(0, Math.min(1, at + step))
            slider.moved(at)
        }
        onWheel: wheel => {
            if (wheel.angleDelta.y !== 0)
                slider.nudged(wheel.angleDelta.y / 120)
        }
    }
}
