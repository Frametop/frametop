// The Hands page's real-hand passthrough (ft_input_settings.py: HANDS_CUTOUTS, HANDS_MATTE,
// HANDS_MATTE_OPACITY, HANDS_MATTE_MARGIN): the switch, then the hole's shape, how solid the hand
// shows through, and how far past its edge the hole reaches. One form row: InputPages.qml gives it
// its label.
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

ColumnLayout {
    id: box
    property QtObject backend                       // InputPages.qml sets it: ft_input_settings.py
    readonly property var range: backend.handsMarginRange
    readonly property bool circle: backend.handsMatte === "circle"
    spacing: Kirigami.Units.smallSpacing
    Layout.maximumWidth: Kirigami.Units.gridUnit * 30

    Controls.Switch {
        objectName: "handsCutoutsSwitch"
        text: "Show your real fingers in front of screens"
        checked: box.backend.handsCutouts
        onToggled: box.backend.setHandsCutouts(checked)
    }
    GridLayout {
        columns: 2
        columnSpacing: Kirigami.Units.largeSpacing
        rowSpacing: Kirigami.Units.smallSpacing
        enabled: box.backend.handsCutouts

        Controls.Label { text: "Shape:"; Layout.alignment: Qt.AlignRight | Qt.AlignTop }
        Ft.RadioChoices {
            objectName: "handsMatteChoices"
            value: box.backend.handsMatte
            choices: [
                { value: "mesh", text: "Fingers",
                  help: "A hole the shape of each finger, your palm and wrist: the screen stays between your fingers." },
                { value: "circle", text: "Whole hand (bubble)",
                  help: "A round bubble around each whole hand: steadier, but it hides more of the screen." }
            ]
            onChose: box.backend.setHandsMatte(picked)
        }

        Controls.Label { text: "Opacity:"; Layout.alignment: Qt.AlignRight | Qt.AlignVCenter }
        RowLayout {
            Controls.Label { text: "faint"; opacity: 0.7 }
            Controls.Slider {
                id: opacitySlider
                objectName: "handsOpacitySlider"
                from: 0.1
                to: 1
                stepSize: 0.05
                snapMode: Controls.Slider.SnapAlways
                value: box.backend.handsOpacity
                Layout.preferredWidth: Kirigami.Units.gridUnit * 12
                onMoved: box.backend.setHandsOpacity(value)
            }
            Controls.Label { text: "solid"; opacity: 0.7 }
            Controls.Label {
                text: Math.round(opacitySlider.value * 100) + "%"
                Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5
            }
        }
        Item { Layout.preferredWidth: 1 }
        Ft.Hint { text: "How much of your real hand shows through. Below 100% the screen stays partly visible over your hand." }

        // HANDS_MATTE_MARGIN, degrees seen from the eyes, shown as millimetres either side of each
        // finger at arm's length (45 cm). Below 0 the holes are narrower than the fingers.
        Controls.Label {
            text: box.circle ? "Bubble margin:" : "Finger width:"
            Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
        }
        RowLayout {
            Controls.Label { text: "thinner"; opacity: 0.7 }
            Controls.Slider {
                id: marginSlider
                objectName: "fingerWidthSlider"
                from: box.range.min
                to: box.range.max
                stepSize: box.range.step
                snapMode: Controls.Slider.SnapAlways
                value: box.backend.handsMargin
                Layout.preferredWidth: Kirigami.Units.gridUnit * 12
                onMoved: box.backend.setHandsMargin(value)
            }
            Controls.Label { text: "wider"; opacity: 0.7 }
            Controls.Label {
                readonly property int mm: Math.round(450 * Math.tan(marginSlider.value * Math.PI / 180))
                text: mm === 0 ? "as is" : (mm > 0 ? "+" : "−") + Math.abs(mm) + " mm"
                Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5
            }
            Controls.ToolButton {
                icon.name: "edit-undo"
                display: Controls.AbstractButton.IconOnly
                text: "Default"
                Controls.ToolTip.text: text
                Controls.ToolTip.visible: hovered
                onClicked: { marginSlider.value = box.range.default; box.backend.setHandsMargin(box.range.default) }
            }
        }
        Item { Layout.preferredWidth: 1 }
        Ft.Hint {
            text: marginSlider.value < 0
                  ? (box.circle ? "Smaller than your hand: the bubble cuts off its edges."
                     : "Narrower than your fingers: only the middle of each finger shows through, and the screen covers its edges.")
                  : "How far past your hand's edge the hole reaches, either side, at arm's length. Wider hides tracking error; a moving hand gets a little more."
        }
    }
}
