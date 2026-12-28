// axeTerm - a pane in a tab. It asks its page for everything, so that it can move to another one. GPL-3.0-or-later.
import QtQuick
import AxeTerm

Pane {
    id: p
    property var page: null
    property var unwire: null // the window that shows it lets go of it
    readonly property var host: page ? page.host : null
    current: page ? page.current === p : false
    alone: page ? page.panes.length < 2 || page.zoomed !== null : true
    broadcasting: page ? page.broadcast || hears || (host ? host.broadcastAll : false) : false
    untitled: page ? page.tmux !== null || page.floats.some(f => f.pane === p) : false
    opaque: page ? page.opaque : false
    soft: page ? page.soft : false
    res: page ? page.res : 1
    ratio: page ? page.ratio : 1
    onActivated: if (page.tmux) page.focusPane(p); else page.current = p
    onNoBrowser: { if (host) host.say("Pages in panes need Qt WebEngine. It opened in your browser"); Qt.callLater(() => { if (page) page.closePane(p) }) }
    term.onFinished: code => { page.killed = code === 129 || code === 143; page.closePane(p) } // told to go, as when the computer shuts down
    property double since: 0 // taken over then; full-screen programs draw again, which is no news
    term.onTakenUp: { since = Date.now(); if (page) page.goesOn() }
    term.onPainted: { if (page.visible) page.painted(); else if (Date.now() - since > 1000) page.attention = true }
    term.onAgentChanged: if (page) page.look()
    term.onCommandFinished: (code) => { page.failed = code !== 0; if (!page.inView) page.finished = true }
    term.onTyped: bytes => {
        if (!p.term.activeFocus) return
        if (hears && host && !host.broadcastAll && !page.broadcast) { for (const other of host.allPanes()) if (other !== p && other.hears) other.term.sendBytes(bytes); return }
        for (const other of host && host.broadcastAll ? host.allPanes() : page.broadcast ? page.panes : []) if (other !== p) other.term.sendBytes(bytes)
    }
}
