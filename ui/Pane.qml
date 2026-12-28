// axeTerm - a terminal with its trimmings. GPL-3.0-or-later.
import QtQuick
import QtQuick.Effects
import QtQuick.Window
import AxeTerm

FocusScope {
    id: pane
    Component.onDestruction: term.leaveTmux()
    property alias term: term
    property alias startDirectory: term.startDirectory
    property alias command: term.command
    property alias profile: term.profile
    property alias paneId: term.paneId
    property alias tmuxPane: term.tmuxPane
    property alias tmux: term.tmux
    property alias fixedGrid: term.fixedGrid
    property string url: ""       // shows this page instead of a terminal
    readonly property alias browser: web.item
    property bool current: false  // the pane its tab remembers
    property bool alone: true
    property bool broadcasting: false
    property bool opaque: false
    property bool soft: false
    property real res: 1
    property real ratio: 1
    signal activated()
    readonly property var cfg: term.config || Config // that of its profile
    onRulesChanged: term.ruleProfile = rules.profile ?? ""
    property bool untitled: false  // it has a frame with a title of its own, or tmux counts its lines
    readonly property int head: cfg.opts.paneTitles && !alone && !untitled ? 20 : 0
    readonly property int foot: cfg.opts.statusBar && cfg.opts.statusBarPanes && !alone && !untitled ? 24 : 0
    readonly property real room: Math.max(1, height - head - foot)
    property alias alertWhenDone: term.alertWhenDone
    property bool hears: false     // typing goes to all that do
    function findCursor() { ring.restart() }
    readonly property bool lit: pane.cfg.opts.backgroundImage !== ""

    // {title} {folder} {path} {process} {host} {user} {size}
    readonly property var rules: { pane.revision; return Config.rulesFor(term.cwd, term.process, term.title, term.sshHost) }
    property int revision: 0
    Connections { target: Config; function onChanged() { ++pane.revision } }
    readonly property string badgeText: term.givenBadge || (rules.badge ?? pane.cfg.opts.badge)
    function fill(text) {
        const v = { title: term.title, folder: term.folder, path: term.cwd, process: term.process,
                    host: term.sshHost || App.hostName(), user: App.userName(), size: term.gridSize.width + "×" + term.gridSize.height,
                    agent: term.agent.state ?? "", task: term.agent.task ?? "" }
        return text.replace(/\{(\w+)\}/g, (all, k) => k in v ? v[k] : all)
    }

    Loader { // a picture behind the text
        anchors.fill: parent
        active: pane.lit
        sourceComponent: Rectangle {
            color: Qt.alpha(pane.cfg.background, pane.opaque ? 1 : pane.cfg.opts.backgroundOpacity)
            clip: true
            Image {
                id: picture
                readonly property string fit: pane.cfg.opts.backgroundImageFit
                readonly property var all: App.pictures(pane.cfg.opts.backgroundImage)
                property int turn: 0
                readonly property string path: all.length ? all[turn % all.length] : ""
                Timer {
                    readonly property int every: Math.max(5, pane.cfg.opts.backgroundImageInterval) * 1000
                    interval: every; repeat: true; running: picture.all.length > 1 && pane.visible
                    triggeredOnStart: true
                    onTriggered: picture.turn = Math.floor(Date.now() / every) // the same one in every pane
                }
                anchors.fill: parent
                asynchronous: true
                source: path === "" ? "" : "file://" + (path.startsWith("~/") ? App.homePath() + path.slice(1) : path).split("/").map(encodeURIComponent).join("/")
                fillMode: fit === "cover" ? Image.PreserveAspectCrop : fit === "contain" ? Image.PreserveAspectFit
                    : fit === "tile" ? Image.Tile : fit === "center" ? Image.Pad : Image.Stretch
                opacity: pane.cfg.opts.backgroundImageOpacity
                readonly property bool toned: pane.cfg.tinted && pane.cfg.opts.phosphor > 0
                visible: !toned
            }
            MultiEffect { // On a single-color screen the picture has that color too. No layer: Qt draws none of a hidden tab, not even for the overview
                anchors.fill: parent
                visible: picture.toned
                source: picture
                opacity: picture.opacity
                colorization: pane.cfg.opts.phosphor; colorizationColor: pane.cfg.foreground
            }
        }
    }
    HoverHandler {
        enabled: pane.cfg.opts.focusFollowsMouse
        onHoveredChanged: if (hovered && pane.Window.active && !pane.current && pane.Window.activeFocusItem instanceof TerminalView) pane.forceActiveFocus()
    }

    TerminalView {
        id: term
        focus: pane.url === ""
        Accessible.role: Accessible.Terminal
        Accessible.name: title
        opaque: pane.opaque
        bare: pane.lit
        soft: pane.soft
        displayScale: pane.ratio
        // A pixel font is drawn at its real size, multiplied without smoothing
        // and then fitted, which is how cool-retro-term gets its texture.
        // The original draws text at 100 % whatever the display says.
        readonly property bool pixel: pane.cfg.opts.fontPixels > 0
        readonly property bool enlarged: pixel || (pane.soft && pane.res !== 1)
        readonly property real zx: pixelZoom * (pixel ? pane.cfg.opts.fontWidth : 1)
        width: enlarged ? Math.max(1, Math.floor(pane.width / zx)) : pane.width
        y: pane.head
        height: enlarged ? Math.max(1, Math.floor(pane.room / pixelZoom)) : pane.room
        transform: Scale { xScale: term.width > 0 ? pane.width / term.width : 1; yScale: term.height > 0 ? pane.room / term.height : 1 }
        layer.enabled: enlarged && visible // Qt draws no layer of a hidden tab, not even for the overview
        layer.smooth: true
        layer.textureSize: Qt.size(term.width * Math.floor(term.pixelZoom), term.height * Math.floor(term.pixelZoom))
        onActiveFocusChanged: if (activeFocus) pane.activated()
        onBell: if (pane.cfg.opts.visualBell) flash.restart()
    }

    Rectangle { // everything but the focused split steps back
        anchors.fill: parent
        readonly property color own: { pane.cfg.opts.unfocusedSplitFill; return pane.cfg.colorOption("unfocused-split-fill") }
        color: own.valid ? own : pane.cfg.background
        opacity: pane.alone || pane.current || pane.broadcasting ? 0 : 1 - pane.cfg.opts.unfocusedSplitOpacity
        Behavior on opacity { NumberAnimation { duration: 120 } }
    }
    Rectangle { // a rule colors the whole pane, so that production looks like production
        anchors.fill: parent
        visible: pane.rules.tint !== undefined
        color: pane.rules.tint ?? "transparent"
        opacity: 0.09
    }
    Rectangle { // which split has the keyboard
        visible: pane.cfg.opts.activePaneBorder && !pane.alone && pane.current
        anchors.fill: parent
        color: "transparent"
        border { width: 1; color: pane.cfg.accent }
    }
    Text { // iTerm2's badge
        visible: text !== ""
        anchors { top: parent.top; right: parent.right; topMargin: 14; rightMargin: 24 }
        width: Math.min(implicitWidth, parent.width * 0.6)
        horizontalAlignment: Text.AlignRight
        elide: Text.ElideRight
        text: pane.badgeText === "" ? "" : pane.fill(pane.badgeText)
        textFormat: Text.PlainText
        readonly property color own: { pane.cfg.opts.badgeColor; return pane.cfg.colorOption("badge-color") }
        color: own.valid ? own : pane.cfg.foreground
        opacity: pane.cfg.opts.badgeOpacity
        font { family: pane.cfg.opts.fontFamily; pixelSize: Math.max(12, pane.height * pane.cfg.opts.badgeSize); bold: true }
    }
    Rectangle {
        id: bellLight
        anchors.fill: parent
        color: pane.cfg.foreground
        opacity: 0
        SequentialAnimation {
            id: flash
            NumberAnimation { target: bellLight; property: "opacity"; to: 0.12; duration: 40 }
            NumberAnimation { target: bellLight; property: "opacity"; to: 0; duration: 180 }
        }
    }
    Rectangle { // OSC 9;4 progress
        visible: term.progress >= 0
        height: 2
        width: term.progress > 100 ? parent.width * 0.25 : parent.width * term.progress / 100
        color: term.progressError ? "#ff5c5c" : pane.cfg.accent
        Behavior on width { NumberAnimation { duration: 150 } }
        SequentialAnimation on x {
            running: term.progress > 100
            loops: Animation.Infinite
            NumberAnimation { from: 0; to: pane.width * 0.75; duration: 900; easing.type: Easing.InOutSine }
            NumberAnimation { from: pane.width * 0.75; to: 0; duration: 900; easing.type: Easing.InOutSine }
            onStopped: parent.x = 0
        }
    }

    Rectangle { // title of a split
        visible: pane.head > 0
        width: parent.width; height: pane.head
        color: pane.current ? Qt.tint(pane.cfg.background, Qt.alpha(pane.cfg.foreground, 0.22)) : pane.cfg.background
        Text {
            x: 8; width: parent.width - 16; anchors.verticalCenter: parent.verticalCenter
            text: term.title; textFormat: Text.PlainText; elide: Text.ElideMiddle
            color: pane.cfg.foreground; opacity: pane.current ? 1 : 0.6
            font { family: pane.cfg.opts.fontFamily; pixelSize: 12 }
        }
        Rectangle { y: parent.height - 1; width: parent.width; height: 1; color: pane.cfg.foreground; opacity: 0.3 }
        MouseArea { anchors.fill: parent; onClicked: pane.forceActiveFocus() }
    }
    Rectangle { // the command whose output this is
        visible: term.stickyCommand !== "" && term.scrollPosition + term.scrollSize < 0.9999
        y: pane.head
        width: parent.width; height: 22
        color: Qt.tint(pane.cfg.background, Qt.alpha(pane.cfg.foreground, 0.12))
        Text {
            x: 10; width: parent.width - 30; anchors.verticalCenter: parent.verticalCenter
            text: "> " + term.stickyCommand; textFormat: Text.PlainText; elide: Text.ElideRight
            color: pane.cfg.foreground
            font { family: pane.cfg.opts.fontFamily; pixelSize: 12 }
        }
        Rectangle { y: parent.height - 1; width: parent.width; height: 1; color: pane.cfg.foreground; opacity: 0.35 }
        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: term.showSticky() }
    }

    Text { // how an earlier command went on
        visible: term.suggestion !== "" && term.activeFocus
        property rect at // of the cursor, when it was looked up
        id: ghost
        x: at.x * term.zx; y: term.y + at.y * term.pixelZoom
        width: Math.max(0, parent.width - x - 6); height: at.height * term.pixelZoom
        text: term.suggestion; textFormat: Text.PlainText; elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        color: pane.cfg.foreground; opacity: 0.4
        font { family: pane.cfg.opts.fontFamily; pixelSize: Math.max(6, pane.cfg.fontPixels * (term.fontSize / Math.max(1, pane.cfg.opts.fontSize))); letterSpacing: term.cellSize.width * term.zx - suggestionWidth.advanceWidth / 10 }
    }
    TextMetrics { id: suggestionWidth; text: "0000000000"; font { family: pane.cfg.opts.fontFamily; pixelSize: Math.max(6, pane.cfg.fontPixels * (term.fontSize / Math.max(1, pane.cfg.opts.fontSize))) } }
    property var suggest: null     // the window knows what was run: typed text -> the whole command
    Connections {
        target: pane.cfg.opts.suggestCommands && term.activeFocus && pane.suggest ? term : null
        function onPainted() { suggesting.restart() }
    }
    Timer {
        id: suggesting
        interval: 25
        onTriggered: {
            const typed = term.typedNow(), all = typed.trim().length > 1 && !typed.includes("\n") ? pane.suggest(typed) : ""
            const rest = all ? all.slice(typed.length) : ""
            ghost.at = term.cursorRect
            if (rest !== term.suggestion) { term.suggestion = rest; term.painted() }
        }
    }
    Row { // what can be done with a command
        id: buttons
        property int row: -1
        readonly property int under: term.commandUnderMouse
        onUnderChanged: { if (under >= 0) { row = under; leaving.stop() } else leaving.restart() }
        Timer { id: leaving; interval: 160; onTriggered: if (!onButtons.hovered) buttons.row = -1 }
        HoverHandler { id: onButtons; onHoveredChanged: if (!hovered) leaving.restart() }
        Connections { target: term; function onScrollChanged() { buttons.row = -1 } }
        visible: row >= 0
        anchors { right: parent.right; rightMargin: 16 }
        y: term.y + (term.rowTop(row) + term.cellSize.height / 2) * term.pixelZoom - height / 2
        spacing: 2
        Repeater {
            model: [["copy", "Copy the command"], ["output", "Copy its output"], ["fold", "Fold its output"], ["again", "Type it again"]]
            Rectangle {
                id: one
                required property var modelData
                width: words.implicitWidth + 12; height: Math.max(16, words.implicitHeight + 4)
                color: press.containsMouse ? pane.cfg.foreground : pane.cfg.background
                border { width: 1; color: Qt.alpha(pane.cfg.foreground, 0.4) }
                Text { id: words; anchors.centerIn: parent; text: one.modelData[0]; color: press.containsMouse ? pane.cfg.background : pane.cfg.foreground; font { family: pane.cfg.opts.fontFamily; pixelSize: 11 } }
                MouseArea { id: press; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: { const r = buttons.row; buttons.row = -1; pane.commandAction(one.modelData[0], r); term.forceActiveFocus() } }
            }
        }
    }
    signal commandAction(string what, int row)
    Item { // scrollbar
        id: bar
        readonly property bool scrolled: term.scrollPosition + term.scrollSize < 0.9999
        width: 12
        anchors { top: parent.top; bottom: parent.bottom; right: parent.right; margins: 2 }
        visible: term.scrollSize < 1 && pane.cfg.opts.scrollbar !== "never"
        opacity: pane.cfg.opts.scrollbar === "always" || scrolled || area.containsMouse || area.pressed ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
        Rectangle {
            id: thumb
            anchors.right: parent.right
            width: area.containsMouse || area.pressed ? 8 : 4
            radius: width / 2
            height: Math.max(28, bar.height * term.scrollSize)
            y: (bar.height - height) * (term.scrollSize < 1 ? term.scrollPosition / (1 - term.scrollSize) : 0)
            color: pane.cfg.foreground
            opacity: area.pressed ? 0.7 : 0.4
            Behavior on width { NumberAnimation { duration: 100 } }
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.ArrowCursor
            property real grab: 0
            function go(y) {
                const f = (y - grab) / Math.max(1, bar.height - thumb.height)
                term.scrollTo(Math.max(0, Math.min(1, f)) * (1 - term.scrollSize))
            }
            onPressed: m => { grab = m.y >= thumb.y && m.y <= thumb.y + thumb.height ? m.y - thumb.y : thumb.height / 2; go(m.y) }
            onPositionChanged: m => { if (pressed) go(m.y) }
        }
        Rectangle { // what one is passing by
            id: moment
            readonly property string said: { term.scrollPosition; return area.pressed ? term.momentInView() : "" }
            visible: said !== ""
            anchors { right: parent.right; rightMargin: 16 }
            y: Math.max(0, Math.min(bar.height - height, thumb.y + thumb.height / 2 - height / 2))
            width: momentText.implicitWidth + 16; height: momentText.implicitHeight + 8
            color: pane.cfg.background
            border { width: 1; color: Qt.alpha(pane.cfg.foreground, 0.5) }
            Text { id: momentText; anchors.centerIn: parent; text: moment.said; textFormat: Text.PlainText; color: pane.cfg.foreground; font { family: pane.cfg.opts.fontFamily; pixelSize: 12 } }
        }
    }

    Rectangle { // on its way behind a cursor that jumped
        id: trail
        property rect from
        property rect to
        property real way: 1 // both ends move, the front one first
        readonly property real front: Math.min(1, way * 2)
        readonly property real back: Math.max(0, way * 2 - 1)
        readonly property real fx: from.x + (to.x - from.x) * front
        readonly property real bx: from.x + (to.x - from.x) * back
        readonly property real fy: from.y + (to.y - from.y) * front
        readonly property real by: from.y + (to.y - from.y) * back
        visible: way < 1
        x: Math.min(fx, bx) * term.zx; y: term.y + Math.min(fy, by) * term.pixelZoom
        width: (Math.abs(fx - bx) + to.width) * term.zx; height: (Math.abs(fy - by) + to.height) * term.pixelZoom
        color: pane.cfg.foreground
        opacity: 0.3 * (1 - way)
        onWayChanged: term.painted() // for effects that only look when something changes
        NumberAnimation { id: trailing; target: trail; property: "way"; from: 0; to: 1; duration: 160; easing.type: Easing.OutCubic }
        Connections { target: term; function onCursorJumped(from, to) { trail.from = from; trail.to = to; trailing.restart() } }
    }
    Rectangle { // where the cursor is
        id: target
        readonly property real cx: (term.cursorRect.x + term.cursorRect.width / 2) * term.zx
        readonly property real cy: term.y + (term.cursorRect.y + term.cursorRect.height / 2) * term.pixelZoom
        property real far: 0
        visible: ring.running
        width: 30 + far * Math.max(pane.width, pane.height); height: width; radius: width / 2
        x: cx - width / 2; y: cy - height / 2
        color: "transparent"
        border { width: 3; color: pane.cfg.accent }
        SequentialAnimation {
            id: ring
            NumberAnimation { target: target; property: "far"; from: 1; to: 0; duration: 450; easing.type: Easing.OutCubic }
            PauseAnimation { duration: 500 }
        }
    }
    Rectangle { // text being composed by an input method
        visible: term.preedit !== ""
        x: term.cursorRect.x * term.zx; y: term.y + term.cursorRect.y * term.pixelZoom
        width: pre.implicitWidth; height: term.cursorRect.height * term.pixelZoom
        color: pane.cfg.background
        Text {
            id: pre
            textFormat: Text.PlainText; text: term.preedit
            color: pane.cfg.foreground
            font.family: pane.cfg.opts.fontFamily
            font.pixelSize: term.cursorRect.height * term.pixelZoom * 0.72
            font.underline: true
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    Loader {
        active: pane.foot > 0
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        sourceComponent: Component { StatusBar { width: parent ? parent.width : 0; pane: footOf } }
    }
    readonly property var footOf: pane
    Rectangle { // columns × rows while the size changes
        id: sizeNote
        property size seen: Qt.size(0, 0)
        property bool settled: false // the first size is not news
        readonly property var place: pane.cfg.opts.resizeOverlayPosition.split("-")
        x: place.includes("left") ? 16 : place.includes("right") ? parent.width - width - 16 : (parent.width - width) / 2
        y: place[0] === "top" ? pane.head + 16 : place[0] === "bottom" ? parent.height - height - 16 : (parent.height - height) / 2
        visible: false
        width: sizeText.implicitWidth + 24; height: sizeText.implicitHeight + 12
        color: pane.cfg.background
        border { width: 1; color: pane.cfg.foreground }
        Text { id: sizeText; anchors.centerIn: parent; text: term.gridSize.width + " × " + term.gridSize.height; color: pane.cfg.foreground; font { family: pane.cfg.opts.fontFamily; pixelSize: 14 } }
        Timer { id: sizeTimer; interval: Math.max(50, pane.cfg.opts.resizeOverlayDuration); onTriggered: sizeNote.visible = false }
        Timer { interval: 800; running: true; onTriggered: sizeNote.settled = true }
        Connections {
            target: term
            function onGridChanged() {
                const s = term.gridSize, how = pane.cfg.opts.resizeOverlay
                if (s === sizeNote.seen) return
                sizeNote.seen = s
                if (how === "never" || (how === "after-first" && !sizeNote.settled) || !pane.visible) return
                sizeNote.visible = true
                sizeTimer.restart()
            }
        }
    }
    readonly property rect sheet: web.item ? Qt.rect(web.x, web.y + web.item.view.y, web.item.view.width, web.item.view.height) : Qt.rect(0, 0, 0, 0) // where a web page is
    Loader {
        id: web
        anchors.fill: parent
        property bool due: false // the first one takes seconds to load: say so before
        active: pane.url !== "" && due
        focus: active
        onLoaded: item.pane = pane
        source: active ? "BrowserView.qml" : ""
        onStatusChanged: if (status === Loader.Error) { App.openOutside(pane.url); pane.noBrowser() }
    }
    Text {
        visible: pane.url !== "" && web.status !== Loader.Ready
        anchors.centerIn: parent
        text: "Starting the browser…"
        color: pane.cfg.foreground
        font { family: pane.cfg.opts.fontFamily; pixelSize: 13 }
    }
    Timer { interval: 120; running: pane.url !== ""; onTriggered: web.due = true }
    signal noBrowser()
    Rectangle { // what is unusual about this pane
        visible: unusual.text !== ""
        anchors { right: parent.right; bottom: parent.bottom; margins: 6 }
        width: Math.min(parent.width - 12, unusual.implicitWidth + 12)
        height: unusual.implicitHeight + 6
        radius: 4
        color: Qt.tint(pane.cfg.background, Qt.alpha(pane.cfg.foreground, 0.12)) // there may be text behind it
        Text {
            id: unusual
            anchors.centerIn: parent
            width: Math.min(implicitWidth, pane.width - 24)
            elide: Text.ElideRight
            text: [term.copyMode ? "copy mode: move, v selects, y copies, Esc ends" : "", term.readOnly ? "read-only" : "", term.logging ? "● log" : "", term.coprocess ? "coprocess" : "", pane.hears ? "hears typing" : "", pane.alertWhenDone ? "alert when done" : ""].filter(s => s).join("  ")
            color: pane.cfg.accent
            font { family: pane.cfg.opts.fontFamily; pixelSize: 12 }
        }
    }

    Rectangle { // where a link leads, before you follow it
        visible: term.hoveredLink !== "" && pane.cfg.opts.linkPreviews
        anchors { left: parent.left; bottom: parent.bottom; margins: 6 }
        width: Math.min(parent.width - 12, linkText.implicitWidth + 16)
        height: linkText.implicitHeight + 8
        radius: 4
        color: Qt.tint(pane.cfg.background, Qt.alpha(pane.cfg.foreground, 0.12))
        Text {
            id: linkText
            anchors.centerIn: parent
            width: Math.min(implicitWidth, pane.width - 28)
            text: term.hoveredLink
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            color: pane.cfg.foreground
            font { family: pane.cfg.opts.fontFamily; pixelSize: 12 }
        }
    }
}
