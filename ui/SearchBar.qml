// axeTerm - find in scrollback. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Rectangle {
    id: bar
    property var term: null
    property bool open: false
    signal closed()
    visible: open
    width: 330; height: 38; radius: 8
    color: Qt.tint(Config.background, Qt.alpha(Config.foreground, 0.08))
    border.color: Qt.alpha(Config.foreground, 0.25)

    function show(t) {
        if (open && term !== t) term.endSearch()
        term = t
        open = true
        input.forceActiveFocus()
        input.selectAll()
        if (input.text) term.search(input.text)
    }
    function look(text) { input.text = text; term.search(text) }
    function hide() { if (!open) return; open = false; if (term) term.endSearch(); closed() }

    TextInput {
        id: input
        anchors { left: parent.left; right: count.left; verticalCenter: parent.verticalCenter; margins: 12 }
        clip: true
        color: Config.foreground
        selectionColor: Config.accent
        font { family: Config.opts.fontFamily; pixelSize: 13 }
        onTextEdited: bar.term.search(text)
        Keys.onEscapePressed: bar.hide()
        Keys.onReturnPressed: e => bar.term.searchNext(!(e.modifiers & Qt.ShiftModifier))
        Keys.onUpPressed: bar.term.searchNext(true)
        Keys.onDownPressed: bar.term.searchNext(false)
        Text { visible: !input.text; text: "Find"; color: Config.foreground; opacity: 0.4; font: input.font }
    }
    Text {
        id: count
        anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
        text: !bar.term || !input.text ? "" : bar.term.searchTotal ? bar.term.searchIndex + " of " + bar.term.searchTotal : "no match"
        color: Config.foreground
        opacity: 0.6
        font { family: Config.opts.fontFamily; pixelSize: 12 }
    }
}
