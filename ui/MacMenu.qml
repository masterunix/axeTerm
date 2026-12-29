// axeTerm - what the menus at the top of a Mac's screen hold: those of iTerm2, in its order. macmenu.mm draws them. GPL-3.0-or-later.
import QtQuick
import AxeTerm

QtObject {
    id: bar
    property var calls: ({}) // what entries do that have no action of their own, by menu

    // An entry: title and action; on: has a tick; can: is of use now; alt: takes the place of the one before while Option is held;
    // native: what the system does with it; run: instead of an action. null is a line. Lists are made anew whenever their menu opens.
    function i(title, action, more) { return Object.assign({ title: title, action: action }, more || {}) }
    function sub(title, items, more) { return Object.assign({ title: title, items: items }, more || {}) }
    function some(l, none) { return l.length ? l : [{ title: none, can: () => false }] }
    readonly property var picked: ({ can: w => !!w.term && w.term.hasSelection })
    readonly property var inTmux: ({ can: w => !!w.page.tmux || w.gates.length > 0 })
    readonly property var onServer: ({ can: w => !!w.term && !!w.term.sshHost })
    readonly property var floats: ({ can: w => !!w.page && w.page.floating(w.page.current) })
    function flag(title, option, more) { return i(title, "toggle:" + option, Object.assign({ on: () => Config.value(option) === true }, more || {})) }
    function mode(title, name) { return i(title, "mode:" + name, { on: w => !!w.term && w.term.modes().some(m => m.name === name && m.on), can: w => !!w.term }) }
    function same(w, more) { return { tabs: [{ tree: Object.assign({ cwd: w.term.currentDirectory(), profile: w.term.profile, ssh: w.term.sshCommand() }, more || {}) }], current: 0, size: [w.width, w.height] } }

    readonly property var menus: [
        sub("axeTerm", [
            { title: "About axeTerm", native: "orderFrontStandardAboutPanel:" },
            null,
            i("Check for Updates…", "check_updates"),
            null,
            i("Settings…", "settings"),
            i("Edit Configuration File", "open_config"),
            i("Reload Configuration", "reload_config"),
            null,
            sub("Services", [], { tag: "services" }),
            null,
            { title: "Hide axeTerm", native: "hide:", key: "Ctrl+H" },
            { title: "Hide Others", native: "hideOtherApplications:", key: "Ctrl+Alt+H" },
            { title: "Show All", native: "unhideAllApplications:" },
            null,
            flag("Secure Keyboard Entry", "secure-keyboard-entry", { key: "Ctrl+Alt+S" }),
            i("Make axeTerm Default Term", "make_default", { can: () => !App.isDefaultTerminal(), always: true }),
            i("Make Terminal Default Term", "make_default:other", { can: () => App.isDefaultTerminal(), always: true }),
            null,
            i(() => Api.claudeConnected ? "Uninstall Claude Code Integration" : "Install Claude Code Integration", "connect_claude", { can: () => Api.claudeInstalled }),
            null,
            i("Restart axeTerm, Programs Go On", "restart_axeterm"),
            i("Quit axeTerm", "quit", { always: true })
        ]),
        sub("Shell", [
            i("New Window", "new_window", { always: true }),
            i("New Window with Current Profile", "new_window_same"),
            null,
            i("New Tab", "new_tab", { always: true }),
            i("New Tab Next to Current Tab", "new_tab_beside", { alt: true }),
            i("New Tab with Current Profile", "new_tab_same"),
            null,
            i("New Floating Pane with Current Profile", "new_float"),
            null,
            i("Duplicate Window", "duplicate_window"),
            i("Duplicate Tab", "duplicate_tab"),
            null,
            i("Split Horizontally with Current Profile", "split_down"),
            i("Split Vertically with Current Profile", "split_right"),
            i("Split Horizontally…", "split_with:down"),
            i("Split Vertically…", "split_with:right"),
            null,
            i("Save Contents…", "save_output"),
            i("Save Selected Text…", "save_selection", picked),
            null,
            i("Close", "close_pane"),
            i("Close Terminal Window", "close_window"),
            i("Close All Panes in Tab", "close_tab"),
            null,
            i("Undo Close", "reopen_tab", { can: w => w.allClosed().length > 0 }),
            i("Reopen Closed Window", "reopen_window"),
            null,
            sub("Broadcast Input", [
                i("Send Input to Current Session Only", "broadcast_off", { on: w => !w.broadcastAll && !w.page.broadcast && !w.page.panes.some(p => p.hears) }),
                i("Broadcast Input to All Panes in All Tabs", "toggle_broadcast_all", { on: w => w.broadcastAll }),
                i("Broadcast Input to All Panes in Current Tab", "toggle_broadcast", { on: w => w.page.broadcast }),
                i("Toggle Broadcast Input to Current Session", "toggle_hears", { on: w => w.page.current.hears })
            ]),
            null,
            sub("tmux", [
                i("Attach", "tmux"),
                i("Detach", "tmux_detach", inTmux),
                null,
                i("New Tmux Tab", "tmux_window", inTmux),
                null,
                i("Dashboard", "tmux_sessions", inTmux)
            ]),
            sub("ssh", [
                i("Log In to a Server…", "ssh"),
                null,
                i("Disconnect", "ssh_disconnect", onServer),
                i("Download Files…", "download", onServer)
            ]),
            null,
            sub("Print", [
                i("Screen", "print:screen"),
                i("Selection", "print:selection", picked),
                i("Buffer", "print:all"),
                null,
                i("In Color", "print:color")
            ])
        ]),
        sub("Edit", [
            i("Undo", "edit:undo", { can: w => !!w.field() && w.field().canUndo }),
            i("Redo", "edit:redo", { can: w => !!w.field() && w.field().canRedo }),
            null,
            i("Cut", "edit:cut", { can: w => !!w.field() && !!w.field().selectedText }),
            i("Copy", "copy", { can: w => w.field() ? !!w.field().selectedText : !!w.term && w.term.hasSelection }),
            i("Copy Mode", "copy_mode", { on: w => w.term.copyMode }),
            sub("Copy Special", [
                i("Copy with Minimal Prompts", "copy_runs"),
                i("Copy with Minimal Prompts in Markdown Wrapper", "copy_runs:markdown"),
                i("Copy with Minimal Prompts in HTML", "copy_runs:html"),
                null,
                i("Copy with Styles", "copy_as:styled", picked),
                i("Copy as HTML", "copy_as:html", picked),
                i("Copy with Control Sequences", "copy_as:codes", picked),
                i("Copy as One Line", "copy_as:line", picked),
                null,
                i("Copy Commands Only", "copy_runs:commands"),
                i("Copy Output Only", "copy_runs:output"),
                i("Copy Output of Last Command", "copy_last_output")
            ]),
            i("Paste", "paste"),
            sub("Paste Special", [
                i("Advanced Paste…", "paste_edited"),
                i("Paste Selection", "paste_selection"),
                i("Paste File Base64-Encoded", "paste_file"),
                null,
                i("Paste Slowly", "paste_slowly"),
                i("Paste as One Quoted Word", "paste_escaped"),
                i("Paste as One Line", "paste_as:line"),
                i("Paste as Plain Characters", "paste_as:plain"),
                i("Paste with Tabs as Spaces", "paste_as:spaces"),
                null,
                flag("Warn Before Multi-Line Paste", "paste-protection")
            ]),
            null,
            sub("Replace Selection", [
                i("Render Selection Natively", "read"),
                i("Show as Pretty-Printed JSON", "show_as:json", picked),
                i("Show as Base 64-Encoded Value", "show_as:encoded", picked),
                i("Show as Base 64-Decoded Value", "show_as:decoded", picked)
            ]),
            null,
            i("Engage Artificial Intelligence", "ai_ask"),
            i("Explain Output with AI", "ai_explain"),
            i("Fix the Last Command with AI", "ai_fix"),
            null,
            sub("Snippets", () => some(Config.entries("snippet").map(s => i(s.name, "text:" + s.value)), "No snippet yet: snippet = name=text")),
            sub("Actions", () => some(Config.entries("palette-entry").map(e => i(e.name, e.value)), "None yet: palette-entry = name=action")),
            null,
            i("Open Selection", "open_selection", picked),
            i("Jump to Selection", "show_selection", picked),
            null,
            i("Select All", "select_all"),
            i("Select Output of Last Command", "select_output"),
            i("Select Current Command", "select_command"),
            null,
            sub("Find", [
                i("Find…", "search"),
                i("Find Next", "next_match"),
                i("Find Previous", "previous_match"),
                i("Use Selection for Find", "search_selection", picked),
                i("Clear Find", "clear_search"),
                i("Find Globally…", "search_all"),
                null,
                i("Find URLs", "links"),
                null,
                i("Filter", "filter")
            ]),
            null,
            sub("Marks and Annotations", [
                i("Set Mark", "set_mark"),
                i("Jump to Mark", "jump_to_mark"),
                null,
                i("Next Mark", "next_mark:any"),
                i("Previous Mark", "previous_mark:any"),
                null,
                i("Add Annotation at Cursor", "annotate"),
                null,
                i("Next Annotation", "next_note"),
                i("Previous Annotation", "previous_note"),
                null,
                sub("Alerts", [i("Alert on Next Mark", "alert_when_done", { on: w => w.page.current.alertWhenDone })]),
                null,
                i("Remove All Marks", "clear_marks")
            ]),
            sub("Named Marks", w => some(w && w.term ? w.term.marks().filter(m => m.note).map(m => ({ title: m.note, run: () => w.term.scrollToRow(m.row) })) : [], "No mark has a name")),
            null,
            i("Fold Selected Lines", "fold"),
            i("Fold All", "fold:all"),
            i("Unfold All", "unfold"),
            null,
            i("Clear Buffer", "clear"),
            i("Clear Instant Replay", "clear_replay"),
            i("Clear Scrollback Buffer", "clear_scrollback"),
            i("Clear to Start of Selection", "clear_above:selection", picked),
            i("Clear to Last Mark", "clear_above:prompt"),
            null
        ]),
        sub("View", [
            i("Show Tab Bar", "toggle_tab_bar", { on: () => Config.opts.tabBar !== "never" }),
            i("Toggle Full Screen", "toggle_fullscreen", { on: w => w.visibility === Window.FullScreen }),
            null,
            sub("Toolbelt", () => [i("Show Toolbelt", "toggle_toolbelt", { on: () => Config.opts.toolbelt }), null].concat(
                [["notes", "Notes"], ["folders", "Recent Directories"], ["commands", "Command History"], ["jobs", "Jobs"], ["caught", "Captured Output"], ["snippets", "Snippets"], ["marks", "Named Marks"]]
                    .map(([n, title]) => i(title, "toggle_tool:" + n, { on: () => Config.opts.toolbeltItems.split(/[\s,]+/).includes(n) })))),
            null,
            i("Use Transparency", "toggle_opacity", { on: () => Config.opts.backgroundOpacity < 1 }),
            null,
            i("Find Cursor", "find_cursor"),
            null,
            i("Show Annotations", "marks"),
            i("Show Composer", "composer"),
            flag("Show Cursor Guide", "cursor-guide"),
            i("Show Timestamps", "toggle_line_times", { on: () => Config.opts.lineTimes }),
            null,
            flag("Auto Command Completion", "suggest-commands"),
            null,
            i("Open Quickly", "open_quickly"),
            i("Command Palette", "command_palette"),
            i("Show All Tabs", "tab_overview"),
            null,
            i("Maximize Active Pane", "toggle_zoom", { on: w => !!w.page.zoomed }),
            null,
            i("Make Text Bigger", "increase_font"),
            i("Make Text Normal Size", "reset_font"),
            i("Restore Text and Session Size", "reset_size", { alt: true }),
            i("Make Text Smaller", "decrease_font"),
            null,
            i("Start Instant Replay", "instant_replay"),
            null,
            sub("Look", () => Config.looks().map(l => i(l.title, "look:" + l.name, { on: () => Config.opts.look === l.name }))),
            i("Effects", "toggle_effects", { on: () => Config.opts.effects }),
            i("Status Bar", "toggle_status_bar", { on: () => Config.opts.statusBar })
        ]),
        sub("Session", [
            i("Edit Session…", "settings"),
            null,
            i("Run Coprocess…", "coprocess"),
            i("Stop Coprocess", "stop_coprocess", { can: w => !!w.term && w.term.coprocess }),
            null,
            i("Restart Session", "restart"),
            i("Duplicate Session", "new_tab_same"),
            sub("Clone Session", [
                i("In New Tab", "new_tab_same"),
                i("In New Window", "new_window_same"),
                i("Split Vertically", "split_right"),
                i("Split Horizontally", "split_down"),
                i("In Floating Pane", "new_float")
            ]),
            null,
            i("Open Autocomplete…", "autocomplete"),
            i("Open Command History…", "command_history"),
            i("Open Recent Directories…", "recent_folders"),
            i("Open Paste History…", "paste_history"),
            null,
            sub("Triggers", [
                i("Add Trigger…", "add_trigger"),
                i("Edit Triggers", "open_config"),
                i("Captured Output…", "captured_output"),
                null,
                i("Enable All", "set:triggers=true", { on: () => Config.opts.triggers }),
                i("Disable All", "set:triggers=false", { on: () => !Config.opts.triggers })
            ]),
            null,
            i("Reset", "reset"),
            i("Reset Character Set", "reset_charset"),
            null,
            sub("Move Session", [
                i("Move Session to Window", "pane_to_new_window"),
                i("Move Session to Tab", "pane_to_new_tab"),
                i("Move Session to Split Pane", "pane_to_tab"),
                i("Move Session to Floating Pane", "float_pane", { on: w => w.page.floating(w.page.current) })
            ]),
            null,
            sub("Log", [
                i("Log to File", "toggle_logging", { on: w => w.term.logging }),
                null,
                i("Import Recording", "play_recording"),
                i("Export Recording", "save_recording")
            ]),
            null,
            i("Make Screenshot…", "screenshot"),
            null,
            sub("Terminal State", w => (w && w.term ? w.term.modes() : []).map(m => mode(m.name.replace(/\b[a-z]/g, c => c.toUpperCase()), m.name)).concat([null, i("Mouse for Programs", "toggle_mouse_reporting", { on: w => w.term.mouseReporting }), i("Read-Only", "toggle_read_only", { on: w => w.term.readOnly })])),
            null,
            i("Bury Session", "bury_tab", { can: w => w.tabModel.count > 1 }),
            sub("Buried Sessions", w => some((w ? w.buried : []).map(p => ({ title: p.title, run: () => w.unbury(p) })), "No session is buried"))
        ]),
        sub("Scripts", () => [
            sub("Manage", [
                i("New Python Script", "new_script"),
                null,
                i("Reveal Scripts in Finder", "scripts_folder")
            ]),
            null
        ].concat(some(Api.scripts().map(n => i(n, "script:" + n)).concat(Api.commands.length ? [null] : [], Api.commands.map(c => i(c.title, "plugin:" + c.plugin + ":" + c.id))), "No script yet"))),
        sub("Profiles", w => [
            i("Open Profiles…", "settings:terminal"),
            null,
            { title: "Press Option for New Window", can: () => false },
            { title: "Open in New Window", can: () => false, alt: true },
            null
        ].concat(...[["Main Settings", ""]].concat(Config.profiles().map(n => [n, n])).map(([title, n]) => [
            i(title, "profile:" + n, { on: w => !!w.term && w.term.profile === n, key: "" }),
            { title: title, alt: true, key: "", can: () => true, run: () => { const w = App.frontWindow(); App.newWindow("", "", w && w.term ? same(w, { profile: n, ssh: "" }) : { tabs: [{ tree: { profile: n } }], current: 0 }) } }
        ]))),
        sub("Window", w => [
            { title: "Minimize", native: "performMiniaturize:", key: "Ctrl+M" },
            { title: "Zoom", native: "performZoom:", key: "Ctrl+Shift+0" },
            null,
            sub("Arrangements", [
                i("Save Window Arrangement", "save_arrangement"),
                i("Save Current Window as Arrangement", "save_window", { alt: true }),
                null,
                i("Load Arrangement from File…", "load_arrangement"),
                sub("Restore Window Arrangement", () => some(App.arrangements().map(n => i(n, "restore_arrangement:" + n)), "No arrangement saved yet"))
            ]),
            null,
            i("Edit Window Title", "rename_window"),
            null,
            sub("Tab", [
                i("Edit Tab Title", "rename_tab"),
                sub("Select Tab", w => [
                    i("Select Next Tab", "next_tab"),
                    i("Select Previous Tab", "previous_tab"),
                    null,
                    i("Select Next Tab Group", "next_group"),
                    i("Select Previous Tab Group", "previous_group"),
                    null
                ].concat(w ? Array.from({ length: w.tabModel.count }, (_, n) => i(w.tabModel.get(n).page.title || "Tab " + (n + 1), "goto_tab:" + (n + 1), { on: w => w.current === n })) : [])),
                sub("Move Tab", [
                    i("Move Tab to New Window", "tab_to_new_window"),
                    i("Move Tab to Another Window…", "tab_to_window"),
                    null,
                    i("Move Tab Left", "move_tab_left"),
                    i("Move Tab Right", "move_tab_right")
                ]),
                null,
                i("Pin Tab", "pin_tab", { on: w => w.page.pinned }),
                i("Color of Tab…", "pick_tab_color"),
                null,
                i("Add Tab to New Group…", "group_tab"),
                i("Move Tab to New Sub-group…", "nest_group", { can: w => !!w.page.group }),
                i("Remove Tab from Group", "ungroup_tab", { can: w => !!w.page.group })
            ]),
            sub("Split Pane", [
                sub("Select Split Pane", [
                    i("Select Pane Above", "focus_up"),
                    i("Select Pane Below", "focus_down"),
                    i("Select Pane Left", "focus_left"),
                    i("Select Pane Right", "focus_right"),
                    null,
                    i("Next Pane", "next_pane"),
                    i("Previous Pane", "previous_pane")
                ]),
                sub("Resize Split Pane", [
                    i("Move Divider Up", "resize_split:up"),
                    i("Move Divider Down", "resize_split:down"),
                    i("Move Divider Left", "resize_split:left"),
                    i("Move Divider Right", "resize_split:right")
                ]),
                sub("Floating Panes", [
                    i("Dock Floating Pane", "float_pane", floats),
                    i("Hide Floating Panes", "toggle_floats", { can: w => w.page.floats.length > 0, on: w => w.page.floats.length > 0 && !w.page.floatsShown }),
                    null,
                    i("Move Floating Pane Up", "move_float:up", floats),
                    i("Move Floating Pane Down", "move_float:down", floats),
                    i("Move Floating Pane Left", "move_float:left", floats),
                    i("Move Floating Pane Right", "move_float:right", floats)
                ])
            ]),
            null,
            sub("Window Style", [
                i("Normal", "window_style:normal", { on: w => w.visibility === Window.Windowed && !w.plainFrame }),
                null,
                i("Full Screen", "window_style:fullscreen", { on: w => w.visibility === Window.FullScreen }),
                i("Maximized", "window_style:maximized", { on: w => w.visibility === Window.Maximized }),
                null,
                i("No Title Bar", "window_style:plain", { on: w => w.plainFrame }),
                null,
                i("Centered", "window_style:centered"),
                i("Centered, No Title Bar", "window_style:centered-plain"),
                null,
                i("Full-Width Bottom of Screen", "window_style:full-bottom"),
                i("Full-Width Top of Screen", "window_style:full-top"),
                i("Full-Height Left of Screen", "window_style:full-left"),
                i("Full-Height Right of Screen", "window_style:full-right"),
                null,
                i("Bottom of Screen", "window_style:bottom"),
                i("Top of Screen", "window_style:top"),
                i("Left of Screen", "window_style:left"),
                i("Right of Screen", "window_style:right")
            ]),
            null,
            i("Lock Size", "lock_size", { on: w => w.locked.width > 0 }),
            null,
            sub("Arrange Windows", [
                i("Merge All Windows", "merge_windows"),
                null,
                i("Arrange Windows Horizontally", "arrange_windows:row"),
                i("Cascade Windows", "arrange_windows:cascade"),
                i("Arrange Split Panes Evenly", "equalize_panes")
            ]),
            sub("Resize Window", [
                i("Decrease Height", "resize_window:shorter"),
                i("Increase Height", "resize_window:taller"),
                i("Decrease Width", "resize_window:narrower"),
                i("Increase Width", "resize_window:wider")
            ]),
            null,
            i("Password Manager", "password"),
            i("All Agents", "agents"),
            i("Go to the Agent That Needs You", "next_agent"),
            null,
            i("Pin Hotkey Window", "toggle:drop-down-autohide", { on: () => !Config.opts.dropDownAutohide }),
            null,
            { title: "Bring All to Front", native: "arrangeInFront:" }
        ], { tag: "windows" }),
        sub("Help", [
            i("axeTerm Help", "help", { always: true }),
            i("Keyboard Shortcuts…", "settings:keys"),
            i("Copy Mode Shortcuts", "help:shortcuts", { always: true }),
            null,
            i("Open Source Licenses", "help:licenses", { always: true })
        ], { tag: "help" })
    ]

    // The menus as they are to be seen now, or one of them
    function tree(at) {
        const w = App.frontWindow()
        return at < 0 ? menus.map((m, n) => shown(m, n, w)) : shown(menus[at], at, w)
    }
    function shown(m, at, w) { calls[at] = []; return { title: m.title, tag: m.tag || "", items: fill(m.items, w, at) } }
    function fill(items, w, at) {
        const config = w ? w.cfg : Config, ask = (f, none) => { try { return f(w) } catch (e) { return none } } // without a window, or with a web page in front, there is no answer to some
        return (typeof items === "function" ? items(w) : items).map(e => {
            if (!e) return {}
            if (e.items) return { title: e.title, tag: e.tag || "", items: fill(e.items, w, at) }
            const action = e.run ? "call:" + at + ":" + (calls[at].push(e.run) - 1) : e.action || ""
            return { title: typeof e.title === "function" ? e.title() : e.title, action: action, native: e.native || "", alt: e.alt === true, key: e.key ?? (action ? config.menuKey(action) : ""),
                on: e.on ? ask(e.on, false) === true : false, can: e.can ? ask(e.can, false) === true : !!w || !!e.native || e.always === true }
        })
    }
    // For the services of other programs. Whoever has selected a whole book does not want to wait for a menu
    function selected() { const w = App.frontWindow(), t = w ? w.term : null; return t && t.hasSelection ? t.selectedText().slice(0, 1000000) : "" }
    function insert(text) { const w = App.frontWindow(); if (w && w.term) w.term.pasteText(text) }
    // Somebody clicked on the icon in the Dock
    function reopen() { const w = App.frontWindow(); if (w) w.comeForward(); else App.newWindow() }
    function run(action) {
        const w = App.frontWindow()
        if (action.startsWith("call:")) { const [, at, n] = action.split(":"); const f = (calls[at] || [])[n]; if (f) f() }
        else if (w) w.fromMenu(action)
        else if (action === "quit" || action === "restart_axeterm") Qt.quit()
        else if (action.startsWith("make_default")) App.makeDefaultTerminal(!action.endsWith(":other"))
        else if (action.startsWith("help")) App.openOutside("https://github.com/masterunix/axeTerm")
        else App.newWindow()
    }
}
