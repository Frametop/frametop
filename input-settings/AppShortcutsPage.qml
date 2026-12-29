// Frametop Settings' App shortcuts page: which apps and computers get the keyboard shortcuts while you
// type in them (the input rules' "shortcut_focus", conf/ft_shortcut_focus.py). Its object is
// shortcut_focus.py's ShortcutFocus ("backend.shortcutFocus").
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

Kirigami.ScrollablePage {
    id: page
    property QtObject backend   // InputPages.qml sets it: ft_input_settings.py
    readonly property QtObject focused: backend.shortcutFocus
    title: "App shortcuts"
    Component.onCompleted: focused.opened()

    // (a panel's bar menu switches the same entries)
    Timer {
        interval: 2000
        repeat: true
        running: page.visible
        onTriggered: page.focused.refresh()
    }

    // (A form of its own for the rows a switch makes again: a form puts what's added to it last, so in one
    // form with "Add an app" they went under it.)
    ColumnLayout {
        spacing: 0
        Kirigami.FormLayout {
            id: computersForm
            Layout.fillWidth: true
            twinFormLayouts: [appsForm, addForm]
            Ft.Hint {
                objectName: "appShortcutsIntro"
                text: "While you type in an app or on a computer that is switched on here, it gets every keyboard shortcut, "
                      + "Meta (Super, Windows, Cmd) included. Everywhere else Frametop's shortcuts work. Click outside "
                      + "its window to have Frametop's back."
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: "Computers" }
            Repeater {
                model: page.focused.computers
                delegate: Controls.Switch {
                    required property var modelData
                    objectName: "shortcutsComputer_" + modelData.key
                    Kirigami.FormData.label: modelData.name + ":"
                    text: checked ? "Gets the shortcuts" : "Frametop keeps them"
                    checked: modelData.on
                    onToggled: page.focused.setComputer(modelData.key, checked)
                }
            }
            Controls.Label {
                objectName: "shortcutsNoComputers"
                visible: page.focused.computers.length === 0
                text: "None yet. Add one in Remote displays."
                opacity: 0.7
            }
        }
        Kirigami.FormLayout {
            id: appsForm
            Layout.fillWidth: true
            twinFormLayouts: [computersForm, addForm]
            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: "Apps" }
            Repeater {
                model: page.focused.apps
                delegate: RowLayout {
                    id: row
                    required property var modelData
                    Kirigami.FormData.label: modelData.name + ":"
                    Controls.Switch {
                        objectName: "shortcutsApp_" + row.modelData.key
                        text: checked ? "Gets the shortcuts" : "Frametop keeps them"
                        checked: row.modelData.on
                        onToggled: page.focused.setApp(row.modelData.key, row.modelData.name, checked)
                    }
                    Controls.ToolButton {
                        visible: row.modelData.mine && !row.modelData.asks
                        icon.name: "edit-delete"
                        display: Controls.AbstractButton.IconOnly
                        text: "Remove from the list"
                        Controls.ToolTip.text: text
                        Controls.ToolTip.visible: hovered
                        onClicked: page.focused.removeApp(row.modelData.key, row.modelData.name)
                    }
                }
            }
        }
        Kirigami.FormLayout {
            id: addForm
            Layout.fillWidth: true
            twinFormLayouts: [computersForm, appsForm]
            RowLayout {
                Kirigami.FormData.label: "Add an app:"
                Controls.ComboBox {
                    id: other
                    objectName: "shortcutsOthers"
                    model: page.focused.others
                    textRole: "name"
                    valueRole: "key"
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 16
                }
                Controls.Button {
                    objectName: "shortcutsAdd"
                    text: "Add"
                    icon.name: "list-add"
                    enabled: other.currentIndex >= 0
                    onClicked: page.focused.setApp(other.currentValue, other.currentText, true)
                }
            }
        }
    }

    footer: Ft.HelpFooter {
        text: "An app that asks for its shortcuts, as Helioglass does, starts on, and so does a computer. The same switch "
              + "is in each panel's menu: tap its bar. Ctrl+Alt+Shift+Esc (release stuck keys), dictation and the "
              + "volume keys always stay Frametop's. With a computer switched off, Meta shortcuts stay on the headset and "
              + "everything else you type still goes to it. A single window pulled out of a computer always leaves the "
              + "shortcuts to Frametop. Change Frametop's own shortcuts in Keyboard & shortcuts."
    }
}
