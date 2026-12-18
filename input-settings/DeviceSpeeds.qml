// The Pointer page's Speed per device (device_speeds.py): a slider for each device that steers
// the 3D pointer, as a multiple of the page's Pointer speed. The rows are counted, not listed, as
// PointerSliders' are: a new list would rebuild them under a slider being dragged.
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

ColumnLayout {
    id: box
    property QtObject speeds                        // InputPages.qml sets it: backend.deviceSpeeds
    readonly property var rows: speeds.rows
    readonly property var range: speeds.range
    spacing: Kirigami.Units.smallSpacing
    Layout.maximumWidth: Kirigami.Units.gridUnit * 30

    Controls.Label {
        objectName: "deviceSpeedsEmpty"
        visible: box.rows.length === 0
        opacity: 0.7
        text: "No mouse is connected."
    }
    Repeater {
        objectName: "deviceSpeedRows"
        model: box.rows.length
        delegate: ColumnLayout {
            required property int index
            readonly property var row: box.rows[index]
            spacing: 0
            Controls.Label {
                text: row.name + (row.connected ? "" : " (not connected)")
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Ft.SliderRow {
                objectName: "deviceSpeed:" + row.id
                from: box.range.min
                to: box.range.max
                stepSize: box.range.step
                value: row.speed
                sliderWidth: Kirigami.Units.gridUnit * 14
                shown: "× " + value.toFixed(2)
                reset: box.range.default
                tip: "This device's pointer speed, as a multiple of the Pointer speed above."
                onMoved: box.speeds.setSpeed(row.id, row.name, value)
            }
        }
    }
    Ft.Hint {
        text: "Each device's speed multiplies the Pointer speed above. A Steam Controller's applies on top "
              + "of the sensitivity in Steam's Desktop Layout."
    }
}
