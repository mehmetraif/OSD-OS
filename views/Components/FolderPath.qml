import QtQuick

// A folder's path on an empty screen, under the sentence that says what goes
// in it, as it is written: in capitals it would name another folder on a
// system whose names tell case apart. Within the pane, cut anywhere to fit.
Text {
    property string path
    text: path
    textFormat: Text.PlainText
    visible: path !== ""
    width: Math.min(implicitWidth, root.paneWidth)
    color: root.primaryColor
    font.family: root.globalFont
    font.pixelSize: root.sh * 0.0333333 //16
    horizontalAlignment: Text.AlignHCenter
    wrapMode: Text.WrapAnywhere
}
