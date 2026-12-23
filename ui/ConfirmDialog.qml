// axeTerm - "are you sure". GPL-3.0-or-later.
import QtQuick
import AxeTerm

Item {
    id: dialog
    property bool open: false
    property string heading
    property string body
    property string verb
    property var then: null
    signal done()
    anchors.fill: parent
    visible: open
    function show(h, b, v, f) { heading = h; body = b; verb = v; then = f; open = true; forceActiveFocus() }
    function finish(yes) { open = false; done(); if (yes && then) then(); then = null }
    Keys.onEscapePressed: finish(false)
    Keys.onReturnPressed: finish(true)
    Keys.onEnterPressed: finish(true)
    Keys.onPressed: e => e.accepted = true
    Rectangle { anchors.fill: parent; color: "#000"; opacity: 0.45 }
    MouseArea { anchors.fill: parent; hoverEnabled: true; onWheel: {} }
    Rectangle {
        anchors.centerIn: parent
        width: Math.min(440, parent.width - 40); height: col.height + 40; radius: 12
        color: Qt.tint(Config.background, Qt.alpha(Config.foreground, 0.08))
        border.color: Qt.alpha(Config.foreground, 0.25)
        Column {
            id: col
            x: 20; y: 20; width: parent.width - 40; spacing: 12
            Text { text: dialog.heading; color: Config.foreground; font { family: Config.opts.fontFamily; pixelSize: 15; bold: true } }
            Text {
                width: parent.width; text: dialog.body; textFormat: Text.PlainText; wrapMode: Text.WrapAnywhere; maximumLineCount: 10; elide: Text.ElideRight
                color: Config.foreground; opacity: 0.75; font { family: Config.opts.fontFamily; pixelSize: 12 }
            }
            Row {
                anchors.right: parent.right; spacing: 8
                Repeater {
                    model: ["Cancel", dialog.verb]
                    Rectangle {
                        id: b
                        required property int index
                        required property string modelData
                        width: t.implicitWidth + 28; height: 30; radius: 7
                        color: index ? Config.accent : Qt.alpha(Config.foreground, 0.12)
                        Text { id: t; anchors.centerIn: parent; text: b.modelData; color: b.index ? Config.background : Config.foreground; font { family: Config.opts.fontFamily; pixelSize: 12; bold: true } }
                        MouseArea { anchors.fill: parent; onClicked: dialog.finish(b.index === 1) }
                    }
                }
            }
        }
    }
}
