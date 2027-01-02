import QtQuick
import Components

// Shown when the module can't start: no location file, an unusable one, or a
// name that doesn't resolve. Explains exactly what to do rather than failing
// silently on a black screen.
FocusScope {
    id: setupRoot
    // In the layout's frame (Main.qml): what it says in the middle of the
    // pane, beside the column a layout keeps on the screen.
    readonly property bool inFrame: true

    property var navParams: ({})
    signal replaceWith(string path, var params)
    signal goBack()

    // "missing" | "empty" | "unreadable" | "notfound" | "network"
    property string reason: navParams.reason || "missing"
    property string locationPath: weatherBackend ? weatherBackend.location_file_path() : ""

    property string headline: {
        switch (reason) {
        case "notfound":   return "LOCATION NOT FOUND"
        case "network":    return "CAN'T REACH THE LOCATION SERVICE"
        case "unreadable": return "LOCATION FILE COULD NOT BE READ"
        case "empty":      return "LOCATION FILE IS EMPTY"
        default:           return "NO LOCATION SET"
        }
    }

    property string detail: {
        switch (reason) {
        case "notfound":
            return "Check the place's name in Weather's Location, or in the location file"
        case "network":
            return "Check your network connection: it is tried again every minute"
        case "unreadable":
            return "Check the location file's permissions, or type a place in Weather's Location"
        default:
            return "Type your town, or its latitude and longitude, in Weather's Location"
        }
    }
    // Select: the network asked again, or Settings' Location row, where a
    // place is typed (back from it comes back to the module, which looks
    // again).
    readonly property bool retries: reason === "network"
    property bool leaving: false
    function act() {
        if (retries)
            replaceWith("Weather.qml", {})
        else
            moduleRoot.openSettings("location")
    }
    // The network again by itself, every minute, as at start it may come up
    // after the app: the weather opens once it is in, and until then this
    // page stays as it is (or says what else is wrong, once it knows).
    Timer {
        objectName: "retryTimer"
        interval: 60 * 1000
        repeat: true
        running: setupRoot.retries
        onTriggered: weatherBackend.start()
    }
    Connections {
        target: weatherBackend
        function onLocationError(reason) { setupRoot.reason = reason }
        // Its weather is in: shown at once, a screen saver up over this page
        // put away, as the weather holds it off.
        function onDataChanged() {
            if (!setupRoot.retries || !weatherBackend.hasData || setupRoot.leaving)
                return
            setupRoot.leaving = true
            root.dismissScreenSaver()
            setupRoot.replaceWith("Weather.qml", {})
        }
    }
    // The file itself, named for the reasons that are about it.
    readonly property bool namesFile: reason !== "network"

    focus: true

    Keys.onPressed: function(event) {
        if (root.isBack(event)) {
            goBack()
            event.accepted = true
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            act()
            event.accepted = true
        }
    }

    AppBar {
        iconSource: moduleRoot.moduleIcon
        title: moduleRoot.moduleName
    }

    Column {
        anchors.centerIn: parent
        // In the middle of the pane, in a layout's frame (Main.qml's).
        anchors.horizontalCenterOffset: root.framed || root.monitorFramed === true
                                        ? root.paneX + root.paneWidth / 2 - root.sw / 2 : 0
        anchors.verticalCenterOffset: root.monitorFramed === true
                                      ? (root.paneTop + root.paneBottom) / 2 - root.sh / 2 : 0
        width: root.paneWidth
        spacing: root.sh * 0.0333333

        Text {
            textFormat: Text.PlainText
            text: setupRoot.headline
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            horizontalAlignment: Text.AlignHCenter
            width: parent.width
            wrapMode: Text.WordWrap
            font.pixelSize: root.sh * 0.05
        }

        Text {
            textFormat: Text.PlainText
            text: setupRoot.detail
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            horizontalAlignment: Text.AlignHCenter
            width: parent.width
            wrapMode: Text.WordWrap
            font.pixelSize: root.noteText
        }

        // The file's path as it is: a path is case-sensitive.
        Text {
            textFormat: Text.PlainText
            visible: setupRoot.namesFile && setupRoot.locationPath !== ""
            text: "Or write it in: " + setupRoot.locationPath
            color: root.primaryColor
            font.family: root.globalFont
            horizontalAlignment: Text.AlignHCenter
            width: parent.width
            wrapMode: Text.WrapAnywhere
            font.pixelSize: root.smallText //14
        }
    }

    HintBar {
        text: root.hintLine(["back:BACK", setupRoot.retries ? "select:TRY AGAIN" : "select:SET LOCATION"])
    }
}
