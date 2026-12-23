// axeTerm - every tab at a glance, live. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Rectangle {
    id: overview
    required property var win
    property bool open: false
    property int at: 0
    anchors.fill: parent
    visible: open
    opacity: switching && !settled ? 0 : 1  // a quick press changes tabs without a flash
    property bool switching: false // with Ctrl held, in the order they were used
    property bool settled: false
    property var recent: []
    Timer { id: settling; interval: 150; onTriggered: overview.settled = true }
    function step(by) {
        if (!open) {
            recent = []
            for (let i = 0; i < win.tabModel.count; ++i) recent.push(i)
            const used = i => win.tabModel.get(i).page.used
            recent.sort((a, b) => a === win.current ? -1 : b === win.current ? 1 : used(b) - used(a))
            if (recent.length < 2) return
            switching = true; settled = false
            open = true
            at = recent[0]
            settling.restart()
            forceActiveFocus()
        }
        const n = switching ? recent.length : win.tabModel.count, now = switching ? recent.indexOf(at) : at
        const to = (now + by + n) % n
        at = switching ? recent[to] : to
    }
    Keys.onReleased: e => { if (switching && (e.key === Qt.Key_Control || e.key === Qt.Key_Alt || e.key === Qt.Key_Meta)) { e.accepted = true; pick(at) } }
    color: Qt.alpha(overview.win.cfg.background, 0.94)
    readonly property int across: Math.max(1, Math.ceil(Math.sqrt(win.tabModel.count)))
    function show() { switching = false; at = win.current; open = true; forceActiveFocus() }
    function hide() { if (open) { open = false; win.refocus() } }
    function pick(i) { open = false; win.selectTab(i) }
    function move(by) { at = Math.max(0, Math.min(win.tabModel.count - 1, at + by)) }
    Keys.onEscapePressed: hide()
    Keys.onReturnPressed: pick(at)
    Keys.onLeftPressed: move(-1)
    Keys.onRightPressed: move(1)
    Keys.onUpPressed: move(-across)
    Keys.onDownPressed: move(across)
    MouseArea { anchors.fill: parent; onClicked: overview.hide(); onWheel: {} }
    Grid {
        id: grid
        anchors.centerIn: parent
        columns: overview.across
        spacing: 20
        readonly property int rows_: Math.ceil(overview.win.tabModel.count / overview.across)
        readonly property real cellWidth: Math.min((overview.width - 60) / columns - spacing, ((overview.height - 60) / Math.max(1, rows_) - spacing - 26) * overview.width / Math.max(1, overview.height))
        Repeater {
            model: overview.open ? overview.win.tabModel : null
            Column {
                id: card
                required property int index
                required property var page
                spacing: 6
                Rectangle {
                    width: Math.max(40, grid.cellWidth); height: width * overview.height / Math.max(1, overview.width)
                    color: overview.win.cfg.background
                    border { width: card.index === overview.at ? 2 : 1; color: card.page.tint ? card.page.tint : card.index === overview.at ? overview.win.cfg.accent : Qt.alpha(overview.win.cfg.foreground, 0.4) }
                    ShaderEffectSource { anchors { fill: parent; margins: 2 } sourceItem: card.page; live: true; smooth: true; mipmap: true }
                    MouseArea { anchors.fill: parent; hoverEnabled: true; onEntered: overview.at = card.index; onClicked: overview.pick(card.index) }
                }
                Text {
                    width: Math.max(40, grid.cellWidth)
                    horizontalAlignment: Text.AlignHCenter
                    text: (card.index + 1) + "  " + card.page.title
                    textFormat: Text.PlainText
                    elide: Text.ElideMiddle
                    color: overview.win.cfg.foreground
                    font { family: overview.win.cfg.opts.fontFamily; pixelSize: 13; bold: card.index === overview.at }
                }
            }
        }
    }
}
