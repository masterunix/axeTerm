// axeTerm - a line about the focused pane, like iTerm2's status bar. GPL-3.0-or-later.
import QtQuick
import QtQuick.Window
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
    readonly property var machineItems: ["plugins", "load", "memory", "battery", "clock", "host", "user"]
    function value(item) {
        switch (item) {
        case "folder": return term && term.sshHost ? term.sshHost + (term.cwd ? ":" + term.cwd : "") : term ? term.cwd.replace(new RegExp("^" + App.homePath().replace(/[.*+?^${}()|[\]\\]/g, "\\$&") + "(?=/|$)"), "~") : ""
        case "git": return branch ? "\ue0a0 " + branch : ""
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
        time = Qt.formatTime(new Date(), "HH:mm")
        system = App.system()
        branch = term && !term.sshHost && items.includes("git") ? App.gitBranch(term.cwd) : ""
    }
    onTermChanged: if (visible) look()
    onItemsChanged: if (visible) look()
    onVisibleChanged: if (visible) look()
    Connections { target: bar.visible ? bar.term : null; function onCwdChanged() { bar.look() } }
    Timer { interval: 3000; repeat: true; running: bar.visible && bar.Window.active; triggeredOnStart: true; onTriggered: bar.look() }

    Rectangle { anchors.fill: parent; color: Qt.alpha(bar.base, bar.glassy ? 1 : bar.cfg.opts.backgroundOpacity) }
    Rectangle { width: parent.width; height: 1; color: Qt.tint(bar.base, Qt.alpha(bar.ink, 0.5)) }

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
            Repeater { model: bar.items.filter(i => !bar.machineItems.includes(i)); Part {} }
        }
    }
    Row {
        id: machine
        anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
        spacing: 18
        Repeater { model: bar.items.filter(i => bar.machineItems.includes(i)); Part {} }
    }
}
