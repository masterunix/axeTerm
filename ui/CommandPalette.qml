// itCRT - every action, look and theme, a few letters away. GPL-3.0-or-later.
import QtQuick
import ItCRT

Item {
    id: palette
    required property var win
    property bool open: false
    property var hits: []
    anchors.fill: parent
    visible: open

    readonly property var actions: [
        ["New tab", "new_tab"], ["Close pane", "close_pane"], ["Split right", "split_right"], ["Split down", "split_down"],
        ["Zoom pane", "toggle_zoom"], ["Equalize panes", "equalize_panes"], ["Type in all panes at once", "toggle_broadcast"],
        ["Next pane", "next_pane"], ["Rename tab", "rename_tab"], ["New window", "new_window"], ["Find", "search"],
        ["Copy output of last command", "copy_last_output"], ["Jump to previous prompt", "previous_prompt"],
        ["Jump to next prompt", "next_prompt"], ["Clear scrollback", "clear"], ["Reset terminal", "reset"],
        ["Select all", "select_all"], ["Copy", "copy"], ["Paste", "paste"], ["Larger text", "increase_font"],
        ["Smaller text", "decrease_font"], ["Default text size", "reset_font"], ["Next look", "next_look"], ["Text color…", "pick_text_color"], ["Screen color…", "pick_screen_color"],
        ["Toggle effects", "toggle_effects"], ["Fullscreen", "toggle_fullscreen"], ["Settings", "settings"],
        ["Edit configuration file", "open_config"], ["Reload configuration", "reload_config"], ["Close window", "close_window"]]

    function show() {
        open = true
        input.text = ""
        filter()
        input.forceActiveFocus()
    }
    function hide() { if (open) { open = false; win.refocus() } }
    function all() {
        const l = actions.map(a => ({ title: a[0], action: a[1], hint: Config.shortcutFor(a[1]) }))
        for (const k of Config.looks()) l.push({ title: "Look: " + k.title, action: "look:" + k.name, hint: "" })
        for (const [n, t] of [["top", "top"], ["bottom", "bottom"], ["left", "left (vertical)"], ["right", "right (vertical)"]])
            l.push({ title: "Tabs: " + t, action: "set:tab-position=" + n, hint: "" })
        for (const t of ["auto"].concat(Config.themes())) l.push({ title: "Colors: " + t, action: "set:theme=" + t, hint: "" })
        return l
    }
    // Letters in order; consecutive ones and word starts count for more.
    function score(text, q) {
        text = text.toLowerCase()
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
        const q = input.text.toLowerCase()
        let l = all()
        if (q) l = l.map(e => ({ e: e, s: score(e.title, q) })).filter(e => e.s >= 0).sort((a, b) => b.s - a.s).map(e => e.e)
        hits = l.slice(0, 200)
        list.currentIndex = 0
    }
    function run(i) {
        const h = hits[i]
        hide()
        if (h) win.perform(h.action)
    }

    MouseArea { anchors.fill: parent; onClicked: palette.hide(); onWheel: {} }
    Rectangle {
        id: box
        width: Math.min(560, parent.width - 40)
        height: Math.min(56 + list.contentHeight + 10, 420, parent.height - 60)
        anchors.horizontalCenter: parent.horizontalCenter
        y: Math.min(80, parent.height * 0.1)
        radius: 12
        color: Qt.tint(Config.background, Qt.alpha(Config.foreground, 0.07))
        border.color: Qt.alpha(Config.foreground, 0.22)
        MouseArea { anchors.fill: parent }

        TextInput {
            id: input
            x: 20; y: 18; width: parent.width - 40
            color: Config.foreground
            selectionColor: Config.accent
            font { family: Config.opts.fontFamily; pixelSize: 15 }
            onTextEdited: palette.filter()
            Keys.onEscapePressed: palette.hide()
            Keys.onReturnPressed: palette.run(list.currentIndex)
            Keys.onUpPressed: list.decrementCurrentIndex()
            Keys.onDownPressed: list.incrementCurrentIndex()
            Text { visible: !input.text; text: "Type a command, look or color theme"; color: Config.foreground; opacity: 0.4; font: input.font }
        }
        Rectangle { x: 1; y: 52; width: parent.width - 2; height: 1; color: Qt.alpha(Config.foreground, 0.14) }
        ListView {
            id: list
            anchors { fill: parent; topMargin: 57; margins: 6 }
            clip: true
            model: palette.hits
            highlightMoveDuration: 0
            highlight: Rectangle { radius: 7; color: Qt.alpha(Config.accent, 0.2) }
            delegate: Item {
                id: entry
                required property var modelData
                required property int index
                width: list.width; height: 32
                Text {
                    x: 14; anchors.verticalCenter: parent.verticalCenter
                    text: entry.modelData.title
                    color: Config.foreground
                    font { family: Config.opts.fontFamily; pixelSize: 13 }
                }
                Text {
                    anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                    text: entry.modelData.hint
                    color: Config.foreground
                    opacity: 0.5
                    font { family: Config.opts.fontFamily; pixelSize: 12 }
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
