// itCRT - a window full of tabs. GPL-3.0-or-later.
import QtQuick
import QtQuick.Window
import ItCRT

Window {
    id: win
    property string startDirectory: ""
    property string command: ""
    property var restoreState: null
    property int current: 0
    property bool closing: false
    readonly property var page: current >= 0 && tabs.count > current ? tabs.get(current).page : null
    readonly property var term: page && page.current ? page.current.term : null
    readonly property alias tabModel: tabs

    width: Config.opts.windowWidth
    height: Config.opts.windowHeight
    minimumWidth: 200
    minimumHeight: 120
    visible: true
    title: page ? page.title : "itCRT"
    color: Config.opts.backgroundOpacity < 1 ? "transparent" : Config.background
    flags: Config.opts.windowDecoration ? Qt.Window : Qt.Window | Qt.FramelessWindowHint

    ListModel { id: tabs; dynamicRoles: true }

    Component.onCompleted: {
        if (restoreState && restoreState.tabs && restoreState.tabs.length) {
            for (const t of restoreState.tabs) if (t) addPage().restore(t)
            selectTab(Math.max(0, Math.min(restoreState.current || 0, tabs.count - 1)))
        }
        if (!tabs.count) newTab(startDirectory, command)
    }
    onClosing: e => {
        const busy = busyList(null)
        if (!closing && Config.opts.confirmClose && busy.length) {
            e.accepted = false
            ask("Close this window?", "Still running: " + busy.join(", "), "Close", () => { win.closing = true; win.close() })
            return
        }
        App.windowClosed(win)
    }

    function state() {
        const l = []
        for (let i = 0; i < tabs.count; ++i) l.push(tabs.get(i).page.save())
        return { tabs: l, current: current }
    }
    function busyList(only) {
        const l = []
        for (let i = 0; i < tabs.count; ++i)
            for (const p of tabs.get(i).page.panes)
                if ((!only || only.includes(p)) && p.term.busyProcess()) l.push(p.term.busyProcess())
        return l
    }
    function addPage() {
        const p = pageComponent.createObject(area)
        p.emptied.connect(() => removePage(p))
        p.painted.connect(effects.poke)
        p.paneCreated.connect(pane => wire(p, pane))
        tabs.append({ page: p })
        return p
    }
    function wire(p, pane) {
        const t = pane.term
        t.notification.connect((title, body) => notify(p, title || "itCRT", body))
        t.commandFinished.connect((code, secs) => {
            const limit = Config.opts.notifyAfter
            if (limit > 0 && secs >= limit)
                notify(p, code ? "Command failed (" + code + ")" : "Command finished", p.title + " after " + (secs < 90 ? secs + " s" : Math.round(secs / 60) + " min"))
        })
        t.pasteNeedsConfirmation.connect(text => ask("Paste several lines?", text.length > 400 ? text.slice(0, 400) + "…" : text, "Paste", () => t.pasteText(text, true)))
        t.contextMenuRequested.connect((x, y) => { const at = t.mapToItem(null, x, y); menu.popup(at.x, at.y) })
        t.bell.connect(() => { if (!win.active) win.alert(0); if (!p.visible) p.attention = true })
    }
    function notify(p, title, body) {
        if (win.active && p === win.page) return
        App.notify(title, body)
    }
    function newTab(dir, cmd) {
        const from = dir || (term ? term.currentDirectory() : "")
        const p = addPage()
        selectTab(tabs.count - 1)
        p.open(from, cmd)
        p.focusPane(p.current)
    }
    function removePage(p) {
        for (let i = 0; i < tabs.count; ++i) {
            if (tabs.get(i).page !== p) continue
            const next = i < current || current === tabs.count - 1 ? current - 1 : current
            if (tabs.count === 1) { closing = true; close(); return }
            tabs.remove(i)
            p.destroy()
            current = -1
            selectTab(Math.max(0, next))
            return
        }
    }
    function closeTab(i) {
        const p = tabs.get(i).page, go = () => { for (const q of p.panes.slice()) p.closePane(q) }
        const busy = busyList(p.panes)
        if (Config.opts.confirmClose && busy.length) ask("Close this tab?", "Still running: " + busy.join(", "), "Close", go)
        else go()
    }
    function closePane() {
        if (!page) return
        const p = page, q = p.current, busy = q.term.busyProcess()
        if (Config.opts.confirmClose && busy) ask("Close this pane?", "Still running: " + busy, "Close", () => p.closePane(q))
        else p.closePane(q)
    }
    function selectTab(i) {
        if (i < 0 || i >= tabs.count) return
        search.hide()
        current = i
        for (let k = 0; k < tabs.count; ++k) tabs.get(k).page.visible = k === i
        refocus()
    }
    function moveTab(from, to) {
        tabs.move(from, to, 1)
        if (current === from) current = to
        else if (from < current && to >= current) --current
        else if (from > current && to <= current) ++current
    }
    function refocus() { if (page && page.current) page.current.forceActiveFocus() }
    function pickColor(title, color, then) { colors.show(title, color, then) }
    function say(text) { toast.show(text) }
    function ask(title, body, verb, then) { dialog.show(title, body, verb, then) }

    function perform(spec) {
        const cut = spec.indexOf(":")
        const name = cut < 0 ? spec : spec.slice(0, cut), arg = cut < 0 ? "" : spec.slice(cut + 1)
        const t = term
        switch (name) {
        case "new_tab": newTab(arg); break
        case "new_window": App.newWindow(t ? t.currentDirectory() : ""); break
        case "close_pane": closePane(); break
        case "close_tab": closeTab(current); break
        case "close_window": close(); break
        case "quit": App.quitAll(); break
        case "next_tab": selectTab((current + 1) % tabs.count); break
        case "previous_tab": selectTab((current + tabs.count - 1) % tabs.count); break
        case "goto_tab": selectTab(Number(arg) - 1); break
        case "last_tab": selectTab(tabs.count - 1); break
        case "rename_tab": if (strip.visible) strip.renaming = current; break
        case "split_right": page.split(true); break
        case "split_down": page.split(false); break
        case "next_pane": page.cycle(1); break
        case "previous_pane": page.cycle(-1); break
        case "focus_left": page.focusTowards(-1, 0); break
        case "focus_right": page.focusTowards(1, 0); break
        case "focus_up": page.focusTowards(0, -1); break
        case "focus_down": page.focusTowards(0, 1); break
        case "toggle_zoom": page.toggleZoom(); break
        case "equalize_panes": page.equalize(); break
        case "toggle_broadcast": page.broadcast = !page.broadcast; toast.show(page.broadcast ? "Typing goes to every pane" : "Typing goes to one pane"); break
        case "copy": t.copy(); break
        case "paste": t.paste(); break
        case "paste_selection": t.pasteSelection(); break
        case "select_all": t.selectAll(); break
        case "copy_last_output": toast.show(t.copyLastOutput() ? "Copied the last command's output" : "No finished command found (needs shell integration)"); break
        case "search": search.show(t); break
        case "command_palette": palette.open ? palette.hide() : palette.show(); break
        case "settings": settings.open ? settings.hide() : settings.show(); break
        case "open_config": App.openConfig(); break
        case "reload_config": Config.reload(); toast.show("Configuration reloaded"); break
        case "increase_font": t.zoomFont(1); break
        case "decrease_font": t.zoomFont(-1); break
        case "reset_font": t.resetFont(); break
        case "previous_prompt": t.jumpPrompt(-1); break
        case "next_prompt": t.jumpPrompt(1); break
        case "scroll_top": t.scrollToEdge(true); break
        case "scroll_bottom": t.scrollToEdge(false); break
        case "scroll_page_up": t.scrollPages(-1); break
        case "scroll_page_down": t.scrollPages(1); break
        case "clear": t.clearScreen(); break
        case "reset": t.resetTerminal(); break
        case "toggle_fullscreen": visibility === Window.FullScreen ? showNormal() : showFullScreen(); break
        case "toggle_effects": Config.set("effects", !Config.opts.effects); break
        case "next_look": Config.nextLook(); toast.show(Config.looks().find(l => l.name === Config.opts.look)?.title ?? ""); break
        case "pick_text_color": pickColor("Text color", Config.color("text"), c => settings.colorize("text-color", c)); break
        case "pick_screen_color": pickColor("Screen color", Config.color("screen"), c => settings.colorize("screen-color", c)); break
        case "look": Config.applyLook(arg); break
        case "set": Config.set(arg.slice(0, arg.indexOf("=")), arg.slice(arg.indexOf("=") + 1)); break
        case "text": t.sendEscaped(arg); break
        case "screenshot": App.screenshot(win, arg); break
        default: toast.show("Unknown action: " + name)
        }
    }
    Connections {
        target: App
        function onAction(window, spec) { if (window === win) win.perform(spec) }
    }
    Connections {
        target: Config
        function onChanged() { if (Config.errors.length) toast.show(Config.errors[0]) }
    }

    Item { // everything the effects apply to
        id: stage
        anchors.fill: parent

        Item {
            id: area
            anchors {
                fill: parent
                topMargin: strip.edge === "top" ? strip.reserved : 0
                bottomMargin: strip.edge === "bottom" ? strip.reserved : 0
                leftMargin: strip.edge === "left" ? strip.reserved : 0
                rightMargin: strip.edge === "right" ? strip.reserved : 0
            }
        }
        TabStrip {
            id: strip
            win: win
            tabs: tabs
            current: win.current
            visible: Config.opts.tabBar === "always" || (Config.opts.tabBar === "auto" && tabs.count > 1)
            width: vertical ? implicitWidth : parent.width
            height: vertical ? parent.height : implicitHeight
            x: edge === "right" ? parent.width - width : 0
            y: edge === "bottom" ? parent.height - height : 0
        }
    }
    Component { id: pageComponent; TabPage { anchors.fill: parent; visible: false; opaque: effects.glassy } }

    Effects { id: effects; anchors.fill: parent; content: stage }

    SearchBar {
        id: search
        anchors { top: parent.top; right: parent.right; topMargin: (strip.edge === "top" ? strip.reserved : 0) + 10; rightMargin: (strip.edge === "right" ? strip.reserved : 0) + 18 }
        onClosed: win.refocus()
    }
    SettingsPanel { id: settings; win: win }
    CommandPalette { id: palette; win: win }
    ContextMenu { id: menu; win: win }
    ColorPicker { id: colors }
    ConfirmDialog { id: dialog; onDone: win.refocus() }

    Rectangle {
        id: toast
        function show(text) { toastText.text = text; opacity = 1; toastTimer.restart() }
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 28 }
        width: Math.min(parent.width - 40, toastText.implicitWidth + 28); height: 34; radius: 17
        color: Qt.tint(Config.background, Qt.alpha(Config.foreground, 0.16))
        opacity: 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 160 } }
        Timer { id: toastTimer; interval: 1900; onTriggered: toast.opacity = 0 }
        Text { id: toastText; anchors.centerIn: parent; width: Math.min(implicitWidth, win.width - 68); elide: Text.ElideRight; textFormat: Text.PlainText; color: Config.foreground; font { family: Config.opts.fontFamily; pixelSize: 12 } }
    }
}
