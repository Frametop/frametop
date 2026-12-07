// The Hands page's Hand tracking engine (quest_engine.py, "backend.questEngine"): Frametop's own hand
// model, or Meta's Quest 3 hand model from the wearer's own Quest (HANDS_ENGINE), with the steps to put
// that model on the headset. One form row: InputPages.qml gives it its label.
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

ColumnLayout {
    id: box
    property QtObject engine            // quest_engine.py's QuestEngine
    property string frametopModel: ""   // the hand model Frametop's engine runs (the picker's)
    readonly property var v: engine ? engine.view : ({})
    spacing: Kirigami.Units.smallSpacing
    Layout.maximumWidth: Kirigami.Units.gridUnit * 26

    Ft.RadioChoices {
        objectName: "handsEngineChoices"
        enabled: !box.v.busy
        value: box.v.engine || "frametop"
        choices: [
            { value: "frametop", text: "Frametop's model" + (box.frametopModel ? " (" + box.frametopModel + ")" : ""),
              help: "Frametop's own hand tracking: the hand model picked below." },
            { value: "quest", text: "Meta's Quest 3 model (your own copy)",
              help: "Research: the hand model from your Quest 3 tracks the hands it's sure of, and Frametop's "
                  + "model finds them. Frametop doesn't include it: set it up with the steps below." }
        ]
        onChose: {
            if (picked !== (box.v.engine || "frametop")) box.switchedFrom = box.v.engine || "frametop"
            box.engine.use(picked)
        }
    }
    // A switch takes a headset restart to settle (user, 2026-12-07): said up front, and again, louder,
    // once the engine has changed here.
    property string switchedFrom: ""
    Ft.Hint {
        visible: !restartNow.visible
        text: "Switching engines takes a headset restart to finish."
    }
    Kirigami.InlineMessage {
        id: restartNow
        objectName: "questRestartNotice"
        Layout.fillWidth: true
        type: Kirigami.MessageType.Warning
        visible: box.switchedFrom !== "" && !box.v.busy && (box.v.engine || "frametop") !== box.switchedFrom
        text: "Restart your headset to finish switching to "
            + (box.v.engine === "quest" ? "Meta's Quest 3 model." : "Frametop's model.")
    }
    RowLayout {
        visible: !!box.v.busy
        Controls.BusyIndicator { running: visible; Layout.preferredHeight: Kirigami.Units.gridUnit * 1.5 }
        Controls.Label { text: box.v.busy || "" }
    }
    Ft.Hint {
        objectName: "questModelState"
        text: box.v.ready ? "Quest 3 model files: all there, in " + box.v.folder
              : "Quest 3 model files missing from " + box.v.folder + ": " + (box.v.missing || []).join(", ")
    }
    Ft.Hint {
        visible: box.v.engine === "quest" && box.v.npu !== "quest"
        text: "The whole Quest model runs on the CPU now: about one and a half cores with both hands. Step 4 "
            + "moves most of it to the headset's NPU."
    }
    Ft.Hint {
        visible: box.v.engine === "frametop" && box.v.npu === "quest"
        text: "The NPU still runs part of the Quest model, so Frametop's model runs on the CPU. To give the NPU "
            + "back to Frametop's model, run this in a terminal (it asks for your password):"
    }
    Controls.TextField {
        visible: box.v.engine === "frametop" && box.v.npu === "quest"
        readOnly: true
        selectByMouse: true
        text: box.v.frametopCommand || ""
        Layout.fillWidth: true
    }
    Ft.Hint {
        visible: !!box.v.extraPoints
        text: "HANDS_QUEST in frametop.conf still lets the Quest model refine the hands Frametop's model tracks. "
            + "Take that line out for Frametop's model alone."
    }

    Ft.Disclosure {
        id: steps
        objectName: "questSteps"
        title: "Setting up the Quest 3 model"
        summary: "4 steps"
        expanded: !box.v.ready
    }
    ColumnLayout {
        visible: steps.expanded
        spacing: Kirigami.Units.smallSpacing
        Layout.leftMargin: Kirigami.Units.gridUnit
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: "1. On a computer, rebuild the hand model from your own Quest 3's firmware with UmeFrame's model "
                + "tools (github.com/Minty245/UmeFrame, in docs/meta_runtime/tools). They write ONNX files."
        }
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: "2. Copy these 7 files onto this headset, into the folder below: fwdpe_1view.onnx, fwdpe_2view.onnx, "
                + "fwdpe_scale.onnx, the same three ending in _int8.onnx, and hand_model.json. They stay on your "
                + "headset; Frametop never sends them anywhere."
        }
        RowLayout {
            Layout.fillWidth: true
            Controls.TextField {
                objectName: "questFolder"
                readOnly: true
                selectByMouse: true
                text: box.v.folder || ""
                Layout.fillWidth: true
            }
            Controls.Button {
                text: "Make the folder"
                icon.name: "folder-new"
                onClicked: box.engine.makeFolder()
            }
        }
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: "3. Pick Meta's Quest 3 model above. Frametop prepares the files once (a few seconds) and "
                + "restarts hand tracking."
        }
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: "4. Optional, for less CPU: run this once in a terminal (it asks for your password), so the "
                + "headset's NPU runs most of the Quest model. The NPU then runs only that, so if you switch back "
                + "to Frametop's model, this page shows the command that gives the NPU back."
        }
        Controls.TextField {
            objectName: "questNpuCommand"
            readOnly: true
            selectByMouse: true
            text: box.v.npuCommand || ""
            Layout.fillWidth: true
        }
        Controls.Button {
            text: "Check again"
            icon.name: "view-refresh"
            onClicked: box.engine.refresh()
        }
    }
}
