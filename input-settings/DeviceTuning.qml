// The Pointer page's Speed per device (device_tuning.py): for each device that steers the 3D
// pointer, its speed as a multiple of the page's Pointer speed, and on a Steam Controller's row its
// pads' touch dead zone, lift guard and smoothing. The rows are counted, not listed, as
// PointerSliders' are: a new list would rebuild them under a slider being dragged.
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

ColumnLayout {
    id: box
    property QtObject tuning                        // InputPages.qml sets it: backend.deviceTuning
    readonly property var rows: tuning.rows
    readonly property var fields: tuning.fields
    readonly property var tips: ({
        speed: "This device's pointer speed, as a multiple of the Pointer speed above.",
        touch_zone: "How far your thumb moves after touching the pad before the pointer moves, as a share of "
                    + "the pad's width. Raise it if the pointer jumps as you touch down.",
        lift_ms: "Pad motion waits this long, and is dropped if your thumb lifts first, so the roll of a thumb "
                 + "letting go doesn't move the pointer off what you're about to click. Higher is steadier "
                 + "but makes the pointer lag a little.",
        smooth_ms: "Averages pad motion over this long to steady a shaky thumb. Higher is smoother but lags more."
    })
    spacing: Kirigami.Units.smallSpacing
    Layout.maximumWidth: Kirigami.Units.gridUnit * 30

    Controls.Label {
        objectName: "deviceTuningEmpty"
        visible: box.rows.length === 0
        opacity: 0.7
        text: "No mouse is connected."
    }
    Repeater {
        objectName: "deviceTuningRows"
        model: box.rows.length
        delegate: ColumnLayout {
            id: device
            required property int index
            readonly property var row: box.rows[index]
            readonly property var keys: Object.keys(row.values)
            spacing: 0
            Controls.Label {
                text: device.row.name + (device.row.connected ? "" : " (not connected)")
                font.bold: device.row.pads
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Repeater {
                objectName: "deviceTuningFields"
                model: device.keys.length
                delegate: RowLayout {
                    id: line
                    required property int index
                    readonly property string key: device.keys[index]
                    readonly property var field: box.fields[key]
                    spacing: Kirigami.Units.smallSpacing
                    Controls.Label {
                        visible: device.row.pads
                        text: line.field.label + ":"
                        opacity: 0.8
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 7
                    }
                    Ft.SliderRow {
                        objectName: "deviceTuning:" + device.row.id + ":" + line.key
                        from: line.field.min
                        to: line.field.max
                        stepSize: line.field.step
                        value: device.row.values[line.key]
                        sliderWidth: Kirigami.Units.gridUnit * (device.row.pads ? 10 : 14)
                        shown: line.field.unit === "×" ? "× " + value.toFixed(2)
                               : (line.field.step < 1 ? value.toFixed(1) : Math.round(value)) + " " + line.field.unit
                        reset: line.field.default
                        tip: box.tips[line.key] || ""
                        onMoved: box.tuning.setValue(device.row.id, device.row.name, line.key, value)
                    }
                }
            }
        }
    }
    Ft.Hint {
        text: "Each device's speed multiplies the Pointer speed above. A Steam Controller's applies on top "
              + "of the sensitivity in Steam's Desktop Layout, and its pad settings keep the pointer still as "
              + "your thumb touches down and lifts off, so clicks land where you aimed."
    }
}
