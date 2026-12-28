// axeTerm - a web page in a pane. Only loaded when there is one. GPL-3.0-or-later.
import QtQuick
import QtWebEngine
import AxeTerm

FocusScope {
    id: page
    property var pane: null
    onPaneChanged: { // complete by now, which the profile has to wait for
        const keeps = App.webProfile(), profile = keeps ? keeps.instance() : null
        if (profile) web.profile = profile // or logins last as long as the pane
        if (pane) web.url = pane.url
    }
    readonly property var cfg: pane ? pane.cfg : Config
    readonly property alias view: web
    function go(text) {
        const t = text.trim()
        if (!t) return
        web.url = /^[a-z][a-z0-9+.-]*:/i.test(t) && !/^[\w.-]+:\d+/.test(t) ? t : /^(localhost|127\.|\[|[\w.-]+:\d+)/.test(t) ? "http://" + t : /^[^\s]+\.[^\s]+$/.test(t) ? "https://" + t : "https://duckduckgo.com/?q=" + encodeURIComponent(t)
        web.forceActiveFocus()
    }
    component Knob: Text {
        id: knob
        signal hit()
        color: page.cfg.foreground
        opacity: !enabled ? 0.25 : area.containsMouse ? 1 : 0.65
        font { family: "JetBrainsMono Nerd Font Mono"; pixelSize: 17 }
        anchors.verticalCenter: parent.verticalCenter
        MouseArea { id: area; anchors.fill: parent; anchors.margins: -3; hoverEnabled: true; onClicked: knob.hit() }
    }
    Rectangle {
        id: bar
        width: parent.width; height: 32
        color: page.cfg.background
        Row {
            id: knobs
            x: 10; height: parent.height; spacing: 10
            Knob { text: "\uf060"; enabled: web.canGoBack; onHit: web.goBack() }
            Knob { text: "\uf061"; enabled: web.canGoForward; onHit: web.goForward() }
            Knob { text: web.loading ? "\uf00d" : "\uf021"; onHit: web.loading ? web.stop() : web.reload() }
        }
        TextInput {
            id: address
            anchors { left: knobs.right; right: parent.right; margins: 14; verticalCenter: parent.verticalCenter }
            clip: true; selectByMouse: true
            color: page.cfg.foreground; selectionColor: page.cfg.accent; selectedTextColor: page.cfg.background
            font { family: page.cfg.opts.fontFamily; pixelSize: 13 }
            onAccepted: page.go(text)
            onActiveFocusChanged: if (activeFocus) selectAll(); else text = web.url // it may have gone elsewhere meanwhile
            Keys.onEscapePressed: { text = web.url; web.forceActiveFocus() }
        }
        Rectangle { y: parent.height - 1; width: parent.width; height: 1; color: page.cfg.foreground; opacity: 0.4 }
        Rectangle { visible: web.loading; y: parent.height - 2; width: parent.width * web.loadProgress / 100; height: 2; color: page.cfg.accent }
    }
    WebEngineView {
        id: web
        anchors { fill: parent; topMargin: bar.height }
        focus: true
        backgroundColor: "white" // what pages expect that do not say
        settings.focusOnNavigationEnabled: false
        onUrlChanged: { if (!address.activeFocus) address.text = url; if (page.pane && String(url)) page.pane.url = String(url) }
        onTitleChanged: if (page.pane) page.pane.term.givenTitle = title
        onNewWindowRequested: r => { url = r.requestedUrl }
        onPermissionRequested: p => p.deny()
        onFullScreenRequested: r => r.reject()
        onActiveFocusChanged: if (activeFocus && page.pane) page.pane.activated()
    }
}
