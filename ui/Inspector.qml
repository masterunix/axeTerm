// axeTerm - what the terminal knows about the focused pane. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Rectangle {
    id: inspector
    property var cfg: Config
    property var term: null
    property var facts: ({})
    width: 420; height: rows.height + 24
    color: inspector.cfg.background
    border.color: Qt.alpha(inspector.cfg.foreground, 0.5)
    Timer { interval: 200; repeat: true; running: inspector.visible && inspector.term !== null; triggeredOnStart: true; onTriggered: inspector.facts = inspector.term.inspect() }
    Column {
        id: rows
        x: 14; y: 12; width: parent.width - 28
        spacing: 3
        Repeater {
            model: ["title", "process", "folder", "grid", "cell", "cursor", "screen", "scrollback", "modes", "kitty keyboard", "marks", "last key"]
            Row {
                required property string modelData
                Text { width: 130; text: parent.modelData; color: inspector.cfg.foreground; opacity: 0.55; font { family: inspector.cfg.opts.fontFamily; pixelSize: 12 } }
                Text { width: rows.width - 130; text: inspector.facts[parent.modelData] ?? ""; textFormat: Text.PlainText; elide: Text.ElideMiddle; color: inspector.cfg.foreground; font { family: inspector.cfg.opts.fontFamily; pixelSize: 12 } }
            }
        }
    }
}
