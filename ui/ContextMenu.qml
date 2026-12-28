// axeTerm - right-click menu. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Item {
    id: menu
    required property var win
    property bool open: false
    property var items: []
    property point at // where it was asked for
    property int marked: -1 // by the mouse or by keys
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
        marked = -1
        open = true
        list.contentY = 0
        at = Qt.point(x, y)
    }
    function can(i) { return !!items[i] && !!items[i][2] }
    function run(i) { const a = items[i][1]; open = false; win.perform(a) }
    // The keyboard stays with the terminal, which hears nothing of this: see App::eventFilter(). False: the key goes where it always goes.
    function key(k) {
        if ([Qt.Key_Shift, Qt.Key_Control, Qt.Key_Alt, Qt.Key_AltGr, Qt.Key_Meta, Qt.Key_Super_L, Qt.Key_Super_R, Qt.Key_CapsLock, Qt.Key_NumLock].includes(k)) return false
        const steps = { [Qt.Key_Down]: 1, [Qt.Key_Tab]: 1, [Qt.Key_Home]: 1, [Qt.Key_Up]: -1, [Qt.Key_Backtab]: -1, [Qt.Key_End]: -1 }, step = steps[k], n = items.length
        if (k === Qt.Key_Escape) open = false
        else if (step) {
            let i = k === Qt.Key_Home || (marked < 0 && step > 0) ? n - 1 : k === Qt.Key_End || marked < 0 ? 0 : marked
            for (let left = n; left > 0; --left) { i = (i + step + n) % n; if (can(i)) break }
            marked = i
            const e = entries.itemAt(i)
            if (e) list.contentY = Math.max(0, Math.min(Math.max(list.contentY, e.y + e.height - list.height), e.y))
        }
        else if ([Qt.Key_Return, Qt.Key_Enter, Qt.Key_Space].includes(k)) { if (can(marked)) run(marked) }
        else { open = false; return false }
        return true
    }
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onPressed: menu.open = false; onWheel: {} }
    Rectangle {
        id: box
        // Its height is known a moment later than its entries
        x: Math.max(6, Math.min(menu.at.x, menu.width - width - 6))
        y: Math.max(6, Math.min(menu.at.y, menu.height - height - 6))
        width: Math.min(250, menu.width - 12); height: Math.min(col.height + 12, menu.height - 12); radius: 10
        color: Qt.tint(menu.win.cfg.background, Qt.alpha(menu.win.cfg.foreground, 0.09))
        border.color: Qt.alpha(menu.win.cfg.foreground, 0.22)
        Flickable { // in a flat window
            id: list
            anchors { fill: parent; margins: 6 }
            contentHeight: col.height
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height
            Column {
                id: col
                width: list.width
                Repeater {
                    id: entries
                    model: menu.items
                    Rectangle {
                        id: item
                        required property var modelData
                        required property int index
                        width: col.width
                        height: modelData ? 28 : 9
                        radius: 6
                        color: Qt.alpha(menu.win.cfg.accent, menu.marked === index && menu.can(index) ? 0.22 : 0)
                        Rectangle { visible: !item.modelData; anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 1; color: Qt.alpha(menu.win.cfg.foreground, 0.14) }
                        Text {
                            x: 10; anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(implicitWidth, Math.max(0, keys.x - 18)); elide: Text.ElideRight
                            textFormat: Text.PlainText; text: item.modelData ? item.modelData[0] : ""
                            opacity: item.modelData && item.modelData[2] ? 1 : 0.4
                            color: menu.win.cfg.foreground; font { family: menu.win.cfg.opts.fontFamily; pixelSize: 12 }
                        }
                        Text {
                            id: keys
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
                            onPositionChanged: menu.marked = item.index
                            onExited: if (menu.marked === item.index) menu.marked = -1
                            onClicked: menu.run(item.index)
                        }
                    }
                }
            }
        }
    }
}
