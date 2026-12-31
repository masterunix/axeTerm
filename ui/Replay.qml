// axeTerm - instant replay: what a pane showed before. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Rectangle {
    id: replay
    required property var win
    property bool open: false
    property var pane: null
    property int count: 0
    property int at: 0
    property real gone: 0 // of the pane's frames, when "at" and "count" were counted
    property var shown: ({})
    readonly property alias view: old.term
    anchors.fill: parent
    visible: open
    color: win.cfg.background
    property var events: null // of a recording from a file
    property size began: Qt.size(80, 24)
    function play(file) {
        const r = App.readRecording(file)
        if (!r.events || !r.events.length) { win.say("That is no recording"); return }
        pane = null // it needs none
        events = r.events; count = events.length; at = -1
        open = true
        began = r.grid
        old.fixedGrid = began
        old.term.showFrame("")
        go(0)
        playing.start()
        forceActiveFocus()
    }
    function show() {
        events = null
        pane = win.page.current
        count = pane.term.frames()
        gone = pane.term.framesGone()
        if (!count) { pane = null; win.say("Nothing to replay yet"); return }
        open = true
        old.profile = pane.term.profile
        old.term.fontSize = pane.term.fontSize
        go(count - 1)
        forceActiveFocus()
    }
    function hide() { if (open) { open = false; playing.stop(); pane = null; events = null; win.refocus() } }
    // The whole screen as it was: one that needs more than there is gets smaller.
    // Scale and size in one go: each follows from the other, and a new size may be another grid, which brings us here again.
    property bool fitting: false
    function fit() {
        if (fitting || room.width <= 0 || room.height <= 0) return
        fitting = true
        const t = old.term, g = t.fixedGrid, c = t.cellSize, pad = 2 * t.rowTop(0)
        const by = g.width > 0 ? Math.min(1, room.width / ((g.width * c.width + pad) * t.zx), room.height / ((g.height * c.height + pad) * t.pixelZoom)) : 1
        old.scale = by
        old.width = room.width / by
        old.height = room.height / by
        fitting = false
    }
    // Frames leave at the old end while we look; the one in view stays.
    function go(i) {
        if (!pane && !events) return
        if (!events) {
            const left = pane.term.framesGone() - gone
            gone += left; count -= left; i -= left
            if (count < 1) count = pane.term.frames() // none of those is there any more
        }
        const to = Math.max(0, Math.min(count - 1, i))
        if (events) { // each goes on where the last one stopped
            if (to < at) { old.fixedGrid = began; old.term.showFrame(""); at = -1 }
            for (let k = at + 1; k <= to; ++k) {
                const e = events[k]
                if (e.kind === "r") { const [w, h] = e.text.split("x").map(Number); old.fixedGrid = Qt.size(w, h) }
                else old.term.showMore(e.data)
            }
            at = to
            shown = { at: 0, secs: events[to].at }
            return
        }
        at = to
        shown = pane.term.frame(at)
        if (!shown.grid) return
        old.fixedGrid = shown.grid
        old.term.showFrame(shown.data)
    }
    Connections { target: replay.pane ? replay.pane.term : null; function onFramesForgotten() { replay.hide() } }
    Connections { target: replay.pane ? replay.win.page : null; function onPanesChanged() { if (!replay.win.page.panes.includes(replay.pane)) replay.hide() } } // its frames went with it
    function clock(ms) { return new Date(ms).toLocaleTimeString(Qt.locale(), "HH:mm:ss") }
    Keys.onEscapePressed: hide()
    Keys.onPressed: e => {
        const far = e.modifiers & Qt.ShiftModifier ? 10 : 1
        e.accepted = true
        if (e.key === Qt.Key_Left) go(at - far)
        else if (e.key === Qt.Key_Right) go(at + far)
        else if (e.key === Qt.Key_Home) go(0)
        else if (e.key === Qt.Key_End) go(count - 1)
        else if (e.key === Qt.Key_Space) { if (at === count - 1) go(0); playing.running = !playing.running }
    }
    Timer { id: playing; interval: replay.events && replay.at >= 0 && replay.at < replay.count - 1 ? Math.max(1, Math.min(2000, (replay.events[replay.at + 1].at - replay.events[replay.at].at) * 1000)) : 180; repeat: true; onTriggered: { replay.go(replay.at + 1); if (replay.at >= replay.count - 1) stop() } }
    MouseArea { anchors.fill: parent; hoverEnabled: true; onWheel: w => replay.go(replay.at + (w.angleDelta.y > 0 ? -1 : 1)) }
    Item {
        id: room
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: line.top }
        onWidthChanged: replay.fit()
        onHeightChanged: replay.fit()
        Pane {
            id: old
            enabled: false
            tmuxPane: "replay" // no program of its own
            opaque: true
            ratio: replay.win.ratio
            transformOrigin: Item.TopLeft
            layer { enabled: old.scale < 1; smooth: true; mipmap: true }
            term.onGridChanged: replay.fit()
        }
    }
    Rectangle { id: line; anchors { left: parent.left; right: parent.right; bottom: bar.top } height: 1; color: replay.win.cfg.foreground; opacity: 0.4 }
    Item {
        id: bar
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 58
        Text {
            id: when
            anchors { left: parent.left; leftMargin: 16; top: parent.top; topMargin: 8 }
            text: replay.shown.secs !== undefined ? replay.shown.secs.toFixed(1) + " s   " + (replay.at + 1) + " of " + replay.count : replay.shown.at ? replay.clock(replay.shown.at) + "   " + (replay.at + 1) + " of " + replay.count : ""
            color: replay.win.cfg.accent
            font { family: replay.win.cfg.opts.fontFamily; pixelSize: 13 }
        }
        Text {
            anchors { right: parent.right; rightMargin: 16; top: parent.top; topMargin: 9 }
            visible: x > when.x + when.width + 12
            text: "← → step, Space plays, Esc returns"
            color: replay.win.cfg.foreground; opacity: 0.6
            font { family: replay.win.cfg.opts.fontFamily; pixelSize: 11 }
        }
        Item {
            id: track
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 16; bottomMargin: 8 }
            height: 16
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 1; color: replay.win.cfg.foreground; opacity: 0.4 }
            Rectangle {
                width: 8; height: 14; anchors.verticalCenter: parent.verticalCenter
                x: replay.count > 1 ? (track.width - width) * replay.at / (replay.count - 1) : 0
                color: replay.win.cfg.accent
            }
            MouseArea {
                anchors.fill: parent; anchors.margins: -6
                function seek(x) { replay.go(Math.round(Math.max(0, Math.min(1, (x - 6) / track.width)) * (replay.count - 1))) }
                onPressed: m => seek(m.x)
                onPositionChanged: m => { if (pressed) seek(m.x) }
            }
        }
    }
}
