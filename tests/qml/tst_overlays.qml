import QtQuick
import QtTest
import Components
import OSDOS.Testing
import "../../views/Components/Hover.js" as Hover

// What comes over a view, each on its own: the on-screen keyboard
// (views/Components/OnScreenKeyboard.qml), whose keys stay the keys they are
// as SHIFT and SHOW change what they say, whose line keeps its end in view
// however long it is, and which Backspace leaves once nothing is typed; and
// the choice window (views/Components/ChoiceOverlay.qml). Neither draws
// anything before it first shows. And the screen saver
// (views/Components/ScreenSaver.qml) over a view and a notice, laid out as
// Main.qml lays them: the keys its own while it is up, and back to whoever
// has them under it as it goes. And the loading screen's letters, bleeding
// in the colours' second ink. And what moves on a page (a help line's
// ticker, a selected line's scroll) standing still under a question or the
// keyboard laid over it.
StandInRoot {
    id: root

    Loader {
        id: loader
        anchors.fill: parent
        focus: true
    }

    // The screen saver as Main.qml has it: over the views' loader, whose
    // view has a question it asks by itself (the update's, as its download
    // ends), and over a notice that takes the keys as it comes (OSD/OS
    // Setup's, at startup).
    property bool saverUp: false
    property int viewKeys: 0
    property int noticeKeys: 0
    property int quits: 0
    Loader {
        id: viewLoader
        anchors.fill: parent
        active: false
        // As Main.qml's moduleLoader gives a view the keys.
        onLoaded: item.forceActiveFocus()
        sourceComponent: FocusScope {
            property alias content: content
            property alias question: question
            Item {
                id: content
                anchors.fill: parent
                focus: true
                Keys.onPressed: function(event) { root.viewKeys++; event.accepted = true }
            }
            ChoiceOverlay {
                id: question
                anchors.fill: parent
                promptText: "Install update?"
                choices: [{ label: "Apply", action: "apply" }, { label: "Discard", action: "discard" }]
                onClosed: content.forceActiveFocus()
            }
        }
    }
    Loader {
        id: noticeLoader
        anchors.fill: parent
        z: 9400
        active: false
        sourceComponent: FocusScope {
            Keys.onPressed: function(event) { root.noticeKeys++; event.accepted = true }
        }
        onLoaded: item.forceActiveFocus()
    }
    ScreenSaver {
        id: saver
        anchors.fill: parent
        z: 9999
        shown: root.saverUp
        keysTo: [noticeLoader.item, viewLoader]
        onWoken: root.saverUp = false
        onQuitAsked: root.quits++
    }

    // A question on its own, as a host that keeps its keys draws it.
    Component {
        id: question
        PromptScreen {
            title: "Keep this display output?"
            message: "HDMI 720p"
            choices: ["Keep", "Switch Back"]
        }
    }

    // A page with what moves on it: its title bar, a selected line too long
    // for its room in the list, and a help line too long for its box; and
    // a question and the on-screen keyboard to lay over it.
    Component {
        id: movingPage
        FocusScope {
            width: root.width
            height: root.height
            property alias bar: bar
            property alias line: line
            property alias help: help
            property alias question: question
            property alias keyboard: keyboard
            property alias corner: corner
            AppBar {
                id: bar
                title: "Settings"
            }
            // The screen's top left corner, outside a monitor layout's
            // inside.
            Item {
                id: corner
                width: root.px
                height: root.px
            }
            ScrolledText {
                id: line
                x: root.paneX
                y: root.listY
                width: root.paneWidth / 4
                height: root.menuRowHeight
                on: true
                text: "A name far too long for the room it has"
                font.pixelSize: root.sh * 0.05 //24
            }
            HelpLine {
                id: help
                text: "A description far too long for the box under the list, which scrolls through it like a ticker"
            }
            ChoiceOverlay {
                id: question
                anchors.fill: parent
                promptText: "Really quit?"
                choices: [{ label: "Quit", action: "quit" }, { label: "Cancel", action: "cancel" }]
            }
            OnScreenKeyboard {
                id: keyboard
                anchors.fill: parent
                visible: false
            }
        }
    }

    SignalSpy {
        id: canceledSpy
        signalName: "canceled"
    }
    SignalSpy {
        id: activatedSpy
        signalName: "activated"
    }
    SignalSpy {
        id: closedSpy
        signalName: "closed"
    }

    // How many items an item holds, all the way down.
    function itemsIn(item) {
        var count = 0
        for (var i = 0; i < item.children.length; i++)
            count += 1 + itemsIn(item.children[i])
        return count
    }
    // The PromptScreen an item holds, or null.
    function promptIn(item) {
        for (var i = 0; i < item.children.length; i++) {
            var kid = item.children[i]
            if (kid.maxChoices !== undefined && typeof kid.hoverRow === "function")
                return kid
            var deeper = promptIn(kid)
            if (deeper)
                return deeper
        }
        return null
    }

    TestCase {
        name: "OnScreenKeyboard"
        when: windowShown

        function cleanup() {
            loader.source = ""
        }

        // The keyboard on its own, as a view carries it.
        function keyboardWith(properties) {
            loader.setSource(Qt.resolvedUrl("../../views/Components/OnScreenKeyboard.qml"), properties)
            verify(loader.item !== null, "loaded OnScreenKeyboard.qml")
            return loader.item
        }
        // Every key drawn, row by row.
        function keysOf(keyboard) {
            var keys = []
            for (var r = 0; r < keyboard.rows.length; r++) {
                keys.push([])
                for (var c = 0; c < keyboard.rows[r].length; c++)
                    keys[r].push(keyboard.keyItem(r, c))
            }
            return keys
        }
        // What the key at a row and column says.
        function saidBy(keyboard, r, c) {
            var key = keyboard.keyItem(r, c)
            for (var i = 0; key && i < key.children.length; i++) {
                if (key.children[i].text !== undefined)
                    return key.children[i].text
            }
            return null
        }
        function sameKeys(keyboard, keys) {
            for (var r = 0; r < keys.length; r++) {
                for (var c = 0; c < keys[r].length; c++) {
                    if (keys[r][c] === null || keyboard.keyItem(r, c) !== keys[r][c])
                        return false
                }
            }
            return true
        }

        // The hint bar: all four arrows move, and select's word is what it
        // does on the key in the box, nothing on OK with nothing typed; in a
        // keyboard's names and a pad's.
        function hintOf(item) {
            if (typeof item.text === "string" && item.text.indexOf(":CANCEL") >= 0)
                return item.text
            for (var i = 0; i < item.children.length; i++) {
                var found = hintOf(item.children[i])
                if (found !== "")
                    return found
            }
            return ""
        }
        // Everything under the title bar covered; with Settings' Title Bar
        // off, everything: the line and the keys where they were.
        function test_groundUnderTheTitleBar() {
            var keyboard = keyboardWith({ title: "Search" })
            var ground = null, line = null
            keyboard.open("")
            var layer = keyboard.keyItem(0, 0)
            while (layer.parent.parent !== null && layer.parent.height !== keyboard.height)
                layer = layer.parent
            layer = layer.parent
            for (var i = 0; i < layer.children.length; i++) {
                if (layer.children[i].inLayout !== undefined)
                    ground = layer.children[i]
            }
            verify(ground !== null)
            var key = keyboard.keyItem(0, 0).mapToItem(root, 0, 0).y
            fuzzyCompare(ground.y, root.sh * 0.1916667, 0.01)
            root.titleBar = false
            compare(ground.y, 0)
            compare(ground.height, keyboard.height)
            compare(keyboard.keyItem(0, 0).mapToItem(root, 0, 0).y, key)
            root.titleBar = true
        }
        function test_hint_data() {
            return [{ tag: "keyboard", hints: root.keyboardHints },
                    { tag: "pad", hints: Object.assign({}, root.keyboardHints, { back: "[B]", select: "[A]" }) }]
        }
        function test_hint(data) {
            root.hints = data.hints
            var h = data.hints
            var lead = h.back + ":CANCEL " + h.arrows + ":MOVE"
            var keyboard = keyboardWith({ caseSensitive: true, masked: true })
            keyboard.open("")
            compare(hintOf(keyboard), lead + " " + h.select + ":TYPE")
            var last = keyboard.rows.length - 1
            var said = { 0: "SHIFT", 1: "TYPE", 2: "DELETE", 3: "SHOW" }
            for (var c = 0; c < 4; c++) {
                keyboard.moveTo(last, c)
                compare(hintOf(keyboard), lead + " " + h.select + ":" + said[c])
            }
            // OK with nothing typed does nothing; with a letter, it is OK.
            keyboard.moveTo(last, keyboard.okCol)
            compare(hintOf(keyboard), lead)
            keyClick("x")
            keyboard.moveTo(last, keyboard.okCol)
            compare(hintOf(keyboard), lead + " " + h.select + ":OK")
            root.hints = root.keyboardHints
        }

        // SHIFT changes what the keys say, the letters and the second row of
        // signs, and SHOW its own key: every key stays the item it was, none
        // made again, and the box where it was.
        function test_shiftKeepsTheKeys() {
            var keyboard = keyboardWith({ caseSensitive: true, masked: true })
            keyboard.open("")
            var last = keyboard.rows.length - 1
            var keys = keysOf(keyboard)
            compare(saidBy(keyboard, 0, 0), "a")
            compare(saidBy(keyboard, 5, 2), ",")
            keyboard.moveTo(last, 0)
            compare(saidBy(keyboard, last, 0), "SHIFT")
            keyClick(Qt.Key_Return)
            verify(keyboard.shifted)
            compare(saidBy(keyboard, 0, 0), "A")
            compare(saidBy(keyboard, 5, 2), "^")
            verify(sameKeys(keyboard, keys), "the same keys after SHIFT")
            compare(keyboard.row, last)
            compare(keyboard.col, 0)
            keyClick(Qt.Key_Return)
            verify(!keyboard.shifted)
            compare(saidBy(keyboard, 0, 0), "a")
            verify(sameKeys(keyboard, keys), "the same keys after SHIFT again")
            // SHOW becomes HIDE on its own key.
            keyboard.moveTo(last, 3)
            compare(saidBy(keyboard, last, 3), "SHOW")
            keyClick(Qt.Key_Return)
            verify(keyboard.revealed)
            compare(saidBy(keyboard, last, 3), "HIDE")
            verify(sameKeys(keyboard, keys), "the same keys after SHOW")
            compare(keyboard.row, last)
            compare(keyboard.col, 3)
            // A key still types what it says.
            keyboard.moveTo(1, 0)
            keyClick(Qt.Key_Return)
            compare(keyboard.text, "k")
        }

        // Nothing of it is made with its view: the line and the keys come
        // as it first shows, are kept once it is closed, and are the same
        // ones when it opens again. One a view shows from the start (the
        // Arcade screen's Search, as its first filter) has them at once.
        function test_madeAsItFirstShows() {
            var keyboard = keyboardWith({ caseSensitive: true })
            verify(!keyboard.visible)
            // The loader that will hold them, and no more.
            compare(root.itemsIn(keyboard), 1)
            compare(keyboard.keyItem(0, 0), null)
            keyboard.open("")
            verify(root.itemsIn(keyboard) > 100)
            var keys = keysOf(keyboard)
            compare(saidBy(keyboard, 0, 0), "a")
            keyClick(Qt.Key_Escape)
            verify(!keyboard.visible)
            verify(sameKeys(keyboard, keys), "kept once closed")
            keyboard.open("abc")
            verify(sameKeys(keyboard, keys), "the same keys opened again")
            compare(lineOf(keyboard, "abc").text.text, "abc")

            var shown = keyboardWith({ inline: true, visible: true })
            verify(shown.keyItem(0, 0) !== null)
        }

        // The line typed as it is drawn (the stars of a hidden one): its
        // Text, in a row with the block after it, in the box that clips it.
        function lineOf(keyboard, shown) {
            var found = null
            var walk = function(item) {
                if (item.text === shown && item.elide !== undefined)
                    found = item
                for (var i = 0; i < item.children.length && !found; i++)
                    walk(item.children[i])
            }
            walk(keyboard)
            verify(found !== null, "the line typed, " + shown)
            var box = found.parent.parent
            verify(box.clip)
            return { text: found, block: found.parent.children[1], box: box }
        }
        function type(text) {
            for (var i = 0; i < text.length; i++)
                keyClick(text.charAt(i))
        }

        // A short line starts at the box's left edge. One longer than the
        // box (a password, 64 characters; an address) keeps its end in view,
        // at the box's right edge with room for the block after it, its
        // start running out at the left; deleted back to a short one, it
        // starts at the left edge again. A hidden line's stars the same.
        function test_longLineKeepsItsEnd_data() {
            return [{ tag: "as typed", masked: false }, { tag: "hidden", masked: true }]
        }
        function test_longLineKeepsItsEnd(data) {
            var keyboard = keyboardWith({ caseSensitive: true, masked: data.masked, maxLength: 64 })
            keyboard.open("")
            var shown = function() { return data.masked ? "*".repeat(keyboard.text.length) : keyboard.text }
            var margin = root.sw * 0.0125
            type("ab")
            var line = lineOf(keyboard, shown())
            compare(line.text.mapToItem(line.box, 0, 0).x, margin)
            type("cdefghijklmnopqrstuvwxyz0123456789abcdefghijklmnopqrstuvwxyz01")
            compare(keyboard.text.length, 64)
            line = lineOf(keyboard, shown())
            verify(line.text.width > line.box.width, "a line longer than its box")
            // Its end a block's width short of the box's right edge, for the
            // block that comes and goes after it.
            verify(line.block.width > 0)
            fuzzyCompare(line.text.mapToItem(line.box, line.text.width, 0).x,
                         line.box.width - margin - line.block.width, 0.01)
            verify(line.text.mapToItem(line.box, 0, 0).x < 0)
            for (var i = 0; i < 60; i++)
                keyClick(Qt.Key_Backspace)
            compare(keyboard.text, "abcd")
            line = lineOf(keyboard, shown())
            compare(line.text.mapToItem(line.box, 0, 0).x, margin)
        }

        // Backspace deletes a letter while there is one, and leaves the
        // keyboard up; with none typed it is back: the keyboard closes,
        // canceled. Held, it deletes and no more, so a line deleted by
        // holding it stays up. Delete only ever deletes.
        function test_backspaceIsBackOnceNothingIsTyped() {
            var keyboard = keyboardWith({})
            canceledSpy.target = keyboard
            canceledSpy.clear()
            keyboard.open("AB")
            keyClick(Qt.Key_Backspace)
            compare(keyboard.text, "A")
            keyClick(Qt.Key_Backspace)
            compare(keyboard.text, "")
            verify(keyboard.visible)
            keyClick(Qt.Key_Delete)
            verify(keyboard.visible)
            // A held key's repeat, as Keys.onPressed hands it on.
            keyboard.backspace(true)
            verify(keyboard.visible)
            compare(canceledSpy.count, 0)
            keyClick(Qt.Key_Backspace)
            verify(!keyboard.visible)
            verify(!keyboard.activeFocus)
            compare(canceledSpy.count, 1)
            // Esc, as the hint bar says, with something typed too.
            keyboard.open("AB")
            keyClick(Qt.Key_Escape)
            verify(!keyboard.visible)
            compare(canceledSpy.count, 2)
        }

        // A key typed with AltGr, which Windows sends as Ctrl+Alt, types its
        // character; Ctrl alone goes on to Main.qml (Ctrl+Q).
        function test_altGrTypes() {
            var keyboard = keyboardWith({ caseSensitive: true })
            keyboard.open("")
            keyClick("@", Qt.ControlModifier | Qt.AltModifier)
            compare(keyboard.text, "@")
            keyClick("q", Qt.ControlModifier)
            compare(keyboard.text, "@")
            keyboard.close()
        }

        // In another view's window (the Arcade screen's Search), back is the
        // view's to act on: Backspace with nothing typed says so and leaves
        // the keys up, as Esc does.
        function test_backspaceInAnotherViewsWindow() {
            var keyboard = keyboardWith({ inline: true, allowEmpty: true, visible: true })
            canceledSpy.target = keyboard
            canceledSpy.clear()
            keyboard.forceActiveFocus()
            keyClick(Qt.Key_A)
            keyClick(Qt.Key_Backspace)
            compare(keyboard.text, "")
            compare(canceledSpy.count, 0)
            keyClick(Qt.Key_Backspace)
            compare(canceledSpy.count, 1)
            verify(keyboard.visible)
        }
    }

    TestCase {
        name: "ChoiceOverlay"
        when: windowShown

        function cleanup() {
            loader.source = ""
            root.framed = false
            root.setFrame([], 0, false, false)
            root.menuLayout = "Standard"
        }

        // The list of answers a PromptScreen draws.
        function answersOf(prompt) {
            var answers = null
            var find = function(item) {
                if (typeof item.keep === "function" && typeof item.itemAtIndex === "function")
                    answers = item
                for (var i = 0; i < item.children.length && !answers; i++)
                    find(item.children[i])
            }
            find(prompt)
            return answers
        }

        // Its window (PromptScreen) is not made with its view: it comes as
        // the question is first asked, with all its answers there at once,
        // takes the keys as ever, stays once closed, and is the same window
        // when the question is asked again.
        function test_madeAsItFirstShows() {
            loader.setSource(Qt.resolvedUrl("../../views/Components/ChoiceOverlay.qml"),
                             { promptText: "Install update?", subtitleText: "v2.0",
                               choices: [{ label: "Apply", action: "apply" }, { label: "Discard", action: "discard" }] })
            var overlay = loader.item
            verify(overlay !== null, "loaded ChoiceOverlay.qml")
            activatedSpy.target = overlay
            activatedSpy.clear()
            closedSpy.target = overlay
            closedSpy.clear()
            canceledSpy.target = overlay
            canceledSpy.clear()
            verify(!overlay.visible)
            compare(root.promptIn(overlay), null)
            // The loader that will hold it, and no more.
            compare(root.itemsIn(overlay), 1)

            overlay.open()
            var prompt = root.promptIn(overlay)
            verify(prompt !== null)
            verify(prompt.visible)
            compare(prompt.title, "Install update?")
            compare(prompt.message, "v2.0")
            compare(prompt.width, root.width)
            compare(prompt.height, root.height)
            // Both answers drawn already, the cursor's the first.
            var answers = answersOf(prompt)
            verify(answers !== null)
            verify(answers.itemAtIndex(0) !== null && answers.itemAtIndex(1) !== null)
            verify(answers.itemAtIndex(0).current)
            keyClick(Qt.Key_Down)
            compare(prompt.currentIndex, 1)
            verify(answers.itemAtIndex(1).current)
            keyClick(Qt.Key_Return)
            compare(activatedSpy.count, 1)
            compare(activatedSpy.signalArguments[0][0], "discard")
            compare(closedSpy.count, 1)
            compare(canceledSpy.count, 0)
            verify(!overlay.visible)
            compare(root.promptIn(overlay), prompt)

            // Asked again, with other answers: the same window, on the first,
            // ▲ ▼ round both ends; back closes it, canceled.
            overlay.choices = [{ label: "Yes", action: "yes" }, { label: "No", action: "no" },
                               { label: "Later", action: "later" }]
            overlay.open()
            compare(root.promptIn(overlay), prompt)
            compare(prompt.choices.length, 3)
            compare(prompt.currentIndex, 0)
            keyClick(Qt.Key_Up)
            compare(prompt.currentIndex, 2)
            keyClick(Qt.Key_Down)
            compare(prompt.currentIndex, 0)
            keyClick(Qt.Key_Escape)
            compare(closedSpy.count, 2)
            compare(canceledSpy.count, 1)
            compare(activatedSpy.count, 1)
        }

        // The frame's column of icons a PromptScreen draws again in
        // Camcorder's frame (an IconColumn), or null.
        function columnOf(prompt) {
            var column = null
            var find = function(item) {
                if (typeof item.active === "boolean" && item.count !== undefined && item.model !== undefined)
                    column = item
                for (var i = 0; i < item.children.length && !column; i++)
                    find(item.children[i])
            }
            find(prompt)
            return column
        }
        // The mouse on an item, at its middle unless told where, as
        // Main.qml's followPointer() has it.
        function hover(item, x, y) {
            var p = item.mapToItem(root, x === undefined ? item.width / 2 : x, y === undefined ? item.height / 2 : y)
            Hover.follow(root, root.Window.activeFocusItem, p.x, p.y)
        }

        // The mouse moves the cursor to the answer it is over, and nowhere
        // from anything else: in Camcorder's frame the window draws the
        // frame's column again beside its answers, and the mouse over an
        // icon there leaves the cursor on its answer (the first may be Power
        // Off, and a click is select). In Standard there is no column.
        function test_mouseOverTheFramesColumn_data() {
            return [{ tag: "Standard", layout: "Standard", framed: false },
                    { tag: "Camcorder", layout: "Camcorder", framed: true }]
        }
        function test_mouseOverTheFramesColumn(data) {
            root.menuLayout = data.layout
            root.setFrame([{ icon: "tv" }, { icon: "gear" }, { icon: "eject" }], 2, false, false)
            root.framed = data.framed
            loader.setSource(Qt.resolvedUrl("../../views/Components/ChoiceOverlay.qml"),
                             { promptText: "Quit OSD/OS?",
                               choices: [{ label: "Power Off", action: "poweroff" }, { label: "Restart", action: "restart" },
                                         { label: "Cancel", action: "cancel" }] })
            var overlay = loader.item
            verify(overlay !== null, "loaded ChoiceOverlay.qml")
            overlay.open()
            var prompt = root.promptIn(overlay)
            var answers = answersOf(prompt)
            keyClick(Qt.Key_Up)
            compare(overlay.choiceIndex, 2)
            var column = columnOf(prompt)
            compare(column !== null, data.framed)
            if (column) {
                compare(column.count, 3)
                // Each icon in turn, the first first.
                for (var i = 0; i < 3; i++) {
                    hover(column, column.width / 2, (i + 0.5) * root.menuRowHeight)
                    compare(overlay.choiceIndex, 2, "the cursor left on its answer, the mouse on icon " + i)
                }
                // The answers beside the column, in the pane.
                verify(answers.mapToItem(root, 0, 0).x >= column.mapToItem(root, column.width, 0).x)
            }
            // An answer: the cursor's.
            hover(answers.itemAtIndex(0))
            compare(overlay.choiceIndex, 0)
            hover(answers.itemAtIndex(1))
            compare(overlay.choiceIndex, 1)
            // The title bar, and the room under the answers: nowhere.
            hover(prompt, prompt.width / 2, root.sh * 0.15)
            hover(prompt, prompt.width / 2, root.sh * 0.8)
            compare(overlay.choiceIndex, 1)
        }

        // A choice that says what it means ({ description }: Host LAN Game's
        // advice) has its lines under the answers while the cursor is on it,
        // in every Menu Layout, in the pane where the layout has one; the
        // room is kept on the other answers, so none of them moves as the
        // cursor does, and with no choice that says anything there is none.
        function test_choiceNote_data() {
            return [{ tag: "Standard", layout: "Standard", framed: false },
                    { tag: "Camcorder", layout: "Camcorder", framed: true },
                    { tag: "Studio Monitor", layout: "Studio Monitor", framed: false },
                    { tag: "Broadcast", layout: "Broadcast", framed: false },
                    { tag: "Flat Panel", layout: "Flat Panel", framed: false }]
        }
        function test_choiceNote(data) {
            root.menuLayout = data.layout
            root.setFrame([{ icon: "tv" }, { icon: "gear" }], 0, false, false)
            root.framed = data.framed
            var note = "Wi-Fi is on 2.4 GHz with Bluetooth pads: use 5 GHz or a cable\nThe fastest machine on a cable should host"
            loader.setSource(Qt.resolvedUrl("../../views/Components/ChoiceOverlay.qml"),
                             { promptText: "Pac-Man", subtitleText: "pacman",
                               choices: [{ label: "Play", action: "play", starts: true },
                                         { label: "Host LAN Game", action: "hostLan", starts: true, description: note },
                                         { divider: true },
                                         { label: "Add to Favorites", action: "favorite" }] })
            var overlay = loader.item
            overlay.open()
            var prompt = root.promptIn(overlay)
            var line = findChild(prompt, "choiceNote")
            verify(line !== null)
            var answers = answersOf(prompt)
            verify(line.visible)
            compare(line.text, "")
            var top = answers.mapToItem(root, 0, 0).y
            var lineTop = line.mapToItem(root, 0, 0).y
            keyClick(Qt.Key_Down)
            compare(overlay.choiceIndex, 1)
            compare(line.text, note)
            compare(answers.mapToItem(root, 0, 0).y, top)
            compare(line.mapToItem(root, 0, 0).y, lineTop)
            // Under the answers, across them, over the foot.
            verify(lineTop >= top + answers.height)
            compare(line.mapToItem(root, 0, 0).x, answers.mapToItem(root, 0, 0).x)
            compare(line.width, answers.width)
            if (prompt.paned)
                compare(line.mapToItem(root, 0, 0).x, root.paneX)
            verify(lineTop + line.height <= root.height - root.helpLineMargin, "above the foot")
            compare(line.font.capitalization, data.layout === "Flat Panel" ? Font.MixedCase : Font.AllUppercase)
            keyClick(Qt.Key_Down)
            compare(overlay.choiceIndex, 3)
            compare(line.text, "")
            keyClick(Qt.Key_Escape)

            overlay.choices = [{ label: "Play", action: "play" }, { label: "Game Details", action: "details" }]
            overlay.open()
            verify(!line.visible)
        }

        // A question asked over the whole screen whatever the layout
        // (`inLayout` off: a new display output's, before the menus): in
        // Camcorder's frame it draws no column and lies across the window,
        // not in the pane, as in Standard and in a monitor layout. One
        // asked in the layout has Camcorder's column beside it, and lies in
        // the pane.
        function test_askedOverTheWholeScreen_data() {
            return [{ tag: "Standard", layout: "Standard", framed: false },
                    { tag: "Camcorder", layout: "Camcorder", framed: true },
                    { tag: "Broadcast", layout: "Broadcast", framed: false }]
        }
        function test_askedOverTheWholeScreen(data) {
            root.menuLayout = data.layout
            root.setFrame([{ icon: "tv" }, { icon: "gear" }], 0, false, false)
            root.framed = data.framed
            var whole = createTemporaryObject(question, root, { inLayout: false })
            verify(whole !== null)
            verify(!whole.paned)
            compare(columnOf(whole), null)
            var answers = answersOf(whole)
            compare(answers.mapToItem(root, 0, 0).x, root.contentBox.x)
            compare(answers.width, root.contentBox.width)
            whole.visible = false

            var inIt = createTemporaryObject(question, root)
            verify(inIt !== null)
            compare(inIt.paned, data.layout !== "Standard")
            compare(columnOf(inIt) !== null, data.framed)
            answers = answersOf(inIt)
            compare(answers.mapToItem(root, 0, 0).x, root.paneX)
            compare(answers.width, root.paneWidth)
            if (data.layout !== "Standard")
                verify(root.paneX > root.contentBox.x)
        }

        // The card writer (views/Components/NfcCardWriter.qml) asks in the
        // window every question has, in the layout: each phase's words in
        // its title bar, the title the card is for under it, the answers
        // while there is one to choose, the keys in its hint bar; beside
        // Camcorder's column, in the pane. The mouse moves its cursor.
        function test_cardWriterWindow_data() {
            return [{ tag: "Standard", layout: "Standard", framed: false },
                    { tag: "Camcorder", layout: "Camcorder", framed: true }]
        }
        function test_cardWriterWindow(data) {
            root.menuLayout = data.layout
            root.setFrame([{ icon: "tv" }, { icon: "gear" }], 0, false, false)
            root.framed = data.framed
            var held = createTemporaryObject(cardWriter, root)
            verify(held !== null)
            var writer = held.writer
            writer.offerShuffle = true
            writer.open()
            var prompt = root.promptIn(writer)
            verify(prompt !== null)
            compare(prompt.title, "Tap a card for...")
            compare(prompt.kind, "notice")
            compare(prompt.message, "<b>The Film</b>")
            compare(prompt.choices.length, 0)
            compare(prompt.hint, "[ESC]:CANCEL")
            compare(columnOf(prompt) !== null, data.framed)
            compare(prompt.paned, data.framed)
            // Nothing to choose until a card comes.
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(writer.phase, "armed")

            held.reader.cardCaptured("04AABBCC", "An Older Film")
            compare(writer.phase, "choose")
            compare(prompt.title, "Write card for...")
            compare(prompt.kind, "question")
            compare(prompt.choices.map(function(c) { return c.label }),
                    ["Write card (Sequential Episodes)", "Write card (Shuffle Episodes)", "Cancel"])
            compare(prompt.hint, "[ESC]:CANCEL [▲▼]:NAVIGATE [ENTER]:SELECT")
            var answers = answersOf(prompt)
            compare(answers.mapToItem(root, 0, 0).x, data.framed ? root.paneX : root.contentBox.x)
            keyClick(Qt.Key_Up)
            compare(prompt.currentIndex, 2)
            hover(answers.itemAtIndex(1))
            compare(writer.choiceIndex, 1)
            keyClick(Qt.Key_Return)
            compare(writer.phase, "replace")
            compare(prompt.title, "This card plays \"An Older Film\". Change to...")
            compare(prompt.choices.map(function(c) { return c.label }), ["Cancel", "Change Card"])
            compare(prompt.currentIndex, 0)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(writer.phase, "done")
            compare(prompt.title, "Card written for...")
            compare(prompt.kind, "notice")
            compare(prompt.choices.length, 0)
            compare(prompt.hint, "[ENTER]:DONE")
            keyClick(Qt.Key_Return)
            verify(!writer.visible)
        }

        // A line between groups (Add to Playlist's, between the playlists
        // and the NEW rows) costs no answer: with three playlists all five
        // answers are in the window, and no ▼; a longer list scrolls with
        // ▲ ▼, never more than five answers whole in the window and nothing
        // of another cut at its edges, the cursor's always among them,
        // down and back up past the line (a game's options). In every Menu
        // Layout.
        function test_dividerCostsNoAnswer_data() {
            return [{ tag: "Standard", layout: "Standard", framed: false },
                    { tag: "Camcorder", layout: "Camcorder", framed: true },
                    { tag: "Studio Monitor", layout: "Studio Monitor", framed: false },
                    { tag: "Broadcast", layout: "Broadcast", framed: false },
                    { tag: "Flat Panel", layout: "Flat Panel", framed: false }]
        }
        function test_dividerCostsNoAnswer(data) {
            root.menuLayout = data.layout
            root.setFrame([{ icon: "tv" }, { icon: "gear" }], 0, false, false)
            root.framed = data.framed
            var listOf = function(names) {
                return names.map(function(n) { return { label: n, action: "add" } })
                            .concat([{ divider: true, label: "", action: "" },
                                     { label: "New Online Playlist", action: "new" },
                                     { label: "New Offline Playlist", action: "new" }])
            }
            loader.setSource(Qt.resolvedUrl("../../views/Components/ChoiceOverlay.qml"),
                             { promptText: "Add to playlist?", subtitleText: "A Film",
                               choices: listOf(["Martial Arts Night", "Anime Night", "Sunday Matinee"]) })
            var overlay = loader.item
            overlay.open()
            var prompt = root.promptIn(overlay)
            var answers = answersOf(prompt)
            var window = answers.parent
            var box = window.parent
            var marks = null
            for (var k = 0; k < box.children.length; k++) {
                if (box.children[k].moreBelow !== undefined)
                    marks = box.children[k]
            }
            verify(marks !== null)
            // The answers wholly in the window, and whether any line is cut
            // at its edges.
            var shown = function() {
                var whole = []
                var cut = false
                for (var i = 0; i < overlay.choices.length; i++) {
                    var line = answers.itemAtIndex(i)
                    if (!line || !line.visible)
                        continue
                    var y = line.mapToItem(window, 0, 0).y
                    var inside = y >= -0.5 && y + line.height <= window.height + 0.5
                    var outside = y + line.height <= 0.5 || y >= window.height - 0.5
                    if (inside && !overlay.choices[i].divider)
                        whole.push(overlay.choices[i].label)
                    else if (!inside && !outside)
                        cut = true
                }
                return { whole: whole, cut: cut }
            }
            var three = shown()
            compare(three.whole, ["Martial Arts Night", "Anime Night", "Sunday Matinee",
                                  "New Online Playlist", "New Offline Playlist"])
            verify(!three.cut)
            verify(!marks.moreBelow && !marks.moreAbove)
            // The window over the answers' room in the middle.
            verify(box.mapToItem(root, 0, box.height).y <= root.height - root.helpLineMargin, "above the foot")
            keyClick(Qt.Key_Escape)

            overlay.choices = listOf(["One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight"])
            overlay.open()
            var first = shown()
            compare(first.whole, ["One", "Two", "Three", "Four", "Five"])
            verify(!first.cut)
            verify(marks.moreBelow && !marks.moreAbove)
            for (var step = 0; step < 9; step++) {
                keyClick(Qt.Key_Down)
                var now = shown()
                verify(now.whole.length <= 5, now.whole.join(", "))
                verify(now.whole.length >= 4, now.whole.join(", "))
                verify(!now.cut, "a line cut at " + overlay.choiceIndex)
                verify(now.whole.indexOf(overlay.choices[overlay.choiceIndex].label) >= 0,
                       overlay.choices[overlay.choiceIndex].label + " in " + now.whole.join(", "))
            }
            compare(overlay.choiceIndex, 10)
            compare(shown().whole, ["Six", "Seven", "Eight", "New Online Playlist", "New Offline Playlist"])
            verify(marks.moreAbove && !marks.moreBelow)
            // Round the ends, and back.
            keyClick(Qt.Key_Down)
            compare(overlay.choiceIndex, 0)
            compare(shown().whole, first.whole)
            verify(!shown().cut)
            keyClick(Qt.Key_Up)
            compare(overlay.choiceIndex, 10)
            compare(shown().whole, ["Six", "Seven", "Eight", "New Online Playlist", "New Offline Playlist"])
            verify(!shown().cut)
            keyClick(Qt.Key_Escape)

            // A game's options: those that start it first, the line under
            // them, the rest; from the foot back up, past the line.
            var game = [{ label: "Play", action: "play", starts: true },
                        { label: "Host Online Game", action: "host", starts: true },
                        { divider: true, label: "", action: "" }]
            var rest = ["Game Details", "Add to Favorites", "Play at Startup", "Vertical Games",
                        "Difficulty", "Engine", "Host Password"]
            overlay.choices = game.concat(rest.map(function(n) { return { label: n, action: n } }))
            overlay.open()
            keyClick(Qt.Key_Up)
            compare(overlay.choiceIndex, 9)
            for (var up = 0; up < 9; up++) {
                var seen = shown()
                verify(!seen.cut, "a line cut at " + overlay.choiceIndex)
                verify(seen.whole.indexOf(overlay.choices[overlay.choiceIndex].label) >= 0,
                       overlay.choices[overlay.choiceIndex].label + " in " + seen.whole.join(", "))
                keyClick(Qt.Key_Up)
            }
            compare(overlay.choiceIndex, 9)
            keyClick(Qt.Key_Escape)
        }
    }

    // What moves on a page, its help line's ticker and a selected line's
    // scroll, stands still under a ground laid over the page (a question's,
    // the on-screen keyboard's), as it does when hidden, rather than redraw
    // the window every frame unseen, and starts again from its beginning as
    // the ground goes. What the ground leaves (the title bar, over the
    // keyboard's) and what is in its own window are not under it. In a
    // monitor layout's frame a question covers the frame's inside alone.
    TestCase {
        name: "UnderADialog"
        when: windowShown

        function cleanup() {
            root.menuLayout = "Standard"
        }

        function test_whatMovesRestsUnderADialog() {
            var page = createTemporaryObject(movingPage, root)
            tryVerify(function() { return page.line.scrolls })
            verify(page.help.scrolls)
            tryVerify(function() { return page.help.ticking })
            compare(root.underCover(page.line), false)

            page.question.open()
            verify(root.underCover(page.line))
            verify(!page.line.scrolls)
            verify(page.help.covered)
            tryVerify(function() { return !page.help.ticking })
            compare(page.help.travel, 0)
            tryCompare(page.line, "offset", 0)
            verify(root.underCover(page.corner))
            verify(!root.underCover(root.promptIn(page.question)))
            page.question.close()
            verify(page.line.scrolls)
            tryVerify(function() { return page.help.ticking })

            page.keyboard.open("")
            verify(!page.line.scrolls)
            tryVerify(function() { return !page.help.ticking })
            verify(!root.underCover(page.bar))
            page.keyboard.close()
            verify(page.line.scrolls)
            tryVerify(function() { return page.help.ticking })
        }

        function test_aQuestionInAMonitorFrame() {
            root.menuLayout = "Studio Monitor"
            var page = createTemporaryObject(movingPage, root)
            verify(root.monitorInk)
            // Handed to the frame, the help line has no ticker of its own.
            verify(!page.help.ticking)
            tryVerify(function() { return page.line.scrolls })
            page.question.open()
            verify(root.monitorInk)
            verify(root.underCover(page.line))
            verify(!page.line.scrolls)
            // The frame round the question is not under it.
            verify(!root.underCover(page.corner))
            page.question.close()
            verify(page.line.scrolls)
        }
    }

    TestCase {
        name: "ScreenSaver"
        when: windowShown

        property var view: null

        function init() {
            root.saverUp = false
            noticeLoader.active = false
            viewLoader.active = true
            view = viewLoader.item
            verify(view !== null)
            verify(view.content.activeFocus)
            activatedSpy.target = view.question
            activatedSpy.clear()
            root.viewKeys = 0
            root.noticeKeys = 0
            root.quits = 0
        }
        function cleanup() {
            root.saverUp = false
            noticeLoader.active = false
            viewLoader.active = false
        }

        // Over a view: the first key wakes it and goes no further, the next
        // is the view's.
        function test_aKeyOnlyWakesIt() {
            verify(!saver.visible)
            root.saverUp = true
            verify(saver.visible)
            verify(saver.activeFocus)
            keyClick(Qt.Key_Return)
            verify(!root.saverUp)
            verify(!saver.visible)
            compare(root.viewKeys, 0)
            verify(view.content.activeFocus)
            keyClick(Qt.Key_Return)
            compare(root.viewKeys, 1)
        }

        // The logo is the channel logo, as tall as it stands in a corner of
        // a video and as the one over a paused video is: 7% of the screen's
        // height, in its own shape.
        function test_theLogoIsTheChannelLogo() {
            root.saverUp = true
            var logo = findChild(saver, "bounceLogo")
            verify(logo !== null)
            verify(String(logo.source).endsWith("/assets/images/logo-bug.svg"), String(logo.source))
            tryCompare(logo, "status", Image.Ready)
            verify(Math.abs(logo.height - saver.height * 0.07) <= 1,
                   "the logo's height: " + logo.height + " of " + saver.height)
            // The artwork's shape, 275.82 by 129.114.
            verify(Math.abs(logo.width / logo.height - 275.82 / 129.114) < 0.05,
                   logo.width + " by " + logo.height)
        }

        // Its speed goes by time, not by the frames drawn: at its slowest an
        // eighth of the screen's height a second, at its fastest two and a
        // half times that, so it covers as much ground in a second on any
        // machine and at any number of lines.
        function test_theLogoGoesByTime() {
            root.saverUp = true
            var logo = findChild(saver, "bounceLogo")
            var slowest = saver.height / 8
            verify(slowest > 0)
            for (var v of [logo.vx, logo.vy])
                verify(Math.abs(v) >= slowest - 0.001 && Math.abs(v) <= slowest * 2.5 + 0.001,
                       "a speed of " + v + " pixels a second, on " + saver.height + " lines")
            // From the middle, so that it meets no edge meanwhile.
            logo.x = (saver.width - logo.width) / 2
            logo.y = (saver.height - logo.height) / 2
            var x0 = logo.x
            var y0 = logo.y
            var t0 = Date.now()
            wait(400)
            var t = (Date.now() - t0) / 1000
            var across = Math.abs(logo.x - x0)
            var down = Math.abs(logo.y - y0)
            verify(across > Math.abs(logo.vx) * t * 0.6 && across < Math.abs(logo.vx) * t * 1.2,
                   across + " across in " + t + " s at " + logo.vx)
            verify(down > Math.abs(logo.vy) * t * 0.6 && down < Math.abs(logo.vy) * t * 1.2,
                   down + " down in " + t + " s at " + logo.vy)
        }

        // A question the view asks while the saver is up (the update's, as
        // its download ends) opens under it without the keys: the saver
        // keeps them, the key that wakes it answers nothing, and the
        // question has them once the saver has gone.
        function test_aQuestionAskedUnderIt() {
            root.saverUp = true
            view.question.open()
            verify(view.question.visible)
            verify(saver.activeFocus, "the keys still the saver's")
            verify(!view.question.activeFocus)
            keyClick(Qt.Key_Return)
            verify(!root.saverUp, "a key still wakes it")
            compare(activatedSpy.count, 0)
            verify(view.question.visible)
            verify(view.question.activeFocus, "the keys the question's")
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(activatedSpy.count, 1)
            compare(activatedSpy.signalArguments[0][0], "discard")
            compare(root.viewKeys, 0)
            // Answered, the keys are the view's again.
            keyClick(Qt.Key_Left)
            compare(root.viewKeys, 1)
        }

        // A notice shown at startup, over the views, the saver come and
        // gone: the notice has the keys again, not the view under it. Once
        // it has gone, they go back to the view.
        function test_aNoticeUnderIt() {
            noticeLoader.active = true
            verify(noticeLoader.item.activeFocus)
            root.saverUp = true
            verify(saver.activeFocus)
            keyClick(Qt.Key_Return)
            verify(!root.saverUp)
            compare(root.noticeKeys, 0)
            verify(noticeLoader.item.activeFocus, "the keys the notice's")
            keyClick(Qt.Key_Return)
            compare(root.noticeKeys, 1)
            compare(root.viewKeys, 0)
            noticeLoader.active = false
            viewLoader.forceActiveFocus()
            root.saverUp = true
            keyClick(Qt.Key_Return)
            keyClick(Qt.Key_Return)
            compare(root.viewKeys, 1)
        }

        // A notice that comes while the saver is up takes the keys as it is
        // made: the saver has them back at once, and the notice after it.
        function test_aNoticeComesUnderIt() {
            root.saverUp = true
            noticeLoader.active = true
            verify(noticeLoader.item !== null)
            verify(saver.activeFocus, "the keys still the saver's")
            keyClick(Qt.Key_Escape)
            verify(!root.saverUp)
            compare(root.noticeKeys, 0)
            keyClick(Qt.Key_Return)
            compare(root.noticeKeys, 1)
            compare(root.viewKeys, 0)
        }

        // Put away without a key (the mouse moved, a video started): the
        // keys go back the same way.
        function test_putAwayWithoutAKey() {
            root.saverUp = true
            view.question.open()
            root.saverUp = false
            verify(view.question.activeFocus)
            keyClick(Qt.Key_Return)
            compare(activatedSpy.count, 1)
            compare(activatedSpy.signalArguments[0][0], "apply")
        }

        // Ctrl+Q as a keyboard sends it, Ctrl and then Q: Ctrl is a key like
        // any other and wakes the saver, and the Q after it is the view's
        // (Main.qml's loader quits on it). The saver asks its host to quit
        // (quitAsked) only for a Ctrl+Q that comes as one key.
        function test_ctrlQ() {
            root.saverUp = true
            keyClick(Qt.Key_Q, Qt.ControlModifier)
            verify(!root.saverUp)
            compare(root.quits, 0)
            compare(root.viewKeys, 1)
        }
    }

    // The card writer and a web player's launch page, each with what it reads
    // of the app and of its module beside it.
    Component {
        id: cardWriter
        Item {
            property alias writer: writer
            property alias reader: nfcReaderBackend
            anchors.fill: parent
            QtObject {
                id: nfcReaderBackend
                property bool available: true
                property bool readerConnected: true
                signal cardCaptured(string uid, string existing)
                function setCardCapture(on) {}
                function writeCardFile(uid, title, ref, mode) { return true }
            }
            QtObject {
                id: appCore
                function is_module_enabled(id) { return true }
            }
            NfcCardWriter {
                id: writer
                anchors.fill: parent
                cardRef: "plex://movie/1"
                cardTitle: "<b>The Film</b>"
            }
        }
    }
    Component {
        id: launchPage
        Item {
            property alias page: page
            property alias browser: browser
            property int backs: 0
            anchors.fill: parent
            QtObject {
                id: moduleRoot
                property string moduleIcon: ""
                property string moduleName: "Netflix"
            }
            QtObject {
                id: idleTracker
                function resetActivity() {}
            }
            QtObject {
                id: appCore
                function installHint(what) { return "" }
            }
            // A browser that can't be started, and says why.
            QtObject {
                id: browser
                property bool running: false
                property bool opened: true
                property var catalog: null
                signal finished(int exitCode, string reason)
                // What the service plays with: there, or being downloaded.
                property bool ready: true
                property int prepareProgress: 0
                property int canceled: 0
                signal prepared(string why)
                function prepare() { return ready }
                property int launches: 0
                property bool starts: false
                property string colors: ""
                property var typed: []
                property int closes: 0
                function cancelPrepare() { canceled++ }
                function launch(url, keyboardColors) {
                    launches++
                    colors = keyboardColors
                    running = starts
                    return starts
                }
                function typeAction(action) { typed = typed.concat([action]) }
                function close() { closes++ }
                function lastError() { return "<b>/opt/osdos/web-player.sh</b> could not be started" }
            }
            WebPlayerLaunch {
                id: page
                anchors.fill: parent
                backend: browser
                serviceName: "Netflix"
                navParams: ({ name: "<b>The Film</b>" })
                onGoBack: parent.backs++
            }
        }
    }

    // What a server, a catalogue, a card or a file's name says is shown as
    // it is written: a title that looks like markup is its letters, never
    // read as markup (a picture's tag in one would fetch its address). On the
    // info screen (views/Components/InfoPanel.qml), the card writer
    // (views/Components/NfcCardWriter.qml) and a web player's launch page
    // (views/Components/WebPlayerLaunch.qml).
    TestCase {
        name: "WordsAsWritten"
        when: windowShown

        function cleanup() {
            loader.source = ""
        }

        // Every Text an item holds whose words have "<b>" in them, all the
        // way down.
        function marked(item) {
            var found = []
            if (item.text !== undefined && item.textFormat !== undefined && String(item.text).indexOf("<b>") >= 0)
                found.push(item)
            for (var i = 0; i < item.children.length; i++)
                found = found.concat(marked(item.children[i]))
            return found
        }
        // At least so many of them, each as it is written.
        function asWritten(item, atLeast) {
            var texts = marked(item)
            verify(texts.length >= atLeast, texts.length + " of " + atLeast + " lines found")
            for (var i = 0; i < texts.length; i++)
                compare(texts[i].textFormat, Text.PlainText, String(texts[i].text))
        }

        // The entry's own name, then its title, its facts, its story and a
        // line of its details as they come in.
        function test_infoScreen() {
            loader.setSource(Qt.resolvedUrl("../../views/Components/InfoPanel.qml"))
            var info = loader.item
            verify(info !== null, "loaded InfoPanel.qml")
            info.show({ title: "<b>The Film</b>" })
            asWritten(info, 1)
            info.details = { title: "<b>The Film</b>", facts: "<b>1999</b> • 2H 10M", summary: "<b>A story.</b>",
                             rows: [{ label: "Genre", value: "<b>Drama</b>" }] }
            asWritten(info, 4)
        }

        // The title a card is written for, and the one a card already plays.
        function test_cardWriter() {
            var held = createTemporaryObject(cardWriter, root)
            verify(held !== null)
            held.writer.open()
            compare(held.writer.phase, "armed")
            asWritten(held.writer, 1)
            held.reader.cardCaptured("04AABBCC", "<b>An Older Film</b>")
            compare(held.writer.phase, "choose")
            keyClick(Qt.Key_Return)
            compare(held.writer.phase, "replace")
            asWritten(held.writer, 2)
        }

        // The title being opened, then why it didn't open.
        function test_webPlayerLaunch() {
            var held = createTemporaryObject(launchPage, root)
            verify(held !== null)
            compare(held.page.phase, "opening")
            asWritten(held.page, 1)
            tryCompare(held.page, "phase", "error", 1000)
            asWritten(held.page, 1)
        }
    }

    // Widevine, downloaded as Netflix first opens on a PC: the page says how
    // far it is, opens the service once it is there, says why it couldn't be
    // downloaded and opens it without on SELECT, and gives up on it with back.
    TestCase {
        name: "WebPlayerPreparing"
        when: windowShown

        function preparing() {
            var held = createTemporaryObject(launchPage, root)
            verify(held !== null)
            held.browser.ready = false
            held.page.forceActiveFocus()
            tryCompare(held.page, "phase", "preparing", 2000)
            compare(held.page.message, "")
            return held
        }
        function test_thenOpens() {
            var held = preparing()
            held.browser.prepared("")
            // The stand-in's browser can't be started: launch() was asked.
            compare(held.page.phase, "error")
            verify(!held.page.downloadFailed)
            verify(held.page.message.indexOf("web-player.sh") >= 0)
        }
        function test_notDownloaded() {
            var held = preparing()
            held.browser.prepared("www.google.com answered 404")
            compare(held.page.phase, "error")
            verify(held.page.downloadFailed)
            compare(held.page.message, "Widevine could not be downloaded: www.google.com answered 404")
            keyClick(Qt.Key_Escape)
            compare(held.backs, 1)
            compare(held.browser.launches, 0)
        }
        // The service opened all the same, with SELECT: not asked to be
        // downloaded again first.
        function test_openedAnyway() {
            var held = preparing()
            held.browser.prepared("www.google.com stopped answering")
            keyClick(Qt.Key_Return)
            compare(held.browser.launches, 1)
            verify(!held.page.downloadFailed)
            verify(held.page.message.indexOf("web-player.sh") >= 0)
            // Its own error offers BACK alone.
            keyClick(Qt.Key_Return)
            compare(held.browser.launches, 1)
        }
        function test_givenUpOn() {
            var held = preparing()
            keyClick(Qt.Key_Escape)
            compare(held.browser.canceled, 1)
            compare(held.backs, 1)
            held.browser.prepared("")
            compare(held.page.message, "")
        }
    }

    // What a pad does in the browser (InputManager's browserAction()).
    QtObject {
        id: inputManager
        signal browserAction(string action, bool pressed)
    }
    // While the browser is open: a pad's buttons are typed into it as they
    // are pressed, back once it is let go; held for two seconds back closes
    // the browser instead, and a remote's Home closes it at once.
    TestCase {
        name: "WebPlayerRunning"
        when: windowShown

        function opened() {
            var held = createTemporaryObject(launchPage, root)
            verify(held !== null)
            held.browser.starts = true
            held.page.forceActiveFocus()
            tryCompare(held.page, "phase", "running", 2000)
            verify(held.page.browserKeys)
            return held
        }
        // Told by the key's name too: a remote has none called ESC. The hint
        // line has no other key's name in it (RETURN read as one).
        function test_howToComeBack() {
            var held = opened()
            var said = []
            function read(item) {
                if (item.text !== undefined && item.visible)
                    said.push(String(item.text))
                for (var i = 0; i < item.children.length; i++)
                    read(item.children[i])
            }
            read(held.page)
            verify(said.indexOf("Hold Back ([ESC]) for 2 seconds") >= 0, said.join(" | "))
            verify(said.indexOf("HOLD BACK ([ESC]) TO CLOSE") >= 0, said.join(" | "))
        }
        function test_keyboardColors() {
            compare(opened().browser.colors, root.primaryColor + " " + root.surfaceColor)
        }
        function test_padTyped() {
            var held = opened()
            inputManager.browserAction("down", true)
            inputManager.browserAction("down", true)
            inputManager.browserAction("down", false)
            inputManager.browserAction("select", true)
            inputManager.browserAction("select", false)
            compare(held.browser.typed, ["down", "down", "select"])
            inputManager.browserAction("back", true)
            compare(held.browser.typed.length, 3)
            inputManager.browserAction("back", false)
            compare(held.browser.typed, ["down", "down", "select", "back"])
            compare(held.browser.closes, 0)
        }
        function test_backHeld() {
            var held = opened()
            inputManager.browserAction("back", true)
            keyPress(Qt.Key_Escape)
            tryCompare(held.browser, "closes", 1, 3000)
            inputManager.browserAction("back", false)
            compare(held.browser.typed, [])
            held.browser.running = false
            held.browser.finished(0, "ok")
            compare(held.backs, 0)
            keyRelease(Qt.Key_Escape)
            compare(held.backs, 1)
        }
        function test_home() {
            var held = opened()
            keyClick(Qt.Key_HomePage)
            compare(held.browser.closes, 1)
            held.browser.running = false
            held.browser.finished(0, "ok")
            compare(held.backs, 1)
        }
    }

    // MpvController, as the loading screen hears it: a video inside the
    // window has drawn a picture.
    QtObject {
        id: mpvController
        signal videoFrameReady()
    }
    // The loading screen a player shows while its video starts: its letters
    // in the loading ink, each bleeding to the right in the colours' second
    // ink (root.loadingBleed), Video 1's with Default; no bleed with the
    // Loading Effect off. And when it moves.
    Component {
        id: tapeLayer
        LoadingScreen {
            anchors.fill: parent
            source: "Local Files"
        }
    }
    TestCase {
        name: "LoadingScreen"
        when: windowShown

        function bleeds(item) {
            var found = []
            for (var i = 0; i < item.children.length; i++) {
                var child = item.children[i]
                if (child.text === "TAPE A" && child.opacity < 1)
                    found.push(child)
                found = found.concat(bleeds(child))
            }
            return found
        }
        function test_bleedInTheSecondInk() {
            root.loadingThemed = true
            var tape = createTemporaryObject(tapeLayer, root)
            verify(tape !== null)
            var bleed = bleeds(tape)
            compare(bleed.length, 1)
            verify(bleed[0].visible)
            verify(Qt.colorEqual(bleed[0].color, root.loadingBleed))
            root.loadingThemed = false
            compare(root.loadingBleed, "#C2BFE4")
            verify(Qt.colorEqual(bleed[0].color, "#C2BFE4"))
            tape.effect = false
            verify(!bleed[0].visible)
            root.loadingThemed = true
        }

        // With Transparent Background it goes on moving while the window's
        // video has no picture yet (nothing is drawn over it), and rests
        // once one is over it; its session gone, and shown again, it moves.
        // While another process has the screen it rests.
        function test_restsUnderAPicture() {
            var tape = createTemporaryObject(tapeLayer, root)
            verify(tape.live)
            root.videoActive = true
            verify(tape.live)
            mpvController.videoFrameReady()
            verify(!tape.live)
            root.videoActive = false
            verify(tape.live)
            root.videoActive = true
            verify(tape.live)
            mpvController.videoFrameReady()
            verify(!tape.live)
            tape.visible = false
            tape.visible = true
            verify(tape.live)
            root.videoActive = false
            root.screenHandedOff = true
            verify(!tape.live)
            root.screenHandedOff = false
        }
    }
}
