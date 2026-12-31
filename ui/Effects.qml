// axeTerm - screen effects over the whole window content. GPL-3.0-or-later.
// The pipeline follows cool-retro-term's ShaderTerminal and BurnInEffect.
import QtQuick
import AxeTerm

Item {
    id: fx
    PixelRatio { id: scale100 }
    readonly property alias ratio: scale100.ratio
    required property Item content
    property var cfg: Config
    property Item still: null  // controls inside the picture. They leave no afterglow: a button that
    property Item still2: null // flashes once more after you left it only looks broken.
    function part(item) {
        if (!item || !item.visible || width <= 0 || height <= 0) return Qt.vector4d(-1, -1, -1, -1)
        return Qt.vector4d(item.x / width, item.y / height, (item.x + item.width) / width, (item.y + item.height) / height)
    }
    // Up to four web pages in panes: white is what they are written on, and would be the brightest light there is. They are shown as they are.
    property var plains: []
    readonly property matrix4x4 plain: {
        const at = i => { const r = plains[i]; return r && width > 0 && height > 0 ? [r.x / width, r.y / height, (r.x + r.width) / width, (r.y + r.height) / height] : [-1, -1, -1, -1] }
        const [a, b, c, d] = [0, 1, 2, 3].map(at)
        return Qt.matrix4x4(a[0], b[0], c[0], d[0], a[1], b[1], c[1], d[1], a[2], b[2], c[2], d[2], a[3], b[3], c[3], d[3])
    }
    readonly property var o: fx.cfg.opts
    readonly property bool on: o.effects && (o.bloom > 0 || o.persistence > 0 || o.scanlines > 0 || o.noise > 0
        || o.glowLine > 0 || o.flicker > 0 || o.jitter > 0 || o.horizontalSync > 0 || o.rgbShift > 0
        || o.ambient > 0 || o.vignette > 0 || o.brightness !== 0.5 || o.textBlur > 0 || o.softText)
    // Only these need frames while nothing happens in the terminal.
    readonly property bool restless: on && Window.active
        && (o.noise > 0 || o.glowLine > 0 || o.flicker > 0 || o.jitter > 0 || o.horizontalSync > 0)
    // A look on a see-through window: the picture keeps its full light and the
    // desktop shines through behind it, instead of only the background fading.
    readonly property bool glassy: on && fx.cfg.tinted && o.backgroundOpacity < 1
    // cool-retro-term draws text at 100 %, enlarges it to a whole display scale,
    // and leaves the rest to the desktop: at 125 % that is 1 -> 2 -> 1.25. The
    // softness of its text, glow and grain comes from there. Wayland rounds such
    // windows up; elsewhere Qt rounds to the nearest.
    readonly property bool soft: on && o.softText
    readonly property real res: soft ? Math.max(1, Qt.platform.pluginName.startsWith("wayland") ? Math.ceil(scale100.ratio) : Math.round(scale100.ratio)) : scale100.ratio
    readonly property real softens: soft && res === 1 ? 0.7 : 0 // nothing is enlarged there, which softens the letters elsewhere
    property real time: 1
    property real lastUpdate: 0
    property real prevLastUpdate: 0
    readonly property real fadeSeconds: 0.16 * (1 - o.persistence) + 1.6 * o.persistence
    readonly property bool fading: on && o.persistence > 0 && time - lastUpdate < fadeSeconds

    // Real time, also across pauses: what faded while nothing was drawn is gone.
    property real epoch: Date.now()
    // But never backwards: a clock that is set back would stop the afterglow until it has caught up.
    function now() {
        const t = 1 + (Date.now() - epoch) / 1000
        if (t >= lastUpdate) return t
        epoch -= (lastUpdate - t) * 1000
        return lastUpdate
    }

    // Called for every repaint, a moved cursor included, or its trail has gaps.
    function poke() {
        if (!on || o.persistence <= 0 || !stack.item) return
        const t = now()
        if (t > lastUpdate) {
            prevLastUpdate = lastUpdate
            lastUpdate = t
            if (t > time) time = t
        }
        stack.item.remember()
    }

    Timer {
        interval: 1000 / Math.max(5, Math.min(120, fx.o.effectsFps))
        repeat: true
        running: fx.visible && (fx.restless || fx.fading)
        onTriggered: {
            fx.time = fx.now()
            if (fx.time > 100000) { // stay precise
                fx.epoch = Date.now()
                fx.time = 1
                fx.lastUpdate = fx.prevLastUpdate = 0
            }
        }
    }

    Loader {
        id: stack
        anchors.fill: parent
        active: fx.on
        sourceComponent: Item {
            id: root
            function remember() { if (trail) trail.scheduleUpdate() }

            ShaderEffectSource {
                id: raw
                anchors.fill: parent
                sourceItem: fx.content
                hideSource: true
                visible: false
                smooth: true
                textureSize: fx.soft ? Qt.size(root.width * fx.res, root.height * fx.res) : Qt.size(0, 0)
            }

            ShaderEffect {
                id: veil
                visible: fx.plains.length > 0 && fx.o.bloom > 0
                width: root.width; height: root.height
                blending: false
                property var source: raw
                property color ground: fx.cfg.background
                property matrix4x4 plain: fx.plain
                vertexShader: "qrc:/axeterm/shaders/screen.vert.qsb"
                fragmentShader: "qrc:/axeterm/shaders/veil.frag.qsb"
            }
            ShaderEffectSource { id: veiled; sourceItem: veil.visible ? veil : null; hideSource: true; visible: false; smooth: true }

            Glow {
                id: blur
                visible: fx.o.bloom > 0
                width: root.width * 0.5
                height: root.height * 0.5
                radius: Math.max(0, Math.min(100, fx.o.glowRadius))
                source: veil.visible ? veiled : raw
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
                property var previous: root.trail
                property real burnInTime: 1 / fx.fadeSeconds
                property real burnInLastUpdate: fx.lastUpdate
                property real prevLastUpdate: fx.prevLastUpdate
                property color ground: fx.cfg.background
                property color beam: fx.cfg.foreground
                property vector4d still: fx.part(fx.still)
                property vector4d still2: fx.part(fx.still2)
                property real full: 1 + fx.o.bloom * 2.5 // as in the picture itself
                property matrix4x4 plain: fx.plain
                vertexShader: "qrc:/axeterm/shaders/screen.vert.qsb"
                fragmentShader: "qrc:/axeterm/shaders/persist.frag.qsb"
            }
            // The afterglow reads its own last picture. Qt (6.12.1) frees the texture of such a
            // recursive layer too early when its size changes: the frame being drawn still uses
            // it, and the write lands in freed memory. So a layer keeps the size it was made
            // with, and another size gets a new layer. Steps of 64 keep that rare.
            readonly property size trailSize: Qt.size(Math.max(1, Math.ceil(width * 0.5 * fx.ratio / 64)) * 64,
                                                      Math.max(1, Math.ceil(height * 0.5 * fx.ratio / 64)) * 64)
            property Item trail: null
            Repeater {
                model: [root.trailSize]
                ShaderEffectSource {
                    required property size modelData
                    textureSize: modelData
                    sourceItem: persist
                    recursive: true
                    live: false
                    hideSource: true
                    visible: false
                    smooth: true
                }
                onItemAdded: (index, item) => root.trail = item
                onItemRemoved: (index, item) => { if (root.trail === item) root.trail = null }
            }

            Image { id: noiseImage; source: "qrc:/axeterm/noise.png"; width: 512; height: 512; visible: false; asynchronous: true } // the window need not wait for it
            ShaderEffectSource {
                id: noiseTexture
                sourceItem: noiseImage
                wrapMode: ShaderEffectSource.Repeat
                visible: false
                smooth: true
            }

            ShaderEffect {
                anchors.fill: parent
                layer.enabled: fx.soft && fx.res !== scale100.ratio
                layer.smooth: true
                layer.textureSize: Qt.size(root.width * fx.res, root.height * fx.res)
                blending: fx.cfg.opts.backgroundOpacity < 1
                readonly property real fontScale: fx.cfg.fontPixels / 24 // the original's idea of 100 %
                property var source: raw
                property var glow: glowSource
                property var trail: root.trail
                property var noiseSource: noiseTexture
                property real time: fx.time
                property real bloom: fx.o.bloom * 2.5
                property real brightness: 0.5 + fx.o.brightness
                property real burnIn: fx.fading ? fx.o.persistence : 0
                property real burnInTime: 1 / fx.fadeSeconds
                property real burnInLastUpdate: fx.lastUpdate
                property real scanlines: fx.o.scanlines
                property real scanSize: Math.max(2, fx.o.scanlineSize * fx.res)
                property real textBlur: fx.o.textBlur + fx.softens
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
                property vector2d pixels: Qt.vector2d(width * fx.res, height * fx.res)
                property vector2d noiseScale: Qt.vector2d(width / 512 / fontScale, height / 512 / fontScale)
                property color ground: fx.cfg.background
                property color beam: fx.cfg.foreground
                property vector4d still: fx.part(fx.still)
                property vector4d still2: fx.part(fx.still2)
                property matrix4x4 plain: fx.plain
                vertexShader: "qrc:/axeterm/shaders/screen.vert.qsb"
                fragmentShader: "qrc:/axeterm/shaders/screen.frag.qsb"
            }
        }
    }
}
