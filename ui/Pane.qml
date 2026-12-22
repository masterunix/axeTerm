// itCRT - a terminal with its trimmings. GPL-3.0-or-later.
import QtQuick
import ItCRT

FocusScope {
    id: pane
    property alias term: term
    property alias startDirectory: term.startDirectory
    property alias command: term.command
    property bool current: false  // the pane its tab remembers
    property bool alone: true
    property bool broadcasting: false
    property bool opaque: false
    signal activated()

    TerminalView {
        id: term
        focus: true
        opaque: pane.opaque
        // A pixel font is drawn at its real size, multiplied without smoothing
        // and then fitted, which is how cool-retro-term gets its texture.
        readonly property bool pixel: Config.opts.fontPixels > 0
        readonly property real zx: pixelZoom * (pixel ? Config.opts.fontWidth : 1)
        width: pixel ? Math.max(1, Math.floor(pane.width / zx)) : pane.width
        height: pixel ? Math.max(1, Math.floor(pane.height / pixelZoom)) : pane.height
        transform: Scale { xScale: term.width > 0 ? pane.width / term.width : 1; yScale: term.height > 0 ? pane.height / term.height : 1 }
        layer.enabled: pixel
        layer.smooth: true
        layer.textureSize: Qt.size(term.width * Math.floor(term.pixelZoom), term.height * Math.floor(term.pixelZoom))
        onActiveFocusChanged: if (activeFocus) pane.activated()
        onBell: if (Config.opts.visualBell) flash.restart()
    }

    Rectangle { // everything but the focused split steps back
        anchors.fill: parent
        color: Config.background
        opacity: pane.alone || pane.current || pane.broadcasting ? 0 : 1 - Config.opts.unfocusedSplitOpacity
        Behavior on opacity { NumberAnimation { duration: 120 } }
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
        visible: term.scrollSize < 1
        opacity: scrolled || area.containsMouse || area.pressed ? 1 : 0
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

    Rectangle { // where a link leads, before you follow it
        visible: term.hoveredLink !== ""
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
