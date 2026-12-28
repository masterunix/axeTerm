// axeTerm - write a command of several lines in peace, then send it. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Rectangle {
    id: composer
    required property var win
    property bool open: false
    visible: open
    width: Math.min(760, parent.width - 40); height: Math.min(Math.max(120, edit.contentHeight + 62), parent.height * 0.6)
    anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 34 }
    color: Qt.tint(composer.win.cfg.background, Qt.alpha(composer.win.cfg.foreground, 0.07))
    border.color: Qt.alpha(composer.win.cfg.foreground, 0.4)
    function takeFocus() { edit.forceActiveFocus() }
    function show(text) { if (text) edit.text = text; open = true; edit.forceActiveFocus() }
    function hide() { if (open) { open = false; win.refocus() } }
    function send() {
        const t = edit.text
        edit.text = ""
        hide()
        if (t) { win.term.pasteText(t, true); win.term.sendEscaped("\\r") }
    }
    MouseArea { anchors.fill: parent }
    Flickable {
        id: flick
        anchors { fill: parent; margins: 14; bottomMargin: 34 }
        clip: true
        contentHeight: edit.height
        TextEdit {
            id: edit
            width: flick.width
            height: Math.max(flick.height, contentHeight)
            color: composer.win.cfg.foreground
            selectionColor: composer.win.cfg.accent
            selectedTextColor: composer.win.cfg.background
            selectByMouse: true
            wrapMode: TextEdit.Wrap
            textFormat: TextEdit.PlainText
            font { family: composer.win.cfg.opts.fontFamily; pixelSize: Math.max(12, Math.min(20, composer.win.cfg.fontPixels)) }
            onCursorRectangleChanged: flick.contentY = Math.max(0, Math.min(cursorRectangle.y, Math.max(flick.contentY, cursorRectangle.y + cursorRectangle.height - flick.height)))
            Keys.onPressed: e => {
                if (e.key === Qt.Key_Escape) { composer.hide(); e.accepted = true }
                else if ((e.key === Qt.Key_Return || e.key === Qt.Key_Enter) && (e.modifiers & (Qt.ControlModifier | Qt.MetaModifier))) { composer.send(); e.accepted = true }
            }
        }
    }
    Text {
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 12 }
        elide: Text.ElideRight
        text: "Ctrl+Enter sends it, Esc keeps it for later"
        color: composer.win.cfg.foreground; opacity: 0.5
        font { family: composer.win.cfg.opts.fontFamily; pixelSize: 11 }
    }
}
