// The Hands page's Hand tracking engine (quest_engine.py, "backend.questEngine"): Frametop's own hand
// model, or Meta's Quest 3 hand model from the wearer's own Quest (HANDS_ENGINE), with the steps to put
// that model on the headset (Frametop Installer does it). One form row: InputPages.qml gives it its label.
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../settings/controls" as Ft

ColumnLayout {
    id: box
    property QtObject engine            // quest_engine.py's QuestEngine
    property string frametopModel: ""   // the hand model Frametop's engine runs (the picker's)
    readonly property string releases: "https://github.com/Frametop/frametop/releases"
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
        onChose: box.engine.use(picked)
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
        text: "The whole Quest model runs on the CPU now: about one and a half cores with both hands. With "
            + "the NPU service installed, this command in a terminal moves most of it to the headset's NPU (it asks "
            + "for your password):"
    }
    Controls.TextField {
        objectName: "questNpuCommand"
        visible: box.v.engine === "quest" && box.v.npu !== "quest"
        readOnly: true
        selectByMouse: true
        text: box.v.npuCommand || ""
        Layout.fillWidth: true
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
        summary: "3 steps"
        expanded: !box.v.ready
    }
    ColumnLayout {
        visible: steps.expanded
        spacing: Kirigami.Units.smallSpacing
        Layout.leftMargin: Kirigami.Units.gridUnit
        Controls.Label {
            objectName: "questDownload"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.StyledText
            text: "1. On this headset, download the newest <b>FrametopInstaller.flatpak</b> from "
                + "<a href=\"" + box.releases + "\">Frametop's releases page on GitHub</a> and open it to install "
                + "it. The newest release is at the top of the page; the latest stable release may be too old."
            onLinkActivated: link => Qt.openUrlExternally(link)
        }
        Controls.Button {
            text: "Open the releases page"
            icon.name: "internet-services"
            onClicked: Qt.openUrlExternally(box.releases)
        }
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: "2. Open Frametop Installer and choose Quest 3 model setup (it's there with an experimental "
                + "Frametop installed). Take the model from your Quest 3, plugged in with a USB-C cable, or pick "
                + "Quest 3 firmware files you got elsewhere, as a .zip or a folder."
        }
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: "3. The installer puts the model on this headset and switches hand tracking to it. After that, "
                + "switch models above any time."
        }
        Controls.Button {
            text: "Check again"
            icon.name: "view-refresh"
            onClicked: box.engine.refresh()
        }
    }
}
