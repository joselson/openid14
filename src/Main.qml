import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 960
    height: 600
    minimumWidth: 340
    minimumHeight: 320
    visible: true
    title: "Openid14"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // Too narrow for the outputs beside the channels, so they go above.
    readonly property bool narrow: width < 680
    readonly property int edge: width < 480 ? 6 : 16
    property bool showAll: false
    readonly property var shownStrips: backend.strips.filter(s => showAll || s.kind !== "digital")
    readonly property var controls: [backend.headphones, backend.speakers].concat(shownStrips)
    property var selected: backend.headphones

    function stripName(strip) {
        if (strip.kind === "mic")
            return qsTr("Mic %1").arg(strip.number)
        if (strip.kind === "computer")
            return qsTr("Computer %1").arg(strip.number + "/" + (strip.number + 1))
        return qsTr("Digital %1").arg(strip.number)
    }
    function select(step) {
        const at = controls.indexOf(selected)
        selected = controls[Math.max(0, Math.min(controls.length - 1, at + step))]
        const strip = stripItems.itemAt(shownStrips.indexOf(selected))
        if (strip)
            reveal(channels.y + strip.y, strip.height)
        else
            reveal(0, 1)
    }
    function reveal(top, height) {
        page.contentY = Math.max(top + height - page.height, Math.min(page.contentY, top))
    }
    function levelText(control, bare) {
        if (control.touched)
            return qsTr("Set by knob")
        if (!control.known)
            return qsTr("Not set")
        const number = control.silent ? "−∞" : control.db.toLocaleString(Qt.locale(translator.language), 'f', 1)
        return bare ? number : number + " dB"
    }
    function toggleShowAll() {
        showAll = !showAll
        // Nothing hidden may stay selected or keep its mix on the faders.
        if (!showAll) {
            backend.mix = 0
            if (controls.indexOf(selected) < 0)
                selected = backend.headphones
        }
    }
    function problem() {
        switch (backend.status) {
        case "connecting": return qsTr("Connecting to the iD14…")
        case "missing": return qsTr("Plug in the iD14 MKII to use the mixer.")
        case "denied": return qsTr("This user isn't allowed to control the iD14. See the README for the udev rule.")
        case "busy": return qsTr("Another program is controlling the iD14. Close or disconnect it, such as MixiD.")
        case "failed": return qsTr("The iD14 isn't answering. Unplug it and plug it back in.")
        }
        return backend.troubled ? qsTr("The iD14 refused a change, so what is shown here may be wrong.") : ""
    }

    // Follow the knob closely while in use, less so beside another window,
    // and not at all while hidden.
    readonly property int followMs: visibility === Window.Minimized || !visible || !backend.exposed ? 0 : active ? 100 : 500
    onFollowMsChanged: backend.follow(followMs)
    Component.onCompleted: backend.follow(followMs)
    // The other program may have let go of the interface meanwhile.
    onActiveChanged: if (active && (backend.status === "busy" || backend.status === "denied")) backend.retry()

    // Behind a popup, or while typing a name, the keys do nothing here.
    readonly property bool clear: !help.visible && !presets.visible
    readonly property bool usable: backend.connected && clear
    Shortcut { sequence: "?"; enabled: !presets.visible; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !presets.visible; onActivated: Qt.quit() }
    Shortcut { sequence: "A"; enabled: win.clear; autoRepeat: false; onActivated: win.toggleShowAll() }
    Shortcut { sequence: "Space"; enabled: win.usable; autoRepeat: false; onActivated: backend.toggleHearMic() }
    Shortcut { sequence: "M"; enabled: win.usable; autoRepeat: false; onActivated: backend.headphones.toggleMute() }
    Shortcut { sequence: "Shift+M"; enabled: win.usable; autoRepeat: false; onActivated: backend.speakers.toggleMute() }
    Shortcut { sequence: "P"; enabled: win.clear; onActivated: presets.open() }
    Shortcut { sequence: "S"; enabled: win.usable && win.selected.kind !== "headphones" && win.selected.kind !== "speakers"; autoRepeat: false; onActivated: win.selected.toggleSolo() }
    Shortcut { sequence: "B"; enabled: win.usable && win.selected.hasBoost; autoRepeat: false; onActivated: win.selected.toggleBoost() }
    Shortcut { sequence: "D"; enabled: win.usable; autoRepeat: false; onActivated: backend.toggleDim() }
    Shortcut { sequence: "Left"; enabled: win.usable; onActivated: win.select(win.rightToLeft ? 1 : -1) }
    Shortcut { sequence: "Right"; enabled: win.usable; onActivated: win.select(win.rightToLeft ? -1 : 1) }
    Shortcut { sequence: "Up"; enabled: win.usable; onActivated: win.selected.nudge(1) }
    Shortcut { sequence: "Down"; enabled: win.usable; onActivated: win.selected.nudge(-1) }

    Item {
        id: root
        readonly property real sideWidth: win.narrow ? 0 : Math.max(310, Math.min(420, width * 0.36))
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        // Beside the channels, or in a narrow window scrolling above them.
        OutputPanel {
            id: outputs
            parent: win.narrow ? page.contentItem : root
            // Explicit positions aren't mirrored, so this one mirrors itself.
            x: !win.narrow && win.rightToLeft ? root.width - width : 0
            width: win.narrow ? root.width : root.sideWidth
            height: win.narrow ? Math.max(300, Math.min(430, page.height - channels.leastHeight - 24)) : root.height
            enabled: backend.connected
            opacity: enabled ? 1 : 0.4
            selected: win.selected
            levelText: win.levelText
            onPicked: control => win.selected = control
        }

        ColumnLayout {
            x: win.rightToLeft ? 0 : root.sideWidth
            width: root.width - root.sideWidth
            height: root.height
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 60
                Layout.leftMargin: win.edge + 14
                Layout.rightMargin: win.edge
                spacing: 6

                Rectangle {
                    Layout.preferredWidth: 8
                    Layout.preferredHeight: 8
                    Layout.rightMargin: 4
                    radius: 4
                    color: backend.connected ? theme.colors.green : theme.colors.red
                }
                Label {
                    objectName: "status"
                    Layout.fillWidth: true
                    text: "iD14 MKII"
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                }
                FlatKey {
                    objectName: "hearMic"
                    plain: true
                    text: qsTr("Hear my mic")
                    drawing: on ? "mic" : "micOff"
                    tip: qsTr("Recordings and calls are not affected")
                    enabled: backend.connected
                    opacity: enabled ? 1 : 0.4
                    on: backend.hearMic
                    onClicked: backend.toggleHearMic()
                }
                FlatKey {
                    objectName: "presetsKey"
                    plain: true
                    captioned: parent.width > 540
                    text: qsTr("Presets")
                    drawing: "bookmark"
                    onClicked: presets.open()
                }
                FlatKey {
                    objectName: "showAll"
                    plain: true
                    captioned: parent.width > 540
                    text: qsTr("All channels")
                    drawing: "list"
                    on: win.showAll
                    onClicked: win.toggleShowAll()
                }
                FlatKey {
                    plain: true
                    text: "?"
                    Accessible.name: qsTr("Keyboard shortcuts")
                    onClicked: help.open()
                }
            }

            Rectangle {
                objectName: "notice"
                Layout.fillWidth: true
                Layout.leftMargin: win.edge
                Layout.rightMargin: win.edge
                Layout.bottomMargin: 12
                visible: win.problem() !== ""
                implicitHeight: noticeRow.implicitHeight + 24
                radius: theme.radius
                color: theme.track

                RowLayout {
                    id: noticeRow
                    anchors.fill: parent
                    anchors.margins: 12
                    anchors.leftMargin: 14
                    spacing: 12

                    Label {
                        Layout.fillWidth: true
                        text: win.problem()
                        wrapMode: Text.Wrap
                    }
                    FlatKey {
                        objectName: "retry"
                        visible: !backend.connected && backend.status !== "connecting"
                        text: qsTr("Try again")
                        onClicked: backend.retry()
                    }
                }
            }

            Flickable {
                id: page
                objectName: "page"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentWidth: width
                contentHeight: Math.max(height, channels.above + channels.leastHeight + 12)
                interactive: contentHeight > height
                ScrollBar.vertical: ScrollBar {
                    id: bar
                    visible: page.interactive
                    padding: 1
                    contentItem: Rectangle {
                        implicitWidth: 4
                        radius: Math.min(2, theme.radius)
                        color: bar.pressed || bar.hovered ? theme.soft : theme.track
                    }
                    background: null
                }

                Column {
                    id: channels
                    objectName: "strips"
                    readonly property real above: win.narrow ? outputs.height + 12 : 0
                    readonly property real mixRoom: win.showAll ? mixes.height : 0
                    readonly property bool compact: width < 560
                    readonly property int least: compact ? 62 : 42
                    readonly property real leastHeight: least * win.shownStrips.length + mixRoom
                    readonly property real rowHeight: Math.max(least, Math.min(80,
                        (page.height - above - mixRoom - 12) / win.shownStrips.length))

                    x: win.edge
                    // Level with the dial when there is height to spare.
                    y: win.narrow ? above : Math.max(0, (page.height - height) / 2 - (win.showAll ? 0 : 30))
                    width: page.width - win.edge * 2
                    enabled: backend.connected
                    opacity: enabled ? 1 : 0.4

                    Item {
                        id: mixes
                        visible: win.showAll
                        width: parent.width
                        height: 44

                        Row {
                            anchors.left: parent.left
                            anchors.leftMargin: 14
                            spacing: 2
                            Repeater {
                                model: [qsTr("Main mix"), "Cue A", "Cue B"]
                                delegate: FlatKey {
                                    required property int index
                                    required property string modelData
                                    objectName: "mix" + index
                                    text: modelData
                                    surface: theme.panel
                                    on: backend.mix === index
                                    onClicked: backend.mix = index
                                }
                            }
                        }
                    }
                    Repeater {
                        id: stripItems
                        model: win.shownStrips
                        delegate: ChannelRow {
                            required property var modelData
                            objectName: modelData.kind + modelData.number
                            width: channels.width
                            height: channels.rowHeight
                            compact: channels.compact
                            control: modelData
                            name: win.stripName(modelData)
                            level: win.levelText(modelData)
                            selected: win.selected === modelData
                            showPhase: win.showAll
                            onPicked: win.selected = modelData
                        }
                    }
                }
            }
        }
    }

    PresetsPopup {
        id: presets
        objectName: "presets"
        parent: Overlay.overlay
        anchors.centerIn: parent
    }
    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 20
        Overlay.modal: Rectangle { color: "#99000000" }
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Space", action: qsTr("Hear my mic, on or off") },
                    { keys: "M", action: qsTr("Mute the headphones") },
                    { keys: "Shift+M", action: qsTr("Mute the speakers") },
                    { keys: "D", action: qsTr("Dim the sound") },
                    { keys: "← →", action: qsTr("Choose a fader") },
                    { keys: "↑ ↓", action: qsTr("Move it by 1 dB") },
                    { keys: "S", action: qsTr("Hear only the chosen channel") },
                    { keys: "B", action: qsTr("Boost the chosen mic by 10 dB") },
                    { keys: "P", action: qsTr("Presets") },
                    { keys: "A", action: qsTr("Show or hide all channels") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 12

                    Label {
                        Layout.preferredWidth: 68
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label {
                        Layout.preferredWidth: Math.min(implicitWidth, win.width - 160)
                        text: modelData.action
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }
}
