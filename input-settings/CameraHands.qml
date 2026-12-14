// The Hands page's real-hand passthrough (camera_hands.py). The tight
// profile and the forgiving mask keep separate edge settings.
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

ColumnLayout {
    id: box
    property QtObject hands                         // InputPages.qml sets it: backend.cameraHands
    readonly property var look: hands.look
    readonly property var ranges: hands.ranges
    spacing: Kirigami.Units.smallSpacing
    Layout.maximumWidth: Kirigami.Units.gridUnit * 30
    Timer {
        running: box.visible && box.hands.on
        triggeredOnStart: true
        interval: 1000
        repeat: true
        onTriggered: box.hands.refresh()
    }

    Controls.Switch {
        objectName: "cameraHandsSwitch"
        text: "Show your real hands from the headset's cameras"
        checked: box.hands.on
        onToggled: box.hands.setOn(checked)
    }
    Ft.Hint {
        text: box.hands.cutoutsOn
              ? "The older passthrough (holes in the screens) is still on. Using this switch turns it off."
              : "Your own hands, in place of a drawn hand model. Off, the model picked under Hands & avatar is drawn."
    }
    Controls.Switch {
        objectName: "cameraHandsColourSwitch"
        text: "Use colour hands when available"
        checked: box.hands.colour
        enabled: box.hands.on
        onToggled: box.hands.setColour(checked)
    }
    Ft.Hint {
        text: "Colour needs Room View on: Arcturus Camera Control stops the colour cameras while it's off, so hands over your screens in the void are black and white. They also turn black and white during night vision. Turn this off to keep hands black and white. Room View is unchanged."
    }
    Ft.Hint {
        objectName: "cameraHandsColourNote"
        visible: box.hands.on && text !== ""
        text: box.hands.colourNote
    }
    Controls.Switch {
        objectName: "cameraHandsArmSwitch"
        text: "Show forearms"
        checked: box.hands.arm
        enabled: box.hands.on
        onToggled: box.hands.setArm(checked)
    }
    Controls.Switch {
        objectName: "cameraHandsGuideSwitch"
        text: "Offer setup for new hand sizes"
        checked: box.hands.guide
        enabled: box.hands.on
        onToggled: box.hands.setGuide(checked)
    }
    RowLayout {
        enabled: box.hands.on
        Controls.Button {
            objectName: "cameraHandsFit"
            text: "Fit my hands"
            onClicked: box.hands.fit()
        }
        Controls.Button {
            text: "Skip setup"
            onClicked: box.hands.skipFit()
        }
    }
    Ft.Hint {
        text: "Match the outlines with the backs of your hands facing you. When both turn green, turn your palms toward the headset. This replaces your saved measurements."
    }
    Controls.Switch {
        objectName: "cameraHandsTightSwitch"
        text: "Tight hand profile"
        checked: box.hands.tight
        enabled: box.hands.on
        onToggled: box.hands.setTight(checked)
    }
    Ft.Hint {
        text: "Tries to follow your fingers as closely as possible. The edges can flicker or clip as you move. Turn this off to adjust the mask margin."
    }
    GridLayout {
        columns: 2
        columnSpacing: Kirigami.Units.largeSpacing
        rowSpacing: Kirigami.Units.smallSpacing
        enabled: box.hands.on

        Controls.Label { text: box.hands.tight ? "Edge:" : "Mask margin:"; Layout.alignment: Qt.AlignRight | Qt.AlignVCenter }
        RowLayout {
            Controls.Label { text: "tighter"; opacity: 0.7 }
            Controls.Slider {
                id: marginSlider
                objectName: "cameraHandsMarginSlider"
                visible: !box.hands.tight
                Accessible.name: "Mask margin"
                from: box.ranges.margin.min
                to: box.ranges.margin.max
                stepSize: box.ranges.margin.step
                snapMode: Controls.Slider.SnapAlways
                value: box.look.margin
                Layout.preferredWidth: Kirigami.Units.gridUnit * 12
                onMoved: box.hands.setLook("margin", value)
            }
            Controls.Slider {
                id: growSlider
                visible: box.hands.tight
                Accessible.name: "Edge"
                objectName: "cameraHandsGrowSlider"
                from: box.ranges.grow.min
                to: box.ranges.grow.max
                stepSize: box.ranges.grow.step
                snapMode: Controls.Slider.SnapAlways
                value: box.look.grow
                Layout.preferredWidth: Kirigami.Units.gridUnit * 12
                onMoved: box.hands.setLook("grow", value)
            }
            Controls.Label { text: "wider"; opacity: 0.7 }
            Controls.Label { text: (box.hands.tight ? growSlider.value : marginSlider.value) + " mm"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
        }
        Item { Layout.preferredWidth: 1 }
        Ft.Hint {
            text: box.hands.tight
                  ? "Sets the edge when the camera cannot tell your fingers from the background."
                  : "Adds space around your tracked fingers before the edge fades. A wider margin can show more of the room between your fingers."
        }

        Controls.Label { text: "Softness:"; Layout.alignment: Qt.AlignRight | Qt.AlignVCenter }
        RowLayout {
            Controls.Label { text: "hard"; opacity: 0.7 }
            Controls.Slider {
                id: softSlider
                objectName: "cameraHandsSoftSlider"
                from: box.ranges.soft.min
                to: box.ranges.soft.max
                stepSize: box.ranges.soft.step
                snapMode: Controls.Slider.SnapAlways
                value: box.look.soft
                Layout.preferredWidth: Kirigami.Units.gridUnit * 12
                onMoved: box.hands.setLook("soft", value)
            }
            Controls.Label { text: "soft"; opacity: 0.7 }
            Controls.Label { text: softSlider.value + " mm"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
        }
        Item { Layout.preferredWidth: 1 }
        Ft.Hint { text: "How much of the edge fades out instead of ending in a line." }

        Controls.Label { text: "Brightness:"; Layout.alignment: Qt.AlignRight | Qt.AlignVCenter }
        RowLayout {
            Controls.Label { text: "darker"; opacity: 0.7 }
            Controls.Slider {
                id: brightSlider
                objectName: "cameraHandsBrightSlider"
                from: box.ranges.bright.min
                to: box.ranges.bright.max
                stepSize: box.ranges.bright.step
                snapMode: Controls.Slider.SnapAlways
                value: box.look.bright
                Layout.preferredWidth: Kirigami.Units.gridUnit * 12
                onMoved: box.hands.setLook("bright", value)
            }
            Controls.Label { text: "brighter"; opacity: 0.7 }
            Controls.Label { text: Math.round(brightSlider.value * 100) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
            Controls.ToolButton {
                objectName: "cameraHandsDefaults"
                icon.name: "edit-undo"
                display: Controls.AbstractButton.IconOnly
                text: "Defaults"
                Controls.ToolTip.text: "Reset edge, mask margin, softness and brightness"
                Controls.ToolTip.visible: hovered
                onClicked: box.hands.resetLook()
            }
        }
    }
    Controls.Button {
        objectName: "cameraHandsRecord"
        text: box.hands.recording ? "Stop recording" : "Record an 8-second fit sample"
        enabled: box.hands.recording || box.hands.on
        onClicked: box.hands.recording ? box.hands.stopRecording() : box.hands.recordFit()
    }
    Ft.Hint {
        text: "Saves hand images, a little of the background and joint positions on this headset. No audio or upload."
    }
    Ft.Hint {
        visible: text !== ""
        text: box.hands.sampleNote
    }
}
