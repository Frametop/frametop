// The Hands page's interaction switches (ft_input_settings.py HAND_INTERACTIONS), one group at a
// time: each group's heading says how many of its switches are on and opens to show them, each
// with what it does under it. The lazy susan's distance (SCREEN_SPIN_DISTANCE) sits under its switch,
// how still the head must be for a side-sweep (HANDS_SWEEP_HEAD_TURN) under the side-sweep's, the
// angles the palm menu opens and closes at (HANDS_PALM_MENU_SHOW_DEG, _HIDE_DEG) under the palm menu's, and
// "grab that"'s times and palm turn (HANDS_GRAB_THAT_HOLD_MS, _PULL_MS, _TURN) under its own.
// Groups and rows are counted, not listed: a new list would rebuild them and close the open groups.
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

ColumnLayout {
    id: list
    property QtObject backend   // InputPages.qml sets it: ft_input_settings.py
    readonly property var all: backend.handInteractions
    // Direct touch (Hand input) switches all of them.
    readonly property bool usable: !!backend.handMethods.touch
    readonly property var spinRange: backend.spinDistanceRange
    readonly property var headRange: backend.sweepHeadRange
    readonly property var palmRanges: backend.palmAngleRanges
    readonly property var grabRanges: backend.grabTimeRanges
    // The groups' names, in the list's order: set once, they never change.
    property var groups: []
    Component.onCompleted: groups = all.map(e => e.group).filter((g, i, every) => every.indexOf(g) === i)
    spacing: 0

    Ft.Hint {
        Layout.bottomMargin: Kirigami.Units.smallSpacing
        text: list.usable ? "Customize individual gestures and screen interactions. Changes apply immediately."
                          : "Turn on Direct touch above to customize these hand gestures."
    }
    Repeater {
        model: list.groups.length
        delegate: ColumnLayout {
            id: group
            required property int index
            readonly property string name: list.groups[index]
            readonly property var entries: list.all.filter(e => e.group === name)
            spacing: 0
            Ft.Disclosure {
                id: heading
                title: group.name
                summary: group.entries.filter(e => e.on).length + " of " + group.entries.length + " on"
            }
            Repeater {
                model: heading.expanded ? group.entries.length : 0
                delegate: ColumnLayout {
                    id: row
                    required property int index
                    readonly property var entry: group.entries[index]
                    spacing: 0
                    Layout.leftMargin: Kirigami.Units.gridUnit * 1.5
                    Layout.bottomMargin: Kirigami.Units.smallSpacing
                    Controls.Switch {
                        text: row.entry.label
                        enabled: list.usable
                        checked: row.entry.on
                        onToggled: {
                            list.backend.setHandInteraction(row.entry.key, checked)
                            checked = Qt.binding(() => row.entry.on)
                        }
                    }
                    Ft.Hint {
                        text: row.entry.tip
                        leftPadding: Kirigami.Units.gridUnit * 2.4
                    }
                    Ft.SliderRow {
                        visible: row.entry.key === "SCREEN_SPIN_BRING"
                        enabled: list.usable && row.entry.on
                        Layout.leftMargin: Kirigami.Units.gridUnit * 2.4
                        from: list.spinRange.min
                        to: list.spinRange.max
                        stepSize: list.spinRange.step
                        snapMode: Controls.Slider.SnapAlways
                        value: list.backend.spinDistance
                        sliderWidth: Kirigami.Units.gridUnit * 10
                        shown: value.toFixed(2) + " m away"
                        reset: list.spinRange.default
                        resetText: "Default (" + list.spinRange.default + " m)"
                        tip: "How far in front of you a switched screen appears (at least 0.9 m so Frunner stays in front). "
                             + "If you push or pull a screen closer or farther, it remembers that distance until reset."
                        onMoved: list.backend.setSpinDistance(value)
                    }
                    Ft.SliderRow {
                        visible: row.entry.key === "HANDS_SWEEP"
                        enabled: list.usable && row.entry.on
                        Layout.leftMargin: Kirigami.Units.gridUnit * 2.4
                        from: list.headRange.min
                        to: list.headRange.max
                        stepSize: list.headRange.step
                        snapMode: Controls.Slider.SnapAlways
                        value: list.backend.sweepHeadTurn
                        sliderWidth: Kirigami.Units.gridUnit * 10
                        shown: "Head under " + value.toFixed(0) + "°/s"
                        reset: list.headRange.default
                        resetText: "Default (" + list.headRange.default + "°/s)"
                        tip: "Sweeps only count while your head is steady: turning it faster than this (or within a moment after) "
                             + "ignores the sweep, so glancing at another screen never switches. Lower is stricter."
                        onMoved: list.backend.setSweepHeadTurn(value)
                    }
                    // (each is bound again once moved: moving one past the other moves both)
                    Ft.SliderRow {
                        objectName: "palmShowRow"
                        visible: row.entry.key === "HANDS_PALM_MENU"
                        enabled: list.usable && row.entry.on
                        Layout.leftMargin: Kirigami.Units.gridUnit * 2.4
                        from: list.palmRanges.show.min
                        to: list.palmRanges.show.max
                        stepSize: 1
                        snapMode: Controls.Slider.SnapAlways
                        value: list.backend.palmAngles.show
                        sliderWidth: Kirigami.Units.gridUnit * 10
                        shown: "Opens within " + value.toFixed(0) + "°"
                        reset: list.palmRanges.show.default
                        resetText: "Default (" + list.palmRanges.show.default + "°)"
                        tip: "How directly your palm has to face you before the menu opens. 0° is straight at your face. "
                             + "Higher opens more easily, but also more often by accident."
                        onMoved: {
                            list.backend.setPalmAngle("show", value)
                            value = Qt.binding(() => list.backend.palmAngles.show)
                        }
                    }
                    Ft.SliderRow {
                        objectName: "palmHideRow"
                        visible: row.entry.key === "HANDS_PALM_MENU"
                        enabled: list.usable && row.entry.on
                        Layout.leftMargin: Kirigami.Units.gridUnit * 2.4
                        from: list.palmRanges.hide.min
                        to: list.palmRanges.hide.max
                        stepSize: 1
                        snapMode: Controls.Slider.SnapAlways
                        value: list.backend.palmAngles.hide
                        sliderWidth: Kirigami.Units.gridUnit * 10
                        shown: "Closes past " + value.toFixed(0) + "°"
                        reset: list.palmRanges.hide.default
                        resetText: "Default (" + list.palmRanges.hide.default + "°)"
                        tip: "How far your palm can turn away before the menu closes. Higher keeps it open while your hand moves. "
                             + "It can't be less than the angle it opens at."
                        onMoved: {
                            list.backend.setPalmAngle("hide", value)
                            value = Qt.binding(() => list.backend.palmAngles.hide)
                        }
                    }
                    Ft.SliderRow {
                        objectName: "grabHoldRow"
                        visible: row.entry.key === "HANDS_GRAB_THAT"
                        enabled: list.usable && row.entry.on
                        Layout.leftMargin: Kirigami.Units.gridUnit * 2.4
                        from: list.grabRanges.hold.min
                        to: list.grabRanges.hold.max
                        stepSize: list.grabRanges.hold.step
                        snapMode: Controls.Slider.SnapAlways
                        value: list.backend.grabThat.hold
                        sliderWidth: Kirigami.Units.gridUnit * 10
                        shown: "Hold for " + (value / 1000).toFixed(2) + " s"
                        reset: list.grabRanges.hold.default
                        resetText: "Default (" + list.grabRanges.hold.default / 1000 + " s)"
                        tip: "How long to hold your open hand out toward the screen before you can pull it. The screen's edge "
                             + "glows when it's ready. Longer means fewer accidental pulls."
                        onMoved: {
                            list.backend.setGrabTime("hold", value)
                            value = Qt.binding(() => list.backend.grabThat.hold)
                        }
                    }
                    Ft.SliderRow {
                        objectName: "grabPullRow"
                        visible: row.entry.key === "HANDS_GRAB_THAT"
                        enabled: list.usable && row.entry.on
                        Layout.leftMargin: Kirigami.Units.gridUnit * 2.4
                        from: list.grabRanges.pull.min
                        to: list.grabRanges.pull.max
                        stepSize: list.grabRanges.pull.step
                        snapMode: Controls.Slider.SnapAlways
                        value: list.backend.grabThat.pull
                        sliderWidth: Kirigami.Units.gridUnit * 10
                        shown: "Pull within " + (value / 1000).toFixed(2) + " s"
                        reset: list.grabRanges.pull.default
                        resetText: "Default (" + list.grabRanges.pull.default / 1000 + " s)"
                        tip: "How long you have to close your fist and pull back. Longer allows a slower pull. "
                             + "With your hand right at a nearby screen it's never more than 0.45 s, so grabbing that one stays quick."
                        onMoved: {
                            list.backend.setGrabTime("pull", value)
                            value = Qt.binding(() => list.backend.grabThat.pull)
                        }
                    }
                    Controls.Switch {
                        objectName: "grabTurnSwitch"
                        visible: row.entry.key === "HANDS_GRAB_THAT"
                        enabled: list.usable && row.entry.on
                        Layout.leftMargin: Kirigami.Units.gridUnit * 2.4
                        text: "Turn your palm over as you pull"
                        checked: list.backend.grabThat.turn
                        onToggled: {
                            list.backend.setGrabTurn(checked)
                            checked = Qt.binding(() => list.backend.grabThat.turn)
                        }
                    }
                    Ft.Hint {
                        visible: row.entry.key === "HANDS_GRAB_THAT"
                        Layout.leftMargin: Kirigami.Units.gridUnit * 2.4
                        text: "Off: your palm can keep facing the screen. Easier to do, but also easier to do by accident. "
                              + "With your hand at a nearby screen, a fist then always takes that one."
                        leftPadding: Kirigami.Units.gridUnit * 2.4
                    }
                }
            }
        }
    }
}
