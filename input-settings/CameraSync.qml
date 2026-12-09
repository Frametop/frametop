// The Hands page's camera row (camera_sync.py): whether the upper cameras are in step with the
// side ones, and the button that brings them back. One form row: InputPages.qml gives it its label.
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

ColumnLayout {
    id: box
    property QtObject sync                          // InputPages.qml sets it: backend.cameraSync
    readonly property var view: sync.view
    spacing: Kirigami.Units.smallSpacing
    Layout.maximumWidth: Kirigami.Units.gridUnit * 30
    Component.onCompleted: sync.refresh()

    Controls.Label {
        objectName: "cameraSyncText"
        text: box.view.text
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }
    RowLayout {
        Controls.Button {
            objectName: "cameraSyncButton"
            text: box.sync.busy ? "Resyncing…" : "Resync cameras"
            enabled: !box.sync.busy && box.view.state === "out"
            onClicked: box.sync.resync()
        }
        Controls.ToolButton {
            icon.name: "view-refresh"
            display: Controls.AbstractButton.IconOnly
            text: "Check again"
            Controls.ToolTip.text: text
            Controls.ToolTip.visible: hovered
            enabled: !box.sync.busy
            onClicked: box.sync.refresh()
        }
    }
    Ft.Hint {
        visible: box.view.state === "out"
        text: "Resyncing restarts SteamVR's tracking: the view stops following your head for about 15 seconds. " + box.view.hint
    }
    Ft.Hint {
        text: "Out of step, they are brought back by themselves once the headset has been off for 20 seconds, never while you wear it."
    }
}
