// itCRT - screen effects over the whole window content. GPL-3.0-or-later.
import QtQuick
import QtQuick.Window
import ItCRT

Item {
    id: fx
    required property Item content
    readonly property var o: Config.opts
    readonly property bool on: o.effects && (o.bloom > 0 || o.persistence > 0 || o.scanlines > 0 || o.noise > 0
                                             || o.glowLine > 0 || o.flicker > 0 || o.rgbShift > 0 || o.vignette > 0)
    // Only these need frames while nothing happens in the terminal.
    readonly property bool restless: on && Window.active && (o.noise > 0 || o.glowLine > 0 || o.flicker > 0)
    property real time: 0
    property real fade: 0

    function poke() { if (on && o.persistence > 0) fade = 1 }

    Timer {
        interval: 1000 / Math.max(5, Math.min(120, fx.o.effectsFps))
        repeat: true
        running: fx.visible && (fx.restless || fx.fade > 0)
        onTriggered: {
            fx.time = (fx.time + interval / 1000) % 1000
            if (fx.fade > 0) {
                fx.fade = Math.max(0, fx.fade - interval / 1000 / (0.4 + fx.o.persistence * 2.5))
                if (stack.item) stack.item.step()
            }
        }
    }

    Loader {
        id: stack
        anchors.fill: parent
        active: fx.on
        sourceComponent: Item {
            id: root
            function step() { trailSource.scheduleUpdate() }

            ShaderEffectSource {
                id: raw
                anchors.fill: parent
                sourceItem: fx.content
                hideSource: true
                visible: false
                smooth: true
            }

            // Bloom: halve, then blur at a quarter and again at an eighth. Every
            // step reads neighbouring texels, so no grid shows through.
            component Pass: ShaderEffect {
                id: pass
                property var source
                property vector2d texelStep
                property real scaleDown: 4
                property alias output: grab
                width: Math.max(1, Math.ceil(root.width / scaleDown))
                height: Math.max(1, Math.ceil(root.height / scaleDown))
                blending: false
                vertexShader: "qrc:/itcrt/shaders/screen.vert.qsb"
                fragmentShader: "qrc:/itcrt/shaders/blur.frag.qsb"
                ShaderEffectSource {
                    id: grab
                    sourceItem: pass
                    textureSize: Qt.size(pass.width, pass.height)
                    hideSource: true
                    visible: false
                    smooth: true
                    live: fx.o.bloom > 0
                }
            }
            Pass { id: half; source: raw; scaleDown: 2; texelStep: Qt.vector2d(0.5 / width, 0.5 / height) }
            Pass { id: h1; source: half.output; texelStep: Qt.vector2d(1 / width, 0) }
            Pass { id: v1; source: h1.output; texelStep: Qt.vector2d(0, 1 / height) }
            Pass { id: h2; source: v1.output; scaleDown: 8; texelStep: Qt.vector2d(1 / width, 0) }
            Pass { id: v2; source: h2.output; scaleDown: 8; texelStep: Qt.vector2d(0, 1 / height) }

            ShaderEffect {
                id: persist
                anchors.fill: parent
                blending: false
                property var source: raw
                property var previous: trailSource
                property real decay: Math.pow(0.05, 1 / Math.max(1, fx.o.effectsFps) / (0.08 + fx.o.persistence * 1.6))
                property real light: Config.dark ? 0 : 1
                vertexShader: "qrc:/itcrt/shaders/screen.vert.qsb"
                fragmentShader: "qrc:/itcrt/shaders/persist.frag.qsb"
            }
            ShaderEffectSource {
                id: trailSource
                anchors.fill: parent
                sourceItem: persist
                recursive: true
                live: false
                hideSource: true
                visible: false
            }

            ShaderEffect {
                anchors.fill: parent
                property var source: raw
                property var glow: v1.output
                property var halo: v2.output
                property var trail: trailSource
                property real time: fx.time
                property real bloom: fx.o.bloom * 1.5
                property real persistence: fx.fade > 0 ? fx.o.persistence : 0
                property real scanlines: fx.o.scanlines
                property real noise: fx.o.noise
                property real glowLine: fx.o.glowLine
                property real flicker: fx.o.flicker
                property real rgbShift: fx.o.rgbShift
                property real vignette: fx.o.vignette
                property real light: Config.dark ? 0 : 1
                property real scanSize: Math.max(3, Math.round(3 * Screen.devicePixelRatio))
                property vector2d pixels: Qt.vector2d(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
                property color ground: Config.background
                vertexShader: "qrc:/itcrt/shaders/screen.vert.qsb"
                fragmentShader: "qrc:/itcrt/shaders/screen.frag.qsb"
            }
        }
    }
}
