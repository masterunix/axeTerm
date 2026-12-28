// axeTerm - what the terminal knows about the focused pane. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Rectangle {
    id: inspector
    property var win: null
    readonly property var cfg: win ? win.cfg : Config
    readonly property var term: win ? win.term : null
    visible: false
    anchors { left: parent.left; bottom: parent.bottom; margins: 16 }
    property var facts: ({})
    // In a flat window beside each other
    readonly property int lines: Math.max(1, Math.min(12, Math.floor(((parent ? parent.height : 600) - 32 - 21) / 18)))
    readonly property int columns: Math.ceil(12 / lines)
    width: Math.min(420 * columns, (parent ? parent.width : 420) - 32); height: rows.height + 24
    color: inspector.cfg.background
    border.color: Qt.alpha(inspector.cfg.foreground, 0.5)
    Timer { interval: 200; repeat: true; running: inspector.visible && inspector.term !== null; triggeredOnStart: true; onTriggered: inspector.facts = inspector.term.inspect() }
    Grid {
        id: rows
        x: 14; y: 12
        readonly property real across: (inspector.width - 28 - (inspector.columns - 1) * columnSpacing) / inspector.columns
        rows: inspector.lines; flow: Grid.TopToBottom
        rowSpacing: 3; columnSpacing: 14
        Repeater {
            model: ["title", "process", "folder", "grid", "cell", "cursor", "screen", "scrollback", "modes", "kitty keyboard", "marks", "last key"]
            Row {
                required property string modelData
                Text { width: 130; text: parent.modelData; color: inspector.cfg.foreground; opacity: 0.55; font { family: inspector.cfg.opts.fontFamily; pixelSize: 12 } }
                Text { width: Math.max(0, rows.across - 130); text: inspector.facts[parent.modelData] ?? ""; textFormat: Text.PlainText; elide: Text.ElideMiddle; color: inspector.cfg.foreground; font { family: inspector.cfg.opts.fontFamily; pixelSize: 12 } }
            }
        }
    }
}
