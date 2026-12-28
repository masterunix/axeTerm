// axeTerm - asks for a file, once. GPL-3.0-or-later.
import QtQuick.Dialogs

FileDialog {
    property var then: null
    property bool saves: false
    fileMode: saves ? FileDialog.SaveFile : FileDialog.OpenFile
    onAccepted: { then(decodeURIComponent(String(selectedFile).replace("file://", ""))); destroy() }
    onRejected: destroy()
}
