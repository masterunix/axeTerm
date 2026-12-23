// axeTerm - the user's own shaders, one after the other over the finished picture.
// They are written for Shadertoy or Ghostty. GPL-3.0-or-later.
import QtQuick
import QtQuick.Window
import AxeTerm

Item {
    id: all
    required property Item picture
    required property var host // TerminalWindow
    property var pane: null    // its TerminalView
    property real ratio: 1
    property var ready: []
    readonly property string wanted: all.host.cfg.opts.customShader
    onWantedChanged: compile()
    Component.onCompleted: compile()
    function compile() {
        const l = []
        for (const f of wanted.split(",").map(s => s.trim()).filter(s => s)) {
            const made = App.compileShader(f)
            if (made) l.push("file://" + made)
            else host.say(App.shaderError())
        }
        ready = l
    }

    property real time: 0
    property real step: 0
    property int frame: 0
    property real epoch: Date.now()
    property real cursorMoved: 0
    property vector4d cursor: Qt.vector4d(0, 0, 1, 1)
    property vector4d before: Qt.vector4d(0, 0, 1, 1)
    function look() { // where the cursor is, in pixels: its left and lower edge, as Ghostty has it
        if (!pane) return
        const c = pane.cursorRect, sx = pane.parent.width / pane.width, sy = pane.parent.height / pane.height, at = pane.mapToItem(picture, c.x, c.y)
        const now = Qt.vector4d(at.x * ratio, (at.y + c.height * sy) * ratio, c.width * sx * ratio, c.height * sy * ratio)
        if (now.fuzzyEquals(cursor)) return
        before = cursor
        cursor = now
        cursorMoved = time
    }
    Timer {
        interval: 1000 / Math.max(5, Math.min(120, all.host.cfg.opts.effectsFps))
        repeat: true
        running: all.ready.length > 0 && all.visible && all.host.cfg.opts.customShaderAnimation && all.Window.active
        onTriggered: {
            const t = (Date.now() - all.epoch) / 1000
            all.step = t - all.time
            all.time = t
            ++all.frame
            all.look()
        }
    }
    Repeater {
        id: chain
        model: all.ready
        Item {
            id: one
            required property string modelData
            required property int index
            anchors.fill: parent
            ShaderEffectSource {
                id: input
                anchors.fill: parent
                sourceItem: one.index === 0 ? all.picture : chain.itemAt(one.index - 1)?.result ?? null
                hideSource: true
                visible: false
            }
            readonly property Item result: effect
            ShaderEffect {
                id: effect
                anchors.fill: parent
                property var iChannel0: input
                property real iTime: all.time
                property real iTimeDelta: all.step
                property real iFrameRate: all.host.cfg.opts.effectsFps
                property int iFrame: all.frame
                property vector3d iResolution: Qt.vector3d(width * all.ratio, height * all.ratio, 1)
                property vector4d iMouse: Qt.vector4d(0, 0, 0, 0)
                property vector4d iDate: { const d = new Date(all.epoch); return Qt.vector4d(d.getFullYear(), d.getMonth(), d.getDate(), d.getHours() * 3600 + d.getMinutes() * 60 + d.getSeconds() + all.time) }
                property real iTimeCursorChange: all.cursorMoved
                property real iTimeFocus: 0
                property int iFocus: all.Window.active ? 1 : 0
                property int iCursorVisible: 1
                property int iCurrentCursorStyle: ["block", "", "bar", "underline"].indexOf(all.host.cfg.opts.cursorStyle)
                property int iPreviousCursorStyle: iCurrentCursorStyle
                property vector4d iCurrentCursor: all.cursor
                property vector4d iPreviousCursor: all.before
                readonly property color cursorInk: { all.host.cfg.background; const c = all.host.cfg.colorOption("cursor-color"); return c.valid ? c : all.host.cfg.foreground }
                property vector4d iCurrentCursorColor: Qt.vector4d(cursorInk.r, cursorInk.g, cursorInk.b, 1)
                property vector4d iPreviousCursorColor: iCurrentCursorColor
                property vector3d iCursorColor: Qt.vector3d(cursorInk.r, cursorInk.g, cursorInk.b)
                property vector3d iBackgroundColor: Qt.vector3d(all.host.cfg.background.r, all.host.cfg.background.g, all.host.cfg.background.b)
                property vector3d iForegroundColor: Qt.vector3d(all.host.cfg.foreground.r, all.host.cfg.foreground.g, all.host.cfg.foreground.b)
                fragmentShader: one.modelData
            }
        }
    }
}
