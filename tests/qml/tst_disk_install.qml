import QtQuick
import QtTest
import OSDOS.Testing

// Settings → System → Install to Disk, views/DiskInstall.qml, against a
// stand-in for DiskInstall: the disks listed as it opens, each with its size
// and what is on it; one that can't be used says why and isn't installed to;
// two questions before anything is sent, Cancel under the cursor in both, so
// that select pressed again and again erases nothing; how far the copy is;
// and at the end the stick to take out. From the ISO the texts say the disc,
// and it is offered as OSD/OS starts (views/DiscWelcome.qml).
StandInRoot {
    id: root
    property int backs: 0
    // What views/DiscWelcome.qml was answered with.
    property var welcomed: []
    function leaveDiscWelcome(install) { welcomed = welcomed.concat([install]) }

    readonly property var pcDisks: [
        { name: "nvme0n1", id: "0123456789abcdef", model: "Example NVMe", size: 1000204886016, bus: "NVMe",
          holds: "Windows", why: "" },
        { name: "sda", id: "fedcba9876543210", model: "Small Stick", size: 4000000000, bus: "USB",
          holds: "Files", why: "Too small: OSD/OS needs 9 GB" }
    ]

    // DiskInstall as the page uses it, its calls kept in order.
    QtObject {
        id: diskInstall
        property bool live: false
        property string state: "idle"
        property var disks: []
        property string step: ""
        property int percent: 0
        property string films: "none"
        property string message: ""
        property var calls: []
        function refresh() { calls = calls.concat(["refresh"]); state = "listing" }
        function install(name, id) { calls = calls.concat(["install " + name + " " + id]); state = "running"; return true }
    }

    // The app under the image's service, whose helper can restart the PC.
    QtObject {
        id: appCore
        property var calls: []
        function isAutostartSession() { return true }
        function canRestartSystem() { return true }
        function restartSystem() { calls = calls.concat(["restart"]) }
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
        name: "DiskInstall"
        when: windowShown

        function init() {
            root.welcomed = []
            diskInstall.live = false
            diskInstall.state = "idle"
            diskInstall.disks = []
            diskInstall.step = ""
            diskInstall.percent = 0
            diskInstall.films = "none"
            diskInstall.message = ""
            diskInstall.calls = []
            appCore.calls = []
            root.backs = 0
        }
        function cleanup() {
            loader.source = ""
        }
        function open() {
            loader.setSource(Qt.resolvedUrl("../../views/DiskInstall.qml"))
            verify(loader.item !== null, "loaded DiskInstall.qml")
            loader.item.forceActiveFocus()
            return loader.item
        }
        function openListed() {
            var page = open()
            diskInstall.disks = root.pcDisks
            diskInstall.state = "ready"
            return page
        }
        function prompt(page, name) {
            var found = findChild(page, name)
            verify(found !== null, name)
            return found
        }

        function test_listsAsItOpens() {
            var page = open()
            compare(diskInstall.calls, ["refresh"])
            verify(!page.listed)
            diskInstall.disks = root.pcDisks
            diskInstall.state = "ready"
            verify(page.listed)
            compare(page.currentDisk.name, "nvme0n1")
            compare(page.sizeText(1000204886016), "1 TB")
            compare(page.sizeText(500107862016), "500 GB")
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // No disk but the stick: select looks again.
        function test_noOtherDisk() {
            open()
            diskInstall.state = "ready"
            keyClick(Qt.Key_Return)
            compare(diskInstall.calls, ["refresh", "refresh"])
        }

        // Select, again and again: Cancel is under the cursor, so nothing is
        // sent.
        function test_selectAloneErasesNothing() {
            var page = openListed()
            for (var i = 0; i < 6; i++)
                keyClick(Qt.Key_Return)
            compare(diskInstall.calls, ["refresh"])
            compare(diskInstall.state, "ready")
        }

        function test_askedTwice() {
            var page = openListed()
            var erase = prompt(page, "erasePrompt")
            var sure = prompt(page, "surePrompt")
            keyClick(Qt.Key_Return)
            verify(erase.visible)
            verify(erase.subtitleText.indexOf("Example NVMe, 1 TB") >= 0)
            verify(erase.subtitleText.indexOf("Windows") >= 0)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            verify(!erase.visible)
            verify(sure.visible)
            compare(sure.choiceIndex, 0)
            compare(diskInstall.calls, ["refresh"])
            // Back from the second: nothing, and the keys back on the list.
            keyClick(Qt.Key_Escape)
            verify(!sure.visible)
            compare(diskInstall.calls, ["refresh"])
            compare(root.backs, 0)
            keyClick(Qt.Key_Return)
            verify(erase.visible)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(diskInstall.calls, ["refresh", "install nvme0n1 0123456789abcdef"])
            compare(diskInstall.state, "running")
        }

        // The disk the question was asked about, whatever the list says by
        // the time it is answered.
        function test_installsTheOneAsked() {
            var page = openListed()
            keyClick(Qt.Key_Return)
            diskInstall.disks = [root.pcDisks[1], root.pcDisks[0]]
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(diskInstall.calls, ["refresh", "install nvme0n1 0123456789abcdef"])
        }

        function test_oneThatCantBeUsed() {
            var page = openListed()
            keyClick(Qt.Key_Down)
            compare(page.currentDisk.name, "sda")
            verify(!page.canInstall)
            keyClick(Qt.Key_Return)
            verify(!prompt(page, "erasePrompt").visible)
            compare(diskInstall.calls, ["refresh"])
        }

        // Opened on one that runs: shown as it is, not listed again, and left
        // with back.
        function test_running() {
            diskInstall.state = "running"
            diskInstall.step = "Copying OSD/OS and its settings"
            diskInstall.percent = 50
            var page = open()
            compare(diskInstall.calls, [])
            var fill = findChild(page, "progressFill")
            verify(fill !== null)
            fuzzyCompare(fill.width / (fill.parent.width - 4 * root.px), 0.5, 0.01)
            keyClick(Qt.Key_Return)
            compare(diskInstall.calls, [])
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        function test_done() {
            diskInstall.state = "running"
            var page = open()
            diskInstall.films = "left"
            diskInstall.state = "done"
            var done = prompt(page, "donePrompt")
            verify(done.visible)
            verify(done.subtitleText.indexOf("stick") >= 0)
            verify(done.subtitleText.indexOf("films") >= 0)
            compare(done.choices.map(function(c) { return c.action }), ["quit", "restart", "later"])
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(appCore.calls, ["restart"])
            compare(root.backs, 0)
            // Opened again: asked again, and back leaves.
            loader.source = ""
            page = open()
            verify(prompt(page, "donePrompt").visible)
            compare(diskInstall.calls, [])
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        function test_doneFromTheDisc() {
            diskInstall.live = true
            diskInstall.state = "running"
            var page = open()
            diskInstall.state = "done"
            var done = prompt(page, "donePrompt")
            verify(done.subtitleText.indexOf("disc can stay in") >= 0)
            verify(done.subtitleText.indexOf("stick") < 0)
            compare(done.choices.map(function(c) { return c.action }), ["restart", "quit", "later"])
            keyClick(Qt.Key_Return)
            compare(appCore.calls, ["restart"])
        }

        // Asked as OSD/OS starts from the ISO: Install to Disk under the
        // cursor (its own questions come before anything is erased), Try It
        // First below it and on back.
        function test_discWelcome_data() {
            return [ { tag: "install", keys: [Qt.Key_Return],              said: true },
                     { tag: "try",     keys: [Qt.Key_Down, Qt.Key_Return], said: false },
                     { tag: "back",    keys: [Qt.Key_Escape],              said: false } ]
        }
        function test_discWelcome(data) {
            loader.setSource(Qt.resolvedUrl("../../views/DiscWelcome.qml"))
            loader.item.forceActiveFocus()
            var question = prompt(loader.item, "discQuestion")
            verify(question.visible)
            compare(question.choices.map(function(c) { return c.label }), ["Install to Disk", "Try It First"])
            data.keys.forEach(function(key) { keyClick(key) })
            compare(root.welcomed, [data.said])
        }

        function test_failed() {
            diskInstall.state = "running"
            var page = open()
            diskInstall.message = "The disk is full"
            diskInstall.state = "failed"
            compare(diskInstall.calls, [])
            keyClick(Qt.Key_Return)
            compare(diskInstall.calls, ["refresh"])
        }
    }
}
