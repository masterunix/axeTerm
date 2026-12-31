// axeTerm - one tab: a tree of split panes. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Item {
    id: page
    property var host: null        // its window
    property var tree: null        // { pane } or { across, ratio, a, b }
    property var panes: []
    property var current: null
    property var zoomed: null
    property bool broadcast: false
    property bool opaque: false
    property bool soft: false
    property real res: 1
    property real ratio: 1
    property string customTitle: ""
    property bool attention: false // output or a bell while in the background
    property bool failed: false
    property bool finished: false  // a command ended while nobody looked
    readonly property string news: finished ? failed ? "failed" : "done" : attention ? "output" : ""
    property var signs: null       // these three as they were in the axeTerm before: they count if what ran there goes on
    function goesOn() { if (!signs) return; finished = signs.finished === true; failed = signs.failed === true; attention = signs.attention === true; signs = null; look() }
    property var dividers: []
    property var floats: []        // { pane, x, y, w, h } as parts of the page; above the others
    property bool floatsShown: true
    function floating(p) { return floats.find(f => f.pane === p) }
    function anchor() { if (current && floating(current)) current = order(tree)[0] } // where a new split goes
    readonly property string tint: ownTint || (current ? current.term.givenColor : "") || rules.tabColor || ""
    property string group: ""      // the name of its tab group
    property string ownTint: ""    // the tab's own color, as #rrggbb
    property var last: null        // what it looked like, for "Reopen closed tab"
    readonly property var rules: { // what the configuration says about panes like this one
        page.revision
        const t = current ? current.term : null
        return t ? Config.rulesFor(t.cwd, t.process, t.title, t.sshHost) : {}
    }
    // The agent that needs you most, if any pane has one
    readonly property var agent: {
        const order = ["idle", "working", "done", "failed", "waiting"]
        let best = {}
        for (const p of panes) { const a = p.term.agent; if (a.state && (!best.state || order.indexOf(a.state) > order.indexOf(best.state))) best = a }
        return best
    }
    readonly property bool inView: visible && Window.active
    onInViewChanged: look()
    function look() { if (!inView) return; finished = false; if (current) current.term.agentSeen() }
    readonly property var plains: panes.filter(p => p.visible && p.sheet.height > 0).map(p => Qt.rect(p.x + p.sheet.x, p.y + p.sheet.y, p.sheet.width, p.sheet.height)) // web pages, see Effects.qml
    readonly property int title_: 22 // of a floating pane
    property int moved: 0
    property int revision: 0
    Connections { target: Config; function onChanged() { ++page.revision } }
    readonly property string title: {
        if (customTitle) return customTitle
        if (tmux) return tmuxName
        if (current && current.term.givenTitle) return current.term.givenTitle
        if (rules.title) return rules.title
        if (Config.opts.aiTabTitles && agent.task) return agent.task
        if (!current) return ""
        const t = current.term, how = Config.opts.tabTitle
        return how === "folder" ? t.folder : how === "process" ? t.process || t.title : t.title
    }
    readonly property bool running: { for (const p of panes) if (p.term.running) return true; return false }
    property var tmux: null        // when this is one of tmux's windows
    property string tmuxWindow: ""
    property string tmuxName: ""
    property string tmuxChosen: "" // the pane tmux has made the active one, maybe before we know it
    property double used: 0        // when it was last chosen
    property bool pinned: false    // stays at the beginning of the bar
    property bool chosen: false    // together with others, by Ctrl+click or Shift+click
    onPinnedChanged: App.touch()
    onCurrentChanged: App.touch()
    onZoomedChanged: App.touch()
    property bool killed: false    // its last program was ended by the system
    onCustomTitleChanged: App.touch()
    onOwnTintChanged: App.touch()
    onGroupChanged: App.touch()
    signal emptied()
    signal painted()
    signal paneCreated(var pane)

    readonly property int gap: Math.max(1, Math.min(12, Config.opts.splitDividerWidth))
    onGapChanged: relayout()

    function makePane(dir, command, profile, more) {
        const p = App.createPane(page, Object.assign({ startDirectory: dir || "", command: command || "", profile: profile ?? Config.opts.defaultProfile }, more || {}))
        panes = panes.concat([p])
        paneCreated(p)
        return p
    }
    // A web page beside the current pane
    function openUrl(url) {
        anchor()
        zoomed = null
        const p = webPane(url)
        if (!tree) tree = { pane: p }
        else {
            const at = find(tree, current, null).node, old = at.pane
            delete at.pane
            Object.assign(at, { across: true, ratio: 0.5, a: { pane: old }, b: { pane: p } })
        }
        relayout()
        settle(p)
    }
    function open(dir, command, profile) {
        const p = makePane(dir, command, profile)
        tree = { pane: p }
        current = p
        relayout()
    }
    function find(node, pane, parent) {
        if (!node) return null
        if (node.pane) return node.pane === pane ? { node: node, parent: parent } : null
        return find(node.a, pane, node) || find(node.b, pane, node)
    }
    // tmux says how its window looks; panes that stay are kept.
    function follow(layout) {
        const left = panes.slice(), build = n => {
            if (n.a) return { across: n.across, ratio: n.ratio, a: build(n.a), b: build(n.b) }
            const grid = Qt.size(n.columns, n.rows), i = left.findIndex(p => p.tmuxPane === n.pane)
            if (i >= 0) { const p = left.splice(i, 1)[0]; p.fixedGrid = grid; return { pane: p } }
            const p = App.createPane(page, { tmux: page.tmux, tmuxPane: n.pane, fixedGrid: grid, profile: Config.opts.defaultProfile })
            panes = panes.concat([p])
            paneCreated(p)
            return { pane: p }
        }
        const next = build(layout)
        tree = next
        panes = panes.filter(p => !left.includes(p))
        zoomed = null
        const wanted = panes.find(p => p.tmuxPane === tmuxChosen)
        if (wanted) current = wanted
        else if (!current || left.includes(current)) current = order(tree)[0]
        for (const p of left) p.destroy()
        relayout()
        if (visible) settle(current)
    }
    // How many cells fit, if every pane has its margin and tmux's lines have theirs.
    function cells(w, h) {
        const wide = n => !n || n.pane ? 1 : n.across ? wide(n.a) + wide(n.b) : Math.max(wide(n.a), wide(n.b))
        const tall = n => !n || n.pane ? 1 : n.across ? Math.max(tall(n.a), tall(n.b)) : tall(n.a) + tall(n.b)
        const c = current ? current.term.cellSize : Qt.size(9, 18)
        return Qt.size(Math.floor((w - 8 * wide(tree)) / c.width), Math.floor((h - 8 * tall(tree)) / c.height))
    }
    function split(across, dir, before, profile, remote) { // profile: another one than that of the pane it is split from. remote: on the server that is on
        if (!current) return
        anchor()
        if (tmux) { tmux.run("split-window " + (across ? "-h" : "-v") + (before ? " -b" : "") + " -c '#{pane_current_path}' -t " + current.tmuxPane); return }
        const keep = zoomed !== null && Config.opts.splitPreserveZoom
        zoomed = null
        const size = Config.opts.inheritFontSize ? current.term.zoomedTo : 0
        const there = Config.opts.sshSplits || remote ? current.term.sshCommand() : ""
        const p = makePane(dir || (Config.opts.splitInheritDirectory ? current.term.currentDirectory() : ""), there, profile ?? current.term.profile)
        const at = find(tree, current, null).node
        const old = at.pane
        delete at.pane
        Object.assign(at, { across: across, ratio: 0.5, a: { pane: before ? p : old }, b: { pane: before ? old : p } })
        if (size && size !== p.term.fontSize) p.term.fontSize = size
        relayout()
        settle(p)
        if (keep) toggleZoom()
    }
    function closePane(pane) {
        if (tmux && pane.tmuxPane) { tmux.run("kill-pane -t " + pane.tmuxPane); return } // tmux tells us when it is gone
        const had = current === pane
        if (floating(pane)) {
            floats = floats.filter(f => f.pane !== pane)
            panes = panes.filter(p => p !== pane)
            if (zoomed === pane) zoomed = null
            if (current === pane) current = order(tree)[0]
            pane.destroy()
            relayout()
            followUp(had)
            return
        }
        const hit = find(tree, pane, null)
        if (!hit) return
        if (zoomed) zoomed = null
        panes = panes.filter(p => p !== pane)
        if (!hit.parent && floats.length) { // one that floats takes its place
            const f = floats[floats.length - 1].pane
            floats = floats.slice(0, -1)
            f.z = 0
            tree = { pane: f }
            current = f
            pane.destroy()
            relayout()
            followUp(had)
            return
        }
        if (!hit.parent) { if (!last) last = save(); tree = null; pane.destroy(); emptied(); return }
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
        followUp(had)
    }
    // The one to type into from now on, but the keyboard stays with what covers them.
    function settle(p) { focusPane(p) }
    // After one has ended its neighbor follows, if anybody was in there.
    function followUp(had) { const at = host.elsewhere(); if (!visible || !had) return; settle(current); if (at && at.visible && !host.cover()) at.forceActiveFocus() }
    // Takes a pane out without ending it.
    function release(pane) {
        if (floating(pane)) {
            floats = floats.filter(f => f.pane !== pane)
            panes = panes.filter(p => p !== pane)
            pane.z = 0
            if (zoomed === pane) zoomed = null
            if (current === pane) current = order(tree)[0]
            relayout()
            return true
        }
        const hit = find(tree, pane, null)
        if (!hit || tmux) return false
        if (!hit.parent && floats.length) return false // the others need something to float over
        zoomed = null
        panes = panes.filter(p => p !== pane)
        if (!hit.parent) { tree = null; current = null; return true }
        const up = hit.parent, other = up.a === hit.node ? up.b : up.a
        delete up.a; delete up.b; delete up.across; delete up.ratio
        Object.assign(up, other)
        if (current === pane) current = order(up)[0]
        relayout()
        return true
    }
    // And puts one in, beside the current one if there is any.
    function adopt(pane, across, before) {
        const beside = current && floating(current) ? order(tree)[0] : current // moving also moves the focus, and with it "current"
        pane.page = page
        App.movePane(pane, page)
        panes = panes.concat([pane])
        zoomed = null
        if (!tree) tree = { pane: pane }
        else {
            const at = find(tree, beside, null).node, old = at.pane
            delete at.pane
            Object.assign(at, { across: across, ratio: 0.5, a: { pane: before ? pane : old }, b: { pane: before ? old : pane } })
        }
        current = pane
        paneCreated(pane)
        relayout()
        if (visible) settle(pane)
    }
    // Lifts the current pane above the others, or puts it back among them.
    function toggleFloat() {
        const p = current
        if (tmux || !p) return false
        if (floating(p)) { release(p); adopt(p, true); return true }
        if (order(tree).length < 2) return false
        release(p)
        lift(p)
        return true
    }
    function lift(p, at) {
        const n = floats.length * 0.04
        p.z = 6
        if (!panes.includes(p)) panes = panes.concat([p])
        floats = floats.concat([Object.assign({ pane: p, x: 0.2 + n, y: 0.15 + n, w: 0.6, h: 0.6 }, at || {})])
        floatsShown = true
        relayout()
        if (visible) settle(p)
    }
    function newFloat() {
        if (tmux || !current) return
        lift(makePane(Config.opts.splitInheritDirectory ? current.term.currentDirectory() : "", "", current.term.profile))
    }
    function showFloats(on) {
        floatsShown = on
        relayout()
        if (!on && floating(current)) focusPane(order(tree)[0])
        else if (on && floats.length) focusPane(floats[floats.length - 1].pane)
    }
    // Everything in it, for another window.
    function hand() {
        const s = { title: customTitle, tint: ownTint, group: group, pinned: pinned, tree: tree, floats: floats, panes: panes, current: current, zoomed: zoomed, floatsShown: floatsShown, broadcast: broadcast,
            tmux: tmux, tmuxWindow: tmuxWindow, tmuxName: tmuxName, tmuxChosen: tmuxChosen }
        tree = null; panes = []; floats = []; current = null; zoomed = null; broadcast = false; tmux = null; dividers = []
        return s
    }
    function receive(s) {
        tmuxWindow = s.tmuxWindow; tmuxName = s.tmuxName; tmuxChosen = s.tmuxChosen; tmux = s.tmux
        for (const p of s.panes) { p.page = page; App.movePane(p, page) }
        customTitle = s.title; ownTint = s.tint; group = s.group; pinned = s.pinned === true
        panes = s.panes.slice(); tree = s.tree; floats = s.floats; current = s.current; zoomed = s.zoomed; floatsShown = s.floatsShown; broadcast = s.broadcast
        for (const p of panes) paneCreated(p)
        relayout()
        if (visible) settle(current)
    }
    function nudge(dx, dy) { const f = floating(current); if (!f) return false; f.x = Math.max(0, f.x + dx); f.y = Math.max(0, f.y + dy); relayout(); return true }
    function swap(dx, dy) {
        const from = current
        if (floating(from)) return
        const to = towards(dx, dy, false, true)
        if (!to) return
        if (tmux) { tmux.run("swap-pane -s " + from.tmuxPane + " -t " + to.tmuxPane); tmux.run("select-pane -t " + from.tmuxPane); return }
        const a = find(tree, from, null).node, b = find(tree, to, null).node
        a.pane = to; b.pane = from
        relayout()
        focusPane(from)
    }
    function focusPane(p) {
        if (!p) return
        if (tmux && p.tmuxPane && tmuxChosen !== p.tmuxPane) { tmuxChosen = p.tmuxPane; tmux.run("select-pane -t " + p.tmuxPane) }
        current = p
        if (floating(p) && !floatsShown) { floatsShown = true; relayout() } // nobody types into what is not to be seen
        if (zoomed && zoomed !== p) { zoomed = null; relayout() }
        if (!host.cover()) p.forceActiveFocus()
        else host.refocus() // nobody types into a pane behind something else
    }
    function order(node) { return !node ? [] : node.pane ? [node.pane] : order(node.a).concat(order(node.b)) }
    function cycle(step) {
        const l = order(tree).concat(floatsShown ? floats.map(f => f.pane) : [])
        focusPane(l[(l.indexOf(current) + step + l.length) % l.length])
    }
    function focusTowards(dx, dy, wrap) { focusPane(towards(dx, dy, wrap, false)) }
    function towards(dx, dy, wrap, tiles) {
        // Nearest pane whose edge lies that way and that overlaps this one. What is hidden stays hidden.
        const c = current, all = panes.filter(p => !floating(p) || (floatsShown && !tiles))
        let best = null, score = 1e9
        for (const p of all) {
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
        if (!best && wrap) { // around to the far side, on the same height
            for (const p of all) {
                if (p === c || !p.visible) continue
                const overlap = dx ? Math.min(c.y + c.height, p.y + p.height) - Math.max(c.y, p.y) : Math.min(c.x + c.width, p.x + p.width) - Math.max(c.x, p.x)
                const s = (dx > 0 ? p.x : dx < 0 ? -p.x - p.width : dy > 0 ? p.y : -p.y - p.height) * 1000 - overlap
                if (overlap > 0 && s < score) { score = s; best = p }
            }
        }
        return best
    }
    function toggleZoom() { if (tmux) { tmux.run("resize-pane -Z -t " + current.tmuxPane); return } if (panes.length > 1) { zoomed = zoomed ? null : current; relayout() } }
    function equalize() {
        if (tmux) { tmux.run("select-layout -E -t " + tmuxWindow); return }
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
    // Moves the nearest divider that lies across the given direction.
    function resize(dx, dy) {
        if (tmux) { tmux.run("resize-pane -" + (dx < 0 ? "L" : dx > 0 ? "R" : dy < 0 ? "U" : "D") + " -t " + current.tmuxPane + " " + Math.max(1, Math.round(Math.abs(dx || dy) / (dx ? current.term.cellSize.width : current.term.cellSize.height)))); return }
        const f = floating(current)
        if (f) {
            f.w = Math.max(0.15, Math.min(1, f.w + dx / Math.max(1, width))); f.h = Math.max(0.1, Math.min(1, f.h + dy / Math.max(1, height)))
            relayout()
            return
        }
        let n = tree, best = null
        while (n && !n.pane) {
            if (n.across === (dx !== 0)) best = n
            n = find(n.a, current, n) ? n.a : n.b
        }
        const line = best ? dividers.find(d => d.node === best) : null
        if (!line) return
        best.ratio = Math.max(0.08, Math.min(0.92, best.ratio + (dx || dy) / line.size))
        relayout()
    }
    function relayout() {
        const lines = []
        const grid = soft ? 1 : ratio
        const px = v => Math.round(v * grid) / grid // text needs whole pixels
        const place = (n, x, y, w, h) => {
            if (n.pane && n.pane === zoomed) return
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
        place(tree, 0, 0, width, height) // also those behind a zoomed one: without a size no program starts, and none that runs is listened to
        for (const p of panes) p.visible = !zoomed || p === zoomed
        for (const f of floats) {
            f.pane.visible = f.pane === zoomed || (floatsShown && !zoomed)
            if (f.pane === zoomed) continue
            f.pane.width = px(Math.max(120, width * f.w)); f.pane.height = px(Math.max(60, height * f.h))
            f.pane.x = px(Math.max(0, Math.min(width - f.pane.width, width * f.x)))
            f.pane.y = px(Math.max(title_, Math.min(height - f.pane.height, height * f.y)))
        }
        ++moved
        App.touch()
        dividers = zoomed ? [] : lines
    }
    function inOrder() { return order(tree).concat(floats.map(f => f.pane)) }
    // full: with all it takes to go on, for the next start
    function save(full) {
        const leaf = t => Object.assign({ id: t.paneId, cwd: t.currentDirectory(), profile: t.profile, ssh: t.sshCommand() }, t.zoomedTo ? { font: t.zoomedTo } : {}, full ? t.keepsake() : {})
        const walk = n => n.pane && n.pane.url ? { url: n.pane.url } : n.pane ? leaf(n.pane.term) : { across: n.across, ratio: n.ratio, a: walk(n.a), b: walk(n.b) }
        if (tmux) return null // tmux keeps those
        if (!tree) return null
        const s = { title: customTitle, tint: ownTint, group: group, tree: walk(tree), floats: floats.map(f => ({ x: f.x, y: f.y, w: f.w, h: f.h, pane: walk({ pane: f.pane }) })) }
        if (pinned) s.pinned = true
        if (floats.length && !floatsShown) s.floatsHidden = true
        s.front = inOrder().indexOf(current) // copies get names of their own, so by its place
        s.zoomed = zoomed !== null
        if (full) for (const k of ["finished", "failed", "attention"]) if (page[k]) s[k] = true
        if (full) { s.current = panes.filter(p => !p.url).findIndex(p => p === current); s.order = panes.filter(p => !p.url).map(p => p.term.paneId) }
        return s
    }
    function webPane(url) { const p = App.createPane(page, { url: url, tmuxPane: "web" }); panes = panes.concat([p]); paneCreated(p); return p }
    function revive(n) {
        const p = makePane(n.cwd, n.ssh || n.command || "", n.profile || "", { paneId: n.id || "" })
        p.term.setBefore(n)
        if (n.type) p.term.typeWhenReady(n.type) // as if somebody did; without a return it only stands there
        if (n.font) p.term.fontSize = n.font
        for (const k of ["givenTitle", "givenBadge", "givenColor"]) if (n[k]) p.term[k] = n[k]
        return p
    }
    function restore(s) {
        const walk = n => n.a ? { across: n.across, ratio: n.ratio, a: walk(n.a), b: walk(n.b) } : { pane: n.url ? webPane(n.url) : revive(n) }
        customTitle = s.title || ""
        ownTint = s.tint || ""
        tree = walk(s.tree)
        current = order(tree)[0]
        group = s.group || ""
        pinned = s.pinned === true
        signs = s
        for (const f of s.floats || []) lift(walk(f.pane).pane, { x: f.x, y: f.y, w: f.w, h: f.h })
        const was = s.order && s.current >= 0 ? panes.find(p => !p.url && p.term.paneId === s.order[s.current]) : inOrder()[s.front]
        if (was) current = was
        else if (current && floating(current)) current = order(tree)[0]
        if (s.floatsHidden) { floatsShown = false; if (floating(current)) current = order(tree)[0] }
        if (s.zoomed && current && panes.length > 1) zoomed = current
        relayout()
    }

    onWidthChanged: relayout()
    onHeightChanged: relayout()
    onSoftChanged: relayout()
    onRatioChanged: relayout()
    onVisibleChanged: if (visible) { attention = false; relayout(); if (current) current.forceActiveFocus() }

    Repeater { // the frames of floating panes: drag the title, or the corner
        model: page.floats.length
        Item {
            id: frame
            required property int index
            readonly property var f: { page.moved; return page.floats[index] }
            readonly property var p: f ? f.pane : null
            readonly property bool own: page.current === p
            readonly property var cfg: p ? p.cfg : Config
            visible: p !== null && page.floatsShown && page.zoomed === null
            z: 7
            x: { page.moved; return p ? p.x : 0 }
            y: { page.moved; return p ? p.y - page.title_ : 0 }
            width: { page.moved; return p ? p.width : 0 }
            height: { page.moved; return p ? p.height + page.title_ : 0 }
            Rectangle { anchors.fill: parent; anchors.margins: -1; color: "transparent"; border { width: 1; color: frame.own ? frame.cfg.accent : Qt.tint(frame.cfg.background, Qt.alpha(frame.cfg.foreground, 0.5)) } }
            Rectangle {
                width: parent.width; height: page.title_
                color: frame.own ? frame.cfg.foreground : frame.cfg.background
                Text {
                    x: 8; width: parent.width - 32; anchors.verticalCenter: parent.verticalCenter
                    text: frame.p ? frame.p.term.title : ""
                    textFormat: Text.PlainText; elide: Text.ElideMiddle
                    color: frame.own ? frame.cfg.background : frame.cfg.foreground
                    font { family: frame.cfg.opts.fontFamily; pixelSize: 12 }
                }
                MouseArea {
                    anchors.fill: parent
                    property point grab
                    onPressed: m => { grab = Qt.point(m.x, m.y); page.focusPane(frame.p) }
                    onDoubleClicked: page.toggleFloat()
                    onPositionChanged: m => {
                        if (!pressed) return
                        const at = mapToItem(page, m.x, m.y)
                        frame.f.x = Math.max(0, at.x - grab.x) / page.width; frame.f.y = Math.max(0, at.y - grab.y + page.title_) / page.height
                        page.relayout()
                    }
                }
                Text {
                    anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    text: "×"; color: frame.own ? frame.cfg.background : frame.cfg.foreground
                    font { family: frame.cfg.opts.fontFamily; pixelSize: 14 }
                    MouseArea { anchors.fill: parent; anchors.margins: -5; onClicked: page.host.closePane(page, frame.p) }
                }
            }
            MouseArea {
                anchors { right: parent.right; bottom: parent.bottom }
                width: 14; height: 14
                cursorShape: Qt.SizeFDiagCursor
                onPositionChanged: m => {
                    if (!pressed) return
                    const at = mapToItem(page, m.x, m.y)
                    frame.f.w = Math.max(120, at.x - frame.p.x) / page.width; frame.f.h = Math.max(60, at.y - frame.p.y) / page.height
                    page.relayout()
                }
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
                color: hover.hovered || drag.active ? Config.accent : own.valid ? own : Qt.tint(Config.background, Qt.alpha(Config.foreground, 0.22))
                readonly property color own: { Config.opts.splitDividerColor; return Config.colorOption("split-divider-color") }
            }
            HoverHandler { id: hover; cursorShape: grip.across ? Qt.SplitHCursor : Qt.SplitVCursor }
            TapHandler { onDoubleTapped: { grip.modelData.node.ratio = 0.5; page.relayout() } }
            DragHandler {
                id: drag
                target: null
                property var held: null // the layout is rebuilt while dragging
                property int asked: 0
                onActiveChanged: if (active) held = grip.modelData
                onCentroidChanged: {
                    if (!active || !held) return
                    const at = grip.mapToItem(page, centroid.position.x, centroid.position.y)
                    const v = ((held.across ? at.x : at.y) - held.from) / held.size
                    if (page.tmux) { // it decides; we only say where the line should be
                        const first = page.order(held.node.a)[0], c = first.term.cellSize
                        const n = Math.max(1, Math.round(v * held.size / (held.across ? c.width : c.height)))
                        if (n !== asked) { asked = n; page.tmux.run("resize-pane -t " + first.tmuxPane + (held.across ? " -x " : " -y ") + n) }
                        return
                    }
                    held.node.ratio = Math.max(0.08, Math.min(0.92, v))
                    page.relayout()
                }
            }
        }
    }
}
