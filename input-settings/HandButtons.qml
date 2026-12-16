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
                + "A and B are on the right hand, X and Y on the left. Outside VR games the thumbstick's chord "
                + "scrolls, and a middle, or middle + ring, pinch left at A and Bumper is a right click "
                + "(hold it and move to scroll)."
        }
        Repeater {
            objectName: "mappedChordRows"
            model: box.view.mapped
            delegate: Controls.ComboBox {
                id: mapped
                required property var modelData
                objectName: "mappedChords_" + modelData.key
                Kirigami.FormData.label: modelData.label + ":"
                enabled: box.view.on
                model: modelData.choices
                textRole: "label"
                currentIndex: modelData.index
                onActivated: index => {
                    box.view.setMapped(modelData.key, modelData.choices[index].value)
                    currentIndex = Qt.binding(() => mapped.modelData.index)
                }
            }
        }
        Ft.Hint {
            text: "What a chord does when its button has a Frametop action on the Controllers page. Real controllers "
                + "have their own \"In games\" switch there."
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

        Controls.Switch {
            objectName: "touchMeetSwitch"
            Kirigami.FormData.label: "On an avatar:"
            text: "Make thumb and finger touches meet"
            enabled: box.view.on
            checked: box.view.touchMeet
            onToggled: {
                box.view.setTouchMeet(checked)
                checked = Qt.binding(() => box.view.touchMeet)
            }
        }
        Ft.Hint {
            text: "In VRChat and other games that put your hand on an avatar, its fingers aren't your length, so a "
                + "thumb touching a finger can stop short of it or go through it. On, the thumb (and a little of "
                + "that finger) bends so the tips meet while yours are close. An open hand is left as tracked."
        }

        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: "Hand pose in games" }
        Controls.Switch {
            objectName: "poseGuideSwitch"
            Kirigami.FormData.label: "Pose guide:"
            text: "Show arrows on your hands"
            enabled: box.view.on
            checked: box.view.guide
            onToggled: {
                box.view.setGuide(checked)
                checked = Qt.binding(() => box.view.guide)
            }
        }
        Ft.Hint {
            text: "In VR games each hand is held like a controller, pointing where your fist points. With the guide "
                + "on, every hand shows the arrows a game goes by, here too: hold a hand flat and turn the sliders "
                + "until LEFT and RIGHT run across your palm and FRONT runs along your fingers. Then move the arrows' "
                + "centre onto your middle finger's first knuckle, where it meets the palm."
        }
        Repeater {
            objectName: "handPoseRows"
            model: box.view.pose
            // A slider for big changes, a number box for exact ones: either takes the arrow keys once
            // clicked (a degree or millimetre a press, Page Up and Down ten), and the box takes typed values.
            delegate: RowLayout {
                id: row
                required property var modelData
                property int v: modelData.value
                Kirigami.FormData.label: modelData.label + ":"
                enabled: box.view.on
                function put(x) {
                    x = Math.max(-row.modelData.range, Math.min(row.modelData.range, Math.round(x)))
                    if (x === v) return
                    v = x
                    send.restart()
                }
                onVChanged: {
                    if (slider.value !== v) slider.value = v
                    if (spin.value !== v) spin.value = v
                }
                Controls.Slider {
                    id: slider
                    objectName: "handPose_" + row.modelData.key
                    from: -row.modelData.range
                    to: row.modelData.range
                    stepSize: 1
                    value: row.v
                    focusPolicy: Qt.StrongFocus
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 12
                    onMoved: row.put(value)
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_PageUp || event.key === Qt.Key_PageDown) {
                            row.put(row.v + (event.key === Qt.Key_PageUp ? 10 : -10))
                            event.accepted = true
                        }
                    }
                }
                Controls.SpinBox {
                    id: spin
                    objectName: "handPoseBox_" + row.modelData.key
                    from: -row.modelData.range
                    to: row.modelData.range
                    value: row.v
                    editable: true
                    onValueModified: row.put(value)
                }
                Timer {
                    id: send
                    interval: 150
                    onTriggered: box.view.setPose(row.modelData.key, row.v)
                }
                Controls.Label {
                    text: row.modelData.unit + " (+ " + row.modelData.plus + ")"
                    opacity: 0.7
                }
            }
        }
        Controls.Button {
            text: "Pose as tracked"
            icon.name: "edit-undo"
            enabled: box.view.on
            onClicked: box.view.resetPose()
        }
    }
}
