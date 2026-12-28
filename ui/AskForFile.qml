// axeTerm - asks for a file, once. GPL-3.0-or-later.
import QtQuick.Dialogs

FileDialog {
    property var then: null
    onAccepted: { then(decodeURIComponent(String(selectedFile).replace("file://", ""))); destroy() }
    onRejected: destroy()
}
