// axeTerm - stands in for a panel until somebody wants it. GPL-3.0-or-later.
import QtQuick

Item {
    id: lazy
    property Component what
    property Item item: null
    readonly property bool open: false
    anchors.fill: parent
    function load() { if (!item) item = what.createObject(lazy); return item }
    function hide() {}
    function show(...how) { return load().show(...how) }
    function step(by) { load().step(by) }
    function play(file) { load().play(file) }
    function ask(...how) { load().ask(...how) }
    function explain() { load().explain() }
    function fix() { load().fix() }
}
