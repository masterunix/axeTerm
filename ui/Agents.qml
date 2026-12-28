// axeTerm - every AI agent in every tab: who works, who waits, who is done. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Item {
    id: agents
    required property var win
    property bool open: false
    property int at: 0
    property real now: Date.now()
    readonly property var list: Api.agents
    anchors.fill: parent
    visible: open
    onOpenChanged: if (open) Api.askOthers(); else Api.forgetOthers()
    function show() { at = 0; now = Date.now(); open = true; forceActiveFocus() }
    function hide() { if (open) { open = false; win.refocus() } }
    function go(i) { const a = list[i]; open = false; win.refocus(); if (a) Api.visit(a) }
    function sign(state) { return ({ working: "…", waiting: "?", done: "✓", failed: "!" })[state] ?? "·" }
    function words(state) { return ({ working: "working", waiting: "waits for you", done: "done", failed: "failed" })[state] ?? "ready" }
    function tone(state) { return state === "waiting" ? agents.win.cfg.ink(3) : state === "done" ? agents.win.cfg.ink(2) : state === "failed" ? agents.win.cfg.ink(1) : agents.win.cfg.foreground }
    function age(since) {
        const s = Math.max(0, Math.round((now - since) / 1000))
        return s < 60 ? s + " s" : s < 3600 ? Math.floor(s / 60) + " min" : Math.floor(s / 3600) + " h " + Math.floor(s % 3600 / 60) + " min"
    }
    // What is changed in the folder it works in
    property int looked: 0
    function changed(path) { looked; const c = path ? App.changes(path) : {}; return c.files ? "±" + c.files + "  +" + c.added + "  −" + c.removed : "" }
    function review(i) { const a = list[i]; if (!a || !a.path) return; open = false; win.perform("show_changes:" + a.path) }
    Connections { target: agents.open ? App : null; function onChangesSeen() { ++agents.looked } }
    Timer { interval: 1000; repeat: true; running: agents.open; onTriggered: { agents.now = Date.now(); Api.askOthers(); if (new Date().getSeconds() % 4 === 0) ++agents.looked } }
    Keys.onPressed: e => { if (e.key === Qt.Key_D) { e.accepted = true; review(at) } }
    Keys.onEscapePressed: hide()
    Keys.onReturnPressed: go(at)
    Keys.onUpPressed: at = Math.max(0, at - 1)
    Keys.onDownPressed: at = Math.min(list.length - 1, at + 1)

    MouseArea { anchors.fill: parent; onClicked: agents.hide(); onWheel: {} }
    Rectangle {
        width: Math.min(680, parent.width - 40)
        height: Math.min(parent.height - 80, 52 + Math.max(60, rows.contentHeight + 12))
        anchors.horizontalCenter: parent.horizontalCenter
        y: Math.min(80, parent.height * 0.1)
        color: agents.win.cfg.background
        border.color: Qt.tint(agents.win.cfg.background, Qt.alpha(agents.win.cfg.foreground, 0.5))
        MouseArea { anchors.fill: parent }
        Text { anchors { right: parent.right; rightMargin: 18 } y: 18; visible: agents.list.length > 0 && x > 90; text: "Enter goes there   D shows its changes"; color: agents.win.cfg.foreground; opacity: 0.5; font { family: agents.win.cfg.opts.fontFamily; pixelSize: 11 } }
        Text { x: 18; y: 16; text: "Agents"; color: agents.win.cfg.foreground; font { family: agents.win.cfg.opts.fontFamily; pixelSize: 15; bold: true } }
        Text {
            visible: !agents.list.length
            x: 18; y: 52; width: parent.width - 36
            wrapMode: Text.Wrap
            text: "No agent is running. Start claude or codex in any tab."
            color: agents.win.cfg.foreground; opacity: 0.6
            font { family: agents.win.cfg.opts.fontFamily; pixelSize: 13 }
        }
        ListView {
            id: rows
            anchors { fill: parent; topMargin: 46; margins: 6 }
            clip: true
            model: agents.list
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                width: rows.width; height: 50
                color: index === agents.at ? Qt.alpha(agents.win.cfg.foreground, 0.1) : "transparent"
                Rectangle {
                    x: 12; y: 9; width: 18; height: 20
                    color: row.modelData.state === "waiting" ? agents.tone("waiting") : "transparent"
                    Text { anchors.centerIn: parent; text: agents.sign(row.modelData.state); color: row.modelData.state === "waiting" ? agents.win.cfg.background : agents.tone(row.modelData.state); font { family: agents.win.cfg.opts.fontFamily; pixelSize: 14; bold: true } }
                }
                Text {
                    x: 42; y: 8; width: parent.width - x - state.width - 26
                    text: row.modelData.task || row.modelData.title || row.modelData.name
                    textFormat: Text.PlainText; elide: Text.ElideRight
                    color: agents.win.cfg.foreground
                    font { family: agents.win.cfg.opts.fontFamily; pixelSize: 13; bold: row.modelData.unseen }
                }
                Text {
                    id: state
                    anchors { right: parent.right; rightMargin: 14 }
                    y: 8
                    text: agents.words(row.modelData.state) + "  " + agents.age(row.modelData.since)
                    color: agents.tone(row.modelData.state)
                    font { family: agents.win.cfg.opts.fontFamily; pixelSize: 12 }
                }
                Text {
                    id: changes
                    objectName: "changes"
                    anchors { right: parent.right; rightMargin: 14 }
                    y: 27
                    text: agents.changed(row.modelData.path)
                    color: agents.win.cfg.foreground; opacity: 0.8
                    font { family: agents.win.cfg.opts.fontFamily; pixelSize: 12 }
                }
                Text {
                    x: 42; y: 27; width: parent.width - x - 14 - (changes.text ? changes.width + 12 : 0)
                    text: [row.modelData.name + " in " + row.modelData.folder, row.modelData.helpers ? row.modelData.helpers + " helpers" : "",
                           row.modelData.state === "working" ? row.modelData.detail : row.modelData.message].filter(s => s).join("   ")
                    textFormat: Text.PlainText; elide: Text.ElideRight
                    color: agents.win.cfg.foreground; opacity: 0.6
                    font { family: agents.win.cfg.opts.fontFamily; pixelSize: 12 }
                }
                MouseArea { anchors.fill: parent; hoverEnabled: true; onEntered: agents.at = row.index; onClicked: agents.go(row.index) }
            }
        }
    }
}
