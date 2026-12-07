// The Hands page's Hand buttons (hand_buttons.py, "backend.handButtons"): your tracked hands as
// Frame controllers in VR games (HANDS_CONTROLLERS), and which finger chord presses which button
// (~/.config/frametop/hand-buttons.conf, which the ft_pointer driver reads within a second).
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

ColumnLayout {
    id: box
    property QtObject view   // InputPages.qml sets it: hand_buttons.py's HandButtons
    spacing: Kirigami.Units.smallSpacing

    Kirigami.FormLayout {
        Layout.fillWidth: true
        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: "Hand buttons in VR games" }
        Controls.Switch {
            objectName: "handControllersSwitch"
            Kirigami.FormData.label: "Hand controllers:"
            text: "Use your hands as controllers in games"
            checked: box.view.on
            onToggled: {
                box.view.setOn(checked)
                checked = Qt.binding(() => box.view.on)
            }
        }
        Ft.Hint {
            text: "While a VR game runs, each tracked hand shows up as a controller with its fingers, and "
                + "touching fingers to your thumb presses buttons. Picking up a real controller takes that "
                + "hand back. Hand tracking keeps running during games while this is on. SteamVR's room setup "
                + "gets your hands as controllers whether this is on or not: point, and pinch index to thumb."
        }
        Repeater {
            objectName: "handButtonsRows"
            model: box.view.rows
            delegate: Controls.ComboBox {
                id: pick
                required property var modelData
                objectName: "handButton_" + modelData.chord
                Kirigami.FormData.label: modelData.label + ":"
                enabled: box.view.on
                model: box.view.buttons
                textRole: "label"
                currentIndex: modelData.index
                onActivated: index => {
                    box.view.setButton(modelData.chord, box.view.buttons[index].value)
                    currentIndex = Qt.binding(() => pick.modelData.index)
                }
            }
        }
        Ft.Hint {
            text: "Thumbstick: hold the chord and move your hand to push the stick; tap it quickly to click. "
                + "A and B are on the right hand, X and Y on the left."
        }
        Controls.Label {
            visible: box.view.oneHanded
            text: "hand-buttons.conf also has lines for one hand only; they apply on top of these."
            opacity: 0.7
            font: Kirigami.Theme.smallFont
            wrapMode: Text.Wrap
            Layout.maximumWidth: Kirigami.Units.gridUnit * 22
        }
        Controls.Button {
            text: "Default buttons"
            icon.name: "edit-undo"
            enabled: box.view.on
            onClicked: box.view.resetButtons()
        }
    }
}
