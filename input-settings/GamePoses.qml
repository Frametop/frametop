// The Hands page's Hand pose per game (game_poses.py, "backend.gamePoses"): each VR game's own hand
// pose (conf/ft_game_poses.py), which replaces the Hand pose in games sliders while that game runs, and
// the game keys that nudge it from a keyboard during the game (input/game_pose_keys.py).
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

ColumnLayout {
    id: box
    property QtObject view   // InputPages.qml sets it: game_poses.py's GamePoses
    spacing: Kirigami.Units.smallSpacing

    Kirigami.FormLayout {
        Layout.fillWidth: true
        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: "Hand pose per game" }
        Ft.Hint {
            text: "Games hold their controllers differently, so a laser or a held gun can point off in one game "
                + "and be right in another. A game can have its own pose for each hand, used instead of the "
                + "sliders above while it runs. Set it here, or with the game keys below while you play."
        }
        RowLayout {
            Kirigami.FormData.label: "Running now:"
            Controls.Label {
                objectName: "gamePoseCurrent"
                text: box.view.current.name !== undefined ? box.view.current.name : "No VR game"
                opacity: box.view.current.name !== undefined ? 1 : 0.7
            }
            Controls.Button {
                objectName: "gamePoseAdd"
                visible: box.view.current.name !== undefined && !box.view.current.saved
                text: "Give it its own pose"
                icon.name: "list-add"
                onClicked: box.view.addCurrent()
            }
        }
        Controls.Label {
            objectName: "gamePoseNone"
            visible: box.view.games.length === 0
            Kirigami.FormData.label: "Games:"
            text: "None yet: every game uses the sliders above"
            opacity: 0.7
        }
    }

    Repeater {
        objectName: "gamePoseGames"
        model: box.view.games
        delegate: ColumnLayout {
            id: game
            required property var modelData
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.largeSpacing
            RowLayout {
                Kirigami.Heading {
                    level: 4
                    text: game.modelData.name + (game.modelData.running ? " (running)" : "")
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Controls.ToolButton {
                    objectName: "gamePoseRemove_" + game.modelData.key
                    icon.name: "edit-delete"
                    display: Controls.AbstractButton.IconOnly
                    text: "Remove: this game uses the sliders above again"
                    Controls.ToolTip.text: text
                    Controls.ToolTip.visible: hovered
                    onClicked: box.view.remove(game.modelData.key)
                }
            }
            Repeater {
                model: game.modelData.hands
                delegate: Kirigami.FormLayout {
                    id: hand
                    required property var modelData
                    Layout.fillWidth: true
                    Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: hand.modelData.label }
                    Repeater {
                        model: hand.modelData.axes
                        // a slider and a number box, as the Hand pose in games rows
                        delegate: RowLayout {
                            id: row
                            required property var modelData
                            property int v: modelData.value
                            // (kept here: a row the page rebuilds still saves where it was going)
                            readonly property string gameKey: game.modelData.key
                            readonly property string side: hand.modelData.side
                            readonly property string axis: modelData.axis
                            Kirigami.FormData.label: modelData.label + ":"
                            function save() { box.view.setValue(row.gameKey, row.side, row.axis, row.v) }
                            // A game key's nudge or a game starting rebuilds the rows: a value still
                            // waiting to go is saved first, not dropped, and the rebuilt rows show it.
                            Component.onDestruction: if (send.running) {
                                send.stop()
                                box.view.flushValue(row.gameKey, row.side, row.axis, row.v)
                            }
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
                                objectName: "gamePose_" + game.modelData.key + "_" + hand.modelData.side + "_" + row.modelData.axis
                                from: -row.modelData.range
                                to: row.modelData.range
                                stepSize: 1
                                value: row.v
                                focusPolicy: Qt.StrongFocus
                                Layout.preferredWidth: Kirigami.Units.gridUnit * 10
                                onMoved: row.put(value)
                            }
                            Controls.SpinBox {
                                id: spin
                                from: -row.modelData.range
                                to: row.modelData.range
                                value: row.v
                                editable: true
                                onValueModified: row.put(value)
                            }
                            Timer {
                                id: send
                                interval: 150
                                onTriggered: row.save()
                            }
                            Controls.Label {
                                text: row.modelData.unit + " (+ " + row.modelData.plus + ")"
                                opacity: 0.7
                            }
                        }
                    }
                }
            }
        }
    }

    Kirigami.FormLayout {
        Layout.fillWidth: true
        Layout.topMargin: Kirigami.Units.largeSpacing
        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: "Game keys" }
        Ft.Hint {
            text: "With a Bluetooth keyboard connected, these keys nudge a hand's pose in the game you're playing, "
                + "2 degrees or 5 mm a press, and save it for that game. They work only while a VR game runs, and "
                + "then come before your other shortcuts. Meta+Alt moves the left hand, Meta+Shift the right."
        }
        Repeater {
            objectName: "gameKeyRows"
            model: box.view.keys
            delegate: RowLayout {
                required property var modelData
                Kirigami.FormData.label: modelData.label + ":"
                Controls.Button {
                    objectName: "gameKey_" + modelData.action
                    text: box.view.capturing === modelData.action ? "Press keys now… (Cancel)"
                        : modelData.comboLabel !== "" ? modelData.comboLabel : "None"
                    onClicked: box.view.capturing === modelData.action ? box.view.cancelCapture()
                                                                       : box.view.capture(modelData.action)
                }
                Controls.ToolButton {
                    visible: modelData.combo !== ""
                    icon.name: "edit-clear"
                    display: Controls.AbstractButton.IconOnly
                    text: "No key"
                    Controls.ToolTip.text: text
                    Controls.ToolTip.visible: hovered
                    onClicked: box.view.unbind(modelData.action)
                }
                Controls.ToolButton {
                    objectName: "gameKeyDefault_" + modelData.action
                    visible: !modelData.isDefault
                    icon.name: "edit-undo"
                    display: Controls.AbstractButton.IconOnly
                    text: "Default key: " + modelData.defaultLabel
                    Controls.ToolTip.text: text
                    Controls.ToolTip.visible: hovered
                    onClicked: box.view.resetKey(modelData.action)
                }
            }
        }
        Controls.Button {
            objectName: "gameKeysReset"
            text: "Default game keys"
            icon.name: "edit-undo"
            enabled: !box.view.keysDefault
            onClicked: box.view.resetKeys()
        }
    }
}
