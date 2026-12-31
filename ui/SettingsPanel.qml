// axeTerm - settings drawer. Everything here edits the config file. GPL-3.0-or-later.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import AxeTerm

Rectangle {
    id: panel
    required property var win
    property bool open: false
    property var target: Config // or the profile being edited
    readonly property var o: target.opts
    property int revision: 0 // bumped whenever the configuration changed
    Connections { target: panel.target; function onChanged() { ++panel.revision } }
    readonly property color ink: panel.win.cfg.foreground
    readonly property color accent: panel.win.cfg.accent
    width: Math.min(490, parent.width - 40)
    height: parent.height
    property real shown: open ? 1 : 0 // animate this, so that resizing the window does not
    Behavior on shown { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
    x: parent.width - width * shown
    visible: open || shown > 0 // from the first moment: only what is there keeps the keyboard
    color: Qt.tint(panel.win.cfg.background, Qt.alpha(ink, 0.05))
    Rectangle { width: 1; height: parent.height; color: Qt.alpha(panel.ink, 0.2) }
    MouseArea { anchors.fill: parent; onWheel: {} }
    Keys.onEscapePressed: hide()
    function show() { open = true; forceActiveFocus() }
    function find(text) { finder.text = text; finder.forceActiveFocus() }
    FileDialog {
        id: importDialog
        title: "Import a look or a cool-retro-term profile"
        nameFilters: ["Looks and profiles (*.look *.json)", "All files (*)"]
        onAccepted: if (!panel.target.importLook(selectedFile)) panel.win.say("That file is not a look or a cool-retro-term profile")
    }
    function hide() { if (open) { record(""); finder.text = ""; open = false; win.refocus() } }

    readonly property var names: ["look", "text", "window", "terminal", "mouse", "ai", "keys"]
    property int section: 0
    // Searching shows the matching rows of every section, by name or by key.
    readonly property string query: finder.text.trim().toLowerCase()
    function hits(row) {
        const all = (row.text + " " + row.key).toLowerCase()
        return query.split(/\s+/).every(w => all.includes(w))
    }
    onSectionChanged: { record(""); finder.text = ""; flick.contentY = 0 }
    onQueryChanged: flick.contentY = 0
    property string recording: "" // the action waiting for its new shortcut
    function record(action) {
        if (recording === action) return
        recording = action
        App.capture(action ? win : null)
        if (action) forceActiveFocus()
    }
    function titleOf(action) { const a = win.actions.find(a => a[1] === action); return a ? a[0] : action }
    Connections {
        target: App
        function onCaptured(window, key, modifiers) {
            if (window !== panel.win || !panel.recording) return
            const action = panel.recording
            const plain = !(modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))
            if (plain && key === Qt.Key_Escape) { panel.record(""); return }
            if (plain && (key === Qt.Key_Backspace || key === Qt.Key_Delete)) {
                panel.record("")
                panel.target.setShortcut(action, 0, 0)
                return
            }
            const special = key >= 0x01000000 // not a character
            const fkey = key >= Qt.Key_F1 && key <= Qt.Key_F35
            if (plain && !fkey && !(special && (modifiers & Qt.ShiftModifier))) {
                panel.win.say("Add Ctrl, Alt or Super, or typing would trigger it")
                return
            }
            const longer = panel.target.begins(key, modifiers, action)
            if (longer) { panel.win.say("That key begins \"" + longer + "\""); return }
            const other = panel.target.actionForChord(key, modifiers)
            panel.record("")
            if (!panel.target.setShortcut(action, key, modifiers)) panel.win.say(panel.target.errors.find(e => e.startsWith("Not saved")) || "That key cannot be used")
            else if (other && other !== action) panel.win.say("Taken from \"" + panel.titleOf(other) + "\"")
        }
    }

    component Label: Text {
        color: panel.ink
        textFormat: Text.PlainText
        font { family: panel.win.cfg.opts.fontFamily; pixelSize: 13 }
    }
    component Heading: Label {
        visible: !panel.query
        topPadding: 20; bottomPadding: 6
        color: panel.accent
        font { bold: true; pixelSize: 13 }
    }
    component Row2: Item {
        id: row2
        property alias text: rowLabel.text
        property string key
        property bool when: true
        property real below: 0 // room for something under the label
        readonly property real labelWidth: rowLabel.implicitWidth
        visible: when && (!panel.query || panel.hits(row2))
        width: parent ? parent.width : 0
        height: 32 + below
        // Up to what stands at the right in the same line
        readonly property real until: { let x = width; for (const c of children) if (c !== rowLabel && c.visible && c.x > 0 && c.y < 30) x = Math.min(x, c.x); return x }
        Label { id: rowLabel; y: (32 - height) / 2; width: Math.min(implicitWidth, Math.max(0, row2.until - 8)); elide: Text.ElideRight }
    }
    component Amount: Row2 {
        id: amount
        property string prop
        property real from: 0
        property real to: 1
        property int digits: 2
        property bool turned: false // it says the opposite of the option: how much is missing to 1
        readonly property real now: turned ? 1 - panel.o[prop] : panel.o[prop]
        function put(v) { panel.target.set(key, turned ? Math.round((1 - v) * 100) / 100 : v) }
        readonly property bool changed: { panel.revision; return panel.target.isSet(key) }
        TextInput { // type an exact value
            id: number
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            width: 42
            horizontalAlignment: TextInput.AlignRight
            color: amount.changed ? panel.accent : panel.ink
            opacity: activeFocus ? 1 : 0.7
            selectByMouse: true
            selectionColor: panel.accent
            font { family: panel.o.fontFamily; pixelSize: 12 }
            readonly property string shown: Number(amount.now).toFixed(amount.digits)
            text: shown
            onShownChanged: if (!activeFocus) text = shown
            function done() {
                const n = Number(text.replace(",", "."))
                if (text.trim() !== "" && !isNaN(n) && n !== Number(shown))
                    amount.put(Math.max(amount.from, Math.min(amount.to, amount.digits ? n : Math.round(n))))
                text = Qt.binding(() => shown)
            }
            onActiveFocusChanged: activeFocus ? selectAll() : done()
            Keys.onReturnPressed: panel.forceActiveFocus()
            Keys.onEscapePressed: { text = shown; panel.forceActiveFocus() }
        }
        Label { // back to the look's value
            visible: amount.changed
            anchors { right: number.left; rightMargin: 2; verticalCenter: parent.verticalCenter }
            text: "↺"
            opacity: back.containsMouse ? 1 : 0.5
            MouseArea { id: back; anchors { fill: parent; margins: -4 } hoverEnabled: true; onClicked: panel.target.unset(amount.key) }
        }
        Slider {
            id: slider
            x: 140; width: parent.width - 204
            anchors.verticalCenter: parent.verticalCenter
            from: amount.from; to: amount.to
            stepSize: amount.digits === 0 ? 1 : amount.digits === 1 ? 0.5 : 0.01
            snapMode: Slider.SnapAlways
            value: amount.now
            onMoved: amount.put(amount.digits === 0 ? Math.round(value) : value)
            background: Rectangle {
                x: slider.leftPadding; y: slider.topPadding + slider.availableHeight / 2 - 1
                width: slider.availableWidth; height: 2; radius: 1
                color: Qt.alpha(panel.ink, 0.22)
                Rectangle { width: slider.visualPosition * parent.width; height: 2; color: panel.accent }
            }
            handle: Rectangle {
                x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
                y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: 14; height: 14; radius: 7
                color: slider.pressed ? panel.ink : panel.accent
            }
        }
    }
    component Swatch: Rectangle {
        id: swatch
        property string which
        readonly property string key: which === "text" || which === "screen" ? which + "-color" : "palette#" + which
        property string title
        signal picked(color c)
        readonly property color now: { panel.revision; return panel.target.color(which) }
        radius: 6
        color: now
        border { width: 1; color: Qt.alpha(panel.ink, area.containsMouse ? 0.9 : 0.3) }
        MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; onClicked: if (swatch.key.endsWith("-color")) panel.win.pickLookColor(swatch.title, swatch.which, panel.target); else panel.win.pickOption(swatch.key, swatch.title, swatch.now, c => swatch.picked(c), panel.target) }
    }
    component Button: Rectangle {
        id: button
        property string text
        signal clicked()
        height: 30; radius: 7
        width: buttonText.implicitWidth + 24
        color: Qt.alpha(panel.ink, buttonArea.containsMouse ? 0.18 : 0.09)
        Label { id: buttonText; anchors.centerIn: parent; width: Math.min(implicitWidth, button.width - 12); elide: Text.ElideRight; text: button.text; font.pixelSize: 12 }
        MouseArea { id: buttonArea; anchors.fill: parent; hoverEnabled: true; onClicked: button.clicked() }
    }
    component Toggle: Row2 {
        id: toggle
        property string prop
        readonly property bool on: panel.o[prop] === true
        Rectangle {
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            width: 36; height: 20; radius: 10
            color: toggle.on ? panel.accent : Qt.alpha(panel.ink, 0.2)
            Rectangle {
                width: 14; height: 14; radius: 7; y: 3
                x: toggle.on ? 19 : 3
                color: panel.win.cfg.background
                Behavior on x { NumberAnimation { duration: 90 } }
            }
        }
        MouseArea { anchors.fill: parent; onClicked: panel.target.set(toggle.key, !toggle.on) }
    }
    component Choice: Row2 {
        id: choice
        property string prop
        property var values: []
        below: options.width + labelWidth + 12 > width ? 26 : 0
        Row {
            id: options
            anchors { right: parent.right; bottom: parent.bottom; bottomMargin: 4 }
            spacing: 2
            Repeater {
                model: choice.values
                Rectangle {
                    id: option
                    required property string modelData
                    readonly property bool on: String(panel.o[choice.prop]) === modelData
                    width: optionText.implicitWidth + 16; height: 24; radius: 6
                    color: on ? Qt.alpha(panel.accent, 0.25) : Qt.alpha(panel.ink, optionArea.containsMouse ? 0.1 : 0)
                    Label { id: optionText; anchors.centerIn: parent; text: option.modelData; font.pixelSize: 12; opacity: option.on ? 1 : 0.65 }
                    MouseArea { id: optionArea; anchors.fill: parent; hoverEnabled: true; onClicked: panel.target.set(choice.key, option.modelData) }
                }
            }
        }
    }
    component Field: Row2 { // text or a whole number, applied on Enter or when leaving
        id: field
        property string prop
        property string hint
        property bool number: false
        readonly property string now: String(panel.o[prop])
        Rectangle {
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            width: field.number ? 90 : Math.min(parent.width - 150, parent.width - field.labelWidth - 14); height: 24; radius: 6
            color: Qt.alpha(panel.ink, 0.07)
            TextInput {
                id: input
                anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
                verticalAlignment: TextInput.AlignVCenter
                horizontalAlignment: field.number ? TextInput.AlignRight : TextInput.AlignLeft
                clip: true
                selectByMouse: true
                color: panel.ink
                selectionColor: panel.accent
                font { family: panel.o.fontFamily; pixelSize: 12 }
                text: field.now
                function done() {
                    const t = text.trim()
                    if (t !== field.now && (!field.number || /^\d{1,9}$/.test(t))) panel.target.set(field.key, field.number ? Number(t) : t)
                    text = Qt.binding(() => field.now)
                }
                onActiveFocusChanged: activeFocus ? selectAll() : done()
                Keys.onReturnPressed: panel.forceActiveFocus()
                Keys.onEscapePressed: { text = field.now; panel.forceActiveFocus() }
                Label { visible: !input.text; anchors.verticalCenter: parent.verticalCenter; text: field.hint; opacity: 0.4; font.pixelSize: 12 }
            }
        }
    }
    component Hue: Row2 { // a color that may be left to the look
        id: hue
        readonly property color now: { panel.revision; return panel.target.colorOption(key) }
        Label {
            visible: hue.now.valid
            anchors { right: well.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
            text: "↺"
            opacity: clear.containsMouse ? 1 : 0.5
            MouseArea { id: clear; anchors { fill: parent; margins: -4 } hoverEnabled: true; onClicked: panel.target.unset(hue.key) }
        }
        Rectangle {
            id: well
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            width: 60; height: 24; radius: 6
            color: hue.now.valid ? hue.now : "transparent"
            border { width: 1; color: Qt.alpha(panel.ink, wellArea.containsMouse ? 0.9 : 0.3) }
            Label { visible: !hue.now.valid; anchors.centerIn: parent; text: "auto"; opacity: 0.5; font.pixelSize: 12 }
            MouseArea {
                id: wellArea
                anchors.fill: parent
                hoverEnabled: true
                onClicked: panel.win.pickOption(hue.key, hue.text, hue.now.valid ? hue.now : panel.win.cfg.foreground, null, panel.target)
            }
        }
    }
    component Note: Label { visible: !panel.query;  width: parent ? parent.width : 0; wrapMode: Text.Wrap; opacity: 0.6; font.pixelSize: 11; topPadding: 4; bottomPadding: 4 }
    component Shortcut: Row2 {
        id: shortcut
        property string action
        readonly property bool waiting: panel.recording === action
        readonly property bool changed: { panel.revision; return panel.target.shortcutChanged(action) }
        readonly property string keys: { panel.revision; return panel.target.shortcutFor(action) }
        Label {
            visible: shortcut.changed && !shortcut.waiting
            anchors { right: chord.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
            text: "↺"
            opacity: undo.containsMouse ? 1 : 0.5
            MouseArea { id: undo; anchors { fill: parent; margins: -4 } hoverEnabled: true; onClicked: { panel.record(""); panel.target.resetShortcut(shortcut.action) } }
        }
        Rectangle {
            id: chord
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            width: Math.max(70, chordText.implicitWidth + 18); height: 24; radius: 6
            color: shortcut.waiting ? Qt.alpha(panel.accent, 0.25) : Qt.alpha(panel.ink, chordArea.containsMouse ? 0.16 : 0.07)
            Label {
                id: chordText
                anchors.centerIn: parent
                text: shortcut.waiting ? "press keys…" : shortcut.keys || "none"
                opacity: shortcut.waiting || shortcut.keys ? 1 : 0.4
                color: shortcut.changed && !shortcut.waiting ? panel.accent : panel.ink
                font.pixelSize: 12
            }
            MouseArea { id: chordArea; anchors.fill: parent; hoverEnabled: true; onClicked: panel.record(shortcut.waiting ? "" : shortcut.action) }
        }
    }
    component Picker: Rectangle {
        id: picker
        visible: !panel.query
        property var entries: []
        property string value
        signal picked(string name)
        width: parent ? parent.width : 0
        height: 150; radius: 8
        color: Qt.alpha(panel.ink, 0.05)
        ListView {
            id: pickList
            anchors { fill: parent; margins: 4 }
            clip: true
            model: picker.entries
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            Component.onCompleted: positionViewAtIndex(Math.max(0, picker.entries.indexOf(picker.value)), ListView.Center)
            delegate: Rectangle {
                id: pick
                required property string modelData
                width: pickList.width; height: 26; radius: 5
                color: modelData === picker.value ? Qt.alpha(panel.accent, 0.25) : Qt.alpha(panel.ink, pickArea.containsMouse ? 0.08 : 0)
                Label { x: 10; width: parent.width - 20; elide: Text.ElideRight; anchors.verticalCenter: parent.verticalCenter; text: pick.modelData; font.pixelSize: 12 }
                MouseArea { id: pickArea; anchors.fill: parent; hoverEnabled: true; onClicked: picker.picked(pick.modelData) }
            }
        }
    }

    Label { x: 20; y: 16; text: "Settings"; font { pixelSize: 17; bold: true } }
    function edit(name) { record(""); target = Config.profile(name); ++revision }
    function chooseProfile() {
        const l = [["Main settings", ""]].concat(Config.profiles().map(n => [n, n])).map(([title, n]) => ({ title: title, hint: panel.target.name === n ? "shown" : "", run: () => { edit(n); show() } }))
        if (target.name) l.push({ title: "Delete the profile " + target.name, hint: "", run: () => { const n = target.name; win.ask("Delete the profile " + n + "?", "It goes to the trash.", "Delete", () => { edit(""); Config.deleteProfile(n) }) } })
        win.choose("Settings of which profile? Type a new name to make one", l, q => l.filter(e => e.title.toLowerCase().includes(q.toLowerCase())).concat(
            q.trim() && !Config.profiles().includes(q.trim()) ? [{ title: "New profile: " + q.trim(), hint: "", run: () => { const n = Config.createProfile(q); if (n) edit(n); else win.say("There is a profile with nearly that name, or it has no letters"); show() } }] : []))
    }
    Rectangle {
        x: 116; y: 13; width: parent.width - x - 48; height: 26; radius: 6
        color: Qt.alpha(panel.ink, 0.07)
        TextInput {
            id: finder
            anchors { fill: parent; leftMargin: 10; rightMargin: 10 }
            verticalAlignment: TextInput.AlignVCenter
            clip: true
            selectByMouse: true
            color: panel.ink
            selectionColor: panel.accent
            font { family: panel.o.fontFamily; pixelSize: 12 }
            Keys.onEscapePressed: { if (text) text = ""; else panel.hide() }
            Label { visible: !finder.text; anchors.verticalCenter: parent.verticalCenter; text: "Search settings"; opacity: 0.4; font.pixelSize: 12 }
        }
    }
    Label {
        anchors { right: parent.right; rightMargin: 20 }
        y: 18; text: "✕"; opacity: 0.7
        MouseArea { anchors { fill: parent; margins: -8 } onClicked: panel.hide() }
    }

    Button {
        x: 20; y: 80; width: panel.width - 40; height: 26
        text: panel.target.name ? "Profile: " + panel.target.name + "  (everything else is as in the main settings)" : "Main settings  (choose or make a profile)"
        onClicked: panel.chooseProfile()
    }
    Row {
        id: sections
        x: 16; y: 46
        spacing: 2
        // Each as wide as its name and an equal share of what is left over
        readonly property real room: panel.width - 44
        TextMetrics { id: names; font.family: panel.win.cfg.opts.fontFamily; font.pixelSize: 12; text: "LookTextWindowTerminalMouseAIKeys" }
        readonly property int letters: Math.max(7, Math.min(12, Math.floor(12 * (room - 14) / Math.max(1, names.advanceWidth))))
        Repeater {
            model: ["Look", "Text", "Window", "Terminal", "Mouse", "AI", "Keys"]
            Rectangle {
                id: sectionTab
                required property string modelData
                required property int index
                readonly property bool on: panel.section === index && !panel.query
                width: sectionName.implicitWidth + Math.max(0, (sections.room - names.advanceWidth * sections.letters / 12) / 7); height: 28; radius: 7
                color: on ? Qt.alpha(panel.accent, 0.25) : Qt.alpha(panel.ink, sectionArea.containsMouse ? 0.1 : 0)
                Label { id: sectionName; anchors.centerIn: parent; text: sectionTab.modelData; font.pixelSize: sections.letters; opacity: sectionTab.on ? 1 : 0.65 }
                MouseArea { id: sectionArea; anchors.fill: parent; hoverEnabled: true; onClicked: { panel.forceActiveFocus(); finder.text = ""; panel.section = sectionTab.index } }
            }
        }
    }

    Flickable {
        id: flick
        anchors { fill: parent; topMargin: 114 }
        contentHeight: column.height + 30
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        Column {
            id: column
            x: 20; width: flick.width - 40

            Repeater { // mistakes in the file, where they will be seen
                model: panel.target.errors
                Label { required property string modelData; width: column.width; wrapMode: Text.Wrap; text: "⚠ " + modelData; color: "#ff7b72"; font.pixelSize: 12 }
            }

            Column {
                width: parent.width
                visible: panel.query !== "" || panel.section === 0
                Heading { text: "Look"; topPadding: 4 }
                Grid {
                    visible: !panel.query
                    columns: 3; spacing: 8
                    Repeater {
                        model: { panel.revision; return panel.target.looks() }
                        Rectangle {
                            id: card
                            required property var modelData
                            readonly property var swatch: { panel.revision; return panel.target.themeSwatch(modelData.name) }
                            readonly property bool on: panel.o.look === modelData.name
                            width: (column.width - 16) / 3; height: 62; radius: 8
                            color: swatch[0]
                            border { width: on ? 2 : 1; color: on ? panel.accent : Qt.alpha(panel.ink, 0.25) }
                            Text {
                                x: 9; y: 8; width: parent.width - 16
                                textFormat: Text.PlainText; text: card.modelData.title
                                wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight
                                color: card.swatch[1]
                                font { family: panel.o.fontFamily; pixelSize: 11 }
                            }
                            Row {
                                x: 9; anchors { bottom: parent.bottom; bottomMargin: 8 }
                                spacing: 3
                                Repeater { model: card.swatch.slice(2); Rectangle { required property color modelData; width: 9; height: 4; radius: 2; color: modelData } }
                            }
                            MouseArea { id: cardArea; anchors.fill: parent; hoverEnabled: true; onClicked: panel.target.applyLook(card.modelData.name) }
                            Text { // your own can go (to the trash)
                                visible: card.modelData.own && (cardArea.containsMouse || gone.containsMouse)
                                anchors { right: parent.right; bottom: parent.bottom; margins: 6 }
                                text: "✕"; color: card.swatch[1]; font.pixelSize: 11
                                MouseArea { id: gone; anchors { fill: parent; margins: -5 } hoverEnabled: true
                                    onClicked: { const n = card.modelData.name; panel.win.ask("Delete the look \"" + card.modelData.title + "\"?", "It goes to the trash.", "Delete", () => panel.target.deleteLook(n)) } }
                            }
                        }
                    }
                }

                Item { visible: !panel.query; width: 1; height: 8 }
                Row {
                    visible: !panel.query
                    spacing: 8
                    Rectangle {
                        width: column.width - save.width - load.width - 16; height: 30; radius: 7
                        color: Qt.alpha(panel.ink, 0.06)
                        TextInput {
                            id: lookName
                            anchors { fill: parent; leftMargin: 10; rightMargin: 6 }
                            verticalAlignment: TextInput.AlignVCenter
                            clip: true
                            color: panel.ink
                            font { family: panel.o.fontFamily; pixelSize: 12 }
                            Keys.onReturnPressed: save.clicked()
                            Keys.onEscapePressed: panel.forceActiveFocus()
                            Label { visible: !lookName.text; anchors.verticalCenter: parent.verticalCenter; text: "Name for this look"; opacity: 0.4; font.pixelSize: 12 }
                        }
                    }
                    Button {
                        id: save
                        text: "Save"
                        onClicked: {
                            const name = lookName.text.trim(), now = panel.target.looks().find(l => l.name === panel.o.look)
                            if (!name) { lookName.forceActiveFocus(); return }
                            const go = () => { if (panel.target.saveLook(name)) { lookName.text = ""; panel.forceActiveFocus() } else panel.win.say("That look could not be saved") }
                            if (panel.target.hasLook(name) && !(now && now.own && now.title === name)) panel.win.ask("Replace the look " + name + "?", "There is one with this name already.", "Replace", go)
                            else go()
                        }
                    }
                    Button { id: load; text: "Import"; onClicked: importDialog.open() }
                }

                Item { visible: !panel.query; width: 1; height: 8 }
                Button { visible: !panel.query; width: column.width; text: "Copy everything from my cool-retro-term"; onClicked: panel.win.say(panel.target.importCrt()) }

                Heading { text: "Colors" }
                Row2 {
                    text: "Text"; key: "text-color"
                    Swatch { anchors { right: parent.right; verticalCenter: parent.verticalCenter } width: 60; height: 24; which: "text"; title: "Text color" }
                }
                Row2 {
                    text: "Screen"; key: "screen-color"
                    Swatch { anchors { right: parent.right; verticalCenter: parent.verticalCenter } width: 60; height: 24; which: "screen"; title: "Screen color" }
                }
                Label { visible: !panel.query; text: "Colors programs use"; topPadding: 8; bottomPadding: 6 }
                Grid {
                    visible: !panel.query
                    columns: 8; spacing: 5
                    Repeater {
                        model: 16
                        Swatch {
                            required property int index
                            width: (column.width - 35) / 8; height: 24
                            which: String(index)
                            title: (index > 7 ? "Bright " : "") + ["black", "red", "green", "yellow", "blue", "magenta", "cyan", "white"][index % 8]
                            onPicked: c => panel.target.setPalette(index, c)
                        }
                    }
                }
                Label {
                    visible: !panel.query && panel.o.theme === "auto" && panel.o.phosphor > 0.95
                    topPadding: 6; width: column.width; wrapMode: Text.Wrap; opacity: 0.6; font.pixelSize: 11
                    text: "This look uses one color. The ones you pick here keep their own; lower \"Single color\" to let all of them show."
                }
                Amount { text: "Single color"; key: "phosphor"; prop: "phosphor" }
                Amount { text: "Contrast"; key: "contrast"; prop: "contrast" }
                Amount { text: "Saturation"; key: "saturation"; prop: "saturation" }

                Amount { text: "Minimum contrast"; key: "minimum-contrast"; prop: "minimumContrast"; from: 1; to: 21; digits: 1 }
                Amount { text: "Faint text"; key: "faint-opacity"; prop: "faintOpacity" }
                Toggle { text: "Derive the other 240 from the 16"; key: "palette-generate"; prop: "paletteGenerate" }

                Heading { text: "Exact colors" }
                Note { text: "Shown just as you pick them, in any look or theme. ↺ gives one back to the look. Saving a look keeps them." }
                Hue { text: "Background"; key: "background" }
                Hue { text: "Default text"; key: "foreground" }
                Hue { text: "Bold text"; key: "bold-color" }
                Hue { text: "Cursor"; key: "cursor-color" }
                Hue { text: "Text under the cursor"; key: "cursor-text" }
                Hue { text: "Cursor's line"; key: "cursor-guide-color" }
                Hue { text: "Selection"; key: "selection-background" }
                Hue { text: "Selected text"; key: "selection-foreground" }
                Hue { text: "Search matches"; key: "search-background" }
                Hue { text: "Text of matches"; key: "search-foreground" }
                Hue { text: "Current match"; key: "search-selected-background" }
                Hue { text: "Text of current match"; key: "search-selected-foreground" }
                Hue { text: "Links"; key: "link-color" }
                Hue { text: "Underlines"; key: "underline-color" }
                Hue { text: "Accent"; key: "accent-color" }
                Hue { text: "Tab bar"; key: "tab-bar-background" }
                Hue { text: "Tab bar text"; key: "tab-bar-foreground" }
                Hue { text: "Status bar"; key: "status-bar-background" }
                Hue { text: "Status bar text"; key: "status-bar-foreground" }
                Hue { text: "Badge"; key: "badge-color" }

                Heading { text: "Transparency" }
                Amount { text: "Transparency"; key: "background-opacity"; prop: "backgroundOpacity"; to: 0.7; turned: true }
                Toggle { text: "Blur what is behind the window"; key: "background-blur"; prop: "backgroundBlur" }
                Toggle { text: "Also where programs color the background"; key: "background-opacity-cells"; prop: "backgroundOpacityCells" }
                Note { text: "The blur shows once there is some transparency. How strong it is, your desktop decides." }

                Heading { text: "Background picture" }
                Field { text: "File"; key: "background-image"; prop: "backgroundImage"; hint: "~/Pictures/wall.png" }
                Amount { text: "Strength"; key: "background-image-opacity"; prop: "backgroundImageOpacity" }
                Choice { text: "Fit"; key: "background-image-fit"; prop: "backgroundImageFit"; values: ["cover", "contain", "stretch", "tile", "center"] }

                Heading { text: "Effects" }
                Toggle { text: "Effects"; key: "effects"; prop: "effects" }
                Column {
                    width: parent.width
                    opacity: panel.o.effects ? 1 : 0.4
                    Toggle { text: "Soft text, like a CRT"; key: "soft-text"; prop: "softText" }
                    Amount { text: "Extra blur"; key: "text-blur"; prop: "textBlur"; to: 2 }
                    Amount { text: "Glow"; key: "bloom"; prop: "bloom" }
                    Amount { text: "Glow size"; key: "glow-radius"; prop: "glowRadius"; to: 100; digits: 0 }
                    Amount { text: "Brightness"; key: "brightness"; prop: "brightness" }
                    Amount { text: "Room light"; key: "ambient"; prop: "ambient" }
                    Amount { text: "Afterglow"; key: "persistence"; prop: "persistence" }
                    Amount { text: "Moving line"; key: "glow-line"; prop: "glowLine" }
                    Amount { text: "Line speed"; key: "glow-line-speed"; prop: "glowLineSpeed"; to: 5 }
                    Amount { text: "Line height"; key: "glow-line-size"; prop: "glowLineSize"; from: 4; to: 600; digits: 0 }
                    Amount { text: "Scanlines"; key: "scanlines"; prop: "scanlines" }
                    Toggle { text: "Scanlines cut through text"; key: "scanlines-over-text"; prop: "scanlinesOverText" }
                    Choice { when: panel.o.scanlinesOverText; text: "Scanline style"; key: "scanline-style"; prop: "scanlineStyle"; values: ["lines", "pixels", "subpixels"] }
                    Amount { text: "Scanline size"; key: "scanline-size"; prop: "scanlineSize"; from: 2; to: 12; digits: 1 }
                    Amount { text: "Noise"; key: "noise"; prop: "noise" }
                    Amount { text: "Flicker"; key: "flicker"; prop: "flicker" }
                    Amount { text: "Jitter"; key: "jitter"; prop: "jitter" }
                    Amount { text: "Horizontal sync"; key: "horizontal-sync"; prop: "horizontalSync" }
                    Amount { text: "Color fringe"; key: "rgb-shift"; prop: "rgbShift" }
                    Amount { text: "Vignette"; key: "vignette"; prop: "vignette" }
                }

                Heading { text: "Your own shaders" }
                Field { text: "Files"; key: "custom-shader"; prop: "customShader"; hint: "~/shaders/water.glsl" }
                Toggle { text: "Let them move"; key: "custom-shader-animation"; prop: "customShaderAnimation" }
                Note { text: "In the style of Shadertoy, as Ghostty takes them. Several are separated by commas." }

                Heading { text: "Color theme" }
                Picker {
                    entries: ["auto"].concat(panel.target.themes()); value: panel.o.theme
                    onPicked: name => panel.target.set("theme", name)
                }
            }
            Column {
                width: parent.width
                visible: panel.query !== "" || panel.section === 1
                Heading { text: "Font"; topPadding: 4 }
                Picker {
                    entries: panel.target.monospaceFonts(); value: panel.o.fontFamily
                    onPicked: name => panel.target.set("font-family", name)
                }
                Amount { text: "Size"; key: "font-size"; prop: "fontSize"; from: 7; to: 32; digits: 1 }
                Amount { text: "Width"; key: "font-width"; prop: "fontWidth"; from: 0.5; to: 2 }
                Amount { text: "Pixel font height"; key: "font-pixels"; prop: "fontPixels"; to: 32; digits: 0 }
                Amount { text: "Letter spacing"; key: "letter-spacing"; prop: "letterSpacing"; from: -3; to: 8; digits: 1 }
                Amount { text: "Line height"; key: "line-height"; prop: "lineHeight"; from: 0.8; to: 1.8 }
                Toggle { text: "Bold text uses bright colors"; key: "bold-is-bright"; prop: "boldIsBright" }
                Toggle { text: "Ligatures"; key: "ligatures"; prop: "ligatures" }
                Toggle { text: "Right-to-left text"; key: "right-to-left"; prop: "rightToLeft" }
                Toggle { text: "Thicker strokes"; key: "font-thicken"; prop: "fontThicken" }
                Field { text: "Weight or style"; key: "font-style"; prop: "fontStyle"; hint: "Medium" }
                Field { text: "Variable font"; key: "font-variation"; prop: "fontVariation"; hint: "wght=450" }
                Toggle { text: "Blinking text blinks"; key: "text-blink"; prop: "textBlink" }
                Toggle { text: "New panes keep the text size"; key: "inherit-font-size"; prop: "inheritFontSize" }
                Amount { text: "Strike shift"; key: "strikethrough-offset"; prop: "strikethroughOffset"; from: -8; to: 8; digits: 1 }
                Field { text: "Font features"; key: "font-feature"; prop: "fontFeature"; hint: "ss01, cv02, -calt" }
                Field { text: "Bold font"; key: "font-family-bold"; prop: "fontFamilyBold"; hint: "same family" }
                Field { text: "Italic font"; key: "font-family-italic"; prop: "fontFamilyItalic"; hint: "same family" }
                Field { text: "Bold italic font"; key: "font-family-bold-italic"; prop: "fontFamilyBoldItalic"; hint: "same family" }
                Amount { text: "Underline shift"; key: "underline-offset"; prop: "underlineOffset"; from: -4; to: 8; digits: 1 }
                Amount { text: "Underline width"; key: "underline-thickness"; prop: "underlineThickness"; to: 8; digits: 0 }

                Heading { text: "Cursor" }
                Choice { text: "Shape"; key: "cursor-style"; prop: "cursorStyle"; values: ["block", "bar", "underline"] }
                Toggle { text: "Blinking"; key: "cursor-blink"; prop: "cursorBlink" }
                Amount { text: "Blink time (ms)"; key: "cursor-blink-interval"; prop: "cursorBlinkInterval"; from: 100; to: 2000; digits: 0 }
                Amount { text: "Opacity"; key: "cursor-opacity"; prop: "cursorOpacity" }
                Amount { text: "Thickness"; key: "cursor-thickness"; prop: "cursorThickness"; to: 10; digits: 0 }
                Toggle { text: "Take the colors of the letter"; key: "smart-cursor-color"; prop: "smartCursorColor" }
                Toggle { text: "Light up the cursor's line"; key: "cursor-guide"; prop: "cursorGuide" }
                Toggle { text: "Hide in unfocused panes"; key: "cursor-hide-unfocused"; prop: "cursorHideUnfocused" }
            }
            Column {
                width: parent.width
                visible: panel.query !== "" || panel.section === 2
                Heading { text: "Tabs"; topPadding: 4 }
                Choice { text: "Position"; key: "tab-position"; prop: "tabPosition"; values: ["top", "bottom", "left", "right"] }
                Choice { text: "Show"; key: "tab-bar"; prop: "tabBar"; values: ["always", "auto", "never"] }
                Choice { text: "Vertical: expand"; key: "tab-expand"; prop: "tabExpand"; values: ["hover", "always", "never"] }
                Amount { text: "Vertical: width"; key: "tab-width"; prop: "tabWidth"; from: 120; to: 400; digits: 0 }

                Choice { text: "Named after"; key: "tab-title"; prop: "tabTitle"; values: ["title", "folder", "process"] }
                Choice { text: "New tabs go"; key: "tab-new-position"; prop: "tabNewPosition"; values: ["end", "current"] }
                Choice { text: "After closing, go"; key: "tab-close-focus"; prop: "tabCloseFocus"; values: ["right", "left"] }
                Amount { text: "Undo closing (s)"; key: "undo-timeout"; prop: "undoTimeout"; to: 60; digits: 0 }
                Toggle { text: "Numbers"; key: "tab-numbers"; prop: "tabNumbers" }
                Toggle { text: "Show activity"; key: "tab-activity"; prop: "tabActivity" }

                Heading { text: "Status bar" }
                Toggle { text: "Status bar"; key: "status-bar"; prop: "statusBar" }
                Toggle { text: "One below each pane"; key: "status-bar-panes"; prop: "statusBarPanes" }
                Field { text: "Shows"; key: "status-bar-items"; prop: "statusBarItems"; hint: "folder git clock" }
                Note { text: "Any of: folder git process size load memory battery clock host user" }

                Heading { text: "Badge" }
                Field { text: "Text"; key: "badge"; prop: "badge"; hint: "{folder} {process}" }
                Amount { text: "Strength"; key: "badge-opacity"; prop: "badgeOpacity" }
                Amount { text: "Height"; key: "badge-size"; prop: "badgeSize"; from: 0.03; to: 0.5 }
                Note { text: "Large, faint text in the corner of every pane. {title} {folder} {path} {process} {host} {user} and {size} are filled in; the same goes for the window title." }

                Heading { text: "Splits" }
                Toggle { text: "Title on every split"; key: "pane-titles"; prop: "paneTitles" }
                Toggle { text: "Focus follows the mouse"; key: "focus-follows-mouse"; prop: "focusFollowsMouse" }
                Toggle { text: "Border around the active pane"; key: "active-pane-border"; prop: "activePaneBorder" }
                Toggle { text: "Splitting keeps a pane zoomed"; key: "split-preserve-zoom"; prop: "splitPreserveZoom" }
                Amount { text: "Divider width"; key: "split-divider-width"; prop: "splitDividerWidth"; from: 1; to: 12; digits: 0 }
                Hue { text: "Divider"; key: "split-divider-color" }
                Hue { text: "Unfocused panes fade to"; key: "unfocused-split-fill" }

                Heading { text: "Window" }
                Amount { text: "Padding"; key: "window-padding"; prop: "windowPadding"; to: 48; digits: 0 }
                Amount { text: "Padding, sides"; key: "window-padding-x"; prop: "windowPaddingX"; from: -1; to: 48; digits: 0 }
                Amount { text: "Padding, ends"; key: "window-padding-y"; prop: "windowPaddingY"; from: -1; to: 48; digits: 0 }
                Note { text: "-1 goes by the padding above." }
                Toggle { text: "Center the text in what is left"; key: "window-padding-balance"; prop: "windowPaddingBalance" }
                Amount { text: "Unfocused panes"; key: "unfocused-split-opacity"; prop: "unfocusedSplitOpacity"; from: 0.2 }
                Toggle { text: "Title bar and borders"; key: "window-decoration"; prop: "windowDecoration" }
                Field { text: "Title"; key: "window-title"; prop: "windowTitle"; hint: "the tab's title" }
                Choice { text: "Opens"; key: "window-state"; prop: "windowState"; values: ["normal", "maximized", "fullscreen"] }
                Choice { text: "Show size while resizing"; key: "resize-overlay"; prop: "resizeOverlay"; values: ["always", "after-first", "never"] }
                Choice { text: "Where it shows"; key: "resize-overlay-position"; prop: "resizeOverlayPosition"; values: ["center", "top-left", "top-center", "top-right", "bottom-left", "bottom-center", "bottom-right"] }
                Choice { text: "Edges take the color of"; key: "window-padding-color"; prop: "windowPaddingColor"; values: ["extend", "background"] }
                Choice { text: "Scrollbar"; key: "scrollbar"; prop: "scrollbar"; values: ["auto", "always", "never"] }
                Toggle { text: "Keep running without a window"; key: "keep-running"; prop: "keepRunning" }
                Toggle { when: Qt.platform.os === "osx"; text: "Secure keyboard entry: no other program hears what you type"; key: "secure-keyboard-entry"; prop: "secureKeyboardEntry" }
                Toggle { text: "Bring windows back at start"; key: "restore-session"; prop: "restoreSession" }
                Toggle { text: "After a crash, bring them back at once"; key: "restore-at-once"; prop: "restoreAtOnce" }
                Field { text: "Lines of text to bring back"; key: "restore-lines"; prop: "restoreLines"; number: true }
                Toggle { text: "Ask before closing busy ones"; key: "confirm-close"; prop: "confirmClose" }
            }
            Column {
                width: parent.width
                visible: panel.query !== "" || panel.section === 3
                Heading { text: "Shell"; topPadding: 4 }
                Field { text: "Command"; key: "command"; prop: "command"; hint: "login shell" }
                Field { text: "Start in"; key: "working-directory"; prop: "workingDirectory"; hint: "home folder" }
                Toggle { text: "New tabs keep the folder"; key: "tab-inherit-directory"; prop: "tabInheritDirectory" }
                Toggle { text: "Splits keep the folder"; key: "split-inherit-directory"; prop: "splitInheritDirectory" }
                Toggle { text: "New windows keep the folder"; key: "window-inherit-directory"; prop: "windowInheritDirectory" }
                Field { text: "First tab runs"; key: "initial-command"; prop: "initialCommand"; hint: "the shell" }
                Field { text: "Type at start"; key: "initial-text"; prop: "initialText"; hint: "fastfetch\\r" }
                Field { text: "TERM"; key: "term"; prop: "term"; hint: "xterm-256color" }
                Toggle { text: "Stay open when a program ends"; key: "wait-after-command"; prop: "waitAfterCommand" }
                Toggle { text: "Shell integration"; key: "shell-integration"; prop: "shellIntegration" }
                Toggle { text: "Marks beside prompts"; key: "command-marks"; prop: "commandMarks" }
                Toggle { text: "Time and duration of commands"; key: "command-times"; prop: "commandTimes" }
                Toggle { text: "Colors on tabs: works, waits, done, failed"; key: "tab-status-colors"; prop: "tabStatusColors" }
                Toggle { text: "Toolbelt at the side"; key: "toolbelt"; prop: "toolbelt" }
                Toggle { text: "Suggest how earlier commands went on"; key: "suggest-commands"; prop: "suggestCommands" }
                Toggle { text: "Buttons on commands under the pointer"; key: "command-buttons"; prop: "commandButtons" }
                Toggle { text: "Command stays at the top while you scroll its output"; key: "sticky-command"; prop: "stickyCommand" }
                Toggle { text: "Remember commands and copied texts"; key: "save-history"; prop: "saveHistory" }
                Toggle { text: "Offer saved passwords when one is asked for"; key: "offer-passwords"; prop: "offerPasswords" }
                Toggle { text: "Time of every line"; key: "line-times"; prop: "lineTimes" }

                Heading { text: "Servers" }
                Toggle { text: "Follow prompts and folders over ssh"; key: "ssh-integration"; prop: "sshIntegration" }
                Toggle { text: "Splits and tabs open on the same server"; key: "ssh-splits"; prop: "sshSplits" }
                Toggle { text: "Programs others open get a tab, not a window"; key: "programs-in-tabs"; prop: "programsInTabs" }
                Note { text: "Servers from ~/.ssh/config are in the command palette. Drop a file on a pane to upload it." }

                Heading { text: "Scrolling" }
                Field { text: "Lines to keep"; key: "scrollback-lines"; prop: "scrollbackLines"; number: true }
                Field { text: "Instant replay, MB per pane"; key: "instant-replay"; prop: "instantReplay"; number: true }
                Amount { text: "Wheel speed"; key: "scroll-multiplier"; prop: "scrollMultiplier"; from: 0.5; to: 10; digits: 1 }

                Toggle { text: "Typing scrolls to the bottom"; key: "scroll-on-keystroke"; prop: "scrollOnKeystroke" }
                Toggle { text: "Output scrolls to the bottom"; key: "scroll-on-output"; prop: "scrollOnOutput" }

                Heading { text: "Clipboard" }
                Toggle { text: "Ask before pasting lines"; key: "paste-protection"; prop: "pasteProtection" }
                Toggle { text: "Copying in tmux copies here"; key: "tmux-clipboard"; prop: "tmuxClipboard" }
                Toggle { text: "Programs may set clipboard"; key: "clipboard-write"; prop: "clipboardWrite" }
                Toggle { text: "Programs may read clipboard"; key: "clipboard-read"; prop: "clipboardRead" }

                Heading { text: "Notifications" }
                Field { text: "Command took (s)"; key: "notify-after"; prop: "notifyAfter"; number: true }
                Toggle { text: "Also tell me about the tab in view"; key: "notify-focused"; prop: "notifyFocused" }
                Toggle { text: "Programs may notify"; key: "desktop-notifications"; prop: "desktopNotifications" }
                Toggle { text: "Look for a newer axeTerm once a day (asks GitHub)"; key: "check-for-updates"; prop: "checkForUpdates" }
                Field { text: "Except those with"; key: "ignore-notifications"; prop: "ignoreNotifications"; hint: "a pattern, such as ^Build" }
                Toggle { text: "Flash on bell"; key: "visual-bell"; prop: "visualBell" }
                Toggle { text: "Ask for attention on bell"; key: "bell-attention"; prop: "bellAttention" }
                Toggle { text: "Count bells while I am away"; key: "bell-count"; prop: "bellCount" }
                Field { text: "Bell sound"; key: "bell-sound"; prop: "bellSound"; hint: "system, or a file" }
                Field { text: "Sound when a command is done"; key: "done-sound"; prop: "doneSound"; hint: "for those with an alert" }
                Field { text: "No bell from"; key: "bell-ignore"; prop: "bellIgnore"; hint: "vim less" }
                Note { text: "You are told when a command this long ends out of sight; 0 is never. Changes to the shell apply to new tabs." }

                Heading { text: "Logs and more" }
                Choice { text: "Logs are"; key: "log-format"; prop: "logFormat"; values: ["raw", "plain", "asciinema"] }
                Field { text: "Keep the text of closed panes in"; key: "archive-directory"; prop: "archiveDirectory"; hint: "off" }
                Field { text: "Log every pane to"; key: "log-directory"; prop: "logDirectory"; hint: "off" }
                Field { text: "Type when idle"; key: "idle-text"; prop: "idleText"; hint: "nothing" }
                Field { text: "Idle after (s)"; key: "idle-after"; prop: "idleAfter"; number: true }
                Toggle { text: "Programs may read the title"; key: "title-report"; prop: "titleReport" }
                Field { text: "Answer to ENQ"; key: "enquiry-response"; prop: "enquiryResponse"; hint: "none" }
                Amount { text: "Image memory (MB)"; key: "image-storage-limit"; prop: "imageStorageLimit"; to: 2048; digits: 0 }
                Note { text: "Triggers, rules, snippets and profiles are lines in the configuration file, for example: trigger = highlight:#ffcc00 WARN.*" }
            }
            Column {
                width: parent.width
                visible: panel.query !== "" || panel.section === 4
                Heading { text: "Selecting"; topPadding: 4 }
                Choice { text: "Double-click takes"; key: "double-click"; prop: "doubleClick"; values: ["word", "smart"] }
                Toggle { text: "Copy on select"; key: "copy-on-select"; prop: "copyOnSelect" }
                Toggle { text: "Leave out spaces at line ends"; key: "copy-trim"; prop: "copyTrim" }
                Toggle { text: "Typing ends the selection"; key: "selection-clear-on-typing"; prop: "selectionClearOnTyping" }
                Toggle { text: "Copying ends the selection"; key: "selection-clear-on-copy"; prop: "selectionClearOnCopy" }
                Field { text: "Words end at"; key: "selection-word-chars"; prop: "selectionWordChars"; hint: " '\"|:;,()[]{}<>$" }

                Heading { text: "Buttons" }
                Choice { text: "Right"; key: "right-click"; prop: "rightClick"; values: ["menu", "paste", "copy", "copy-or-paste", "ignore"] }
                Choice { text: "Middle pastes"; key: "middle-click"; prop: "middleClick"; values: ["selection", "clipboard", "ignore"] }
                Toggle { text: "Click moves the cursor in a command"; key: "cursor-click-to-move"; prop: "cursorClickToMove" }
                Toggle { text: "Ctrl and wheel change the text size"; key: "wheel-zoom"; prop: "wheelZoom" }
                Toggle { text: "Programs may use the mouse"; key: "mouse-reporting"; prop: "mouseReporting" }
                Toggle { text: "Programs may ask for Shift+mouse"; key: "mouse-shift-capture"; prop: "mouseShiftCapture" }
                Field { text: "Programs may not use"; key: "programs-may-not"; prop: "programsMayNot"; hint: "title clicks wheel focus scroll brackets cursor" }
                Field { text: "Double-click within (ms)"; key: "click-repeat-interval"; prop: "clickRepeatInterval"; number: true }
                Toggle { text: "The cursor leaves a trail when it jumps"; key: "cursor-trail"; prop: "cursorTrail" }
                Toggle { text: "Going past the last pane leads to the first"; key: "split-navigation-wraps"; prop: "splitNavigationWraps" }
                Toggle { text: "Hide the pointer while typing"; key: "mouse-hide-while-typing"; prop: "mouseHideWhileTyping" }

                Heading { text: "Links" }
                Toggle { text: "Find links and paths in text"; key: "link-url"; prop: "linkUrl" }
                Toggle { text: "Show where a link leads"; key: "link-previews"; prop: "linkPreviews" }
                Field { text: "Open files with"; key: "open-with"; prop: "openWith"; hint: "code -g {file}:{line}" }
            }
            Column {
                width: parent.width
                visible: panel.query !== "" || panel.section === 5
                Heading { text: "Ask"; topPadding: 4 }
                Field { text: "AI program"; key: "ai-command"; prop: "aiCommand"; hint: "claude, codex or any command" }
                Toggle { text: "Take out passwords and keys"; key: "ai-redact"; prop: "aiRedact" }
                Note { text: "Ctrl+Shift+Y asks. The program gets the question on its standard input; claude and codex are called without any tools. It only sees what you ask about." }

                Heading { text: "Agents in tabs" }
                Row2 {
                    text: "Claude Code reports each step, too"; key: "claude hooks connect"
                    when: Api.claudeInstalled
                    Button { anchors { right: parent.right; verticalCenter: parent.verticalCenter } height: 24; text: Api.claudeConnected ? "Disconnect" : "Connect"; onClicked: Api.connectClaude(!Api.claudeConnected) }
                }
                Note { visible: !panel.query && Api.claudeInstalled; text: "Whether Claude works, waits or is done, it says by itself. This small plugin adds what it is doing." }
                Toggle { text: "Show their state in the tab"; key: "ai-status"; prop: "aiStatus" }
                Toggle { text: "Name the tab after the task"; key: "ai-tab-titles"; prop: "aiTabTitles" }
                Toggle { text: "Tell me when one waits or is done"; key: "ai-notify"; prop: "aiNotify" }
                Field { text: "Programs"; key: "ai-agents"; prop: "aiAgents"; hint: "claude codex" }

                Heading { text: "Plugins and scripts" }
                Repeater {
                    model: { panel.revision; return Api.plugins }
                    Row2 {
                        id: plug
                        required property var modelData
                        text: modelData.name + (modelData.error ? "  (" + modelData.error + ")" : modelData.running ? "  running" : ""); key: "plugin"
                        Rectangle {
                            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                            width: 36; height: 20; radius: 10
                            color: plug.modelData.on ? panel.accent : Qt.alpha(panel.ink, 0.2)
                            Rectangle { width: 14; height: 14; radius: 7; y: 3; x: plug.modelData.on ? 19 : 3; color: panel.win.cfg.background }
                        }
                        MouseArea { anchors.fill: parent; onClicked: Api.setPlugin(plug.modelData.name, !plug.modelData.on) }
                    }
                }
                Note { text: "Programs in the folder plugins beside the configuration file. One that is on can read and type in every pane. docs/plugins.md tells how to write one." }
                Toggle { text: "Scripts may control panes"; key: "api"; prop: "api" }
            }
            Column {
                width: parent.width
                visible: panel.query !== "" || panel.section === 6
                Note { text: "Click a shortcut, then press the new keys. Backspace removes it, Escape cancels. For custom text and more, see keybind in the configuration file." }
                Repeater {
                    model: panel.win.actions
                    Shortcut { required property var modelData; text: modelData[0]; action: modelData[1] }
                }
            }
            Label { visible: panel.query !== "" && column.height < 90; topPadding: 20; opacity: 0.6; text: "No setting is called that." }
            Item { width: 1; height: 14 }
            Rectangle {
                width: column.width; height: 34; radius: 8
                color: Qt.alpha(panel.ink, editArea.containsMouse ? 0.14 : 0.08)
                Label { anchors.centerIn: parent; text: "Edit configuration file" }
                MouseArea { id: editArea; anchors.fill: parent; hoverEnabled: true; onClicked: { panel.hide(); panel.win.perform("open_config") } }
            }
        }
    }
}
