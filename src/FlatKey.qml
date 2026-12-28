import QtQuick
import QtQuick.Controls

// A button that shows whether what it names is on: filled while on, or for a
// plain one, only its icon and caption take the color.
AbstractButton {
    id: key

    property bool on: false
    property bool plain: false
    property bool captioned: true
    property string drawing: ""
    property string tip: ""
    property color lit: theme.accent
    property color surface: theme.background
    // Readable on the lit color, whichever the theme has.
    readonly property color captionColor: lit.r * 0.299 + lit.g * 0.587 + lit.b * 0.114 > 0.5 ? "black" : "white"
    readonly property color ink: on ? (plain ? lit : captionColor) : hovered ? theme.foreground : theme.soft

    // From the caption's own size: its shown width follows the button's.
    implicitWidth: Math.max(32, (drawing !== "" ? 18 : 0) + (captioned ? Math.ceil(caption.implicitWidth) + 16 : 12)
                                + (drawing !== "" && captioned ? 8 : 0))
    implicitHeight: 32
    padding: 0
    focusPolicy: Qt.NoFocus
    Accessible.role: Accessible.CheckBox
    Accessible.name: text
    Accessible.checked: on
    ToolTip.visible: hovered && ToolTip.text !== ""
    ToolTip.delay: 600
    ToolTip.text: tip !== "" ? tip : captioned ? "" : text

    background: Rectangle {
        radius: theme.radius
        color: key.plain ? (key.hovered ? theme.track : "transparent")
                         : key.on ? key.lit : key.hovered ? theme.track : key.surface
        Behavior on color { ColorAnimation { duration: 120 } }
    }
    contentItem: Item {
        Row {
            anchors.centerIn: parent
            spacing: 8

            LineIcon {
                visible: key.drawing !== ""
                anchors.verticalCenter: parent.verticalCenter
                width: 18
                height: 18
                name: key.drawing
                color: key.ink
            }
            Label {
                id: caption
                visible: key.captioned
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, Math.max(0, key.width - (key.drawing !== "" ? 32 : 2)))
                text: key.text
                color: key.ink
                elide: Text.ElideRight
                font.pixelSize: 13
            }
        }
    }
}
