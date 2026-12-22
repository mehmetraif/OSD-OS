import QtQuick
import QtTest
import OSDOS.Testing

// Settings → System → NVIDIA Driver, views/NvidiaDriver.qml, against a
// stand-in for NvidiaDriver: what select does in each state, the steps on
// MokManager's screen with the password once the driver is approved, and the
// restart each change leads to.
StandInRoot {
    id: root
    property int backs: 0

    QtObject {
        id: nvidiaDriver
        property string state: ""
        property string next: ""
        property string password: ""
        property bool busy: false
        property string message: ""
        property var calls: []
        function setOn(on) { calls = calls.concat([on ? "on" : "off"]); next = on ? "on" : "off"; return true }
        function approve() { calls = calls.concat(["approve"]); busy = true; return true }
    }
    QtObject {
        id: appCore
        property bool autostart: true
        property int restarts: 0
        function isAutostartSession() { return autostart }
        function canRestartSystem() { return true }
        function restartSystem() { restarts++ }
    }

    Loader {
        id: loader
        anchors.fill: parent
        focus: true
    }
    Connections {
        target: loader.item
        ignoreUnknownSignals: true
        function onGoBack() { root.backs++ }
    }

    TestCase {
        name: "NvidiaDriver"
        when: windowShown

        function init() {
            nvidiaDriver.state = ""
            nvidiaDriver.next = ""
            nvidiaDriver.password = ""
            nvidiaDriver.busy = false
            nvidiaDriver.message = ""
            nvidiaDriver.calls = []
            appCore.autostart = true
            appCore.restarts = 0
            root.backs = 0
        }
        function cleanup() {
            loader.source = ""
        }
        function open(state) {
            nvidiaDriver.state = state
            loader.setSource(Qt.resolvedUrl("../../views/NvidiaDriver.qml"))
            verify(loader.item !== null, "loaded NvidiaDriver.qml")
            loader.item.forceActiveFocus()
            return loader.item
        }

        function test_whatSelectDoes_data() {
            return [
                { tag: "nvidia",      calls: ["off"] },
                { tag: "approval",    calls: ["approve"] },
                { tag: "off",         calls: ["on"] },
                { tag: "failed",      calls: ["on"] },
                { tag: "unsupported", calls: [] }
            ]
        }
        function test_whatSelectDoes(data) {
            var page = open(data.tag)
            verify(page.headline !== "")
            verify(findChild(page, "driverDetails").text !== "")
            keyClick(Qt.Key_Return)
            compare(nvidiaDriver.calls, data.calls)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        function test_approval() {
            var page = open("approval")
            var password = findChild(page, "driverPassword")
            verify(!password.visible)
            keyClick(Qt.Key_Return)
            // On its way: select does nothing more.
            keyClick(Qt.Key_Return)
            compare(nvidiaDriver.calls, ["approve"])
            nvidiaDriver.busy = false
            nvidiaDriver.password = "48213377"
            nvidiaDriver.next = "approve"
            verify(password.visible)
            verify(password.text.indexOf("48213377") >= 0)
            verify(findChild(page, "driverDetails").text.indexOf("Enroll MOK") >= 0)
            // All of it above the hint bar.
            var foot = password.mapToItem(root, 0, password.height).y
            verify(foot <= root.paneBottom, foot + " within " + root.paneBottom)
            keyClick(Qt.Key_Return)
            compare(appCore.restarts, 1)
        }

        // Run by hand, without the image's service: no restart to offer.
        function test_noRestart() {
            appCore.autostart = false
            var page = open("nvidia")
            keyClick(Qt.Key_Return)
            compare(nvidiaDriver.calls, ["off"])
            keyClick(Qt.Key_Return)
            compare(appCore.restarts, 0)
            compare(nvidiaDriver.calls, ["off"])
        }

        function test_refused() {
            var page = open("approval")
            nvidiaDriver.message = "The PC didn't take the key"
            keyClick(Qt.Key_Return)
            compare(nvidiaDriver.calls, ["approve"])
        }
    }
}
