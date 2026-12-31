// axeTerm - find in scrollback. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Rectangle {
    id: bar
    property var cfg: Config
    property TerminalView term: null
    onTermChanged: if (open && !term) hide() // its pane was closed
    property bool open: false
    signal closed()
    visible: open
    width: Math.min(330, (parent ? parent.width : 330) - 36); height: 38; radius: 8
    color: Qt.tint(bar.cfg.background, Qt.alpha(bar.cfg.foreground, 0.08))
    border.color: Qt.alpha(bar.cfg.foreground, 0.25)

    function show(t) {
        if (open && term && term !== t) term.endSearch()
        term = t
        open = true
        input.forceActiveFocus()
        input.selectAll()
        if (input.text) term.search(input.text)
    }
    function look(text, line, same) { input.text = text; if (line) term.searchFor(text, line, same || 0); else term.search(text) } // and there to this line
    function hide() { if (!open) return; open = false; if (term) term.endSearch(); closed() }

    TextInput {
        id: input
        anchors { left: parent.left; right: count.left; verticalCenter: parent.verticalCenter; margins: 12 }
        clip: true
        color: bar.cfg.foreground
        selectionColor: bar.cfg.accent
        font { family: bar.cfg.opts.fontFamily; pixelSize: 13 }
        onTextEdited: if (bar.term) bar.term.search(text)
        Keys.onEscapePressed: bar.hide()
        Keys.onReturnPressed: e => bar.term?.searchNext(!(e.modifiers & Qt.ShiftModifier))
        Keys.onUpPressed: bar.term?.searchNext(true)
        Keys.onDownPressed: bar.term?.searchNext(false)
        Text { visible: !input.text; text: "Find"; color: bar.cfg.foreground; opacity: 0.4; font: input.font }
    }
    Text {
        id: count
        anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
        text: !bar.term || !input.text ? "" : bar.term.searchTotal ? bar.term.searchIndex + " of " + bar.term.searchTotal : "no match"
        color: bar.cfg.foreground
        opacity: 0.6
        font { family: bar.cfg.opts.fontFamily; pixelSize: 12 }
    }
}
