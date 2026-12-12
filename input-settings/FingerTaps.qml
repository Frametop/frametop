// The Hands page's Finger taps (tap_distances.py, "backend.fingerTaps"): for each finger, how close
// its tip comes to the thumb's before a tap registers, and how far it opens before the tap lets go
// (frametop.conf's HANDS_TAP_<FINGER>_PRESS and _RELEASE). Hand tracking and the hand controllers
// read them within a second.
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

Kirigami.FormLayout {
    id: box
    property QtObject view   // InputPages.qml sets it: tap_distances.py's TapDistances
    readonly property var limits: view.limits

    Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: "Finger taps" }
    Ft.Hint {
        text: "How close each fingertip comes to your thumb before a tap counts (Press), and how far apart "
            + "they open before it lets go (Release). A larger press catches light taps but can click by "
            + "accident; a larger release keeps a held pinch from dropping. Index taps click and pull the "
            + "trigger, middle taps right-click (A or X in games), ring and pinky press the other buttons."
    }
    Repeater {
        objectName: "fingerTapRows"
        model: box.view.fingers
        delegate: ColumnLayout {
            id: row
            required property var modelData
            Kirigami.FormData.label: modelData.label + ":"
            spacing: 0
            Ft.SliderRow {
                objectName: "tapPress_" + row.modelData.finger
                from: box.limits.pressMin
                to: box.limits.pressMax
                stepSize: 1
                value: row.modelData.press
                shown: "Press " + Math.round(value) + " mm"
                reset: box.limits.press
                resetText: "Default (" + box.limits.press + " mm)"
                onMoved: box.view.setTap(row.modelData.finger, "press", Math.round(value))
            }
            Ft.SliderRow {
                objectName: "tapRelease_" + row.modelData.finger
                from: box.limits.releaseMin
                to: box.limits.releaseMax
                stepSize: 1
                value: row.modelData.release
                shown: "Release " + Math.round(value) + " mm"
                reset: box.limits.release
                resetText: "Default (" + box.limits.release + " mm)"
                onMoved: box.view.setTap(row.modelData.finger, "release", Math.round(value))
            }
        }
    }
    Controls.Button {
        text: "All fingers to the defaults"
        icon.name: "edit-undo"
        onClicked: box.view.reset()
    }
}
