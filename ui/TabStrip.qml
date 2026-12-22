// itCRT - tabs along any edge. Vertical tabs are a slim rail that opens over
// the terminal while the pointer is there. GPL-3.0-or-later.
import QtQuick
import QtQuick.Window
import ItCRT

Item {
    id: strip
    required property var win          // TerminalWindow
    required property ListModel tabs
    property int current: 0
    readonly property string edge: Config.opts.tabPosition
    readonly property bool vertical: edge === "left" || edge === "right"
    readonly property string expand: Config.opts.tabExpand
    readonly property int rail: 46
    readonly property int full: Math.max(120, Config.opts.tabWidth)
    readonly property bool open: vertical && (expand === "always" || (expand === "hover" && (hover.hovered || linger.running || renaming >= 0)))
    // Space taken from the terminal. Expanding on hover never changes it.
    readonly property int reserved: !visible ? 0 : vertical ? (expand === "always" ? full : rail) : 34
    property int renaming: -1

    readonly property color ink: Config.foreground
    readonly property color base: Qt.tint(Config.background, Qt.alpha(ink, Config.dark ? 0.045 : 0.06))
    readonly property color line: Qt.tint(Config.background, Qt.alpha(ink, 0.14))

    implicitWidth: vertical ? (open ? full : rail) : 100
    implicitHeight: 34
    Behavior on implicitWidth { NumberAnimation { duration: 150; easing.type: Easing.OutCubic } }

    // Leaving for a moment should not slam it shut.
    HoverHandler { id: hover; onHoveredChanged: hovered ? linger.stop() : linger.restart() }
    Timer { id: linger; interval: 180 }

    Rectangle {
        anchors.fill: parent
        color: strip.base
        Rectangle { // edge towards the terminal
            color: strip.line
            width: strip.vertical ? 1 : parent.width
            height: strip.vertical ? parent.height : 1
            x: strip.edge === "left" ? parent.width - 1 : 0
            y: strip.edge === "top" ? parent.height - 1 : 0
        }
    }
    MouseArea { // empty space: move the window, double-click for a new tab
        anchors.fill: parent
        onPressed: strip.win.startSystemMove()
        onDoubleClicked: strip.win.newTab()
    }

    ListView {
        id: list
        clip: true
        interactive: false
        orientation: strip.vertical ? ListView.Vertical : ListView.Horizontal
        model: strip.tabs
        currentIndex: strip.current
        highlightMoveDuration: 160
        anchors {
            fill: parent
            leftMargin: strip.vertical ? 0 : 6
            topMargin: strip.vertical ? 8 : 0
            rightMargin: strip.vertical ? 0 : 40
            bottomMargin: strip.vertical ? 42 : 0
        }
        readonly property real tabWidth: Math.max(60, Math.min(230, width / Math.max(1, count)))
        displaced: Transition { NumberAnimation { properties: "x,y"; duration: 140; easing.type: Easing.OutCubic } }
        move: Transition { NumberAnimation { properties: "x,y"; duration: 140; easing.type: Easing.OutCubic } }

        delegate: Item {
            id: tab
            required property int index
            required property var page
            readonly property bool active: index === strip.current
            readonly property bool hot: area.containsMouse || close.containsMouse
            readonly property bool roomy: !strip.vertical || strip.width > 90
            width: strip.vertical ? list.width : list.tabWidth
            height: strip.vertical ? 34 : list.height

            Rectangle {
                anchors { fill: parent; margins: strip.vertical ? 3 : 4; leftMargin: strip.vertical ? 6 : 2; rightMargin: strip.vertical ? 6 : 2 }
                radius: 6
                color: Qt.alpha(strip.ink, tab.active ? 0.11 : tab.hot ? 0.06 : 0)
                Behavior on color { ColorAnimation { duration: 100 } }
            }
            Rectangle { // the lit filament of the active tab
                visible: tab.active
                color: Config.accent
                radius: 1
                width: strip.vertical ? 2 : parent.width - 28
                height: strip.vertical ? parent.height - 16 : 2
                x: strip.vertical ? (strip.edge === "left" ? 1 : parent.width - 3) : 14
                y: strip.vertical ? 8 : (strip.edge === "top" ? parent.height - 3 : 1)
            }

            Item {
                id: badge
                width: 20; height: parent.height
                x: strip.vertical ? 13 : 12
                Text {
                    anchors.centerIn: parent
                    visible: !spinner.visible
                    text: tab.index + 1
                    color: tab.page.failed && !tab.active ? "#ff6b6b" : tab.active || tab.page.attention ? Config.accent : strip.ink
                    opacity: tab.active || tab.page.attention ? 1 : 0.5
                    font { family: Config.opts.fontFamily; pixelSize: 12; bold: tab.active }
                }
                Text { // a command is running
                    id: spinner
                    anchors.centerIn: parent
                    visible: tab.page.running
                    property int step: 0
                    text: "⠋⠙⠹⠸⠼⠴⠦⠧⠇⠏"[step]
                    color: Config.accent
                    font { family: Config.opts.fontFamily; pixelSize: 14 }
                    Timer { interval: 110; repeat: true; running: spinner.visible && strip.visible && strip.Window.active; onTriggered: spinner.step = (spinner.step + 1) % 10 }
                }
                Rectangle { // new output while you were elsewhere
                    visible: tab.page.attention && !tab.active
                    width: 5; height: 5; radius: 3
                    color: Config.accent
                    anchors { right: parent.right; top: parent.top; topMargin: 8; rightMargin: -2 }
                }
            }
            Text {
                id: label
                visible: tab.roomy && strip.renaming !== tab.index
                anchors { left: badge.right; leftMargin: 6; right: parent.right; rightMargin: tab.hot ? 30 : 14; verticalCenter: parent.verticalCenter }
                text: tab.page.title + (tab.page.panes.length > 1 ? " (" + tab.page.panes.length + ")" : "") + (tab.page.broadcast ? "  ⇉" : "")
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                color: strip.ink
                opacity: tab.active ? 1 : 0.62
                font { family: Config.opts.fontFamily; pixelSize: 12 }
            }
            MouseArea {
                id: area
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
                property bool dragging: false
                property point from
                onPressed: m => { from = Qt.point(m.x, m.y); dragging = false; if (m.button === Qt.LeftButton) strip.win.selectTab(tab.index) }
                onPositionChanged: m => {
                    if (!(pressedButtons & Qt.LeftButton)) return
                    if (!dragging && Math.abs(m.x - from.x) + Math.abs(m.y - from.y) < 8) return
                    dragging = true
                    const p = mapToItem(list.contentItem, m.x, m.y)
                    const size = strip.vertical ? tab.height : tab.width
                    const to = Math.max(0, Math.min(list.count - 1, Math.floor((strip.vertical ? p.y : p.x) / size)))
                    if (to !== tab.index) strip.win.moveTab(tab.index, to)
                }
                onClicked: m => {
                    if (m.button === Qt.MiddleButton) strip.win.closeTab(tab.index)
                    else if (m.button === Qt.RightButton) { strip.win.selectTab(tab.index); strip.renaming = tab.index }
                }
                onDoubleClicked: strip.renaming = tab.index
            }
            Rectangle {
                visible: tab.roomy && tab.hot && strip.renaming !== tab.index
                anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                width: 18; height: 18; radius: 4
                color: Qt.alpha(strip.ink, close.containsMouse ? 0.2 : 0)
                Text { anchors.centerIn: parent; text: "✕"; color: strip.ink; font.pixelSize: 10 }
                MouseArea { id: close; anchors.fill: parent; hoverEnabled: true; onClicked: strip.win.closeTab(tab.index) }
            }
            Loader {
                active: strip.renaming === tab.index
                anchors { left: badge.right; leftMargin: 6; right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                sourceComponent: TextInput {
                    text: tab.page.title
                    color: strip.ink
                    selectionColor: Config.accent
                    clip: true
                    font { family: Config.opts.fontFamily; pixelSize: 12 }
                    function done(keep) {
                        if (strip.renaming < 0) return
                        if (keep) tab.page.customTitle = text.trim() // empty: automatic again
                        strip.renaming = -1
                        strip.win.refocus()
                    }
                    Component.onCompleted: { forceActiveFocus(); selectAll() }
                    Keys.onReturnPressed: done(true)
                    Keys.onEscapePressed: done(false)
                    onActiveFocusChanged: if (!activeFocus) done(true)
                }
            }
        }
    }

    component IconButton: Rectangle {
        id: ib
        property string glyph
        signal clicked()
        width: 26; height: 26; radius: 6
        color: Qt.alpha(strip.ink, ia.containsMouse ? 0.13 : 0)
        Text { anchors.centerIn: parent; text: ib.glyph; color: strip.ink; opacity: 0.8; font.pixelSize: 16 }
        MouseArea { id: ia; anchors.fill: parent; hoverEnabled: true; onClicked: ib.clicked() }
    }
    IconButton {
        glyph: "+"
        x: strip.vertical ? 10 : parent.width - 34
        y: strip.vertical ? parent.height - 36 : 4
        onClicked: strip.win.newTab()
    }
}
