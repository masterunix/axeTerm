// axeTerm - a line about the focused pane, like iTerm2's status bar. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Item {
    id: bar
    property var pane: null
    readonly property var cfg: term ? term.config : Config
    property bool glassy: false // the effects see to the transparency
    readonly property var term: pane ? pane.term : null
    readonly property var items: bar.cfg.opts.statusBarItems.split(/[\s,]+/).filter(s => s)
    property var system: ({})
    property string branch: ""
    property string time: ""
    height: 24
    readonly property color ownInk: { bar.cfg.opts.statusBarForeground; return bar.cfg.colorOption("status-bar-foreground") }
    readonly property color ownBase: { bar.cfg.opts.statusBarBackground; return bar.cfg.colorOption("status-bar-background") }
    readonly property color ink: ownInk.valid ? ownInk : bar.cfg.foreground
    readonly property color base: ownBase.valid ? ownBase : bar.cfg.background

    // What the machine is doing goes to the right, what the pane is doing to the left.
    readonly property var machineItems: ["plugins", "cpu-graph", "memory-graph", "network-graph", "cpu", "load", "memory", "network", "battery", "clock", "host", "user"]
    property var changed: ({})
    function rate(n) { return n < 1000 ? Math.round(n) + " B" : n < 1e6 ? (n / 1e3).toFixed(0) + " kB" : (n / 1e6).toFixed(1) + " MB" }
    function value(item) {
        if (item.startsWith("clock:")) return time ? Qt.formatDateTime(new Date(), item.slice(6).replace(/_/g, " ")) : ""
        switch (item) {
        case "folder": return term && term.sshHost ? term.sshHost + (term.cwd ? ":" + term.cwd : "") : term ? term.cwd.replace(new RegExp("^" + App.homePath().replace(/[.*+?^${}()|[\]\\]/g, "\\$&") + "(?=/|$)"), "~") : ""
        case "git": return branch ? "\ue0a0 " + branch + (changed.ahead ? " ↑" + changed.ahead : "") + (changed.behind ? " ↓" + changed.behind : "") : ""
        case "changes": return !changed.files ? "" : "±" + changed.files + (changed.added ? " +" + changed.added : "") + (changed.removed ? " −" + changed.removed : "")
        case "tmux": return bar.pane && bar.pane.tmux ? "tmux " + bar.pane.tmux.session : ""
        case "tmux-status": return bar.pane && bar.pane.tmux ? bar.pane.tmux.status : ""
        case "cpu": return system.cpu === undefined ? "" : "cpu " + Math.round(system.cpu) + "%"
        case "network": return system.received === undefined ? "" : "↓ " + rate(system.received) + " ↑ " + rate(system.sent)
        case "process": return term ? term.process : ""
        case "size": return term ? term.gridSize.width + "×" + term.gridSize.height : ""
        case "load": return system.load === undefined ? "" : "load " + system.load.toFixed(2)
        case "memory": return system.memory === undefined ? "" : "mem " + Math.round(system.memory) + "%"
        case "battery": return system.battery === undefined ? "" : (system.charging ? "charging " : "battery ") + system.battery + "%"
        case "clock": return time
        case "plugins": return Api.statusText
        case "agent": {
            const a = term ? term.agent : {}
            return !a.state ? "" : a.name + " " + ({ working: a.detail || "works", waiting: "waits for you", done: "is done", failed: "failed" }[a.state] ?? "is ready")
        }
        case "host": return App.hostName()
        case "user": return App.userName()
        }
        return item // any other word is shown as it is
    }
    function look() {
        if (!items) return // still being made
        time = Qt.formatTime(new Date(), items.some(i => /^clock:.*s/.test(i)) ? "HH:mm:ss" : "HH:mm")
        system = App.system()
        if (items.some(i => i.endsWith("-graph"))) remember()
        if (bar.pane && bar.pane.tmux && items.includes("tmux-status")) bar.pane.tmux.askStatus()
        branch = term && !term.sshHost && items.includes("git") ? App.gitBranch(term.cwd) : ""
        changed = branch || (term && items.includes("changes")) ? !term.sshHost ? App.changes(term.cwd) : {} : {}
    }
    Connections {
        target: bar.visible ? App : null
        function onChangesSeen(dir) { if (bar.term && dir === bar.term.cwd) bar.changed = App.changes(dir) }
        function onSystemSeen() { bar.system = App.system() }
    }
    onTermChanged: if (visible) look()
    onItemsChanged: if (visible) look()
    onVisibleChanged: if (visible) look()
    Connections { target: bar.visible ? bar.term : null; function onCwdChanged() { bar.look() } }
    Timer { interval: (bar.items || []).some(i => /^clock:.*s/.test(i)) ? 1000 : 3000; repeat: true; running: bar.visible && bar.Window.active; triggeredOnStart: true; onTriggered: bar.look() }

    Rectangle { anchors.fill: parent; color: Qt.alpha(bar.base, bar.glassy ? 1 : bar.cfg.opts.backgroundOpacity) }
    Rectangle { width: parent.width; height: 1; color: Qt.tint(bar.base, Qt.alpha(bar.ink, 0.5)) }

    property var past: ({})        // of the graphs: the last values, from 0 to 1
    function remember() {
        const add = (k, v) => { const l = (bar.past[k] || []).concat([Math.max(0, Math.min(1, v))]); return l.slice(-24) }
        const most = Math.max(20000, ...(bar.past.rates || []), (system.received || 0) + (system.sent || 0))
        const rates = (bar.past.rates || []).concat([(system.received || 0) + (system.sent || 0)]).slice(-24)
        past = { "cpu-graph": add("cpu-graph", (system.cpu || 0) / 100), "memory-graph": add("memory-graph", (system.memory || 0) / 100), rates: rates, "network-graph": rates.map(r => r / most) }
    }
    component Graph: Row {
        required property string modelData
        readonly property var values: bar.past[modelData] || []
        visible: modelData.endsWith("-graph") && values.length > 0
        height: 14; spacing: 1
        Text { visible: parent.visible; anchors.verticalCenter: parent.verticalCenter; text: parent.modelData.slice(0, 3) + " "; color: bar.ink; opacity: bar.ownInk.valid ? 1 : 0.75; font { family: bar.cfg.opts.fontFamily; pixelSize: 12 } }
        Repeater {
            model: parent.values.length
            Rectangle { required property int index; width: 2; height: Math.max(1, 14 * (parent.values[index] || 0)); y: 14 - height; color: bar.ink; opacity: 0.7 }
        }
    }
    component Part: Text {
        required property string modelData
        text: bar.value(modelData)
        visible: text !== ""
        textFormat: Text.PlainText
        color: bar.ink
        opacity: bar.ownInk.valid ? 1 : 0.75
        font { family: bar.cfg.opts.fontFamily; pixelSize: 12 }
    }
    Item { // the right half wins when it gets tight
        clip: true
        anchors { left: parent.left; right: machine.left; top: parent.top; bottom: parent.bottom; leftMargin: 12; rightMargin: 16 }
        Row {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 18
            Repeater { model: bar.items.filter(i => !bar.machineItems.includes(i.split(":")[0])); Part {} }
        }
    }
    Row {
        id: machine
        anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
        spacing: 18
        Repeater { model: bar.items.filter(i => bar.machineItems.includes(i) && i.endsWith("-graph")); Graph {} }
        Repeater { model: bar.items.filter(i => bar.machineItems.includes(i.split(":")[0]) && !i.endsWith("-graph")); Part {} }
    }
}
