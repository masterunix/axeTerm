// axeTerm - tabs along any edge. Vertical tabs are a slim rail that opens over
// the terminal while the pointer is there. GPL-3.0-or-later.
//
// Drawn the way a terminal would: on the screen's own background, with single
// lines like box drawing, and inverse video for what is active or pointed at.
// The line towards the terminal is open below the active tab.
import QtQuick
import AxeTerm

Item {
    id: strip
    required property var win          // TerminalWindow
    required property ListModel tabs
    readonly property var cfg: win.cfg
    property int current: 0
    readonly property string edge: Config.opts.tabPosition
    readonly property bool vertical: edge === "left" || edge === "right"
    readonly property string expand: Config.opts.tabExpand
    readonly property int rail: 46
    readonly property int full: Math.max(120, Config.opts.tabWidth)
    readonly property bool open: vertical && (expand === "always" || renaming !== null || (expand === "hover" && (hover.hovered && hover.meant || linger.running)))
    // Space taken from the terminal. Expanding on hover never changes it.
    readonly property int reserved: !visible ? 0 : vertical ? (expand === "always" ? full : rail) : 34
    property var renaming: null // the page whose name is being typed
    readonly property alias marked: list.currentIndex // the one that is drawn as the active tab
    function rowAt(i) { return list.itemAtIndex(i) }
    readonly property alias tabsAt: list.at     // how far the tabs are scrolled, and how far they can be
    readonly property alias tabsMore: list.more
    readonly property alias tabsRoom: list.room

    property bool glassy: false // the effects see to the transparency
    readonly property color ownInk: { strip.cfg.opts.tabBarForeground; return strip.cfg.colorOption("tab-bar-foreground") }
    readonly property color ownBase: { strip.cfg.opts.tabBarBackground; return strip.cfg.colorOption("tab-bar-background") }
    readonly property color ink: ownInk.valid ? ownInk : strip.cfg.foreground
    readonly property color base: ownBase.valid ? ownBase : strip.cfg.background
    readonly property color line: Qt.tint(base, Qt.alpha(ink, 0.5))
    // The terminal's letters, at their size as long as the strip has room.
    readonly property int letters: {
        const px = strip.cfg.opts.fontPixels
        return px > 0 ? px * Math.max(1, Math.round(14 / px)) : Math.max(11, Math.min(15, Math.round(strip.cfg.fontPixels)))
    }
    component Letters: Text {
        color: strip.ink
        textFormat: Text.PlainText
        font { family: strip.cfg.opts.fontFamily; pixelSize: strip.letters }
    }

    implicitWidth: vertical ? (open ? full : rail) : 100
    implicitHeight: 34
    Behavior on implicitWidth { NumberAnimation { duration: 150; easing.type: Easing.OutCubic } }

    // Leaving for a moment should not slam it shut.
    HoverHandler {
        id: hover
        property bool meant: false // not if the mouse rests where the bar opens to for a name that is being typed
        property var from: null
        readonly property point at: point.scenePosition
        onHoveredChanged: {
            if (hovered) { from = null; meant = strip.renaming === null; linger.stop() }
            else { if (meant) linger.restart(); meant = false }
        }
        onAtChanged: {
            if (!hovered || meant) return
            if (!from) from = at // known only now
            else if (Math.abs(at.x - from.x) + Math.abs(at.y - from.y) > 3) meant = true
        }
    }
    Timer { id: linger; interval: 180 }

    Rectangle {
        anchors.fill: parent
        color: Qt.alpha(strip.base, strip.vertical || strip.glassy ? 1 : strip.cfg.opts.backgroundOpacity)
    }
    Repeater { // the line towards the terminal, in two parts around the active tab
        model: 2
        Rectangle {
            required property int index
            readonly property Item tab: list.currentItem
            readonly property real end: strip.vertical ? strip.height : strip.width
            readonly property real near: strip.vertical ? list.y : list.x // of the tabs; one that is scrolled out of sight leaves no gap
            function inside(v) { return Math.max(near, Math.min(near + list.room, v)) }
            readonly property real place: tab ? strip.vertical ? list.y + tab.y + tab.body.y - list.contentY : list.x + tab.x + tab.body.x - list.contentX : end
            readonly property real from: tab ? inside(place) : end
            readonly property real to: tab ? inside(place + (strip.vertical ? tab.body.height : tab.body.width)) : end
            readonly property real start: index ? Math.min(end, to - 1) : 0
            readonly property real stop: index ? end : Math.max(0, from + 1)
            color: strip.line
            x: strip.vertical ? (strip.edge === "left" ? strip.width - 1 : 0) : start
            y: strip.vertical ? start : (strip.edge === "top" ? strip.height - 1 : 0)
            width: strip.vertical ? 1 : Math.max(0, stop - start)
            height: strip.vertical ? Math.max(0, stop - start) : 1
        }
    }
    Rectangle { // which of them are in sight, if not all are
        visible: list.more > 1
        z: 2
        readonly property real part: Math.max(24, list.room * list.room / (list.room + list.more))
        readonly property real along: (strip.vertical ? list.y : list.x) + (list.room - part) * list.at / Math.max(1, list.more)
        color: strip.cfg.accent
        opacity: hover.hovered ? 0.8 : 0.35
        x: strip.vertical ? (strip.edge === "left" ? 0 : strip.width - 2) : along
        y: strip.vertical ? along : (strip.edge === "top" ? 0 : strip.height - 2)
        width: strip.vertical ? 2 : part
        height: strip.vertical ? part : 2
    }
    MouseArea { // empty space: move the window, double-click for a new tab
        anchors.fill: parent
        onPressed: strip.win.startSystemMove()
        onDoubleClicked: strip.win.newTab()
    }

    // The place in the bar at this point of the window, or nothing
    function slotAt(x, y) {
        const at = strip.mapFromItem(null, x, y), p = list.contentItem.mapFromItem(null, x, y)
        return strip.visible && strip.contains(at) ? list.slot(strip.vertical ? p.y : p.x) : undefined
    }

    ListView {
        id: list
        clip: true
        interactive: false
        orientation: strip.vertical ? ListView.Vertical : ListView.Horizontal
        model: strip.tabs
        currentIndex: strip.current
        highlightMoveDuration: 160
        anchors {
            fill: parent
            leftMargin: strip.vertical ? 0 : 6
            topMargin: strip.vertical ? 8 : 0
            rightMargin: strip.vertical ? 0 : tools.width + 12
            bottomMargin: strip.vertical ? tools.height + 14 : 0
        }
        readonly property real begin: strip.vertical ? originY : originX
        readonly property real room: strip.vertical ? height : width
        readonly property real more: Math.max(0, (strip.vertical ? contentHeight : contentWidth) - room) // so much of them is out of sight
        readonly property real at: (strip.vertical ? contentY : contentX) - begin
        function scroll(by) { const to = begin + Math.max(0, Math.min(more, at + by)); if (strip.vertical) contentY = to; else contentX = to }
        onMoreChanged: scroll(0) // some have gone, or there is more room now
        WheelHandler { // a wheel turns up and down, also over tabs that lie side by side
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            orientation: Qt.Vertical
            target: null
            onWheel: e => list.turned(e)
        }
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            orientation: Qt.Horizontal
            target: null
            onWheel: e => list.turned(e)
        }
        function turned(e) {
            const most = p => Math.abs(p.y) >= Math.abs(p.x) ? p.y : p.x
            scroll(-(e.hasPixelDelta || e.pixelDelta.x || e.pixelDelta.y ? most(e.pixelDelta) : most(e.angleDelta) / 120 * (strip.vertical ? 68 : 90)))
        }
        readonly property int pins: { strip.win.groupStamp; strip.tabs.count; return strip.win.pins() }
        readonly property int pinWidth: 48
        FontMetrics { id: little; font.family: strip.cfg.opts.fontFamily; font.pixelSize: 11 }
        function nameWidth(label) { return Math.min(120, Math.ceil(little.advanceWidth("- " + label)) + 18) }
        // What the names of groups take. Folding one does not change how wide the others are.
        readonly property int named: { strip.win.groupStamp; strip.tabs.count; return strip.vertical ? 0 : strip.win.groups().reduce((sum, g) => sum + nameWidth(strip.win.labelOf(g)), 0) }
        readonly property real tabWidth: Math.max(60, Math.min(230, (width - pins * pinWidth - named) / Math.max(1, strip.tabs.count - pins)))
        displaced: Transition { NumberAnimation { properties: "x,y"; duration: 140; easing.type: Easing.OutCubic } }
        move: Transition { NumberAnimation { properties: "x,y"; duration: 140; easing.type: Easing.OutCubic } }
        // Tabs on their way go where it was right to go when they left. If the size changes meanwhile, as when another
        // window appears beside this one, they end up in the wrong place: so once more when they have arrived.
        onTabWidthChanged: settle.restart()
        onHeightChanged: settle.restart()
        Timer { id: settle; interval: 170; onTriggered: { list.spacing = 0.01; list.spacing = 0 } } // changing it lays everything out again

        cacheBuffer: 20000 // all of them, for the sums below
        // Where a dragged tab belongs: under the mouse, once it is there. One that is larger, as those with an agent, is passed
        // where the dragged one has room behind it, or the two would change places with every movement.
        // Where one from elsewhere goes: before the tab whose first half this is
        function slot(where) {
            let start = strip.vertical ? originY : originX
            for (let i = 0; i < count; ++i) {
                const t = itemAtIndex(i), length = !t ? 0 : strip.vertical ? t.bodyHeight : t.bodyWidth, body = start + (t ? t.head : 0)
                if (where < body + length / 2) return i
                start = body + length
            }
            return count
        }
        function placeFor(from, where) {
            const length = t => !t ? 0 : strip.vertical ? t.bodyHeight : t.bodyWidth
            const own = length(itemAtIndex(from))
            let start = strip.vertical ? originY : originX, to = from
            for (let i = 0; i < count; ++i) {
                const t = itemAtIndex(i), body = start + (t ? t.head : 0), end = body + length(t)
                if (i < from && where < Math.min(end, body + own)) return i
                if (i > from && where >= Math.max(start, end - own)) to = i
                start = end
            }
            return to
        }

        delegate: FocusScope { // the list gives the keyboard to its current one: that is the name being typed
            id: tab
            required property int index
            required property var page
            readonly property bool active: index === strip.current
            readonly property bool hot: over.hovered // of the whole tab, or the close button would hide itself
            HoverHandler { id: over }
            readonly property bool editing: strip.renaming === page
            readonly property bool small: page.pinned && !strip.vertical && !editing // only its number
            readonly property bool roomy: !small && (!strip.vertical || strip.width > strip.rail + 2)
            // The first of a group carries its name, and that of the one around it; a folded group is only that.
            readonly property string group: page.group
            readonly property string shut: { strip.win.folded; return strip.win.shutBy(group) }
            readonly property var heads: {
                strip.win.groupStamp; strip.tabs.count
                const before = index > 0 ? strip.tabs.get(index - 1)?.page?.group ?? "" : "", l = strip.win.chain(group)
                return l.slice(0, shut ? l.indexOf(shut) + 1 : l.length).filter(g => !strip.win.inside(before, g))
            }
            readonly property bool away: shut !== ""
            readonly property int head: strip.vertical ? 22 * heads.length : names.width
            readonly property int bodyWidth: strip.vertical ? list.width : away ? 0 : small ? list.pinWidth : editing ? Math.max(200, list.tabWidth) : list.tabWidth
            readonly property int bodyHeight: !strip.vertical ? list.height : away ? 0 : told && strip.expand !== "never" ? 50 : 34
            readonly property alias body: body
            // Not the colors that say how things are going.
            function toneOf(g) {
                const all = strip.win.groups(), at = x => Math.max(0, all.indexOf(x)) % 4, out = strip.win.outer(g)
                return strip.cfg.signal([6, 5, 14, 13][(at(g) + (out && at(out) === at(g) ? 1 : 0)) % 4])
            }
            readonly property color groupColor: { strip.win.groupStamp; strip.cfg.opts; return toneOf(group) }
            width: strip.vertical ? bodyWidth : bodyWidth + head
            height: strip.vertical ? bodyHeight + head : bodyHeight
            // What an AI agent in here is up to takes the place of the number.
            readonly property var agent: strip.cfg.opts.aiStatus ? page.agent : ({})
            readonly property bool told: agent.state !== undefined
            readonly property string sign: agent.state === "waiting" ? "?" : !agent.unseen ? "" : agent.state === "done" ? "✓" : agent.state === "failed" ? "!" : ""
            // What it is up to, as a color: an agent, or a command.
            readonly property string status: told ? agent.state : page.running ? "working" : page.finished ? page.failed ? "failed" : "done" : ""
            readonly property color tone: { strip.cfg.opts; return strip.cfg.signal({ waiting: 3, failed: 1, working: 4 }[status] ?? 2) }
            readonly property bool toned: strip.cfg.opts.tabStatusColors && ["working", "waiting", "done", "failed"].includes(status)
            readonly property bool fresh: status === "waiting" || status === "working" || (told ? agent.unseen === true : status !== "")
            readonly property string tip: !told ? small ? page.title : "" : (small ? page.title + "\u2002" : "") + agent.name + " " + ({ working: agent.detail || "works", waiting: "waits for you" + (agent.message ? ": " + agent.message : ""),
                done: "is done" + (agent.message ? ": " + agent.message : ""), failed: "failed: " + agent.message }[agent.state] ?? "is ready")
            onHotChanged: if (hot && (told || small)) strip.hint(tab); else strip.unhint(tab)
            Component.onDestruction: if (strip.hinted === tab) strip.hinted = null

            readonly property color mark: page.tint ? page.tint : strip.cfg.opts.accentColor ? strip.cfg.accent : strip.ink
            readonly property bool numbered: strip.cfg.opts.tabNumbers || !roomy
            readonly property bool busy: told ? agent.state === "working" : strip.cfg.opts.tabActivity && page.running

            Grid { // names of the groups that begin here
                id: names
                columns: strip.vertical ? 1 : 2
                Repeater {
                    model: 2
                    Item {
                        id: name
                        required property int index
                        readonly property string group: tab.heads[index] ?? ""
                        readonly property string label: strip.win.labelOf(group)
                        readonly property int step: strip.vertical && tab.roomy && strip.win.outer(group) ? 10 : 0
                        readonly property color own: { strip.win.groupStamp; strip.cfg.opts; return tab.toneOf(group) }
                        visible: group !== ""
                        width: strip.vertical ? tab.bodyWidth : list.nameWidth(label); height: strip.vertical ? 22 : tab.height
                        Rectangle { x: strip.vertical ? 6 + name.step : 4; y: strip.vertical ? parent.height - 2 : parent.height - 6; width: parent.width - x - (strip.vertical ? 6 : 4); height: 1; color: name.own }
                        Letters {
                            id: letters
                            anchors { verticalCenter: parent.verticalCenter; left: parent.left; leftMargin: 9 + name.step; right: parent.right; rightMargin: 6 }
                            text: (strip.win.folded.includes(name.group) ? "+" : "-") + (tab.roomy ? " " + name.label : name.label.slice(0, 2))
                            elide: Text.ElideRight
                            font.pixelSize: 11
                            color: name.own
                        }
                        MouseArea { anchors.fill: parent; onClicked: strip.win.fold(name.group, !strip.win.folded.includes(name.group)) }
                    }
                }
            }
            Rectangle { // who belongs to it
                visible: tab.group !== "" && !tab.away
                color: tab.groupColor
                opacity: 0.7
                x: strip.edge === "right" ? parent.width - 9 : strip.vertical ? 8 : 0
                y: strip.vertical ? tab.head : parent.height - 6
                width: strip.vertical ? 1 : parent.width; height: strip.vertical ? tab.bodyHeight : 1
            }
            Item {
                id: body
                visible: !tab.away
                x: strip.vertical ? 0 : tab.head; y: strip.vertical ? tab.head : 0
                width: tab.bodyWidth; height: tab.bodyHeight
            Rectangle { // one of several
                visible: tab.page.chosen
                anchors { fill: parent; margins: 3 }
                color: Qt.alpha(strip.ink, 0.16)
            }
            Item { // the box around the active tab, open towards the terminal
                visible: tab.active
                anchors {
                    fill: parent
                    topMargin: strip.edge === "top" ? 4 : 0
                    bottomMargin: strip.edge === "bottom" ? 4 : 0
                    leftMargin: strip.edge === "left" ? 4 : 0
                    rightMargin: strip.edge === "right" ? 4 : 0
                }
                readonly property color line: tab.page.tint ? tab.page.tint : strip.line
                Rectangle { visible: strip.edge !== "bottom"; width: parent.width; height: 1; color: parent.line }
                Rectangle { visible: strip.edge !== "top"; y: parent.height - 1; width: parent.width; height: 1; color: parent.line }
                Rectangle { visible: strip.edge !== "right"; width: 1; height: parent.height; color: parent.line }
                Rectangle { visible: strip.edge !== "left"; x: parent.width - 1; width: 1; height: parent.height; color: parent.line }
            }

            Rectangle { // along the outer edge
                objectName: "status"
                visible: tab.toned
                color: tab.tone
                opacity: tab.fresh ? 1 : 0.4 // you know about it already
                readonly property int thick: 3
                x: strip.edge === "right" ? parent.width - thick : 0
                y: strip.vertical ? 3 : strip.edge === "top" ? 0 : parent.height - thick
                width: strip.vertical ? thick : parent.width - 6
                height: strip.vertical ? parent.height - 6 : thick
            }
            MouseArea {
                id: area
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
                property bool dragging: false
                property point from
                property bool out: false   // far enough from the bar to become a window
                enabled: !strip.win.carrying
                onOutChanged: if (out && strip.tabs.count > 1) strip.win.say("Let go, and it gets a window of its own")
                onReleased: { const w = strip.win, p = tab.page; if (dragging && out) Qt.callLater(() => w.detach(p)); else if (dragging) w.gather(tab.page); else if (!picking && tab.active && pressedOne) w.chooseNone(); out = false }
                onCanceled: out = false
                onPressed: m => { from = Qt.point(m.x, m.y); dragging = out = false
                    pressedOne = false
                    if (m.button !== Qt.LeftButton) return
                    if (m.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) { strip.win.chooseTab(tab.index, (m.modifiers & Qt.ShiftModifier) !== 0); picking = true; return }
                    picking = false
                    pressedOne = true
                    strip.win.selectTab(tab.index)
                }
                property bool pressedOne: false
                property bool picking: false // tabs, not one to look at
                onPositionChanged: m => {
                    if (!(pressedButtons & Qt.LeftButton) || picking) return
                    if (!dragging && Math.abs(m.x - from.x) + Math.abs(m.y - from.y) < 8) return
                    dragging = true
                    const at = mapToItem(strip, m.x, m.y), away = strip.vertical ? Math.max(-at.x, at.x - strip.width) : Math.max(-at.y, at.y - strip.height)
                    const w = mapToItem(null, m.x, m.y), beyond = Math.max(-w.x, -w.y, w.x - strip.win.width, w.y - strip.win.height) // the window
                    out = !tab.page.tmux && (away > 90 || beyond > 40)
                    if (out) { if (beyond > 0) strip.win.carry(tab.page); return }
                    const l = mapToItem(list, m.x, m.y)
                    last = strip.vertical ? l.y : l.x
                    follow()
                }
                property real last: 0 // where the mouse is, in what one sees of the tabs
                function follow() {
                    const to = list.placeFor(tab.index, last + list.begin + list.at)
                    if (to !== tab.index) strip.win.moveTab(tab.index, to)
                }
                Timer { // at the end of what is in sight the others come along
                    readonly property real push: area.last < 24 ? area.last - 24 : area.last > list.room - 24 ? area.last - list.room + 24 : 0
                    interval: 16; repeat: true
                    running: area.pressed && area.dragging && !area.out && list.more > 0 && push !== 0
                    onTriggered: { list.scroll(Math.max(-12, Math.min(12, push / 3))); area.follow() }
                }
                onClicked: m => {
                    if (m.button === Qt.MiddleButton) { if (!tab.page.pinned) strip.win.closeTab(tab.index) }
                    else if (m.button === Qt.RightButton) { strip.win.selectTab(tab.index); const at = mapToItem(null, m.x, m.y); strip.win.tabMenu(at.x, at.y) }
                }
                onDoubleClicked: strip.renaming = tab.page
            }
            Item { // An opening bar uncovers this. Nothing in it moves or gets shortened anew on the way.
                width: strip.vertical ? strip.full : body.width
                height: body.height
                x: strip.edge === "right" ? body.width - width : 0
                Item {
                    id: badge
                    visible: tab.numbered || tab.busy || tab.sign !== ""
                    width: visible ? number.width : 0; height: parent.height
                    x: strip.edge === "right" ? parent.width - 23 - number.width / 2 : strip.vertical ? 23 - number.width / 2 : 12
                    Rectangle { // the active number is a cursor
                        id: number
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.max(digits.implicitWidth, digits.font.pixelSize * 0.6) + 8; height: strip.letters + 5
                        color: tab.sign !== "" ? tab.tone : tab.active && !tab.busy ? tab.mark : "transparent"
                    }
                    Letters {
                        id: digits
                        anchors.centerIn: number
                        visible: !tab.busy
                        text: tab.sign || tab.index + 1
                        font.bold: tab.sign !== ""
                        color: tab.sign ? strip.base : tab.page.failed && !tab.active ? "#ff6b6b" : tab.active ? (tab.mark.hslLightness > 0.45 ? Qt.rgba(0.06, 0.06, 0.06, 1) : Qt.rgba(0.96, 0.96, 0.96, 1)) : tab.mark
                        opacity: tab.active || tab.sign || tab.page.attention || tab.page.tint || tab.page.failed ? 1 : 0.6
                    }
                    Letters { // a command is running
                        id: spinner
                        anchors { centerIn: number; verticalCenterOffset: 2 }
                        visible: tab.busy
                        property int step: 0
                        text: "⠋⠙⠹⠸⠼⠴⠦⠧⠇⠏"[step]
                        color: tab.toned ? tab.tone : tab.mark
                        Timer { interval: 110; repeat: true; running: spinner.visible && strip.visible && strip.Window.active; onTriggered: spinner.step = (spinner.step + 1) % 10 }
                    }
                    Rectangle { // new output while you were elsewhere
                        visible: strip.cfg.opts.tabActivity && tab.page.attention && !tab.active && !tab.told
                        width: 4; height: 4
                        color: tab.mark
                        anchors { left: number.right; top: number.top; leftMargin: -3 }
                    }
                }
                Letters {
                    id: label
                    visible: tab.roomy && !tab.editing
                    anchors { left: strip.edge === "right" ? parent.left : badge.right; leftMargin: strip.edge === "right" ? 12 : badge.visible ? 7 : 0; right: strip.edge === "right" ? badge.left : parent.right; rightMargin: (tab.hot || tab.page.pinned) && tab.roomy ? 30 : 12; verticalCenter: parent.verticalCenter; verticalCenterOffset: second.visible ? -8 : 0 }
                    text: tab.page.title + (tab.page.panes.length > 1 ? " (" + tab.page.panes.length + ")" : "") + (tab.page.broadcast ? "  ⇉" : "")
                    elide: tab.told && tab.page.agent.task ? Text.ElideRight : Text.ElideMiddle // paths matter at both ends
                    opacity: tab.active || tab.sign ? 1 : tab.hot ? 0.85 : 0.55
                }
                Letters { // there is room for more in an open rail
                    id: second
                    visible: strip.vertical && label.visible && body.height > 40
                    anchors { left: label.left; right: strip.edge === "right" ? badge.left : parent.right; rightMargin: label.anchors.rightMargin; top: label.bottom; topMargin: 1 }
                    text: tab.tip
                    elide: Text.ElideRight
                    font.pixelSize: 11
                    color: tab.toned && tab.fresh ? tab.tone : strip.ink
                    opacity: tab.toned && tab.fresh ? 1 : 0.6
                }
                Rectangle {
                    visible: tab.roomy && tab.hot && !tab.editing && !tab.page.pinned
                    anchors { right: strip.edge === "right" ? badge.left : parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                    width: 16; height: strip.letters + 5
                    color: close.containsMouse ? strip.ink : "transparent"
                    Letters { anchors.centerIn: parent; text: "×"; color: close.containsMouse ? strip.base : strip.ink }
                    MouseArea { id: close; anchors.fill: parent; hoverEnabled: true; onClicked: strip.win.closeTab(tab.index) }
                }
                Text { // pinned, where others have their cross
                    visible: tab.roomy && tab.page.pinned && !tab.editing
                    anchors { right: strip.edge === "right" ? badge.left : parent.right; rightMargin: 11; verticalCenter: parent.verticalCenter }
                    text: "\ueba0"; color: strip.ink; opacity: 0.6
                    font { family: "JetBrainsMono Nerd Font Mono"; pixelSize: 14 }
                }
                Loader {
                    active: tab.editing
                    anchors { left: strip.edge === "right" ? parent.left : badge.right; leftMargin: strip.edge === "right" ? 12 : 6; right: strip.edge === "right" ? badge.left : parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                    sourceComponent: TextInput {
                        color: strip.ink
                        selectionColor: strip.cfg.accent
                        clip: true
                        selectedTextColor: strip.base
                        font { family: strip.cfg.opts.fontFamily; pixelSize: strip.letters }
                        // Its title now. Bound to it, a program that changes its title would write over what is being typed.
                        function done(keep) {
                            if (!strip.renaming) return
                            if (keep && tab.page.tmux) tab.page.tmux.rename(tab.page.tmuxWindow, text.trim())
                            else if (keep) tab.page.customTitle = text.trim() // empty: automatic again
                            strip.renaming = null
                            strip.win.refocus()
                        }
                        property string was
                        Component.onCompleted: { text = was = tab.page.title; forceActiveFocus(); selectAll(); Qt.callLater(() => { if (tab.editing) list.positionViewAtIndex(tab.index, ListView.Contain) }) }
                        Keys.onReturnPressed: done(true)
                        Keys.onEscapePressed: done(false)
                        onActiveFocusChanged: if (!activeFocus) done(text !== was) // only looked at: it goes on changing by itself
                    }
                }
            }
            }
        }
    }

    component IconButton: Rectangle {
        id: ib
        property string glyph
        property string title
        property string action
        readonly property color own: ia.containsMouse ? strip.base : strip.ink
        width: strip.wide ? strip.full - 20 : 26; height: 26
        color: ia.containsMouse ? strip.ink : "transparent"
        Text {
            x: (strip.edge === "right" ? parent.width - 26 : 0) + (26 - width) / 2
            anchors.verticalCenter: parent.verticalCenter
            text: ib.glyph; color: ib.own; opacity: ia.containsMouse ? 1 : 0.6
            font { family: "JetBrainsMono Nerd Font Mono"; pixelSize: 18 }
        }
        Letters { // an open bar has room for words
            visible: strip.wide
            x: strip.edge === "right" ? 8 : 34
            anchors.verticalCenter: parent.verticalCenter
            text: ib.title; color: ib.own; opacity: ia.containsMouse ? 1 : 0.6
            font.pixelSize: Math.min(13, strip.letters)
        }
        MouseArea {
            id: ia
            anchors.fill: parent
            hoverEnabled: true
            onClicked: strip.win.perform(ib.action)
            onContainsMouseChanged: containsMouse ? strip.hint(ib) : strip.unhint(ib)
        }
        Component.onDestruction: if (strip.hinted === ib) strip.hinted = null
    }
    readonly property bool wide: vertical && width > rail + 2 // more than the rail is showing
    property Item hinted: null
    function hint(item) { unhinting.stop(); hinted = item }
    function unhint(item) { if (hinted === item) unhinting.restart() } // the gap between two buttons is no reason to blink
    Timer { id: unhinting; interval: 90; onTriggered: strip.hinted = null }
    Item {
        clip: strip.vertical
        x: strip.vertical ? 0 : parent.width - tools.width - 8
        y: strip.vertical ? parent.height - tools.height - 10 : 4
        width: strip.vertical ? parent.width : tools.width
        height: tools.height
        Grid { // the way to everything else; in a small window only the first stays
            id: tools
            readonly property bool all: strip.vertical ? strip.height > 330 : strip.width > 440
            columns: strip.vertical ? 1 : 6
            spacing: 4
            x: strip.edge === "right" ? parent.width - width - 10 : strip.vertical ? 10 : 0
            IconButton { glyph: "\uea60"; title: "New tab"; action: "new_tab" }
            IconButton { visible: tools.all; glyph: "\ueb56"; title: "Split right"; action: "split_right" }
            IconButton { visible: tools.all; glyph: "\ueb57"; title: "Split down"; action: "split_down" }
            IconButton { visible: tools.all; glyph: "\uea6d"; title: "Find"; action: "search" }
            IconButton { visible: tools.all; glyph: "\ueb94"; title: "All commands"; action: "command_palette" }
            IconButton { visible: tools.all; glyph: "\ueb51"; title: "Settings"; action: "settings" }
        }
    }
    Rectangle { // what a button does, and its shortcut
        id: hint
        readonly property point at: strip.hinted ? strip.hinted.mapToItem(strip, 0, 0) : Qt.point(0, 0)
        visible: strip.hinted !== null && hintText.text !== "" && !strip.wide && !(strip.open && strip.vertical)
        readonly property real most: Math.max(40, Math.min(520, strip.win.width - 30 - (strip.vertical ? strip.width : 0))) // no wider than there is room for
        width: Math.min(hintText.implicitWidth, most) + 18; height: 26
        z: 3
        x: strip.edge === "left" ? strip.width + 6 : strip.edge === "right" ? -width - 6 : Math.max(6, Math.min(at.x, strip.width - width - 6))
        y: strip.edge === "top" ? strip.height + 4 : strip.edge === "bottom" ? -height - 4 : at.y
        color: strip.base
        border.color: strip.line
        Letters {
            id: hintText
            anchors.centerIn: parent
            width: Math.min(implicitWidth, hint.most)
            elide: Text.ElideRight
            readonly property string keys: strip.hinted && strip.hinted.action ? strip.cfg.shortcutFor(strip.hinted.action) : ""
            text: !strip.hinted ? "" : strip.hinted.tip ? strip.hinted.tip : (strip.hinted.title ?? "") + (keys ? "   " + keys : "")
        }
    }
}
