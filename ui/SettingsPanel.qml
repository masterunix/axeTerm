// itCRT - settings drawer. Everything here edits the config file. GPL-3.0-or-later.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import ItCRT

Rectangle {
    id: panel
    required property var win
    property bool open: false
    readonly property var o: Config.opts
    property int revision: 0 // bumped whenever the configuration changed
    Connections { target: Config; function onChanged() { ++panel.revision } }
    readonly property color ink: Config.foreground
    readonly property color accent: Config.accent
    width: Math.min(400, parent.width - 40)
    height: parent.height
    property real shown: open ? 1 : 0 // animate this, so that resizing the window does not
    Behavior on shown { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
    x: parent.width - width * shown
    visible: shown > 0
    color: Qt.tint(Config.background, Qt.alpha(ink, 0.05))
    Rectangle { width: 1; height: parent.height; color: Qt.alpha(panel.ink, 0.2) }
    MouseArea { anchors.fill: parent; onWheel: {} }
    Keys.onEscapePressed: hide()
    function show() { open = true; forceActiveFocus() }
    // A chosen theme brings its own colors, so picking one here ends it.
    function colorize(key, c) { if (panel.o.theme !== "auto") Config.set("theme", "auto"); Config.set(key, String(c)) }
    FileDialog {
        id: importDialog
        title: "Import a look or a cool-retro-term profile"
        nameFilters: ["Looks and profiles (*.look *.json)", "All files (*)"]
        onAccepted: if (!Config.importLook(selectedFile)) panel.win.say("That file is not a look or a cool-retro-term profile")
    }
    function hide() { if (open) { open = false; win.refocus() } }

    component Label: Text {
        color: panel.ink
        textFormat: Text.PlainText
        font { family: panel.o.fontFamily; pixelSize: 13 }
    }
    component Heading: Label {
        topPadding: 20; bottomPadding: 6
        color: panel.accent
        font { bold: true; pixelSize: 13 }
    }
    component Row2: Item {
        property alias text: rowLabel.text
        width: parent ? parent.width : 0
        height: 32
        Label { id: rowLabel; anchors.verticalCenter: parent.verticalCenter }
    }
    component Amount: Row2 {
        id: amount
        property string key
        property string prop
        property real from: 0
        property real to: 1
        property int digits: 2
        readonly property bool changed: { panel.revision; return Config.isSet(key) }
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
            readonly property string shown: Number(panel.o[amount.prop]).toFixed(amount.digits)
            text: shown
            onShownChanged: if (!activeFocus) text = shown
            function done() {
                const n = Number(text.replace(",", "."))
                if (text.trim() !== "" && !isNaN(n) && n !== Number(shown))
                    Config.set(amount.key, Math.max(amount.from, Math.min(amount.to, amount.digits ? n : Math.round(n))))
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
            MouseArea { id: back; anchors { fill: parent; margins: -4 } hoverEnabled: true; onClicked: Config.unset(amount.key) }
        }
        Slider {
            id: slider
            x: 140; width: parent.width - 204
            anchors.verticalCenter: parent.verticalCenter
            from: amount.from; to: amount.to
            stepSize: amount.digits === 0 ? 1 : amount.digits === 1 ? 0.5 : 0.01
            snapMode: Slider.SnapAlways
            value: panel.o[amount.prop]
            onMoved: Config.set(amount.key, amount.digits === 0 ? Math.round(value) : value)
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
        property string title
        signal picked(color c)
        readonly property color now: { panel.revision; return Config.color(which) }
        radius: 6
        color: now
        border { width: 1; color: Qt.alpha(panel.ink, area.containsMouse ? 0.9 : 0.3) }
        MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; onClicked: panel.win.pickColor(swatch.title, swatch.now, c => swatch.picked(c)) }
    }
    component Button: Rectangle {
        id: button
        property string text
        signal clicked()
        height: 30; radius: 7
        width: buttonText.implicitWidth + 24
        color: Qt.alpha(panel.ink, buttonArea.containsMouse ? 0.18 : 0.09)
        Label { id: buttonText; anchors.centerIn: parent; text: button.text; font.pixelSize: 12 }
        MouseArea { id: buttonArea; anchors.fill: parent; hoverEnabled: true; onClicked: button.clicked() }
    }
    component Toggle: Row2 {
        id: toggle
        property string key
        property string prop
        readonly property bool on: panel.o[prop] === true
        Rectangle {
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            width: 36; height: 20; radius: 10
            color: toggle.on ? panel.accent : Qt.alpha(panel.ink, 0.2)
            Rectangle {
                width: 14; height: 14; radius: 7; y: 3
                x: toggle.on ? 19 : 3
                color: Config.background
                Behavior on x { NumberAnimation { duration: 90 } }
            }
        }
        MouseArea { anchors.fill: parent; onClicked: Config.set(toggle.key, !toggle.on) }
    }
    component Choice: Row2 {
        id: choice
        property string key
        property string prop
        property var values: []
        Row {
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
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
                    MouseArea { id: optionArea; anchors.fill: parent; hoverEnabled: true; onClicked: Config.set(choice.key, option.modelData) }
                }
            }
        }
    }
    component Picker: Rectangle {
        id: picker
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
    Label {
        anchors { right: parent.right; rightMargin: 20 }
        y: 18; text: "✕"; opacity: 0.7
        MouseArea { anchors { fill: parent; margins: -8 } onClicked: panel.hide() }
    }

    Flickable {
        id: flick
        anchors { fill: parent; topMargin: 48 }
        contentHeight: column.height + 30
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        Column {
            id: column
            x: 20; width: flick.width - 40

            Repeater { // mistakes in the file, where they will be seen
                model: Config.errors
                Label { required property string modelData; width: column.width; wrapMode: Text.Wrap; text: "⚠ " + modelData; color: "#ff7b72"; font.pixelSize: 12 }
            }

            Heading { text: "Look"; topPadding: 4 }
            Grid {
                columns: 3; spacing: 8
                Repeater {
                    model: { panel.revision; return Config.looks() }
                    Rectangle {
                        id: card
                        required property var modelData
                        readonly property var swatch: { panel.revision; return Config.themeSwatch(modelData.name) }
                        readonly property bool on: panel.o.look === modelData.name
                        width: (column.width - 16) / 3; height: 62; radius: 8
                        color: swatch[0]
                        border { width: on ? 2 : 1; color: on ? panel.accent : Qt.alpha(panel.ink, 0.25) }
                        Text {
                            x: 9; y: 8; width: parent.width - 16
                            text: card.modelData.title
                            wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight
                            color: card.swatch[1]
                            font { family: panel.o.fontFamily; pixelSize: 11 }
                        }
                        Row {
                            x: 9; anchors { bottom: parent.bottom; bottomMargin: 8 }
                            spacing: 3
                            Repeater { model: card.swatch.slice(2); Rectangle { required property color modelData; width: 9; height: 4; radius: 2; color: modelData } }
                        }
                        MouseArea { id: cardArea; anchors.fill: parent; hoverEnabled: true; onClicked: Config.applyLook(card.modelData.name) }
                        Text { // your own can go (to the trash)
                            visible: card.modelData.own && (cardArea.containsMouse || gone.containsMouse)
                            anchors { right: parent.right; bottom: parent.bottom; margins: 6 }
                            text: "✕"; color: card.swatch[1]; font.pixelSize: 11
                            MouseArea { id: gone; anchors { fill: parent; margins: -5 } hoverEnabled: true
                                onClicked: { const n = card.modelData.name; panel.win.ask("Delete the look \"" + card.modelData.title + "\"?", "It goes to the trash.", "Delete", () => Config.deleteLook(n)) } }
                        }
                    }
                }
            }

            Item { width: 1; height: 8 }
            Row {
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
                        if (!lookName.text.trim()) { lookName.forceActiveFocus(); return }
                        if (Config.saveLook(lookName.text)) { lookName.text = ""; panel.forceActiveFocus() }
                    }
                }
                Button { id: load; text: "Import"; onClicked: importDialog.open() }
            }

            Item { width: 1; height: 8 }
            Button { width: column.width; text: "Copy everything from my cool-retro-term"; onClicked: panel.win.say(Config.importCrt()) }

            Heading { text: "Colors" }
            Row2 {
                text: "Text"
                Swatch { anchors { right: parent.right; verticalCenter: parent.verticalCenter } width: 60; height: 24; which: "text"; title: "Text color"; onPicked: c => panel.colorize("text-color", c) }
            }
            Row2 {
                text: "Screen"
                Swatch { anchors { right: parent.right; verticalCenter: parent.verticalCenter } width: 60; height: 24; which: "screen"; title: "Screen color"; onPicked: c => panel.colorize("screen-color", c) }
            }
            Label { text: "Colors programs use"; topPadding: 8; bottomPadding: 6 }
            Grid {
                columns: 8; spacing: 5
                Repeater {
                    model: 16
                    Swatch {
                        required property int index
                        width: (column.width - 35) / 8; height: 24
                        which: String(index)
                        title: (index > 7 ? "Bright " : "") + ["black", "red", "green", "yellow", "blue", "magenta", "cyan", "white"][index % 8]
                        onPicked: c => Config.setPalette(index, c)
                    }
                }
            }
            Label {
                visible: panel.o.theme === "auto" && panel.o.phosphor > 0.95
                topPadding: 6; width: column.width; wrapMode: Text.Wrap; opacity: 0.6; font.pixelSize: 11
                text: "This look uses one color. Lower \"Single color\" to let these show."
            }
            Amount { text: "Single color"; key: "phosphor"; prop: "phosphor" }
            Amount { text: "Contrast"; key: "contrast"; prop: "contrast" }
            Amount { text: "Saturation"; key: "saturation"; prop: "saturation" }

            Heading { text: "Effects" }
            Toggle { text: "Effects"; key: "effects"; prop: "effects" }
            Column {
                width: parent.width
                opacity: panel.o.effects ? 1 : 0.4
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
                Choice { visible: panel.o.scanlinesOverText; text: "Scanline style"; key: "scanline-style"; prop: "scanlineStyle"; values: ["lines", "pixels", "subpixels"] }
                Amount { text: "Scanline size"; key: "scanline-size"; prop: "scanlineSize"; from: 2; to: 12; digits: 1 }
                Amount { text: "Noise"; key: "noise"; prop: "noise" }
                Amount { text: "Flicker"; key: "flicker"; prop: "flicker" }
                Amount { text: "Jitter"; key: "jitter"; prop: "jitter" }
                Amount { text: "Horizontal sync"; key: "horizontal-sync"; prop: "horizontalSync" }
                Amount { text: "Color fringe"; key: "rgb-shift"; prop: "rgbShift" }
                Amount { text: "Vignette"; key: "vignette"; prop: "vignette" }
            }

            Heading { text: "Text" }
            Picker {
                entries: Config.monospaceFonts(); value: panel.o.fontFamily
                onPicked: name => Config.set("font-family", name)
            }
            Amount { text: "Size"; key: "font-size"; prop: "fontSize"; from: 7; to: 32; digits: 1 }
            Amount { text: "Width"; key: "font-width"; prop: "fontWidth"; from: 0.5; to: 2 }
            Amount { text: "Pixel font height"; key: "font-pixels"; prop: "fontPixels"; to: 32; digits: 0 }
            Amount { text: "Letter spacing"; key: "letter-spacing"; prop: "letterSpacing"; from: -3; to: 8; digits: 1 }
            Amount { text: "Line height"; key: "line-height"; prop: "lineHeight"; from: 0.8; to: 1.8 }
            Toggle { text: "Ligatures"; key: "ligatures"; prop: "ligatures" }

            Heading { text: "Color theme" }
            Picker {
                entries: ["auto"].concat(Config.themes()); value: panel.o.theme
                onPicked: name => Config.set("theme", name)
            }

            Heading { text: "Tabs" }
            Choice { text: "Position"; key: "tab-position"; prop: "tabPosition"; values: ["top", "bottom", "left", "right"] }
            Choice { text: "Show"; key: "tab-bar"; prop: "tabBar"; values: ["auto", "always", "never"] }
            Choice { text: "Vertical: expand"; key: "tab-expand"; prop: "tabExpand"; values: ["hover", "always", "never"] }

            Heading { text: "Window" }
            Amount { text: "Opacity"; key: "background-opacity"; prop: "backgroundOpacity"; from: 0.3 }
            Amount { text: "Padding"; key: "window-padding"; prop: "windowPadding"; to: 48; digits: 0 }
            Choice { text: "Cursor"; key: "cursor-style"; prop: "cursorStyle"; values: ["block", "bar", "underline"] }
            Toggle { text: "Blinking cursor"; key: "cursor-blink"; prop: "cursorBlink" }
            Toggle { text: "Copy on select"; key: "copy-on-select"; prop: "copyOnSelect" }
            Toggle { text: "Flash on bell"; key: "visual-bell"; prop: "visualBell" }
            Toggle { text: "Marks beside prompts"; key: "command-marks"; prop: "commandMarks" }
            Toggle { text: "Restore tabs at start"; key: "restore-session"; prop: "restoreSession" }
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
