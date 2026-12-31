// axeTerm - a window full of tabs. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Window {
    id: win
    property string startDirectory: ""
    property string command: ""
    property var restoreState: null
    property string fixedTitle: ""
    property string appClass: "" // if not that of all windows
    onFixedTitleChanged: App.touch()
    property bool plainFrame: false // without a title bar, whatever the settings say
    property bool hold: false
    property int current: 0
    property bool closing: false
    property bool ended: false     // together with its last program
    property bool killed: false
    property string sessionId: ""  // under which the next start finds it
    property double used: 0        // when it was last in front
    property var kept: null // the one in front, while others go away around it
    readonly property var page: kept || (current >= 0 && tabs.count > current ? tabs.get(current).page : null)
    readonly property var term: page && page.current ? page.current.term : null
    readonly property alias tabModel: tabs
    readonly property var cfg: term ? term.config : Config // the window looks like the pane in use

    width: Config.opts.windowWidth
    height: Config.opts.windowHeight
    property size locked: Qt.size(0, 0) // the size it keeps
    minimumWidth: locked.width || 200
    minimumHeight: locked.height || 120
    maximumWidth: locked.width || 16777215
    maximumHeight: locked.height || 16777215
    property bool dropDown: false  // comes out of an edge of the screen
    visible: !dropDown
    onWidthChanged: App.touch()
    onHeightChanged: App.touch()
    onVisibilityChanged: App.touch()
    onCurrentChanged: App.touch()
    onFoldedChanged: App.touch()
    onBuriedChanged: App.touch()
    property int rung: 0 // bells while you were away
    onRungChanged: App.countBells()
    onActiveChanged: { if (active) { used = Date.now(); rung = 0 } App.touch(); settle() }
    function settle() { if (dropDown && !active && Config.opts.dropDownAutohide) leaving.restart(); else leaving.stop() }
    Timer { id: leaving; interval: 120; onTriggered: if (!win.active) win.hide() }
    title: App.quiet ? "axeterm-next" : fixedTitle ? fixedTitle : (rung && Config.opts.bellCount ? "(" + (rung > 98 ? "99+" : rung) + ") " : "") + ownTitle
    readonly property string ownTitle: !page ? "axeTerm" : cfg.opts.windowTitle && page.current ? page.current.fill(cfg.opts.windowTitle) : page.title
    color: cfg.opts.backgroundOpacity < 1 ? "transparent" : cfg.background
    readonly property bool blurs: cfg.opts.backgroundBlur && cfg.opts.backgroundOpacity < 1
    onBlursChanged: App.blurBehind(win, blurs)
    flags: dropDown ? Qt.Window | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint : Config.opts.windowDecoration && !plainFrame ? Qt.Window : Qt.Window | Qt.FramelessWindowHint

    // What the palette offers and the settings give shortcuts to.
    readonly property var actions: [
        ["New tab", "new_tab"], ["New tab with a profile…", "profiles"], ["New tab on this computer", "new_local_tab"], ["New tab on the same server", "new_tab_there"], ["Split on the same server", "split_there:right"], ["Log in to a server…", "ssh"], ["Open tmux with its windows as tabs", "tmux"], ["Detach from tmux", "tmux_detach"], ["Sessions and windows of tmux…", "tmux_sessions"], ["Switch between tabs as last used", "switch_tab"], ["Lock the size of the window", "lock_size"], ["Pin or unpin tab", "pin_tab"], ["Choose all tabs", "choose_tabs"], ["Close the chosen tabs", "close_chosen_tabs"], ["Group the chosen tabs…", "group_chosen_tabs"], ["Next tab", "next_tab"], ["Previous tab", "previous_tab"], ["Tab used before this", "last_used_tab"], ["Keep the computer awake", "stay_awake"], ["Select what belongs together at the pointer", "smart_select"], ["Last tab", "last_tab"],
        ["Rename tab", "rename_tab"], ["Color of tab…", "pick_tab_color"], ["Remove color of tab", "tab_color:"],
        ["Duplicate tab", "duplicate_tab"], ["Move tab left", "move_tab_left"], ["Move tab right", "move_tab_right"],
        ["Close tab", "close_tab"], ["Close other tabs", "close_other_tabs"], ["Close tabs after this one", "close_tabs_after"],
        ["Reopen closed tab", "reopen_tab"], ["Show all tabs", "tab_overview"], ["Open quickly…", "open_quickly"], ["Recent folders…", "recent_folders"],
        ["Hide tab, keep it running", "bury_tab"], ["Hidden tabs…", "buried_tabs"], ["Restart the shell here", "restart"], ["Instant replay", "instant_replay"], ["Clear instant replay", "clear_replay"], ["Save a recording", "save_recording"], ["Play a recording…", "play_recording"], ["What programs switched…", "modes"], ["Download a file from the server…", "download"],
        ["Add a trigger…", "add_trigger"], ["Turn triggers on or off", "toggle_triggers"], ["New Python script…", "new_script"], ["Folder of the scripts", "scripts_folder"], ["Take a screenshot", "screenshot"],
        ["Print the screen", "print:screen"], ["Print the selection", "print:selection"], ["Print everything", "print:all"],
        ["Save windows as…", "save_arrangement"], ["Open saved windows…", "restore_arrangement"], ["New window", "new_window"], ["Close window", "close_window"], ["Reopen closed window", "reopen_window"], ["Restart axeTerm, programs go on", "restart_axeterm"],
        ["Split right", "split_right"], ["Split down", "split_down"], ["Split left", "split_left"], ["Split up", "split_up"], ["Close pane", "close_pane"],
        ["Zoom pane", "toggle_zoom"], ["Equalize panes", "equalize_panes"],
        ["Move divider left", "resize_split:left"], ["Move divider right", "resize_split:right"],
        ["Move divider up", "resize_split:up"], ["Move divider down", "resize_split:down"], ["Float pane, or put it back", "float_pane"], ["New floating pane", "new_float"], ["Show or hide floating panes", "toggle_floats"],
        ["Put tab into a group…", "group_tab"], ["Take tab out of its group", "ungroup_tab"], ["Put group into another group…", "nest_group"], ["Take group out of the other one", "unnest_group"], ["Fold or unfold group", "fold_group"], ["Type in all panes at once", "toggle_broadcast"], ["Type in all tabs at once", "toggle_broadcast_all"],
        ["Type in this pane together with others", "toggle_hears"], ["Move tab to a new window", "tab_to_new_window"], ["Move tab to another window…", "tab_to_window"], ["Bring all windows together", "merge_windows"], ["Next tab group", "next_group"],
        ["Move pane to a new tab", "pane_to_new_tab"], ["Move pane to a new window", "pane_to_new_window"], ["Move pane to another tab…", "pane_to_tab"],
        ["Swap pane with the one to the left", "swap_pane:left"], ["Swap pane with the one to the right", "swap_pane:right"], ["Swap pane with the one above", "swap_pane:up"], ["Swap pane with the one below", "swap_pane:down"],
        ["Next pane", "next_pane"], ["Previous pane", "previous_pane"], ["Pane to the left", "focus_left"],
        ["Pane to the right", "focus_right"], ["Pane above", "focus_up"], ["Pane below", "focus_down"],
        ["Copy", "copy"], ["Paste", "paste"], ["Paste selection", "paste_selection"], ["Paste as one quoted word", "paste_escaped"],
        ["Paste slowly", "paste_slowly"], ["Edit, then paste", "paste_edited"], ["Paste as one line", "paste_as:line"], ["Paste with tabs as spaces", "paste_as:spaces"], ["Paste as plain characters", "paste_as:plain"],
        ["Paste as Base64", "paste_as:base64"], ["Paste, decoding Base64", "paste_as:decoded"], ["Paste a file as Base64…", "paste_file"],
        ["Copy the last command", "copy_last_command"], ["Copy the last command with its output", "copy_last_run"], ["Copy the last command and output as Markdown", "copy_last_run:markdown"], ["Copy the selected commands with their output", "copy_runs"], ["Copy the selected commands as Markdown", "copy_runs:markdown"], ["Show what is changed here (git)", "show_changes"], ["Next note", "next_note"], ["Previous note", "previous_note"], ["Read the selection as Markdown or a table", "read"], ["Print in color", "print:color"], ["Selection as readable JSON", "show_as:json"], ["Selection, decoding Base64", "show_as:decoded"], ["Selection as Base64", "show_as:encoded"],
        ["Copy with colors", "copy_as:styled"], ["Copy as HTML", "copy_as:html"], ["Copy with escape codes", "copy_as:codes"], ["Copy as one line", "copy_as:line"],
        ["Type a password…", "password"], ["Save a password…", "save_password"], ["Forget a password…", "forget_password"], ["Paste history", "paste_history"], ["Command history", "command_history"], ["Forget what was run and copied", "clear_history"], ["Complete a word from the screen", "autocomplete"],
        ["Select with the keyboard", "copy_mode"], ["Write a command in a box", "composer"], ["Select all", "select_all"],
        ["Copy output of last command", "copy_last_output"], ["Ask AI", "ai_ask"], ["Explain with AI", "ai_explain"], ["Fix the last command with AI", "ai_fix"], ["Describe a command to AI", "ai_command"],
        ["Show all agents", "agents"], ["Go to the agent that needs you", "next_agent"],
        ["Find", "search"], ["Find selection", "search_selection"], ["Find in every tab", "search_all"], ["Copy title", "copy_title"], ["Copy folder path", "copy_path"], ["Open folder", "open_folder"],
        ["Save output to a file", "save_output"], ["Start or stop logging", "toggle_logging"], ["Alert when this command ends", "alert_when_done"],
        ["Jump to previous prompt", "previous_prompt"], ["Jump to next prompt", "next_prompt"],
        ["Mark this line", "set_mark"], ["Write a note on this line…", "annotate"], ["Marks and notes…", "marks"], ["Remove all marks", "clear_marks"], ["Links on the screen…", "links"],
        ["Show only lines with…", "filter"], ["Lines caught by triggers…", "captured_output"], ["Run a coprocess…", "coprocess"], ["Stop the coprocess", "stop_coprocess"], ["Previous mark", "previous_mark"], ["Where is the cursor?", "find_cursor"], ["Go to the selection", "show_selection"], ["Next mark", "next_mark"],
        ["Scroll page up", "scroll_page_up"], ["Scroll page down", "scroll_page_down"],
        ["Scroll to top", "scroll_top"], ["Scroll to bottom", "scroll_bottom"],
        ["Scroll line up", "scroll_lines:-1"], ["Scroll line down", "scroll_lines:1"],
        ["Clear scrollback", "clear"], ["Clear everything above the selection or the prompt", "clear_above"], ["Fold the output or the selection", "fold"], ["Fold all output", "fold:all"], ["Open everything that is folded", "unfold"], ["Reset terminal", "reset"],
        ["Larger text", "increase_font"], ["Smaller text", "decrease_font"], ["Default text size", "reset_font"],
        ["Next look", "next_look"], ["Text color…", "pick_text_color"], ["Screen color…", "pick_screen_color"],
        ["Toggle effects", "toggle_effects"], ["Toggle status bar", "toggle_status_bar"], ["Toggle tab bar", "toggle_tab_bar"], ["Toolbelt: notes, folders, jobs", "toggle_toolbelt"], ["Open a web page beside this…", "browser"], ["Time of every line", "toggle_line_times"],
        ["Toggle title bar", "toggle_decoration"], ["Transparent background, on or off", "toggle_opacity"], ["Blur behind a transparent window, on or off", "toggle:background-blur"],
        ["Read-only pane", "toggle_read_only"], ["Mouse for programs", "toggle_mouse_reporting"], ["Maximize", "toggle_maximize"], ["Inspector", "inspector"], ["Fullscreen", "toggle_fullscreen"], ["Command palette", "command_palette"],
        ["New window with this profile", "new_window_same"], ["New tab beside this one", "new_tab_beside"], ["Duplicate window", "duplicate_window"], ["Split right with a profile…", "split_with:right"], ["Split down with a profile…", "split_with:down"],
        ["Save the selection…", "save_selection"], ["Open the selection", "open_selection"], ["Select the output of the last command", "select_output"], ["Select the last command", "select_command"],
        ["Copy the selected commands without their output", "copy_runs:commands"], ["Copy what the selected commands printed", "copy_runs:output"], ["Copy the selected commands as HTML", "copy_runs:html"],
        ["Next match", "next_match"], ["Previous match", "previous_match"], ["End the search", "clear_search"], ["Go to the mark set last", "jump_to_mark"], ["Clear only what has scrolled away", "clear_scrollback"], ["Reset the character set", "reset_charset"],
        ["Type in one pane only", "broadcast_off"], ["Previous tab group", "previous_group"], ["New window in tmux", "tmux_window"], ["Log out of the server", "ssh_disconnect"],
        ["Title of the window…", "rename_window"], ["Minimize", "minimize"], ["All windows to the front", "bring_all_to_front"], ["Windows side by side", "arrange_windows:row"], ["Cascade windows", "arrange_windows:cascade"], ["Window in the middle", "window_style:centered"],
        ["Text and window in their usual size", "reset_size"], ["Save this window as…", "save_window"], ["Open saved windows from a file…", "load_arrangement"], ["Line at the cursor", "toggle:cursor-guide"], ["Suggestions while typing", "toggle:suggest-commands"],
        ["Connect Claude Code, or end that", "connect_claude"], ["Check for updates…", "check_updates"], ["Make axeTerm the default terminal", "make_default"], ["About axeTerm", "about"], ["Help", "help"],
        ["Settings", "settings"], ["Keyboard shortcuts…", "settings:keys"], ["Edit configuration file", "open_config"], ["Reload configuration", "reload_config"]]

    ListModel { id: tabs; dynamicRoles: true }

    readonly property var self: win // for components, where "win" may be their own
    // Panels come to life when they are first used.
    readonly property var composer: composerLazy.item || composerLazy
    readonly property var aiPanel: aiPanelLazy.item || aiPanelLazy
    readonly property var agentList: agentListLazy.item || agentListLazy
    readonly property var overview: overviewLazy.item || overviewLazy
    readonly property var settings: settingsLazy.item || settingsLazy
    readonly property var reader: readerLazy.item || readerLazy
    readonly property var replay: replayLazy.item || replayLazy
    readonly property var colors: colorsLazy.item || colorsLazy
    readonly property var belt: beltSlot.item
    readonly property alias menuOpen: menu.open
    function menuKey(key) { return menu.key(key) }
    property var folded: []        // names of groups that show only their first tab's label
    property int groupStamp: 0
    function outline() {
        const l = []
        for (let i = 0; i < tabs.count; ++i) { const p = tabs.get(i).page; l.push({ title: p.title, current: i === current, group: p.group, running: p.running, news: p.news, panes: p.inOrder().map(q => q.term.paneId) }) }
        return { active: active, tabs: l }
    }
    // "work/api" is the group "api" inside the group "work". No deeper than that.
    function chain(g) { const i = g.indexOf("/"); return !g ? [] : i > 0 && i < g.length - 1 ? [g.slice(0, i), g] : [g] }
    function inside(g, name) { return chain(g).includes(name) }
    function shared(a, b) { const l = chain(a).filter(g => inside(b, g)); return l.length ? l[l.length - 1] : "" }
    function outer(g) { const l = chain(g); return l.length > 1 ? l[0] : "" }
    function labelOf(g) { const o = outer(g); return o ? g.slice(o.length + 1) : g }
    function inBar() { const l = []; for (let i = 0; i < tabs.count; ++i) l.push(tabs.get(i).page); return l } // without the hidden ones
    function shutBy(g) { return chain(g).find(x => folded.includes(x)) || "" }
    function groups() { const l = []; for (let i = 0; i < tabs.count; ++i) for (const g of chain(tabs.get(i).page.group)) if (!l.includes(g)) l.push(g); return l }
    // Tabs of a group stay together.
    function setGroup(i, name) {
        const p = tabs.get(i).page
        name = name.split("/").map(s => s.trim()).filter(s => s).join("/")
        if (name && p.pinned) { setPinned(i, false); i = indexOf(p) }
        p.group = name
        let last = -1, near = -1
        for (let k = 0; k < tabs.count; ++k) if (k !== i) {
            if (groupAt(k) === name) last = k
            if (inside(groupAt(k), outer(name) || name)) near = k
        }
        if (last < 0) last = near // the first of its kind in there, or around those there are
        if (name && last >= 0) moveTab(i, i < last ? last : last + 1)
        else stepOut(p)
        ++groupStamp
        showFront()
    }
    function showFront() { if (page && shutBy(page.group)) folded = folded.filter(g => !inside(page.group, g)) } // the tab in front stays in sight
    function groupAt(i) { return i >= 0 && i < tabs.count ? tabs.get(i).page.group : "" }
    // From the middle of another group to behind it
    function stepOut(p) {
        const i = indexOf(p), g = chain(shared(groupAt(i - 1), groupAt(i + 1))).find(x => !inside(p.group, x))
        if (!g) return
        let last = i
        while (inside(groupAt(last + 1), g)) ++last
        moveTab(i, last)
    }
    function renameGroup(from, to) {
        const shut = folded.includes(from)
        for (const p of inBar().filter(q => q.group === from)) setGroup(indexOf(p), to)
        for (const p of buried) if (p.group === from) p.group = to
        folded = folded.filter(g => g !== from)
        if (shut && !inside(page.group, to) && !folded.includes(to)) folded = folded.concat([to])
    }
    function nest(name) {
        const g = page.group
        if (!g) say("This tab is in no group")
        else if (outer(g)) say("This group is inside another one already")
        else if (allPages().some(p => outer(p.group) === g)) say("This group has groups inside")
        else if (outer(name) || name === g) say("Not into that one")
        else renameGroup(g, name + "/" + g)
    }
    function fold(name, on) {
        if (!on) { folded = folded.filter(g => g !== name); return }
        if (inside(page.group, name)) { // go somewhere that stays in sight
            let to = -1
            for (let i = 0; i < tabs.count; ++i) if (!inside(groupAt(i), name) && (to < 0 || Math.abs(i - current) < Math.abs(to - current))) to = i
            if (to < 0) { say("There is no tab outside this group"); return }
            selectTab(to)
        }
        folded = folded.concat([name])
    }
    property var before: null      // the tab used last
    property var seen: null        // the one in front, also while it is being removed
    property bool broadcastAll: false
    property var buried: []        // hidden, and running
    property var caught: []        // what "capture" triggers found: { text, pane }
    readonly property real ratio: effects.ratio
    function allPanes() { const l = []; for (let i = 0; i < tabs.count; ++i) l.push(...tabs.get(i).page.panes); return l }
    function reveal(pane) {
        for (let i = 0; i < tabs.count; ++i) if (tabs.get(i).page.panes.includes(pane)) { selectTab(i); uncover(); page.focusPane(pane); return true }
        return false
    }
    function uncover() { for (const o of [replay, palette, reader]) if (o.open) o.hide() }
    // A folder: go there if the shell is idle, or open a tab
    function enter(dir) {
        if (term && !term.busyProcess() && !term.sshHost) { term.sendEscaped("\\x15"); term.pasteText("cd -- '" + dir.replace(/'/g, "'\\''") + "'", true); term.sendEscaped("\\r") }
        else newTab(dir, "")
    }
    function showCaught(c) { if (reveal(c.pane)) { search.show(c.pane.term); search.look(c.text) } }
    function movePane(to) { // a page, or nothing for a new tab
        const from = page, q = from.current
        if (from.tmux) { say("tmux decides where its panes are"); return }
        if (!to && from.panes.length < 2) return
        if (!from.release(q)) return
        if (!to) to = addNear(current + 1)
        to.adopt(q, true)
        if (!from.panes.length) removePage(from)
        for (let i = 0; i < tabs.count; ++i) if (tabs.get(i).page === to) selectTab(i)
    }
    function bury() {
        if (tabs.count < 2) { say("The only tab stays"); return }
        const p = page, i = current
        if (p.tmux) { say("tmux keeps its windows by itself"); return }
        buried = buried.concat([p])
        p.visible = p.chosen = false // out of sight, it is not one of several
        takeOut(i, Math.min(i, tabs.count - 2))
        say("Hidden. It keeps running")
    }
    function unbury(p) {
        if (!p || !buried.includes(p)) { say("That tab has ended"); return } // the list it was chosen from may be older
        buried = buried.filter(b => b !== p)
        tabs.append({ page: p })
        seat(p)
        selectTab(indexOf(p))
    }
    property var closed: []        // tabs that can be reopened, the latest last
    property var parted: []        // closed a moment ago, and still alive: { page, at, until }
    function allClosed() { return closed.concat(parted.map(d => d.page.save()).filter(s => s)).slice(-20) } // the latest last
    onClosedChanged: App.touch()
    onPartedChanged: App.touch()
    readonly property alias finished: picture
    property var clips: []         // copied here, the latest first; only in memory
    property var commands: []      // run here, likewise
    property var earlier: null     // what the shell remembers, once somebody wants suggestions
    // Every line with that in it, in any pane of any tab
    function findAll(text) {
        const l = []
        for (const p of inBar().concat(buried)) for (const q of p.panes) for (const h of q.term.find(text, 50))
            l.push({ line: h.line, same: h.same, tab: p.title, number: indexOf(p) + 1, pane: q.term.paneId })
        return l.slice(0, 300)
    }
    property string looksFor: ""   // in every tab
    function searchAll() {
        const hit = (h, q) => ({ title: h.line, hint: h.hint, run: () => Api.visit({ pane: h.pane, address: h.address || "", look: q, line: h.line, same: h.same || 0 }) })
        const live = q => {
            looksFor = q.length < 2 ? "" : q
            if (looksFor) elsewhereTimer.restart()
            else return []
            const l = findAll(q).map(h => Object.assign(h, { hint: h.number ? "tab " + h.number : "hidden tab" }))
            for (const w of App.windows()) if (w !== win) l.push(...w.findAll(q).map(h => Object.assign(h, { hint: h.tab })))
            return l.slice(0, 300).map(h => hit(h, q))
        }
        elsewhereTimer.add = (q, l) => { if (palette.open && palette.source === live && q === looksFor) palette.add(l.map(h => hit(Object.assign({}, h, { hint: h.tab }), q))) }
        palette.choose("Find in every tab of every window", [], live)
    }
    Timer { id: elsewhereTimer; property var add: () => {}; interval: 120; onTriggered: Api.find(win.looksFor) }
    property real clearness: 1     // the opacity to return to

    Component.onCompleted: {
        if (blurs) App.blurBehind(win, true)
        clips = App.recent("clips"); commands = App.recent("commands")
        if (dropDown) {} // shows itself where it belongs
        else if (Config.opts.windowState === "maximized") showMaximized()
        else if (Config.opts.windowState === "fullscreen") showFullScreen()
        if (restoreState && restoreState.page) { addPage().receive(restoreState.page); selectTab(0) }
        else if (restoreState && restoreState.pane) { addPage().adopt(restoreState.pane, true); selectTab(0) }
        else if (restoreState && restoreState.tabs && restoreState.tabs.length) {
            if (restoreState.id) sessionId = restoreState.id
            if (restoreState.used) used = restoreState.used
            if (restoreState.size) { width = restoreState.size[0]; height = restoreState.size[1] }
            if (restoreState.at) { x = restoreState.at[0]; y = restoreState.at[1] }
            if (dropDown) {}
            else if (restoreState.shown === "maximized") showMaximized()
            else if (restoreState.shown === "fullscreen") showFullScreen()
            const came = revive(restoreState, true)
            folded = restoreState.folded || []
            wasInTmux = restoreState.inTmux === true
            rung = restoreState.rung || 0
            if (restoreState.name) fixedTitle = restoreState.name
            selectTab(Math.max(0, indexOf(came.front)))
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
        App.windowClosed(win, ended, killed)
        // tmux goes on without us. Both ends of a connection hear of it, wherever the other one is.
        for (const p of allPages()) for (const q of p.panes) q.term.leaveTmux()
        for (const tm of gates.slice()) { releaseTmux(tm); tm.detach() }
    }

    // Tabs as state() wrote them down. front: the one that was, or the last before it that came back
    function revive(s, seen) {
        const came = { shown: [], front: null }, hidden = []
        for (const [i, t] of s.tabs.entries()) if (t) {
            const p = addPage()
            p.visible = seen
            try { p.restore(t) } catch (e) { console.warn("A tab did not come back:", e) } // the others still can
            if (!p.current) tabs.remove(tabs.count - 1)
            else if (t.hidden) hidden.push(p)
            else { came.shown.push(p); if (!came.front || i <= (s.current || 0)) came.front = p }
        }
        for (const p of hidden) if (tabs.count > 1) { tabs.remove(indexOf(p)); p.visible = false; buried = buried.concat([p]) } // or it would lie over the one in front
        closed = closed.concat(s.undo || []).slice(-20)
        return came
    }
    // Everything of another window, whose axeTerm has handed it over. What you look at stays in front.
    function bringIn(s) {
        for (const p of revive(s, false).shown) seat(p)
        takeFolds(s.folded || [])
    }
    function takeFolds(l) { folded = folded.concat(l.filter(g => !folded.includes(g) && groups().includes(g))); showFront() }
    function state(full) {
        const l = []
        let at = 0
        for (let i = 0; i < tabs.count; ++i) { const t = tabs.get(i).page.save(full); if (!t) continue; if (i <= current) at = l.length; l.push(t) }
        for (const p of buried) { const t = p.save(full); if (t) l.push(Object.assign(t, { hidden: true })) }
        return full ? { tabs: l, undo: allClosed(), current: at, folded: folded, dropDown: dropDown, inTmux: !!(page && page.tmux), rung: rung, name: fixedTitle } : { tabs: l, current: at, folded: folded, size: [width, height] }
    }
    // Something from outside, see App::given(). A window that was only opened for it does not keep its first, empty tab.
    readonly property real since: Date.now()
    function given(what) {
        comeForward()
        const empty = !restoreState && !command && tabs.count === 1 && page.panes.length === 1 && Date.now() - since < 4000 && !term.busyProcess() && !term.runs(false).length ? page : null
        const tab = (dir, cmd) => { openTab(dir, cmd, undefined, false); if (empty) removePage(empty) }
        const go = () => { tab(what.in || "", what.command || ""); if (what.type) term.typeWhenReady(what.type) }
        if (what.folder) tab(what.folder, "")
        else if (what.play) perform("play_recording:" + what.play)
        else if (what.question) dialog.show(what.question, what.about, what.verb, go, true)
        else go()
    }
    // show() also means "not maximized any more". Hyprland tells every tiled window that it is maximized, and does make it so when it hears that.
    function comeForward() {
        if (!visible || visibility === Window.Minimized) show()
        raise(); requestActivate()
    }
    function allPages() { const l = buried.slice(); for (let i = 0; i < tabs.count; ++i) l.push(tabs.get(i).page); return l }
    function busyList(only) {
        const l = []
        for (const g of allPages())
            for (const p of g.panes)
                if (only ? only.includes(p) : !g.tmux) { // what tmux has goes on without this window
                    const found = p.term.unfinished()
                    // A window opened for one program is closed to end it. An agent at work is another matter.
                    if (!only && command && p.term.command === command && !["working", "waiting"].includes(p.term.agent.state)) continue
                    l.push(...found)
                }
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
    property var gates: []         // connections to tmux whose windows are tabs here; the tab with the connection may be in another window
    property var holds: []         // how to let go of them
    property bool wasInTmux: false // when it was saved, a tab of tmux was in front
    function fitTmux() { for (const tm of gates) { for (let i = 0; i < tabs.count; ++i) { const p = tabs.get(i).page; if (p.tmux === tm && (p.visible || !page || page.tmux !== tm)) { const c = p.cells(area.width, area.height); tm.resize(c.width, c.height); break } } } }
    function attachTmux(tm) {
        const held = [], on = (signal, f) => { signal.connect(f); held.push([signal, f]) }
        gates = gates.concat([tm])
        holds = holds.concat([{ tm: tm, off: () => { for (const [signal, f] of held) signal.disconnect(f) } }])
        on(tm.windowAdded, (id, name, layout, active, pane) => {
            const before = current
            const p = addPage()
            p.tmux = tm; p.tmuxWindow = id; p.tmuxName = name; p.tmuxChosen = pane
            p.follow(layout)
            // Taken over from another axeTerm it does not push itself in front of what was there
            const wanted = active && (!tm.resumed || wasInTmux || (page && (page.tmux === tm || page.panes.some(q => q.term === tm.gateway()))))
            if (wanted) wasInTmux = false
            selectTab(wanted || before < 0 ? tabs.count - 1 : before)
            Qt.callLater(fitTmux)
        })
        on(tm.windowChanged, (id, layout) => { const i = pageOf(tm, id); if (i >= 0) { tabs.get(i).page.follow(layout); Qt.callLater(fitTmux) } })
        on(tm.windowRenamed, (id, name) => { const i = pageOf(tm, id); if (i >= 0) tabs.get(i).page.tmuxName = name })
        on(tm.windowChosen, id => { const i = pageOf(tm, id); if (i >= 0 && i !== current && page && page.tmux === tm) selectTab(i) })
        on(tm.paneChosen, (id, pane) => { const i = pageOf(tm, id); if (i < 0) return; const p = tabs.get(i).page, q = p.panes.find(q => q.tmuxPane === pane); p.tmuxChosen = pane; if (q && p.current !== q) { p.current = q; if (p.visible) q.forceActiveFocus() } })
        const drop = i => { const p = tabs.get(i).page; p.tmux = null; removePage(p) }
        on(tm.windowClosed, id => { const i = pageOf(tm, id); if (i >= 0) drop(i) })
        on(tm.copied, text => { if (!Config.opts.tmuxClipboard || !text) return; App.copyText(text); App.addRecent("clips", text) })
        on(tm.finished, reason => {
            releaseTmux(tm)
            for (let i = tabs.count - 1; i >= 0; --i) if (tabs.get(i).page.tmux === tm) drop(i)
            say(reason ? "tmux: " + reason : "Detached from tmux")
        })
    }
    // Its tabs are shown elsewhere from now on, or nowhere.
    function releaseTmux(tm) {
        for (const h of holds) if (h.tm === tm) h.off()
        holds = holds.filter(h => h.tm !== tm)
        gates = gates.filter(g => g !== tm)
    }
    function wire(p, pane) {
        const t = pane.term, held = []
        const on = (signal, f) => { signal.connect(f); held.push([signal, f]) }
        if (pane.unwire) pane.unwire()
        pane.unwire = () => { for (const [signal, f] of held) signal.disconnect(f); pane.unwire = null }
        on(t.captured, line => win.caught = [{ text: line, pane: pane }].concat(win.caught).slice(0, 500))
        on(t.secretWanted, () => { if (p === win.page && pane === p.current && !palette.open && App.passwords().length) win.perform("password") })
        pane.suggest = typed => {
            if (t.sshHost) return ""
            if (!earlier) earlier = App.shellHistory()
            const fits = c => c.length > typed.length && c.startsWith(typed) && !/[\x00-\x1f\x7f-\x9f]/.test(c)
            return commands.find(fits) || earlier.find(fits) || ""
        }
        on(pane.commandAction, (what, row) => {
            const r = t.runAt(row)
            if (!r.command) return
            if (what === "copy") { App.copyText(r.command); say("Copied " + r.command) }
            else if (what === "output") { if (r.output) App.copyText(r.output); say(r.output ? "Copied the output" : "It printed nothing") }
            else if (what === "fold") { const n = t.fold("at:" + row); say(n ? "Folded " + n + " lines. A click on what is left opens them" : "Nothing to fold here") }
            else if (what === "again") { if (t.busyProcess() || t.running) say("Something is running"); else { t.scrollToEdge(false); t.pasteText(r.command) } } // pasting asks, should there be more than one line
        })
        on(t.commandDoubtful, c => dialog.show("Really run this?", c, "Run it", () => t.sendBytes("\r"), true))
        on(t.pageWanted, url => p.openUrl(url))
        on(t.passwordDoubtful, name => ask("Type the password " + name + " here?", "Nothing here seems to ask for one, so it may show on the screen.", "Type it", () => t.typePassword(name, true)))
        on(t.cwdChanged, () => { if (!t.sshHost) App.visited(t.cwd) })
        on(t.tmuxStarted, tm => attachTmux(tm))
        on(t.notification, (title, body) => notify(p, title || "axeTerm", body))
        on(t.commandFinished, (code, secs) => {
            const limit = Config.opts.notifyAfter
            if (pane.alertWhenDone) {
                pane.alertWhenDone = false
                App.playBell(code ? Config.opts.failedSound || Config.opts.doneSound : Config.opts.doneSound)
                App.notify(code ? "Command failed (" + code + ")" : "Command finished", p.title)
                return
            }
            if (limit > 0 && secs >= limit)
                notify(p, code ? "Command failed (" + code + ")" : "Command finished", p.title + " after " + (secs < 90 ? secs + " s" : Math.round(secs / 60) + " min"))
        })
        on(t.pasteNeedsConfirmation, text => ask("Paste several lines?", text.length > 400 ? text.slice(0, 400) + "…" : text, "Paste", () => t.pasteText(text, true)))
        on(t.contextMenuRequested, (x, y) => { const at = t.mapToItem(null, x, y); menu.popup(at.x, at.y) })
        on(t.copied, text => { if (text.trim()) { App.addRecent("clips", text) } })
        on(t.commandStarted, c => App.addRecent("commands", c))
        on(t.said, text => say(text))
        on(t.uploadAsked, files => ask("Upload to " + t.sshHost + "?", files.map(f => f.split("/").pop()).join("\n") + (t.cwd ? "\n\ninto " + t.cwd : ""), "Upload", () => t.upload(files)))
        on(t.agentTurned, (from, to) => {
            if (!Config.opts.aiNotify || !["waiting", "done", "failed"].includes(to) || (from === "" && to === "done")) return
            if (win.active && p === win.page) return
            const a = t.agent
            App.notify((a.task || p.title) + (to === "waiting" ? ": waits for you" : to === "failed" ? ": failed" : ": done"), a.message || a.detail)
            if (!win.active) win.alert(0)
        })
        on(t.inputBlocked, () => say("This pane is read-only"))
        on(t.bell, () => { if (t.process && Config.opts.bellIgnore.split(/[\s,]+/).includes(t.process)) return; App.playBell(Config.opts.bellSound); if (!win.active) { if (Config.opts.bellAttention) win.alert(0); if (rung < 99) ++rung } if (!p.visible) p.attention = true })
    }
    function notify(p, title, body) {
        if (win.active && p === win.page && !Config.opts.notifyFocused) return
        App.notify(title, body)
    }
    // A new tab: behind the pinned ones, and between two of a group it belongs to them
    function addNear(at) {
        at = Math.max(at, pins())
        const p = addPage(at), g = shared(groupAt(at - 1), groupAt(at + 1))
        if (g) { p.group = g; ++groupStamp }
        return p
    }
    function newTab(dir, cmd, profile) { openTab(dir, cmd, profile, Config.opts.tabNewPosition === "current") } // App calls it as well, with just these
    function openTab(dir, cmd, profile, beside) {
        const from = dir || (term && Config.opts.tabInheritDirectory ? term.currentDirectory() : "")
        const at = beside && tabs.count ? current + 1 : tabs.count
        const size = term && Config.opts.inheritFontSize ? term.zoomedTo : 0 // what a profile says is no zoom
        const same = profile ?? (term ? term.profile : undefined)
        const p = addNear(at)
        selectTab(indexOf(p))
        p.open(from, cmd, same)
        if (size) p.current.term.fontSize = size
        p.settle(p.current)
    }
    function openProgram(dir, cmd, title, hold) { // axeterm --tab
        openTab(dir, cmd, "", false)
        if (title) page.customTitle = title
        if (hold) term.hold = true
        comeForward()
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
            p.visible = p.chosen = false
            takeOut(i, next)
            undoTimer.restart()
            return true
        }
        return false
    }
    // Whoever types into a panel or a field goes on typing there, whatever ends meanwhile.
    function elsewhere() {
        for (let f = activeFocusItem; f; f = f.parent) { if (f === area) return null; if (f === win.contentItem) return activeFocusItem === f ? null : activeFocusItem }
        return null
    }
    // One tab leaves the bar. If it was in front, "next" is.
    function takeOut(i, next) {
        if (strip.renaming === tabs.get(i).page) strip.renaming = null
        if (i !== current && page) {
            kept = page
            tabs.remove(i)
            if (i < current) --current
            kept = null
            if (chosenPages().length === 1) chooseNone() // one is not several
            return
        }
        const at = elsewhere()
        tabs.remove(i)
        if (chosenPages().length === 1) chooseNone()
        current = -1
        selectTab(Math.max(0, next))
        if (at && at.visible && !cover()) at.forceActiveFocus()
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
        if (buried.includes(p)) { buried = buried.filter(b => b !== p); p.destroy(); return }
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
            if (tabs.count === 1 && buried.length) unbury(buried[buried.length - 1]) // what runs out of sight is not over
            if (tabs.count === 1) { closing = ended = true; killed = p.killed; close(); return }
            takeOut(indexOf(p), next) // the one that came back may have gone before it
            p.destroy()
            return
        }
    }
    function closeTab(i) {
        const p = tabs.get(i).page
        const go = () => { if (indexOf(p) < 0) return; if (p.tmux) p.tmux.run("kill-window -t " + p.tmuxWindow); else if (!part(p)) shut(p) } // it may have ended while we asked
        const busy = busyList(p.panes)
        if (Config.opts.confirmClose && busy.length) ask("Close this tab?", "Still running: " + busy.join(", "), "Close", go)
        else go()
    }
    function pins() { let n = 0; for (let i = 0; i < tabs.count; ++i) if (tabs.get(i).page.pinned) ++n; return n }
    // One that came from elsewhere: among the pinned ones, or behind them and with its group
    function seat(p) {
        if (p.pinned) { p.pinned = false; setPinned(indexOf(p), true); return }
        const g = p.group
        if (indexOf(p) < pins()) moveTab(indexOf(p), 0)
        const i = indexOf(p)
        if (g && (groupAt(i - 1) === g || groupAt(i + 1) === g)) p.group = g
        else setGroup(i, g)
    }
    function setPinned(i, on) {
        const p = tabs.get(i).page
        if (p.pinned === on) return
        if (on) { p.group = ""; const to = pins(); p.pinned = true; if (to !== i) moveTab(i, to) }
        else { const last = pins() - 1; if (last > i) moveTab(i, last); p.pinned = false }
        ++groupStamp
    }
    // ---- several tabs at a time
    function chosenPages() { const l = []; for (let i = 0; i < tabs.count; ++i) if (tabs.get(i).page.chosen) l.push(tabs.get(i).page); return l }
    function chooseNone() { for (const p of chosenPages()) p.chosen = false }
    function chooseTab(i, range) {
        if (range) {
            chooseNone()
            for (let k = Math.min(i, current); k <= Math.max(i, current); ++k) tabs.get(k).page.chosen = true
            return
        }
        const p = tabs.get(i).page
        if (!chosenPages().length && p !== page) page.chosen = true
        p.chosen = !p.chosen
        if (chosenPages().length === 1) chooseNone()
    }
    function indexOf(p) { for (let i = 0; i < tabs.count; ++i) if (tabs.get(i).page === p) return i; return -1 }
    // The other chosen ones follow the one that was dragged.
    function gather(p) {
        const l = chosenPages(), at = l.indexOf(p)
        if (at < 0) return
        for (let k = at - 1; k >= 0; --k) { const i = indexOf(l[k]), next = indexOf(l[k + 1]); moveTab(i, i < next ? next - 1 : next) }
        for (let k = at + 1; k < l.length; ++k) { const i = indexOf(l[k]), prev = indexOf(l[k - 1]); moveTab(i, i < prev ? prev : prev + 1) }
    }
    function detach(p) { if (indexOf(p) >= 0) pagesToNewWindow(p.chosen ? chosenPages() : [p]) }
    function brief() { return { panes: allPages().reduce((l, p) => l.concat(p.panes.map(q => q.term.paneId)), []), title: ownTitle, tabs: tabs.count } }
    // To a window that has these panes. It may be one of another axeTerm: then all of that comes to us first, and stays where it is.
    function send(l, to, sure) {
        const go = () => {
            const w = App.windows().find(w => w.allPages().some(p => p.panes.some(q => to.panes.includes(q.term.paneId)))), all = l.filter(p => allPages().includes(p))
            if (!w || w === win || !all.length) say("That window is gone")
            else w.takePages(win, all, to.at >= 0 ? to.at : undefined)
        }
        if (to.address && App.special() && !sure) App.offer(to.address, l.reduce((all, p) => all.concat(p.panes.map(q => q.term.paneId)), []), to.panes, to.at >= 0 ? to.at : -1, wrong => { if (wrong) say(wrong) })
        else if (to.address) App.join(to.address, wrong => { if (wrong) say(wrong); else go() })
        else go()
    }
    function sendPanes(panes, to) { // true: they are here
        const l = inBar().filter(p => !p.tmux && p.panes.some(q => panes.includes(q.term.paneId)))
        if (l.length) Qt.callLater(() => send(l, to, true))
        return l.length > 0
    }
    function takeOffered(t, to, at) { // true: it is this window that is meant
        if (!allPages().some(p => p.panes.some(q => to.includes(q.term.paneId)))) return false
        Qt.callLater(() => welcome(t, at >= 0 ? at : undefined, true))
        return true
    }
    function takePages(from, l, at) {
        let q = null
        for (const p of l) {
            q = addPage()
            q.visible = p.chosen = false
            q.receive(p.hand())
            from.removePage(p) // with the last one the window goes
            seat(q)
            if (at !== undefined) moveTab(indexOf(q), Math.min(at++, tabs.count - 1))
        }
        selectTab(indexOf(q))
        comeForward()
    }
    // A tab has left the window under the mouse. If no other window takes it, it gets one of its own.
    property bool carrying: false
    function carry(p) {
        const l = (p.chosen ? chosenPages() : [p]).filter(p => !p.tmux && p.panes.some(q => !q.url))
        if (carrying || !l.length) return
        carrying = true
        Qt.callLater(() => App.carry(win, l.map(p => p.panes.find(q => !q.url).term.paneId), l.length > 1 ? l.length + " tabs" : p.title, taken => {
            carrying = false
            if (!taken && allPages().includes(p)) detach(p)
        }))
    }
    function welcome(t, at, sure) { // sure: the other one has left it to us
        const theirs = p => p.panes.some(q => t.panes.includes(q.term.paneId)), come = () => {
            const from = App.windows().find(w => w.inBar().some(theirs))
            if (!from) { say("That tab is gone"); return }
            const l = from.inBar().filter(theirs)
            if (from !== win) takePages(from, l, at)
            else if (at === undefined) detach(l[0])
            else for (const p of l) moveTab(indexOf(p), Math.min(at++, tabs.count - 1))
        }
        if (App.ours(t.process)) come()
        else if (App.special() && !sure) App.askFor(t.address, t.panes, { panes: brief().panes, at: at === undefined ? -1 : at }, wrong => { if (wrong) say(wrong) })
        else App.join(t.address, wrong => { if (wrong) say(wrong); else come() })
    }
    function pagesToNewWindow(l) {
        l = l.filter(p => !p.tmux)
        if (!l.length) { say("tmux decides where its windows are"); return }
        if (l.length >= tabs.count) return // it would only be this window again
        for (const p of l) p.chosen = false
        App.newWindow("", "", { page: l[0].hand() })
        const w = App.windows()[App.windows().length - 1]
        for (const p of l.slice(1)) w.addPage().receive(p.hand())
        for (const p of l) removePage(p)
    }
    // Several at once, asking once.
    function closeTabs(which) {
        const pages = []
        for (let i = 0; i < tabs.count; ++i) if (which(i)) pages.push(tabs.get(i).page)
        if (!pages.length) return
        const go = () => { for (const p of pages) { if (indexOf(p) < 0) continue; if (p.tmux) p.tmux.run("kill-window -t " + p.tmuxWindow); else if (!part(p)) shut(p) } }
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
            seat(d.page)
            selectTab(indexOf(d.page))
            return
        }
        if (!closed.length) { say("No closed tab to reopen"); return }
        const state = closed[closed.length - 1]
        closed = closed.slice(0, -1)
        const p = addPage()
        p.restore(state)
        seat(p)
        selectTab(indexOf(p))
    }
    function tabMenu(x, y) {
        const many = chosenPages().length
        if (many > 1 && page.chosen) {
            menu.show(x, y, [["Close " + many + " tabs", "close_chosen_tabs", true], ["Group " + many + " tabs…", "group_chosen_tabs", true], ["Move " + many + " tabs to a new window", "tab_to_new_window", many < tabs.count],
                [page.pinned ? "Unpin" : "Pin " + many + " tabs", "pin_tab", true], null, ["Choose none", "choose_tabs:none", true]])
            return
        }
        menu.show(x, y, [["Rename", "rename_tab", true], ["Color…", "pick_tab_color", true], ["Remove color", "tab_color:", page.ownTint !== ""], ["Duplicate", "duplicate_tab", true], [page.pinned ? "Unpin" : "Pin", "pin_tab", true], null,
            [strip.vertical ? "Move up" : "Move left", "move_tab_left", current > 0], [strip.vertical ? "Move down" : "Move right", "move_tab_right", current < tabs.count - 1],
            ["Move to a new window", "tab_to_new_window", tabs.count > 1 && !page.tmux], ["Move to another window…", "tab_to_window", !page.tmux], null,
            ["Reopen closed tab", "reopen_tab", closed.length + parted.length > 0], ["Close others", "close_other_tabs", tabs.count > 1],
            ["Close tabs after this one", "close_tabs_after", current < tabs.count - 1], ["Close", "close_tab", true]])
    }
    function closePane(from, pane) { // somebody wants it, unlike page.closePane()
        const p = from || page
        if (!p) return
        const q = pane || p.current, busy = q.term.unfinished().join(", "), go = () => { if (allPages().includes(p) && p.panes.includes(q)) p.closePane(q) }
        if (Config.opts.confirmClose && busy) ask("Close this pane?", "Still running: " + busy, "Close", go)
        else go()
    }
    function selectTab(i) {
        if (!(i >= 0 && i < tabs.count)) return // or no number at all
        search.hide()
        // What covers the terminal belongs to the tab it was opened over, also if that is gone by now.
        if (tabs.get(i).page !== seen) uncover()
        seen = tabs.get(i).page
        if (page && tabs.get(i).page !== page) before = page
        current = i
        tabs.get(i).page.used = Date.now()
        showFront()
        if (tabs.get(i).page.tmux) tabs.get(i).page.tmux.run("select-window -t " + tabs.get(i).page.tmuxWindow)
        for (let k = 0; k < tabs.count; ++k) tabs.get(k).page.visible = k === i
        refocus()
    }
    function moveTab(from, to) {
        App.touch()
        const n = pins() // pinned ones stay together at the beginning
        to = tabs.get(from).page.pinned ? Math.min(to, Math.max(0, n - 1)) : Math.max(to, n)
        if (to === from) return
        tabs.move(from, to, 1)
        if (current === from) current = to
        else if (from < current && to >= current) --current
        else if (from > current && to <= current) ++current
        // Between two of a group it joins them; away from its own it leaves.
        const p = tabs.get(to).page, both = shared(groupAt(to - 1), groupAt(to + 1))
        if (both && !inside(p.group, both)) p.group = both
        else for (const g of chain(p.group).reverse())
            if (!inside(groupAt(to - 1), g) && !inside(groupAt(to + 1), g) && inBar().some(q => q !== p && inside(q.group, g))) p.group = outer(g)
        showFront()
        ++groupStamp
    }
    function cover() { for (const o of [dialog, colors, reader, replay, overview, agentList, composer]) if (o.open) return o; return null } // nobody types into what is behind it
    function refocus() { const o = cover(); if (o) o.takeFocus ? o.takeFocus() : o.forceActiveFocus(); else if (page && page.current) page.current.forceActiveFocus() }
    function pickColor(title, color, then, back) { colors.show(title, color, then, back) }
    // A theme brings its own colors, so picking one of these two ends it. Changing one's mind brings it back.
    function pickLookColor(title, which, config) { // config: that of a profile, or the main one
        const target = config || Config, key = which + "-color", was = [key, "theme"].map(k => [k, target.isSet(k), target.value(k)])
        pickColor(title, target.color(which), c => { if (target.value("theme") !== "auto") target.set("theme", "auto"); target.set(key, String(c)) },
            () => { for (const [k, had, v] of was) if (had) target.set(k, v); else target.unset(k) })
    }
    // For an option: cancelling leaves the file without it if it had none.
    function pickOption(key, title, color, then, config) { // config: that of a profile, or the main one
        const target = config || Config
        const had = target.isSet(key)
        pickColor(title, color, then || (c => target.set(key, String(c))), had ? null : () => target.unset(key))
    }
    function choose(text, entries, live) { palette.choose(text, entries, live) }
    function say(text) { toast.show(text) }
    function ask(title, body, verb, then) { dialog.show(title, body, verb, then) }

    // A command as it stood there, and what it printed
    function runText(r, markdown) {
        const text = "$ " + r.command + "\n" + (r.output || "").replace(/\s+$/, "")
        let fence = "```"
        while (text.includes(fence)) fence += "`"
        return markdown ? fence + "console\n" + text.replace(/\n$/, "") + "\n" + fence + "\n" : text
    }
    // A line of text that somebody is writing in, if it is one
    function field() { const f = activeFocusItem; return f && f !== term && typeof f.selectAll === "function" && typeof f.cursorPosition === "number" ? f : null }
    // The menus at the top of a Mac's screen are for whatever has the keyboard, and that may be a panel or a field.
    function fromMenu(spec) {
        if (dialog.open) return // it wants an answer first
        const f = field(), edits = { copy: "copy", paste: "paste", select_all: "selectAll" }
        if (f && spec in edits) { f[edits[spec]](); return }
        if (spec === "close_pane" && elsewhere())
            for (const o of [palette, colors, search, composer, reader, replay, overview, agentList, settings, aiPanel]) if (o.open) { o === colors ? o.close(false) : o.hide(); return }
        perform(spec)
    }
    function perform(spec) {
        const cut = spec.indexOf(":")
        const name = cut < 0 ? spec : spec.slice(0, cut), arg = cut < 0 ? "" : spec.slice(cut + 1)
        const t = term
        menu.open = false
        switch (name) {
        case "tmux_sessions": {
            const tm = page.tmux || gates[0]
            if (!tm) { toast.show("tmux is not attached. \"Open tmux with its windows as tabs\" does that"); break }
            const show = l => {
                tm.listed.disconnect(show)
                const names = [...new Set(l.map(w => w.session))]
                palette.choose("Sessions and windows of tmux", l.map(w => ({ title: w.session + "  " + w.index + "  " + w.name, hint: (w.panes > 1 ? w.panes + " panes" : "") + (w.here && w.active ? " here" : ""), run: () => tm.go(w.session, w.id) }))
                    .concat([{ title: "New session…", hint: "", run: () => Qt.callLater(() => palette.type("Name of the new session", n => tm.newSession(n))) }])
                    .concat(names.map(n => ({ title: "End session " + n, hint: l.filter(w => w.session === n).length + " windows", run: () => ask("End the session " + n + "?", "Everything that runs in it ends.", "End", () => tm.endSession(n)) }))))
            }
            tm.listed.connect(show)
            tm.listAll()
            break
        }
        case "tmux_detach": { const tm = page.tmux || gates[0]; if (tm) tm.detach(); else toast.show("tmux is not attached"); break }
        case "tmux": newTab("", arg ? "tmux -CC new-session -A -s \"" + arg.replace(/["\\]/g, "") + "\"" : "tmux -CC new-session -A -s main"); break
        case "new_tab": if (page && page.tmux && !arg) page.tmux.run("new-window -c '#{pane_current_path}'"); else newTab(arg, !arg && t && Config.opts.sshSplits ? t.sshCommand() : ""); break
        case "profile": newTab("", "", arg); break
        case "set_profile": t.profile = arg; toast.show(arg ? "This pane uses the profile " + arg : "This pane uses the main settings"); break
        case "profiles": palette.choose("Open a tab with a profile", [["Main settings", ""]].concat(Config.profiles().map(n => [n, n])).map(([title, n]) => ({ title: title, hint: "", run: () => newTab("", "", n) }))); break
        case "new_local_tab": newTab("", ""); break
        case "new_tab_there": { const there = t ? t.sshCommand() : ""; if (there) newTab("", there); else say("This tab is on this computer"); break }
        case "split_there": { if (!t || !t.sshCommand()) say("This pane is on this computer"); else page.split(arg !== "down", "", false, undefined, true); break }
        case "new_tab_beside": openTab("", t && Config.opts.sshSplits ? t.sshCommand() : "", undefined, true); break
        case "new_tab_same": newTab(t ? t.currentDirectory() : "", t && Config.opts.sshSplits ? t.sshCommand() : ""); break
        case "new_window_same": App.newWindow("", "", { tabs: [{ tree: { cwd: t.currentDirectory(), profile: t.profile, ssh: t.sshCommand() } }], current: 0, size: [width, height] }); break
        case "duplicate_window": App.newWindow("", "", state()); break
        case "split_with": palette.choose("Split with a profile", [["Main settings", ""]].concat(Config.profiles().map(n => [n, n])).map(([title, n]) => ({ title: title, hint: "", run: () => page.split(arg === "right", "", false, n) }))); break
        case "tmux_window": { const tm = page.tmux || gates[0]; if (tm) tm.run("new-window"); else toast.show("tmux is not attached"); break }
        case "ssh_disconnect": if (t.sshHost) t.sendEscaped("\\r~."); else toast.show("This pane is not on a server"); break
        case "edit": { const f = field(); if (f && ["undo", "redo", "cut"].includes(arg)) f[arg](); break }
        case "toggle": if (typeof Config.value(arg) !== "boolean") toast.show("Not a switch: " + arg); else Config.set(arg, !Config.value(arg)); break
        case "mode": { const m = t.modes().find(m => m.name === arg); if (m) t.setMode(arg, !m.on); else toast.show("There is no mode called " + arg); break }
        case "toggle_tool": {
            const l = Config.opts.toolbeltItems.split(/[\s,]+/).filter(n => n)
            Config.set("toolbelt-items", (l.includes(arg) ? l.filter(n => n !== arg) : l.concat([arg])).join(" "))
            if (!Config.opts.toolbelt) Config.set("toolbelt", true)
            break
        }
        case "minimize": showMinimized(); break
        case "bring_all_to_front": for (const w of App.windows()) if (w !== win) w.comeForward(); comeForward(); break
        case "rename_window": if (arg) fixedTitle = arg; else palette.type("Title of the window", q => fixedTitle = q); break
        case "arrange_windows": if (!App.arrangeWindows(arg || "row")) toast.show("Here the desktop decides where windows are"); break
        case "window_style": {
            const plain = arg.endsWith("-plain"), where = arg.replace(/-plain$/, "")
            plainFrame = plain || where === "plain"
            if (where === "fullscreen") showFullScreen()
            else if (where === "maximized") showMaximized()
            else if (visibility !== Window.Windowed) showNormal()
            if (!["", "normal", "plain", "fullscreen", "maximized"].includes(where) && !App.place(win, where)) toast.show("Here the desktop decides where windows are")
            break
        }
        case "resize_window": {
            const c = t.cellSize, by = 4
            width = Math.max(minimumWidth, width + (arg === "wider" ? by * c.width : arg === "narrower" ? -by * c.width : 0))
            height = Math.max(minimumHeight, height + (arg === "taller" ? c.height : arg === "shorter" ? -c.height : 0))
            break
        }
        case "reset_size": t.resetFont(); if (visibility === Window.Windowed && !locked.width) { width = Config.opts.windowWidth; height = Config.opts.windowHeight } break
        case "about": dialog.show("axeTerm " + App.version(), "A fast, modern terminal with the glow of a CRT.\nFree software under the GPL, version 3 or later.", "Web page", () => App.openOutside("https://github.com/masterunix/axeTerm"), false, "qrc:/axeterm/icons/" + (Screen.devicePixelRatio > 1 ? 128 : 64) + ".png"); break
        case "help": App.openOutside("https://github.com/masterunix/axeTerm/" + (arg === "licenses" ? "#license" : "blob/master/docs/configuration.md" + (arg ? "#" + arg : ""))); break
        case "make_default": {
            const ours = arg !== "other"
            say(!App.makeDefaultTerminal(ours) ? "That did not work" : ours ? "axeTerm opens now where a terminal is wanted" : "axeTerm is not the default terminal any more"); break
        }
        case "check_updates": {
            const page = "https://github.com/masterunix/axeTerm/commits/master"
            toast.show("Asking GitHub…")
            App.checkForUpdates(r => {
                if (r.wrong) { ask("Check for updates", r.wrong, "Open the page", () => App.openOutside(page)); return }
                if (r.state === "current") { ask("axeTerm is up to date", "You have version " + App.version() + ", and there is nothing newer.", "OK", null); return }
                const cut = c => "• " + (c.length > 58 ? c.slice(0, 57) + "…" : c)
                if (r.version) { ask("axeTerm " + r.version + " is there", "You have " + App.version() + (r.changes.length ? ". New in it:\n" + r.changes.slice(0, 8).map(cut).join("\n") : "."), "Download", () => App.openOutside(r.page)); return }
                const cmd = App.updateCommand(), shown = r.changes.slice(0, 7), more = r.count - shown.length
                ask(r.count > 1 ? r.count + " changes since your version" : "One change since your version", shown.map(cut).join("\n") + (more > 0 ? "\n… and " + more + " more" : "")
                    + (cmd ? "\n\nAn update is built and tested in a tab, and installed if all is well." : ""), cmd ? "Update" : "Open the page", () => {
                    if (!cmd) { App.openOutside(page); return }
                    newTab("", cmd)
                    term.hold = true // what it says has to be read
                    win.page.customTitle = "update"
                })
            })
            break
        }
        case "connect_claude": Api.connectClaude(!Api.claudeConnected); break
        case "ssh": if (arg) newTab("", App.sshCommand(arg)); else palette.choose("Which server? A name, or user@server", [], q => (q.trim() && !App.sshHosts().includes(q.trim()) ? [q.trim()] : []).concat(App.sshHosts().filter(h => h.includes(q.trim()))).map(h => ({ title: h, hint: "", run: () => perform("ssh:" + h) }))); break
        case "new_window": App.newWindow(t && Config.opts.windowInheritDirectory ? t.currentDirectory() : ""); break
        case "close_pane": closePane(); break
        case "close_tab": closeTab(current); break
        case "close_window": close(); break
        case "quit": App.quitAll(); break
        case "reopen_window": if (!App.reopenWindow()) toast.show("No closed window to bring back"); break
        case "restart_axeterm": Qt.callLater(() => { if (!App.restartApp(arg || "")) toast.show(Config.opts.restoreSession ? "Not now: what runs here could not be kept running" : "This needs restore-session = true") }); break // whoever asked gets an answer first
        case "next_tab": selectTab((current + 1) % tabs.count); break
        case "previous_tab": selectTab((current + tabs.count - 1) % tabs.count); break
        case "goto_tab": selectTab(Number(arg) - 1); break
        case "last_used_tab": {
            let to = -1
            for (let i = 0; i < tabs.count; ++i) if (i !== current && (to < 0 || tabs.get(i).page.used > tabs.get(to).page.used)) to = i
            if (to >= 0) selectTab(to)
            break
        }
        case "goto_pane": { const q = page.order(page.tree)[Number(arg) - 1]; if (q) page.focusPane(q); break }
        case "stay_awake": App.setAwake(!App.awake()); toast.show(App.awake() ? "The computer stays awake as long as this is on" : "The computer may sleep again"); break
        case "smart_select": { if (!t.smartSelectAtMouse()) toast.show("Point at something first"); break }
        case "last_tab": selectTab(tabs.count - 1); break
        case "rename_tab": if (strip.visible) strip.renaming = page; break
        case "pick_tab_color": { const p = page; { const was = p.ownTint; pickColor("Color of tab", p.tint || cfg.accent, c => p.ownTint = String(c), () => p.ownTint = was) } break }
        case "tab_color": page.ownTint = arg; break
        case "duplicate_tab": { const s = page.save(), at = Math.max(current + 1, pins()); if (!s) { say("tmux makes its windows itself"); break } s.pinned = s.zoomed = false; addPage(at).restore(s); selectTab(at); break }
        case "reopen_tab": reopenTab(); break
        case "move_tab_left": if (current > 0) moveTab(current, current - 1); break
        case "move_tab_right": if (current < tabs.count - 1) moveTab(current, current + 1); break
        case "close_other_tabs": closeTabs(i => i !== current && !tabs.get(i).page.pinned); break
        case "close_tabs_after": closeTabs(i => i > current && !tabs.get(i).page.pinned); break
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
        case "toggle_hears": page.current.hears = !page.current.hears; break
        case "tab_to_new_window": detach(page); break
        case "tab_to_window": {
            const l = page.chosen ? chosenPages() : [page]
            if (l.some(p => p.tmux)) { say("tmux decides where its windows are"); break }
            App.otherWindows(win, all => {
                if (!all.length) { say("There is no other window"); return }
                if (arg) { const w = all.find(w => w.panes.includes(arg)); if (w) send(l, w); else say("No other window has that pane"); return }
                palette.choose(l.length > 1 ? "Move " + l.length + " tabs to…" : "Move the tab to…", all.map(w => ({ title: w.title,
                    hint: (w.workspace ? "workspace " + w.workspace + ", " : "") + (w.tabs > 1 ? w.tabs + " tabs" : "1 tab"), run: () => send(l, w) })))
            })
            break
        }
        case "pin_tab": { const l = page.chosen ? chosenPages() : [page], on = !page.pinned; for (const p of l) setPinned(indexOf(p), on); break }
        case "choose_tabs": if (arg === "none") chooseNone(); else for (let i = 0; i < tabs.count; ++i) tabs.get(i).page.chosen = tabs.count > 1; break
        case "close_chosen_tabs": closeTabs(i => tabs.get(i).page.chosen); break
        case "group_chosen_tabs": {
            const l = chosenPages(), go = name => { for (const p of l) if (indexOf(p) >= 0) { if (p.pinned) setPinned(indexOf(p), false); setGroup(indexOf(p), name) } chooseNone() } // some may have ended meanwhile
            if (!l.length) say("Choose tabs with Ctrl+click first")
            else if (arg) go(arg)
            else palette.type("Name of the group", go)
            break
        }
        case "merge_windows": {
            const others = App.windows().filter(w => w !== win)
            for (const w of others) {
                const under = w.buried, shut = w.folded
                for (const tm of w.gates.slice()) { w.releaseTmux(tm); attachTmux(tm) }
                for (const p of w.allPages()) {
                    const q = addPage()
                    q.visible = false // what you look at stays in front
                    q.receive(p.hand())
                    if (under.includes(p)) { tabs.remove(indexOf(q)); buried = buried.concat([q]) }
                    else seat(q)
                }
                takeFolds(shut)
                closed = closed.concat(w.allClosed()).slice(-20)
                w.closing = true
                w.close()
            }
            fitTmux()
            App.gather(win, !others.length) // those of other axeTerms
            break
        }
        case "previous_group":
        case "next_group": {
            const l = groups().filter(g => inBar().some(p => p.group === g))
            if (!l.length) { toast.show("There are no groups"); break }
            const from = l.indexOf(page.group), g = name === "next_group" ? l[(from + 1) % l.length] : l[((from < 0 ? 0 : from) + l.length - 1) % l.length]
            for (let i = 0; i < tabs.count; ++i) if (tabs.get(i).page.group === g) { selectTab(i); break }
            break
        }
        case "clear_replay": t.forgetFrames(); toast.show("The replay is empty"); break
        case "save_recording": { const f = t.saveRecording(); toast.show(f ? "Saved " + f : "Nothing recorded yet"); break }
        case "play_recording": if (arg) replay.play(arg); else pickFile("Recording to play", ["Recordings (*.cast)"], f => replay.play(f)); break
        case "modes": palette.choose("Switch", t.modes().map(m => ({ title: m.name, hint: m.on ? "on" : "off", run: () => t.setMode(m.name, !m.on) }))); break
        case "download": if (!t.sshHost) toast.show("This pane is not on a server"); else if (arg) t.download(arg); else palette.type("File or folder on " + t.sshHost, q => t.download(q)); break
        case "add_trigger": palette.type("For example: notify ^Build done", q => { const wrong = Config.addLine("trigger", q); toast.show(wrong || "Added") }); break
        case "toggle_triggers": Config.set("triggers", !Config.opts.triggers); toast.show(Config.opts.triggers ? "Triggers are on" : "Triggers are off"); break
        case "new_script": palette.type("Name of the script", q => { const f = App.newScript(q); if (f) App.openFile(f) }); break
        case "scripts_folder": App.newScript("example"); App.openFolder(Config.path.replace(/[^/]*$/, "scripts")); break
        case "print": t.printPaper(arg || "screen"); break
        case "copy_last_run": { // the command with what it printed
            const r = t.lastRun()
            if (!r.command) { toast.show("No command yet"); break }
            App.copyText(runText(r, arg === "markdown"))
            toast.show("Copied " + r.command + " with its output")
            break
        }
        case "show_changes": { // until q
            const dir = arg || (t.sshHost ? "" : t.currentDirectory())
            if (!App.gitBranch(dir)) { toast.show("There is no git repository here"); break }
            // What a repository brings along may not start programs. How it is shown is up to you, not to it.
            newTab(dir, "sh -c \"GIT_PAGER=$(git config --global core.pager || echo less) LESS=R exec git -c core.fsmonitor=false diff --no-ext-diff --no-textconv --stat --patch HEAD\"")
            page.customTitle = "changes"
            break
        }
        case "copy_runs": {
            const l = t.runs(t.hasSelection)
            if (!l.length) { toast.show("No finished command" + (t.hasSelection ? " in the selection" : "")); break }
            const text = l.map(r => arg === "commands" ? r.command : arg === "output" ? (r.output || "").replace(/\s+$/, "") : runText(r, arg === "markdown")).join("\n")
            App.copyText(text, arg === "html" ? "<pre>" + text.replace(/&/g, "&amp;").replace(/</g, "&lt;") + "</pre>" : "")
            toast.show("Copied " + l.length + (l.length > 1 ? " commands" : " command"))
            break
        }
        case "clear_history": App.clearRecent(); toast.show("Forgotten, here and on the disk"); break
        case "copy_last_command": { const c = t.lastRun(false).command; if (c) App.copyText(c); toast.show(c ? "Copied " + c : "No command yet"); break }
        case "read": { const s = t.selectedText() || t.lastRun().output; if (s) reader.show(s); else toast.show("Select something first"); break }
        case "show_as": { const s = t.pretty(arg); if (s) composer.show(s); else toast.show(t.selectedText() ? "The selection is not that" : "Select something first"); break }
        case "find_cursor": t.scrollToEdge(false); page.current.findCursor(); break
        case "show_selection": if (!t.showSelection()) toast.show("Nothing is selected"); break
        case "script": Api.runScript(arg); break
        case "move_float": if (!page.nudge(arg === "left" ? -0.05 : arg === "right" ? 0.05 : 0, arg === "up" ? -0.05 : arg === "down" ? 0.05 : 0)) toast.show("This pane does not float"); break
        case "float_pane": if (!page.toggleFloat()) toast.show("It needs another pane to float over"); break
        case "new_float": page.newFloat(); break
        case "toggle_floats": if (page.floats.length) page.showFloats(!page.floatsShown); else page.newFloat(); break
        case "group_tab": if (arg) setGroup(current, arg); else palette.choose("Name of the group", [], q => (q.trim() && !groups().includes(q.trim()) ? [q.trim()] : []).concat(groups().filter(g => g.toLowerCase().includes(q.trim().toLowerCase()))).map(g => ({ title: g, hint: groups().includes(g) ? "" : "new", run: () => setGroup(current, g) }))); break
        case "ungroup_tab": {
            const g = page.group
            page.group = outer(g)
            let last = -1
            for (let k = 0; k < tabs.count; ++k) if (inside(groupAt(k), g)) last = k
            if (last > current) moveTab(current, last)
            ++groupStamp
            break
        }
        case "nest_group": if (arg) nest(arg); else palette.choose("Into which group", [], q => (q.trim() && !groups().includes(q.trim()) ? [q.trim()] : []).concat(groups().filter(g => !outer(g) && g !== page.group && g.toLowerCase().includes(q.trim().toLowerCase()))).map(g => ({ title: g, hint: groups().includes(g) ? "" : "new", run: () => nest(g) }))); break
        case "unnest_group": { const g = page.group; if (outer(g)) renameGroup(g, labelOf(g)); else say("This group is not inside another one"); break }
        case "fold_group": { const g = arg || page.group; if (g) fold(g, !folded.includes(g)); else toast.show("This tab is in no group"); break }
        case "broadcast_off": broadcastAll = false; for (const p of allPages()) { p.broadcast = false; for (const q of p.panes) q.hears = false } toast.show("Typing goes to one pane"); break
        case "toggle_broadcast_all": broadcastAll = !broadcastAll; toast.show(broadcastAll ? "Typing goes to every pane of every tab" : "Typing goes to one pane"); break
        case "pane_to_new_tab": movePane(null); break
        case "pane_to_new_window": {
            const from = page, q = from.current
            if (from.tmux || (from.panes.length < 2 && tabs.count < 2) || !from.release(q)) break
            App.newWindow("", "", { pane: q })
            if (!from.panes.length) removePage(from)
            break
        }
        case "pane_to_tab": {
            const l = []
            for (let i = 0; i < tabs.count; ++i) { const p = tabs.get(i).page; if (p !== page && !p.tmux) l.push({ title: (i + 1) + "  " + p.title, hint: "", run: () => { if (indexOf(p) >= 0) movePane(p) } }) }
            if (l.length) palette.choose("Move this pane to", l); else toast.show("There is no other tab")
            break
        }
        case "swap_pane": page.swap(arg === "left" ? -1 : arg === "right" ? 1 : 0, arg === "up" ? -1 : arg === "down" ? 1 : 0); break
        case "bury_tab": bury(); break
        case "buried_tabs": if (buried.length) palette.choose("Bring back", buried.map(p => ({ title: p.title, hint: p.running ? "running" : "", run: () => unbury(p) }))); else toast.show("No tab is hidden"); break
        case "restart": { const tm = page.tmux, pane = page.current.tmuxPane, go = () => { if (!tm) t.restart(); else if (gates.includes(tm)) tm.restart(pane) }, busy = Config.opts.confirmClose ? t.unfinished().join(", ") : ""; if (busy) ask("Restart this pane?", "Still running: " + busy, "Restart", go); else go(); break }
        case "instant_replay": replay.open ? replay.hide() : replay.show(); break
        case "recent_folders": palette.choose("Go to a folder", App.folders().map(d => ({ title: d, hint: "", run: () => enter(d) }))); break
        case "open_quickly": {
            const l = []
            for (let i = 0; i < tabs.count; ++i) for (const q of tabs.get(i).page.panes) l.push({ title: q.term.title + (q.term.folder ? "  " + q.term.folder : ""), hint: "tab " + (i + 1), run: () => reveal(q) })
            for (const p of buried) l.push({ title: p.title, hint: "hidden tab", run: () => unbury(p) })
            for (const n of Config.profiles()) l.push({ title: n, hint: "profile", run: () => newTab("", "", n) })
            for (const n of App.arrangements()) l.push({ title: n, hint: "saved windows", run: () => App.restoreArrangement(n) })
            for (const h of App.sshHosts()) l.push({ title: h, hint: "server", run: () => perform("ssh:" + h) })
            for (const d of App.folders()) l.push({ title: d, hint: "folder", run: () => newTab(d, "") })
            palette.choose("A tab, folder, server, profile or saved windows", l)
            break
        }
        case "annotate": if (arg) t.addMark(arg); else palette.type("A note for this line", q => t.addMark(q)); break
        case "marks": { const l = t.marks(); if (l.length) palette.choose("Go to a mark", l.map(m => ({ title: m.note ? m.note + (m.text ? "  |  " + m.text : "") : m.text || "(empty line)", hint: "", run: () => t.scrollToRow(m.row) }))); else toast.show("No marks yet"); break }
        case "fold": { const n = t.fold(arg || (t.hasSelection ? "selection" : "output")); toast.show(n ? "Folded " + n + " lines. A click on what is left opens them" : "Nothing to fold here"); break }
        case "unfold": if (!t.unfold()) toast.show("Nothing is folded"); break
        case "clear_above": { const n = t.clearAbove(arg || (t.hasSelection ? "selection" : "prompt")); toast.show(n ? "Removed " + n + " lines" : "Nothing above"); break }
        case "clear_marks": t.forgetMarks(); toast.show("Removed all marks"); break
        case "links": { const l = t.links(); if (l.length) palette.choose("Open a link", l.map(u => ({ title: u, hint: "", run: () => t.follow(u) }))); else toast.show("No links here"); break }
        case "filter": palette.choose("Show only lines with", [], q => q.length < 2 ? [] : t.find(q, 300).map(h => ({ title: h.line, hint: "", run: () => { search.show(t); search.look(q, h.line, h.same) } }))); break
        case "captured_output": if (caught.length) palette.choose("Caught by triggers", caught.map(c => ({ title: c.text, hint: "", run: () => { if (reveal(c.pane)) { search.show(c.pane.term); search.look(c.text) } } }))); else toast.show("Nothing caught yet. Add a \"capture\" trigger"); break
        case "coprocess": if (arg) t.startCoprocess(arg); else palette.type("Command that reads the output and types for you", q => t.startCoprocess(q)); break
        case "stop_coprocess": t.stopCoprocess(); break
        case "copy_as": toast.show(t.copyAs(arg) ? "Copied" : "Select something first"); break
        case "paste_as": { const wrong = t.pasteAs(arg); if (wrong) toast.show(wrong); break }
        case "paste_file": pickFile("File to paste as Base64", [], f => { const wrong = t.pasteAs("file", f); if (wrong) toast.show(wrong) }); break
        case "paste_edited": composer.show(App.clipboardText()); break
        case "password": if (arg) t.typePassword(arg); else if (App.passwords().length) palette.choose("Type a password", App.passwords().map(n => ({ title: n, hint: "", run: () => t.typePassword(n) }))); else toast.show("No password saved yet"); break
        case "save_password": palette.type("A name for the password", n => Qt.callLater(() => palette.type("Password for " + n, s => App.storePassword(n, s, win), true))); break
        case "forget_password": palette.choose("Forget a password", App.passwords().map(n => ({ title: n, hint: "", run: () => { App.forgetPassword(n); toast.show("Forgot " + n) } }))); break
        case "next_pane": page.cycle(1); break
        case "previous_pane": page.cycle(-1); break
        case "focus_left": page.focusTowards(-1, 0, Config.opts.splitNavigationWraps); break
        case "focus_right": page.focusTowards(1, 0, Config.opts.splitNavigationWraps); break
        case "focus_up": page.focusTowards(0, -1, Config.opts.splitNavigationWraps); break
        case "focus_down": page.focusTowards(0, 1, Config.opts.splitNavigationWraps); break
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
        case "next_agent": Api.visitNext(); break
        case "plugin": { const [name, id] = [arg.slice(0, arg.indexOf(":")), arg.slice(arg.indexOf(":") + 1)]; Api.runCommand(name, id, t ? t.paneId : ""); break }
        case "copy_mode": t.startCopyMode(); break
        case "adjust_selection": t.adjustSelection(arg); break
        case "set_mark": t.setMark(); toast.show("Marked this line"); break
        case "previous_note": if (!t.jumpMark(-1, true)) toast.show("No note above"); break
        case "next_note": if (!t.jumpMark(1, true)) toast.show("No note below"); break
        case "previous_mark": if (!t.jumpMark(-1, false, arg === "any")) toast.show("No mark above"); break
        case "next_mark": if (!t.jumpMark(1, false, arg === "any")) toast.show("No mark below"); break
        case "jump_to_mark": { const m = t.marks()[0]; if (m) t.scrollToRow(m.row); else toast.show("No mark yet"); break }
        case "select_output": if (!t.selectOutput()) toast.show("No finished command found (needs shell integration)"); break
        case "select_command": if (!t.selectCommand()) toast.show("No command yet (needs shell integration)"); break
        case "open_selection": { const s = t.selectedText().trim(); if (s) t.follow(s); else toast.show("Select something first"); break }
        case "save_selection": {
            const s = t.selectedText(), go = f => { const wrong = App.writeText(f, s); toast.show(wrong || "Saved " + f) }
            if (!s) toast.show("Select something first"); else if (arg) go(arg); else pickFile("Save the selection as", ["Text (*.txt)", "All files (*)"], go, true)
            break
        }
        case "next_match": if (search.open) t.searchNext(true); else search.show(t); break
        case "previous_match": if (search.open) t.searchNext(false); else search.show(t); break
        case "clear_search": search.show(t); search.look(""); search.hide(); break
        case "clear_scrollback": t.clearScrollback(); break
        case "reset_charset": t.resetCharset(); break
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
        case "switch_tab": overview.step(arg === "back" ? -1 : 1); break
        case "lock_size": locked = locked.width ? Qt.size(0, 0) : Qt.size(width, height); toast.show(locked.width ? "The window keeps its size" : "The window can change its size again"); break
        case "tab_overview": overview.open ? overview.hide() : overview.show(); break
        case "inspector": { const i = inspectorLazy.load(); i.visible = !i.visible; break }
        case "save_arrangement": {
            const save = n => App.saveArrangement(n, (wrong, count) => { if (wrong || count >= 0) toast.show(wrong || (count > 1 ? "Saved " + count + " windows as " : "Saved the window as ") + n) }) // -1: a later one took its place
            if (arg) save(arg); else palette.type("Name these windows, then press Enter", save)
            break
        }
        case "save_window": {
            const save = n => App.saveArrangement(n, (wrong, count) => { if (wrong || count >= 0) toast.show(wrong || "Saved the window as " + n) }, win)
            if (arg) save(arg); else palette.type("Name this window, then press Enter", save)
            break
        }
        case "load_arrangement": pickFile("Saved windows to open", ["Saved windows (*.json)"], f => { if (!App.openArrangement(f)) toast.show("There are no windows in " + f) }); break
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
        case "toggle_logging": { const was = t.logging, f = t.toggleLog(); if (f || was) toast.show(f ? "Logging to " + f : "Logging stopped"); break }
        case "alert_when_done": page.current.alertWhenDone = !page.current.alertWhenDone; break
        case "toggle_read_only": t.readOnly = !t.readOnly; App.touch(); break
        case "toggle_mouse_reporting": t.mouseReporting = !t.mouseReporting; toast.show(t.mouseReporting ? "Programs get the mouse" : "The mouse only selects"); break
        case "toggle_status_bar": Config.set("status-bar", !Config.opts.statusBar); break
        case "toggle_toolbelt": Config.set("toolbelt", !Config.opts.toolbelt); if (!Config.opts.toolbelt) refocus(); break
        case "browser": if (page.tmux) { say("tmux decides what its panes are"); break } if (arg) page.openUrl(arg.includes("://") ? arg : "https://" + arg); else palette.type("Address of the page", q => page.openUrl(q.includes("://") ? q : /^(localhost|127\.)/.test(q) ? "http://" + q : "https://" + q)); break
        case "toggle_line_times": Config.set("line-times", !Config.opts.lineTimes); break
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
            settingsLazy.load()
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
        case "pick_text_color": pickLookColor("Text color", "text"); break
        case "pick_screen_color": pickLookColor("Screen color", "screen"); break
        case "look": Config.applyLook(arg); break
        case "set": { const cut = arg.indexOf("="); if (cut < 1 || !Config.set(arg.slice(0, cut), arg.slice(cut + 1))) toast.show("That cannot be set: " + arg); break }
        case "text": t.sendEscaped(arg); break
        case "screenshot": App.screenshot(win, arg); break
        default: toast.show("Unknown action: " + name)
        }
    }
    Connections {
        target: Api
        function holder(pane) {
            for (let i = 0; i < tabs.count; ++i) for (const q of tabs.get(i).page.panes) if (q.term === pane) { Api.found(); return [i, q] }
            for (const p of buried) for (const q of p.panes) if (q.term === pane) { unbury(p); Api.found(); return [current, q] }
            return null
        }
        function onRevealPane(pane, look, line, same) {
            const at = holder(pane)
            if (!at) return
            win.comeForward()
            win.selectTab(at[0])
            win.uncover()
            win.page.focusPane(at[1])
            if (look) { search.show(pane); search.look(look, line, same) }
        }
        function onFoundElsewhere(text, hits) { elsewhereTimer.add(text, hits) }
        function onPerformIn(pane, action) { const at = holder(pane); if (at) { win.selectTab(at[0]); win.page.focusPane(at[1]); win.perform(action) } }
        function onSaid(text) { if (win.active || win === App.frontWindow()) toast.show(text) }
    }
    Connections {
        target: App
        function onAction(window, spec) { if (window === win) win.perform(spec) }
        function onRecentChanged(kind) { if (kind === "clips") win.clips = App.recent(kind); else win.commands = App.recent(kind) }
    }
    Connections {
        target: Config
        function onChanged() { if (Config.errors.length) toast.show(Config.errors[0]) }
        function onSaid(text) { if (win.active) win.say(text) }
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
                rightMargin: (strip.edge === "right" ? strip.reserved : 0) + (beltSlot.active ? beltSlot.width : 0)
            }
        }
        Loader {
            id: beltSlot
            active: Config.opts.toolbelt
            sourceComponent: Component { Toolbelt { win: self } }
            width: Math.max(120, Math.min(Config.opts.toolbeltWidth, parent.width / 2))
            x: area.x + area.width; y: area.y; height: area.height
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
            visible: cfg.opts.statusBar && !(cfg.opts.statusBarPanes && win.page && win.page.panes.length > 1 && !win.page.tmux && !win.page.zoomed)
            glassy: effects.glassy
            pane: win.page ? win.page.current : null
            x: area.x; width: area.width + (beltSlot.active ? beltSlot.width : 0)
            y: area.y + area.height
        }
    }
    Component { id: pageComponent; TabPage { host: win; anchors.fill: parent; visible: false; opaque: effects.glassy; soft: effects.soft; res: effects.res; ratio: effects.ratio } }

    Effects {
        id: effects
        width: stage.width; height: stage.height; content: stage; cfg: win.cfg; still: strip; still2: status
        plains: win.page ? win.page.plains.map(r => Qt.rect(area.x + r.x, area.y + r.y, r.width, r.height)) : []
    }
    }
    Loader {
        anchors.fill: parent
        active: cfg.opts.customShader !== ""
        sourceComponent: CustomShaders { picture: win.finished; host: win; pane: win.term; ratio: effects.ratio }
    }
    Rectangle { // windows in the background step back
        anchors.fill: parent
        visible: opacity > 0
        color: win.cfg.background
        opacity: win.active ? 0 : Math.max(0, Math.min(0.9, Config.opts.unfocusedWindowDim))
    }
    Lazy { id: inspectorLazy; win: self; file: "Inspector.qml" }

    SearchBar {
        id: search
        cfg: win.cfg
        anchors { top: parent.top; right: parent.right; topMargin: (strip.edge === "top" ? strip.reserved : 0) + 10; rightMargin: (strip.edge === "right" ? strip.reserved : 0) + 18 }
        onClosed: win.refocus()
    }
    Lazy { id: composerLazy; win: self; file: "Composer.qml" }
    Lazy { id: aiPanelLazy; win: self; file: "AiPanel.qml" }
    Lazy { id: agentListLazy; win: self; file: "Agents.qml" }
    Lazy { id: overviewLazy; win: self; file: "Overview.qml" }
    Lazy { id: settingsLazy; win: self; file: "SettingsPanel.qml" }
    Lazy { id: readerLazy; win: self; file: "Reader.qml" }
    Lazy { id: replayLazy; win: self; file: "Replay.qml" }
    CommandPalette { id: palette; win: win }
    ContextMenu { id: menu; win: win }
    Lazy { id: colorsLazy; win: self; file: "ColorPicker.qml" }
    DropArea { // a tab from another window, wherever that is from
        id: tabDrop
        readonly property string kind: "application/x-axeterm-tab"
        anchors.fill: parent
        keys: [kind]
        onDropped: d => {
            let t = null
            try { t = JSON.parse(d.getDataAsString(kind)) } catch (e) {}
            if (!t || !Array.isArray(t.panes)) return
            const at = strip.slotAt(d.x, d.y)
            d.accept(Qt.MoveAction)
            Qt.callLater(() => win.welcome(t, at))
        }
        Rectangle { anchors.fill: parent; visible: tabDrop.containsDrag; color: Qt.alpha(win.cfg.accent, 0.06); border { width: 2; color: win.cfg.accent } }
    }
    function pickFile(title, filters, then, saves) { Qt.createComponent("AskForFile.qml").createObject(win, { title: title, nameFilters: filters, then: then, saves: saves === true }).open() }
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
