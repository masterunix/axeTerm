// axeTerm - right-click menu. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Item {
    id: menu
    required property var win
    property bool open: false
    property var items: []
    anchors.fill: parent
    visible: open
    function popup(x, y) {
        const has = win.term && win.term.hasSelection
        show(x, y, [["Copy", "copy", has], ["Paste", "paste", true], ["Copy last output", "copy_last_output", true], [has ? "Fold selection" : "Fold output", "fold", true], ["Explain with AI", "ai_explain", true], null,
                 ["Split right", "split_right", true], ["Split down", "split_down", true], ["New tab", "new_tab", true], null,
                 ["Find", "search", true], ["Clear", "clear", true], ["Settings", "settings", true], null, ["Close pane", "close_pane", true]])
    }
    function show(x, y, entries) {
        items = entries
        open = true
        box.x = Math.min(x, width - box.width - 6)
        box.y = Math.max(6, Math.min(y, height - box.height - 6))
    }
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onPressed: menu.open = false; onWheel: {} }
    Rectangle {
        id: box
        width: 250; height: col.height + 12; radius: 10
        color: Qt.tint(menu.win.cfg.background, Qt.alpha(menu.win.cfg.foreground, 0.09))
        border.color: Qt.alpha(menu.win.cfg.foreground, 0.22)
        Column {
            id: col
            x: 6; y: 6; width: parent.width - 12
            Repeater {
                model: menu.items
                Rectangle {
                    id: item
                    required property var modelData
                    width: col.width
                    height: modelData ? 28 : 9
                    radius: 6
                    color: Qt.alpha(menu.win.cfg.accent, modelData && modelData[2] && ma.containsMouse ? 0.22 : 0)
                    Rectangle { visible: !item.modelData; anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 1; color: Qt.alpha(menu.win.cfg.foreground, 0.14) }
                    Text {
                        x: 10; anchors.verticalCenter: parent.verticalCenter
                        textFormat: Text.PlainText; text: item.modelData ? item.modelData[0] : ""
                        opacity: item.modelData && item.modelData[2] ? 1 : 0.4
                        color: menu.win.cfg.foreground; font { family: menu.win.cfg.opts.fontFamily; pixelSize: 12 }
                    }
                    Text {
                        anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                        text: item.modelData ? Config.shortcutFor(item.modelData[1]) : ""
                        opacity: 0.45
                        color: menu.win.cfg.foreground; font { family: menu.win.cfg.opts.fontFamily; pixelSize: 11 }
                    }
                    MouseArea {
                        id: ma
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: !!item.modelData && item.modelData[2]
                        onClicked: { const a = item.modelData[1]; menu.open = false; menu.win.perform(a) }
                    }
                }
            }
        }
    }
}
