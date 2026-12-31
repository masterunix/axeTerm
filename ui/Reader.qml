// axeTerm - Markdown and tables as they are meant to look. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Rectangle {
    id: reader
    required property var win
    property bool open: false
    visible: open
    anchors { fill: parent; margins: Math.min(40, parent.width * 0.05) }
    color: Qt.tint(reader.win.cfg.background, Qt.alpha(reader.win.cfg.foreground, 0.05))
    border.color: Qt.alpha(reader.win.cfg.foreground, 0.4)
    // Lines with the same number of tabs, commas or bars are a table.
    function table(text) {
        const lines = text.split("\n").filter(l => l.trim())
        if (!lines.length) return null
        // A line of dashes under the head: Markdown has its own tables.
        if (lines.some((l, i) => i > 0 && l.includes("|") && l.includes("-") && lines[i - 1].includes("|") && /^\s*\|?(\s*:?-+:?\s*\|)*\s*(:?-+:?\s*)?$/.test(l))) return null
        for (const by of ["\t", "|", ";", ","]) {
            const rows = records(text, by), n = rows[0].length
            if (rows.length > 1 && n > 1 && rows.every(r => r.length === n)) return rows
        }
        if (lines.some(l => /^\s*(#|>|```|[-*+] )/.test(l))) return null // Markdown
        const wide = lines.map(l => l.trim().split(/\s{2,}/)) // columns of ls, ps, docker...
        if (wide.length > 1 && wide[0].length > 1 && wide.every(r => r.length === wide[0].length)) return wide
        return aligned(lines)
    }
    // Columns stand under each other: where every line is blank, one ends. df and ls leave a single space between some.
    function aligned(all) {
        const lines = all.filter(l => !/^total \d+$/.test(l)).map(l => l.replace(/\s+$/, "")) // ls begins like that
        if (lines.length < 3 || lines.filter(l => /\S {2,}\S/.test(l)).length < lines.length / 2) return null
        const width = Math.max(...lines.map(l => l.length))
        const from = []
        for (let x = 0, blank = true; x < width; ++x) {
            const now = lines.every(l => x >= l.length || l[x] === " ")
            if (blank && !now) from.push(x)
            blank = now
        }
        const rows = lines.map(l => from.map((x, i) => l.slice(x, from[i + 1]).trim()))
        // "Mounted on" is one name: what has nothing below belongs to the column before.
        for (let c = from.length - 1; c > 0; --c)
            if (rows.slice(1).every(r => !r[c])) for (const r of rows) { const more = r.splice(c, 1)[0]; if (more) r[c - 1] += " " + more }
        const filled = rows.slice(1).reduce((n, r) => n + r.filter(v => v).length, 0)
        return rows[0].length > 2 && filled > 0.6 * rows[0].length * (rows.length - 1) ? rows : null
    }
    // The rows of a table. What stands between quotes may have separators in it, and ends of lines.
    function records(text, by) {
        const all = [], lines = text.split("\n")
        for (let i = 0; i < lines.length; ++i) {
            if (!lines[i].trim()) continue
            let line = lines[i], row = cells(line, by), k = i
            while (!row && k + 1 < lines.length && k - i < 200) row = cells(line += "\n" + lines[++k], by)
            if (row) i = k
            all.push(row || lines[i].split(by).map(v => v.trim())) // a quote that nobody closes is a character
        }
        return all
    }
    function cells(line, by) { // null: it ends between quotes
        const l = []
        let now = "", quoted = false, kept = null // kept: what stood between quotes, with its blanks
        const done = () => { l.push(kept === null ? now.trim() : kept + now.replace(/\s+$/, "")); now = ""; kept = null }
        for (let i = 0; i < line.length; ++i) {
            const c = line[i]
            if (c === '"' && quoted) { if (line[i + 1] === '"') now += line[++i]; else { quoted = false; kept = now; now = "" } } // two of them are one
            else if (c === '"' && !now.trim() && kept === null) { quoted = true; now = "" } // anywhere else it is a character like others
            else if (c === by && !quoted) done()
            else now += c
        }
        if (quoted) return null
        done()
        return l
    }
    // Nothing in a text may fetch anything: no pictures, no HTML. And the home folder strikes nothing out.
    function plain(text) { return text.replace(/~+|!\[|<(?=[a-zA-Z\/!?])/g, m => m === "~" ? "\\~" : m === "![" ? "&#33;[" : m === "<" ? "&lt;" : m) }
    // Code shows what stands there, so it has to stay as it is. But only what is code beyond doubt.
    function harmless(text) {
        let fence = "", certain = true, lost = false // certain: every ` of this paragraph has found its other one
        return text.split("\n").map(line => {
            const mark = (line.match(/^ {0,3}(`{3,}|~{3,})\s*$/) || [])[1]
            if (fence) { if (mark && mark[0] === fence[0] && mark.length >= fence.length) fence = ""; return line }
            const begin = lost ? null : line.match(/^(`{3,}(?=[^`]*$)|~{3,})/)
            if (begin) { fence = begin[0]; certain = true; return fence + plain(line.slice(fence.length)) }
            if (/^[\s>*+\-\d.)]+(```|~~~)/.test(line)) lost = true // in a list or a quotation: who knows where that ends
            if (!line.trim()) { certain = true; return line }
            let out = "", from = 0
            for (let run; certain && !lost && (run = line.slice(from).match(/`+/));) {
                const at = from + run.index, n = run[0].length
                let end = at + n, met = false
                for (let next; !met && (next = line.slice(end).match(/^[^`]+(`+)/)); end += next[0].length) met = next[1].length === n
                if (!met || line[at - 1] === "\\" || line.slice(at, end).includes("|")) { certain = false; break }
                out += plain(line.slice(from, at)) + line.slice(at, end)
                from = end
            }
            return out + plain(line.slice(from))
        }).join("\n")
    }
    function show(text) {
        if (!text.trim()) { win.say("There is nothing to read but blanks"); return }
        const rows = table(text)
        // Blanks at the ends and several in a row would be gone.
        const safe = s => s.replace(/\n/g, " ").replace(/[\\|*_`~&<>\[\]]/g, m => "\\" + m).replace(/^ +| +$| {2,}/g, m => "\u00a0".repeat(m.length))
        words.text = rows ? "| " + rows[0].map(safe).join(" | ") + " |\n|" + rows[0].map(() => "---").join("|") + "|\n" + rows.slice(1).map(r => "| " + r.map(safe).join(" | ") + " |").join("\n")
                          : harmless(text)
        flick.contentY = 0
        open = true
        forceActiveFocus()
    }
    function hide() { if (open) { open = false; words.text = ""; win.refocus() } }
    Keys.onEscapePressed: hide()
    Keys.onPressed: e => {
        const page = flick.height * 0.9, by = ({ [Qt.Key_Down]: 40, [Qt.Key_Up]: -40, [Qt.Key_PageDown]: page, [Qt.Key_Space]: page, [Qt.Key_PageUp]: -page })[e.key]
        if (by) flick.contentY = Math.max(0, Math.min(Math.max(0, flick.contentHeight - flick.height), flick.contentY + by))
        else if (e.key === Qt.Key_Q) hide()
        e.accepted = true
    }
    MouseArea { anchors.fill: parent; onWheel: w => flick.contentY = Math.max(0, Math.min(Math.max(0, flick.contentHeight - flick.height), flick.contentY - w.angleDelta.y / 2)) }
    Flickable {
        id: flick
        anchors { fill: parent; margins: 20; bottomMargin: 34 }
        clip: true
        contentWidth: width; contentHeight: words.implicitHeight
        TextEdit {
            id: words
            objectName: "words"
            width: flick.width
            readOnly: true; selectByMouse: true
            wrapMode: TextEdit.Wrap
            textFormat: TextEdit.MarkdownText
            color: reader.win.cfg.foreground
            selectionColor: reader.win.cfg.accent
            selectedTextColor: reader.win.cfg.background
            font { family: reader.win.cfg.opts.fontFamily; pixelSize: Math.max(12, Math.min(20, reader.win.cfg.fontPixels)) }
            onLinkActivated: link => { if (/^https?:/.test(link)) App.openOutside(link) }
        }
    }
    Text {
        anchors { left: parent.left; bottom: parent.bottom; margins: 12 }
        text: "Esc closes"
        color: reader.win.cfg.foreground; opacity: 0.5
        font { family: reader.win.cfg.opts.fontFamily; pixelSize: 11 }
    }
}
