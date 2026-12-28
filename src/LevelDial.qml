import QtQuick
import QtQuick.Shapes

// An output's level as a knob, like the one on the interface. Turning it
// moves the level from where it is, so grabbing it never makes it jump.
Item {
    id: dial

    property real position: 0
    property bool known: true
    property bool muted: false
    property bool selected: false
    signal moved(real position)
    signal nudged(real db)
    signal picked()

    // Open at the bottom, a quarter of the circle.
    readonly property real begin: 135
    readonly property real sweep: 270
    readonly property real thickness: Math.max(8, width * 0.045)
    readonly property real ring: width / 2 - thickness / 2
    property real shown: position
    Behavior on shown { enabled: !area.pressed; NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }

    component Arc: ShapePath {
        id: arc
        property real sweep
        strokeWidth: dial.thickness
        fillColor: "transparent"
        capStyle: ShapePath.FlatCap
        PathAngleArc {
            centerX: dial.width / 2
            centerY: dial.height / 2
            radiusX: dial.ring
            radiusY: dial.ring
            startAngle: dial.begin
            sweepAngle: arc.sweep
        }
    }

    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        Arc { sweep: dial.sweep; strokeColor: theme.track }
    }
    Shape {
        anchors.fill: parent
        visible: dial.known && dial.shown > 0.002
        preferredRendererType: Shape.CurveRenderer
        Arc { sweep: dial.sweep * dial.shown; strokeColor: dial.muted ? theme.colors.muted : theme.accent }
    }
    Rectangle {
        id: face
        anchors.centerIn: parent
        width: Math.max(0, parent.width * 0.76)
        height: width
        radius: width / 2
        color: theme.background
        border.width: dial.selected ? 1 : 0
        border.color: theme.accent
    }
    // The mark on the knob, which turns the same way in every language.
    Item {
        LayoutMirroring.enabled: false
        LayoutMirroring.childrenInherit: true
        anchors.centerIn: parent
        width: face.width
        height: face.height
        rotation: dial.begin + dial.sweep * dial.shown

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: dial.width * 0.03
            width: dial.width * 0.06
            height: 3
            color: dial.known && !dial.muted ? theme.foreground : theme.soft
            antialiasing: true
        }
    }
    MouseArea {
        id: area
        property real at: 0
        property point last
        property bool turning: false

        function angle(p) { return Math.atan2(p.y - height / 2, p.x - width / 2) * 180 / Math.PI }
        function reach(p) { return Math.hypot(p.x - width / 2, p.y - height / 2) / (width / 2) }

        anchors.fill: parent
        preventStealing: true
        cursorShape: Qt.PointingHandCursor
        onPressed: mouse => {
            dial.picked()
            last = Qt.point(mouse.x, mouse.y)
            at = dial.position
            // Near the middle there is nothing to turn around, so there
            // dragging up or right turns it up.
            turning = reach(last) > 0.55
        }
        onPositionChanged: mouse => {
            const now = Qt.point(mouse.x, mouse.y)
            let step = 0
            if (!turning) {
                step = ((now.x - last.x) - (now.y - last.y)) / Math.max(160, dial.width)
            } else if (reach(now) > 0.2) {
                let turned = angle(now) - angle(last)
                turned -= 360 * Math.round(turned / 360)
                step = turned / dial.sweep
            }
            last = now
            if (step === 0)
                return
            at = Math.max(0, Math.min(1, at + step * (mouse.modifiers & Qt.ShiftModifier ? 0.1 : 1)))
            dial.moved(at)
        }
        onWheel: wheel => {
            if (wheel.angleDelta.y !== 0)
                dial.nudged(wheel.angleDelta.y / 120)
        }
    }
}
