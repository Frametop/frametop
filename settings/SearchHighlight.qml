// Frametop Settings' search on the page showing (main.qml): every word searched for is marked in
// yellow where it shows on the page, and a yellow line on the page's scroll bar shows where each
// one is further down. It never scrolls or opens anything (user, 2026-12-09: "it shouldn't
// navigate but it should add yellow lines in the scroll bar and highlight the words on the page").
//
// It reads the page as it's drawn: each visible Text (labels, switches, hints, buttons), with a
// hidden TextEdit laid out the same to find where a word sits, and puts a yellow box behind it, as a
// child of that Text so it scrolls with it. A page that changes (a group opened, a status came) is
// read again.
import QtQuick

Item {
    id: hl
    // The page showing (a Kirigami page), and what the search field says.
    property Item page: null
    property string query: ""
    // How many words are marked on the page, and lines on its scroll bar (tests read them).
    readonly property int count: boxes.length
    readonly property int markCount: marks.count
    readonly property real scrolled: page && page.flickable ? page.flickable.contentY : 0   // never changed here

    readonly property color fill: Qt.rgba(1, 0.84, 0, 0.45)
    readonly property color line: "#ffd400"

    property var boxes: []
    readonly property var words: {
        const ws = query.trim().toLowerCase().replace(/[‘’]/g, "'").split(/\s+/)
        return ws.filter(w => w.length >= 2)
    }

    onPageChanged: { boxes = []; marks.model = []; later.restart() }   // (the old page's boxes go with it)
    onWordsChanged: later.restart()
    Connections {
        target: hl.page && hl.page.flickable ? hl.page.flickable : null
        ignoreUnknownSignals: true
        function onContentHeightChanged() { later.restart() }
        function onWidthChanged() { later.restart() }
    }
    // Read again a moment after a change, and now and then while searching (a status line that came).
    Timer { id: later; interval: 120; onTriggered: hl.scan() }
    Timer { interval: 2000; repeat: true; running: hl.words.length > 0 && hl.page !== null; onTriggered: hl.scan() }

    // Lays a Text's text out as it's drawn, to find where its characters are.
    TextEdit { id: measure; visible: false; readOnly: true; textMargin: 0 }

    Component {
        id: box
        Rectangle { objectName: "searchHit"; z: -1; radius: 2; color: hl.fill }
    }

    function clear() {
        marks.model = []
        // A box on a page that's gone went with its Text: what's left of it can't be destroyed again.
        for (const b of boxes)
            if (b && typeof b.destroy === "function")
                try { b.destroy() } catch (e) {}
        boxes = []
    }

    // The visible Text items under it (not those under a hidden item, nor ones drawn transparent).
    function texts(item, out) {
        if (!item || !item.visible || item.opacity === 0)
            return out
        if (typeof item.text === "string" && item.textFormat !== undefined && item.elide !== undefined
                && item.text !== "" && item.width > 0)
            out.push(item)
        for (const c of item.children)
            texts(c, out)
        return out
    }

    // The page's vertical scroll bar, when it shows.
    function scrollBar(item) {
        if (!item || !item.visible)
            return null
        if (item.orientation === Qt.Vertical && item.size !== undefined && item.position !== undefined
                && item.stepSize !== undefined && item.size < 1)
            return item
        for (const c of item.children) {
            const s = scrollBar(c)
            if (s) return s
        }
        return null
    }

    // [start, end) of each word in plain, lowercase: a word ending in s marks its singular when it
    // isn't there itself ("displays" marks "display"), as the sidebar finds it.
    function spans(plain) {
        const out = []
        for (const w of words) {
            let k = plain.indexOf(w) >= 0 ? w : (w.length > 3 && w.endsWith("s") ? w.slice(0, -1) : w)
            for (let i = plain.indexOf(k); i >= 0; i = plain.indexOf(k, i + k.length))
                out.push([i, i + k.length])
        }
        return out
    }

    // The boxes for [a, b) in t, one per line it runs over, in t's coordinates.
    function rects(t, a, b) {
        const out = []
        const pad = t.leftPadding !== undefined ? t.leftPadding : 0
        const top = t.topPadding !== undefined ? t.topPadding : 0
        const avail = t.height - top - (t.bottomPadding !== undefined ? t.bottomPadding : 0)
        const dy = top + (t.verticalAlignment === Text.AlignVCenter ? (avail - t.contentHeight) / 2
                          : t.verticalAlignment === Text.AlignBottom ? avail - t.contentHeight : 0)
        let cur = null
        for (let i = a; i < b; i++) {
            const r = measure.positionToRectangle(i), n = measure.positionToRectangle(i + 1)
            const w = n.y === r.y && n.x > r.x ? n.x - r.x : r.height / 2
            if (cur && cur.y === r.y && Math.abs(cur.x + cur.width - r.x) < 1)
                cur.width += w
            else
                out.push(cur = { x: r.x, y: r.y, width: w, height: r.height })
        }
        const right = t.width - (t.rightPadding !== undefined ? t.rightPadding : 0) - pad
        return out.filter(r => r.x < right && r.y + r.height <= t.contentHeight + 1)
                  .map(r => ({ x: pad + r.x - 1, y: dy + r.y, width: Math.min(r.width, right - r.x) + 2, height: r.height }))
    }

    function scan() {
        clear()
        if (!page || !words.length)
            return
        const made = []
        const at = []   // where each mark is, in the page's content (for the scroll bar)
        const content = page.flickable ? page.flickable.contentItem : null
        for (const t of texts(page, [])) {
            measure.font = t.font
            measure.wrapMode = t.wrapMode
            measure.width = Math.max(1, t.width - (t.leftPadding || 0) - (t.rightPadding || 0))
            measure.horizontalAlignment = t.effectiveHorizontalAlignment
            measure.textFormat = t.textFormat === Text.PlainText ? TextEdit.PlainText
                               : t.textFormat === Text.MarkdownText ? TextEdit.MarkdownText
                               : t.textFormat === Text.AutoText ? TextEdit.AutoText : TextEdit.RichText
            measure.text = t.text
            const plain = measure.getText(0, measure.length).toLowerCase()
            for (const [a, b] of spans(plain)) {
                for (const r of rects(t, a, b)) {
                    made.push(box.createObject(t, r))
                    if (content)
                        at.push(t.mapToItem(content, 0, r.y + r.height / 2).y)
                }
            }
        }
        boxes = made
        const f = page.flickable, bar = scrollBar(page)
        if (!f || !bar || f.contentHeight <= 0) {
            marks.model = []
            return
        }
        const p = bar.mapToItem(hl, 0, 0)
        track.x = p.x
        track.y = p.y
        track.width = bar.width
        track.height = bar.height
        marks.model = [...new Set(at.map(y => Math.round(Math.max(0, Math.min(1, y / f.contentHeight)) * (bar.height - 3))))]
    }

    Component.onDestruction: clear()

    // The lines on the scroll bar, over it (they take no clicks: the bar still drags).
    Item {
        id: track
        Repeater {
            id: marks
            model: []
            delegate: Rectangle {
                required property var modelData
                objectName: "searchMark"
                y: modelData
                width: track.width
                height: 3
                color: hl.line
            }
        }
    }
}
