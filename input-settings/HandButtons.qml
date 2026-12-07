// The Hands page's Hand buttons (hand_buttons.py, "backend.handButtons"): your tracked hands as
// SteamVR's Frame controllers (HANDS_CONTROLLERS, on by default), and which finger chord presses which button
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
        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: "Hands as controllers" }
        Controls.Switch {
            objectName: "handControllersSwitch"
            Kirigami.FormData.label: "Hand controllers:"
            text: "Use your hands as SteamVR controllers"
            checked: box.view.on
            onToggled: {
                box.view.setOn(checked)
                checked = Qt.binding(() => box.view.on)
            }
        }
        Ft.Hint {
            text: "While hand tracking runs, each tracked hand is a controller to SteamVR, with its fingers: "
                + "touching fingers to your thumb presses buttons, and its laser works SteamVR's menus and room "
                + "setup (pinch index to thumb). Frametop's own hand ray keeps Frametop's windows. Picking up a "
                + "real controller takes that hand back. With this on, hand tracking keeps running in VR games, "
                + "so the hands work there and in a game's play space setup."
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
