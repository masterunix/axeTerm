// axeTerm - what you want beside the terminal: notes, folders, commands, jobs. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Item {
    id: belt
    required property var win
    readonly property var cfg: win.cfg
    readonly property var names: ({ notes: "Notes", folders: "Folders", commands: "Commands", jobs: "Running here", caught: "Caught by triggers", snippets: "Snippets", marks: "Marks" })
    readonly property var parts: Config.opts.toolbeltItems.split(/[\s,]+/).filter(n => n in names)
    property var jobs: []
    property int stamp: 0
    readonly property var term: win.term
    onTermChanged: { jobs = []; look() }
    onVisibleChanged: look()
    function look() { ++stamp; if (visible && term) term.listJobs() }
    Timer { interval: 2000; repeat: true; running: belt.visible && belt.win.active; onTriggered: belt.look() }
    Connections { target: belt.term; function onJobsListed(l) { belt.jobs = l } }
    function entries(name) {
        stamp
        const t = term
        if (!t) return []
        const cut = s => s.replace(/\s+/g, " ").slice(0, 200)
        switch (name) {
        case "folders": return App.folders().slice(0, 30).map(d => ({ text: d.startsWith(App.homePath() + "/") ? "~" + d.slice(App.homePath().length) : d, run: () => win.enter(d) }))
        case "commands": return win.commands.slice(0, 50).map(c => ({ text: cut(c), run: () => { t.pasteText(c); win.refocus() } }))
        case "snippets": return Config.entries("snippet").map(s => ({ text: s.name, run: () => { t.sendEscaped(s.value); win.refocus() } }))
        case "caught": return win.caught.slice(0, 50).map(c => ({ text: cut(c.text), run: () => win.showCaught(c) }))
        case "marks": return t.marks().map(m => ({ text: m.note || m.text || "(empty line)", run: () => t.scrollToRow(m.row) }))
        case "jobs": return jobs.map(j => ({ text: j.name, side: j.cpu + " %", run: () => win.ask("End " + j.name + "?", "Process " + j.pid, "End it", () => { t.endJob(j.pid); belt.look() }) }))
        }
        return []
    }
    component Letters: Text {
        color: belt.cfg.foreground
        textFormat: Text.PlainText
        font { family: belt.cfg.opts.fontFamily; pixelSize: 12 }
    }
    Rectangle { anchors.fill: parent; color: belt.cfg.background }
    Rectangle { width: 1; height: parent.height; color: Qt.tint(belt.cfg.background, Qt.alpha(belt.cfg.foreground, 0.5)) }
    Column {
        anchors { fill: parent; leftMargin: 1 }
        Repeater {
            model: belt.parts
            Item {
                id: part
                required property string modelData
                width: parent.width; height: Math.floor(belt.height / Math.max(1, belt.parts.length))
                Letters { id: heading; x: 12; y: 8; text: belt.names[part.modelData]; color: belt.cfg.accent; font.bold: true }
                Letters { // nothing there yet
                    visible: part.modelData !== "notes" && list.count === 0
                    x: 12; y: 30; opacity: 0.5
                    text: "Nothing yet"
                }
                ListView {
                    id: list
                    visible: part.modelData !== "notes"
                    anchors { fill: parent; topMargin: 28; leftMargin: 6; rightMargin: 6; bottomMargin: 6 }
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: visible && belt.visible ? belt.entries(part.modelData) : []
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        width: list.width; height: 20
                        color: over.containsMouse ? belt.cfg.foreground : "transparent"
                        Letters { x: 6; width: parent.width - 12 - side.width; anchors.verticalCenter: parent.verticalCenter; text: row.modelData.text; elide: Text.ElideMiddle; color: over.containsMouse ? belt.cfg.background : belt.cfg.foreground }
                        Letters { id: side; anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter } text: row.modelData.side ?? ""; opacity: 0.7; color: over.containsMouse ? belt.cfg.background : belt.cfg.foreground }
                        MouseArea { id: over; anchors.fill: parent; hoverEnabled: true; onClicked: row.modelData.run() }
                    }
                }
                Flickable {
                    id: sheet
                    visible: part.modelData === "notes"
                    anchors { fill: parent; topMargin: 28; leftMargin: 12; rightMargin: 8; bottomMargin: 6 }
                    clip: true
                    contentHeight: note.height
                    TextEdit {
                        id: note
                        objectName: part.modelData === "notes" ? "notes" : ""
                        width: sheet.width; height: Math.max(sheet.height, contentHeight)
                        color: belt.cfg.foreground; selectionColor: belt.cfg.accent; selectedTextColor: belt.cfg.background
                        wrapMode: TextEdit.Wrap; textFormat: TextEdit.PlainText; selectByMouse: true
                        font { family: belt.cfg.opts.fontFamily; pixelSize: 12 }
                        property bool ready: false
                        Component.onCompleted: { if (part.modelData === "notes") text = App.notes(); ready = true }
                        onTextChanged: if (ready) App.setNotes(text)
                        Connections { // written in another window
                            target: part.modelData === "notes" ? App : null
                            function onNotesChanged() {
                                const now = App.notes()
                                if (now === note.text) return
                                const at = note.cursorPosition
                                note.ready = false
                                note.text = now
                                note.cursorPosition = Math.min(at, note.length)
                                note.ready = true
                            }
                        }
                        Keys.onEscapePressed: belt.win.refocus()
                    }
                }
                Rectangle { visible: part.y > 0; width: parent.width; height: 1; color: belt.cfg.foreground; opacity: 0.25 }
            }
        }
    }
}
