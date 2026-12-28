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
    property var recent: []         // pages, the last used first
    property var target: null      // the page that is chosen; numbers change when a tab ends
    onAtChanged: if (open) target = win.tabModel.get(at)?.page ?? null
    property point pointer: Qt.point(-1, -1)
    // A preview that appears under a resting pointer is not pointed at.
    function moved(area, m, index) {
        const p = area.mapToItem(overview, m.x, m.y), first = pointer.x < 0
        const far = !first && Math.abs(p.x - pointer.x) + Math.abs(p.y - pointer.y) > 3
        if (first || far) pointer = p
        if (far) at = index
    }
    Connections {
        target: overview.open ? overview.win.tabModel : null
        function onCountChanged() {
            const n = overview.win.tabModel.count
            if (n < 1) return // the window goes, or gets its next tab in a moment
            if (n < 2 && overview.switching) { overview.hide(); return }
            overview.recent = overview.recent.filter(p => overview.win.indexOf(p) >= 0)
            const now = overview.win.indexOf(overview.target)
            const to = Math.max(0, now >= 0 ? now : overview.switching ? overview.win.indexOf(overview.recent[Math.min(1, overview.recent.length - 1)]) : Math.min(overview.at, n - 1))
            if (to === overview.at) overview.target = overview.win.tabModel.get(to).page
            else overview.at = to
            overview.forceActiveFocus()
        }
    }
    Timer { id: settling; interval: 150; onTriggered: overview.settled = true }
    function step(by) {
        if (!open) {
            const l = []
            for (let i = 0; i < win.tabModel.count; ++i) l.push(win.tabModel.get(i).page)
            recent = l.sort((a, b) => a === win.page ? -1 : b === win.page ? 1 : b.used - a.used)
            pointer = Qt.point(-1, -1)
            if (recent.length < 2) return
            switching = true; settled = false
            open = true
            at = win.current
            target = win.page
            settling.restart()
            forceActiveFocus()
        }
        const n = switching ? recent.length : win.tabModel.count, now = switching ? recent.indexOf(target) : at
        const to = (now + by + n) % n
        at = switching ? win.indexOf(recent[to]) : to
    }
    Keys.onReleased: e => { if (switching && (e.key === Qt.Key_Control || e.key === Qt.Key_Alt || e.key === Qt.Key_Meta)) { e.accepted = true; pick(at) } }
    color: Qt.alpha(overview.win.cfg.background, 0.94)
    // As many beside each other as make the pictures largest
    function cardWidth(columns) { return Math.min((width - 60) / columns - 20, ((height - 60) / Math.ceil(win.tabModel.count / columns) - 46) * width / Math.max(1, height)) }
    readonly property int across: {
        let best = 1
        for (let c = 2; c <= win.tabModel.count; ++c) if (cardWidth(c) > cardWidth(best)) best = c
        return best
    }
    function show() { switching = false; pointer = Qt.point(-1, -1); at = win.current; target = win.page; open = true; forceActiveFocus() }
    function hide() { if (open) { open = false; target = null; recent = []; win.refocus() } }
    function pick(i) { open = false; target = null; recent = []; if (i >= 0 && i < win.tabModel.count) win.selectTab(i); else win.refocus() }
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
        readonly property real cellWidth: overview.cardWidth(columns)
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
                    MouseArea { id: over; anchors.fill: parent; hoverEnabled: true; onPositionChanged: m => overview.moved(over, m, card.index); onClicked: overview.pick(card.index) }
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
