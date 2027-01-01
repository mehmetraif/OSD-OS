import QtQuick
import QtTest
import OSDOS.Testing
import "../../views/Components" as Components

StandInRoot {
    id: root
    width: 1280
    height: 960
    function folder(name, path) { return { name: name, path: path, isFolder: true } }
    function file(name, path) { return { name: name, path: path, isFolder: false } }
    property var entries: ({})
    // How often each folder was asked for.
    property var asks: ({})
    // What a branch alone is given of a folder.
    // A host's own keys, for the select the tree leaves (nothing under the
    // cursor).
    property int selectsLeft: 0
    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Return) {
            root.selectsLeft++
            event.accepted = true
        }
    }
    Components.TreeBrowser {
        id: browser
        anchors.fill: parent
        rootPath: "/"
        fetch: function(path, preview) {
            root.asks[path] = (root.asks[path] || 0) + 1
            return root.entries[path] === undefined ? [] : root.entries[path]
        }
    }
    SignalSpy { id: activatedSpy; target: browser; signalName: "activated" }
    // One for each layout of the branches.
    SignalSpy { id: layoutSpy; target: browser; signalName: "blocksChanged" }
    TestCase {
        name: "ExpandedFolderTree"
        when: windowShown
        function init() {
            while (browser.closeFolder()) {}
            root.entries = {
                "/": [root.folder("projects", "/projects"), root.folder("films", "/films"), root.folder("empty", "/empty")],
                "/projects": [root.folder("source", "/projects/source"), root.folder("tests", "/projects/tests"),
                    root.file("README", "/projects/README"), root.file("build", "/projects/build"),
                    root.folder("assets", "/projects/assets"), root.folder("docs", "/projects/docs"),
                    root.file("LICENSE", "/projects/LICENSE")],
                "/films": [root.file("one", "/films/one"), root.file("two", "/films/two"),
                    root.file("three", "/films/three"), root.file("four", "/films/four")],
                "/projects/source": [root.file("main.cpp", "/projects/source/main.cpp")],
                "/projects/tests": [root.file("test.cpp", "/projects/tests/test.cpp")],
                "/projects/assets": [root.file("logo.svg", "/projects/assets/logo.svg")],
                "/projects/docs": [root.file("guide.md", "/projects/docs/guide.md")],
                "/empty": []
            }
            root.hintBar = true
            root.titleBar = true
            browser.listings = ({})
            browser.remembered = ({})
            browser.refresh("/")
            var trail = browser.trailState()
            if (trail[0].sel !== 0) browser.move(-trail[0].sel)
            browser.relayout()
        }
        // A closed folder's entries coming in are laid out as the event
        // loop turns: one layout for all that came in together.
        function laidOut() {
            tryVerify(function() { return !browser.branchesDue })
        }
        function block(path) {
            for (var i = 0; i < browser.blocks.length; i++)
                if (browser.blocks[i].path === path) return browser.blocks[i]
            return null
        }
        // The tree's sides are the pane's: beside a layout's column where the
        // view is in its frame, the content's with none. Only the window onto
        // the tree moves; its folders stay as they are laid out.
        function test_sidesAreThePanes() {
            compare(browser.leftEdge, root.sw * 0.125)
            compare(browser.rightEdge, root.sw * 0.875)
            var widths = JSON.stringify(browser.columnW)
            root.framed = true
            compare(browser.leftEdge, root.sw * 0.209375 + browser.pad)
            compare(browser.rightEdge, root.sw * 0.884375 - browser.pad)
            root.framed = false
            compare(JSON.stringify(browser.columnW), widths)
        }

        function labels(path) {
            return block(path).rows.map(function(row) { return row.label })
        }
        function test_everyFolderBranches() {
            compare(labels("/projects"), ["source", "tests", "README", "build", "assets"])
            compare(labels("/films")[0], "one")
            // An empty folder off the spine has no block: "(empty)" beside a
            // folder read as if it held nothing.
            compare(block("/empty"), null)
            // Where there is no folder beside it, one shows all it holds.
            root.entries["/"] = [root.folder("projects", "/projects")]
            browser.refresh("/")
            root.hintBar = false
            browser.relayout()
            compare(block("/projects").rows.length, 7)
            root.hintBar = true
            browser.relayout()
            verify(block("/projects/source") !== null)
            verify(block("/projects/tests") !== null)
            verify(block("/projects/assets") !== null)
        }
        // A list of folders as long as the screen, the cursor on each of them
        // in turn: every one whose row shows has a branch, of its first
        // entries under the cursor's and of its last over it, the row nearest
        // the cursor's the list's own end; the cursor's has the most. None
        // is on another or past the area, and none has a line that ends on
        // another folder's row, but where the rows are closer together.
        function test_everyFolderOnTheScreenBranches_data() {
            return [{ tag: "both bars", bars: true }, { tag: "neither bar", bars: false }]
        }
        function test_everyFolderOnTheScreenBranches(data) {
            root.hintBar = data.bars
            root.titleBar = data.bars
            var folders = []
            for (var i = 0; i < 19; i++) {
                var path = "/" + i
                folders.push(root.folder("folder " + i, path))
                root.entries[path] = []
                for (var j = 0; j < 20; j++)
                    root.entries[path].push(root.file(i + "-" + j, path + "/" + j))
            }
            root.entries["/"] = folders
            browser.refresh("/")
            for (var at = 0; at < folders.length; at++) {
                browser.relayout()
                compare(browser.selectedItem().path, "/" + at)
                var blocks = 0
                for (var k = 0; k < folders.length; k++) {
                    var middle = (k - at) * browser.rowHeight
                    var shows = middle - browser.rowHeight / 2 >= browser.bandTop
                             && middle + browser.rowHeight / 2 <= browser.bandBottom
                    var b = block("/" + k)
                    compare(b !== null, shows, "folder " + k + " with the cursor on " + at)
                    if (!b) continue
                    blocks++
                    var rows = labels("/" + k)
                    verify(rows.length <= block("/" + at).rows.length || k < at, k + " with the cursor on " + at)
                    if (k < at)
                        compare(rows[rows.length - 1], k + "-19")
                    else
                        compare(rows[0], k + "-0")
                    // The ends say where the list goes on, away from the cursor.
                    for (var r = 0; r < rows.length; r++)
                        compare(rows[r] === "\u2026", k !== at && rows.length > 2 && r === (k < at ? 0 : rows.length - 1))
                    verify(b.top >= browser.bandTop - 0.5 && b.top + b.rows.length * b.pitch <= browser.bandBottom + 0.5)
                }
                compare(browser.blocks.length, blocks)
                noOverlap()
                browser.move(1)
            }
            // Many folders over the cursor's, none under it: each on its own
            // row, with a straight line to it.
            browser.move(-1)
            browser.relayout()
            compare(browser.selectedItem().path, "/18")
            for (var w = 0; w < browser.wires.length; w++)
                compare(browser.wires[w].y0, browser.wires[w].y1)
        }
        // A folder's MORE… is not one of its entries to a branch.
        function test_moreIsNotShownInABranch() {
            root.entries["/films"].push({ name: "More\u2026", path: "/films#more", isFolder: false, kind: "more" })
            root.entries["/"] = [root.folder("films", "/films"), root.folder("projects", "/projects")]
            browser.refresh("/")
            browser.refresh("/films")
            browser.move(1)
            browser.relayout()
            compare(browser.selectedItem().path, "/projects")
            compare(labels("/films"), ["one", "two", "three", "four"])
        }
        // A folder of a thousand, as an array and as a backend's RowList: its
        // ends in the branch off it, any of it under the cursor once it is
        // open, and the cursor back on its entry as the folder is listed
        // again, closed, or open with entries come in above it.
        function test_aLongFolder_data() {
            return [{ tag: "array", rows: function(all) { return all } },
                    { tag: "RowList", rows: function(all) { return rowLists.of(all) } }]
        }
        function test_aLongFolder(data) {
            var all = []
            for (var i = 0; i < 1000; i++)
                all.push(root.file("game " + i, "/films/" + i))
            root.entries["/films"] = data.rows(all)
            browser.refresh("/films")
            laidOut()
            compare(labels("/films")[0], "game 0")
            browser.move(1)
            browser.relayout()
            compare(labels("/films")[4], "game 4")
            browser.move(1)
            browser.relayout()
            compare(labels("/films").slice(-1), ["game 999"])
            browser.move(-1)
            verify(browser.openFolder())
            browser.move(500)
            compare(browser.selectedItem().path, "/films/500")
            compare(browser.listings["/films"].items.length, 1000)
            verify(browser.closeFolder())
            browser.refresh("/films")
            laidOut()
            verify(browser.openFolder())
            compare(browser.selectedItem().path, "/films/500")
            root.entries["/films"] = data.rows([root.file("new", "/films/new")].concat(all))
            browser.refresh("/films", true)
            compare(browser.selectedItem().path, "/films/500")
            compare(browser.trailState()[1].sel, 501)
            verify(browser.select("/films", "/films/3"))
            compare(browser.trailState()[1].sel, 4)
            verify(!browser.select("/films", "/films/1000"))
            // As wide as its longest name.
            all.splice(700, 0, root.file("a game with a name much longer than any", "/films/long"))
            root.entries["/films"] = data.rows(all)
            browser.refresh("/films")
            compare(browser.fullWidthOf(browser.listings["/films"]),
                    browser.textWidth("a game with a name much longer than any"))
        }
        function test_onlyTheCursorsFolderInFull() {
            // The folder under the cursor (projects) in full, every other
            // branch faint, its own second level included.
            verify(!block("/projects").faint)
            verify(block("/films").faint)
            verify(block("/projects/source").faint)
            var spine = 0
            for (var i = 0; i < browser.wires.length; i++) {
                var w = browser.wires[i]
                if (!w.faint) {
                    spine++
                    compare(w.y0, 0)
                    compare(w.y1, 0)
                }
            }
            compare(spine, 1)
        }
        function test_noOverlappingBlocks() {
            noOverlap()
        }
        function noOverlap() {
            for (var i = 0; i < browser.blocks.length; i++) {
                var a = browser.blocks[i]
                for (var j = i + 1; j < browser.blocks.length; j++) {
                    var b = browser.blocks[j]
                    if (a.x !== b.x) continue
                    verify(a.top + a.rows.length * a.pitch <= b.top + 0.5 ||
                           b.top + b.rows.length * b.pitch <= a.top + 0.5)
                }
            }
        }
        // What the folders beside an open one show: where there is room over
        // and under its entries, and only there.
        function besides() {
            return browser.besideBlocks.map(function(b) { return b.path })
        }
        function besideFits() {
            var bs = browser.besideBlocks
            for (var i = 0; i < bs.length; i++) {
                var foot = bs[i].top + bs[i].rows.length * bs[i].pitch
                verify(bs[i].faint)
                verify(bs[i].rows.length > 0)
                verify(bs[i].top >= browser.bandTop - 1, bs[i].path)
                verify(foot <= browser.bandBottom + 1, bs[i].path)
                // On the screen, and clear of what is to the right of them.
                var end = bs[i].x + bs[i].width
                verify(end <= browser.rightEdge - browser.stripTarget + 0.5, bs[i].path)
                var others = bs.concat(browser.branched ? browser.blocks : [])
                for (var o = 0; o < others.length; o++)
                    verify(others[o].x <= bs[i].x || end < others[o].x || foot <= others[o].top + 1
                           || others[o].top + others[o].rows.length * others[o].pitch <= bs[i].top + 1, bs[i].path)
                for (var j = i + 1; j < bs.length; j++)
                    verify(bs[i].x !== bs[j].x || foot <= bs[j].top + 0.5
                           || bs[j].top + bs[j].rows.length * bs[j].pitch <= bs[i].top + 0.5)
                // Clear of the entries of the column it is in.
                var trail = browser.trailState()
                for (var k = 1; k < trail.length; k++) {
                    if (browser.columnX[k] !== bs[i].x) continue
                    var count = browser.listing(trail[k].path).items.length
                    var first = -(trail[k].sel + 0.5) * browser.rowHeight
                    verify(foot <= first + 0.5 || bs[i].top >= first + count * browser.rowHeight - 0.5, bs[i].path)
                }
            }
        }
        function genres(count, films) {
            var top = []
            for (var i = 0; i < count; i++) {
                top.push(root.folder("genre " + i, "/g" + i))
                var list = []
                for (var k = 0; k < films; k++)
                    list.push(root.file("film " + i + "-" + k, "/g" + i + "/" + k))
                root.entries["/g" + i] = list
            }
            root.entries["/"] = top
            browser.listings = ({})
            browser.refresh("/")
            browser.relayout()
        }
        function test_foldersBesideAnOpenOneStay() {
            genres(7, 3)
            browser.move(3)
            browser.relayout()
            compare(besides().length, 0)
            verify(browser.openFolder())
            // Every other folder on the screen, over the entries and under
            // them, on both sides, with a line from its name.
            compare(besides().sort(), ["/g0", "/g1", "/g2", "/g4", "/g5", "/g6"])
            compare(browser.besideWires.length, 6)
            besideFits()
            for (var i = 0; i < browser.besideBlocks.length; i++) {
                var b = browser.besideBlocks[i]
                compare(b.top < 0, Number(b.path.slice(2)) < 3)
            }
            // They make way for the entries as the cursor moves.
            for (var m = 0; m < 4; m++) {
                browser.move(1)
                compare(besides().length, 6)
                besideFits()
            }
            // Gone with the folder closed: its branches show them then.
            verify(browser.closeFolder())
            compare(besides().length, 0)
            compare(browser.besideWires.length, 0)
            verify(block("/g2") && block("/g4"))
        }
        // A list with entries past both ends of the screen leaves room for
        // none; near its beginning there is some over it.
        function test_foldersBesideALongListHaveWhatItLeaves() {
            genres(7, 200)
            browser.move(3)
            verify(browser.openFolder())
            verify(besides().length > 0)
            besideFits()
            verify(besides().every(function(path) { return Number(path.slice(2)) < 3 }))
            browser.move(100)
            compare(besides().length, 0)
            browser.move(-101)
            verify(besides().length > 0)
            besideFits()
            verify(besides().every(function(path) { return Number(path.slice(2)) > 3 }))
        }
        // Where there is less room than folders, those nearest the open one.
        function test_foldersBesideHaveLessRoom() {
            genres(40, 7)
            browser.move(20)
            verify(browser.openFolder())
            browser.move(3)
            besideFits()
            // (some of the twelve whose names show)
            var near = besides()
            verify(near.length >= 4 && near.length < 12)
            verify(near.indexOf("/g19") >= 0 && near.indexOf("/g21") >= 0)
            var least = 20
            var most = 20
            near.forEach(function(path) {
                least = Math.min(least, Number(path.slice(2)))
                most = Math.max(most, Number(path.slice(2)))
            })
            // No folder left out between them.
            compare(near.length, most - least)
        }
        // Each open folder keeps those beside it, and one off to the left has
        // them still, their lines running in from the edge.
        function test_foldersBesideEveryOpenOne() {
            genres(5, 0)
            for (var g = 0; g < 5; g++) {
                var shows = []
                for (var i = 0; i < 3; i++) {
                    var show = "/g" + g + "/s" + i
                    shows.push(root.folder("show " + i, show))
                    var seasons = []
                    for (var k = 0; k < 3; k++) {
                        seasons.push(root.folder("season " + k, show + "/" + k))
                        root.entries[show + "/" + k] = [root.file("an episode of it", show + "/" + k + "/e")]
                    }
                    root.entries[show] = seasons
                }
                root.entries["/g" + g] = shows
            }
            browser.listings = ({})
            browser.refresh("/")
            browser.relayout()
            browser.move(2)
            verify(browser.openFolder())
            browser.move(1)
            verify(browser.openFolder())
            browser.move(1)
            besideFits()
            verify(besides().indexOf("/g1") >= 0 && besides().indexOf("/g3") >= 0)
            verify(besides().indexOf("/g2/s0") >= 0 && besides().indexOf("/g2/s2") >= 0)
            verify(browser.openFolder())
            besideFits()
            verify(besides().indexOf("/g2/s1/0") >= 0 && besides().indexOf("/g2/s1/2") >= 0)
            verify(browser.firstShown > 0)
            for (var w = 0; w < browser.besideWires.length; w++)
                verify(browser.besideWires[w].x0 + browser.stripTarget >= Math.min(0, browser.leftEdge) - 1)
            while (browser.closeFolder()) {}
            compare(besides().length, 0)
        }
        // A narrow column's neighbours go on past it where nothing is to the
        // right of them: not as the cursor moves, but once it rests.
        function test_foldersBesideANarrowOne() {
            var film = "a film of quite a long name"
            root.entries = {
                "/": [root.folder("films", "/films"), root.folder("years", "/years"), root.folder("makers", "/makers")],
                "/films": [root.file(film, "/films/a")],
                "/years": [root.folder("80s", "/years/80"), root.folder("90s", "/years/90")],
                "/years/80": [root.file(film, "/years/80/a")],
                "/years/90": [root.file(film, "/years/90/a")],
                "/makers": [root.file(film, "/makers/a")]
            }
            browser.listings = ({})
            browser.refresh("/")
            browser.relayout()
            // As branches too, over and under the one that branches on.
            browser.move(1)
            browser.relayout()
            verify(block("/years/80"))
            var at = block("/films")
            compare(at.width, browser.textWidth(film))
            verify(at.x + at.width <= browser.rightEdge - browser.stripTarget)
            for (var i = 0; i < browser.blocks.length; i++) {
                var o = browser.blocks[i]
                verify(o.x <= at.x || at.x + at.width < o.x || at.top + at.rows.length * at.pitch <= o.top + 1
                       || o.top + o.rows.length * o.pitch <= at.top + 1, o.path)
            }
            verify(browser.openFolder())
            function wide(path) {
                return browser.besideBlocks.find(function(b) { return b.path === path }).width
            }
            besideFits()
            compare(wide("/films"), browser.textWidth(film))
            compare(wide("/makers"), browser.textWidth(film))
            verify(browser.columnW[1] < browser.textWidth(film))
            browser.move(1)
            compare(wide("/films"), browser.textWidth(film))
            tryVerify(function() { return browser.branched })
            besideFits()
        }
        // A folder beside the open one whose entries come in later gets them;
        // one that is empty shows nothing.
        function test_foldersBesideComeIn() {
            var films = root.entries["/films"]
            root.entries["/films"] = null
            browser.refresh("/films")
            browser.relayout()
            verify(browser.openFolder())
            browser.move(4)
            compare(besides(), ["/films"])
            compare(browser.besideBlocks[0].rows.length, 1)
            root.entries["/films"] = films
            browser.refresh("/films")
            laidOut()
            compare(besides(), ["/films"])
            compare(browser.besideBlocks[0].rows[0].label, "one")
            besideFits()
        }
        function test_navigationAndRememberedSelection() {
            verify(browser.openFolder())
            compare(browser.trailState()[1].path, "/projects")
            browser.move(1)
            compare(browser.selectedItem().path, "/projects/tests")
            verify(browser.closeFolder())
            verify(browser.openFolder())
            compare(browser.selectedItem().path, "/projects/tests")
        }
        function test_longFolderAndHiddenActions() {
            var list = [{ name: "USE THIS FOLDER", path: "/action", branchHidden: true }]
            for (var i = 0; i < 1000; i++) list.push(root.file("item" + i, "/projects/" + i))
            root.entries["/projects"] = list
            browser.refresh("/projects")
            laidOut()
            var b = block("/projects")
            verify(b.rows.length <= Math.ceil((browser.bandBottom - browser.bandTop) / browser.tightRow))
            compare(b.rows[0].label, "item0")
        }
        function test_closedFolderShrinksBeforeReopening() {
            verify(browser.openFolder())
            browser.move(6)
            compare(browser.selectedItem().path, "/projects/LICENSE")
            verify(browser.closeFolder())
            // Another app removed the later entries while the folder was closed.
            root.entries["/projects"] = root.entries["/projects"].slice(0, 2)
            browser.refresh("/projects")
            laidOut()
            compare(block("/projects").offset, 1)
            verify(browser.openFolder())
            compare(browser.selectedItem().path, "/projects/tests")
        }
        // A folder whose read its source dropped (Local Files' as a drive
        // comes or goes) is asked for again by refreshPending(), and is in
        // once it answers; folders already in are left as they are.
        function test_foldersOnTheirWayAskedAgain() {
            var films = root.entries["/films"]
            root.entries["/films"] = null
            browser.refresh("/films")
            browser.move(1)
            verify(browser.openFolder())
            compare(browser.trailState()[1].path, "/films")
            verify(browser.listings["/films"].pending)
            var projects = browser.listings["/projects"]
            verify(projects && !projects.pending)
            // The source has the folder now, but never says so.
            root.entries["/films"] = films
            browser.refreshPending()
            verify(!browser.listings["/films"].pending)
            compare(browser.listings["/films"].items.length, 4)
            compare(browser.selectedItem().path, "/films/one")
            verify(browser.listings["/projects"] === projects)
        }
        // A folder that was empty is asked for again each time it is opened,
        // from its row or by its path (a search's same words): its source may
        // have been out of reach before. Once an opening, not on and on while
        // it stays empty; one with something in it is kept as it was read.
        function test_emptyFolderAskedAgainAsItIsOpened_data() {
            return [{ tag: "from its row", open: function() { return browser.openFolder() } },
                    { tag: "by its path", open: function() {
                        browser.openItem({ name: "Search: x", path: "/empty" })
                        return true
                    } }]
        }
        function test_emptyFolderAskedAgainAsItIsOpened(data) {
            browser.move(2)
            compare(browser.selectedItem().path, "/empty")
            wait(250)   // its branch, looked at as the cursor rests
            root.asks = ({})
            verify(data.open())
            wait(250)
            compare(root.asks["/empty"], 1)
            compare(browser.selectedItem(), null)
            verify(browser.closeFolder())
            // The network is back: a source that has to fetch says so first.
            root.entries["/empty"] = null
            verify(data.open())
            compare(root.asks["/empty"], 2)
            verify(browser.listings["/empty"].pending)
            root.entries["/empty"] = [root.file("late", "/empty/late")]
            browser.refresh("/empty")
            compare(browser.selectedItem().path, "/empty/late")
            verify(browser.closeFolder())
            verify(data.open())
            compare(root.asks["/empty"], 3)
            compare(browser.selectedItem().path, "/empty/late")
        }
        // Folders that aren't open coming in together (several loading at
        // once) are laid out once, as the event loop turns, with what came in
        // last; the cursor, the strip and the open folders as they were.
        function test_refreshesInOneTurnLaidOutOnce() {
            verify(browser.openFolder())
            browser.move(4)
            compare(browser.selectedItem().path, "/projects/assets")
            tryVerify(function() { return browser.branched })
            var trail = JSON.stringify(browser.trailState())
            var strip = browser.stripTarget
            layoutSpy.clear()
            root.entries["/projects/source"] = [root.file("a.cpp", "/projects/source/a.cpp")]
            browser.refresh("/projects/source")
            root.entries["/projects/tests"] = [root.file("b.cpp", "/projects/tests/b.cpp")]
            browser.refresh("/projects/tests")
            root.entries["/projects/assets"] = [root.file("one.svg", "/projects/assets/one.svg")]
            browser.refresh("/projects/assets")
            root.entries["/projects/assets"] = [root.file("one.svg", "/projects/assets/one.svg"),
                                                root.file("two.svg", "/projects/assets/two.svg")]
            browser.refresh("/projects/assets")
            compare(layoutSpy.count, 0, "laid out as the event loop turns, not at each refresh")
            laidOut()
            wait(50)
            compare(layoutSpy.count, 1)
            compare(block("/projects/source").rows[0].label, "a.cpp")
            compare(block("/projects/tests").rows[0].label, "b.cpp")
            compare(block("/projects/assets").rows.length, 2)
            compare(JSON.stringify(browser.trailState()), trail)
            compare(browser.stripTarget, strip)
            compare(browser.selectedItem().path, "/projects/assets")
            // A layout of its own in the same turn (a folder opened) is of
            // the latest state already: none more after it.
            layoutSpy.clear()
            root.entries["/projects/docs"] = [root.file("new.md", "/projects/docs/new.md")]
            browser.refresh("/projects/docs")
            browser.relayout()
            compare(layoutSpy.count, 1)
            wait(50)
            compare(layoutSpy.count, 1)
            compare(block("/projects/docs").rows[0].label, "new.md")
            // The cursor moved before they were laid out: the branches come
            // back with it at rest, holding what came in.
            root.entries["/projects/source"] = [root.file("c.cpp", "/projects/source/c.cpp")]
            browser.refresh("/projects/source")
            browser.move(-4)
            tryVerify(function() { return browser.branched })
            compare(block("/projects/source").rows[0].label, "c.cpp")
        }
        function test_hintBarRoom() {
            // With the hint bar off, the area reaches the content box's foot:
            // more of a long folder shows under the spine, which stays put.
            var list = []
            for (var i = 0; i < 40; i++) list.push(root.file("item" + i, "/projects/" + i))
            root.entries["/projects"] = list
            browser.refresh("/projects")
            laidOut()
            var spine = browser.spine
            var bottom = browser.bandBottom
            var shown = block("/projects").rows.length
            root.hintBar = false
            compare(browser.spine, spine)
            compare(browser.bandBottom, bottom + root.contentBox.y + root.contentBox.height - browser.treeBottom)
            verify(block("/projects").rows.length > shown)
        }
        function test_titleBarRoom() {
            // With the title bar off, the area starts at the content box's
            // top, its foot where it was, and the cursor's line halfway down
            // it: more rows over the line.
            laidOut()
            var foot = browser.treeTop + browser.spine + browser.bandBottom
            root.titleBar = false
            compare(browser.treeTop, root.contentBox.y)
            compare(browser.spine, Math.round((browser.treeBottom - root.contentBox.y) / 2))
            fuzzyCompare(browser.treeTop + browser.spine + browser.bandBottom, foot, 0.01)
        }
        // Select on a folder opens it and on a file is the tree's activated;
        // with nothing under the cursor (an empty folder, an empty tree) it
        // is left to the host's own keys.
        function test_selectOnNothingIsTheHosts() {
            browser.forceActiveFocus()
            root.selectsLeft = 0
            activatedSpy.clear()
            keyClick(Qt.Key_Return)
            compare(browser.trailState()[1].path, "/projects")
            compare(root.selectsLeft, 0)
            browser.move(2)
            compare(browser.selectedItem().path, "/projects/README")
            keyClick(Qt.Key_Return)
            compare(activatedSpy.count, 1)
            compare(root.selectsLeft, 0)
            verify(browser.closeFolder())
            browser.move(2)
            compare(browser.selectedItem().path, "/empty")
            verify(browser.openFolder())
            compare(browser.selectedItem(), null)
            keyClick(Qt.Key_Return)
            compare(activatedSpy.count, 1)
            compare(root.selectsLeft, 1)
            while (browser.closeFolder()) {}
            root.entries["/"] = []
            browser.refresh("/")
            tryVerify(function() { return browser.rootEmpty })
            keyClick(Qt.Key_Return)
            compare(activatedSpy.count, 1)
            compare(root.selectsLeft, 2)
        }
        // A host puts an open folder's cursor on one of its entries by its
        // path (select()): the folder with the keys, or one further back,
        // whose spine then runs through that entry. Not a folder that isn't
        // open, nor an entry the folder hasn't.
        function test_selectByPath() {
            verify(browser.select("/", "/films"))
            compare(browser.selectedItem().path, "/films")
            verify(!browser.select("/", "/nowhere"))
            compare(browser.selectedItem().path, "/films")
            verify(!browser.select("/films", "/films/two"), "not open")
            verify(browser.openFolder())
            verify(browser.select("/films", "/films/three"))
            compare(browser.selectedItem().path, "/films/three")
            verify(browser.select("/", "/projects"))
            compare(browser.trailState()[0].sel, 0)
            compare(browser.selectedItem().path, "/films/three")
            while (browser.closeFolder()) {}
            compare(browser.selectedItem().path, "/projects")
        }
        // The cursor's row, and what in it slides as its name scrolls.
        function cursorRow(item) {
            if (item.entryIndex !== undefined && item.cursor === true && item.visible)
                return item
            for (var i = 0; i < item.children.length; i++) {
                var found = cursorRow(item.children[i])
                if (found)
                    return found
            }
            return null
        }
        function textIn(item, text) {
            if (item.text === text)
                return item
            for (var i = 0; i < item.children.length; i++) {
                var found = textIn(item.children[i], text)
                if (found)
                    return found
            }
            return null
        }
        // The cursor's name scrolls as far as it is too long for its column,
        // and rests there: as the column is laid out once its rows are made
        // (a folder just opened, its first name long), and again as the
        // cursor goes to a name of another length.
        function scrollsAsFarAsItOverflows(name) {
            var row = cursorRow(browser)
            verify(row !== null)
            compare(row.label, name)
            var label = textIn(row, name)
            verify(label !== null)
            // What moves: its line, in its room (a ScrolledText's).
            var slider = label.textItem
            // How far it overflows the column as it is laid out by then.
            var distance = function() { return row.width - label.implicitWidth }
            // From the start (started over a turn later), to the far end.
            tryVerify(function() { return slider.x === 0 })
            tryVerify(function() { return slider.x <= distance() + 0.5 }, 6000)
            wait(200)
            fuzzyCompare(slider.x, distance(), 0.5)
            verify(distance() < -10, "the name is too long for its column: " + distance())
        }
        // A folder's column keeps to its share of the room while the branches
        // need the rest; beside a folder of files, which draws none, it has
        // the room the files leave it, and a long name shows whole.
        function test_folderColumnBesideFilesHasItsRoom() {
            var name = "recently watched tv"
            root.entries["/"] = [root.folder(name, "/recent"), root.folder("films", "/films"),
                                 root.folder("projects", "/projects")]
            root.entries["/recent"] = [root.file("one", "/recent/one")]
            browser.refresh("/")
            browser.relayout()
            var share = browser.folderColumn
            verify(browser.textWidth(name) > share, "a name longer than that")
            compare(browser.columnW[0], share)
            browser.move(1)
            verify(browser.openFolder())
            compare(browser.selectedItem().path, "/films/one")
            compare(browser.columnW[0], browser.textWidth(name))
            verify(browser.columnW[0] + browser.gap + browser.columnW[1] <= browser.rightEdge - browser.leftEdge,
                   "both in the room")
            verify(browser.closeFolder())
            compare(browser.columnW[0], share)
        }

        // A drive plugged in: the top read again, on its way at first. The
        // cursor stays where it is meanwhile, and goes back onto its entry,
        // a row further down, once the folder is in.
        function test_cursorKeepsItsEntryWhileTheFolderIsRead() {
            browser.move(1)
            compare(browser.selectedItem().path, "/films")
            var listed = root.entries["/"]
            root.entries["/"] = null
            browser.refresh("/", true)
            compare(browser.trailState()[0].sel, 1)
            root.entries["/"] = [root.folder("usb", "/usb")].concat(listed)
            browser.refresh("/")
            compare(browser.trailState()[0].sel, 2)
            compare(browser.selectedItem().path, "/films")
        }

        // Names too long for a folder's column are cut in their middle, so
        // two that differ only at their end still tell apart.
        function test_longNamesCutInTheirMiddle() {
            root.entries["/"] = [root.file("home video from the summer of 1990", "/1990"),
                                 root.file("home video from the summer of 1991", "/1991"),
                                 root.folder("films", "/films")]
            browser.refresh("/")
            browser.relayout()
            browser.move(2)
            var cut = textIn(browser, "home video from the summer of 1991")
            verify(cut !== null)
            verify(cut.textItem.truncated, "too long for the column")
            compare(cut.textItem.elide, Text.ElideMiddle)
        }

        function test_longNameScrollsAsFarAsItOverflows() {
            var first = "a film whose name runs past its end"
            var second = "a film whose name runs on past its end"
            var third = "a film whose name runs on past its fin"
            root.entries["/films"] = [root.file(first, "/films/1"), root.file(second, "/films/2"),
                                      root.file(third, "/films/3")]
            browser.refresh("/films")
            browser.move(1)
            verify(browser.openFolder())
            compare(browser.selectedItem().path, "/films/1")
            scrollsAsFarAsItOverflows(first)
            browser.move(1)
            scrollsAsFarAsItOverflows(second)
            // A name as long as the one before starts from its own beginning
            // at once, not where that one's scroll had got to.
            browser.move(1)
            var row = cursorRow(browser)
            compare(row.label, third)
            tryCompare(textIn(row, third).textItem, "x", 0, 200)
            scrollsAsFarAsItOverflows(third)
        }
        function test_referencePreview() {
            wait(250)
            var image = grabImage(root)
            compare(image.width, root.width)
            compare(image.height, root.height)
            image.save("tree-browser-preview.png")
        }
    }
}
