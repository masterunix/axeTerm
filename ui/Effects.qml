// itCRT - screen effects over the whole window content. GPL-3.0-or-later.
// The pipeline follows cool-retro-term's ShaderTerminal and BurnInEffect.
import QtQuick
import QtQuick.Window
import Qt5Compat.GraphicalEffects
import ItCRT

Item {
    id: fx
    required property Item content
    readonly property var o: Config.opts
    readonly property bool on: o.effects && (o.bloom > 0 || o.persistence > 0 || o.scanlines > 0 || o.noise > 0
        || o.glowLine > 0 || o.flicker > 0 || o.jitter > 0 || o.horizontalSync > 0 || o.rgbShift > 0
        || o.ambient > 0 || o.vignette > 0 || o.brightness !== 0.5)
    // Only these need frames while nothing happens in the terminal.
    readonly property bool restless: on && Window.active
        && (o.noise > 0 || o.glowLine > 0 || o.flicker > 0 || o.jitter > 0 || o.horizontalSync > 0)
    // A look on a see-through window: the picture keeps its full light and the
    // desktop shines through behind it, instead of only the background fading.
    readonly property bool glassy: on && Config.tinted && o.backgroundOpacity < 1
    property real time: 1
    property real lastUpdate: 0
    property real prevLastUpdate: 0
    readonly property real fadeSeconds: 0.16 * (1 - o.persistence) + 1.6 * o.persistence
    readonly property bool fading: on && o.persistence > 0 && time - lastUpdate < fadeSeconds

    function poke() {
        if (!on || o.persistence <= 0 || !stack.item) return
        if (!clock.running) time += 0.001
        prevLastUpdate = lastUpdate
        lastUpdate = time
        stack.item.remember()
    }

    Timer {
        id: clock
        property real then: 0
        interval: 1000 / Math.max(5, Math.min(120, fx.o.effectsFps))
        repeat: true
        running: fx.visible && (fx.restless || fx.fading)
        onRunningChanged: then = Date.now()
        onTriggered: {
            const now = Date.now()
            fx.time += Math.min(0.25, (now - then) / 1000)
            then = now
            if (fx.time > 100000) fx.time = fx.lastUpdate = fx.prevLastUpdate = 1 // stay precise
        }
    }

    Loader {
        id: stack
        anchors.fill: parent
        active: fx.on
        sourceComponent: Item {
            id: root
            function remember() { trailSource.scheduleUpdate() }

            ShaderEffectSource {
                id: raw
                anchors.fill: parent
                sourceItem: fx.content
                hideSource: true
                visible: false
                smooth: true
            }

            FastBlur {
                id: blur
                visible: fx.o.bloom > 0
                width: root.width * 0.5
                height: root.height * 0.5
                radius: Math.max(0, Math.min(100, fx.o.glowRadius))
                source: raw
                transparentBorder: true
            }
            ShaderEffectSource {
                id: glowSource
                sourceItem: blur
                live: fx.o.bloom > 0
                hideSource: true
                smooth: true
                visible: false
            }

            ShaderEffect {
                id: persist
                width: Math.round(root.width * 0.5)
                height: Math.round(root.height * 0.5)
                blending: false
                property var source: raw
                property var previous: trailSource
                property real burnInTime: 1 / fx.fadeSeconds
                property real burnInLastUpdate: fx.lastUpdate
                property real prevLastUpdate: fx.prevLastUpdate
                property color ground: Config.background
                property color beam: Config.foreground
                vertexShader: "qrc:/itcrt/shaders/screen.vert.qsb"
                fragmentShader: "qrc:/itcrt/shaders/persist.frag.qsb"
            }
            ShaderEffectSource {
                id: trailSource
                sourceItem: persist
                recursive: true
                live: false
                hideSource: true
                visible: false
                smooth: true
            }

            Image { id: noiseImage; source: "qrc:/itcrt/noise.png"; width: 512; height: 512; visible: false }
            ShaderEffectSource {
                id: noiseTexture
                sourceItem: noiseImage
                wrapMode: ShaderEffectSource.Repeat
                visible: false
                smooth: true
            }

            ShaderEffect {
                anchors.fill: parent
                blending: Config.opts.backgroundOpacity < 1
                readonly property real fontScale: Config.fontPixels / 24 // the original's idea of 100 %
                property var source: raw
                property var glow: glowSource
                property var trail: trailSource
                property var noiseSource: noiseTexture
                property real time: fx.time
                property real bloom: fx.o.bloom * 2.5
                property real brightness: 0.5 + fx.o.brightness
                property real burnIn: fx.fading ? fx.o.persistence : 0
                property real burnInTime: 1 / fx.fadeSeconds
                property real burnInLastUpdate: fx.lastUpdate
                property real scanlines: fx.o.scanlines
                property real scanSize: Math.max(2, fx.o.scanlineSize * Screen.devicePixelRatio)
                property real overText: fx.o.scanlinesOverText ? 1 : 0
                property real raster: ["lines", "pixels", "subpixels"].indexOf(fx.o.scanlineStyle)
                property real chroma: 1 - fx.o.phosphor
                property real lineSpeed: fx.o.glowLineSpeed
                property real lineSize: Math.max(4, fx.o.glowLineSize)
                property real staticNoise: fx.o.noise
                property real glowLine: fx.o.glowLine * 0.2
                property real flicker: fx.o.flicker
                property real jitter: fx.o.jitter
                property real horizontalSync: fx.o.horizontalSync
                property real rgbShift: fx.o.rgbShift * 4 / width * 0.75 * fontScale
                property real ambient: fx.o.ambient
                property real vignette: fx.o.vignette
                property real glassOpacity: fx.glassy ? fx.o.backgroundOpacity : 1
                property vector2d logicalSize: Qt.vector2d(width, height)
                property vector2d pixels: Qt.vector2d(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
                property vector2d noiseScale: Qt.vector2d(width / 512 / fontScale, height / 512 / fontScale)
                property color ground: Config.background
                property color beam: Config.foreground
                vertexShader: "qrc:/itcrt/shaders/screen.vert.qsb"
                fragmentShader: "qrc:/itcrt/shaders/screen.frag.qsb"
            }
        }
    }
}
