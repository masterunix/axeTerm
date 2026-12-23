// axeTerm - a terminal with its trimmings. GPL-3.0-or-later.
import QtQuick
import QtQuick.Effects
import QtQuick.Window
import AxeTerm

FocusScope {
    id: pane
    property alias term: term
    property alias startDirectory: term.startDirectory
    property alias command: term.command
    property bool current: false  // the pane its tab remembers
    property bool alone: true
    property bool broadcasting: false
    property bool opaque: false
    property bool soft: false
    property real res: 1
    property real ratio: 1
    signal activated()
    property bool alertWhenDone: false
    readonly property bool lit: Config.opts.backgroundImage !== ""

    // {title} {folder} {path} {process} {host} {user} {size}
    readonly property var rules: { Config.opts.look; pane.revision; return Config.rulesFor(term.cwd, term.process, term.title) }
    property int revision: 0
    Connections { target: Config; function onChanged() { ++pane.revision } }
    readonly property string badgeText: term.givenBadge || (rules.badge ?? Config.opts.badge)
    function fill(text) {
        const v = { title: term.title, folder: term.folder, path: term.cwd, process: term.process,
                    host: App.hostName(), user: App.userName(), size: term.gridSize.width + "×" + term.gridSize.height,
                    agent: term.agent.state ?? "", task: term.agent.task ?? "" }
        return text.replace(/\{(\w+)\}/g, (all, k) => k in v ? v[k] : all)
    }

    Loader { // a picture behind the text
        anchors.fill: parent
        active: pane.lit
        sourceComponent: Rectangle {
            color: Qt.alpha(Config.background, pane.opaque ? 1 : Config.opts.backgroundOpacity)
            clip: true
            Image {
                id: picture
                readonly property string fit: Config.opts.backgroundImageFit
                readonly property string path: Config.opts.backgroundImage
                anchors.fill: parent
                asynchronous: true
                source: path === "" ? "" : "file://" + (path.startsWith("~/") ? App.homePath() + path.slice(1) : path).split("/").map(encodeURIComponent).join("/")
                fillMode: fit === "cover" ? Image.PreserveAspectCrop : fit === "contain" ? Image.PreserveAspectFit
                    : fit === "tile" ? Image.Tile : fit === "center" ? Image.Pad : Image.Stretch
                opacity: Config.opts.backgroundImageOpacity
                // On a single-color screen the picture has that color too.
                layer.enabled: Config.tinted && Config.opts.phosphor > 0
                layer.effect: MultiEffect { colorization: Config.opts.phosphor; colorizationColor: Config.foreground }
            }
        }
    }
    HoverHandler {
        enabled: Config.opts.focusFollowsMouse
        onHoveredChanged: if (hovered && pane.Window.active && !pane.current && pane.Window.activeFocusItem instanceof TerminalView) pane.forceActiveFocus()
    }

    TerminalView {
        id: term
        focus: true
        Accessible.role: Accessible.Terminal
        Accessible.name: title
        opaque: pane.opaque
        bare: pane.lit
        soft: pane.soft
        displayScale: pane.ratio
        // A pixel font is drawn at its real size, multiplied without smoothing
        // and then fitted, which is how cool-retro-term gets its texture.
        // The original draws text at 100 % whatever the display says.
        readonly property bool pixel: Config.opts.fontPixels > 0
        readonly property bool enlarged: pixel || (pane.soft && pane.res !== 1)
        readonly property real zx: pixelZoom * (pixel ? Config.opts.fontWidth : 1)
        width: enlarged ? Math.max(1, Math.floor(pane.width / zx)) : pane.width
        height: enlarged ? Math.max(1, Math.floor(pane.height / pixelZoom)) : pane.height
        transform: Scale { xScale: term.width > 0 ? pane.width / term.width : 1; yScale: term.height > 0 ? pane.height / term.height : 1 }
        layer.enabled: enlarged
        layer.smooth: true
        layer.textureSize: Qt.size(term.width * Math.floor(term.pixelZoom), term.height * Math.floor(term.pixelZoom))
        onActiveFocusChanged: if (activeFocus) pane.activated()
        onBell: if (Config.opts.visualBell) flash.restart()
    }

    Rectangle { // everything but the focused split steps back
        anchors.fill: parent
        readonly property color own: { Config.opts.unfocusedSplitFill; return Config.colorOption("unfocused-split-fill") }
        color: own.valid ? own : Config.background
        opacity: pane.alone || pane.current || pane.broadcasting ? 0 : 1 - Config.opts.unfocusedSplitOpacity
        Behavior on opacity { NumberAnimation { duration: 120 } }
    }
    Rectangle { // a rule colors the whole pane, so that production looks like production
        anchors.fill: parent
        visible: pane.rules.tint !== undefined
        color: pane.rules.tint ?? "transparent"
        opacity: 0.09
    }
    Rectangle { // which split has the keyboard
        visible: Config.opts.activePaneBorder && !pane.alone && pane.current
        anchors.fill: parent
        color: "transparent"
        border { width: 1; color: Config.accent }
    }
    Text { // iTerm2's badge
        visible: text !== ""
        anchors { top: parent.top; right: parent.right; topMargin: 14; rightMargin: 24 }
        width: Math.min(implicitWidth, parent.width * 0.6)
        horizontalAlignment: Text.AlignRight
        elide: Text.ElideRight
        text: pane.badgeText === "" ? "" : pane.fill(pane.badgeText)
        textFormat: Text.PlainText
        readonly property color own: { Config.opts.badgeColor; return Config.colorOption("badge-color") }
        color: own.valid ? own : Config.foreground
        opacity: Config.opts.badgeOpacity
        font { family: Config.opts.fontFamily; pixelSize: Math.max(12, pane.height * Config.opts.badgeSize); bold: true }
    }
    Rectangle {
        id: bellLight
        anchors.fill: parent
        color: Config.foreground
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
        color: term.progressError ? "#ff5c5c" : Config.accent
        Behavior on width { NumberAnimation { duration: 150 } }
        SequentialAnimation on x {
            running: term.progress > 100
            loops: Animation.Infinite
            NumberAnimation { from: 0; to: pane.width * 0.75; duration: 900; easing.type: Easing.InOutSine }
            NumberAnimation { from: pane.width * 0.75; to: 0; duration: 900; easing.type: Easing.InOutSine }
            onStopped: parent.x = 0
        }
    }

    Item { // scrollbar
        id: bar
        readonly property bool scrolled: term.scrollPosition + term.scrollSize < 0.9999
        width: 12
        anchors { top: parent.top; bottom: parent.bottom; right: parent.right; margins: 2 }
        visible: term.scrollSize < 1 && Config.opts.scrollbar !== "never"
        opacity: Config.opts.scrollbar === "always" || scrolled || area.containsMouse || area.pressed ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
        Rectangle {
            id: thumb
            anchors.right: parent.right
            width: area.containsMouse || area.pressed ? 8 : 4
            radius: width / 2
            height: Math.max(28, bar.height * term.scrollSize)
            y: (bar.height - height) * (term.scrollSize < 1 ? term.scrollPosition / (1 - term.scrollSize) : 0)
            color: Config.foreground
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
    }

    Rectangle { // text being composed by an input method
        visible: term.preedit !== ""
        x: term.cursorRect.x * term.zx; y: term.cursorRect.y * term.pixelZoom
        width: pre.implicitWidth; height: term.cursorRect.height * term.pixelZoom
        color: Config.background
        Text {
            id: pre
            text: term.preedit
            color: Config.foreground
            font.family: Config.opts.fontFamily
            font.pixelSize: term.cursorRect.height * term.pixelZoom * 0.72
            font.underline: true
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    Rectangle { // columns × rows while the size changes
        id: sizeNote
        property size seen: Qt.size(0, 0)
        property bool settled: false // the first size is not news
        anchors.centerIn: parent
        visible: false
        width: sizeText.implicitWidth + 24; height: sizeText.implicitHeight + 12
        color: Config.background
        border { width: 1; color: Config.foreground }
        Text { id: sizeText; anchors.centerIn: parent; text: term.gridSize.width + " × " + term.gridSize.height; color: Config.foreground; font { family: Config.opts.fontFamily; pixelSize: 14 } }
        Timer { id: sizeTimer; interval: 750; onTriggered: sizeNote.visible = false }
        Timer { interval: 800; running: true; onTriggered: sizeNote.settled = true }
        Connections {
            target: term
            function onGridChanged() {
                const s = term.gridSize, how = Config.opts.resizeOverlay
                if (s === sizeNote.seen) return
                sizeNote.seen = s
                if (how === "never" || (how === "after-first" && !sizeNote.settled) || !pane.visible) return
                sizeNote.visible = true
                sizeTimer.restart()
            }
        }
    }
    Text { // what is unusual about this pane
        visible: text !== ""
        anchors { right: parent.right; bottom: parent.bottom; margins: 8 }
        text: [term.copyMode ? "copy mode: move, v selects, y copies, Esc ends" : "", term.readOnly ? "read-only" : "", term.logging ? "● log" : "", pane.alertWhenDone ? "alert when done" : ""].filter(s => s).join("  ")
        color: Config.accent
        font { family: Config.opts.fontFamily; pixelSize: 12 }
    }

    Rectangle { // where a link leads, before you follow it
        visible: term.hoveredLink !== "" && Config.opts.linkPreviews
        anchors { left: parent.left; bottom: parent.bottom; margins: 6 }
        width: Math.min(parent.width - 12, linkText.implicitWidth + 16)
        height: linkText.implicitHeight + 8
        radius: 4
        color: Qt.tint(Config.background, Qt.alpha(Config.foreground, 0.12))
        Text {
            id: linkText
            anchors.centerIn: parent
            width: Math.min(implicitWidth, pane.width - 28)
            text: term.hoveredLink
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            color: Config.foreground
            font { family: Config.opts.fontFamily; pixelSize: 12 }
        }
    }
}
