// itCRT - one tab: a tree of split panes. GPL-3.0-or-later.
import QtQuick
import QtQuick.Window
import ItCRT

Item {
    id: page
    property var tree: null        // { pane } or { across, ratio, a, b }
    property var panes: []
    property var current: null
    property var zoomed: null
    property bool broadcast: false
    property bool opaque: false
    property string customTitle: ""
    property bool attention: false // output or a bell while in the background
    property bool failed: false
    property var dividers: []
    readonly property string title: customTitle || (current ? current.term.title : "")
    readonly property bool running: { for (const p of panes) if (p.term.running) return true; return false }
    signal emptied()
    signal painted()
    signal paneCreated(var pane)

    readonly property int gap: 1

    function makePane(dir, command) {
        const p = paneComponent.createObject(page, { startDirectory: dir || "", command: command || "" })
        panes = panes.concat([p])
        paneCreated(p)
        return p
    }
    function open(dir, command) {
        const p = makePane(dir, command)
        tree = { pane: p }
        current = p
        relayout()
    }
    function find(node, pane, parent) {
        if (!node) return null
        if (node.pane) return node.pane === pane ? { node: node, parent: parent } : null
        return find(node.a, pane, node) || find(node.b, pane, node)
    }
    function split(across, dir) {
        if (!current) return
        zoomed = null
        const p = makePane(dir || current.term.currentDirectory())
        const at = find(tree, current, null).node
        const old = at.pane
        delete at.pane
        Object.assign(at, { across: across, ratio: 0.5, a: { pane: old }, b: { pane: p } })
        relayout()
        focusPane(p)
    }
    function closePane(pane) {
        const hit = find(tree, pane, null)
        if (!hit) return
        if (zoomed) zoomed = null
        panes = panes.filter(p => p !== pane)
        if (!hit.parent) { tree = null; pane.destroy(); emptied(); return }
        const other = hit.parent.a === hit.node ? hit.parent.b : hit.parent.a
        const up = hit.parent
        delete up.a; delete up.b; delete up.across; delete up.ratio
        Object.assign(up, other)
        if (current === pane) {
            let n = up
            while (!n.pane) n = n.a
            current = n.pane
        }
        pane.destroy()
        relayout()
        if (visible) focusPane(current)
    }
    function focusPane(p) {
        if (!p) return
        current = p
        if (zoomed && zoomed !== p) { zoomed = null; relayout() }
        p.forceActiveFocus()
    }
    function order(node) { return !node ? [] : node.pane ? [node.pane] : order(node.a).concat(order(node.b)) }
    function cycle(step) {
        const l = order(tree)
        focusPane(l[(l.indexOf(current) + step + l.length) % l.length])
    }
    function focusTowards(dx, dy) {
        // Nearest pane whose edge lies that way and that overlaps this one.
        const c = current
        let best = null, score = 1e9
        for (const p of panes) {
            if (p === c) continue
            const ahead = dx > 0 ? p.x - (c.x + c.width) : dx < 0 ? c.x - (p.x + p.width)
                        : dy > 0 ? p.y - (c.y + c.height) : c.y - (p.y + p.height)
            if (ahead < -2) continue
            const overlap = dx ? Math.min(c.y + c.height, p.y + p.height) - Math.max(c.y, p.y)
                               : Math.min(c.x + c.width, p.x + p.width) - Math.max(c.x, p.x)
            if (overlap <= 0) continue
            const s = ahead * 1000 - overlap
            if (s < score) { score = s; best = p }
        }
        focusPane(best)
    }
    function toggleZoom() { if (panes.length > 1) { zoomed = zoomed ? null : current; relayout() } }
    function equalize() {
        const weigh = (n, across) => n.pane ? 1 : n.across === across ? weigh(n.a, across) + weigh(n.b, across) : 1
        const walk = n => {
            if (n.pane) return
            const a = weigh(n.a, n.across), b = weigh(n.b, n.across)
            n.ratio = a / (a + b)
            walk(n.a); walk(n.b)
        }
        if (tree) walk(tree)
        relayout()
    }
    function relayout() {
        const lines = []
        const px = v => Math.round(v * Screen.devicePixelRatio) / Screen.devicePixelRatio // text needs whole pixels
        const place = (n, x, y, w, h) => {
            if (n.pane) { n.pane.x = x; n.pane.y = y; n.pane.width = w; n.pane.height = h; return }
            if (n.across) {
                const cut = px((w - gap) * n.ratio)
                lines.push({ node: n, across: true, x: x + cut, y: y, length: h, from: x, size: w })
                place(n.a, x, y, cut, h); place(n.b, x + cut + gap, y, w - cut - gap, h)
            } else {
                const cut = px((h - gap) * n.ratio)
                lines.push({ node: n, across: false, x: x, y: y + cut, length: w, from: y, size: h })
                place(n.a, x, y, w, cut); place(n.b, x, y + cut + gap, w, h - cut - gap)
            }
        }
        if (!tree || width < 40 || height < 40) return
        if (zoomed) { zoomed.x = 0; zoomed.y = 0; zoomed.width = width; zoomed.height = height }
        else place(tree, 0, 0, width, height)
        for (const p of panes) p.visible = !zoomed || p === zoomed
        dividers = zoomed ? [] : lines
    }
    function save() {
        const walk = n => n.pane ? { cwd: n.pane.term.currentDirectory() }
                                 : { across: n.across, ratio: n.ratio, a: walk(n.a), b: walk(n.b) }
        return tree ? { title: customTitle, tree: walk(tree) } : null
    }
    function restore(s) {
        const walk = n => n.a ? { across: n.across, ratio: n.ratio, a: walk(n.a), b: walk(n.b) } : { pane: makePane(n.cwd) }
        customTitle = s.title || ""
        tree = walk(s.tree)
        current = order(tree)[0]
        relayout()
    }

    onWidthChanged: relayout()
    onHeightChanged: relayout()
    onVisibleChanged: if (visible) { attention = false; relayout(); if (current) current.forceActiveFocus() }

    Component {
        id: paneComponent
        Pane {
            id: p
            current: page.current === p
            alone: page.panes.length < 2 || page.zoomed !== null
            broadcasting: page.broadcast
            opaque: page.opaque
            onActivated: page.current = p
            term.onFinished: page.closePane(p)
            term.onPainted: { if (page.visible) page.painted(); else page.attention = true }
            term.onCommandFinished: (code) => page.failed = code !== 0
            term.onTyped: bytes => {
                if (!page.broadcast || !p.term.activeFocus) return
                for (const other of page.panes) if (other !== p) other.term.sendBytes(bytes)
            }
        }
    }

    Repeater {
        model: page.dividers.length // a count, so that delegates survive a drag
        Item {
            id: grip
            required property int index
            readonly property var modelData: page.dividers[index] || { across: true, x: 0, y: 0, length: 0 }
            readonly property bool across: modelData.across
            z: 5
            x: across ? modelData.x - 3 : modelData.x
            y: across ? modelData.y : modelData.y - 3
            width: across ? page.gap + 6 : modelData.length
            height: across ? modelData.length : page.gap + 6
            Rectangle {
                anchors.centerIn: parent
                width: grip.across ? page.gap : parent.width
                height: grip.across ? parent.height : page.gap
                color: hover.hovered || drag.active ? Config.accent : Qt.tint(Config.background, Qt.alpha(Config.foreground, 0.22))
            }
            HoverHandler { id: hover; cursorShape: grip.across ? Qt.SplitHCursor : Qt.SplitVCursor }
            TapHandler { onDoubleTapped: { grip.modelData.node.ratio = 0.5; page.relayout() } }
            DragHandler {
                id: drag
                target: null
                property var held: null // the layout is rebuilt while dragging
                onActiveChanged: if (active) held = grip.modelData
                onCentroidChanged: {
                    if (!active || !held) return
                    const at = grip.mapToItem(page, centroid.position.x, centroid.position.y)
                    const v = ((held.across ? at.x : at.y) - held.from) / held.size
                    held.node.ratio = Math.max(0.08, Math.min(0.92, v))
                    page.relayout()
                }
            }
        }
    }
}
