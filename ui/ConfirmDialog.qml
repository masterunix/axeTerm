// axeTerm - "are you sure". GPL-3.0-or-later.
import QtQuick
import AxeTerm

Item {
    id: dialog
    property var cfg: Config
    property bool open: false
    property string heading
    property string body
    property string verb
    property var then: null
    property string picture // left of the text
    readonly property alias pictureItem: shown
    readonly property alias bodyItem: said
    property bool careful: false // Enter is what one presses without thinking
    property int chosen: 0 // the button that Enter presses
    property bool moved: false // somebody has chosen it
    signal done()
    anchors.fill: parent
    visible: open
    function show(h, b, v, f, c, p) { careful = c === true; picture = p || ""; heading = h; body = b; verb = v; then = f; chosen = f && !careful ? 1 : 0; moved = false; open = true; forceActiveFocus() }
    function finish(yes) { open = false; done(); if (yes && then) then(); then = null }
    Keys.onEscapePressed: finish(false)
    function press() { if (!careful || moved) finish(!then || chosen === 1) }
    function choose(i) { if (then) { chosen = i; moved = true } }
    Keys.onPressed: e => {
        e.accepted = true
        if (e.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) return
        switch (e.key) {
        case Qt.Key_Left: case Qt.Key_Up: choose(0); break
        case Qt.Key_Right: case Qt.Key_Down: choose(1); break
        case Qt.Key_Tab: case Qt.Key_Backtab: choose(1 - chosen); break
        case Qt.Key_Return: case Qt.Key_Enter: case Qt.Key_Space: if (!e.isAutoRepeat) press(); break
        case Qt.Key_Y: finish(true); break
        case Qt.Key_N: finish(false); break
        }
    }
    Rectangle { anchors.fill: parent; color: "#000"; opacity: 0.45 }
    MouseArea { anchors.fill: parent; hoverEnabled: true; onWheel: {} }
    Rectangle {
        anchors.centerIn: parent
        width: Math.min(440, parent.width - 40); height: col.height + 40; radius: 12
        color: Qt.tint(dialog.cfg.background, Qt.alpha(dialog.cfg.foreground, 0.08))
        border.color: Qt.alpha(dialog.cfg.foreground, 0.25)
        Column {
            id: col
            x: 20; y: 20; width: parent.width - 40; spacing: 12
            Row {
                width: parent.width; spacing: 16
                Image { id: shown; visible: dialog.picture !== ""; source: dialog.picture; width: 64; height: 64; mipmap: true }
                Column {
                    width: parent.width - (shown.visible ? shown.width + parent.spacing : 0); spacing: 12
                    Text { textFormat: Text.PlainText; text: dialog.heading; color: dialog.cfg.foreground; font { family: dialog.cfg.opts.fontFamily; pixelSize: 15; bold: true } }
                    Text {
                        id: said
                        width: parent.width; text: dialog.body; textFormat: Text.PlainText; wrapMode: Text.Wrap; maximumLineCount: 10; elide: Text.ElideRight
                        color: dialog.cfg.foreground; opacity: 0.75; font { family: dialog.cfg.opts.fontFamily; pixelSize: 12 }
                    }
                }
            }
            Row {
                anchors.right: parent.right; spacing: 8
                Text {
                    // As much of it as there is room for beside the buttons
                    readonly property real room: col.width - buttons.width - parent.spacing
                    visible: dialog.then !== null && text !== ""; anchors.verticalCenter: parent.verticalCenter
                    text: room >= all.advanceWidth + 2 ? all.text : room >= few.advanceWidth + 2 ? few.text : ""
                    color: dialog.cfg.foreground; opacity: 0.5; font { family: dialog.cfg.opts.fontFamily; pixelSize: 11 }
                    TextMetrics { id: all; text: "Y / N, or \u2190 \u2192 and Enter"; font { family: dialog.cfg.opts.fontFamily; pixelSize: 11 } }
                    TextMetrics { id: few; text: "Y / N"; font: all.font }
                }
                Row {
                    id: buttons; spacing: 8
                    Repeater {
                        model: dialog.then ? ["Cancel", dialog.verb] : [dialog.verb] // nothing to decide, only to read
                        Rectangle {
                            id: b
                            required property int index
                            required property string modelData
                            width: t.implicitWidth + 28; height: 30; radius: 7
                            readonly property bool yes: index === (dialog.then ? 1 : 0)
                            objectName: "button" + index
                            border { width: dialog.then && dialog.chosen === index && (dialog.moved || !dialog.careful) ? 2 : 0; color: dialog.cfg.foreground }
                            color: yes ? dialog.cfg.accent : Qt.alpha(dialog.cfg.foreground, 0.12)
                            Text { id: t; anchors.centerIn: parent; text: b.modelData; color: b.yes ? dialog.cfg.background : dialog.cfg.foreground; font { family: dialog.cfg.opts.fontFamily; pixelSize: 12; bold: true } }
                            MouseArea { anchors.fill: parent; onClicked: dialog.finish(b.yes) }
                            Accessible.role: Accessible.Button; Accessible.name: b.modelData; Accessible.focused: dialog.chosen === index
                        }
                    }
                }
            }
        }
    }
}
