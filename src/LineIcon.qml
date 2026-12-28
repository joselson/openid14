import QtQuick
import QtQuick.Shapes

// A small line drawing in any color, so it follows the theme.
Item {
    id: icon

    property string name
    property color color: theme.foreground
    readonly property var drawings: ({
        mic: "M9 6 a3 3 0 0 1 6 0 v5 a3 3 0 0 1 -6 0 z M5 11 a7 7 0 0 0 14 0 M12 18 v3",
        micOff: "M9 6 a3 3 0 0 1 6 0 v5 a3 3 0 0 1 -6 0 z M5 11 a7 7 0 0 0 14 0 M12 18 v3 M4 3 L20 21",
        computer: "M3 4 h18 v12 h-18 z M8 20 h8",
        digital: "M4 12 h3 v-6 h5 v12 h5 v-6 h3",
        headphones: "M4 15 v-2 a8 8 0 0 1 16 0 v2 M3 14 h4 v6 h-4 z M17 14 h4 v6 h-4 z",
        speakers: "M6 3 h12 v18 h-12 z M9 14 a3 3 0 1 0 6 0 a3 3 0 1 0 -6 0 M12 7 v0.1",
        sound: "M4 9 v6 h4 l5 4 v-14 l-5 4 z M16.5 9 a4 4 0 0 1 0 6 M19 6.5 a8 8 0 0 1 0 11",
        muted: "M4 9 v6 h4 l5 4 v-14 l-5 4 z M17 9.5 l5 5 M22 9.5 l-5 5",
        phase: "M5 12 a7 7 0 1 0 14 0 a7 7 0 1 0 -14 0 M6 19 L18 5",
        bookmark: "M6 4 h12 v17 l-6 -5 l-6 5 z",
        bin: "M4 7 h16 M9 7 v-3 h6 v3 M6 7 l1 13 h10 l1 -13",
        list: "M4 6 h16 M4 12 h16 M4 18 h16"
    })

    implicitWidth: 20
    implicitHeight: 20

    Shape {
        width: 24
        height: 24
        scale: icon.width / 24
        transformOrigin: Item.TopLeft
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            strokeColor: icon.color
            strokeWidth: 1.8
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: icon.drawings[icon.name] || "" }
        }
    }
}
