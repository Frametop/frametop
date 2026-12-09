// Frametop Settings (Kirigami): every Frametop setting in one window. The app: ft_settings.py
// ("settings"). Each area's pages are in its own file (settings.areaPages), loaded with its
// backend the first time one of its sections opens.
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.ApplicationWindow {
    id: root
    title: "Frametop Settings"
    width: Kirigami.Units.gridUnit * 56
    height: Kirigami.Units.gridUnit * 44
    // The sidebar always shows (a drawer that slid away was easy to miss), so the window is at
    // least the sidebar and a narrow page wide: the pages' forms stack their labels from there.
    minimumWidth: Kirigami.Units.gridUnit * 34
    minimumHeight: Kirigami.Units.gridUnit * 20

    // The section showing now (its name, as in ft_settings.SECTIONS).
    property string current: ""
    readonly property string pageTitle: pageStack.currentItem ? pageStack.currentItem.title : ""
    function section(name) {
        return settings.sections.find(s => s.name === name) || null
    }

    // The area's pages (made with its backend the first time), or null when they didn't load.
    function areaPages(area) {
        const loader = loaders[area]
        if (!loader)
            return null
        if (loader.status === Loader.Null)
            loader.setSource(settings.areaPages[area], { backend: settings.backend(area), window: root })
        return loader.status === Loader.Ready ? loader.item : null
    }

    function showSection(name) {
        const s = section(name) || settings.sections[0]
        const pages = areaPages(s.area)
        const page = pages ? pages.page(s.name) : null
        if (!page) {
            showPassiveNotification("Couldn't open " + s.title, "long")
            return
        }
        current = s.name
        pageStack.clear()
        pageStack.push(page)
    }

    readonly property var loaders: ({ input: inputArea, display: displayArea, remote: remoteArea, access: accessArea,
                                      avatar: avatarArea, together: togetherArea, quick: quickArea })
    Loader { id: inputArea }
    Loader { id: displayArea }
    Loader { id: remoteArea }
    Loader { id: accessArea }
    Loader { id: avatarArea }
    Loader { id: togetherArea }
    Loader { id: quickArea }

    Connections {
        target: settings
        function onMessage(text, isError) {
            root.showPassiveNotification(text, isError ? "long" : "short")
        }
    }

    // The sections, by group, and the help, always there.
    globalDrawer: Kirigami.OverlayDrawer {
        id: sidebar
        edge: Qt.application.layoutDirection === Qt.RightToLeft ? Qt.RightEdge : Qt.LeftEdge
        modal: false
        handleVisible: false
        drawerOpen: true
        width: Kirigami.Units.gridUnit * 13
        leftPadding: 0
        rightPadding: 0
        topPadding: 0
        bottomPadding: 0

        contentItem: ColumnLayout {
            id: side
            spacing: 0

            Controls.ToolBar {
                Layout.fillWidth: true
                Layout.preferredHeight: root.pageStack.globalToolBar.preferredHeight
                Kirigami.SearchField {
                    id: search
                    objectName: "search"
                    anchors.fill: parent
                    anchors.margins: Kirigami.Units.smallSpacing
                    placeholderText: "Search settings"
                    // Enter opens the first section found, and only Enter: typing filters the list
                    // without opening pages (which would take the keyboard's focus mid-word).
                    autoAccept: false
                    onAccepted: if (side.found.length) root.showSection(side.found[0].name)
                }
            }

            // What the search finds: every word in a section's title, its group, its words, or the
            // text on its page (settings/pagetext.py: a label, switch, hint or choice), so "steam"
            // finds every page that says Steam. A word ending in s finds it without too ("displays").
            // A section found by its page's text shows the first line there that has the words.
            readonly property var index: (settings ? settings.sections : []).map(s => ({   // (settings: gone as the window closes)
                s: s, name: (s.title + " " + s.group + " " + s.keywords).toLowerCase(),
                lines: s.text.map(t => t.toLowerCase()), page: s.text.join("\n").toLowerCase() }))
            function has(hay, w) {
                return hay.indexOf(w) >= 0 || (w.length > 3 && w.endsWith("s") && hay.indexOf(w.slice(0, -1)) >= 0)
            }
            // The line to show under a section the page's text found: the shortest with every word (a
            // label or switch before a long hint), else with any; a long one cut to show the first word.
            function hitLine(e, words) {
                let best = -1
                for (const all of [true, false]) {
                    e.lines.forEach((l, i) => {
                        if ((all ? words.every(w => has(l, w)) : words.some(w => has(l, w)))
                                && (best < 0 || l.length < e.lines[best].length))
                            best = i
                    })
                    if (best >= 0)
                        break
                }
                if (best < 0)
                    return ""
                const line = e.s.text[best], low = e.lines[best]
                const at = words.map(w => low.indexOf(w) >= 0 ? low.indexOf(w) : low.indexOf(w.slice(0, -1))).filter(i => i >= 0)
                const first = at.length ? Math.min(...at) : 0
                const shown = first > 24 ? "\u2026" + line.slice(line.lastIndexOf(" ", first - 12) + 1) : line
                return shown.replace(/:$/, "")   // a form label's colon
            }
            readonly property var found: {
                const words = search.text.trim().toLowerCase().replace(/[\u2018\u2019]/g, "'").split(/\s+/).filter(w => w !== "")
                const out = []
                for (const e of index) {
                    if (!words.every(w => has(e.name, w) || has(e.page, w)))
                        continue
                    let hit = ""
                    if (words.length && !words.every(w => has(e.name, w)))
                        hit = side.hitLine(e, words)
                    out.push(Object.assign({ hit: hit }, e.s))
                }
                return out
            }

            ListView {
                id: list
                objectName: "sections"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                Controls.ScrollBar.vertical: Controls.ScrollBar {}
                model: side.found
                section.property: "group"
                section.delegate: Kirigami.ListSectionHeader {
                    required property string section
                    width: ListView.view.width
                    text: section
                }
                delegate: Controls.ItemDelegate {
                    id: entry
                    required property var modelData
                    width: ListView.view.width
                    text: modelData.title
                    icon.name: modelData.icon
                    highlighted: modelData.name === root.current
                    onClicked: root.showSection(modelData.name)
                    // With the search's hit on the page under the title, when the page's text found it.
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.smallSpacing
                        Kirigami.Icon {
                            source: entry.icon.name
                            Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
                            Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
                            Layout.alignment: Qt.AlignTop
                        }
                        ColumnLayout {
                            spacing: 0
                            Layout.fillWidth: true
                            Controls.Label {
                                Layout.fillWidth: true
                                text: entry.text
                                elide: Text.ElideRight
                                color: entry.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                            }
                            Controls.Label {
                                objectName: "hit"
                                Layout.fillWidth: true
                                visible: text !== ""
                                text: entry.modelData.hit || ""
                                elide: Text.ElideRight
                                font: Kirigami.Theme.smallFont
                                opacity: 0.7
                                color: entry.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                            }
                        }
                    }
                }

                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.gridUnit * 2
                    visible: list.count === 0
                    text: "No settings match"
                    explanation: "Try another word, such as mouse, screen, or eye tracking."
                }
            }

            Kirigami.Separator { Layout.fillWidth: true }

            Controls.ItemDelegate {
                Layout.fillWidth: true
                text: "Controls guide"
                icon.name: "help-contents"
                onClicked: settings.openControlsGuide()
            }
            Controls.ItemDelegate {
                Layout.fillWidth: true
                text: "Frametop Tour"
                icon.name: "help-about"
                onClicked: settings.openTour()
            }
        }
    }

    // The search's words marked on the page showing, and where they are on its scroll bar.
    SearchHighlight {
        id: highlight
        objectName: "highlight"
        anchors.fill: parent
        z: 1000
        page: root.pageStack.currentItem
        query: search.text
    }

    Component.onCompleted: showSection(settings.startSection)
}
