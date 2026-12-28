// axeTerm - every action, look and theme, a few letters away. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Item {
    id: palette
    required property var win
    property bool open: false
    property var hits: []
    property var chosen: null   // a list of its own instead of the commands: { title, hint, run() }
    property string prompt: ""
    property var source: null    // asked again for every letter typed
    anchors.fill: parent
    visible: open

    property bool hidden: false  // a password
    function choose(text, entries, live) { hidden = false; prompt = text; chosen = entries; source = live || null; begin() }
    // One line of text, handed to then().
    function type(text, then, secret) { choose(text, [], q => q ? [{ title: secret ? "Enter saves it" : q, hint: "", run: () => then(q) }] : []); hidden = !!secret }
    function show() { hidden = false; prompt = "Type a command, look or color theme"; chosen = null; source = null; begin() }
    function begin() {
        open = true
        input.text = ""
        filter()
        input.forceActiveFocus()
    }
    function hide() { if (open) { open = false; win.refocus() } }
    function all() {
        const l = win.actions.map(a => ({ title: a[0], action: a[1], hint: Config.shortcutFor(a[1]) }))
        for (const k of Config.looks()) l.push({ title: "Look: " + k.title, action: "look:" + k.name, hint: "" })
        for (const [n, t] of [["top", "top"], ["bottom", "bottom"], ["left", "left (vertical)"], ["right", "right (vertical)"]])
            l.push({ title: "Tabs: " + t, action: "set:tab-position=" + n, hint: "" })
        for (const t of ["auto"].concat(Config.themes())) l.push({ title: "Colors: " + t, action: "set:theme=" + t, hint: "" })
        for (const p of Config.entries("profile")) l.push({ title: "Open: " + p.name, action: "run:" + p.value, hint: "" })
        for (const p of Config.entries("snippet")) l.push({ title: "Snippet: " + p.name, action: "text:" + p.value, hint: "" })
        for (const p of Config.profiles()) l.push({ title: "Profile: " + p, action: "profile:" + p, hint: "new tab" }, { title: "Use profile here: " + p, action: "set_profile:" + p, hint: "" })
        for (const h of App.sshHosts()) l.push({ title: "SSH: " + h, action: "ssh:" + h, hint: "" })
        for (const p of Config.entries("palette-entry")) l.push({ title: p.name, action: p.value, hint: Config.shortcutFor(p.value) })
        for (const s of Api.scripts()) l.push({ title: "Script: " + s, action: "script:" + s, hint: "" })
        for (const c of Api.commands) l.push({ title: c.title, action: "plugin:" + c.plugin + ":" + c.id, hint: c.plugin })
        return l
    }
    // Letters in order; consecutive ones and word starts count for more.
    function score(text, q) {
        text = text.toLowerCase()
        const whole = q.trim(), i = text.indexOf(whole)
        if (i >= 0) return 6 * whole.length + (i === 0 ? 6 : " :-".includes(text[i - 1]) ? 4 : 0) - text.length / 100
        let at = -1, s = 0
        for (const c of q) {
            if (c === " ") continue
            const n = text.indexOf(c, at + 1)
            if (n < 0) return -1
            s += n === at + 1 ? 6 : n === 0 || " :-".includes(text[n - 1]) ? 4 : 1 - Math.min(3, (n - at) / 8)
            at = n
        }
        return s - text.length / 100
    }
    function filter() {
        if (source) { hits = source(input.text); list.currentIndex = 0; return }
        const q = input.text.toLowerCase()
        let l = chosen || all()
        if (q) l = l.map(e => ({ e: e, s: score(e.title, q) })).filter(e => e.s >= 0).sort((a, b) => b.s - a.s).map(e => e.e)
        hits = l.slice(0, 200)
        list.currentIndex = 0
    }
    function add(l) { const i = list.currentIndex; hits = hits.concat(l).slice(0, 500); list.currentIndex = Math.max(0, i) } // found later, for what is typed now
    function run(i) {
        const h = hits[i]
        hide()
        if (h && h.run) h.run()
        else if (h) win.perform(h.action)
    }

    MouseArea { anchors.fill: parent; onClicked: palette.hide(); onWheel: {} }
    Rectangle {
        id: box
        width: Math.min(560, parent.width - 40)
        height: Math.min(56 + list.contentHeight + 10, 420, parent.height - 60)
        anchors.horizontalCenter: parent.horizontalCenter
        y: Math.min(80, parent.height * 0.1)
        radius: 12
        color: Qt.tint(win.cfg.background, Qt.alpha(win.cfg.foreground, 0.07))
        border.color: Qt.alpha(win.cfg.foreground, 0.22)
        MouseArea { anchors.fill: parent }

        TextInput {
            id: input
            echoMode: palette.hidden ? TextInput.Password : TextInput.Normal
            x: 20; y: 18; width: parent.width - 40
            color: win.cfg.foreground
            selectionColor: win.cfg.accent
            font { family: win.cfg.opts.fontFamily; pixelSize: 15 }
            onTextEdited: palette.filter()
            // Something else opened over it, by a key or from outside: one at a time.
            onActiveFocusChanged: if (!activeFocus) Qt.callLater(() => { if (!input.activeFocus && win.activeFocusItem) palette.open = false })
            Keys.onEscapePressed: palette.hide()
            Keys.onReturnPressed: palette.run(list.currentIndex)
            Keys.onUpPressed: list.decrementCurrentIndex()
            Keys.onDownPressed: list.incrementCurrentIndex()
            Text { visible: !input.text; width: parent.width; elide: Text.ElideRight; textFormat: Text.PlainText; text: palette.prompt; color: win.cfg.foreground; opacity: 0.4; font: input.font }
        }
        Rectangle { x: 1; y: 52; width: parent.width - 2; height: 1; color: Qt.alpha(win.cfg.foreground, 0.14) }
        ListView {
            id: list
            anchors { fill: parent; topMargin: 57; margins: 6 }
            clip: true
            model: palette.hits
            highlightMoveDuration: 0
            highlight: Rectangle { radius: 7; color: Qt.alpha(win.cfg.accent, 0.2) }
            delegate: Item {
                id: entry
                required property var modelData
                required property int index
                width: list.width; height: 32
                Text {
                    x: 14; anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 40 - (entry.modelData.hint ? 150 : 0)
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: entry.modelData.title
                    color: win.cfg.foreground
                    font { family: win.cfg.opts.fontFamily; pixelSize: 13 }
                }
                Text {
                    anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                    width: Math.min(implicitWidth, 150); elide: Text.ElideMiddle
                    textFormat: Text.PlainText; text: entry.modelData.hint
                    color: win.cfg.foreground
                    opacity: 0.5
                    font { family: win.cfg.opts.fontFamily; pixelSize: 12 }
                }
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    onPositionChanged: list.currentIndex = entry.index
                    onClicked: palette.run(entry.index)
                }
            }
        }
    }
}
