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
        id: top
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
        wideMode: top.wideMode   // (with no labelled rows it would go wide alone, its heading in the middle)
        Layout.fillWidth: true
        Layout.topMargin: Kirigami.Units.largeSpacing
        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: "Game keys" }
        Ft.Hint {
            text: "While a VR game runs, these keys on a connected keyboard nudge that hand's pose, 2° or 5 mm a "
                + "press, and save it for the game. They come before your other shortcuts then. Click a key to change it."
        }
    }
    // A table, a row for each nudge and a column for each hand, so all the keys show at once (user,
    // 2026-12-15: "it takes too much scrolling to see what the bindings are").
    ColumnLayout {
        id: keyTable
        readonly property real hand: Kirigami.Units.gridUnit * 9.5
        readonly property real what: Kirigami.Units.gridUnit * 6
        Layout.alignment: Qt.AlignHCenter
        spacing: 0
        RowLayout {
            Layout.leftMargin: Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.smallSpacing
            Item { Layout.preferredWidth: keyTable.what }
            Repeater {
                model: ["Left hand", "Right hand"]
                delegate: Controls.Label {
                    required property string modelData
                    text: modelData
                    font.bold: true
                    leftPadding: Kirigami.Units.smallSpacing + 2   // (over the keys' text)
                    Layout.preferredWidth: keyTable.hand
                }
            }
        }
        Repeater {
            objectName: "gameKeyRows"
            model: box.view.keyRows
            delegate: Rectangle {
                id: nudge
                required property var modelData
                required property int index
                readonly property color ink: Kirigami.Theme.textColor
                color: index % 2 ? "transparent" : Qt.rgba(ink.r, ink.g, ink.b, 0.06)
                radius: Kirigami.Units.smallSpacing
                implicitWidth: cells.implicitWidth + 2 * Kirigami.Units.smallSpacing
                implicitHeight: cells.implicitHeight + 2
                RowLayout {
                    id: cells
                    x: Kirigami.Units.smallSpacing
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Kirigami.Units.smallSpacing
                    Controls.Label {
                        text: nudge.modelData.label
                        Layout.preferredWidth: keyTable.what
                    }
                    Repeater {
                        model: nudge.modelData.keys
                        // The key, which a click changes; only then, or when it isn't the default, its other buttons.
                        delegate: RowLayout {
                            id: cell
                            required property var modelData
                            readonly property bool capturing: box.view.capturing === modelData.action
                            spacing: 0
                            Layout.preferredWidth: keyTable.hand
                            Layout.maximumWidth: keyTable.hand
                            Controls.ToolButton {
                                objectName: "gameKey_" + cell.modelData.action
                                text: cell.capturing ? "Press keys…" : cell.modelData.comboLabel || "None"
                                // (a long combination is cut short at the column's edge, and whole in the tooltip)
                                readonly property bool cut: width < Math.floor(implicitWidth)
                                Layout.fillWidth: true
                                Layout.maximumWidth: Math.ceil(implicitWidth) + 1   // (a layout rounds down: a short one would be cut)
                                Layout.minimumWidth: 0
                                opacity: cell.capturing || cell.modelData.combo !== "" ? 1 : 0.6
                                checked: cell.capturing
                                Accessible.name: cell.modelData.label + ": " + text
                                Controls.ToolTip.text: cell.capturing ? "Cancel" : (cut ? text + ": change the key" : "Change the key")
                                Controls.ToolTip.visible: hovered
                                Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
                                onClicked: cell.capturing ? box.view.cancelCapture() : box.view.capture(cell.modelData.action)
                            }
                            Controls.ToolButton {
                                objectName: "gameKeyClear_" + cell.modelData.action
                                visible: cell.capturing && cell.modelData.combo !== ""
                                icon.name: "edit-clear"
                                display: Controls.AbstractButton.IconOnly
                                text: "No key"
                                Controls.ToolTip.text: text
                                Controls.ToolTip.visible: hovered
                                onClicked: box.view.unbind(cell.modelData.action)
                            }
                            Controls.ToolButton {
                                objectName: "gameKeyDefault_" + cell.modelData.action
                                visible: !cell.modelData.isDefault
                                icon.name: "edit-undo"
                                display: Controls.AbstractButton.IconOnly
                                text: "Default key: " + cell.modelData.defaultLabel
                                Controls.ToolTip.text: text
                                Controls.ToolTip.visible: hovered
                                onClicked: box.view.resetKey(cell.modelData.action)
                            }
                            Item { Layout.fillWidth: true }
                        }
                    }
                }
            }
        }
        Controls.Button {
            objectName: "gameKeysReset"
            Layout.topMargin: Kirigami.Units.smallSpacing
            text: "Default game keys"
            icon.name: "edit-undo"
            enabled: !box.view.keysDefault
            onClicked: box.view.resetKeys()
        }
    }
}
