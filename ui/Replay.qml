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
    property var shown: ({})
    readonly property alias view: old.term
    anchors.fill: parent
    visible: open
    color: win.cfg.background
    function show() {
        pane = win.page.current
        count = pane.term.frames()
        if (!count) { pane = null; win.say("Nothing to replay yet"); return }
        open = true
        old.profile = pane.term.profile
        old.term.fontSize = pane.term.fontSize
        go(count - 1)
        forceActiveFocus()
    }
    function hide() { if (open) { open = false; playing.stop(); pane = null; win.refocus() } }
    // Frames leave at the old end while we look; the one in view stays.
    function go(i) {
        if (!pane) return
        at = Math.max(0, Math.min(count - 1, i))
        shown = pane.term.frame(at)
        if (!shown.grid) return
        old.fixedGrid = shown.grid
        old.term.showFrame(shown.data)
    }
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
    Timer { id: playing; interval: 180; repeat: true; onTriggered: { replay.go(replay.at + 1); if (replay.at >= replay.count - 1) stop() } }
    MouseArea { anchors.fill: parent; hoverEnabled: true; onWheel: w => replay.go(replay.at + (w.angleDelta.y > 0 ? -1 : 1)) }
    Pane {
        id: old
        enabled: false
        tmuxPane: "replay" // no program of its own
        opaque: true
        ratio: replay.win.ratio
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: line.top }
    }
    Rectangle { id: line; anchors { left: parent.left; right: parent.right; bottom: bar.top } height: 1; color: replay.win.cfg.foreground; opacity: 0.4 }
    Item {
        id: bar
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 58
        Text {
            anchors { left: parent.left; leftMargin: 16; top: parent.top; topMargin: 8 }
            text: replay.shown.at ? replay.clock(replay.shown.at) + "   " + (replay.at + 1) + " of " + replay.count : ""
            color: replay.win.cfg.accent
            font { family: replay.win.cfg.opts.fontFamily; pixelSize: 13 }
        }
        Text {
            anchors { right: parent.right; rightMargin: 16; top: parent.top; topMargin: 9 }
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
