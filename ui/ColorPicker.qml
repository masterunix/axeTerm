// axeTerm - pick any color: drag, or type a hex code. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Item {
    id: picker
    property var win: null
    readonly property var cfg: win ? win.cfg : Config
    property bool open: false
    property string heading
    property real h: 0
    property real s: 0
    property real v: 1
    property var apply: null
    property var undo: null // when putting the old color back is not the same as never having picked one
    property color before
    property bool touched: false // otherwise there is nothing to take back
    signal closed()
    onClosed: if (win.settings.open) win.settings.forceActiveFocus(); else win.refocus()
    readonly property color value: Qt.hsva(h, s, v, 1)
    anchors.fill: parent
    visible: open

    function show(title, color, then, back) {
        undo = back || null
        color = Qt.color(String(color)) // a name or code will do
        heading = title
        before = color
        take(color)
        apply = then
        touched = false
        hex.text = String(color)
        open = true
        hex.forceActiveFocus()
        hex.selectAll()
    }
    function takeFocus() { hex.forceActiveFocus() }
    function take(c) {
        if (c.hsvHue >= 0) h = c.hsvHue
        s = c.hsvSaturation
        v = c.hsvValue
    }
    function send() { touched = true; hex.text = String(value); if (apply) apply(value) } // shown live on the screen behind
    function close(keep) { if (!open) return; if (!keep && touched) { if (undo) undo(); else if (apply) apply(before) } open = false; apply = undo = null; closed() }

    MouseArea { anchors.fill: parent; onClicked: picker.close(true); onWheel: {} }
    Rectangle {
        id: box
        anchors { right: parent.right; rightMargin: 24; verticalCenter: parent.verticalCenter }
        width: Math.min(320, parent.width - 24); height: 330; radius: 12
        color: Qt.tint(picker.cfg.background, Qt.alpha(picker.cfg.foreground, 0.1))
        border.color: Qt.alpha(picker.cfg.foreground, 0.3)
        MouseArea { anchors.fill: parent }
        Text { x: 16; y: 14; textFormat: Text.PlainText; text: picker.heading; color: picker.cfg.foreground; font { family: picker.cfg.opts.fontFamily; pixelSize: 13; bold: true } }

        Rectangle { // saturation across, value down
            id: field
            x: 16; y: 42; width: parent.width - 32; height: 170; radius: 6
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: "#ffffff" }
                GradientStop { position: 1; color: Qt.hsva(picker.h, 1, 1, 1) }
            }
            Rectangle {
                anchors.fill: parent; radius: 6
                gradient: Gradient {
                    GradientStop { position: 0; color: "#00000000" }
                    GradientStop { position: 1; color: "#ff000000" }
                }
            }
            Rectangle {
                x: picker.s * field.width - 7; y: (1 - picker.v) * field.height - 7
                width: 14; height: 14; radius: 7; color: picker.value
                border { width: 2; color: picker.v > 0.6 && picker.s < 0.5 ? "#000" : "#fff" }
            }
            MouseArea {
                anchors.fill: parent
                function go(m) {
                    picker.s = Math.max(0, Math.min(1, m.x / width))
                    picker.v = 1 - Math.max(0, Math.min(1, m.y / height))
                    picker.send()
                }
                onPressed: m => go(m)
                onPositionChanged: m => go(m)
            }
        }
        Rectangle {
            id: hue
            x: 16; y: 224; width: parent.width - 32; height: 16; radius: 8
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0.000; color: "#ff0000" }
                GradientStop { position: 0.167; color: "#ffff00" }
                GradientStop { position: 0.333; color: "#00ff00" }
                GradientStop { position: 0.500; color: "#00ffff" }
                GradientStop { position: 0.667; color: "#0000ff" }
                GradientStop { position: 0.833; color: "#ff00ff" }
                GradientStop { position: 1.000; color: "#ff0000" }
            }
            Rectangle { x: picker.h * hue.width - 9; y: -2; width: 18; height: 20; radius: 9; color: Qt.hsva(picker.h, 1, 1, 1); border { width: 2; color: "#fff" } }
            MouseArea {
                anchors { fill: parent; margins: -4 }
                function go(m) { picker.h = Math.max(0, Math.min(0.999, (m.x - 4) / hue.width)); picker.send() }
                onPressed: m => go(m)
                onPositionChanged: m => go(m)
            }
        }
        Rectangle {
            x: 16; y: 256; width: 34; height: 34; radius: 7; color: picker.value
            border.color: Qt.alpha(picker.cfg.foreground, 0.3)
        }
        Rectangle {
            x: 58; y: 256; width: 120; height: 34; radius: 7
            color: Qt.alpha(picker.cfg.foreground, 0.08)
            TextInput {
                id: hex
                objectName: "hex"
                anchors { fill: parent; leftMargin: 10 }
                verticalAlignment: TextInput.AlignVCenter
                color: picker.cfg.foreground
                selectionColor: picker.cfg.accent
                font { family: picker.cfg.opts.fontFamily; pixelSize: 13 }
                onTextEdited: {
                    const m = text.trim().match(/^#?([0-9a-fA-F]{6})$/)
                    if (!m) return
                    const c = Qt.color("#" + m[1])
                    picker.take(c)
                    picker.touched = true
                    if (picker.apply) picker.apply(c)
                }
                Keys.onReturnPressed: picker.close(true)
                Keys.onEscapePressed: picker.close(false)
            }
        }
        Repeater {
            model: ["Undo", "Done"]
            Rectangle {
                id: b
                required property int index
                required property string modelData
                x: box.width - 16 - (2 - index) * 56 + 4; y: 256; width: 52; height: 34; radius: 7
                color: index ? picker.cfg.accent : Qt.alpha(picker.cfg.foreground, 0.12)
                Text { anchors.centerIn: parent; text: b.modelData; color: b.index ? picker.cfg.background : picker.cfg.foreground; font { family: picker.cfg.opts.fontFamily; pixelSize: 12 } }
                MouseArea { anchors.fill: parent; onClicked: picker.close(b.index === 1) }
            }
        }
        Text { x: 16; y: 303; text: "Esc puts the old color back"; color: picker.cfg.foreground; opacity: 0.5; font { family: picker.cfg.opts.fontFamily; pixelSize: 11 } }
    }
}
