// axeTerm - stands in for a panel until somebody wants it. Before that it is not even read, nor are the parts of Qt that it needs. GPL-3.0-or-later.
import QtQuick

Item {
    id: lazy
    required property string file
    required property var win
    property Item item: null
    readonly property bool open: false
    anchors.fill: parent
    function load() {
        if (item) return item
        const c = Qt.createComponent(file)
        if (c.status === Component.Error) console.error(c.errorString())
        return item = c.createObject(lazy, { win: win })
    }
    function hide() {}
    function show(...how) { return load().show(...how) }
    function step(by) { load().step(by) }
    function play(file) { load().play(file) }
    function ask(...how) { load().ask(...how) }
    function explain() { load().explain() }
    function fix() { load().fix() }
}
