import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Saved setups: click one to use it, or save the current one under a name.
Popup {
    id: popup

    // The one whose bin was clicked once; the second click deletes it.
    property string doomed: ""
    readonly property string typed: field.text.trim().replace(/\s+/g, " ")

    function save() {
        if (typed !== "" && backend.savePreset(typed))
            close()
    }

    modal: true
    focus: true
    padding: 20
    width: Math.min(360, parent ? parent.width - 24 : 360)
    height: Math.min(implicitHeight, parent ? parent.height - 24 : implicitHeight)
    Overlay.modal: Rectangle { color: "#99000000" }
    background: Rectangle {
        color: theme.background
        border.color: theme.track
        radius: theme.radius
    }
    onAboutToShow: { doomed = ""; field.text = "" }
    onOpened: field.forceActiveFocus()

    contentItem: ColumnLayout {
        spacing: 12
        // A popup is not an Item and doesn't inherit the window's mirroring.
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        Label {
            Layout.fillWidth: true
            text: qsTr("Presets")
            horizontalAlignment: Text.AlignLeft
            font.pixelSize: 15
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            visible: backend.presets.length === 0
            text: qsTr("Save the channels as they are now, to come back to them later.")
            horizontalAlignment: Text.AlignLeft
            wrapMode: Text.Wrap
            color: theme.soft
        }
        ListView {
            id: list
            objectName: "presetList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: Math.min(40, contentHeight)
            visible: count > 0
            implicitHeight: Math.min(contentHeight, 280)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: backend.presets

            delegate: AbstractButton {
                id: entry
                required property string modelData
                objectName: "preset " + modelData
                width: list.width
                height: 40
                enabled: backend.connected
                focusPolicy: Qt.NoFocus
                text: modelData
                onClicked: { backend.loadPreset(modelData); popup.close() }

                background: Rectangle {
                    radius: theme.radius
                    color: entry.hovered ? theme.panel : "transparent"
                }
                contentItem: RowLayout {
                    spacing: 8
                    Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: 10
                        text: entry.text
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                        opacity: entry.enabled ? 1 : 0.4
                    }
                    FlatKey {
                        objectName: "delete " + entry.modelData
                        readonly property bool sure: popup.doomed === entry.modelData
                        text: qsTr("Delete")
                        captioned: sure
                        plain: !sure
                        on: sure
                        lit: theme.colors.red
                        drawing: "bin"
                        onClicked: {
                            const name = entry.modelData
                            const again = sure
                            popup.doomed = again ? "" : name
                            // Last, as this row is gone once it returns.
                            if (again)
                                backend.deletePreset(name)
                        }
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            TextField {
                id: field
                objectName: "presetName"
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                maximumLength: 60
                placeholderText: qsTr("Name")
                onAccepted: popup.save()
            }
            FlatKey {
                objectName: "savePreset"
                Layout.preferredHeight: 44
                // Says so when the name is taken.
                text: backend.presets.indexOf(popup.typed) >= 0 ? qsTr("Replace") : qsTr("Save")
                implicitWidth: 84
                surface: theme.track
                enabled: popup.typed !== ""
                opacity: enabled ? 1 : 0.4
                onClicked: popup.save()
            }
        }
        Label {
            Layout.fillWidth: true
            text: backend.presetsTroubled ? qsTr("The presets couldn't be saved.")
                                          : qsTr("Headphone and speaker levels aren't part of a preset.")
            horizontalAlignment: Text.AlignLeft
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: backend.presetsTroubled ? theme.colors.red : theme.soft
        }
    }
}
