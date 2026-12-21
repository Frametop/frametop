// The Hands page's Laser height limit (laser_floor.py, "backend.laserFloor"): a switch, and how far
// under your eyes a hand loses its laser. The laser_floor_toggle action turns the same switch.
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import "../settings/controls" as Ft

ColumnLayout {
    id: box
    property QtObject view   // InputPages.qml sets it: laser_floor.py's LaserFloor

    Controls.Switch {
        objectName: "laserFloorSwitch"
        text: "No laser from a low hand"
        checked: box.view.on
        onToggled: {
            box.view.setOn(checked)
            checked = Qt.binding(() => box.view.on)
        }
    }
    Ft.SliderRow {
        objectName: "laserFloorSlider"
        enabled: box.view.on
        from: box.view.limits.min
        to: box.view.limits.max
        stepSize: 1
        value: box.view.cm
        shown: Math.round(value) + " cm under your eyes"
        reset: box.view.limits.cm
        resetText: "Default (" + box.view.limits.cm + " cm)"
        onMoved: box.view.setCm(Math.round(value))
    }
    Ft.Hint {
        text: "A hand this far under your eyes or lower has no laser and doesn't click, so typing on a keyboard "
            + "Frametop doesn't notice can't move the pointer. A smaller number switches the laser off sooner. "
            + "Eye tracking pinches and direct touch still work, and VR games aren't affected. To switch it "
            + "quickly, put Laser Height Limit on your palm menu (Quick Settings) or on a button or key combination."
    }
}
