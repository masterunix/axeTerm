// axeTerm - the light around what shines: the picture again and again at half its size, all of it laid over each other. GPL-3.0-or-later.
import QtQuick

// It looks the same as FastBlur, which Qt has kept from older days, but needs no libraries of its own: they made every start longer.
Item {
    id: glow
    required property var source
    property real radius: 0           // up to 100
    readonly property int around: 64  // it reaches beyond the edge
    readonly property var share: {
        const at = Math.sqrt(radius / 64) * 1.2 - 0.2, l = [0.1, 0.3, 0.5, 0.7, 0.9, 1.1].map(s => Math.max(0, 1 - 2 * Math.abs(at - s))), all = l.reduce((a, b) => a + b)
        return all > 0 ? l.map(s => s / all) : [1, 0, 0, 0, 0, 0]
    }

    component Smaller: ShaderEffectSource {
        id: smaller
        required property Item big
        width: big.width / 2; height: big.height / 2
        hideSource: glow.visible; visible: false; smooth: true
        sourceItem: ShaderEffect {
            parent: glow
            visible: false
            width: smaller.width; height: smaller.height
            property var source: smaller.big
            property vector2d texel: Qt.vector2d(1 / width, 1 / height)
            fragmentShader: "qrc:/axeterm/shaders/half.frag.qsb"
        }
    }
    ShaderEffect { id: whole; anchors.fill: parent; visible: false; property var source: glow.source }
    ShaderEffectSource {
        id: size1
        width: Math.ceil(mixed.width / 32) * 32; height: Math.ceil(mixed.height / 32) * 32 // so that half of it is a whole number, five times
        sourceItem: whole
        sourceRect: Qt.rect(-glow.around, -glow.around, mixed.width, mixed.height)
        hideSource: glow.visible; visible: false; smooth: glow.radius > 0
    }
    Smaller { id: size2; big: size1 }
    Smaller { id: size3; big: size2 }
    Smaller { id: size4; big: size3 }
    Smaller { id: size5; big: size4 }
    Smaller { id: size6; big: size5 }
    ShaderEffect {
        id: mixed
        x: -glow.around; y: -glow.around
        width: glow.width + 2 * glow.around; height: glow.height + 2 * glow.around
        property real share1: glow.share[0]
        property real share2: glow.share[1]
        property real share3: glow.share[2]
        property real share4: glow.share[3]
        property real share5: glow.share[4]
        property real share6: glow.share[5]
        property var from1: size1 // what is not wanted is not drawn either
        property var from2: share2 > 0 ? size2 : size1
        property var from3: share3 > 0 ? size3 : size1
        property var from4: share4 > 0 ? size4 : size1
        property var from5: share5 > 0 ? size5 : size1
        property var from6: share6 > 0 ? size6 : size1
        fragmentShader: "qrc:/axeterm/shaders/glow.frag.qsb"
    }
}
