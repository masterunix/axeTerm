// axeTerm - a window full of tabs. GPL-3.0-or-later.
import QtQuick
import QtQuick.Window
import AxeTerm

Window {
    id: win
    property string startDirectory: ""
    property string command: ""
    property var restoreState: null
    property string fixedTitle: ""
    property bool hold: false
    property int current: 0
    property bool closing: false
    readonly property var page: current >= 0 && tabs.count > current ? tabs.get(current).page : null
    readonly property var term: page && page.current ? page.current.term : null
    readonly property alias tabModel: tabs
    readonly property var cfg: term ? term.config : Config // the window looks like the pane in use

    width: Config.opts.windowWidth
    height: Config.opts.windowHeight
    minimumWidth: 200
    minimumHeight: 120
    visible: true
    title: fixedTitle ? fixedTitle : !page ? "axeTerm" : cfg.opts.windowTitle && page.current ? page.current.fill(cfg.opts.windowTitle) : page.title
    color: cfg.opts.backgroundOpacity < 1 ? "transparent" : cfg.background
    flags: Config.opts.windowDecoration ? Qt.Window : Qt.Window | Qt.FramelessWindowHint

    // What the palette offers and the settings give shortcuts to.
    readonly property var actions: [
        ["New tab", "new_tab"], ["New tab with a profile…", "profiles"], ["New tab on this computer", "new_local_tab"], ["Log in to a server…", "ssh"], ["Open tmux with its windows as tabs", "tmux"], ["Detach from tmux", "tmux_detach"], ["Next tab", "next_tab"], ["Previous tab", "previous_tab"], ["Last tab", "last_tab"],
        ["Rename tab", "rename_tab"], ["Color of tab…", "pick_tab_color"], ["Remove color of tab", "tab_color:"],
        ["Duplicate tab", "duplicate_tab"], ["Move tab left", "move_tab_left"], ["Move tab right", "move_tab_right"],
        ["Close tab", "close_tab"], ["Close other tabs", "close_other_tabs"], ["Close tabs after this one", "close_tabs_after"],
        ["Reopen closed tab", "reopen_tab"], ["Show all tabs", "tab_overview"],
        ["Save windows as…", "save_arrangement"], ["Open saved windows…", "restore_arrangement"], ["New window", "new_window"], ["Close window", "close_window"],
        ["Split right", "split_right"], ["Split down", "split_down"], ["Split left", "split_left"], ["Split up", "split_up"], ["Close pane", "close_pane"],
        ["Zoom pane", "toggle_zoom"], ["Equalize panes", "equalize_panes"],
        ["Move divider left", "resize_split:left"], ["Move divider right", "resize_split:right"],
        ["Move divider up", "resize_split:up"], ["Move divider down", "resize_split:down"], ["Type in all panes at once", "toggle_broadcast"],
        ["Next pane", "next_pane"], ["Previous pane", "previous_pane"], ["Pane to the left", "focus_left"],
        ["Pane to the right", "focus_right"], ["Pane above", "focus_up"], ["Pane below", "focus_down"],
        ["Copy", "copy"], ["Paste", "paste"], ["Paste selection", "paste_selection"], ["Paste as one quoted word", "paste_escaped"],
        ["Paste slowly", "paste_slowly"], ["Paste history", "paste_history"], ["Command history", "command_history"], ["Complete a word from the screen", "autocomplete"],
        ["Select with the keyboard", "copy_mode"], ["Write a command in a box", "composer"], ["Select all", "select_all"],
        ["Copy output of last command", "copy_last_output"], ["Ask AI", "ai_ask"], ["Explain with AI", "ai_explain"], ["Fix the last command with AI", "ai_fix"], ["Describe a command to AI", "ai_command"],
        ["Show all agents", "agents"], ["Go to the agent that needs you", "next_agent"],
        ["Find", "search"], ["Find selection", "search_selection"], ["Find in every tab", "search_all"], ["Copy title", "copy_title"], ["Copy folder path", "copy_path"], ["Open folder", "open_folder"],
        ["Save output to a file", "save_output"], ["Start or stop logging", "toggle_logging"], ["Alert when this command ends", "alert_when_done"],
        ["Jump to previous prompt", "previous_prompt"], ["Jump to next prompt", "next_prompt"],
        ["Mark this line", "set_mark"], ["Previous mark", "previous_mark"], ["Next mark", "next_mark"],
        ["Scroll page up", "scroll_page_up"], ["Scroll page down", "scroll_page_down"],
        ["Scroll to top", "scroll_top"], ["Scroll to bottom", "scroll_bottom"],
        ["Scroll line up", "scroll_lines:-1"], ["Scroll line down", "scroll_lines:1"],
        ["Clear scrollback", "clear"], ["Reset terminal", "reset"],
        ["Larger text", "increase_font"], ["Smaller text", "decrease_font"], ["Default text size", "reset_font"],
        ["Next look", "next_look"], ["Text color…", "pick_text_color"], ["Screen color…", "pick_screen_color"],
        ["Toggle effects", "toggle_effects"], ["Toggle status bar", "toggle_status_bar"], ["Toggle tab bar", "toggle_tab_bar"],
        ["Toggle title bar", "toggle_decoration"], ["Toggle see-through background", "toggle_opacity"],
        ["Read-only pane", "toggle_read_only"], ["Mouse for programs", "toggle_mouse_reporting"], ["Maximize", "toggle_maximize"], ["Inspector", "inspector"], ["Fullscreen", "toggle_fullscreen"], ["Command palette", "command_palette"],
        ["Settings", "settings"], ["Keyboard shortcuts…", "settings:keys"], ["Edit configuration file", "open_config"], ["Reload configuration", "reload_config"]]

    ListModel { id: tabs; dynamicRoles: true }

    property var closed: []        // tabs that can be reopened, the latest last
    property var parted: []        // closed a moment ago, and still alive: { page, at, until }
    readonly property alias finished: picture
    property var clips: []         // copied here, the latest first; only in memory
    property var commands: []      // run here, likewise
    // Everything found in any pane of any tab
    function searchAll() {
        palette.choose("Find in every tab", [], q => {
            const l = []
            if (q.length < 2) return l
            for (let i = 0; i < tabs.count; ++i)
                for (const p of tabs.get(i).page.panes)
                    for (const line of p.term.find(q, 50))
                        l.push({ title: line, hint: "tab " + (i + 1), run: () => {
                            for (let k = 0; k < tabs.count; ++k) if (tabs.get(k).page.panes.includes(p)) { selectTab(k); page.focusPane(p) }
                            search.show(p.term); search.look(q)
                        } })
            return l.slice(0, 300)
        })
    }
    property real clearness: 1     // the opacity to return to

    Component.onCompleted: {
        if (Config.opts.windowState === "maximized") showMaximized()
        else if (Config.opts.windowState === "fullscreen") showFullScreen()
        if (restoreState && restoreState.tabs && restoreState.tabs.length) {
            for (const t of restoreState.tabs) if (t) addPage().restore(t)
            selectTab(Math.max(0, Math.min(restoreState.current || 0, tabs.count - 1)))
        }
        if (!tabs.count) { newTab(startDirectory, command); if (hold) term.hold = true }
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
    function addPage(at) {
        const p = pageComponent.createObject(area)
        p.emptied.connect(() => removePage(p))
        p.painted.connect(effects.poke)
        p.paneCreated.connect(pane => wire(p, pane))
        if (at === undefined || at >= tabs.count) tabs.append({ page: p })
        else { tabs.insert(at, { page: p }); if (current >= at) ++current }
        return p
    }
    // ---- tmux
    function pageOf(tm, id) { for (let i = 0; i < tabs.count; ++i) { const p = tabs.get(i).page; if (p.tmux === tm && p.tmuxWindow === id) return i } return -1 }
    property var gates: []
    function fitTmux() { for (const tm of gates) { for (let i = 0; i < tabs.count; ++i) { const p = tabs.get(i).page; if (p.tmux === tm && (p.visible || !page || page.tmux !== tm)) { const c = p.cells(area.width, area.height); tm.resize(c.width, c.height); break } } } }
    function attachTmux(tm) {
        gates = gates.concat([tm])
        tm.windowAdded.connect((id, name, layout, active) => {
            const before = current
            const p = addPage()
            p.tmux = tm; p.tmuxWindow = id; p.tmuxName = name
            p.follow(layout)
            selectTab(active || before < 0 ? tabs.count - 1 : before)
            Qt.callLater(fitTmux)
        })
        tm.windowChanged.connect((id, layout) => { const i = pageOf(tm, id); if (i >= 0) { tabs.get(i).page.follow(layout); Qt.callLater(fitTmux) } })
        tm.windowRenamed.connect((id, name) => { const i = pageOf(tm, id); if (i >= 0) tabs.get(i).page.tmuxName = name })
        tm.windowChosen.connect(id => { const i = pageOf(tm, id); if (i >= 0 && i !== current && page && page.tmux === tm) selectTab(i) })
        tm.paneChosen.connect((id, pane) => { const i = pageOf(tm, id); if (i < 0) return; const p = tabs.get(i).page, q = p.panes.find(q => q.tmuxPane === pane); p.tmuxChosen = pane; if (q && p.current !== q) { p.current = q; if (p.visible) q.forceActiveFocus() } })
        const drop = i => { const p = tabs.get(i).page; p.tmux = null; removePage(p) }
        tm.windowClosed.connect(id => { const i = pageOf(tm, id); if (i >= 0) drop(i) })
        tm.finished.connect(reason => {
            gates = gates.filter(g => g !== tm)
            for (let i = tabs.count - 1; i >= 0; --i) if (tabs.get(i).page.tmux === tm) drop(i)
            say(reason ? "tmux: " + reason : "Detached from tmux")
        })
    }
    function wire(p, pane) {
        const t = pane.term
        t.tmuxStarted.connect(tm => attachTmux(tm))
        t.notification.connect((title, body) => notify(p, title || "axeTerm", body))
        t.commandFinished.connect((code, secs) => {
            const limit = Config.opts.notifyAfter
            if (pane.alertWhenDone) {
                pane.alertWhenDone = false
                App.notify(code ? "Command failed (" + code + ")" : "Command finished", p.title)
                return
            }
            if (limit > 0 && secs >= limit)
                notify(p, code ? "Command failed (" + code + ")" : "Command finished", p.title + " after " + (secs < 90 ? secs + " s" : Math.round(secs / 60) + " min"))
        })
        t.pasteNeedsConfirmation.connect(text => ask("Paste several lines?", text.length > 400 ? text.slice(0, 400) + "…" : text, "Paste", () => t.pasteText(text, true)))
        t.contextMenuRequested.connect((x, y) => { const at = t.mapToItem(null, x, y); menu.popup(at.x, at.y) })
        t.copied.connect(text => { if (text.trim()) win.clips = [text].concat(win.clips.filter(c => c !== text)).slice(0, 30) })
        t.commandStarted.connect(c => win.commands = [c].concat(win.commands.filter(o => o !== c)).slice(0, 500))
        t.said.connect(text => say(text))
        t.uploadAsked.connect(files => ask("Upload to " + t.sshHost + "?", files.map(f => f.split("/").pop()).join("\n") + (t.cwd ? "\n\ninto " + t.cwd : ""), "Upload", () => t.upload(files)))
        t.agentTurned.connect((from, to) => {
            if (!Config.opts.aiNotify || !["waiting", "done", "failed"].includes(to) || (from === "" && to === "done")) return
            if (win.active && p === win.page) return
            const a = t.agent
            App.notify((a.task || p.title) + (to === "waiting" ? ": waits for you" : to === "failed" ? ": failed" : ": done"), a.message || a.detail)
            if (!win.active) win.alert(0)
        })
        t.inputBlocked.connect(() => say("This pane is read-only"))
        t.bell.connect(() => { App.playBell(Config.opts.bellSound); if (!win.active && Config.opts.bellAttention) win.alert(0); if (!p.visible) p.attention = true })
    }
    function notify(p, title, body) {
        if (win.active && p === win.page && !Config.opts.notifyFocused) return
        App.notify(title, body)
    }
    function newTab(dir, cmd, profile) {
        const from = dir || (term && Config.opts.tabInheritDirectory ? term.currentDirectory() : "")
        const at = Config.opts.tabNewPosition === "current" && tabs.count ? current + 1 : tabs.count
        const size = term && Config.opts.inheritFontSize && term.fontSize !== Config.opts.fontSize ? term.fontSize : 0
        const same = profile ?? (term ? term.profile : undefined)
        const p = addPage(at)
        selectTab(at)
        p.open(from, cmd, same)
        if (size) p.current.term.fontSize = size
        p.focusPane(p.current)
    }
    // A closed tab keeps running out of sight for a few seconds, so that
    // reopening it brings back the real thing.
    function part(p) {
        const secs = Config.opts.undoTimeout
        for (let i = 0; i < tabs.count; ++i) {
            if (tabs.get(i).page !== p) continue
            if (secs <= 0 || tabs.count === 1) return false
            const left = i === current && Config.opts.tabCloseFocus === "left"
            const next = i < current || current === tabs.count - 1 || left ? current - 1 : current
            parted = parted.concat([{ page: p, at: i, until: Date.now() + secs * 1000 }])
            p.visible = false
            tabs.remove(i)
            current = -1
            selectTab(Math.max(0, next))
            undoTimer.restart()
            return true
        }
        return false
    }
    function shut(p) { p.last = p.last || p.save(); for (const q of p.panes.slice()) p.closePane(q) }
    Timer {
        id: undoTimer
        interval: 250; repeat: true
        onTriggered: {
            const now = Date.now()
            for (const d of win.parted.slice()) if (d.until <= now) win.shut(d.page)
            if (!win.parted.length) stop()
        }
    }
    function removePage(p) {
        if (parted.some(d => d.page === p)) { // its time was up, or its shell ended
            parted = parted.filter(d => d.page !== p)
            if (p.last) closed = closed.concat([p.last]).slice(-20)
            p.destroy()
            return
        }
        for (let i = 0; i < tabs.count; ++i) {
            if (tabs.get(i).page !== p) continue
            const left = i === current && Config.opts.tabCloseFocus === "left"
            const next = i < current || current === tabs.count - 1 || left ? current - 1 : current
            if (p.last) closed = closed.concat([p.last]).slice(-20)
            if (tabs.count === 1) { closing = true; close(); return }
            tabs.remove(i)
            p.destroy()
            current = -1
            selectTab(Math.max(0, next))
            return
        }
    }
    function closeTab(i) {
        const tm = tabs.get(i).page.tmux
        if (tm) { tm.run("kill-window -t " + tabs.get(i).page.tmuxWindow); return }
        const p = tabs.get(i).page, go = () => { if (!part(p)) shut(p) }
        const busy = busyList(p.panes)
        if (Config.opts.confirmClose && busy.length) ask("Close this tab?", "Still running: " + busy.join(", "), "Close", go)
        else go()
    }
    // Several at once, asking once.
    function closeTabs(which) {
        const pages = []
        for (let i = 0; i < tabs.count; ++i) if (which(i)) pages.push(tabs.get(i).page)
        if (!pages.length) return
        const go = () => { for (const p of pages) if (!part(p)) shut(p) }
        const busy = busyList([].concat(...pages.map(p => p.panes)))
        if (Config.opts.confirmClose && busy.length) ask("Close " + pages.length + (pages.length > 1 ? " tabs?" : " tab?"), "Still running: " + busy.join(", "), "Close", go)
        else go()
    }
    function reopenTab() {
        if (parted.length) {
            const d = parted[parted.length - 1], at = Math.min(d.at, tabs.count)
            parted = parted.slice(0, -1)
            if (at >= tabs.count) tabs.append({ page: d.page })
            else { tabs.insert(at, { page: d.page }); if (current >= at) ++current }
            selectTab(at)
            return
        }
        if (!closed.length) { say("No closed tab to reopen"); return }
        const state = closed[closed.length - 1]
        closed = closed.slice(0, -1)
        addPage().restore(state)
        selectTab(tabs.count - 1)
    }
    function tabMenu(x, y) {
        menu.show(x, y, [["Rename", "rename_tab", true], ["Color…", "pick_tab_color", true], ["Remove color", "tab_color:", page.ownTint !== ""], ["Duplicate", "duplicate_tab", true], null,
            ["Move left", "move_tab_left", current > 0], ["Move right", "move_tab_right", current < tabs.count - 1], null,
            ["Reopen closed tab", "reopen_tab", closed.length + parted.length > 0], ["Close others", "close_other_tabs", tabs.count > 1],
            ["Close tabs after this one", "close_tabs_after", current < tabs.count - 1], ["Close", "close_tab", true]])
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
        if (tabs.get(i).page.tmux) tabs.get(i).page.tmux.run("select-window -t " + tabs.get(i).page.tmuxWindow)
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
    function pickColor(title, color, then, back) { colors.show(title, color, then, back) }
    // For an option: cancelling leaves the file without it if it had none.
    function pickOption(key, title, color, then) {
        const had = Config.isSet(key)
        pickColor(title, color, then || (c => Config.set(key, String(c))), had ? null : () => Config.unset(key))
    }
    function choose(text, entries, live) { palette.choose(text, entries, live) }
    function say(text) { toast.show(text) }
    function ask(title, body, verb, then) { dialog.show(title, body, verb, then) }

    function perform(spec) {
        const cut = spec.indexOf(":")
        const name = cut < 0 ? spec : spec.slice(0, cut), arg = cut < 0 ? "" : spec.slice(cut + 1)
        const t = term
        switch (name) {
        case "tmux_detach": { const tm = page.tmux || gates[0]; if (tm) tm.detach(); else toast.show("tmux is not attached"); break }
        case "tmux": newTab("", arg ? "tmux -CC new-session -A -s \"" + arg.replace(/["\\]/g, "") + "\"" : "tmux -CC new-session -A -s main"); break
        case "new_tab": if (page && page.tmux && !arg) page.tmux.run("new-window -c '#{pane_current_path}'"); else newTab(arg, !arg && t && Config.opts.sshSplits ? t.sshCommand() : ""); break
        case "profile": newTab("", "", arg); break
        case "set_profile": t.profile = arg; toast.show(arg ? "This pane uses the profile " + arg : "This pane uses the main settings"); break
        case "profiles": palette.choose("Open a tab with a profile", [["Main settings", ""]].concat(Config.profiles().map(n => [n, n])).map(([title, n]) => ({ title: title, hint: "", run: () => newTab("", "", n) }))); break
        case "new_local_tab": newTab("", ""); break
        case "ssh": if (arg) newTab("", App.sshCommand(arg)); else palette.choose("Which server? A name, or user@server", [], q => (q.trim() && !App.sshHosts().includes(q.trim()) ? [q.trim()] : []).concat(App.sshHosts().filter(h => h.includes(q.trim()))).map(h => ({ title: h, hint: "", run: () => perform("ssh:" + h) }))); break
        case "new_window": App.newWindow(t && Config.opts.windowInheritDirectory ? t.currentDirectory() : ""); break
        case "close_pane": closePane(); break
        case "close_tab": closeTab(current); break
        case "close_window": close(); break
        case "quit": App.quitAll(); break
        case "next_tab": selectTab((current + 1) % tabs.count); break
        case "previous_tab": selectTab((current + tabs.count - 1) % tabs.count); break
        case "goto_tab": selectTab(Number(arg) - 1); break
        case "last_tab": selectTab(tabs.count - 1); break
        case "rename_tab": if (strip.visible) strip.renaming = current; break
        case "pick_tab_color": { const p = page; { const was = p.ownTint; pickColor("Color of tab", p.tint || cfg.accent, c => p.ownTint = String(c), () => p.ownTint = was) } break }
        case "tab_color": page.ownTint = arg; break
        case "duplicate_tab": { const s = page.save(); addPage(current + 1).restore(s); selectTab(current + 1); break }
        case "reopen_tab": reopenTab(); break
        case "move_tab_left": if (current > 0) moveTab(current, current - 1); break
        case "move_tab_right": if (current < tabs.count - 1) moveTab(current, current + 1); break
        case "close_other_tabs": closeTabs(i => i !== current); break
        case "close_tabs_after": closeTabs(i => i > current); break
        case "run": newTab("", arg); break
        case "split_left": page.split(true, "", true); break
        case "split_up": page.split(false, "", true); break
        case "resize_split": {
            const [way, by] = arg.split(","), n = Number(by) || 40
            page.resize(way === "left" ? -n : way === "right" ? n : 0, way === "up" ? -n : way === "down" ? n : 0)
            break
        }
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
        case "ai_ask": aiPanel.open && !arg ? aiPanel.hide() : aiPanel.show("ask"); if (arg) aiPanel.ask(arg, arg); break
        case "ai_command": aiPanel.show("command"); break
        case "ai_explain": aiPanel.explain(); break
        case "ai_fix": aiPanel.fix(); break
        case "agents": agentList.open ? agentList.hide() : agentList.show(); break
        case "next_agent": { const id = Api.nextAgent(); if (id) Api.reveal(id); else toast.show("No agent needs you"); break }
        case "plugin": { const [name, id] = [arg.slice(0, arg.indexOf(":")), arg.slice(arg.indexOf(":") + 1)]; Api.runCommand(name, id, t ? t.paneId : ""); break }
        case "copy_mode": t.startCopyMode(); break
        case "adjust_selection": t.adjustSelection(arg); break
        case "set_mark": t.setMark(); toast.show("Marked this line"); break
        case "previous_mark": if (!t.jumpMark(-1)) toast.show("No mark above"); break
        case "next_mark": if (!t.jumpMark(1)) toast.show("No mark below"); break
        case "paste_slowly": t.pasteSlowly(); break
        case "paste_history": palette.choose("Paste something copied earlier", clips.map(c => ({ title: c.replace(/\s+/g, " ").slice(0, 200), hint: "", run: () => t.pasteText(c) }))); break
        case "command_history": palette.choose("Type a command again", commands.map(c => ({ title: c.replace(/\s+/g, " "), hint: "", run: () => t.pasteText(c) }))); break
        case "autocomplete": {
            const word = t.wordAtCursor(), l = t.completions()
            if (!l.length) toast.show("Nothing here begins like that")
            else palette.choose("Complete \"" + word + "\"", l.map(w => ({ title: w, hint: "", run: () => t.pasteText(w.slice(word.length)) })))
            break
        }
        case "search_all": searchAll(); break
        case "composer": composer.open ? composer.hide() : composer.show(); break
        case "tab_overview": overview.open ? overview.hide() : overview.show(); break
        case "inspector": inspector.visible = !inspector.visible; break
        case "save_arrangement": if (arg) { App.saveArrangement(arg); toast.show("Saved the windows as " + arg) } else palette.choose("Name these windows, then press Enter", [], q => q.trim() ? [{ title: "Save as " + q.trim(), hint: "", run: () => perform("save_arrangement:" + q.trim()) }] : []); break
        case "restore_arrangement":
            if (arg) { if (!App.restoreArrangement(arg)) toast.show("There is no arrangement called " + arg) }
            else if (!App.arrangements().length) toast.show("No arrangement saved yet")
            else palette.choose("Open saved windows", App.arrangements().map(n => ({ title: n, hint: "", action: "restore_arrangement:" + n })))
            break
        case "chain": for (const a of arg.split("|")) perform(a.trim()); break
        case "ignore": break
        case "paste_escaped": t.pasteEscaped(); break
        case "copy_title": App.copyText(page.title); toast.show("Copied the title"); break
        case "copy_path": App.copyText(t.currentDirectory()); toast.show("Copied " + t.currentDirectory()); break
        case "open_folder": App.openFolder(t.currentDirectory()); break
        case "save_output": { const f = t.saveOutput(); toast.show(f ? "Saved " + f : "The output could not be saved"); break }
        case "toggle_logging": { const f = t.toggleLog(); toast.show(f ? "Logging to " + f : t.logging ? "" : "Logging stopped"); break }
        case "alert_when_done": page.current.alertWhenDone = !page.current.alertWhenDone; break
        case "toggle_read_only": t.readOnly = !t.readOnly; break
        case "toggle_mouse_reporting": t.mouseReporting = !t.mouseReporting; toast.show(t.mouseReporting ? "Programs get the mouse" : "The mouse only selects"); break
        case "toggle_status_bar": Config.set("status-bar", !Config.opts.statusBar); break
        case "toggle_tab_bar": Config.set("tab-bar", Config.opts.tabBar === "never" ? "always" : "never"); break
        case "toggle_decoration": Config.set("window-decoration", !Config.opts.windowDecoration); break
        case "toggle_opacity": {
            const now = Config.opts.backgroundOpacity
            if (now < 1) clearness = now
            Config.set("background-opacity", now < 1 ? 1 : clearness < 1 ? clearness : 0.85)
            break
        }
        case "toggle_maximize": visibility === Window.Maximized ? showNormal() : showMaximized(); break
        case "scroll_lines": t.scrollLines(Number(arg)); break
        case "set_font_size": t.setPointSize(Number(arg)); break
        case "set_tab_title": page.customTitle = arg; break
        case "search_selection": { const s = t.selectedText().split("\n")[0]; search.show(t); if (s) search.look(s); break }
        case "esc": t.sendEscaped("\\e" + arg); break
        case "csi": t.sendEscaped("\\e[" + arg); break
        case "select_all": t.selectAll(); break
        case "copy_last_output": toast.show(t.copyLastOutput() ? "Copied the last command's output" : "No finished command found (needs shell integration)"); break
        case "search": search.show(t); if (arg) search.look(arg); break
        case "command_palette": palette.open ? palette.hide() : palette.show(); break
        case "settings":
            if (arg) { settings.section = Math.max(0, settings.names.indexOf(arg)); settings.show() }
            else if (settings.open) settings.hide()
            else settings.show()
            break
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
        target: Api
        function holder(pane) {
            for (let i = 0; i < tabs.count; ++i) for (const q of tabs.get(i).page.panes) if (q.term === pane) return [i, q]
            return null
        }
        function onRevealPane(pane) {
            const at = holder(pane)
            if (!at) return
            win.show(); win.raise(); win.requestActivate()
            win.selectTab(at[0])
            win.page.focusPane(at[1])
        }
        function onPerformIn(pane, action) { const at = holder(pane); if (at) { win.selectTab(at[0]); win.page.focusPane(at[1]); win.perform(action) } }
        function onSaid(text) { if (win.active || win === App.frontWindow()) toast.show(text) }
    }
    Connections {
        target: App
        function onAction(window, spec) { if (window === win) win.perform(spec) }
    }
    Connections {
        target: Config
        function onChanged() { if (Config.errors.length) toast.show(Config.errors[0]) }
    }

    Item { // the finished picture, for shaders of the user's own
    id: picture
    anchors.fill: parent
    Item { // everything the effects apply to
        id: stage
        // Whole pixels, or the soft picture would be stretched twice.
        width: effects.soft ? Math.floor(parent.width) : parent.width
        height: effects.soft ? Math.floor(parent.height) : parent.height

        Item {
            id: area
            onWidthChanged: Qt.callLater(win.fitTmux)
            onHeightChanged: Qt.callLater(win.fitTmux)
            anchors {
                fill: parent
                topMargin: strip.edge === "top" ? strip.reserved : 0
                bottomMargin: (strip.edge === "bottom" ? strip.reserved : 0) + (status.visible ? status.height : 0)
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
            width: vertical ? Math.round(implicitWidth) : parent.width
            height: vertical ? parent.height : implicitHeight
            x: edge === "right" ? parent.width - width : 0
            y: edge === "bottom" ? parent.height - height : 0
            glassy: effects.glassy
        }
        StatusBar {
            id: status
            visible: cfg.opts.statusBar
            glassy: effects.glassy
            pane: win.page ? win.page.current : null
            x: area.x; width: area.width
            y: area.y + area.height
        }
    }
    Component { id: pageComponent; TabPage { anchors.fill: parent; visible: false; opaque: effects.glassy; soft: effects.soft; res: effects.res; ratio: effects.ratio } }

    Effects { id: effects; width: stage.width; height: stage.height; content: stage; cfg: win.cfg; still: strip; still2: status }
    }
    Loader {
        anchors.fill: parent
        active: cfg.opts.customShader !== ""
        sourceComponent: CustomShaders { picture: win.finished; host: win; pane: win.term; ratio: effects.ratio }
    }
    Inspector { id: inspector; cfg: win.cfg; visible: false; term: win.term; anchors { left: parent.left; bottom: parent.bottom; margins: 16 } }

    SearchBar {
        id: search
        cfg: win.cfg
        anchors { top: parent.top; right: parent.right; topMargin: (strip.edge === "top" ? strip.reserved : 0) + 10; rightMargin: (strip.edge === "right" ? strip.reserved : 0) + 18 }
        onClosed: win.refocus()
    }
    Composer { id: composer; win: win }
    AiPanel { id: aiPanel; win: win }
    Agents { id: agentList; win: win }
    Overview { id: overview; win: win }
    SettingsPanel { id: settings; win: win }
    CommandPalette { id: palette; win: win }
    ContextMenu { id: menu; win: win }
    ColorPicker { id: colors; cfg: win.cfg }
    ConfirmDialog { id: dialog; cfg: win.cfg; onDone: win.refocus() }

    Rectangle {
        id: toast
        readonly property alias said: toastText.text
        function show(text) { toastText.text = text; opacity = 1; toastTimer.restart() }
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 28 }
        width: Math.min(parent.width - 40, toastText.implicitWidth + 28); height: 34; radius: 17
        color: Qt.tint(cfg.background, Qt.alpha(cfg.foreground, 0.16))
        opacity: 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 160 } }
        Timer { id: toastTimer; interval: 1900; onTriggered: toast.opacity = 0 }
        Text { id: toastText; anchors.centerIn: parent; width: Math.min(implicitWidth, win.width - 68); elide: Text.ElideRight; textFormat: Text.PlainText; color: cfg.foreground; font { family: cfg.opts.fontFamily; pixelSize: 12 } }
    }
}
