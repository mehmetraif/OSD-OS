import QtQuick
import QtTest
import OSDOS.Testing
import "../../views/Components/Hover.js" as Hover

// The Arcade module's views, modules/arcade/views/Games.qml (the original
// screen), ArcadeScreen.qml and Play.qml, against a stand-in for
// ArcadeBackend: a game chosen in the tree, the startup favourite played at
// once, and a game's screen, from how to come back (player 1's own buttons)
// through its loading screen to MAME having the screen, every key kept from
// the menus meanwhile, and back to the list, or why it didn't play. The
// Arcade screen: its filters and pages, a game's details and high scores,
// COIN, select (let go or held) and START, the selected name and a long
// filter's name scrolling, the room of its hint bar and help line, and the
// credits going in with the game. The module's router, Root.qml: a game
// played straight from the list with Start Info Screen off, under the
// loading screen, every key kept from it meanwhile, back on it after, or
// why it didn't play. Online Games' Join by Code: its row, last, on the
// Arcade screen and in the tree, its page of keys (JoinCode.qml), what it
// takes and how a code is looked up and joined, in the layout's frame on
// every JAMMA screen.
StandInRoot {
    id: root
    // White on navy, by the colours' names.
    primaryColor: "white"
    surfaceColor: "#000080"
    // The rows' room the same whether or not the Hint Bar and the Help
    // Line show.
    hintRoom: 0
    helpRoom: 0
    helpLineMargin: sh * 0.1583333
    // Whether the effects rest for the module (its Root's restFor()).
    readonly property bool effectsResting: restLayers.length > 0
    // The app's own font, for what is measured in it (Join by Code's keys
    // against the frame on a JAMMA screen).
    FontLoader {
        id: vcrFont
        source: "../../assets/fonts/VCR_OSD_MONO_1.001.ttf"
    }

    // The module's router, as the views read it.
    QtObject {
        id: moduleRoot
        property string moduleId: "com.osdos.arcade"
        property string moduleName: "Arcade"
        property string moduleIcon: ""
        property string screen: "Original"
        readonly property bool arcadeScreen: screen === "Arcade"
        property string startFilter: "all"
        readonly property int handOverDelay: 150
        property int credits: 0
        readonly property int maxCredits: 9
        property bool freePlay: false
        property int infoBackground: 100
        property string listStyle: "Curved"
        property bool border: true
        property var screenAdjustment: ({ top: 0, bottom: 0, left: 0, right: 0 })
        property string attractMode: "Off"
        property int attractAfter: 60
        property var playing: null
        function missingProgram(message) {
            return message === "MAME is not installed" ? "mame"
                 : message === "RetroArch is not installed" ? "retroarch" : ""
        }
        readonly property string problem: arcadeBackend.problem
        readonly property bool mameMissing: missingProgram(problem) === "mame"
        readonly property string problemLine: mameMissing ? problem + ". " + appCore.installHint("mame") : problem
        readonly property string gamesFolder: arcadeBackend.gamesFolder()
        readonly property bool folderReadable: arcadeBackend.folderReadable
        readonly property bool scanning: arcadeBackend.scanning
        property int mameRevision: 0
        readonly property bool canDownloadMame: (mameRevision, mameMissing && arcadeBackend.mameInfo().canDownload)
        readonly property bool downloadingMame: arcadeBackend.mameDownloading
        readonly property bool away: (!!arcadeBackend && arcadeBackend.running) || root.screenSaverActive
        function addCredit() {
            if (!freePlay)
                credits = Math.min(maxCredits, credits + 1)
        }
        function playTime(seconds) {
            if (!seconds)
                return "Never"
            var minutes = Math.ceil(seconds / 60)
            return minutes >= 60 ? Math.floor(minutes / 60) + "H " + (minutes % 60) + "M" : minutes + "M"
        }
        function players(count) { return count > 0 ? count + (count === 1 ? " Player" : " Players") : "" }
        property string netplayPassword: ""
        function startGame(set, title, online) {
            var lan = !!online && !!online.lan
            var password = netplayPassword
            netplayPassword = ""
            var takesCredits = !online && !arcadeBackend.gameDetails(set).ownCoins
            var started = online && online.code ? arcadeBackend.joinCode(online.engine, online.code)
                        : online && online.room !== undefined
                          ? (lan ? arcadeBackend.joinLanRoom(online.room, password)
                                 : arcadeBackend.joinRoom(online.room, password))
                        : online && online.hosting ? (lan ? arcadeBackend.hostLanGame(set, password)
                                                          : arcadeBackend.hostGame(set, password))
                        : arcadeBackend.play(set, freePlay ? maxCredits : credits)
            if (!started)
                return false
            if (takesCredits)
                credits = 0
            appCore.add_to_list(moduleId, "recent", { name: title || set, path: "game:" + set, isFolder: false }, 30)
            return true
        }
    }

    function game(set, name, detail) {
        return { name: name, path: "game:" + set, isFolder: false, game: set, detail: detail }
    }

    // ArcadeBackend as the views use it, and a note of every game started.
    QtObject {
        id: arcadeBackend
        property bool running: false
        property bool played: true
        property bool scanning: false
        property bool reading: false
        // The sets a recomp engine hasn't said yet whether it plays.
        property var awaited: []
        function recompAwaited(set) { return awaited.indexOf(set) >= 0 }
        property string problem: ""
        // The list shown, as the views say it.
        property string openList: ""
        property bool folderReadable: true
        property bool playResult: true
        property string error: ""
        // What a game waits on before it starts (a set unpacked for its
        // engine).
        property string preparing: ""
        property var started: []
        property var credited: []
        property var entries: ({})
        // The Arcade screen's: the filters in order, each { id, name, sets },
        // what each game is, and the favourites.
        property var filterList: []
        property var gameInfo: ({})
        property var favorites: []
        signal finished(int exitCode, string reason, string notice)
        signal entriesReady(string path)
        signal gamesChanged()
        function gamesFolder() { return "/media/OSD-OS/Games/Arcade" }
        function refresh() {}
        function requestEntries(path) { return entries[path] || [] }
        function setsOf(id) {
            for (var i = 0; i < filterList.length; ++i) {
                if (filterList[i].id === id)
                    return filterList[i].sets
            }
            return []
        }
        function filters() {
            return filterList.map(function(f) {
                return { id: f.id, name: f.name, count: f.sets.length, codeRow: !!f.codeRow }
            })
        }
        function filterGames(id, first, count) {
            // A filter's own rows (the lobby's rooms), else its sets', Search's
            // own row first on it.
            for (var i = 0; i < filterList.length; ++i) {
                if (filterList[i].id === id && filterList[i].rows)
                    return filterList[i].rows.slice(first, first + count)
            }
            return setsOf(id).slice(first, first + count).map(function(set) {
                if (id === "search" && set === "")
                    return { set: "", search: true, name: searchWords !== "" ? searchWords : "Search" }
                return { set: set, name: gameInfo[set] ? gameInfo[set].title : set,
                         favorite: favorites.indexOf(set) >= 0 }
            })
        }
        // Search: the words given, and, on the Search filter of filterList,
        // its own row and All Games' games whose title or set has them in it.
        property string searchWords: ""
        property var searches: []
        function search() { return searchWords }
        function setSearch(words) {
            searchWords = words
            searches = searches.concat([words])
            for (var i = 0; i < filterList.length; ++i) {
                if (filterList[i].id === "search") {
                    filterList[i].sets = [""].concat(setsOf("all").filter(function(set) {
                        var title = gameInfo[set] ? gameInfo[set].title : set
                        return (title + " " + set).toLowerCase().indexOf(words.toLowerCase()) >= 0
                    }))
                    return filterList[i].sets.length
                }
            }
            return 0
        }
        // On a filter of rooms, room's row when it is there.
        function filterIndex(id, set, room) {
            for (var i = 0; i < filterList.length; ++i) {
                var rows = filterList[i].id === id && room !== undefined && room >= 0 ? filterList[i].rows || [] : []
                for (var r = 0; r < rows.length; ++r) {
                    if (rows[r].room === room)
                        return r
                }
            }
            return setsOf(id).indexOf(set)
        }
        // The filters whose games are still to come.
        property var pendingFilters: []
        function filterPending(id) { return pendingFilters.indexOf(id) >= 0 }
        function gameDetails(set) {
            var details = gameInfo[set]
            var engine = engineOf(set)
            return details ? Object.assign({}, details, { engine: engine, engineName: engineName(engine),
                                                          recompEngine: recompIds.indexOf(engine) >= 0,
                                                          ownCoins: recompIds.indexOf(engine) >= 0 }) : ({})
        }
        function play(name, credits) {
            started = started.concat([name])
            credited = credited.concat([credits || 0])
            running = playResult
            return playResult
        }
        function lastError() { return error }
        function output() { return "sp-s2.sp1 NOT FOUND (tried in mslug neogeo)" }
        // The sets FinalBurn Neo has (fbneoSets), the engine each plays in
        // (engines: "fbneo" or "mame", Auto taking FinalBurn Neo's), and the
        // choices made.
        property var fbneoSets: []
        property var engines: ({})
        // A game's difficulty's settings, by set (difficultyChoices()), and
        // the one chosen for each.
        property var difficultySettings: ({})
        property var difficulties: ({})
        // A vertical game's own monitor, by set (monitorChoices()).
        property var monitors: ({})
        property var engineChoicesMade: []
        // FinalBurn Neo's page, and the RetroAchievements account's.
        property var fbneo: ({})
        property bool fbneoDownloading: false
        property int fbneoProgress: 0
        property string fbneoMessage: ""
        // RetroArch's own download, on Windows.
        property bool retroarchDownloading: false
        property int retroarchProgress: 0
        property string retroarchMessage: ""
        property int retroarchDownloads: 0
        // MAME's page, and its download on Windows: mame's own change
        // signal stands for the backend's mameChanged().
        property var mame: ({})
        property bool mameDownloading: false
        property int mameProgress: 0
        property string mameMessage: ""
        property int mameDownloads: 0
        function mameInfo() { return mame }
        function downloadMame() { mameDownloads++; mameDownloading = true; mameProgress = 20; mameChanged() }
        // A recomp engine's page (CPS-2 Recomp's, the one project here), its
        // download and its removal: recomp's own change signal stands for
        // the backend's recompChanged(), recompInfo() what the page reads.
        property var recomp: ({ offered: true, installed: false, canDownload: true, pinned: "2.1.0",
                                archive: "CPS2Recomp-linux-arm64.tar.gz", folder: "/data/arcade/cps2recomp" })
        readonly property var recompProject: ({ name: "CPS-2 Recomp", license: "GPL-3.0", size: "some 250 MB",
                                                repo: "tmcleroy/cps2recomp",
                                                about: "Native ports of Capcom's CPS-2 and CPS-1 games" })
        property bool recompDownloading: false
        property int recompProgress: 0
        property string recompMessage: ""
        property bool recompRemoving: false
        property int recompDownloads: 0
        property int recompRemovals: 0
        // Turned on or off, and on the main menu, by its page, as the
        // backend has them: on where it is installed until it is turned.
        property var recompTurned: ({})
        property var recompMenu: ({})
        property string menuList: ""
        function recompAsk(info) {
            return info.installed ? ({}) : { ask: { question: "Download " + info.name + "?",
                                                    about: info.size + " to download", verb: "Download" } }
        }
        function setRecompOn(project, on) {
            var turned = Object.assign({}, recompTurned)
            turned[project] = on
            recompTurned = turned
            if (on && !recompInfo(project).installed)
                downloadRecomp(project)
            recompChanged()
        }
        function setRecompOnMenu(project, shown) {
            var menu = Object.assign({}, recompMenu)
            menu[project] = shown
            recompMenu = menu
            recompChanged()
        }
        // SF3comp's and Spelunkomp's pages beside it, as the app's projects
        // have them, neither installed: SF3comp not offered on the Pi
        // (recompSiblings' sf3comp changed by a test), the downloads asked
        // for each in recompAsked.
        readonly property var recompIds: ["cps2recomp", "sf3comp", "spelunkomp"]
        property var recompSiblings: ({})
        readonly property var recompSiblingsAtFirst: ({
            sf3comp: { name: "SF3comp", license: "GPL-3.0", size: "some 360 MB", repo: "tmcleroy/sf3comp",
                       about: "Native ports of Capcom's CPS-3 arcade games (Street Fighter III, JoJo's Bizarre Adventure and Red Earth)",
                       offered: true, installed: false, canDownload: true, pinned: "0.2.0-beta.2",
                       archive: "SF3comp-linux-x86_64.tar.gz", folder: "/data/arcade/sf3comp" },
            spelunkomp: { name: "Spelunkomp", license: "GPL-3.0", size: "some 340 MB", repo: "tmcleroy/spelunkomp",
                          about: "Native ports of arcade shooting games by Cave, Toaplan, Psikyo, Taito and others",
                          offered: true, installed: false, canDownload: true, pinned: "0.7.0-beta.1",
                          archive: "Spelunkomp-linux-arm64.tar.gz", folder: "/data/arcade/spelunkomp" }
        })
        property var recompAsked: []
        function recompInfo(project) {
            var info = recompSiblings[project] ? Object.assign({}, recompSiblings[project])
                     : project !== "cps2recomp" ? null
                     : Object.assign({}, recompProject, recomp, { downloading: recompDownloading, progress: recompProgress,
                                                                  message: recompMessage, removing: recompRemoving })
            return !info ? ({}) : Object.assign(info, recompAsk(info), {
                on: recompTurned[project] !== undefined ? recompTurned[project] : !!info.installed,
                onMenu: recompMenu[project] === true })
        }
        function downloadRecomp(project) {
            recompAsked = recompAsked.concat([project])
            if (project !== "cps2recomp")
                return
            recompDownloads++
            recompDownloading = true
            recompProgress = 30
            recompChanged()
        }
        function removeRecomp(project) {
            if (project !== "cps2recomp")
                return
            recompRemovals++
            recompRemoving = true
            recompChanged()
        }
        function engineName(engine) {
            return engine === "cps2recomp" ? "CPS-2 Recomp" : engine === "sf3comp" ? "SF3comp"
                 : engine === "spelunkomp" ? "Spelunkomp" : engine === "fbneo" ? "FinalBurn Neo"
                 : engine === "mame" ? "MAME" : ""
        }
        // fbneo's own change signal stands for the backend's fbneoChanged().
        property int downloads: 0
        function fbneoInfo() { return fbneo }
        // The Game Pictures page, and the look through every game for them
        // (picturesProgress, as the backend's property).
        property var picturesProgress: ({ active: false })
        // What picturesInfo() answers (not "pictures": picturesChanged is a
        // game's signal above).
        property var pictureInfo: ({ games: 0, withPictures: 0, achievements: true, snaps: true, key: "none", writable: true })
        property int pictureDownloads: 0
        function picturesInfo() { return pictureInfo }
        function downloadPictures() {
            pictureDownloads++
            picturesProgress = { active: true, source: "RetroAchievements", done: 0, total: 0, asked: 0, failed: 0,
                                 again: false, result: "" }
        }
        // The Check ROMs page: what romCheckInfo() answers, and the check
        // under way (romCheckProgress, as the backend's property).
        property var romCheckProgress: ({ active: false, result: "" })
        property var romInfo: ({ checked: "", games: 0, complete: 0, fbneoOnly: 0, mameOnly: 0, incomplete: 0, unchecked: 0 })
        property int romChecks: 0
        function romCheckInfo() { return romInfo }
        function checkRoms() {
            romChecks++
            romCheckProgress = { active: true, stage: "Archives", done: 0, total: 0, held: false, result: "" }
        }
        function fbneoLicenseText() { return "You may freely use, modify, and distribute FB Neo." }
        function downloadFbneo() { downloads++; fbneoDownloading = true; fbneoProgress = 40; fbneoChanged() }
        // The Favorites page: how many there are, the file, and what
        // Export and Import were asked.
        property int favoriteCount: 2
        property var favoriteFiles: []
        function favoritesCount() { return favoriteCount }
        function favoritesFile() { return "/media/OSD-OS/Games/Arcade/osdos-favorites.txt" }
        function exportFavorites() { favoriteFiles = favoriteFiles.concat(["export"]); return { message: "2 written" } }
        function importFavorites() { favoriteFiles = favoriteFiles.concat(["import"]); favoriteCount = 3; return { message: "1 added" } }
        // Back to OSD/OS's Version, as many times as it was asked for.
        property int ownFbneos: 0
        function useOwnFbneo() { ownFbneos++ }
        function downloadRetroArch() {
            retroarchDownloads++; retroarchDownloading = true; retroarchProgress = 35; fbneoChanged()
        }
        property string achievementsUser: ""
        property string achievementsState: "none"
        property string achievementsMessage: ""
        property bool achievementsKey: false
        property bool achievementsKeyRefused: false
        property bool achievementsKeyWorks: false
        property var signIns: []
        property string keyGiven: ""
        property int keyChecks: 0
        function checkAchievementsKey() { keyChecks++ }
        signal achievementsChanged()
        // Online Play: the sets that can be hosted, the rooms joined, the
        // games hosted and the lobby's reads.
        property var hostable: []
        property var joined: []
        property var hosted: []
        property int roomReads: 0
        signal roomsChanged()
        function canHost(set) { return hostable.indexOf(set) >= 0 }
        function refreshRooms() { roomReads++ }
        function joinRoom(id, password) { joined = joined.concat([id]); return given(password) }
        function hostGame(set, password) { hosted = hosted.concat([set]); return given(password) }
        // The password each room was joined, and each game hosted, with, in
        // turn, online and on the local network: "" for none.
        property var passwords: []
        function given(password) {
            passwords = passwords.concat([password || ""])
            running = playResult
            return playResult
        }
        // The whole lobby, as lobby() gives it, kept where a page sees it
        // change only on roomsChanged(), as with the backend's; and whether
        // Online Play is on.
        property var lobbyStore: ({ data: { state: "loading", problem: "", rooms: [] } })
        function lobby() { return lobbyStore.data }
        function setLobby(data) { lobbyStore.data = data }
        // LAN Play: the sets that can be hosted on the local network, the
        // rooms there joined, the games hosted there and the network's reads.
        property var lanHostable: []
        property var lanJoined: []
        property var lanHosted: []
        property int lanReads: 0
        function canHostLan(set) { return lanHostable.indexOf(set) >= 0 }
        function refreshLanRooms() { lanReads++ }
        // The warning of this machine's link to the network, by the room
        // asked of (-1 hosting), and Host LAN Game's advice for a game: ""
        // for none, as for one hosted in a recomp engine.
        property string linkWarning: ""
        property var linkAsked: []
        property string advice: ""
        function lanLinkWarning(room) { linkAsked = linkAsked.concat([room]); return linkWarning }
        function hostAdvice(set) { return netEngine(set, true) === "fbneo" ? advice : "" }
        // The layout a game hosted plays with: RetroArch's own.
        function onlineLayout(set, hosting, lan) { return lan ? "panel" : "classic" }
        // The engine a game is played in over the network (netEngine()): its
        // recomp engine's, else FinalBurn Neo's. What Host Password does for
        // a game, by set (hostPassword(): taken, note), else as RetroArch
        // takes one. A recomp engine's rooms' info by id (recompRoom()),
        // kept where a page sees it change only on roomsChanged() and
        // lanRoomsChanged(), as with the backend's.
        function netEngine(set, lan) {
            var engine = engineOf(set)
            return recompIds.indexOf(engine) >= 0 ? engine : "fbneo"
        }
        property var passwordNotes: ({})
        function hostPassword(set) { return passwordNotes[set] || { taken: true, note: "" } }
        property var recompStore: ({ data: {} })
        function recompRoom(id, lan) { return recompStore.data[id] || {} }
        signal lanRoomsChanged()
        // A LAN game that isn't here made ready (lanGame()), by its room's
        // id: how each stands, how far one has come, and the ones asked for
        // and given up on. As with the backend's, a page sees them change
        // only on their signals.
        property var lanGameStore: ({ games: {}, progress: { received: 0, total: 0 } })
        property var lanGot: []
        property int lanStops: 0
        property bool lanGetResult: true
        function lanGame(id) { return lanGameStore.games[id] || { state: "gone" } }
        function lanGameProgress() { return lanGameStore.progress }
        function getLanGame(id) { lanGot = lanGot.concat([id]); return lanGetResult }
        function stopLanGame() { lanStops++ }
        signal lanGameChanged()
        signal lanGameProgressChanged()
        // The game as it goes on: what is other than before.
        function setLanGame(id, with_) {
            lanGameStore.games[id] = Object.assign({}, lanGameStore.games[id] || {}, with_)
            lanGameChanged()
        }
        // What LAN Games says while it has no game, and what any other filter
        // says with nothing on it (filterStatus(): LAN Games as lanStatus()).
        property var lanState: ({})
        property var filterStates: ({})
        function lanStatus() { return lanState }
        function filterStatus(id) { return id === "lan" ? lanState : (filterStates[id] || {}) }
        function joinLanRoom(id, password) { lanJoined = lanJoined.concat([id]); return given(password) }
        function hostLanGame(set, password) { lanHosted = lanHosted.concat([set]); return given(password) }
        // Join by Code: the engines installed that join by code, what
        // lookUpCode() answers at once (codeAnswer, a lookup under way by
        // default, answered with codeLookedUp()), and the codes looked up,
        // the lookups stopped and the matches joined ("engine:CODE").
        property var codeEngineNames: ["CPS-2 Recomp", "SF3comp"]
        property var codeAnswer: ({ state: "looking", code: "K7QM2X" })
        property var codesLooked: []
        property int codeCancels: 0
        property var codesJoined: []
        signal codeLookedUp(var result)
        function codeEngines() { return codeEngineNames }
        function lookUpCode(typed) { codesLooked = codesLooked.concat([typed]); return codeAnswer }
        function cancelCodeLookup() { codeCancels++ }
        function joinCode(engine, code) {
            codesJoined = codesJoined.concat([engine + ":" + code])
            running = playResult
            return playResult
        }
        // Each game's RetroAchievements leaderboard, by set, as leaderboard()
        // gives it ("off" for any other); changed in place, so the screen
        // reads it again only on leaderboardReady().
        property var boards: ({})
        signal leaderboardReady(string set)
        function leaderboard(set) { return (engineOf(set) === "fbneo" && boards[set]) || { state: "off" } }
        function setAchievementsKey(key) {
            keyGiven = key
            achievementsKey = key !== ""
            achievementsKeyRefused = false
            achievementsKeyWorks = false
        }
        function signInAchievements(user, password) {
            signIns = signIns.concat([user + ":" + password])
            achievementsUser = user
            achievementsState = "pending"
        }
        function signOutAchievements() { achievementsUser = ""; achievementsState = "none" }
        // A game's pictures coming in, and its achievements as
        // gameAchievements() gives them (achievementsData, by set; a game
        // with none "none"); the badges downloaded (badgeFiles: a file URL
        // by name and earned) and those asked for. Changed in place, so the
        // views read them again only on gameAchievementsReady() and
        // badgesReady().
        signal picturesChanged(string set)
        property var achievementsData: ({})
        property var badgeFiles: ({})
        property var badgeAsks: []
        signal gameAchievementsReady(string set)
        signal badgesReady()
        function gameAchievements(set) { return achievementsData[set] || { state: "none" } }
        function achievementCount(set) {
            var found = gameAchievements(set)
            var list = found.achievements || []
            var earned = list.filter(function(a) { return a.earned !== "" }).length
            return { state: found.state, earned: earned, total: list.length, progress: !!found.progress }
        }
        // The sets whose pictures were wanted (wantPictures()).
        property var picturesWanted: []
        function wantPictures(set) { picturesWanted.push(set) }
        function achievementBadge(set, id, name, earned) {
            badgeAsks.push(name + (earned ? "" : "_lock"))
            return badgeFiles[name + (earned ? "" : "_lock")] || ""
        }
        function engineOf(set) {
            return engines[set] || (fbneoSets.indexOf(set) >= 0 ? "fbneo" : "mame")
        }
        // How a game in an engine is left: a recomp engine's game's way,
        // "hold" (Linux), "menu" (elsewhere) or "quit" (programs with no
        // menu), by recompWay.
        property string recompWay: "hold"
        function wayBack(engine) { return recompIds.indexOf(engine) >= 0 ? recompWay : "together" }
        // The times a remote's Back held ended the game (leaveGame()).
        property int leaves: 0
        function leaveGame() { leaves++ }
        // Player 1's Select / OK as the router last told it.
        property var menuSelect: []
        function setMenuSelect(inputs) { menuSelect = inputs }
        function engineChoices(set) {
            if (fbneoSets.indexOf(set) < 0)
                return [{ id: "auto", label: "Auto (MAME)", current: true }, { id: "mame", label: "MAME", current: false }]
            return [{ id: "auto", label: "Auto (FinalBurn Neo)", current: !engines[set] },
                    { id: "mame", label: "MAME", current: engines[set] === "mame" },
                    { id: "fbneo", label: "FinalBurn Neo", current: engines[set] === "fbneo" }]
        }
        function difficultyChoices(set) {
            var settings = difficultySettings[set] || []
            if (engineOf(set) !== "mame")
                return []
            var chosen = difficulties[set] || settings[0]
            return settings.map(function(name) { return { id: name, label: name, current: name === chosen } })
        }
        function monitorChoices(set) {
            var details = gameInfo[set]
            if (!details || !details.vertical)
                return []
            var chosen = monitors[set] || "default"
            return ["default", "Turned Right", "Turned Left"].map(function(id) {
                return { id: id, label: id === "default" ? "Default (Horizontal)" : id, current: id === chosen }
            })
        }
        function setMonitor(set, monitor) {
            var map = Object.assign({}, monitors)
            if (monitor === "default")
                delete map[set]
            else
                map[set] = monitor
            monitors = map
        }
        function setDifficulty(set, name) {
            var map = Object.assign({}, difficulties)
            map[set] = name
            difficulties = map
        }
        function setEngine(set, engine) {
            engineChoicesMade = engineChoicesMade.concat([set + "=" + engine])
            var map = Object.assign({}, engines)
            if (engine === "auto")
                delete map[set]
            else
                map[set] = engine
            engines = map
        }
    }

    // InputManager: player 1's pad, a JAMMA stick, its buttons' labels and
    // its Arcade Buttons' (Coin arcadeCoin's), and its page's rows: its
    // Select / OK on its buttons 1 and 3 ("a" and "x").
    QtObject {
        id: inputManager
        property var players: [{ player: 1, key: "", name: "OSD/OS JAMMA P1", playing: "pad-0600aaaa", connected: true }]
        property string arcadeCoin: "COIN"
        property bool noBack: false
        function padHas(key, token) { return !(noBack && token === "back") }
        function controllerPage(key) {
            if (key !== "pad-0600aaaa") return ({ key: key, rows: [] })
            return { key: key, rows: [{ action: "up", inputs: [{ input: "dpup", label: "UP" }] },
                                      { action: "select", inputs: [{ input: "a", label: "1" }, { input: "x", label: "3" }] }] }
        }
        function buttonLabel(key, token) {
            if (key !== "pad-0600aaaa") return ""
            return token === "back" ? "COIN" : token === "start" ? "START" : ""
        }
        function arcadeLabel(key, input) {
            if (key !== "pad-0600aaaa") return ""
            return input === "coin" ? arcadeCoin : input === "start" ? "START" : ""
        }
    }

    // The High Scores module's backend, as the Arcade screen asks it: its
    // tables once it has read what it keeps.
    QtObject {
        id: highScoresBackend
        property bool reading: false
        property bool loaded: false
        property int refreshes: 0
        property var tables: ({})
        function refresh() { refreshes++; loaded = true }
        function topEntries(set, count) { return loaded ? (tables[set] || []).slice(0, count) : [] }
    }

    QtObject {
        id: idleTracker
        property int resets: 0
        function resetActivity() { resets++ }
    }

    // AppCore's lists and settings, for Recently Played and the options, and
    // the module's settings as Root.qml reads them.
    QtObject {
        id: appCore
        property var added: []
        property var lastAdded: null
        property var settings: ({})
        property var saved: ({})
        function get_settings() { return { modules: { "com.osdos.arcade": settings } } }
        function get_module_info(id) { return { name: "Arcade", icon: "" } }
        function add_to_list(module, list, entry, limit) {
            added = added.concat([[module, list, entry.path]])
            lastAdded = entry
            return true
        }
        function get_list(module, list) { return [] }
        function list_contains(module, list, path) { return false }
        function get_setting(module, key) { return saved[key] }
        // The module's settings as its manifest has them, the rows the
        // views read of it: Game Pictures' own, Source.
        property var schema: [{ key: "game_pictures", type: "module_view", settings: [
            { key: "pictures_source", label: "Source", type: "list_single",
              options: [["Both", "RetroAchievements, then progetto-SNAPS"], ["RetroAchievements", "RetroAchievements"],
                        ["progetto-SNAPS", "progetto-SNAPS"], ["Off", "Off"]],
              default: "RetroAchievements, then progetto-SNAPS",
              description: "Where a game's pictures are downloaded from\n[BOTH] RetroAchievements' first  [RETROACHIEVEMENTS] Its own alone  [OFF] None downloaded" }] }]
        function get_module_settings_schema(id) { return id === "com.osdos.arcade" ? schema : [] }
        function save_setting(module, key, value) {
            var all = Object.assign({}, saved)
            all[key] = value
            saved = all
            return true
        }
        function is_module_enabled(id) { return false }
        // How to put a program on, for the system (util/InstallHint.h).
        function installHint(program) { return "On Test OS: install " + program }
    }

    // The router's own: MAME's state read again as it changes.
    Connections {
        target: arcadeBackend
        function onMameChanged() { moduleRoot.mameRevision++ }
    }

    Loader {
        id: loader
        anchors.fill: parent
        focus: true
    }
    property var navigations: []
    property int backs: 0
    Connections {
        target: loader.item
        ignoreUnknownSignals: true
        function onNavigateTo(path, params) {
            root.navigations = root.navigations.concat([{ path: path, params: params }])
        }
        function onGoBack() { root.backs++ }
    }

    TestCase {
        name: "ArcadeViews"
        when: windowShown

        function init() {
            arcadeBackend.running = false
            arcadeBackend.played = true
            arcadeBackend.scanning = false
            arcadeBackend.reading = false
            arcadeBackend.awaited = []
            arcadeBackend.problem = ""
            arcadeBackend.folderReadable = true
            arcadeBackend.playResult = true
            arcadeBackend.error = ""
            arcadeBackend.preparing = ""
            arcadeBackend.started = []
            arcadeBackend.leaves = 0
            arcadeBackend.menuSelect = []
            arcadeBackend.entries = {
                "top": [{ name: "Recently Played", path: "recent", isFolder: true },
                        { name: "Favorites", path: "favorites", isFolder: true },
                        { name: "All Games", path: "all", isFolder: true }],
                "recent": [],
                "favorites": [root.game("pacman", "Pac-Man (Midway)", "1980\nNamco\n2 players\npacman.zip")],
                "all": [root.game("galaga", "Galaga (Namco rev. B)", "1981\nNamco\n2 players\ngalaga.zip"),
                        root.game("pacman", "Pac-Man (Midway)", "1980\nNamco\n2 players\npacman.zip")]
            }
            inputManager.players = [{ player: 1, key: "", name: "OSD/OS JAMMA P1", playing: "pad-0600aaaa", connected: true }]
            inputManager.arcadeCoin = "COIN"
            inputManager.noBack = false
            moduleRoot.screen = "Original"
            root.hintBar = true
            root.helpLine = true
            moduleRoot.startFilter = "all"
            moduleRoot.infoBackground = 100
            moduleRoot.listStyle = "Curved"
            moduleRoot.border = true
            moduleRoot.screenAdjustment = { top: 0, bottom: 0, left: 0, right: 0 }
            moduleRoot.credits = 0
            moduleRoot.freePlay = false
            arcadeBackend.credited = []
            arcadeBackend.fbneoSets = []
            arcadeBackend.engines = {}
            arcadeBackend.engineChoicesMade = []
            arcadeBackend.difficultySettings = {}
            arcadeBackend.difficulties = {}
            arcadeBackend.monitors = {}
            arcadeBackend.fbneo = { retroarch: "/usr/bin/retroarch", core: "", coreDate: "", downloaded: false,
                                    games: 0, license: "", canDownload: true, canDownloadRetroarch: false,
                                    retroarchDownloadVersion: "1.20.0", retroarchDownloaded: false }
            arcadeBackend.fbneoDownloading = false
            arcadeBackend.fbneoProgress = 0
            arcadeBackend.fbneoMessage = ""
            arcadeBackend.downloads = 0
            arcadeBackend.ownFbneos = 0
            arcadeBackend.favoriteCount = 2
            arcadeBackend.favoriteFiles = []
            arcadeBackend.retroarchDownloading = false
            arcadeBackend.retroarchProgress = 0
            arcadeBackend.retroarchMessage = ""
            arcadeBackend.retroarchDownloads = 0
            arcadeBackend.mame = { mame: "/usr/games/mame", downloaded: false, canDownload: false, plugins: true,
                                   pluginsFolder: "/usr/share/games/mame/plugins" }
            arcadeBackend.mameDownloading = false
            arcadeBackend.mameProgress = 0
            arcadeBackend.mameMessage = ""
            arcadeBackend.mameDownloads = 0
            arcadeBackend.achievementsUser = ""
            arcadeBackend.achievementsState = "none"
            arcadeBackend.achievementsMessage = ""
            arcadeBackend.achievementsKey = false
            arcadeBackend.achievementsKeyRefused = false
            arcadeBackend.achievementsKeyWorks = false
            arcadeBackend.signIns = []
            arcadeBackend.keyGiven = ""
            arcadeBackend.keyChecks = 0
            arcadeBackend.boards = {}
            arcadeBackend.achievementsData = {}
            arcadeBackend.badgeFiles = {}
            arcadeBackend.badgeAsks = []
            arcadeBackend.picturesWanted = []
            root.statusIcons = []
            arcadeBackend.hostable = []
            arcadeBackend.joined = []
            arcadeBackend.hosted = []
            arcadeBackend.roomReads = 0
            arcadeBackend.lobbyStore = { data: { state: "loading", problem: "", rooms: [] } }
            arcadeBackend.lanHostable = []
            arcadeBackend.linkWarning = ""
            arcadeBackend.linkAsked = []
            arcadeBackend.advice = ""
            arcadeBackend.lanJoined = []
            arcadeBackend.lanHosted = []
            arcadeBackend.lanGameStore = { games: {}, progress: { received: 0, total: 0 } }
            arcadeBackend.lanGot = []
            arcadeBackend.lanStops = 0
            arcadeBackend.lanGetResult = true
            arcadeBackend.passwordNotes = {}
            arcadeBackend.recompStore = { data: {} }
            arcadeBackend.codeEngineNames = ["CPS-2 Recomp", "SF3comp"]
            arcadeBackend.codeAnswer = { state: "looking", code: "K7QM2X" }
            arcadeBackend.codesLooked = []
            arcadeBackend.codeCancels = 0
            arcadeBackend.codesJoined = []
            arcadeBackend.passwords = []
            moduleRoot.netplayPassword = ""
            arcadeBackend.lanReads = 0
            arcadeBackend.lanState = { name: "No LAN Games",
                                       detail: "No one on this network hosts a game you have: host one from a game's options" }
            arcadeBackend.filterStates = {}
            arcadeBackend.recompSiblings = JSON.parse(JSON.stringify(arcadeBackend.recompSiblingsAtFirst))
            arcadeBackend.recompAsked = []
            arcadeBackend.pendingFilters = []
            arcadeBackend.searchWords = ""
            arcadeBackend.searches = []
            arcadeBackend.favorites = ["galaga", "sf2"]
            arcadeBackend.filterList = [
                { id: "all", name: "All Games",
                  sets: ["sf2", "1942", "avsp", "bublbobl", "dkong", "ffight", "galaga", "kinst", "mslug",
                         "pacman", "rtype", "tmnt", "xmen6p", "zerowing", "dino"] },
                { id: "favorites", name: "Favorites", sets: ["galaga", "sf2"] },
                { id: "genres/Fighting", name: "Fighting", sets: ["kinst", "sf2"] },
                { id: "players/6", name: "6 Players", sets: ["xmen6p"] }
            ]
            arcadeBackend.gameInfo = {
                "sf2": { set: "sf2", title: "Street Fighter II", name: "Street Fighter II: The World Warrior (World 910522)",
                         system: "CPS-1", maker: "Capcom", year: "1991", players: 2, playTime: 5400, picture: "",
                         vertical: false },
                "1942": { set: "1942", title: "1942", name: "1942 (Revision B)", system: "1942", maker: "Capcom",
                          year: "1984", players: 2, playTime: 0, picture: "", vertical: true },
                "galaga": { set: "galaga", title: "Galaga", name: "Galaga (Namco rev. B)", system: "GALAGA",
                            maker: "Namco", year: "1981", players: 2, playTime: 59, picture: "", vertical: true }
            }
            highScoresBackend.refreshes = 0
            highScoresBackend.loaded = false
            highScoresBackend.tables = {
                "sf2": [{ rank: "1ST", score: "110,000", name: "RYU" }, { rank: "2ND", score: "90,000", name: "KEN" },
                        { rank: "3RD", score: "70,000", name: "CHN" }, { rank: "4TH", score: "50,000", name: "GUY" },
                        { rank: "5TH", score: "30,000", name: "DAN" }]
            }
            idleTracker.resets = 0
            appCore.added = []
            appCore.lastAdded = null
            appCore.settings = {}
            appCore.saved = {}
            root.navigations = []
            root.backs = 0
            root.changesDeferred = false
        }

        function cleanup() {
            loader.source = ""
            root.menuLayout = "Standard"
            // The 640×480 screen the other tests are on, in the stand-in's
            // font (Join by Code's test on JAMMA screens changes them).
            root.width = 640
            root.height = 480
            root.px = 2
            root.framed = false
            root.setFrame([], 0, false, false)
            root.globalFont = "monospace"
            root.leavingBarred = false
            moduleRoot.attractMode = "Off"
            moduleRoot.attractAfter = 60
        }

        function open(view, params) {
            loader.setSource(Qt.resolvedUrl("../../modules/arcade/views/" + view), { navParams: params || {} })
            verify(loader.item !== null, "loaded " + view)
            loader.item.forceActiveFocus()
            return loader.item
        }

        // The text item showing this, or with exact, showing it alone.
        function findText(item, text, exact) {
            if (item.text !== undefined && item.visible
                    && (exact ? String(item.text) === text : String(item.text).indexOf(text) >= 0))
                return item
            for (var i = 0; i < item.children.length; i++) {
                var found = findText(item.children[i], text, exact)
                if (found)
                    return found
            }
            return null
        }

        // A game chosen in the tree plays.
        function test_choose() {
            var games = open("Games.qml")
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)   // All Games
            keyClick(Qt.Key_Right)  // into it, on Galaga
            // The line under the tree says what the game is.
            verify(findText(games, "1981") !== null)
            keyClick(Qt.Key_Down)   // Pac-Man
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            var nav = root.navigations[0]
            compare(nav.path, "Play.qml")
            compare(nav.params.game, "pacman")
            compare(nav.params.title, "Pac-Man (Midway)")
            // The tree, under the game, still on it.
            verify(findText(games, "1980") !== null)
        }

        // Under Cabinet Lock, with the Arcade the start module, back from
        // its first view goes nowhere: neither screen offers it there, the
        // tree still in a folder, where back goes up.
        function test_cabinetLockBack() {
            root.leavingBarred = true
            var screen = openScreen()
            tryVerify(function() { return screen.currentSet === "sf2" })
            verify(findText(screen, "[5]:COIN [ENTER]:PLAY HOLD:OPTIONS", true) !== null)
            compare(findText(screen, ":BACK"), null)
            loader.source = ""
            var games = open("Games.qml")
            verify(findText(games, ":NAVIGATE") !== null)
            compare(findText(games, ":BACK"), null)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)   // All Games
            keyClick(Qt.Key_Right)  // into it
            verify(findText(games, "[ESC]:BACK ") !== null)
            loader.source = ""
            // No games: nothing to say, and no bar drawn for it (not an
            // empty strip).
            var listed = arcadeBackend.filterList
            arcadeBackend.filterList = []
            screen = openScreen()
            verify(findText(screen, "No games found") !== null)
            var bar = null
            for (var i = 0; i < screen.children.length; i++) {
                if (screen.children[i].frameRole === "hints")
                    bar = screen.children[i]
            }
            verify(bar !== null)
            compare(bar.text, "")
            compare(bar.opacity, 0)
            loader.source = ""
            arcadeBackend.filterList = listed
            root.leavingBarred = false
            games = open("Games.qml")
            verify(findText(games, "[ESC]:BACK ") !== null)
        }

        // What stands in the way comes first in the line under the tree,
        // with how to put MAME on for this system, on both screens.
        function test_problem() {
            arcadeBackend.problem = "MAME is not installed"
            var games = open("Games.qml")
            verify(findText(games, "MAME is not installed. On Test OS: install mame") !== null)
            loader.source = ""
            var screen = openScreen()
            verify(findText(screen, "MAME is not installed. On Test OS: install mame") !== null)
            loader.source = ""
            arcadeBackend.problem = "MAME could not list the games"
            games = open("Games.qml")
            verify(findText(games, "MAME could not list the games", true) !== null)
        }

        // An empty folder says where the games go; what stands in the way of
        // the list comes first (how to put MAME on under it), and a folder
        // that can't be read is all.
        function test_empty() {
            arcadeBackend.entries = { "top": [] }
            var games = open("Games.qml")
            tryVerify(function() { return findText(games, "No games found") !== null })
            verify(findText(games, "Put MAME's ROM sets") !== null)
            // The folder as it is written, not in capitals.
            var folder = findText(games, "/media/OSD-OS/Games/Arcade", true)
            verify(folder !== null)
            compare(folder.font.capitalization, Font.MixedCase)
            compare(findText(games, "On Test OS"), null)
            arcadeBackend.problem = "MAME is not installed"
            verify(findText(games, "MAME is not installed", true) !== null)
            verify(findText(games, "On Test OS: install mame", true) !== null)
            verify(findText(games, "Put MAME's ROM sets") !== null)
            // On a system that can download MAME (Windows): the screen says
            // select does, select starts it, and the line follows it.
            compare(findText(games, "DOWNLOAD MAME"), null)
            arcadeBackend.mame = { mame: "", downloaded: false, canDownload: true, downloadVersion: "0.276",
                                   plugins: false, pluginsFolder: "" }
            tryVerify(function() { return findText(games, "DOWNLOAD MAME") !== null }, 1000)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.mameDownloads, 1)
            tryVerify(function() { return findText(games, "Downloading MAME… 20%") !== null }, 1000)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.mameDownloads, 1)
            arcadeBackend.mameDownloading = false
            arcadeBackend.mameMessage = "github.com answered 404"
            tryVerify(function() { return findText(games, "The download failed: github.com answered 404") !== null }, 1000)
            arcadeBackend.mameMessage = ""
            arcadeBackend.problem = "The games folder can't be read: /media/usb/MAME"
            arcadeBackend.folderReadable = false
            verify(findText(games, "The games folder can't be read") !== null)
            compare(findText(games, "On Test OS"), null)
            compare(findText(games, "Put MAME's ROM sets"), null)
        }

        // A set that isn't a game says why.
        function test_unknown() {
            arcadeBackend.entries = {
                "top": [{ name: "Not Recognized", path: "unknown", isFolder: true }],
                "unknown": [{ name: "DKONG.ZIP", path: "unknown:dkong", isFolder: false, kind: "unknown",
                              detail: "MAME looks for dkong.zip, in lower case\nRename the file to dkong.zip" }]
            }
            var games = open("Games.qml")
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "MAME looks for dkong.zip") !== null })
        }

        // The startup favourite plays at once, from Favorites.
        function test_startup() {
            var games = open("Games.qml", { startupPlay: { name: "Pac-Man (Midway)", path: "game:pacman" } })
            tryVerify(function() { return root.navigations.length === 1 })
            var nav = root.navigations[0]
            compare(nav.params.game, "pacman")
            // The tree there as it plays, in Favorites, its line on the game.
            verify(findText(games, "Favorites", true) !== null)
            verify(findText(games, "1980") !== null)
            // With Online Play and LAN Play on, their folders come first:
            // Favorites is wherever the backend lists it, not the second row.
            loader.source = ""
            root.navigations = []
            arcadeBackend.entries["top"] = [{ name: "Online Games", path: "online", isFolder: true },
                                            { name: "LAN Games", path: "lan", isFolder: true }]
                                           .concat(arcadeBackend.entries["top"])
            games = open("Games.qml", { startupPlay: { name: "Pac-Man (Midway)", path: "game:pacman" } })
            tryVerify(function() { return root.navigations.length === 1 })
            nav = root.navigations[0]
            compare(nav.params.game, "pacman")
            verify(findText(games, "1980") !== null)
            // The tree itself on Favorites' row, under the game.
            var tree = null
            for (var i = 0; i < games.children.length && !tree; ++i) {
                if (games.children[i].trailState !== undefined)
                    tree = games.children[i]
            }
            var trail = tree.trailState()
            compare(trail[0].sel, 3)
            compare(trail[1].path, "favorites")
        }

        // A recomp engine's row on the main menu (Show on Main Menu): the
        // Arcade opened on its list, whatever Start Filter says, and the
        // backend told whose it is until the module is left; the original
        // screen opened in its folder, with back leading to the first one,
        // once its games are in, and left alone where a key was quicker.
        function test_menuList() {
            appCore.settings = { screen: "Arcade", start_filter: "favorites" }
            arcadeBackend.filterList = arcadeBackend.filterList.concat([{ id: "cps2recomp", name: "CPS-2 Recomp", sets: ["sf2"] }])
            var router = open("Root.qml", { engineList: "cps2recomp" })
            compare(router.startFilter, "cps2recomp")
            compare(arcadeBackend.menuList, "cps2recomp")
            compare(shown(router).filterId, "cps2recomp")
            loader.source = ""
            compare(arcadeBackend.menuList, "")
            router = open("Root.qml")
            compare(router.startFilter, "favorites")
            compare(arcadeBackend.menuList, "")
            loader.source = ""

            var treeOf = function(games) {
                for (var i = 0; i < games.children.length; ++i) {
                    if (games.children[i].trailState !== undefined)
                        return games.children[i]
                }
                return null
            }
            var paths = function(games) { return treeOf(games).trailState().map(function(level) { return level.path }) }
            appCore.settings = { screen: "Original" }
            var before = arcadeBackend.entries["top"]
            var engine = { name: "CPS-2 Recomp", path: "cps2recomp", isFolder: true }
            arcadeBackend.entries["cps2recomp"] = [{ name: "Street Fighter II", path: "game:sf2", isFolder: false, game: "sf2" }]
            arcadeBackend.entries["top"] = before.concat([engine])
            var games = shown(open("Root.qml", { engineList: "cps2recomp" }))
            tryVerify(function() { return paths(games).join() === "top,cps2recomp" }, 1000)
            verify(findText(games, "Street Fighter II", true) !== null)
            compare(treeOf(games).trailState()[0].sel, before.length)
            keyClick(Qt.Key_Escape)
            compare(paths(games), ["top"])
            compare(root.backs, 0)
            arcadeBackend.entriesReady("top")
            compare(paths(games), ["top"])
            loader.source = ""

            // Its sets still being checked: once they are in.
            arcadeBackend.entries["top"] = before
            games = shown(open("Root.qml", { engineList: "cps2recomp" }))
            wait(50)
            compare(paths(games), ["top"])
            arcadeBackend.entries["top"] = before.concat([engine])
            arcadeBackend.entriesReady("top")
            compare(paths(games), ["top", "cps2recomp"])
            loader.source = ""
            arcadeBackend.entries["top"] = before
            games = shown(open("Root.qml", { engineList: "cps2recomp" }))
            keyClick(Qt.Key_Down)
            arcadeBackend.entries["top"] = before.concat([engine])
            arcadeBackend.entriesReady("top")
            compare(paths(games), ["top"])
            loader.source = ""
            arcadeBackend.entries["top"] = before
            delete arcadeBackend.entries["cps2recomp"]
        }

        // While the folder is read, the startup favourite waits for it, on
        // both screens; then it plays.
        function test_startupWaitsForFolder() {
            arcadeBackend.reading = true
            open("Games.qml", { startupPlay: { name: "Pac-Man (Midway)", path: "game:pacman" } })
            wait(100)
            compare(root.navigations, [])
            arcadeBackend.reading = false
            tryVerify(function() { return root.navigations.length === 1 })
            compare(root.navigations[0].params.game, "pacman")
            loader.source = ""
            root.navigations = []
            arcadeBackend.reading = true
            openScreen({ startupPlay: { name: "Street Fighter II", path: "game:sf2" } })
            wait(100)
            compare(root.navigations, [])
            arcadeBackend.reading = false
            tryVerify(function() { return root.navigations.length === 1 })
            compare(root.navigations[0].params.game, "sf2")
        }

        // Nor before the recomp engines have said whether one plays it, on
        // both screens; then it plays, or once they have taken too long.
        function test_startupWaitsForEngines() {
            var screens = [["Games.qml", "Pac-Man (Midway)", "pacman"], ["ArcadeScreen.qml", "Street Fighter II", "sf2"]]
            for (var i = 0; i < screens.length; ++i) {
                var entry = { name: screens[i][1], path: "game:" + screens[i][2] }
                for (var late = 0; late < 2; ++late) {
                    loader.source = ""
                    root.navigations = []
                    arcadeBackend.reading = true
                    arcadeBackend.awaited = [screens[i][2]]
                    var view = i === 0 ? open("Games.qml", { startupPlay: entry }) : openScreen({ startupPlay: entry })
                    var limit = findChild(view, "startupLimit")
                    verify(limit.interval <= 5000)
                    limit.interval = late ? 100 : 5000
                    arcadeBackend.reading = false
                    // One engine of two done.
                    arcadeBackend.recompChanged()
                    wait(late ? 0 : 200)
                    compare(root.navigations, [])
                    verify(limit.running)
                    if (!late) {
                        arcadeBackend.awaited = []
                        arcadeBackend.recompChanged()
                    }
                    tryVerify(function() { return root.navigations.length === 1 })
                    compare(root.navigations[0].params.game, screens[i][2])
                    verify(!limit.running)
                    arcadeBackend.recompChanged()
                    compare(root.navigations.length, 1)
                }
            }
        }

        // How to come back, then MAME has the screen and every key is kept
        // from the menus until the game ends, then back to the list.
        function test_play() {
            arcadeBackend.played = false
            inputManager.arcadeCoin = "6"
            var play = open("Play.qml", { game: "galaga", title: "Galaga (Namco rev. B)" })
            // Off line, its Arcade Buttons' Coin and Start.
            compare(play.exitKeys, "6 + START")
            verify(findText(play, "Press 6 + START together") !== null)
            compare(play.phase, "opening")
            verify(!findChild(play, "gameLoading").visible)
            // The first game this run waits for that to be read.
            wait(500)
            compare(arcadeBackend.started, [])
            tryCompare(play, "phase", "running", 3000)
            compare(arcadeBackend.started, ["galaga"])
            keyClick(Qt.Key_Escape)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(root.backs, 0)
            compare(play.phase, "running")
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            compare(root.backs, 1)
        }

        // A remote's Back held for two seconds while the game runs ends it;
        // a press, or the keys a game takes, don't.
        function test_remoteBack() {
            var play = open("Play.qml", { game: "galaga", title: "Galaga" })
            tryCompare(play, "phase", "running", 3000)
            keyClick(Qt.Key_Back)
            wait(2200)
            compare(arcadeBackend.leaves, 0)
            keyPress(Qt.Key_Escape)
            wait(2200)
            keyRelease(Qt.Key_Escape)
            compare(arcadeBackend.leaves, 0)
            keyPress(Qt.Key_Back)
            tryCompare(arcadeBackend, "leaves", 1, 3000)
            keyRelease(Qt.Key_Back)
            compare(root.backs, 0)
        }

        // So it does with Start Info Screen off, the game played straight
        // from the list.
        function test_remoteBackFromList() {
            var router = openRoot({ screen: "Arcade", start_info: false })
            router.playGame({ game: "galaga", title: "Galaga" })
            tryCompare(arcadeBackend, "running", true, 3000)
            keyClick(Qt.Key_Back)
            wait(2200)
            compare(arcadeBackend.leaves, 0)
            keyPress(Qt.Key_Back)
            tryCompare(arcadeBackend, "leaves", 1, 3000)
            keyRelease(Qt.Key_Back)
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
        }

        // Without a controller, Esc.
        function test_keyboardOnly() {
            inputManager.players = []
            var play = open("Play.qml", { game: "galaga", title: "Galaga" })
            compare(play.exitKeys, "")
            verify(findText(play, "Press Esc on a keyboard") !== null)
        }

        // A game MAME ended with an error says why, and what MAME printed.
        function test_failed() {
            var play = open("Play.qml", { game: "mslug", title: "Metal Slug" })
            tryCompare(play, "phase", "running")
            arcadeBackend.running = false
            arcadeBackend.finished(2, "failed", "Missing sp-s2.sp1, looked for in mslug.zip, neogeo.zip")
            compare(play.phase, "failed")
            verify(!findChild(play, "gameLoading").visible)
            compare(root.backs, 0)
            verify(findText(play, "Missing sp-s2.sp1") !== null)
            verify(findText(play, "NOT FOUND (tried in mslug neogeo)") !== null)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // A game joined over the network that was played, and stopped as its
        // host left: its name and that, not that it could not be played, nor
        // what RetroArch printed.
        function test_stopped() {
            var play = open("Play.qml", { game: "sf2", title: "Street Fighter II", online: { room: 7, host: "RYU" } })
            tryCompare(play, "phase", "running")
            compare(arcadeBackend.joined, [7])
            arcadeBackend.running = false
            arcadeBackend.finished(0, "stopped", "The host left the game")
            compare(play.phase, "stopped")
            verify(!findChild(play, "gameLoading").visible)
            verify(findText(play, "Street Fighter II", true) !== null)
            compare(findText(play, "Could not play"), null)
            verify(findText(play, "The host left the game", true) !== null)
            compare(findText(play, "NOT FOUND"), null)
            compare(findText(play, "Press"), null)
            verify(findText(play, "[ESC]:BACK", true) !== null)
            compare(root.backs, 0)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // One that never started, and how to put MAME, or RetroArch, on for
        // this system; nothing under another reason.
        function test_error() {
            arcadeBackend.playResult = false
            arcadeBackend.error = "MAME is not installed"
            var play = open("Play.qml", { game: "galaga", title: "Galaga" })
            tryCompare(play, "phase", "error")
            verify(!findChild(play, "gameLoading").visible)
            verify(findText(play, "On Test OS: install mame", true) !== null)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            loader.source = ""
            arcadeBackend.error = "RetroArch is not installed"
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            tryCompare(play, "phase", "error")
            verify(findText(play, "On Test OS: install retroarch", true) !== null)
            loader.source = ""
            arcadeBackend.error = "A game is still running"
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            tryCompare(play, "phase", "error")
            compare(findText(play, "On Test OS"), null)
        }

        // Back before MAME starts starts nothing.
        function test_cancel() {
            arcadeBackend.played = false
            var play = open("Play.qml", { game: "galaga", title: "Galaga" })
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            wait(1800)
            compare(arcadeBackend.started, [])
        }

        // ── The Arcade screen ────────────────────────────────────────────

        function openScreen(params) {
            moduleRoot.screen = "Arcade"
            return open("ArcadeScreen.qml", params)
        }

        // A filter's page on the arc, seven games with both bars, the filter
        // and the page in the bar, the game's high scores, maker and play time
        // in the box under its picture, its full name and the rest of what it
        // is under the list, and the screen's own hints; no letters smaller
        // than the hint bar's.
        function test_screen() {
            var screen = openScreen()
            compare(screen.filterId, "all")
            compare(screen.perPage, 7)
            compare(screen.pages, 3)
            compare(screen.currentSet, "sf2")
            verify(findText(screen, "All Games") !== null)
            verify(findText(screen, "1/3") !== null)
            verify(findText(screen, "007") !== null)
            compare(findText(screen, "008"), null)
            verify(findText(screen, "1H 30M") !== null)
            compare(screen.textSize, 18)
            compare(screen.nameSize, 20)
            // Three high scores, the High Scores module's tables read first.
            compare(screen.scores.length, 3)
            verify(findText(screen, "110,000") !== null)
            verify(findText(screen, "70,000") !== null)
            compare(findText(screen, "50,000"), null)
            compare(screen.detailRows, 1)
            verify(findText(screen, "Maker") !== null)
            verify(findText(screen, "Capcom", true) !== null)
            verify(findText(screen, "Street Fighter II: The World Warrior (World 910522)  •  1991  •  2 Players  •  CPS-1") !== null)
            verify(findText(screen, "[ESC]:BACK [5]:COIN [ENTER]:PLAY HOLD:OPTIONS") !== null)
            verify(highScoresBackend.refreshes > 0)
            // A game not played, with no table.
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "1942")
            verify(findText(screen, "No Scores Yet") !== null)
            verify(findText(screen, "Never") !== null)
            // Under a minute played is a minute.
            keyClick(Qt.Key_Right)
            compare(screen.currentSet, "galaga")
            verify(findText(screen, "1M") !== null)
        }

        // ▲ ▼ from game to game and page to page, round; ◄ ► round the
        // filters, each opening on its first game, whether or not the next
        // has the game left.
        function test_screenMove() {
            var screen = openScreen()
            keyClick(Qt.Key_Up)
            compare(screen.selected, 14)
            compare(screen.page, 2)
            verify(findText(screen, "3/3") !== null)
            verify(findText(screen, "015") !== null)
            keyClick(Qt.Key_Down)
            compare(screen.selected, 0)
            for (var i = 0; i < 10; ++i)
                keyClick(Qt.Key_Down)
            compare(screen.page, 1)
            compare(screen.currentSet, "rtype")
            // Favorites' first.
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "favorites")
            compare(screen.currentSet, "galaga")
            compare(screen.page, 0)
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "sf2")
            // Fighting has Street Fighter II too: its first all the same.
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "genres/Fighting")
            compare(screen.currentSet, "kinst")
            compare(screen.selected, 0)
            verify(findText(screen, "Fighting") !== null)
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "players/6")
            compare(screen.currentSet, "xmen6p")
            // Round to All Games, on its first, from its last page.
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "all")
            compare(screen.currentSet, "sf2")
            compare(screen.page, 0)
            keyClick(Qt.Key_Left)
            compare(screen.filterId, "players/6")
            compare(screen.currentSet, "xmen6p")
        }

        // The mouse over a row chooses its game, as ▲ ▼ do (Main.qml's
        // pointer, through Hover.js): on the arc, and on the wheel, where
        // the game comes to the row and the wheel stays; between the rows,
        // over the bar, under the options or while the screen is adjusted,
        // nothing changes.
        function test_screenHover() {
            var screen = openScreen()
            var rowOf = function(number) { return findText(screen, number).parent }
            var middle = function(item) { return item.mapToItem(root, item.width / 2, item.height / 2) }
            var hover = function(p) { Hover.follow(root, root.Window.activeFocusItem, p.x, p.y) }
            hover(middle(rowOf("003")))
            compare(screen.selected, 2)
            compare(screen.currentSet, "avsp")
            verify(screen.browsed)
            hover(middle(rowOf("003")))
            compare(screen.selected, 2)
            var two = rowOf("002"), three = rowOf("003")
            hover(two.mapToItem(root, two.width / 2, two.height + (three.y - two.y - two.height) / 2))
            compare(screen.selected, 2)
            hover(middle(findText(screen, "All Games")))
            compare(screen.selected, 2)
            // The options over the list: their answers follow the mouse, the
            // list doesn't.
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Game Details", true) !== null }, 1500)
            keyRelease(Qt.Key_Return)
            hover(middle(rowOf("001")))
            compare(screen.selected, 2)
            var details = findText(screen, "Game Details", true)
            hover(middle(details))
            compare(details.color, root.surfaceColor)
            keyClick(Qt.Key_Escape)
            // Adjusting the screen.
            loader.source = ""
            screen = openScreen({ adjust: true })
            hover(middle(rowOf("003")))
            compare(screen.selected, 0)
            // The wheel, opened with the first game in its top row.
            loader.source = ""
            moduleRoot.listStyle = "3D Curved"
            screen = openScreen()
            compare(screen.selectedRow, 0)
            var top = screen.wheelTop
            hover(middle(rowOf("003")))
            compare(screen.currentSet, "avsp")
            compare(screen.selectedRow, 2)
            compare(screen.wheelTop, top)
        }

        // COIN (MAME's 5, which a pad's Back button is here: takesCoin) buys
        // a credit, nine at most, and doesn't leave; START plays the game,
        // from where the list is; back leaves.
        function test_screenCoinStart() {
            var screen = openScreen()
            verify(screen.takesCoin)
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 1)
            verify(findText(screen, "Credit 1") !== null)
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 2)
            compare(root.backs, 0)
            for (var i = 0; i < 10; ++i)
                keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 9)
            keyClick(Qt.Key_Space)
            compare(root.navigations.length, 1)
            var nav = root.navigations[0]
            compare(nav.path, "Play.qml")
            compare(nav.params.game, "sf2")
            compare(nav.params.title, "Street Fighter II: The World Warrior (World 910522)")
            compare(screen.filterId, "all")
            compare(screen.currentSet, "sf2")
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // Attract Mode: left alone for Attract After, the screen goes through
        // its games, the next at once and every few seconds on, round from
        // the last; the first key ends it and does nothing else (select plays
        // nothing), but a coin, which goes in. Random comes to another game
        // each time. Under the options, or on Search, it never begins.
        function test_screenAttract() {
            moduleRoot.attractMode = "In Order"
            moduleRoot.attractAfter = 1
            var screen = openScreen()
            compare(screen.selected, 0)
            verify(!screen.attracting)
            tryVerify(function() { return screen.attracting }, 3000)
            tryCompare(screen, "selected", 1)
            compare(idleTracker.resets > 0, true)
            keyClick(Qt.Key_Return)
            verify(!screen.attracting)
            compare(root.navigations.length, 0)
            compare(screen.selected, 1)
            // Round from the last.
            screen.selected = screen.count - 1
            tryVerify(function() { return screen.attracting }, 3000)
            tryCompare(screen, "selected", 0)
            keyClick(Qt.Key_5)
            verify(!screen.attracting)
            compare(moduleRoot.credits, 1)
            // Random: another game.
            moduleRoot.attractMode = "Random"
            var before = screen.selected
            tryVerify(function() { return screen.attracting }, 3000)
            tryVerify(function() { return screen.selected !== before })
            keyClick(Qt.Key_Down)
            verify(!screen.attracting)
            // Under the options: nothing.
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Game Details", true) !== null }, 1500)
            keyRelease(Qt.Key_Return)
            verify(!screen.attractable)
            wait(1500)
            verify(!screen.attracting)
            keyClick(Qt.Key_Escape)
            // Off: never.
            moduleRoot.attractMode = "Off"
            verify(!screen.attractable)
        }

        // Where Attract Mode can begin the screen saver waits from the first
        // moment, not only once the screen goes through its games: with a
        // time shorter than Attract After it came up first, took the keys,
        // and Attract Mode never began. Not where it can't begin (a filter
        // of one game, the options up), nor with Attract Mode off.
        function test_screenAttractHoldsSaver() {
            moduleRoot.attractMode = "In Order"
            moduleRoot.attractAfter = 60
            var screen = openScreen()
            verify(screen.attractable)
            tryVerify(function() { return idleTracker.resets > 0 }, 1000)
            verify(!screen.attracting)
            var hold = findChild(screen, "attractHold")
            verify(hold.running)
            verify(hold.interval < 30000)
            keyClick(Qt.Key_Left)   // 6 Players, a game
            compare(screen.count, 1)
            verify(!hold.running)
            keyClick(Qt.Key_Right)
            verify(hold.running)
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Game Details", true) !== null }, 1500)
            keyRelease(Qt.Key_Return)
            verify(!hold.running)
            keyClick(Qt.Key_Escape)
            verify(hold.running)
            moduleRoot.attractMode = "Off"
            verify(!hold.running)
        }

        // A game FinalBurn Neo plays takes credits bought (COIN) as MAME's
        // do, and shows them; its options offer its engine, Auto naming
        // FinalBurn Neo, and MAME chosen there is saved for it.
        function test_screenFbneoGame() {
            arcadeBackend.fbneoSets = ["sf2"]
            var screen = openScreen()
            compare(screen.currentSet, "sf2")
            verify(screen.showsCredits)
            verify(findText(screen, "Credit 0") !== null)
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 1)
            verify(findText(screen, "Credit 1") !== null)
            moduleRoot.credits = 0
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Engine: Auto (FinalBurn Neo)") !== null }, 1500)
            keyRelease(Qt.Key_Return)
            // The last of them, round from Play.
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            // The chooser's answers as its list lays them out.
            tryVerify(function() { return findText(screen, "FinalBurn Neo", true) !== null }, 1000)
            verify(findText(screen, "Auto (FinalBurn Neo)", true) !== null)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.engineChoicesMade, ["sf2=mame"])
            tryVerify(function() { return findText(screen, "Engine: MAME") !== null }, 1000)
            keyClick(Qt.Key_Escape)
            verify(screen.activeFocus)
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 1)
            verify(findText(screen, "Credit 1") !== null)
            // A game FinalBurn Neo hasn't: no engine to choose.
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "1942")
            verify(screen.buysCredits)
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Add to Favorites") !== null }, 1500)
            keyRelease(Qt.Key_Return)
            compare(findText(screen, "Engine:"), null)
        }

        // A game's options act on the game they were opened for, though the
        // list moves under them (the folder read again): Play, Game Details
        // and what is set for it.
        function test_screenOptionsKeepTheirGame() {
            arcadeBackend.difficultySettings = { "sf2": ["Normal", "Easy", "Hard"] }
            var screen = openScreen()
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Difficulty: Normal") !== null }, 1500)
            keyRelease(Qt.Key_Return)
            compare(screen.currentSet, "sf2")
            screen.selected = 1
            compare(screen.currentSet, "1942")
            verify(findText(screen, "Difficulty: Normal") !== null)
            keyClick(Qt.Key_Return)     // Play
            compare(root.navigations.length, 1)
            compare(root.navigations[0].params.game, "sf2")
            compare(root.navigations[0].params.title, "Street Fighter II: The World Warrior (World 910522)")
        }

        // A game's options: Play first, a line the cursor passes over, then
        // what is set for it: a vertical game's monitor, which it is played
        // and hosted with, and a MAME game's difficulty from its DIP switch,
        // each chosen and kept; neither for a game without them.
        function test_screenMonitorAndDifficulty() {
            arcadeBackend.difficultySettings = { "1942": ["Normal", "Easy", "Hard"] }
            var screen = openScreen()
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Add to Favorites") !== null }, 1500)
            keyRelease(Qt.Key_Return)
            compare(screen.currentSet, "sf2")
            compare(findText(screen, "Vertical Games:"), null)      // not vertical
            compare(findText(screen, "Difficulty:"), null)   // no switch
            keyClick(Qt.Key_Escape)
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "1942")
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Game Details") !== null }, 1500)
            keyRelease(Qt.Key_Return)
            // Over the line to Game Details, and back to Play.
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(root.navigations[root.navigations.length - 1].path, "Details.qml")

            loader.source = ""
            root.navigations = []
            screen = openScreen()
            keyClick(Qt.Key_Down)
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Difficulty: Normal") !== null }, 1500)
            keyRelease(Qt.Key_Return)
            // The game's turn under the name Emulator Video gives the same
            // three, its line whole.
            verify(findText(screen, "Vertical Games: Default", true) !== null)
            verify(!findText(screen, "Vertical Games: Default", true).truncated)
            compare(findText(screen, "Monitor:"), null)
            // The last of them, round from Play: Difficulty, then Monitor.
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Hard", true) !== null }, 1000)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.difficulties["1942"], "Hard")
            // The options again, its line saying so, the cursor on it: ▲ is
            // Monitor's.
            tryVerify(function() { return findText(screen, "Difficulty: Hard") !== null }, 1000)
            keyClick(Qt.Key_Up)     // Monitor
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Turned Left", true) !== null }, 1000)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.monitors["1942"], "Turned Left")
            tryVerify(function() { return findText(screen, "Vertical Games: Turned Left") !== null }, 1000)
            // Back from the choices, none made, is the options too, and back
            // from those the list.
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Turned Right", true) !== null }, 1000)
            keyClick(Qt.Key_Escape)
            compare(findText(screen, "Turned Right", true), null)
            verify(findText(screen, "Vertical Games: Turned Left") !== null)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Easy", true) !== null }, 1000)
            keyClick(Qt.Key_Escape)
            compare(arcadeBackend.difficulties["1942"], "Hard")
            keyClick(Qt.Key_Escape)
            compare(findText(screen, "Difficulty: Hard"), null)
            verify(screen.activeFocus)
            compare(screen.currentSet, "1942")
            compare(root.navigations.length, 0)
            compare(root.backs, 0)
        }

        // The engine chosen in a game's options changes what is above its
        // line (MAME's Difficulty): the cursor stays on it, back from its
        // choices as they were made. A Host Password typed stays with the
        // options meanwhile, but goes to no game its engine hosts without
        // one.
        function test_screenOptionsKeepTheirLine() {
            arcadeBackend.fbneoSets = ["sf2"]
            arcadeBackend.engines = { "sf2": "mame" }
            arcadeBackend.difficultySettings = { "sf2": ["Normal", "Easy", "Hard"] }
            arcadeBackend.lanHostable = ["sf2"]
            var screen = openScreen()
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Engine: MAME") !== null }, 1500)
            keyRelease(Qt.Key_Return)
            verify(findText(screen, "Difficulty: Normal") !== null)
            // The last two, round from Play: Host Password, then Engine.
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            var keys = findChild(screen, "passwordKeys")
            verify(keys !== null && keys.visible)
            keyClick("x")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Host Password: Set") !== null }, 1000)
            // On Host LAN Game: ▲ round Play to Host Password, ▲ Engine.
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "FinalBurn Neo", true) !== null }, 1000)
            keyClick(Qt.Key_Up)     // Auto
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Engine: Auto (FinalBurn Neo)") !== null }, 1000)
            compare(findText(screen, "Difficulty: Normal"), null)
            verify(findText(screen, "Host Password: Set") !== null)
            // The cursor is on Engine still.
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "FinalBurn Neo", true) !== null }, 1000)
            keyClick(Qt.Key_Escape)
            verify(findText(screen, "Engine: Auto (FinalBurn Neo)") !== null)
            arcadeBackend.passwordNotes = { "sf2": { taken: false, note: "" } }
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)   // Host LAN Game, round Play
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            verify(root.navigations[0].params.online.lan)
            compare(moduleRoot.netplayPassword, "")
        }

        // FinalBurn Neo's page: RetroArch there, the core not; Download
        // first, the cursor on it, starts it and shows how far it has got;
        // once it is in, the core's date and its games, its license left to
        // About.
        function test_fbneoPage() {
            var page = open("Fbneo.qml")
            verify(findText(page, "Not Installed") !== null)
            verify(findText(page, "Download", true) !== null)
            compare(page.keys, ["download", "retroarch", "core", "games"])
            compare(page.currentKey, "download")
            // One spelling, the labels' (LICENSE), in the help line too.
            verify(findText(page, "its license (some 35 MB)") !== null)
            compare(findText(page, "licence"), null)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.downloads, 1)
            tryVerify(function() { return findText(page, "40%") !== null }, 1000)
            // Dimmed while it goes on, the help line saying so.
            compare(page.offOf("download"), "Downloading")
            verify(findText(page, "Downloading\n") !== null)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.downloads, 1)
            arcadeBackend.fbneoDownloading = false
            arcadeBackend.fbneo = { retroarch: "/usr/bin/retroarch", core: "/data/arcade/retroarch/cores/fbneo_libretro.so",
                                    coreDate: "2026-10-17", downloaded: true, games: 9123,
                                    license: "/data/arcade/retroarch/fbneo-license.txt", canDownload: true,
                                    retroarchDownloadVersion: "1.20.0" }
            arcadeBackend.fbneoChanged()
            tryVerify(function() { return findText(page, "Downloaded 2026-10-17") !== null }, 1000)
            verify(findText(page, "9123") !== null)
            verify(findText(page, "Download Again") !== null)
            compare(page.keys, ["download", "retroarch", "core", "games"])
            compare(findText(page, "freely use, modify"), null)

            // The latest downloaded over OSD/OS's own: Back to OSD/OS's
            // Version under Download, which asks first, Cancel under the
            // cursor; Cancel and back keep the download, Go Back goes back.
            arcadeBackend.fbneo = { retroarch: "/usr/bin/retroarch", core: "/data/arcade/retroarch/cores/fbneo_libretro.so",
                                    coreDate: "2026-10-17", latest: true, hasPackaged: true, version: "1.0.0.03",
                                    games: 9123, canDownload: true, retroarchDownloadVersion: "1.20.0" }
            arcadeBackend.fbneoChanged()
            tryVerify(function() { return JSON.stringify(page.keys)
                                   === JSON.stringify(["download", "own", "retroarch", "core", "games"]) }, 1000)
            page.currentIndex = 1
            var question = findChild(page, "question")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return question.visible }, 1000)
            verify(findText(question, "Go back to OSD/OS's version?") !== null)
            verify(findText(question, "The download is deleted") !== null)
            compare(question.choiceIndex, 0)
            compare(question.choices.map(function(c) { return c.label }), ["Cancel", "Go Back"])
            keyClick(Qt.Key_Return)
            tryVerify(function() { return !question.visible }, 1000)
            compare(arcadeBackend.ownFbneos, 0)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return question.visible }, 1000)
            keyClick(Qt.Key_Escape)
            tryVerify(function() { return !question.visible }, 1000)
            compare(arcadeBackend.ownFbneos, 0)
            compare(root.backs, 0)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return question.visible }, 1000)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.ownFbneos, 1)
            page.currentIndex = 0

            // On Windows without RetroArch: Download RetroArch under
            // RetroArch's line, select starting it and the line saying how
            // far it is, or why it failed; once it is in, the line says
            // Downloaded and offers it again; one found elsewhere has no
            // line for it.
            var keysAre = function(keys) { return JSON.stringify(page.keys) === JSON.stringify(keys) }
            arcadeBackend.fbneo = { retroarch: "", core: "", coreDate: "", downloaded: false, games: 0, license: "",
                                    canDownload: true, canDownloadRetroarch: true, retroarchDownloadVersion: "1.20.0",
                                    retroarchDownloaded: false }
            arcadeBackend.fbneoChanged()
            tryVerify(function() { return keysAre(["download", "retroarch", "retroarch_download", "core", "games"]) }, 1000)
            verify(findText(page, "Download RetroArch") !== null)
            // The cursor stayed on Download: down to the new line.
            compare(page.currentKey, "download")
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.retroarchDownloads, 1)
            tryVerify(function() { return findText(page, "35%") !== null }, 1000)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.retroarchDownloads, 1)
            arcadeBackend.retroarchDownloading = false
            arcadeBackend.retroarchMessage = "127.0.0.1 answered 404"
            arcadeBackend.fbneoChanged()
            tryVerify(function() { return findText(page, "Failed") !== null }, 1000)
            verify(findText(page, "answered 404") !== null)
            arcadeBackend.retroarchMessage = ""
            arcadeBackend.fbneo = { retroarch: "C:/Users/me/AppData/Roaming/OSD-OS/arcade/retroarch/RetroArch-Win64/retroarch.exe",
                                    core: "", coreDate: "", downloaded: false, games: 0, license: "",
                                    canDownload: true, canDownloadRetroarch: true, retroarchDownloadVersion: "1.20.0",
                                    retroarchDownloaded: true }
            arcadeBackend.fbneoChanged()
            tryVerify(function() { return findText(page, "Download RetroArch Again") !== null }, 1000)
            verify(findText(page, "Downloaded") !== null)
            arcadeBackend.fbneo = { retroarch: "C:/RetroArch-Win64/retroarch.exe", core: "", coreDate: "", downloaded: false,
                                    games: 0, license: "", canDownload: true, canDownloadRetroarch: true,
                                    retroarchDownloadVersion: "1.20.0", retroarchDownloaded: false }
            arcadeBackend.fbneoChanged()
            tryVerify(function() { return keysAre(["download", "retroarch", "core", "games"]) }, 1000)
            verify(findText(page, "Installed") !== null)
            // The package's own (the Linux arm64 one's, built with TLS):
            // said so, with what it is for in place of its path.
            arcadeBackend.fbneo = { retroarch: "/opt/osdos/lib/osdos/retroarch", core: "", coreDate: "", downloaded: false,
                                    games: 0, license: "", canDownload: true, canDownloadRetroarch: false,
                                    retroarchDownloadVersion: "", retroarchDownloaded: false, retroarchPackaged: true }
            arcadeBackend.fbneoChanged()
            tryVerify(function() { return findText(page, "With OSD/OS") !== null }, 1000)
            page.currentIndex = page.keys.indexOf("retroarch")
            verify(findText(page, "over https") !== null)
            verify(findText(page, "/opt/osdos/lib/osdos/retroarch") === null)

            compare(root.backs, 0)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // The MAME page: what is installed and where, its hiscore plugin;
        // on a Windows without MAME, Download MAME under MAME's line, select
        // starting it and the line saying how far it is, or why it failed;
        // once it is in, Downloaded and Download MAME Again; one installed
        // elsewhere, no such line.
        // A recomp engine turned on and off on its page, whose first line it
        // is: not here, its download asked for first, back or Cancel leaving
        // it off; once it is there, its row on the main menu, off until it
        // is turned on; off, that dimmed and the games it plays gone, its
        // version and its removal there still.
        function test_recompOnAndOff() {
            arcadeBackend.recompTurned = ({})
            arcadeBackend.recompMenu = ({})
            var page = open("Recomp.qml", { project: "spelunkomp" })
            compare(page.currentKey, "on")
            compare(page.labelOf("on"), "Enabled")
            compare(page.shownValue("on", 0), "Off")
            verify(findText(page, "Native ports of arcade shooting games by Cave, Toaplan, Psikyo, Taito and others."
                                  + " Turning it on downloads its programs, some 340 MB") !== null)
            var asked = arcadeBackend.recompAsked.length
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(page, "Download Spelunkomp?") !== null }, 1000)
            verify(findText(page, "some 340 MB to download") !== null)
            keyClick(Qt.Key_Escape)
            tryVerify(function() { return findText(page, "Download Spelunkomp?") === null }, 1000)
            compare(arcadeBackend.recompAsked.length, asked)
            compare(page.shownValue("on", 0), "Off")
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(page, "Download Spelunkomp?") !== null }, 1000)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return arcadeBackend.recompAsked.length === asked + 1 }, 1000)
            compare(arcadeBackend.recompTurned.spelunkomp, true)
            tryVerify(function() { return page.shownValue("on", 0) === "On" }, 1000)

            arcadeBackend.recompSiblings = Object.assign({}, arcadeBackend.recompSiblings, {
                spelunkomp: Object.assign({}, arcadeBackend.recompSiblings.spelunkomp,
                                          { installed: true, version: "0.7.0-beta.1", games: 0 }) })
            arcadeBackend.recompChanged()
            tryCompare(page, "keys", ["on", "menu", "recomp", "download", "games", "remove"])
            compare(page.currentKey, "on")
            keyClick(Qt.Key_Down)
            compare(page.currentKey, "menu")
            compare(page.labelOf("menu"), "Show on Main Menu")
            compare(page.shownValue("menu", 1), "Off")
            verify(findText(page, "A row of its own on the main menu, which opens the Arcade on Spelunkomp's list:"
                                  + " none of the games folder's sets are on it yet") !== null)
            keyClick(Qt.Key_Right)
            compare(arcadeBackend.recompMenu.spelunkomp, true)
            tryVerify(function() { return page.shownValue("menu", 1) === "On" }, 1000)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Left)
            compare(arcadeBackend.recompTurned.spelunkomp, false)
            tryCompare(page, "keys", ["on", "menu", "recomp", "download", "remove"])
            compare(page.offOf("menu"), "Only while it is on")
            verify(page.descriptionOf("on").indexOf("turning it on again needs no download") > 0)
            // Installed: on again with nothing asked.
            keyClick(Qt.Key_Right)
            compare(arcadeBackend.recompTurned.spelunkomp, true)
            compare(arcadeBackend.recompAsked.length, asked + 1)
            loader.source = ""
            arcadeBackend.recompSiblings = Object.assign({}, arcadeBackend.recompSiblingsAtFirst)
            arcadeBackend.recompTurned = ({})
            arcadeBackend.recompMenu = ({})
        }

        // CPS-2 Recomp's page: not installed, its download under its line,
        // its one line saying whose programs it fetches and what they hold,
        // select starting it and the line saying how far it is, or why it
        // failed; installed, its version, Download Again or Update to the
        // version pinned, and Remove, asked first.
        function test_recompPage() {
            var page = open("Recomp.qml", { project: "cps2recomp" })
            compare(page.keys, ["on", "recomp", "download"])
            compare(page.subtitle, "CPS-2 Recomp")
            verify(findText(page, "Not Installed") !== null)
            keyClick(Qt.Key_Down)
            compare(page.currentKey, "recomp")
            verify(findText(page, "Native ports of Capcom's CPS-2 and CPS-1 games • Free software under GPL-3.0:"
                                  + " github.com/tmcleroy/cps2recomp") !== null)
            keyClick(Qt.Key_Down)
            compare(page.currentKey, "download")
            verify(findText(page, "CPS-2 Recomp 2.1.0's programs, from its project's releases on GitHub, which hold the"
                                  + " games' translated code: CPS2Recomp-linux-arm64.tar.gz, some 250 MB") !== null)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.recompDownloads, 1)
            tryVerify(function() { return findText(page, "30%") !== null }, 1000)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.recompDownloads, 1)
            arcadeBackend.recompDownloading = false
            arcadeBackend.recompMessage = "The download is not the file expected"
            arcadeBackend.recompChanged()
            tryVerify(function() { return findText(page, "Failed") !== null }, 1000)
            arcadeBackend.recompMessage = ""
            arcadeBackend.recomp = { offered: true, installed: true, canDownload: true, pinned: "2.1.0", version: "2.1.0",
                                     archive: "CPS2Recomp-linux-arm64.tar.gz", folder: "/data/arcade/cps2recomp" }
            tryCompare(page, "keys", ["on", "menu", "recomp", "download", "games", "remove"])
            verify(findText(page, "2.1.0", true) !== null)
            page.currentIndex = page.keys.indexOf("recomp")
            verify(findText(page, "Version 2.1.0, in /data/arcade/cps2recomp") !== null)
            verify(findText(page, "Download Again") !== null)
            // In place, but what of the user's the folder before held not
            // moved into it: a note, not a failure, and where it is kept.
            arcadeBackend.recompMessage = "The new version is in place, but user could not be moved into it: the"
                                          + " folder before, with it, is kept as /data/arcade/cps2recomp.old"
            arcadeBackend.recomp = Object.assign({}, arcadeBackend.recomp, { notice: true })
            tryVerify(function() { return findText(page, arcadeBackend.recompMessage) !== null }, 1000)
            page.currentIndex = page.keys.indexOf("download")
            tryVerify(function() { return findText(page, "Note") !== null }, 1000)
            verify(findText(page, "Failed") === null)
            verify(findText(page, arcadeBackend.recompMessage) !== null)
            arcadeBackend.recompMessage = ""
            arcadeBackend.recomp = { offered: true, installed: true, canDownload: true, pinned: "2.2.0", version: "2.1.0",
                                     archive: "CPS2Recomp-linux-arm64.tar.gz", folder: "/data/arcade/cps2recomp" }
            tryVerify(function() { return findText(page, "Update to 2.2.0") !== null }, 1000)
            // An update that failed: why, on the row the page opens on too.
            arcadeBackend.recompMessage = "No room on the disk: it needs 3.3 GB free, and 1.2 GB are"
            arcadeBackend.recompChanged()
            tryVerify(function() { return page.valueOf("download") === "Failed" }, 1000)
            compare(page.descriptionOf("recomp"), "Not updated: " + arcadeBackend.recompMessage)
            compare(page.descriptionOf("on"), "Not updated: " + arcadeBackend.recompMessage
                                              + "\nIts games play in it, and its list is in the Arcade")
            compare(page.descriptionOf("download"), arcadeBackend.recompMessage)
            arcadeBackend.recompMessage = ""
            arcadeBackend.recompChanged()
            // Each line's label and value short enough for Camcorder.
            for (var i = 0; i < page.keys.length; ++i)
                verify(page.labelOf(page.keys[i]).length + page.shownValue(page.keys[i], i).length <= 26, page.keys[i])
            page.currentIndex = page.keys.indexOf("remove")
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.recompRemovals, 0)
            tryVerify(function() { return findText(page, "Remove CPS-2 Recomp?") !== null }, 1000)
            page.confirmed("remove")
            compare(arcadeBackend.recompRemovals, 1)
            // A removal that failed: said on Remove's line, not Download's.
            arcadeBackend.recompMessage = "/data/arcade/cps2recomp could not be removed whole"
            arcadeBackend.recomp = Object.assign({}, arcadeBackend.recomp, { removeFailed: true })
            tryCompare(page, "removeFailed", true)
            compare(page.valueOf("remove"), "Failed")
            compare(page.valueOf("download"), "")
            compare(page.descriptionOf("remove"), arcadeBackend.recompMessage)
            verify(page.descriptionOf("download").indexOf("could not be removed") < 0)
            arcadeBackend.recompMessage = ""
            arcadeBackend.recomp = Object.assign({}, arcadeBackend.recomp, { removeFailed: false })
            compare(root.backs, 0)
            keyClick(Qt.Key_Escape)
            keyClick(Qt.Key_Escape)
            tryVerify(function() { return root.backs === 1 }, 1000)
        }

        // The package's own programs (FreeBSD's and OpenBSD's, and SF3comp's
        // in the Linux arm64 package): its version and folder, saying how
        // they are built, and the games it plays, with nothing to download
        // or remove.
        function test_recompPackaged() {
            var downloads = arcadeBackend.recompDownloads
            var removals = arcadeBackend.recompRemovals
            arcadeBackend.recomp = { offered: true, installed: true, packaged: true, canDownload: false, pinned: "2.1.0",
                                     version: "2.1.0", folder: "/usr/local/lib/osdos/cps2recomp" }
            var page = open("Recomp.qml", { project: "cps2recomp" })
            compare(page.keys, ["on", "menu", "recomp", "games"])
            verify(findText(page, "2.1.0", true) !== null)
            page.currentIndex = page.keys.indexOf("recomp")
            verify(findText(page, "Version 2.1.0, part of OSD/OS's package, in /usr/local/lib/osdos/cps2recomp: built"
                                  + " by OSD/OS from its source with none of a game's code") !== null)
            page.currentIndex = page.keys.indexOf("games")
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.recompDownloads, downloads)
            compare(arcadeBackend.recompRemovals, removals)
            arcadeBackend.recomp = { offered: true, installed: false, canDownload: true, pinned: "2.1.0",
                                     archive: "CPS2Recomp-linux-arm64.tar.gz", folder: "/data/arcade/cps2recomp" }
        }

        // SF3comp's and Spelunkomp's pages, the same page as CPS-2 Recomp's
        // on their own projects' facts: not installed, what each is and its
        // repository, the release it fetches and its size, its download
        // asked for it alone. SF3comp where its release has no archive
        // (Linux on arm64): no download, the page saying nothing of one.
        function test_recompSiblingPage_data() {
            return [{ tag: "sf3comp", name: "SF3comp", version: "0.2.0-beta.2", archive: "SF3comp-linux-x86_64.tar.gz",
                      size: "some 360 MB", about: "Native ports of Capcom's CPS-3 arcade games (Street Fighter III, JoJo's Bizarre Adventure and Red Earth)" },
                    { tag: "spelunkomp", name: "Spelunkomp", version: "0.7.0-beta.1",
                      archive: "Spelunkomp-linux-arm64.tar.gz", size: "some 340 MB",
                      about: "Native ports of arcade shooting games by Cave, Toaplan, Psikyo, Taito and others" }]
        }
        function test_recompSiblingPage(data) {
            var page = open("Recomp.qml", { project: data.tag })
            compare(page.keys, ["on", "recomp", "download"])
            compare(page.subtitle, data.name)
            verify(findText(page, "Not Installed") !== null)
            keyClick(Qt.Key_Down)
            verify(findText(page, data.about + " • Free software under GPL-3.0: github.com/tmcleroy/" + data.tag) !== null)
            keyClick(Qt.Key_Down)
            compare(page.currentKey, "download")
            verify(findText(page, data.name + " " + data.version + "'s programs, from its project's releases on GitHub,"
                                  + " which hold the games' translated code: " + data.archive + ", " + data.size) !== null)
            var cps2 = arcadeBackend.recompDownloads
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.recompAsked, [data.tag])
            compare(arcadeBackend.recompTurned[data.tag], true)
            compare(arcadeBackend.recompDownloads, cps2)
            arcadeBackend.recompTurned = ({})
            loader.source = ""
            if (data.tag !== "sf3comp")
                return
            arcadeBackend.recompSiblings = Object.assign({}, arcadeBackend.recompSiblings, {
                sf3comp: Object.assign({}, arcadeBackend.recompSiblings.sf3comp,
                                       { offered: false, canDownload: false, archive: "",
                                         why: "SF3comp 0.2.0-beta.2 has no release for this system" }) })
            page = open("Recomp.qml", { project: "sf3comp" })
            compare(page.keys, ["on", "recomp"])
            compare(page.offOf("on"), "No download of it for this system")
            compare(findText(page, "'s programs, from its project's releases"), null)
        }

        // A download asked for while another engine's is under way: the page
        // says it waits, and for which, and takes no download or removal
        // meanwhile.
        function test_recompWaiting() {
            arcadeBackend.recompSiblings = Object.assign({}, arcadeBackend.recompSiblings, {
                spelunkomp: Object.assign({}, arcadeBackend.recompSiblings.spelunkomp,
                                          { waiting: true, waitingFor: "CPS-2 Recomp" }) })
            var page = open("Recomp.qml", { project: "spelunkomp" })
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            compare(page.currentKey, "download")
            verify(findText(page, "Waiting", true) !== null)
            verify(findText(page, "Starts once CPS-2 Recomp's download has ended: one engine downloads at a time")
                   !== null)
            var asked = arcadeBackend.recompAsked.length
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.recompAsked.length, asked)
        }

        // SF3comp's and Spelunkomp's lists on the Arcade screen, beside CPS-2
        // Recomp's, each named for its project with its game, ◄ ► going
        // round to them as to any list.
        function test_recompFilters() {
            arcadeBackend.filterList = arcadeBackend.filterList.concat([
                { id: "cps2recomp", name: "CPS-2 Recomp", sets: ["avsp"] },
                { id: "sf3comp", name: "SF3comp", sets: ["sfiii3nr1"] },
                { id: "spelunkomp", name: "Spelunkomp", sets: ["ddonpach"] }
            ])
            arcadeBackend.gameInfo = Object.assign({}, arcadeBackend.gameInfo, {
                "sfiii3nr1": { set: "sfiii3nr1", title: "Street Fighter III 3rd Strike",
                               name: "Street Fighter III 3rd Strike: Fight for the Future (Japan 990512, NO CD)",
                               system: "CPS-3", maker: "Capcom", year: "1999", players: 2, playTime: 0, picture: "",
                               vertical: false },
                "ddonpach": { set: "ddonpach", title: "DoDonPachi", name: "DoDonPachi (World, 1997 2/ 5 Master Ver.)",
                              system: "DoDonPachi", maker: "Cave (Atlus license)", year: "1997", players: 2,
                              playTime: 0, picture: "", vertical: true }
            })
            arcadeBackend.engines = { avsp: "cps2recomp", sfiii3nr1: "sf3comp", ddonpach: "spelunkomp" }
            var names = arcadeBackend.filters().map(function(f) { return f.name + " " + f.count })
            compare(names.slice(-3), ["CPS-2 Recomp 1", "SF3comp 1", "Spelunkomp 1"])
            var screen = openScreen()
            compare(screen.filterId, "all")
            compare(arcadeBackend.openList, "all")
            keyClick(Qt.Key_Left)
            compare(screen.filterId, "spelunkomp")
            // The backend hears which list it is: Auto is its engine there.
            compare(arcadeBackend.openList, "spelunkomp")
            compare(screen.currentSet, "ddonpach")
            verify(findText(screen, "Spelunkomp") !== null)
            verify(findText(screen, "DoDonPachi") !== null)
            keyClick(Qt.Key_Left)
            compare(screen.filterId, "sf3comp")
            compare(screen.currentSet, "sfiii3nr1")
            verify(findText(screen, "SF3comp") !== null)
            verify(findText(screen, "Street Fighter III 3rd Strike") !== null)
            keyClick(Qt.Key_Left)
            compare(screen.filterId, "cps2recomp")
            compare(screen.currentSet, "avsp")
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "spelunkomp")
            compare(arcadeBackend.openList, "spelunkomp")
            compare(arcadeBackend.gameDetails("ddonpach").engineName, "Spelunkomp")
            verify(arcadeBackend.gameDetails("sfiii3nr1").recompEngine)
        }

        function test_mamePage() {
            var page = open("Mame.qml")
            verify(findText(page, "Installed", true) !== null)
            verify(findText(page, "Hiscore Plugin") !== null)
            compare(page.keys, ["mame", "plugin"])
            verify(findText(page, "/usr/games/mame") !== null)
            arcadeBackend.mame = { mame: "", downloaded: false, canDownload: true, downloadVersion: "0.276",
                                   plugins: false, pluginsFolder: "" }
            tryVerify(function() { return JSON.stringify(page.keys) === JSON.stringify(["mame", "download"]) }, 1000)
            verify(findText(page, "Not Installed") !== null)
            verify(findText(page, "On Test OS: install mame") !== null)
            keyClick(Qt.Key_Down)
            verify(findText(page, "half a gigabyte unpacked") !== null)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.mameDownloads, 1)
            tryVerify(function() { return findText(page, "20%") !== null }, 1000)
            compare(page.offOf("download"), "Downloading")
            verify(findText(page, "Downloading\n") !== null)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.mameDownloads, 1)
            arcadeBackend.mameDownloading = false
            arcadeBackend.mameMessage = "github.com answered 404"
            arcadeBackend.mameChanged()
            tryVerify(function() { return findText(page, "Failed") !== null }, 1000)
            verify(findText(page, "answered 404") !== null)
            arcadeBackend.mameMessage = ""
            arcadeBackend.mame = { mame: "C:/Users/me/AppData/Roaming/OSD-OS/arcade/mame/mame.exe", downloaded: true,
                                   canDownload: true, downloadVersion: "0.276", plugins: true,
                                   pluginsFolder: "C:/Users/me/AppData/Roaming/OSD-OS/arcade/mame/plugins" }
            tryVerify(function() { return findText(page, "Download MAME Again") !== null }, 1000)
            verify(findText(page, "Downloaded", true) !== null)
            compare(page.keys, ["mame", "download", "plugin"])
            arcadeBackend.mame = { mame: "C:/MAME/mame.exe", downloaded: false, canDownload: true, downloadVersion: "0.276",
                                   plugins: false, pluginsFolder: "" }
            tryVerify(function() { return JSON.stringify(page.keys) === JSON.stringify(["mame", "plugin"]) }, 1000)
            verify(findText(page, "Not Found") !== null)
            compare(root.backs, 0)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // The Game Pictures page: Source first, by its names over
        // the values saved (Both for the old long one), ◄ ► changing and
        // saving it; Download Pictures under it, the cursor opening on it,
        // starting the look, whose way the row shows as it goes and how it
        // ended; then the games with a picture of all and each source as
        // Source and the key have it; back closes the page.
        function test_picturesPage() {
            arcadeBackend.pictureInfo = { games: 120, withPictures: 45, achievements: true, snaps: true, key: "none",
                                          writable: true }
            var page = open("Pictures.qml")
            compare(page.keys, ["source", "download", "games", "achievements", "snaps"])
            compare(page.currentKey, "download")
            verify(findText(page, "45/120") !== null)
            // Short enough beside its label in Camcorder (about 24 letters
            // in all), the help line saying which key.
            verify(findText(page, "No Key", true) !== null)
            verify(page.labelOf("achievements").length + page.valueOf("achievements").length <= 24)
            verify(page.descriptionOf("achievements").indexOf("No Web API key: none is set in Settings → Arcade → RetroAchievements Account") === 0)
            // Unset, the default's name; its help line the first sentence
            // and the bracket of the value on the row.
            compare(page.labelOf("source"), "Source")
            compare(page.shownValue("source", 0), "Both")
            keyClick(Qt.Key_Up)
            compare(page.currentKey, "source")
            verify(findText(page, "[BOTH] RetroAchievements' first") !== null)
            compare(findText(page, "[OFF]"), null)
            keyClick(Qt.Key_Right)
            compare(appCore.saved.pictures_source, "RetroAchievements")
            compare(page.shownValue("source", 0), "RetroAchievements")
            keyClick(Qt.Key_Left)
            keyClick(Qt.Key_Left)
            compare(appCore.saved.pictures_source, "Off")
            verify(findText(page, "Off", true) !== null)
            keyClick(Qt.Key_Right)
            compare(appCore.saved.pictures_source, "RetroAchievements, then progetto-SNAPS")
            compare(page.shownValue("source", 0), "Both")
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.pictureDownloads, 1)
            tryVerify(function() { return findText(page, "Starting") !== null }, 1000)
            arcadeBackend.picturesProgress = { active: true, source: "progetto-SNAPS", done: 12, total: 40, asked: 12,
                                               failed: 0, again: false, result: "" }
            tryVerify(function() { return findText(page, "12/40", true) !== null }, 1000)
            // Its label whole beside it, the pass named in the help line.
            verify(findText(page, "Download Pictures", true) !== null)
            verify(findText(page, "Every game's pictures from progetto-SNAPS being looked for") !== null)
            // Select while it goes on starts nothing anew.
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.pictureDownloads, 1)
            arcadeBackend.picturesProgress = { active: true, again: true, failed: 3, result: "" }
            tryVerify(function() { return findText(page, "Trying Again Soon") !== null }, 1000)
            arcadeBackend.picturesProgress = { active: false, result: "3 Not Downloaded" }
            tryVerify(function() { return findText(page, "3 Not Downloaded") !== null }, 1000)
            // The disk full: what to do about it in the help line, and
            // select looks again.
            arcadeBackend.picturesProgress = { active: false, result: "Disk Full", noRoom: true }
            tryVerify(function() { return findText(page, "Disk Full", true) !== null }, 1000)
            verify(page.descriptionOf("download").indexOf("The games folder's disk has less than 50 MB free") === 0)
            compare(page.offOf("download"), "")
            arcadeBackend.picturesProgress = { active: false, result: "3 Not Downloaded" }
            arcadeBackend.pictureInfo = { games: 120, withPictures: 117, achievements: true, snaps: false, key: "refused",
                                          writable: true }
            arcadeBackend.gamesChanged()
            tryVerify(function() { return findText(page, "117/120") !== null }, 1000)
            verify(findText(page, "Refused", true) !== null)
            verify(page.labelOf("achievements").length + page.valueOf("achievements").length <= 24)
            verify(page.descriptionOf("achievements").indexOf("Web API key refused") === 0)
            verify(findText(page, "Off") !== null)
            // Nothing it could download: why, and select does nothing. The
            // key refused with progetto-SNAPS left out, Source Off, the snap
            // folder read-only.
            page.currentIndex = page.keys.indexOf("download")
            compare(page.offOf("download"), "RetroAchievements refused the Web API key, and Source leaves progetto-SNAPS out")
            verify(findText(page, "RetroAchievements refused the Web API key, and Source leaves progetto-SNAPS out") !== null)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.pictureDownloads, 1)
            arcadeBackend.pictureInfo = { games: 120, withPictures: 117, achievements: false, snaps: false, key: "works",
                                          writable: true }
            arcadeBackend.gamesChanged()
            tryCompare(page, "info", arcadeBackend.pictureInfo)
            compare(page.offOf("download"), "Source is Off")
            arcadeBackend.pictureInfo = { games: 120, withPictures: 117, achievements: true, snaps: true, key: "works",
                                          writable: false }
            arcadeBackend.gamesChanged()
            tryCompare(page, "info", arcadeBackend.pictureInfo)
            compare(page.offOf("download"), "The games folder's snap folder can't be written")
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.pictureDownloads, 1)
            arcadeBackend.pictureInfo = { games: 120, withPictures: 117, achievements: true, snaps: false, key: "works",
                                          writable: true }
            arcadeBackend.gamesChanged()
            tryCompare(page, "info", arcadeBackend.pictureInfo)
            compare(page.offOf("download"), "")
            compare(root.backs, 0)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)

            // Saved as a value no longer offered, the default's name; saved
            // as one, its name.
            loader.source = ""
            appCore.saved = { pictures_source: "progetto-SNAPS" }
            page = open("Pictures.qml")
            compare(page.shownValue("source", 0), "progetto-SNAPS")
            loader.source = ""
            appCore.saved = { pictures_source: "Somewhere" }
            page = open("Pictures.qml")
            compare(page.shownValue("source", 0), "Both")
        }

        // Source in Broadcast and Flat Panel: select starts a change,
        // ▲ ▼ step it with nothing saved, select saves it, back leaves it as
        // it was; in Flat Panel ◄ is back.
        function test_picturesPageTwoStep_data() {
            return [{ tag: "Broadcast", layout: "Broadcast" }, { tag: "Flat Panel", layout: "Flat Panel" }]
        }
        function test_picturesPageTwoStep(data) {
            root.menuLayout = data.layout
            var page = open("Pictures.qml")
            verify(root.twoStep)
            page.currentIndex = 0
            keyClick(Qt.Key_Right)
            compare(appCore.saved.pictures_source, undefined)
            keyClick(Qt.Key_Return)
            compare(page.editIndex, 0)
            keyClick(Qt.Key_Up)
            compare(page.shownValue("source", 0), "RetroAchievements")
            compare(page.currentIndex, 0)
            compare(appCore.saved.pictures_source, undefined)
            keyClick(Qt.Key_Escape)
            compare(page.editIndex, -1)
            compare(root.backs, 0)
            compare(page.shownValue("source", 0), "Both")
            keyClick(Qt.Key_Return)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            compare(page.editIndex, -1)
            compare(appCore.saved.pictures_source, "progetto-SNAPS")
            keyClick(Qt.Key_Left)
            compare(root.backs, data.layout === "Flat Panel" ? 1 : 0)
        }

        // The Check ROMs page: Check ROMs first, the cursor on it, started by
        // select alone and its way shown as it goes (waiting for a game, the
        // stage and how far), how it ended, and the counts under it read
        // again then; back closes the page.
        function test_romCheckPage() {
            arcadeBackend.romInfo = { checked: "", games: 40, complete: 0, fbneoOnly: 0, mameOnly: 0, incomplete: 0,
                                      unchecked: 40 }
            var page = open("RomCheck.qml")
            compare(page.keys[0], "check")
            compare(page.currentKey, "check")
            verify(findText(page, "Never") !== null)
            verify(findText(page, "40") !== null)
            compare(arcadeBackend.romChecks, 0)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.romChecks, 1)
            tryVerify(function() { return findText(page, "Starting") !== null }, 1000)
            arcadeBackend.romCheckProgress = { active: true, stage: "MAME", done: 12, total: 40, held: false, result: "" }
            tryVerify(function() { return findText(page, "MAME 12/40") !== null }, 1000)
            arcadeBackend.romCheckProgress = { active: true, stage: "MAME", done: 12, total: 40, held: true, result: "" }
            tryVerify(function() { return findText(page, "Waiting") !== null }, 1000)
            // Select while it goes on starts nothing anew.
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.romChecks, 1)
            arcadeBackend.romInfo = { checked: "2026-11-02T05:00:00Z", games: 40, complete: 31, fbneoOnly: 4, mameOnly: 2,
                                      incomplete: 3, unchecked: 0 }
            arcadeBackend.romCheckProgress = { active: false, stage: "MAME", done: 40, total: 40, held: false, result: "Done" }
            tryVerify(function() { return findText(page, "Done") !== null }, 1000)
            verify(findText(page, "31") !== null)
            verify(findText(page, "2 Nov 2026") !== null)
            compare(root.backs, 0)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // The Favorites page: Export and Import first, the cursor on Export,
        // how many there are under them; each says how it went.
        function test_favoritesPage() {
            var page = open("Favorites.qml")
            compare(page.keys, ["export", "import", "count"])
            compare(page.currentKey, "export")
            verify(findText(page, "2 Games") !== null)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.favoriteFiles, ["export"])
            verify(findText(page, "2 written") !== null)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.favoriteFiles, ["export", "import"])
            tryVerify(function() { return findText(page, "3 Games") !== null }, 1000)
        }

        // The account's page: one Account line, what is still to type
        // Not Set (never None), Sign In dimmed with why until both are
        // typed; the user and password typed (the password a star a letter,
        // both cases kept), Sign In hands them over; Sign Out and Forget Web
        // API Key ask first, Cancel under the cursor; the key asked about as
        // the page opens. Fake values only.
        function test_accountPage() {
            var page = open("Account.qml")
            compare(page.keys, ["state", "user", "password", "signIn", "key"])
            verify(findText(page, "Not Signed In", true) !== null)
            compare(findText(page, "None", true), null)
            compare(page.valueOf("user"), "Not Set")
            compare(page.valueOf("password"), "Not Set")
            compare(page.valueOf("key"), "Not Set")
            compare(arcadeBackend.keyChecks, 1)
            // Sign In dimmed, the help line saying why, select doing nothing.
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            compare(page.currentKey, "signIn")
            verify(findText(page, "Type your user name and password first") !== null)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.signIns, [])
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)     // User Name
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(page, "RetroAchievements User Name") !== null }, 1000)
            for (var i = 0; i < "Player".length; ++i)
                keyClick("Player"[i])
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(page, "Player", true) !== null }, 1000)
            compare(page.offOf("signIn"), "Type your user name and password first")
            keyClick(Qt.Key_Down)   // Password
            keyClick(Qt.Key_Return)
            for (var j = 0; j < "Se".length; ++j)
                keyClick("Se"[j])
            verify(findText(page, "**", true) !== null)
            keyClick(Qt.Key_Return)
            compare(page.offOf("signIn"), "")
            keyClick(Qt.Key_Down)   // Sign In
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.signIns, ["Player:Se"])
            tryVerify(function() { return findText(page, "At the Next Game") !== null }, 1000)
            tryVerify(function() { return findText(page, "Sign Out", true) !== null }, 1000)
            compare(page.keys, ["state", "signOut", "key"])
            compare(page.typedPassword, "")
            // The key, kept by the backend and never shown; refused, the
            // page says so.
            page.currentIndex = page.keys.indexOf("key")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(page, "Web API Key") !== null }, 1000)
            keyClick("A")
            keyClick("b")
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.keyGiven, "Ab")
            tryVerify(function() { return findText(page, "Set", true) !== null }, 1000)
            compare(findText(page, "Ab", true), null)
            arcadeBackend.achievementsKeyWorks = true
            tryVerify(function() { return findText(page, "Working", true) !== null }, 1000)
            arcadeBackend.achievementsKeyWorks = false
            compare(page.keys, ["state", "signOut", "key", "forgetKey"])
            arcadeBackend.achievementsKeyRefused = true
            tryVerify(function() { return findText(page, "Refused", true) !== null }, 1000)
            verify(findText(page, "refused the key") !== null)
            // Forget Web API Key asks, Cancel under the cursor: Cancel, and
            // back, keep it; Forget forgets it, and its line goes.
            var question = findChild(page, "question")
            keyClick(Qt.Key_Down)
            compare(page.currentKey, "forgetKey")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return question.visible }, 1000)
            verify(findText(question, "Forget the Web API key?") !== null)
            compare(question.choiceIndex, 0)
            compare(question.choices[0].label, "Cancel")
            compare(question.choices[1].label, "Forget")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return !question.visible }, 1000)
            compare(arcadeBackend.keyGiven, "Ab")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return question.visible }, 1000)
            keyClick(Qt.Key_Escape)
            tryVerify(function() { return !question.visible }, 1000)
            compare(arcadeBackend.keyGiven, "Ab")
            compare(root.backs, 0)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return question.visible }, 1000)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.keyGiven, "")
            tryVerify(function() { return page.keys.length === 3 }, 1000)
            compare(page.keys[2], "key")
            // Sign Out asks the same way; signed out, the lines to sign in
            // again.
            page.currentIndex = page.keys.indexOf("signOut")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return question.visible }, 1000)
            verify(findText(question, "Sign out of RetroAchievements?") !== null)
            compare(question.choiceIndex, 0)
            compare(question.choices[1].label, "Sign Out")
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.achievementsState, "pending")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return question.visible }, 1000)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return page.keys.length === 5 }, 1000)
            compare(page.keys, ["state", "user", "password", "signIn", "key"])
            verify(findText(page, "Not Signed In", true) !== null)
            // Signed in again, RetroArch signing in at once: the Account
            // line says so; refused, it says why, the user kept and the
            // cursor on the password, to type it again.
            arcadeBackend.achievementsUser = "Player"
            arcadeBackend.achievementsState = "checking"
            tryVerify(function() { return findText(page, "Signing In", true) !== null }, 1000)
            compare(page.keys, ["state", "signOut", "key"])
            page.typedUser = ""
            arcadeBackend.achievementsMessage = "Invalid User/Password combination. Please try again"
            arcadeBackend.achievementsState = "failed"
            tryVerify(function() { return findText(page, "Not Signed In", true) !== null }, 1000)
            compare(page.currentKey, "password")
            compare(page.typedUser, "Player")
            verify(findText(page, "Invalid User/Password combination") !== null)
            // Signed in: the Account line is the user's name.
            arcadeBackend.achievementsState = "signedIn"
            tryVerify(function() { return findText(page, "Player", true) !== null }, 1000)
        }

        // Pictures of the repository's, as a game's: a screenshot (4:3) and
        // one wider than a screen.
        readonly property string screenshot: Qt.resolvedUrl("../../docs/screenshots/arcade-games.png")
        readonly property string widePicture: Qt.resolvedUrl("../../assets/images/cassette.png")

        // The picture on the screen: the one of the two shown. Not one of
        // the deck's pixel symbols (PixelIcon), which are pictures too.
        function shownPicture(screen) {
            var found = null
            var walk = function(item) {
                if (found)
                    return
                if (item.fillMode !== undefined && item.sourceSize !== undefined && item.visible
                        && String(item.source) !== "" && String(item.source).indexOf("image://osdpixel/") !== 0)
                    found = item
                for (var i = 0; i < item.children.length; i++)
                    walk(item.children[i])
            }
            walk(screen)
            return found
        }

        // A game's pictures go round, the first again as it is chosen anew:
        // a screenshot fills the screen, one of another shape keeps its own.
        // One more comes in (picturesChanged) and joins them; with none,
        // which file it would be.
        function test_screenPictures() {
            arcadeBackend.gameInfo.sf2.pictures = [screenshot, widePicture]
            var screen = openScreen()
            compare(screen.currentSet, "sf2")
            tryVerify(function() { var p = shownPicture(screen); return p !== null && String(p.source) === screenshot }, 2000)
            var picture = shownPicture(screen)
            verify(picture.parent.screenWidth > 0)
            compare(picture.width, picture.parent.screenWidth)
            compare(picture.height, picture.parent.screenHeight)
            screen.pictureIndex = 1
            tryVerify(function() { var p = shownPicture(screen); return p !== null && String(p.source) === widePicture }, 2000)
            picture = shownPicture(screen)
            compare(picture.width, picture.parent.screenWidth)
            verify(picture.height < picture.parent.screenHeight)
            fuzzyCompare(picture.width / picture.height, 612 / 284, 0.05)
            // Chosen anew: its first again.
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Up)
            compare(screen.pictureIndex, 0)
            tryVerify(function() { var p = shownPicture(screen); return p !== null && String(p.source) === screenshot }, 2000)
            // One more comes in.
            arcadeBackend.gameInfo.sf2.pictures = [screenshot, widePicture, screenshot + "?3"]
            arcadeBackend.picturesChanged("sf2")
            compare(screen.pictures.length, 3)
            // 1942 has none: which file it would be, and why none was
            // downloaded: no Web API key, or one refused.
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "1942")
            verify(findText(screen, "No Picture", true) !== null)
            verify(findText(screen, "snap/1942.png", true) !== null)
            verify(findText(screen, "No Web API Key", true) !== null)
            compare(shownPicture(screen), null)
            arcadeBackend.achievementsKey = true
            tryVerify(function() { return findText(screen, "No Web API Key", true) === null }, 1000)
            arcadeBackend.achievementsKeyRefused = true
            tryVerify(function() { return findText(screen, "Web API Key Refused", true) !== null }, 1000)
        }

        // The status icons at the right of the help line, which makes room
        // for them; with no help line, at the hint bar's right end in its
        // letters' colour; with neither bar, and with none to show, nowhere.
        function test_screenStatusIcons() {
            var screen = openScreen()
            var help = findText(screen, "Street Fighter II: The World Warrior")
            verify(help !== null)
            var box = help
            while (box && box.border === undefined)
                box = box.parent
            var fullWidth = Math.round(screen.areaWidth * screen.u)
            compare(box.width, fullWidth)
            compare(screen.statusRoom, 0)
            root.statusIcons = ["hiscore", "globe", "signal3"]
            verify(screen.statusRoom > 0)
            var row = null
            var walk = function(item) {
                if (!row && item.spacing !== undefined && item.color !== undefined && item.children.length === 4)
                    row = item
                for (var i = 0; !row && i < item.children.length; i++)
                    walk(item.children[i])
            }
            walk(screen)
            verify(row !== null, "the status icons")
            verify(row.visible)
            compare(row.x + row.width, Math.round(screen.areaRight * screen.u))
            verify(Qt.colorEqual(row.color, root.primaryColor))
            // The help line made room for them.
            compare(box.width, fullWidth - screen.statusRoom)
            // No help line: on the hint bar, while the hint line still fits
            // beside them.
            root.helpLine = false
            verify(row.visible)
            verify(Qt.colorEqual(row.color, root.surfaceColor))
            compare(box.width, fullWidth)
            var many = []
            for (var i = 0; i < 40; ++i)
                many.push("trophy")
            // (The row is laid out a frame later.)
            root.statusIcons = many
            tryVerify(function() { return !row.visible }, 1000)
            compare(screen.statusRoom, 0)
            root.statusIcons = ["hiscore", "globe", "signal3"]
            tryVerify(function() { return row.visible }, 1000)
            root.hintBar = false
            verify(!row.visible)
            compare(screen.statusRoom, 0)
            root.hintBar = true
            root.helpLine = true
            root.statusIcons = []
            verify(!row.visible)
        }

        // A game's achievements counted in the box, first among its details:
        // those earned of all, all alone with no account to say, "…" while
        // they are read; none for a game RetroAchievements has none of. The
        // game's pictures are wanted as it is shown.
        function test_screenAchievements() {
            arcadeBackend.achievementsData = { sf2: { state: "loading" } }
            var screen = openScreen()
            compare(screen.currentSet, "sf2")
            verify(arcadeBackend.picturesWanted.indexOf("sf2") >= 0)
            compare(screen.detailList[0].label, "Achievements")
            compare(screen.detailList[0].value, "…")
            arcadeBackend.achievementsData.sf2 = { state: "ready", progress: true, achievements: [
                { earned: "2026-03-14" }, { earned: "" }, { earned: "2025-01-02" }] }
            arcadeBackend.gameAchievementsReady("1942")
            compare(screen.detailList[0].value, "…")
            arcadeBackend.gameAchievementsReady("sf2")
            compare(screen.detailList[0].value, "2/3")
            // In the box while it has a line for it, else on the help line.
            if (screen.detailRows > 0)
                verify(findText(screen, "2/3", true) !== null)
            else
                verify(screen.about.indexOf("2/3 Achievements") >= 0)
            arcadeBackend.achievementsData.sf2.progress = false
            arcadeBackend.gameAchievementsReady("sf2")
            compare(screen.detailList[0].value, "3")
            arcadeBackend.achievementsData.sf2 = { state: "none" }
            arcadeBackend.gameAchievementsReady("sf2")
            compare(screen.detailList[0].label, "Maker")
            keyClick(Qt.Key_Down)
            verify(arcadeBackend.picturesWanted.indexOf("1942") >= 0)
        }

        // A game's options offer its Game Details, which open on it, the
        // list under them as it was. The tree's too.
        function test_gameDetailsOption() {
            var screen = openScreen()
            keyPress(Qt.Key_Return)
            wait(900)
            keyRelease(Qt.Key_Return)
            verify(findText(screen, "Game Details", true) !== null)
            keyClick(Qt.Key_Down)   // Game Details
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Details.qml")
            compare(root.navigations[0].params.game, "sf2")
            compare(root.navigations[0].params.title, "Street Fighter II: The World Warrior (World 910522)")
            compare(screen.filterId, "all")
            compare(screen.currentSet, "sf2")
            loader.source = ""
            root.navigations = []
            var games = open("Games.qml")
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)   // All Games
            keyClick(Qt.Key_Right)  // into it, on Galaga
            keyClick(Qt.Key_Right)  // its options
            verify(findText(games, "Game Details", true) !== null)
            // A vertical game's turn among what is set for it, under the
            // name Emulator Video gives it, the default whole on its line.
            verify(findText(games, "Vertical Games: Default", true) !== null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Details.qml")
            compare(root.navigations[0].params.game, "galaga")
            // The options stay for back from it, and back from them is the
            // list, on the game.
            verify(findText(games, "Game Details", true) !== null)
            keyClick(Qt.Key_Escape)
            compare(findText(games, "Game Details", true), null)
            verify(findText(games, "1981") !== null)
        }

        // Game Details: what the game is; while its achievements are read,
        // that they are; then those earned and those not, under headings,
        // the cursor on the first, each with its badge (earned or locked)
        // once downloaded and its points; the help line says what it asks
        // for and when it was earned. Select plays the game, back goes back.
        function test_details() {
            arcadeBackend.achievementsData = { sf2: { state: "loading" } }
            var details = open("Details.qml", { game: "sf2", title: "Street Fighter II" })
            compare(arcadeBackend.picturesWanted, ["sf2"])
            verify(findText(details, "Capcom • 1991 • 2 Players • CPS-1 • Played 1H 30M", true) !== null)
            verify(findText(details, "Reading RetroAchievements…", true) !== null)
            arcadeBackend.achievementsData.sf2 = { state: "ready", progress: true, achievements: [
                { id: 1, title: "Hadouken", description: "Throw a fireball", points: 5, badge: "101", earned: "", hardcore: false },
                { id: 2, title: "World Warrior", description: "Beat the game", points: 25, badge: "102",
                  earned: "2026-03-14", hardcore: true },
                { id: 3, title: "Bonus Stage", description: "Wreck the car", points: 10, badge: "103",
                  earned: "2025-01-02", hardcore: false }] }
            arcadeBackend.gameAchievementsReady("1942")
            verify(findText(details, "Reading RetroAchievements…", true) !== null)
            arcadeBackend.gameAchievementsReady("sf2")
            tryVerify(function() { return findText(details, "2 of 3 Earned • 35 of 40 Points", true) !== null }, 1000)
            verify(findText(details, "Earned", true) !== null)
            verify(findText(details, "Not Earned", true) !== null)
            // Earned first, the cursor on the first of them.
            var top = function(text) { return findText(details, text, true).mapToItem(details, 0, 0).y }
            verify(top("World Warrior") < top("Bonus Stage"))
            verify(top("Bonus Stage") < top("Not Earned"))
            verify(top("Not Earned") < top("Hadouken"))
            tryVerify(function() { return findText(details, "Beat the game") !== null }, 1000)
            verify(findText(details, "Earned 2026-03-14 in Hardcore") !== null)
            // Their badges, earned or locked, asked for and shown once in.
            verify(arcadeBackend.badgeAsks.indexOf("102") >= 0)
            verify(arcadeBackend.badgeAsks.indexOf("101_lock") >= 0)
            compare(shownPicture(details), null)
            arcadeBackend.badgeFiles["102"] = screenshot
            compare(shownPicture(details), null)
            arcadeBackend.badgesReady()
            tryVerify(function() {
                var p = shownPicture(details)
                return p !== null && String(p.source) === screenshot
            }, 2000)
            // The selected one's badge large, at the right under the title
            // bar, beside the lines; the next one's, not downloaded yet, framed.
            var big = null
            var findBig = function(item) {
                if (!big && item.fillMode !== undefined && item.sourceSize !== undefined && item.width > root.sh * 0.08)
                    big = item
                for (var i = 0; !big && i < item.children.length; ++i)
                    findBig(item.children[i])
            }
            findBig(details)
            verify(big !== null, "the selected badge")
            compare(String(big.source), screenshot)
            verify(big.parent.visible)
            compare(big.parent.x + big.parent.width, root.sw * 0.875)
            var facts = findText(details, "Capcom • 1991 • 2 Players • CPS-1 • Played 1H 30M", true)
            verify(facts.mapToItem(details, 0, 0).x + facts.width <= big.parent.x)
            keyClick(Qt.Key_Down)
            compare(String(big.source), "")
            verify(big.parent.visible)
            // Down to the one not earned.
            keyClick(Qt.Key_Down)
            tryVerify(function() { return findText(details, "Not Earned Yet") !== null }, 1000)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Play.qml")
            compare(root.navigations[0].params.game, "sf2")
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // Game Details after a game played from it: its achievements read
        // again, none listed meanwhile, the cursor back on the one it was on,
        // though the one just earned moved up under Earned.
        function test_detailsCursorKeptAfterAGame() {
            var ready = function(earned) {
                return { state: "ready", progress: true, achievements: [
                    { id: 1, title: "Hadouken", description: "", points: 5, badge: "101", earned: earned, hardcore: false },
                    { id: 2, title: "World Warrior", description: "", points: 25, badge: "102", earned: "2026-03-14",
                      hardcore: true },
                    { id: 3, title: "Bonus Stage", description: "", points: 10, badge: "103", earned: "", hardcore: false },
                    { id: 4, title: "Perfect", description: "", points: 10, badge: "104", earned: "", hardcore: false }] }
            }
            arcadeBackend.achievementsData = { sf2: ready("") }
            var details = open("Details.qml", { game: "sf2", title: "Street Fighter II" })
            var list = findChild(details, "achievementList")
            tryVerify(function() { return details.rows.length === 6 && list.currentIndex === 1 }, 1000)
            // Earned: World Warrior; Not Earned: Hadouken, Bonus Stage,
            // Perfect (the headings passed over).
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            compare(details.rows[list.currentIndex].id, 3)
            arcadeBackend.achievementsData = { sf2: { state: "loading" } }
            arcadeBackend.gameAchievementsReady("sf2")
            tryCompare(details.rows, "length", 0)
            wait(0)
            arcadeBackend.achievementsData = { sf2: ready("2026-12-01") }
            arcadeBackend.gameAchievementsReady("sf2")
            tryVerify(function() { return details.rows.length === 6 }, 1000)
            tryVerify(function() { return (details.rows[list.currentIndex] || {}).id === 3 }, 1000)
        }

        // Game Details' line of facts, too long for its room with what a
        // recomp engine found wrong of the set (the file and its CRC32s):
        // scrolled through, the whole of it there to read; not while a game
        // plays or the screen saver is up.
        function test_detailsFactsScroll() {
            var info = arcadeBackend.gameInfo
            arcadeBackend.gameInfo = Object.assign({}, info, {
                sf2: Object.assign({}, info.sf2, {
                    recomp: "SF3comp: sfiii3_japan_nocd.29f400.u2 is not the file its program is made from "
                            + "(CRC32 0a1b2c3d, expected 74205250)" }) })
            arcadeBackend.achievementsData = { sf2: { state: "loading" } }
            try {
                var details = open("Details.qml", { game: "sf2", title: "Street Fighter II" })
                var facts = findChild(details, "detailsFacts")
                verify(facts !== null)
                verify(String(facts.text).indexOf("expected 74205250") > 0)
                tryVerify(function() { return facts.scrolls }, 1000)
                tryVerify(function() { return facts.offset < -5 }, 4000, "scrolled after its pause")
                verify(!facts.cut)
            } finally {
                arcadeBackend.gameInfo = info
            }
        }

        // Why there are none: no key, a key refused, RetroAchievements not
        // reached, a game it has none of; with no user to say which were
        // earned, all under one heading, each badge in colour.
        // Without a key, or with one refused, ► goes to the page it is typed
        // on (and the hint bar says so), select still plays; with neither,
        // ► does nothing and the hint names no such key.
        function test_detailsWithout() {
            var cases = [["nokey", "Achievements need a Web API key", true],
                         ["refused", "RetroAchievements refused the Web API key", true],
                         ["failed", "RetroAchievements could not be reached", false],
                         ["none", "RetroAchievements has no achievements for this game", false]]
            var details
            for (var i = 0; i < cases.length; ++i) {
                arcadeBackend.achievementsData = { sf2: { state: cases[i][0] } }
                root.navigations = []
                details = open("Details.qml", { game: "sf2", title: "Street Fighter II" })
                verify(findText(details, cases[i][1], true) !== null, cases[i][0])
                compare(findText(details, "[►]:SET KEY") !== null, cases[i][2], cases[i][0])
                keyClick(Qt.Key_Right)
                if (cases[i][2]) {
                    compare(root.navigations.length, 1, cases[i][0])
                    compare(root.navigations[0].path, "Account.qml")
                    compare(root.navigations[0].params.backTo.path, "Details.qml")
                    compare(root.navigations[0].params.backTo.params.game, "sf2")
                } else {
                    compare(root.navigations.length, 0, cases[i][0])
                }
                loader.source = ""
            }
            arcadeBackend.achievementsData = { sf2: { state: "ready", progress: false, achievements: [
                { id: 1, title: "Hadouken", description: "", points: 5, badge: "101", earned: "", hardcore: false }] } }
            details = open("Details.qml", { game: "sf2", title: "Street Fighter II" })
            verify(findText(details, "1 Achievement • 5 Points", true) !== null)
            verify(findText(details, "Achievements", true) !== null)
            compare(findText(details, "Not Earned", true), null)
            compare(arcadeBackend.badgeAsks[arcadeBackend.badgeAsks.length - 1], "101")
        }

        // A game FinalBurn Neo plays with a leaderboard to show: its top
        // three under RA Hi-Score, the users' names wider than initials;
        // while it is read, and for a game RetroAchievements has no
        // leaderboard of or one that couldn't be read, this machine's own
        // table under Hi-Score, and without one the box says so; another
        // game's leaderboard read changes nothing; the High Scores module's
        // table for a game MAME plays.
        function test_screenLeaderboard() {
            arcadeBackend.fbneoSets = ["sf2"]
            arcadeBackend.boards = { sf2: { state: "loading" } }
            var screen = openScreen()
            compare(screen.currentSet, "sf2")
            // Read: the machine's own meanwhile.
            verify(findText(screen, "Hi-Score", true) !== null)
            compare(findText(screen, "RA Hi-Score", true), null)
            verify(findText(screen, "110,000", true) !== null)
            compare(findText(screen, "Reading…", true), null)
            arcadeBackend.boards.sf2 = { state: "ready", title: "High Score", entries: [
                { rank: "1ST", score: "1,234,560", name: "Mehmet" }, { rank: "2ND", score: "990,000", name: "Player2" },
                { rank: "3RD", score: "12,000", name: "abc" }] }
            arcadeBackend.leaderboardReady("1942")
            verify(findText(screen, "110,000", true) !== null)
            arcadeBackend.leaderboardReady("sf2")
            tryVerify(function() { return findText(screen, "1,234,560", true) !== null }, 1000)
            verify(findText(screen, "RA Hi-Score", true) !== null)
            compare(findText(screen, "110,000", true), null)
            var name = findText(screen, "Mehmet", true)
            verify(name !== null)
            compare(name.width, Math.round(100 * screen.u))
            verify(findText(screen, "3RD", true) !== null)
            // No leaderboard, or none to be read: the machine's own again.
            arcadeBackend.boards.sf2 = { state: "none" }
            arcadeBackend.leaderboardReady("sf2")
            tryVerify(function() { return findText(screen, "110,000", true) !== null }, 1000)
            compare(findText(screen, "No Leaderboard", true), null)
            compare(findText(screen, "RA Hi-Score", true), null)
            arcadeBackend.boards.sf2 = { state: "failed" }
            arcadeBackend.leaderboardReady("sf2")
            verify(findText(screen, "110,000", true) !== null)
            compare(findText(screen, "Not Reachable", true), null)
            // Without a table of its own, the box says what the leaderboard
            // is up to.
            var tables = highScoresBackend.tables
            highScoresBackend.tables = {}
            arcadeBackend.boards.sf2 = { state: "loading" }
            arcadeBackend.leaderboardReady("sf2")
            tryVerify(function() { return findText(screen, "Reading…", true) !== null }, 1000)
            arcadeBackend.boards.sf2 = { state: "failed" }
            arcadeBackend.leaderboardReady("sf2")
            tryVerify(function() { return findText(screen, "Not Reachable", true) !== null }, 1000)
            arcadeBackend.boards.sf2 = { state: "none" }
            arcadeBackend.leaderboardReady("sf2")
            tryVerify(function() { return findText(screen, "No Scores Yet", true) !== null }, 1000)
            highScoresBackend.tables = tables
            // A game MAME plays: this machine's own table.
            arcadeBackend.boards = { sf2: { state: "ready", title: "High Score", entries: [] } }
            arcadeBackend.engines = { sf2: "mame" }
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Up)
            compare(screen.currentSet, "sf2")
            tryVerify(function() { return findText(screen, "110,000", true) !== null }, 1000)
            verify(findText(screen, "Hi-Score", true) !== null)
            compare(findText(screen, "RA Hi-Score", true), null)
        }

        // Online Games in the tree: select joins a room, which has no
        // options, the line under the tree saying whose it is; one with a
        // password says it is typed as it is joined, and is joined as one
        // whose password is asked for (Root.qml); a game's options host it
        // where it can be.
        function test_onlineTree() {
            arcadeBackend.entries = Object.assign({}, arcadeBackend.entries, {
                "top": [{ name: "Online Games", path: "online", isFolder: true }].concat(arcadeBackend.entries.top),
                "online": [{ name: "Street Fighter II (ann)", path: "room:11", isFolder: false, kind: "room",
                             game: "sf2", room: 11, host: "ann", detail: "Hosted by ann in ES • sf2.zip",
                             password: false },
                           { name: "Metal Slug (bob)", path: "room:14", isFolder: false, kind: "room",
                             game: "mslug", room: 14, host: "bob", detail: "Hosted by bob in US • mslug.zip",
                             password: true }]
            })
            arcadeBackend.hostable = ["pacman"]
            var games = open("Games.qml")
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Hosted by ann in ES") !== null }, 1000)
            verify(findText(games, ":JOIN") !== null)
            compare(findText(games, ":OPTIONS"), null)
            keyClick(Qt.Key_Right)
            compare(findText(games, "Add to Favorites"), null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Play.qml")
            compare(root.navigations[0].params.game, "sf2")
            compare(root.navigations[0].params.online.room, 11)
            compare(root.navigations[0].params.online.host, "ann")
            verify(!root.navigations[0].params.online.locked)
            compare(findText(games, "It has a password"), null)
            keyClick(Qt.Key_Down)
            tryVerify(function() { return findText(games, "Hosted by bob in US") !== null }, 1000)
            verify(findText(games, "It has a password: select to type it and join") !== null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 2)
            compare(root.navigations[1].params.online.room, 14)
            verify(root.navigations[1].params.online.locked)
            // Pac-Man, in Favorites: hosted from its options, the first of
            // them, as it starts the game.
            keyClick(Qt.Key_Left)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Host Online Game") !== null }, 1000)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 3)
            compare(root.navigations[2].params.game, "pacman")
            verify(root.navigations[2].params.online.hosting)
        }

        // The Arcade screen's Online Games: the lobby read as it comes up,
        // not 20 s on; select joins the room, JOIN in the hint bar, and
        // held, nothing; a game's options host it where it can be.
        function test_onlineScreen() {
            arcadeBackend.filterList = [{ id: "online", name: "Online Games", sets: ["sf2"],
                                          rows: [{ set: "sf2", name: "Street Fighter II (ann)", favorite: false,
                                                   room: 11, host: "ann" }] }].concat(arcadeBackend.filterList)
            arcadeBackend.hostable = ["sf2"]
            moduleRoot.startFilter = "online"
            var screen = openScreen()
            compare(screen.filterId, "online")
            verify(findChild(screen, "lobbyRefresh").running)
            tryCompare(arcadeBackend, "roomReads", 1, 1000)
            verify(findText(screen, "Street Fighter II (ann)") !== null)
            verify(findText(screen, ":JOIN") !== null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].params.game, "sf2")
            compare(root.navigations[0].params.online.room, 11)
            compare(root.navigations[0].params.online.host, "ann")
            keyPress(Qt.Key_Return)
            wait(1000)
            keyRelease(Qt.Key_Return)
            compare(findText(screen, "Add to Favorites"), null)
            compare(root.navigations.length, 1)
            // All Games, on its first game, Street Fighter II again: hosted
            // from its options.
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "all")
            compare(screen.currentSet, "sf2")
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Host Online Game") !== null }, 1500)
            keyRelease(Qt.Key_Return)
            keyClick(Qt.Key_Down)   // after Play, with what starts the game
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 2)
            compare(root.navigations[1].params.game, "sf2")
            verify(root.navigations[1].params.online.hosting)
        }

        // Two rooms of one game: the cursor keeps to its room as the lobby is
        // read again, and a room joined comes back to it. A room takes no
        // credits bought on the screen: FinalBurn Neo plays it. It has no
        // picture: the box, in the frame's place from the column's top, says
        // what the lobby says of it, as RetroArch Lobby's does, with no high
        // scores, and the help line says the rest; its marks follow our
        // versions as they are read (roomsChanged()); select held opens
        // nothing.
        function test_onlineRooms() {
            var bob = lobbyRoom(14, "FinalBurn Neo", "Street Fighter II", "bob",
                                { rom: "sf2", set: "sf2", country: "us", coreVersion: "v1.0.0.03", joinable: true,
                                  coreMatch: "same", retroarchMatch: "same", relay: "us-east1", players: 1, minutes: 12 })
            var ann = lobbyRoom(11, "FinalBurn Neo", "Street Fighter II", "ann",
                                { rom: "sf2", set: "sf2", country: "es", joinable: true, retroarchMatch: "other" })
            arcadeBackend.setLobby({ state: "ready", problem: "", yourCore: "v1.0.0.03", yourCoreState: "read",
                                     yourRetroArch: "1.22.2", yourRetroArchState: "read", rooms: [ann, bob] })
            arcadeBackend.filterList = [{ id: "online", name: "Online Games", sets: ["sf2", "sf2"],
                                          rows: [onlineRow(bob), onlineRow(ann)] }].concat(arcadeBackend.filterList)
            moduleRoot.startFilter = "online"
            var screen = openScreen()
            compare(screen.current.room, 14)
            verify(!screen.showsCredits)
            verify(screen.onRoom)
            verify(!screen.gameBox)
            verify(!findChild(screen, "preview").visible)
            var box = findChild(screen, "infoBox")
            compare(box.y, Math.round(screen.areaTop * screen.v))
            compare(box.y + box.height, Math.round(screen.listBottom * screen.v))
            compare(findText(screen, "Hi-Score"), null)
            compare(screen.roomLines.map(function(line) { return line.label }),
                    ["Game", "ROM", "CRC", "Core", "Version", "RetroArch", "System", "Host", "Country", "Connection",
                     "Password", "Players", "Hosted", "Can Join"])
            compare(roomLineLabels(screen), screen.roomLines.map(function(line) { return line.label }))
            compare(screen.roomLines[4].icons, ["ok"])
            compare(screen.roomLines[5].icons, ["ok"])
            verify(findText(screen, "bob", true) !== null)
            verify(findText(screen, "Relay", true) !== null)
            verify(findText(screen, "12M Ago", true) !== null)
            verify(findText(screen, "Through the relay us-east1") !== null)
            verify(findText(screen, "Select to join it") !== null)
            verify(findText(screen, ":JOIN") !== null)
            compare(findText(screen, "HOLD:"), null)
            keyClick(Qt.Key_Down)
            compare(screen.current.room, 11)
            compare(screen.roomLines[4].label, "RetroArch")
            compare(screen.roomLines[4].icons, ["no"])
            verify(findText(screen, "Straight to the host") !== null)
            // Ours read since, as the lobby says it: the marks follow.
            var same = lobbyRoom(11, "FinalBurn Neo", "Street Fighter II", "ann",
                                 { rom: "sf2", set: "sf2", country: "es", joinable: true, retroarchMatch: "same" })
            arcadeBackend.filterList[0].rows = [onlineRow(bob), onlineRow(same)]
            arcadeBackend.roomsChanged()
            compare(screen.current.room, 11)
            compare(screen.roomLines[4].icons, ["ok"])
            arcadeBackend.gamesChanged()
            compare(screen.current.room, 11)
            // Select held: no options, and no page.
            keyPress(Qt.Key_Return)
            wait(1000)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 0)
            compare(findText(screen, "Game Details"), null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations[0].params.online.room, 11)
            // The screen under the game, still on the room.
            compare(screen.current.room, 11)
            // The room gone: the game's other one.
            arcadeBackend.filterList[0].rows = arcadeBackend.filterList[0].rows.slice(0, 1)
            arcadeBackend.filterList[0].sets = ["sf2"]
            arcadeBackend.gamesChanged()
            compare(screen.current.room, 14)
        }

        // A room of the whole lobby, as lobby() gives it.
        function lobbyRoom(id, core, title, host, more) {
            return Object.assign({ id: id, core: core, title: title, rom: title, set: "", crc: "", coreVersion: "",
                                   subsystem: "", retroarch: "1.22.2", frontend: "unix x64", host: host,
                                   country: "", relay: "", players: -1, spectators: -1, minutes: -1,
                                   password: false, spectatePassword: false, connectable: true,
                                   joinable: false, why: "", coreMatch: core === "FinalBurn Neo" ? "unknown" : "",
                                   retroarchMatch: "unknown" }, more || {})
        }
        // A room of Online Games', as filterGames() gives it: its game and
        // who hosts it, with the room as lobby() has it (info).
        function onlineRow(r) {
            return { set: r.set, name: r.title + " (" + r.host + ")", favorite: false, room: r.id, host: r.host, info: r }
        }
        // A room of the local network's, as lanRooms() has it (a LAN Games
        // row's info): what its host answered with, matched against ours, and
        // where it is joined, its address on this network and the game's
        // file.
        function lanRoom(id, title, host, more) {
            return lobbyRoom(id, "FinalBurn Neo", title, host,
                             Object.assign({ rom: "sf2", set: "sf2", joinable: true, address: "192.168.1.20",
                                             file: "sf2.zip", frontend: "unix ARMv8" }, more || {}))
        }

        // RetroArch's whole lobby: read as the page opens, its rooms under
        // their cores' headings, FinalBurn Neo's first, ▶ on the one to join
        // and a lock on one with a password, the help line saying what each
        // is; select opens a room, a line each of what the lobby says of it,
        // Join first for one that can be joined, which joins it; back to the
        // rooms on the same room, then out. Coming back from a game joined
        // lands on its room; a lobby not reached says so.
        function test_lobby() {
            var page = open("Lobby.qml")
            compare(arcadeBackend.roomReads, 1)
            verify(findText(page, "Reading RetroArch's lobby") !== null)
            arcadeBackend.setLobby({ state: "ready", problem: "", yourCore: "v1.0.0.03", yourCoreState: "read",
                                     yourRetroArch: "1.19.1", yourRetroArchState: "read", rooms: [
                lobbyRoom(11, "FinalBurn Neo", "Street Fighter II", "ann",
                          { rom: "sf2", set: "sf2", country: "es", coreVersion: "v1.0.0.03", crc: "B62D0BC7",
                            joinable: true, coreMatch: "same", retroarchMatch: "other" }),
                lobbyRoom(14, "FinalBurn Neo", "Metal Slug", "bob",
                          { rom: "mslug", set: "mslug", password: true, joinable: true }),
                lobbyRoom(16, "Snes9x", "Super Mario Kart PBD Edit", "dee",
                          { crc: "82993FA8", coreVersion: "1.63", country: "gb", relay: "us-east1", players: 2,
                            spectators: 0, minutes: 75, retroarchMatch: "other",
                            why: "OSD/OS joins FinalBurn Neo's and TAD reComp's games alone: this one is Snes9x's" })] })
            // Seen once the backend says the lobby was read.
            compare(findText(page, "3 Rooms"), null)
            arcadeBackend.roomsChanged()
            tryVerify(function() { return findText(page, "3 Rooms • 2 FinalBurn Neo • 2 To Join") !== null }, 1000)
            verify(findText(page, "FinalBurn Neo", true) !== null)
            verify(findText(page, "Snes9x", true) !== null)
            // On the first room, which can be joined.
            tryVerify(function() { return findText(page, "Select to join it") !== null }, 1000)
            verify(findText(page, "ROM sf2, CRC B62D0BC7") !== null)
            // Its core's version yours, its RetroArch not.
            verify(findText(page, "FinalBurn Neo v1.0.0.03 (yours too)") !== null)
            verify(findText(page, "RetroArch 1.22.2 (yours 1.19.1)") !== null)
            verify(findText(page, ":OPEN") !== null)
            // Down to the room with a password, which can be joined, the
            // lock marking it; over the heading, to the Snes9x room.
            keyClick(Qt.Key_Down)
            verify(findText(page, "It has a password: select to type it and join") !== null)
            compare(marks(page), ["play", "lock"])
            keyClick(Qt.Key_Down)
            verify(findText(page, "ROM Super Mario Kart PBD Edit, CRC 82993FA8") !== null)
            verify(findText(page, "Through the relay us-east1") !== null)
            verify(findText(page, "this one is Snes9x's") !== null)
            // Its lines: what the lobby says of it, nothing to join.
            keyClick(Qt.Key_Return)
            verify(findText(page, "Snes9x • Hosted by dee") !== null)
            verify(findText(page, "Core Version", true) !== null)
            verify(findText(page, "1.63", true) !== null)
            verify(findText(page, "82993FA8", true) !== null)
            compare(findText(page, "Join", true), null)
            compare(findText(page, ":JOIN"), null)
            // Its core not yours, nothing to match its version against, its
            // RetroArch another than yours.
            compare(page.lines[2].icons, ["no"])
            compare(page.lines[3].icons, [])
            compare(page.lines[4].icons, ["no"])
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            verify(findText(page, "OSD/OS plays FinalBurn Neo's games alone") !== null)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            verify(findText(page, "Yours is 1.19.1: another version") !== null)
            // Down to how it is reached, then to whether it can be joined.
            for (var i = 0; i < 4; ++i)
                keyClick(Qt.Key_Down)
            verify(findText(page, "Through the relay us-east1, for") !== null)
            verify(findText(page, "Relay", true) !== null)
            verify(findText(page, "GB", true) !== null)
            for (i = 0; i < 5; ++i)
                keyClick(Qt.Key_Down)
            verify(findText(page, "1H 15M Ago", true) !== null)
            verify(findText(page, "this one is Snes9x's") !== null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 0)
            // Back on the rooms, on the same one; up to the first, opened and
            // joined.
            keyClick(Qt.Key_Escape)
            compare(root.backs, 0)
            verify(findText(page, "3 Rooms") !== null)
            verify(findText(page, "this one is Snes9x's") !== null)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            verify(findText(page, "Join", true) !== null)
            verify(findText(page, ":JOIN") !== null)
            // Its core and its version yours, its RetroArch not.
            compare(page.lines[4].icons, ["ok"])
            compare(page.lines[5].icons, ["ok"])
            compare(page.lines[6].icons, ["no"])
            for (i = 0; i < 5; ++i)
                keyClick(Qt.Key_Down)
            verify(findText(page, "The same as yours: v1.0.0.03") !== null)
            for (i = 0; i < 5; ++i)
                keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Play.qml")
            compare(root.navigations[0].params.game, "sf2")
            compare(root.navigations[0].params.online.room, 11)
            compare(root.navigations[0].params.online.host, "ann")
            // The page under the game, still on the room.
            compare(page.room.id, 11)
            verify(!root.navigations[0].params.online.locked)
            keyClick(Qt.Key_Escape)
            compare(page.roomId, 11)
            // The room with a password: Join says it is typed first, and
            // joins it as one whose password is asked for (Root.qml).
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(page.lines[0].type, "join")
            verify(findText(page, "It has a password: you type it first") !== null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 2)
            compare(root.navigations[1].params.game, "mslug")
            compare(root.navigations[1].params.online.room, 14)
            verify(root.navigations[1].params.online.locked)
            keyClick(Qt.Key_Escape)
            compare(page.roomId, 14)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            // Not reached: why.
            arcadeBackend.setLobby({ state: "failed", problem: "RetroArch's lobby can't be reached: Connection refused",
                                     rooms: [] })
            arcadeBackend.roomsChanged()
            tryVerify(function() { return findText(page, "Lobby Not Reachable") !== null }, 1000)
            verify(findText(page, "Connection refused") !== null)
        }

        // A room's core, its version and its RetroArch while yours aren't
        // known: still being read, they couldn't be, or not installed here.
        function test_lobbyYours() {
            var page = open("Lobby.qml")
            var yours = function(core, retroarch, theirs) {
                arcadeBackend.setLobby({ state: "ready", problem: "", yourCore: "", yourCoreState: core,
                                         yourRetroArch: retroarch === "read" ? "1.19.1" : "", yourRetroArchState: retroarch,
                                         rooms: [
                    lobbyRoom(11, "FinalBurn Neo", "Street Fighter II", "ann",
                              { rom: "sf2", set: "sf2", coreVersion: "v1.0.0.03",
                                retroarch: theirs !== undefined ? theirs : "1.22.2" })] })
                arcadeBackend.roomsChanged()
            }
            var line = function(at) { return page.lines[at].description }
            yours("reading", "reading")
            tryVerify(function() { return findText(page, "1 Room • 1 FinalBurn Neo • 0 To Join") !== null }, 1000)
            // On the room, which opens.
            tryVerify(function() { return findText(page, "ROM sf2") !== null }, 1000)
            keyClick(Qt.Key_Return)
            // Game, ROM, CRC, Core, Core Version, RetroArch.
            compare(page.lines[3].label, "Core")
            compare(page.lines[3].icons, ["ok"])
            compare(page.lines[3].description, "The emulator it is played in: yours too")
            compare(page.lines[4].icons, [])
            compare(page.lines[4].description, "Its host's version: yours is still being read")
            compare(page.lines[5].icons, [])
            compare(page.lines[5].description, "The RetroArch its host plays it in: yours is still being read")
            yours("failed", "failed")
            tryVerify(function() { return line(4) === "Its host's version: yours couldn't be read" }, 1000)
            compare(page.lines[3].icons, ["ok"])
            compare(line(5), "The RetroArch its host plays it in: yours couldn't be read")
            yours("missing", "missing")
            tryVerify(function() { return page.lines[3].icons[0] === "no" }, 1000)
            compare(line(3), "The emulator it is played in: FinalBurn Neo, not installed here")
            compare(line(4), "Its host's version: FinalBurn Neo is not installed here")
            compare(line(5), "The RetroArch its host plays it in: RetroArch is not installed here")
            // Yours read, its host's RetroArch not said: nothing to say of it;
            // and the core's version of a room matched before yours was read
            // (one kept as it left the lobby): just its version.
            yours("read", "read", "")
            tryVerify(function() { return line(5) === "The RetroArch its host plays it in" }, 1000)
            compare(page.lines[5].value, "?")
            compare(line(4), "FinalBurn Neo v1.0.0.03")
        }

        // The lobby read again with a room open: the cursor stays on its line,
        // Join or not; a room gone, or the lobby not reached, has nothing to
        // join and says why, and once it is back can be joined again; back on
        // the rooms, the cursor is on it, though the list lost it a while.
        function test_lobbyReadAgain() {
            var sf2 = function(minutes) {
                return lobbyRoom(11, "FinalBurn Neo", "Street Fighter II", "ann",
                                 { rom: "sf2", set: "sf2", players: 1, spectators: 0, minutes: minutes, joinable: true })
            }
            var mslug = lobbyRoom(14, "FinalBurn Neo", "Metal Slug", "bob",
                                  { rom: "mslug", set: "mslug", password: true, connectable: false,
                                    why: "Its host's connection takes no players" })
            var kart = lobbyRoom(16, "Snes9x", "Super Mario Kart", "dee",
                                 { why: "OSD/OS joins FinalBurn Neo's and TAD reComp's games alone: this one is Snes9x's" })
            var page = open("Lobby.qml")
            var read = function(state, rooms, problem) {
                arcadeBackend.setLobby({ state: state, problem: problem || "", rooms: rooms })
                arcadeBackend.roomsChanged()
            }
            read("ready", [mslug, sf2(5), kart])
            tryVerify(function() { return findText(page, "3 Rooms") !== null }, 1000)
            // The second room opened, and down to how long ago it was hosted:
            // Join, Game, ROM, CRC, Core, RetroArch, System, Host, Country,
            // Connection, Password, Players, Spectators, Hosted.
            tryVerify(function() { return findText(page, "Its host's connection takes no players") !== null }, 1000)
            keyClick(Qt.Key_Down)
            verify(findText(page, "Select to join it") !== null)
            keyClick(Qt.Key_Return)
            for (var i = 0; i < 13; ++i)
                keyClick(Qt.Key_Down)
            verify(findText(page, "How long ago it was hosted") !== null)
            verify(findText(page, "5M Ago", true) !== null)
            // Read again a minute on: still there, and select joins nothing.
            read("ready", [mslug, sf2(6), kart])
            tryVerify(function() { return findText(page, "6M Ago", true) !== null }, 1000)
            wait(50)
            verify(findText(page, "How long ago it was hosted") !== null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 0)
            // Gone from the lobby, the rooms' cursor falling back to another:
            // no Join, the cursor on its line still, and why on the last line.
            read("ready", [mslug, kart])
            tryVerify(function() { return page.lines[0].type !== "join" }, 1000)
            wait(50)
            verify(findText(page, "How long ago it was hosted") !== null)
            keyClick(Qt.Key_Down)
            verify(findText(page, "It is no longer in RetroArch's lobby") !== null)
            // The lobby not reached: why.
            read("failed", [], "RetroArch's lobby can't be reached: Connection refused")
            tryVerify(function() { return findText(page, "Connection refused") !== null }, 1000)
            // Back, and to be joined again.
            read("ready", [mslug, sf2(7), kart])
            tryVerify(function() { return findText(page, "From here, in FinalBurn Neo") !== null }, 1000)
            compare(page.lines[0].type, "join")
            // Back on the rooms: on it, not on the room the list fell back to.
            keyClick(Qt.Key_Escape)
            compare(root.backs, 0)
            verify(findText(page, "Select to join it") !== null)
        }

        // The lobby from the tree's Online Games; on the Arcade screen a filter
        // of its own (test_screenLobby()), not a game's option.
        function test_lobbyOpened() {
            arcadeBackend.entries = Object.assign({}, arcadeBackend.entries, {
                "top": [{ name: "Online Games", path: "online", isFolder: true }].concat(arcadeBackend.entries.top),
                "online": [{ name: "RetroArch Lobby", path: "lobby", isFolder: false, kind: "lobby",
                             detail: "Every game hosted in RetroArch's lobby" }]
            })
            var games = open("Games.qml")
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Every game hosted in RetroArch's lobby") !== null }, 1000)
            verify(findText(games, ":OPEN") !== null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Lobby.qml")
            loader.source = ""
            // The Arcade screen: not among a game's options.
            var screen = openScreen()
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Game Details") !== null }, 1500)
            keyRelease(Qt.Key_Return)
            compare(findText(screen, "RetroArch Lobby"), null)
        }

        // A room joined from the game's screen says whose game it is and
        // joins it; a game hosted says so and hosts it; and with Start Info
        // Screen off, the router joins straight from the list.
        function test_playOnline() {
            // Online, FinalBurn Neo plays it, whatever its engine, and the
            // way back is the pad's own Back and Start: no player has their
            // Arcade Buttons there.
            arcadeBackend.engines = { sf2: "mame" }
            inputManager.arcadeCoin = "6"
            var play = open("Play.qml", { game: "sf2", title: "Street Fighter II (ann)", online: { room: 11, host: "ann" } })
            verify(!play.takesCredits)
            compare(play.exitKeys, "COIN + START")
            verify(findText(play, "Joining ann's game online") !== null)
            tryCompare(play, "phase", "running", 3000)
            compare(arcadeBackend.joined, [11])
            compare(arcadeBackend.started, [])
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II", online: { hosting: true } })
            verify(findText(play, "Hosting online: others join from RetroArch's lobby") !== null)
            tryCompare(play, "phase", "running", 3000)
            compare(arcadeBackend.hosted, ["sf2"])
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            loader.source = ""
            appCore.added = []
            var router = openRoot({ start_info: false })
            router.playGame({ game: "sf2", title: "Street Fighter II (ann)", online: { room: 11, host: "ann" } }, {})
            tryVerify(function() { return arcadeBackend.joined.length === 2 })
            compare(arcadeBackend.started, [])
            compare(appCore.added, [["com.osdos.arcade", "recent", "game:sf2"]])
        }

        // A recomp engine's room's info, as rooms() and lanRooms() give it
        // (a match of CPS-2 Recomp's lobby, by default), and its row in
        // Online Games or LAN Games, marked with its engine.
        function recompInfo(id, title, host, more) {
            return Object.assign({ kind: "recomp", id: id, engine: "cps2recomp", core: "CPS-2 Recomp", tag: "CPS2R",
                                   title: title, hostTitle: title, set: "ssf2t", file: "ssf2t.zip", game: "ssf2t",
                                   host: host, code: "K7Q-M2X", version: "2.1.0", yourVersion: "2.1.0", minutes: 2,
                                   watching: false, action: "join", players: 2, joinable: true, why: "", lan: false },
                                 more || {})
        }
        function recompRow(r) {
            return { set: r.set, name: "[" + r.tag + "] " + r.title + " (" + r.host + ")", favorite: false, room: r.id,
                     host: r.host, lan: r.lan, detail: "", password: false, info: r, engine: r.engine,
                     watch: r.action === "watch" }
        }

        // Online Games on the Arcade screen: RetroArch's room and a recomp
        // engine's matches side by side, each marked with its engine. On a
        // match the box says what is said of it, its engine by name and its
        // code, the help line its version and lobby; JOIN, and HOLD for its
        // page; select joins it with its engine, its game's screen named
        // without the mark; one under way WATCH, watched; held, its page.
        function test_recompOnlineScreen() {
            var ann = lobbyRoom(11, "FinalBurn Neo", "Street Fighter II", "ann",
                                { rom: "sf2", set: "sf2", country: "es", joinable: true, coreMatch: "same",
                                  retroarchMatch: "same" })
            var fighter = recompInfo(1073741825, "Super Street Fighter II Turbo", "Ann")
            var under = recompInfo(1073741826, "Super Street Fighter II Turbo", "Bo",
                                   { code: "H4J-R9T", action: "watch", watching: true })
            arcadeBackend.setLobby({ state: "ready", problem: "", yourCore: "v1.0.0.03", yourCoreState: "read",
                                     yourRetroArch: "1.22.2", yourRetroArchState: "read", rooms: [ann] })
            arcadeBackend.filterList = [{ id: "online", name: "Online Games", sets: ["sf2", "ssf2t", "ssf2t"],
                                          rows: [Object.assign(onlineRow(ann), { name: "[RA] Street Fighter II (ann)" }),
                                                 recompRow(fighter), recompRow(under)] }].concat(arcadeBackend.filterList)
            moduleRoot.startFilter = "online"
            var screen = openScreen()
            verify(findText(screen, "[RA] Street Fighter II (ann)") !== null)
            verify(findText(screen, "[CPS2R] Super Street Fighter II Turbo (Ann)") !== null)
            verify(findText(screen, "[CPS2R] Super Street Fighter II Turbo (Bo)") !== null)
            compare(screen.roomKind, "online")
            keyClick(Qt.Key_Down)
            compare(screen.current.room, 1073741825)
            compare(screen.roomKind, "recomp")
            verify(!screen.showsCredits)
            compare(screen.roomLines.map(function(line) { return line.label }),
                    ["Game", "File", "Engine", "Code", "Host", "Version", "Players", "Match", "Hosted", "Connection",
                     "Can Join"])
            compare(screen.roomLines[2].value, "CPS-2 Recomp")
            compare(screen.roomLines[3].value, "K7Q-M2X")
            compare(screen.roomLines[5].icons, ["ok"])
            verify(findText(screen, "CPS-2 Recomp 2.1.0 (yours too)") !== null)
            verify(findText(screen, "Hosted by Ann in CPS-2 Recomp's lobby • Code K7Q-M2X") !== null)
            verify(findText(screen, ":JOIN HOLD:DETAILS") !== null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Play.qml")
            compare(root.navigations[0].params.game, "ssf2t")
            compare(root.navigations[0].params.title, "Super Street Fighter II Turbo (Ann)")
            compare(root.navigations[0].params.online.room, 1073741825)
            compare(root.navigations[0].params.online.engine, "cps2recomp")
            verify(!root.navigations[0].params.online.watch)
            verify(!root.navigations[0].params.online.locked)
            // Under way: watched.
            keyClick(Qt.Key_Down)
            compare(screen.current.room, 1073741826)
            verify(findText(screen, ":WATCH HOLD:DETAILS") !== null)
            verify(findText(screen, "Under way: select to watch it") !== null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 2)
            verify(root.navigations[1].params.online.watch)
            // Held: its page.
            keyPress(Qt.Key_Return)
            wait(1000)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 3)
            compare(root.navigations[2].path, "RecompRoom.qml")
            compare(root.navigations[2].params.room, 1073741826)
            verify(!root.navigations[2].params.lan)
            // RetroArch's room as before: joined, held nothing.
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)
            compare(screen.current.room, 11)
            verify(findText(screen, ":JOIN") !== null)
            compare(findText(screen, "HOLD:"), null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations[3].params.title, "Street Fighter II (ann)")
            compare(root.navigations[3].params.online.engine, undefined)
        }

        // A recomp engine's room on LAN Games: its host's address and port
        // in the box, the warning of this machine's link to its host first on
        // the help line; one of another version can't be joined, select
        // opening its page, saying why.
        function test_recompLanScreen() {
            arcadeBackend.linkWarning = "Wi-Fi is on 2.4 GHz with Bluetooth pads: use 5 GHz or a cable"
            var ann = recompInfo(3, "Super Street Fighter II Turbo", "Ann",
                                 { lan: true, address: "192.168.1.20", port: 7845, minutes: -1, code: "" })
            var old = recompInfo(4, "Super Street Fighter II Turbo", "Cy",
                                 { lan: true, address: "192.168.1.30", port: 7845, minutes: -1, code: "", version: "2.0.0",
                                   joinable: false, why: "Its CPS-2 Recomp is 2.0.0, yours 2.1.0: the two can't play together" })
            var away = recompInfo(5, "Street Fighter III", "Di",
                                  { lan: true, address: "192.168.1.40", port: 7845, minutes: -1, code: "", engine: "sf3comp",
                                    core: "SF3comp", tag: "SF3C", version: "3.0.0", yourVersion: "", engineHere: false,
                                    joinable: false,
                                    why: "It plays in SF3comp, which isn't installed here: Settings → Arcade → SF3comp" })
            arcadeBackend.filterList = [{ id: "lan", name: "LAN Games", sets: ["ssf2t", "ssf2t", "ssf2t"],
                                          rows: [recompRow(ann), recompRow(old), recompRow(away)] }]
                                       .concat(arcadeBackend.filterList)
            moduleRoot.startFilter = "lan"
            var screen = openScreen()
            compare(screen.roomKind, "recomp")
            compare(screen.roomLines.map(function(line) { return line.label }),
                    ["Game", "File", "Engine", "Host", "Address", "Port", "Version", "Players", "Match", "Connection",
                     "Can Join"])
            verify(findText(screen, "Wi-Fi is on 2.4 GHz with Bluetooth pads: use 5 GHz or a cable\nCPS-2 Recomp 2.1.0 (yours too)") !== null)
            verify(findText(screen, "Hosted by Ann at 192.168.1.20 on this network") !== null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations[0].params.online.room, 3)
            verify(root.navigations[0].params.online.lan)
            compare(root.navigations[0].params.online.engine, "cps2recomp")
            keyClick(Qt.Key_Down)
            compare(screen.roomLines[6].icons, ["no"])
            verify(findText(screen, "Its CPS-2 Recomp is 2.0.0, yours 2.1.0: the two can't play together") !== null)
            verify(findText(screen, ":DETAILS") !== null)
            compare(findText(screen, ":JOIN"), null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations[1].path, "RecompRoom.qml")
            compare(root.navigations[1].params.room, 4)
            verify(root.navigations[1].params.lan)
            // One in an engine that isn't installed here: what it needs, and
            // no version of yours.
            keyClick(Qt.Key_Down)
            compare(screen.roomLines[2].icons, ["no"])
            compare(screen.roomLines[6].icons, [])
            verify(findText(screen, "SF3comp 3.0.0 (not installed here)") !== null)
            verify(findText(screen, "It plays in SF3comp, which isn't installed here: Settings → Arcade → SF3comp") !== null)
            compare(findText(screen, ":JOIN"), null)
        }

        // A recomp engine's room's page: Join first, its engine by name and
        // its code, read from its lobby as it opens; select joins it with its
        // engine. Read again as the rooms come: under way, Watch; gone from
        // the lobby, kept as it was with nothing to join; back, back. One of
        // the local network's: its host's address and port, read from the
        // network.
        function test_recompRoomPage() {
            var info = recompInfo(1073741825, "Super Street Fighter II Turbo", "Ann")
            arcadeBackend.recompStore = { data: { 1073741825: info } }
            var page = open("RecompRoom.qml", { room: 1073741825 })
            compare(arcadeBackend.roomReads, 1)
            compare(page.lines.map(function(line) { return line.label }),
                    ["Join", "Game", "File", "Engine", "Code", "Host", "Version", "Players", "Match", "Hosted",
                     "Connection", "Can Join"])
            verify(findText(page, "CPS-2 Recomp • Hosted by Ann") !== null)
            verify(findText(page, "K7Q-M2X", true) !== null)
            verify(findText(page, "Play Super Street Fighter II Turbo with Ann online, in CPS-2 Recomp") !== null)
            verify(findText(page, ":JOIN") !== null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Play.qml")
            compare(root.navigations[0].params.game, "ssf2t")
            compare(root.navigations[0].params.online.room, 1073741825)
            compare(root.navigations[0].params.online.host, "Ann")
            compare(root.navigations[0].params.online.engine, "cps2recomp")
            verify(!root.navigations[0].params.online.lan)
            verify(!root.navigations[0].params.online.watch)
            // Under way now: Watch.
            arcadeBackend.recompStore = { data: { 1073741825: Object.assign({}, info, { action: "watch", watching: true }) } }
            arcadeBackend.roomsChanged()
            compare(page.lines[0].label, "Watch")
            verify(findText(page, ":WATCH") !== null)
            verify(findText(page, "Watch Super Street Fighter II Turbo as Ann plays it online, in CPS-2 Recomp") !== null)
            keyClick(Qt.Key_Return)
            verify(root.navigations[1].params.online.watch)
            // Read again with a line changed (a minute on): the cursor stays
            // on the line it was on, and select there joins nothing.
            var list = findChild(page, "roomLines")
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            var under = page.lines[2].label
            arcadeBackend.recompStore = { data: { 1073741825: Object.assign({}, info, { action: "watch", watching: true,
                                                                                      minutes: info.minutes + 1 }) } }
            arcadeBackend.roomsChanged()
            wait(0)
            compare(page.lines[2].label, under)
            compare(list.currentIndex, 2)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 2)
            // Gone: kept as it was, nothing to join.
            arcadeBackend.recompStore = { data: {} }
            arcadeBackend.roomsChanged()
            compare(page.lines[0].label, "Game")
            compare(page.lines[page.lines.length - 1].description, "It is no longer in CPS-2 Recomp's lobby")
            compare(findText(page, ":WATCH"), null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 2)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            loader.source = ""
            // On the local network.
            arcadeBackend.recompStore = { data: { 3: recompInfo(3, "Super Street Fighter II Turbo", "Ann",
                                                                { lan: true, address: "192.168.1.20", port: 7845,
                                                                  minutes: -1, code: "" }) } }
            page = open("RecompRoom.qml", { room: 3, lan: true })
            compare(arcadeBackend.lanReads, 1)
            compare(arcadeBackend.roomReads, 1)
            compare(page.lines.map(function(line) { return line.label }),
                    ["Join", "Game", "File", "Engine", "Host", "Address", "Port", "Version", "Players", "Match",
                     "Connection", "Can Join"])
            verify(findText(page, "192.168.1.20", true) !== null)
            verify(findText(page, "7845", true) !== null)
            keyClick(Qt.Key_Return)
            verify(root.navigations[2].params.online.lan)
            compare(root.navigations[2].params.online.room, 3)
        }

        // A recomp engine's game over the network on its screen: joined, or
        // watched, in its engine, which says how to come back (Coin and Start
        // held), its coins its own; hosted online from Online Games, with a
        // password out of its lobby, and on the local network from LAN
        // Games.
        function test_playRecompOnline() {
            arcadeBackend.engines = { ssf2t: "cps2recomp" }
            var play = open("Play.qml", { game: "ssf2t", title: "Super Street Fighter II Turbo (Ann)",
                                          online: { room: 1073741825, host: "Ann", engine: "cps2recomp", watch: false } })
            verify(play.recompGame)
            compare(play.engine, "cps2recomp")
            compare(play.wayBack, "hold")
            compare(play.exitKeys, "COIN + START")
            verify(!play.takesCredits)
            verify(findText(play, "Joining Ann's game online in CPS-2 Recomp") !== null)
            verify(findText(play, "Hold COIN + START to come back to OSD/OS") !== null)
            tryCompare(play, "phase", "running", 3000)
            compare(arcadeBackend.joined, [1073741825])
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            // From the Arcade screen, the line of the credits: a joined
            // game's coins go in its engine, a watched one's are the
            // players'.
            moduleRoot.screen = "Arcade"
            play = open("Play.qml", { game: "ssf2t", title: "Super Street Fighter II Turbo (Ann)",
                                      online: { room: 1073741825, host: "Ann", engine: "cps2recomp", watch: false } })
            verify(findText(play, "CPS-2 Recomp: insert a coin in the game") !== null)
            loader.source = ""
            play = open("Play.qml", { game: "ssf2t", title: "Super Street Fighter II Turbo (Bo)",
                                      online: { room: 1073741826, host: "Bo", engine: "cps2recomp", watch: true } })
            verify(play.watching)
            verify(findText(play, "Watching Bo's game online in CPS-2 Recomp") !== null)
            verify(findText(play, "Watching: the players' coins are their own") !== null)
            loader.source = ""
            moduleRoot.screen = "Original"
            play = open("Play.qml", { game: "ssf2t", title: "Super Street Fighter II Turbo", online: { hosting: true } })
            compare(play.engine, "cps2recomp")
            verify(findText(play, "Hosting online in CPS-2 Recomp: others join from Online Games") !== null)
            loader.source = ""
            moduleRoot.netplayPassword = "s3cret"
            play = open("Play.qml", { game: "ssf2t", title: "Super Street Fighter II Turbo", online: { hosting: true } })
            verify(findText(play, "Hosting online in CPS-2 Recomp, out of its lobby: others join with the code the game shows") !== null)
            compare(findText(play, "with a password"), null)
            loader.source = ""
            moduleRoot.netplayPassword = ""
            play = open("Play.qml", { game: "ssf2t", title: "Super Street Fighter II Turbo",
                                      online: { hosting: true, lan: true } })
            verify(findText(play, "Hosting on this network in CPS-2 Recomp: others join from LAN Games") !== null)
        }

        // Host Password for a game a recomp engine hosts: what it does there
        // under the options, out of its lobby; where the engine can't take
        // one, the line says so, and select on it brings the options back,
        // no keys, nothing hosted.
        function test_recompHostPassword() {
            arcadeBackend.hostable = ["pacman"]
            arcadeBackend.passwordNotes = { pacman: { taken: true,
                note: "CPS-2 Recomp takes no password: with one set, Host Online Game hosts it out of the lobby, joined only with the code the game shows" } }
            var games = open("Games.qml")
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Host Password: None", true) !== null }, 1000)
            keyClick(Qt.Key_Up)
            var note = findChild(games, "choiceNote")
            verify(note !== null && note.visible)
            compare(note.text, arcadeBackend.passwordNotes.pacman.note)
            keyClick(Qt.Key_Escape)
            arcadeBackend.passwordNotes = { pacman: { taken: false,
                note: "Spelunkomp can't take a password: its games are hosted for anyone to join" } }
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Host Password: Can't Take One", true) !== null }, 1000)
            compare(findText(games, "Host Password: None", true), null)
            keyClick(Qt.Key_Up)
            compare(note.text, "Spelunkomp can't take a password: its games are hosted for anyone to join")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(games, "Host Password: Can't Take One", true) !== null }, 1000)
            var keys = findChild(games, "passwordKeys")
            verify(keys === null || !keys.visible)
            compare(root.navigations.length, 0)
            compare(moduleRoot.netplayPassword, "")
        }

        // Online Games in the tree with a recomp engine's matches: each
        // marked with its engine, WATCH on one under way, right opening its
        // page, select joining it with its engine, named without the mark.
        function test_recompTree() {
            arcadeBackend.entries = Object.assign({}, arcadeBackend.entries, {
                "top": [{ name: "Online Games", path: "online", isFolder: true }].concat(arcadeBackend.entries.top),
                "online": [{ name: "[RA] Street Fighter II (ann)", path: "room:11", isFolder: false, kind: "room",
                             game: "sf2", room: 11, host: "ann", detail: "Hosted by ann in ES • sf2.zip", password: false },
                           { name: "[CPS2R] Super Street Fighter II Turbo (Bo)", path: "room:1073741826", isFolder: false,
                             kind: "room", game: "ssf2t", room: 1073741826, host: "Bo", password: false,
                             detail: "Under way, hosted by Bo in CPS-2 Recomp's lobby • ssf2t.zip",
                             engine: "cps2recomp", watch: true }]
            })
            var games = open("Games.qml")
            compare(arcadeBackend.openList, "top")
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Hosted by ann in ES") !== null }, 1000)
            // The open folder, as the backend hears it: an engine's own has
            // Auto be that engine.
            compare(arcadeBackend.openList, "online")
            verify(findText(games, ":JOIN") !== null)
            keyClick(Qt.Key_Down)
            tryVerify(function() { return findText(games, "Under way, hosted by Bo in CPS-2 Recomp's lobby") !== null }, 1000)
            verify(findText(games, ":DETAILS") !== null)
            verify(findText(games, ":WATCH") !== null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].params.title, "Super Street Fighter II Turbo (Bo)")
            compare(root.navigations[0].params.online.room, 1073741826)
            compare(root.navigations[0].params.online.engine, "cps2recomp")
            verify(root.navigations[0].params.online.watch)
            keyClick(Qt.Key_Right)
            compare(root.navigations.length, 2)
            compare(root.navigations[1].path, "RecompRoom.qml")
            compare(root.navigations[1].params.room, 1073741826)
        }

        // ── Join by Code ─────────────────────────────────────────────────

        // Join by Code's row as filterGames() gives it, Online Games' last
        // (ArcadeBackend::codeRow()), with the engines installed that take
        // a code; and Online Games with it after these rooms.
        function codeRow(engines) {
            var info = { kind: "code", id: 1073741823, engines: engines || ["CPS-2 Recomp", "SF3comp"] }
            return { set: "", name: "Join by Code", room: info.id, joinCode: true, info: info }
        }
        function onlineWithCode(rows) {
            return { id: "online", name: "Online Games", codeRow: true,
                     sets: rows.map(function(r) { return r.set }).concat([""]), rows: rows.concat([codeRow()]) }
        }
        // A match a service knows the code of, as lookUpCode() finds it.
        function codeMatch(engine, core, set, title) {
            return { engine: engine, core: core, set: set, title: title, version: "2.1.0", players: 2 }
        }

        // On the Arcade screen: Online Games' last row, after every room, with
        // no mark of a room. Its box says what it joins (a match out of its
        // lobby, Host Password's), where the code comes from, what it is like,
        // the engines installed that take one and what the game must be, a
        // short line each; the help line the same in sentences, TYPE CODE in
        // the hint bar. Select, and select held, open its keys (JoinCode.qml).
        function test_codeRowScreen() {
            var ann = lobbyRoom(11, "FinalBurn Neo", "Street Fighter II", "ann",
                                { rom: "sf2", set: "sf2", country: "es", joinable: true, coreMatch: "same",
                                  retroarchMatch: "same" })
            var fighter = recompInfo(1073741825, "Super Street Fighter II Turbo", "Ann")
            arcadeBackend.setLobby({ state: "ready", problem: "", yourCore: "v1.0.0.03", yourCoreState: "read",
                                     yourRetroArch: "1.22.2", yourRetroArchState: "read", rooms: [ann] })
            arcadeBackend.filterList = [onlineWithCode([Object.assign(onlineRow(ann), { name: "[RA] Street Fighter II (ann)" }),
                                                        recompRow(fighter)])].concat(arcadeBackend.filterList)
            moduleRoot.startFilter = "online"
            var screen = openScreen()
            verify(screen.codeRow)
            compare(screen.count, 3)
            compare(screen.listed, 2)
            compare(screen.emptyLine, "")
            verify(findText(screen, "Join by Code", true) !== null)
            verify(!screen.onCode)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            verify(screen.onCode)
            compare(screen.current.name, "Join by Code")
            compare(screen.roomKind, "code")
            verify(!screen.showsCredits)
            verify(!screen.gameBox)
            compare(screen.roomLines.map(function(line) { return line.label }),
                    ["Match", "E.g.", "Code", "Kind", "Example", "Dash", "From", "Engines", "", "Game", "Set Check"])
            compare(screen.roomLines.map(function(line) { return line.value }),
                    ["Not Listed", "Host Password", "6 Characters", "Letters/Digits", "K7Q-M2X", "Optional",
                     "Host's Screen", "CPS-2 Recomp", "SF3comp", "In Library", "Must Pass"])
            compare(roomLineLabels(screen), screen.roomLines.map(function(line) { return line.label }))
            compare(findText(screen, "Hi-Score"), null)
            verify(findText(screen, "Join a match that isn't in its lobby, such as one hosted with Host Password\n"
                                    + "Type the code its host's game shows: 6 letters and digits, as K7Q-M2X, the dash optional\n"
                                    + "In CPS-2 Recomp or SF3comp, with the game in your library, its set check passed\n"
                                    + "Select to type it") !== null)
            verify(findText(screen, ":TYPE CODE") !== null)
            compare(findText(screen, ":JOIN"), null)
            compare(findText(screen, "HOLD:"), null)
            compare(marks(screen), [])
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "JoinCode.qml")
            keyPress(Qt.Key_Return)
            wait(1000)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 2)
            compare(root.navigations[1].path, "JoinCode.qml")
        }

        // No one hosting: Join by Code alone, first, and on the row under it
        // what Online Games says while it lists nothing, which the help line
        // says after what Join by Code does.
        function test_codeRowAlone() {
            arcadeBackend.filterStates = { online: { name: "No Online Games",
                                                     detail: "No one hosts a game you have: host one from a game's options" } }
            arcadeBackend.filterList = [onlineWithCode([])].concat(arcadeBackend.filterList)
            moduleRoot.startFilter = "online"
            var screen = openScreen()
            compare(screen.count, 1)
            compare(screen.listed, 0)
            verify(screen.onCode)
            compare(screen.emptyLine, "No Online Games")
            compare(screen.emptyRow, 1)
            verify(findText(screen, "No Online Games", true) !== null)
            verify(findText(screen, "Select to type it\nNo one hosts a game you have: host one from a game's options") !== null)
            verify(findText(screen, ":TYPE CODE") !== null)
        }

        // No engine installed that joins by code (and Online Play off, where
        // Online Games isn't listed at all): no row, the rooms alone.
        function test_codeRowHidden() {
            var ann = lobbyRoom(11, "FinalBurn Neo", "Street Fighter II", "ann",
                                { rom: "sf2", set: "sf2", country: "es", joinable: true })
            arcadeBackend.filterList = [{ id: "online", name: "Online Games", sets: ["sf2"], rows: [onlineRow(ann)] }]
                .concat(arcadeBackend.filterList)
            moduleRoot.startFilter = "online"
            var screen = openScreen()
            compare(screen.filterId, "online")
            verify(!screen.codeRow)
            compare(screen.count, 1)
            compare(screen.listed, 1)
            compare(findText(screen, "Join by Code"), null)
            keyClick(Qt.Key_Down)
            verify(!screen.onCode)
            compare(findText(screen, ":TYPE CODE"), null)
        }

        // In the tree: Online Games' last row, after the rooms and RetroArch
        // Lobby; the line under the tree says what it does, TYPE CODE in the
        // hint bar, no options to the right; select opens its keys.
        function test_codeTree() {
            arcadeBackend.entries = Object.assign({}, arcadeBackend.entries, {
                "top": [{ name: "Online Games", path: "online", isFolder: true }].concat(arcadeBackend.entries.top),
                "online": [{ name: "[CPS2R] Super Street Fighter II Turbo (Ann)", path: "room:1073741825", isFolder: false,
                             kind: "room", game: "ssf2t", room: 1073741825, host: "Ann", password: false,
                             detail: "Hosted by Ann in CPS-2 Recomp's lobby • ssf2t.zip", engine: "cps2recomp" },
                           { name: "RetroArch Lobby", path: "lobby", isFolder: false, kind: "lobby",
                             detail: "Every game hosted in RetroArch's lobby, of every core, and what the lobby says of each" },
                           { name: "Join by Code", path: "code", isFolder: false, kind: "code",
                             engines: ["CPS-2 Recomp", "SF3comp", "Spelunkomp"] }]
            })
            var games = open("Games.qml")
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Hosted by Ann in CPS-2 Recomp's lobby") !== null }, 1000)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            tryVerify(function() { return findText(games, "In CPS-2 Recomp, SF3comp or Spelunkomp, with the game in your "
                                                          + "library, its set check passed") !== null }, 1000)
            verify(findText(games, "Join a match that isn't in its lobby, such as one hosted with Host Password") !== null)
            verify(findText(games, ":TYPE CODE") !== null)
            compare(findText(games, ":OPTIONS"), null)
            keyClick(Qt.Key_Right)
            compare(root.navigations.length, 0)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "JoinCode.qml")
        }

        // Its keys: the services' letters and digits alone, eight to a row,
        // DEL and OK under them, the box on the first. A keyboard's letters
        // in capitals; its dashes and spaces, and what a code hasn't (0, 1,
        // I, L, O), left out; six at most, shown as the games show them, in
        // two halves. OK only with the six typed, the box on it once they
        // are; DEL takes the last back; a remote types on the keys. Back
        // goes back to the list.
        function test_joinCodeKeys() {
            var page = open("JoinCode.qml")
            verify(page.inFrame)
            var keys = findChild(page, "codeKeys")
            verify(keys.visible)
            verify(keys.activeFocus)
            verify(findText(page, "Join by Code", true) !== null)
            verify(findText(page, "Type the code the host's game shows", true) !== null)
            compare(keys.rows, [["2", "3", "4", "5", "6", "7", "8", "9"], ["A", "B", "C", "D", "E", "F", "G", "H"],
                                ["J", "K", "M", "N", "P", "Q", "R", "S"], ["T", "U", "V", "W", "X", "Y", "Z"],
                                ["DEL", "OK"]])
            compare([keys.row, keys.col], [0, 0])
            verify(findText(page, ":TYPE") !== null)
            verify(findText(page, ":MOVE") !== null)
            verify(findText(page, ":BACK") !== null)
            // A keyboard: capitals, what isn't a code's left out.
            var typed = ["k", "7", "q", "-", " ", "0", "o", "1", "i", "l"]
            for (var i = 0; i < typed.length; ++i)
                keyClick(typed[i])
            compare(keys.text, "K7Q")
            verify(findText(page, "K7Q", true) !== null)
            verify(!keys.complete)
            compare(keys.rows[keys.row][keys.col], "OK")
            compare(findText(page, ":OK"), null)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.codesLooked, [])
            keyClick("M")
            keyClick("2")
            verify(findText(page, "K7Q-M2", true) !== null)
            keyClick("x")
            keyClick("a")
            compare(keys.text, "K7QM2X")
            verify(findText(page, "K7Q-M2X", true) !== null)
            verify(keys.complete)
            verify(findText(page, ":OK") !== null)
            // DEL takes the last back; a remote types it again on the keys,
            // the box on OK with the sixth.
            keyClick(Qt.Key_Left)
            compare(keys.rows[keys.row][keys.col], "DEL")
            verify(findText(page, ":DELETE") !== null)
            keyClick(Qt.Key_Return)
            compare(keys.text, "K7QM2")
            verify(!keys.complete)
            keyClick(Qt.Key_Up)
            compare(keys.rows[keys.row][keys.col], "T")
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            compare(keys.rows[keys.row][keys.col], "P")
            // ◄ ► round a row's ends.
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            compare(keys.rows[keys.row][keys.col], "J")
            keyClick(Qt.Key_Left)
            compare(keys.rows[keys.row][keys.col], "S")
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Return)
            compare(keys.text, "K7QM2K")
            compare(keys.rows[keys.row][keys.col], "OK")
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.codesLooked, ["K7QM2K"])
            // Back from the keys: the list.
            arcadeBackend.codeLookedUp({ state: "error", code: "K7QM2K", title: "No Match With That Code", message: "" })
            keyClick(Qt.Key_Escape)
            compare(root.backs, 0)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // OK looks the code up: the screen says so, the keys resting, back
        // stopping it (an answer after goes nowhere) with the code there to
        // change. Found by one engine's service, it is joined in it by its
        // code; found by two, which engine is asked first, back from that
        // the keys again. What stands in the way is said in the standard
        // window, as the backend words it, back from which is the code as
        // typed; said at once where nothing is asked (Online Play off).
        function test_joinCodeLookUp() {
            var page = open("JoinCode.qml")
            var keys = findChild(page, "codeKeys")
            var notice = findChild(page, "codeNotice")
            var choice = findChild(page, "codeEngines")
            var fighter = codeMatch("cps2recomp", "CPS-2 Recomp", "ssf2t", "Super Street Fighter II Turbo")
            var street = codeMatch("sf3comp", "SF3comp", "sfiii3", "Street Fighter III 3rd Strike")
            var typed = ["k", "7", "q", "m", "2", "x"]
            for (var i = 0; i < typed.length; ++i)
                keyClick(typed[i])
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.codesLooked, ["K7QM2X"])
            compare(page.looking, "K7QM2X")
            verify(!keys.visible)
            verify(findText(page, "Looking up K7Q-M2X…", true) !== null)
            verify(findText(page, ":CANCEL") !== null)
            compare(findText(page, ":TYPE"), null)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.codesLooked, ["K7QM2X"])
            // Back: stopped, the code there to change.
            keyClick(Qt.Key_Escape)
            compare(arcadeBackend.codeCancels, 1)
            compare(page.looking, "")
            verify(keys.visible)
            verify(keys.activeFocus)
            compare(keys.text, "K7QM2X")
            compare(root.backs, 0)
            arcadeBackend.codeLookedUp({ state: "found", code: "K7QM2X", matches: [fighter] })
            compare(root.navigations.length, 0)

            // Found by one engine's: joined in it, by its code.
            keyClick(Qt.Key_Return)
            compare(page.looking, "K7QM2X")
            arcadeBackend.codeLookedUp({ state: "found", code: "K7QM2X", matches: [fighter] })
            compare(page.looking, "")
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Play.qml")
            compare(root.navigations[0].params.game, "ssf2t")
            compare(root.navigations[0].params.title, "Super Street Fighter II Turbo")
            compare(root.navigations[0].params.online.code, "K7QM2X")
            compare(root.navigations[0].params.online.engine, "cps2recomp")
            compare(root.navigations[0].params.online.room, undefined)
            verify(!notice.visible)
            verify(keys.activeFocus)

            // Found by two: which engine first, the second chosen.
            keyClick(Qt.Key_Return)
            arcadeBackend.codeLookedUp({ state: "found", code: "K7QM2X", matches: [fighter, street] })
            verify(choice.visible)
            verify(findText(page, "Which Engine?", true) !== null)
            verify(findText(page, "K7Q-M2X is a match in more than one: join it in", true) !== null)
            verify(findText(page, "CPS-2 Recomp: Super Street Fighter II Turbo", true) !== null)
            verify(findText(page, "SF3comp: Street Fighter III 3rd Strike", true) !== null)
            compare(root.navigations.length, 1)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            verify(!choice.visible)
            compare(root.navigations.length, 2)
            compare(root.navigations[1].params.game, "sfiii3")
            compare(root.navigations[1].params.online.engine, "sf3comp")
            compare(root.navigations[1].params.online.code, "K7QM2X")
            verify(keys.activeFocus)
            // Back from the question: the keys again, nothing joined.
            keyClick(Qt.Key_Return)
            arcadeBackend.codeLookedUp({ state: "found", code: "K7QM2X", matches: [fighter, street] })
            verify(choice.visible)
            keyClick(Qt.Key_Escape)
            verify(!choice.visible)
            verify(keys.activeFocus)
            compare(root.navigations.length, 2)
            compare(root.backs, 0)

            // What stands in the way, in the standard window; back from it,
            // the code as typed.
            var said = [["No Match With That Code", "No match has the code K7Q-M2X. A code lasts 30 minutes: ask the host for the one their game shows now"],
                        ["Another Version", "The match is on CPS-2 Recomp 2.0.0, and you have 2.1.0: the two can't play together"],
                        ["Game Not in Your Library", "The match is of Test Vampire, which isn't in your games folder or hasn't passed CPS-2 Recomp's set check"]]
            for (var s = 0; s < said.length; ++s) {
                keyClick(Qt.Key_Return)
                arcadeBackend.codeLookedUp({ state: "error", code: "K7QM2X", title: said[s][0], message: said[s][1] })
                verify(notice.visible, said[s][0])
                verify(findText(page, said[s][0], true) !== null, said[s][0])
                verify(findText(page, said[s][1], true) !== null, said[s][1])
                keyClick(Qt.Key_Escape)
                verify(!notice.visible)
                verify(keys.activeFocus)
                compare(keys.text, "K7QM2X")
            }
            compare(root.backs, 0)
            // Said at once, nothing looked up: Online Play off, no engine.
            arcadeBackend.codeAnswer = { state: "error", title: "Online Play Is Off",
                                         message: "A code is looked up online: turn on Settings → Arcade → Online Play" }
            keyClick(Qt.Key_Return)
            compare(page.looking, "")
            verify(notice.visible)
            verify(findText(page, "Online Play Is Off", true) !== null)
            verify(findText(page, "A code is looked up online: turn on Settings → Arcade → Online Play", true) !== null)
            keyClick(Qt.Key_Return)
            verify(!notice.visible)
            verify(keys.activeFocus)
            arcadeBackend.codeAnswer = { state: "error", title: "No Engine Joins by Code",
                                         message: "Install CPS-2 Recomp, SF3comp, Spelunkomp or Neogecomp in Settings → Arcade to join a match by its code" }
            keyClick(Qt.Key_Return)
            verify(findText(page, "No Engine Joins by Code", true) !== null)
            keyClick(Qt.Key_Escape)
            compare(root.navigations.length, 2)
            // Gone while it is looked up: the lookup stopped.
            arcadeBackend.codeAnswer = { state: "looking", code: "K7QM2X" }
            keyClick(Qt.Key_Return)
            compare(page.looking, "K7QM2X")
            var cancels = arcadeBackend.codeCancels
            loader.source = ""
            tryCompare(arcadeBackend, "codeCancels", cancels + 1)
        }

        // Through the module's router: Join by Code's keys over the Arcade
        // screen, in the layout's frame as Settings' pages are (inFrame);
        // the match found joined by its code in its engine (Play.qml says so),
        // the keys gone, and the game's end the list again, where it was.
        function test_rootJoinCode() {
            arcadeBackend.engines = { ssf2t: "cps2recomp" }
            arcadeBackend.filterList = [onlineWithCode([])].concat(arcadeBackend.filterList)
            var router = openRoot({ screen: "Arcade", start_filter: "online" })
            var screen = shown(router)
            var page = findChild(router, "pageLayer")
            verify(screen.onCode)
            verify(!router.inFrame)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return page.item !== null && page.item.objectName === "joinCode" })
            tryVerify(function() { return findChild(page.item, "codeKeys").activeFocus })
            verify(router.viewCovered)
            verify(router.coverInFrame)
            verify(router.inFrame)
            verify(!screen.visible)
            var typed = ["k", "7", "q", "m", "2", "x"]
            for (var i = 0; i < typed.length; ++i)
                keyClick(typed[i])
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.codesLooked, ["K7QM2X"])
            arcadeBackend.codeLookedUp({ state: "found", code: "K7QM2X",
                                         matches: [codeMatch("cps2recomp", "CPS-2 Recomp", "ssf2t", "Super Street Fighter II Turbo")] })
            tryCompare(page, "item", null)
            var play = shown(router)
            compare(shownFile(router), "Play.qml")
            verify(!router.inFrame)
            verify(findText(play, "Joining match K7Q-M2X online in CPS-2 Recomp", true) !== null)
            verify(findText(play, "Hold COIN + START to come back to OSD/OS") !== null)
            tryCompare(play, "phase", "running", 6000)
            compare(arcadeBackend.codesJoined, ["cps2recomp:K7QM2X"])
            compare(appCore.added, [["com.osdos.arcade", "recent", "game:ssf2t"]])
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            tryCompare(router, "viewCovered", false)
            compare(shown(router), screen)
            verify(screen.visible)
            tryVerify(function() { return screen.activeFocus })
            verify(screen.onCode)
            compare(root.backs, 0)
            // Back from the keys: the list again.
            keyClick(Qt.Key_Return)
            tryVerify(function() { return page.item !== null })
            tryVerify(function() { return findChild(page.item, "codeKeys").activeFocus })
            keyClick(Qt.Key_Escape)
            tryCompare(page, "item", null)
            verify(!router.inFrame)
            tryVerify(function() { return screen.activeFocus })
            compare(root.backs, 0)
        }

        // Join by Code's keys, what is said while it is looked up, what
        // stands in the way and the engine asked for, on each JAMMA
        // preset's screen, upright and turned, in each Menu Layout: nothing
        // of them crosses the layout's frame.
        readonly property var jammaScreens: [
            { tag: "JAMMA 720x240, 320x240, 1920x240", w: 320, h: 240, px: 1 },
            { tag: "JAMMA 720x288, 1920x288", w: 384, h: 288, px: 1 },
            { tag: "JAMMA 25 kHz", w: 512, h: 384, px: 1 },
            { tag: "JAMMA 720x480i, 640x480i, 31 kHz", w: 640, h: 480, px: 2 },
            { tag: "JAMMA 720x576i", w: 768, h: 576, px: 2 },
            { tag: "JAMMA 240 lines turned", w: 240, h: 180, px: 1 },
            { tag: "JAMMA 288 lines turned", w: 288, h: 216, px: 1 },
            { tag: "JAMMA 25 kHz turned", w: 384, h: 288, px: 1 },
            { tag: "JAMMA 480 lines turned", w: 480, h: 360, px: 1 },
            { tag: "JAMMA 576 lines turned", w: 576, h: 432, px: 1 }
        ]
        // The frame a page's content stays within (tst_controllers.qml's):
        // the content box in Standard, Camcorder's pane beside its icons,
        // Studio Monitor's cover, Broadcast's and Flat Panel's pane.
        function frameOf() {
            if (root.studioLayout)
                return root.chrome.cover
            if (root.broadcastLayout || root.flatLayout)
                return Qt.rect(root.paneX, root.chrome.cover.y, root.paneWidth, root.chrome.cover.height)
            if (root.camcorderLayout)
                return Qt.rect(root.paneX, root.contentBox.y, root.paneWidth, root.contentBox.height)
            return root.contentBox
        }
        function settle(item) {
            for (var round = 0; round < 10; round++) {
                var pending = null
                var find = function(i) {
                    if (pending === null && isPolishScheduled(i))
                        pending = i
                    for (var c = 0; pending === null && c < i.children.length; c++)
                        find(i.children[c])
                }
                find(item)
                if (pending === null)
                    return
                verify(waitForItemPolished(pending))
            }
        }
        // What a page draws outside the frame (tst_controllers.qml's), each
        // as "<what> <side> by <pixels>"; a bar is the content box's.
        function outsideFrame(page) {
            settle(root)
            var frame = frameOf(), out = []
            var walk = function(item, inBar) {
                if (!item.visible || item.opacity <= 0 || item.frameRole === "layer"
                        || String(item).indexOf("IconColumn") === 0)
                    return
                inBar = inBar || ["title", "hints", "help"].indexOf(item.frameRole) >= 0
                var text = item.contentWidth !== undefined && item.font !== undefined
                var drawn = text ? String(item.text) !== ""
                          : item.border !== undefined && item.radius !== undefined
                            ? item.color.a > 0 || item.border.width > 0
                          : item.requestPaint !== undefined
                            || (item.sourceSize !== undefined && item.status === Image.Ready)
                if (drawn && item.width > 0 && item.height > 0) {
                    var w = text ? item.contentWidth : item.width
                    var h = text ? item.contentHeight : item.height
                    var x = !text ? 0 : item.horizontalAlignment === Text.AlignHCenter ? (item.width - w) / 2
                          : item.horizontalAlignment === Text.AlignRight ? item.width - w : 0
                    var y = !text ? 0 : item.verticalAlignment === Text.AlignVCenter ? (item.height - h) / 2
                          : item.verticalAlignment === Text.AlignBottom ? item.height - h : 0
                    var at = item.mapToItem(root, x, y)
                    var l = at.x, t = at.y, r = at.x + w, b = at.y + h
                    for (var a = item.parent; a && a !== root; a = a.parent) {
                        if (!a.clip)
                            continue
                        var c = a.mapToItem(root, 0, 0)
                        l = Math.max(l, c.x)
                        t = Math.max(t, c.y)
                        r = Math.min(r, c.x + a.width)
                        b = Math.min(b, c.y + a.height)
                    }
                    var f = inBar ? root.contentBox : frame
                    var by = { left: f.x - l, top: f.y - t, right: r - f.x - f.width, bottom: b - f.y - f.height }
                    var name = (item.objectName || String(item).replace(/(_QML.*|\(.*)$/, ""))
                               + (text ? " \"" + String(item.text).substring(0, 24) + "\"" : "")
                    for (var side in by) {
                        if (r > l && b > t && by[side] > 0.5)
                            out.push(name + " " + side + " by " + by[side].toFixed(1))
                    }
                }
                for (var i = 0; i < item.children.length; i++)
                    walk(item.children[i], inBar)
            }
            walk(page, false)
            return out
        }
        function test_joinCodeInFrame_data() {
            var data = []
            for (var s = 0; s < jammaScreens.length; s++) {
                for (var l = 0; l < root.menuLayouts.length; l++)
                    data.push(Object.assign({}, jammaScreens[s], { tag: jammaScreens[s].tag + ", " + root.menuLayouts[l],
                                                                   layout: root.menuLayouts[l] }))
            }
            return data
        }
        function test_joinCodeInFrame(data) {
            tryVerify(function() { return vcrFont.status === FontLoader.Ready })
            root.globalFont = vcrFont.name
            root.width = data.w
            root.height = data.h
            root.px = data.px
            root.menuLayout = data.layout
            root.framed = data.layout === "Camcorder"
            root.setFrame([{ icon: "tv" }, { icon: "joystick" }, { icon: "gamepad" }, { icon: "gear" }], 1, false, false)
            var look = function(what, page) { compare(outsideFrame(page).join("; "), "", what) }
            var page = open("JoinCode.qml")
            var keys = findChild(page, "codeKeys")
            verify(keys.fontSize >= 6)
            look("the keys", page)
            // The message over the keys, not on them.
            var message = findText(page, "Type the code the host's game shows", true)
            verify(message.mapToItem(root, 0, message.contentHeight).y <= keys.mapToItem(root, 0, 0).y)
            var typed = ["k", "7", "q", "m", "2", "x"]
            for (var i = 0; i < typed.length; ++i)
                keyClick(typed[i])
            look("the keys, the code typed", page)
            keyClick(Qt.Key_Return)
            look("looking it up", page)
            arcadeBackend.codeLookedUp({ state: "error", code: "K7QM2X", title: "No Match With That Code",
                                         message: "No match has the code K7Q-M2X. A code lasts 30 minutes: ask the host for the one their game shows now" })
            look("no match", page)
            keyClick(Qt.Key_Escape)
            keyClick(Qt.Key_Return)
            arcadeBackend.codeLookedUp({ state: "found", code: "K7QM2X",
                                         matches: [codeMatch("cps2recomp", "CPS-2 Recomp", "ssf2t", "Super Street Fighter II Turbo"),
                                                   codeMatch("sf3comp", "SF3comp", "sfiii3", "Street Fighter III 3rd Strike")] })
            look("which engine", page)
        }

        // Whether a PixelIcon of this name shows in it.
        function hasIcon(item, name) {
            if (item.visible && item.name === name && item.pixel !== undefined)
                return true
            for (var i = 0; i < item.children.length; i++) {
                if (hasIcon(item.children[i], name))
                    return true
            }
            return false
        }

        // A game of the local network's that isn't here (lanGame()): Metal
        // Slug, whose files its host sends, in FinalBurn Neo.
        function slug(with_) {
            return Object.assign({ state: "offered", title: "Metal Slug", host: "ann", size: 12400000,
                                   files: ["mslug.zip", "neogeo.zip"], needs: "", needsSize: "", error: "", again: true },
                                 with_)
        }

        // Its page: what there is to download and from whom, asked; how far
        // it has come, back giving up on it; checked; then Join, or Watch in
        // its engine, or its password first. What stands in the way, tried
        // again, and a host that has gone, said by the names it had.
        function test_lanGetPage() {
            arcadeBackend.lanGameStore.games[7] = slug()
            var page = open("LanGet.qml", { room: 7 })
            compare(arcadeBackend.lanReads, 1)
            verify(findText(page, "Get This Game?") !== null)
            verify(findText(page, "Metal Slug isn't in your games folder: ann sends it", true) !== null)
            verify(findText(page, "mslug.zip and neogeo.zip, 12 MB", true) !== null)
            compare(page.choices.map(function(choice) { return choice.label }), ["Download", "Not Now"])
            // Not now: back, nothing asked for.
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(root.backs, 1)
            compare(arcadeBackend.lanGot, [])
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.lanGot, [7])
            arcadeBackend.setLanGame(7, { state: "getting" })
            verify(findText(page, "Metal Slug from ann", true) !== null)
            compare(page.choices.length, 0)
            verify(findText(page, ":CANCEL") !== null)
            var bar = findChild(page, "lanGetBar")
            compare(bar.width, 0)
            arcadeBackend.lanGameStore.progress = { received: 6200000, total: 12400000 }
            arcadeBackend.lanGameProgressChanged()
            verify(findText(page, "6 MB of 12 MB", true) !== null)
            fuzzyCompare(bar.width, (bar.parent.width - 4 * root.px) / 2, 1)
            // Select has nothing to do meanwhile.
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.lanGot, [7])
            arcadeBackend.setLanGame(7, { state: "reading" })
            verify(findText(page, "Checking the Game") !== null)
            compare(findText(page, "MB"), null)
            arcadeBackend.setLanGame(7, { state: "failed", error: "ann's mslug.zip has changed" })
            verify(findText(page, "Not Downloaded") !== null)
            verify(findText(page, "ann's mslug.zip has changed", true) !== null)
            compare(page.choices.map(function(choice) { return choice.label }), ["Try Again", "Back"])
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.lanGot, [7, 7])
            // Ready: joined as a listed room is, with its password asked.
            arcadeBackend.setLanGame(7, { state: "ready", set: "mslug", password: true, watch: false, engine: "" })
            verify(findText(page, "Metal Slug is ready here now", true) !== null)
            compare(page.choices.map(function(choice) { return choice.label }), ["Join", "Not Now"])
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Play.qml")
            compare(root.navigations[0].params.game, "mslug")
            compare(root.navigations[0].params.title, "Metal Slug")
            compare(root.navigations[0].params.online.room, 7)
            verify(root.navigations[0].params.online.lan)
            verify(root.navigations[0].params.online.locked)
            compare(root.navigations[0].params.online.engine, undefined)
            // One that can't be, whose host still hosts it: back alone.
            arcadeBackend.setLanGame(7, { state: "failed", error: "Files of it are missing", again: false })
            compare(page.choices.map(function(choice) { return choice.label }), ["Back"])
            // Its host gone: by the names it had.
            arcadeBackend.lanGameStore.games = {}
            arcadeBackend.lanRoomsChanged()
            verify(findText(page, "No Longer Hosted") !== null)
            verify(findText(page, "ann no longer hosts Metal Slug on this network", true) !== null)
            var stops = arcadeBackend.lanStops
            keyClick(Qt.Key_Escape)
            compare(root.backs, 2)
            compare(arcadeBackend.lanStops, stops + 1)
        }
        // One whose engine isn't here: that first, as its page in Settings
        // downloads it, waiting for another's where it does; its files after;
        // or that alone, the game being here. Under way, Watch. Refused, why.
        function test_lanGetEngine() {
            arcadeBackend.lanGameStore.games[8] = slug({ title: "Test Fighter", files: ["tfight.zip"], size: 400000,
                                                         needs: "CPS-2 Recomp", needsSize: "some 700 MB" })
            var page = open("LanGet.qml", { room: 8 })
            verify(findText(page, "CPS-2 Recomp (some 700 MB), then tfight.zip, 0.4 MB", true) !== null)
            arcadeBackend.lanGetResult = false
            arcadeBackend.error = "A game is still running"
            keyClick(Qt.Key_Return)
            verify(findText(page, "A game is still running", true) !== null)
            compare(page.choices.map(function(choice) { return choice.label }), ["Try Again", "Back"])
            arcadeBackend.lanGetResult = true
            keyClick(Qt.Key_Return)
            arcadeBackend.setLanGame(8, { state: "engine", waits: "Waiting for SF3comp's download" })
            verify(findText(page, "CPS-2 Recomp, which Test Fighter plays in", true) !== null)
            verify(findText(page, "Waiting for SF3comp's download", true) !== null)
            arcadeBackend.setLanGame(8, { waits: undefined })
            arcadeBackend.lanGameStore.progress = { received: 45, total: 100 }
            arcadeBackend.lanGameProgressChanged()
            verify(findText(page, "45%, some 700 MB", true) !== null)
            // It goes on by itself: back isn't cancel.
            compare(findText(page, ":CANCEL"), null)
            // Its files next, from nothing.
            arcadeBackend.lanGameStore.progress = { received: 0, total: 400000 }
            arcadeBackend.setLanGame(8, { state: "getting" })
            verify(findText(page, "0 MB of 0.4 MB", true) !== null)
            compare(findChild(page, "lanGetBar").width, 0)
            arcadeBackend.setLanGame(8, { state: "ready", set: "tfight", watch: true, engine: "cps2recomp" })
            compare(page.choices[0].label, "Watch")
            keyClick(Qt.Key_Return)
            compare(root.navigations[0].params.online.engine, "cps2recomp")
            verify(root.navigations[0].params.online.watch)
            // The engine alone.
            arcadeBackend.lanGameStore.games[8] = slug({ title: "Test Fighter", files: [], size: 0,
                                                         needs: "CPS-2 Recomp", needsSize: "some 700 MB" })
            page = open("LanGet.qml", { room: 8 })
            verify(findText(page, "Test Fighter plays in CPS-2 Recomp, which isn't ready here", true) !== null)
            verify(findText(page, "CPS-2 Recomp (some 700 MB)", true) !== null)
        }
        // On each JAMMA preset's screen, upright and turned, in each Menu
        // Layout: nothing of it crosses the layout's frame.
        function test_lanGetInFrame_data() { return test_joinCodeInFrame_data() }
        function test_lanGetInFrame(data) {
            tryVerify(function() { return vcrFont.status === FontLoader.Ready })
            root.globalFont = vcrFont.name
            root.width = data.w
            root.height = data.h
            root.px = data.px
            root.menuLayout = data.layout
            root.framed = data.layout === "Camcorder"
            root.setFrame([{ icon: "tv" }, { icon: "joystick" }, { icon: "gamepad" }, { icon: "gear" }], 1, false, false)
            arcadeBackend.lanGameStore.games[7] = slug({ title: "Super Street Fighter II Turbo", host: "living-room",
                                                         files: ["ssf2tu.zip", "ssf2t.zip"],
                                                         needs: "CPS-2 Recomp", needsSize: "some 700 MB" })
            var page = open("LanGet.qml", { room: 7 })
            var look = function(what) { compare(outsideFrame(page).join("; "), "", what) }
            look("what there is to download")
            arcadeBackend.lanGameStore.progress = { received: 45, total: 100 }
            arcadeBackend.setLanGame(7, { state: "engine" })
            arcadeBackend.lanGameProgressChanged()
            look("the engine")
            arcadeBackend.setLanGame(7, { state: "getting" })
            look("the files")
            arcadeBackend.setLanGame(7, { state: "failed",
                                          error: "There is no room for ssf2tu.zip in the games folder: it needs 137 MB" })
            look("no room")
            arcadeBackend.setLanGame(7, { state: "ready", set: "ssf2tu" })
            look("ready")
        }

        // In LAN Games, on the Arcade screen: marked with ▼, its box and the
        // help line saying what there is to download, select opening its page
        // over the list; joined, the page goes, and the game's end is the
        // list again. In a recomp engine, held select has its page, whose
        // Download opens it too, back from which is that page.
        function test_rootLanGet() {
            var ann = { kind: "lan", id: 7, title: "Metal Slug", host: "ann", address: "192.168.1.20", core: "FinalBurn Neo",
                        coreHere: true, joinable: false, get: { files: ["mslug.zip", "neogeo.zip"], size: 12400000 } }
            var bo = recompInfo(8, "Test Fighter", "Bo",
                                { lan: true, address: "192.168.1.30", port: 7845, minutes: -1, code: "", joinable: false,
                                  engineHere: false, yourVersion: "", file: "", set: "",
                                  why: "CPS-2 Recomp isn't installed here: it is downloaded too (some 700 MB)",
                                  get: { files: ["tfight.zip"], size: 400000, engine: "CPS-2 Recomp", engineSize: "some 700 MB" } })
            arcadeBackend.recompStore = { data: { 8: bo } }
            arcadeBackend.lanGameStore.games = { 7: slug(), 8: slug({ title: "Test Fighter", host: "Bo" }) }
            arcadeBackend.filterList = [{ id: "lan", name: "LAN Games", sets: ["", ""],
                                          rows: [{ set: "", name: "[RA] Metal Slug (ann)", room: 7, host: "ann", lan: true, get: true,
                                                   detail: "Hosted by ann at 192.168.1.20 on this network", info: ann },
                                                 Object.assign(recompRow(bo), { set: "", get: true })] }]
                                       .concat(arcadeBackend.filterList)
            var router = openRoot({ screen: "Arcade", start_filter: "lan" })
            var screen = shown(router)
            var page = findChild(router, "pageLayer")
            compare(screen.roomLines[1].label, "Download")
            compare(screen.roomLines[1].value, "12 MB")
            verify(findText(screen, "Select to download it") !== null)
            verify(findText(screen, ":DOWNLOAD") !== null)
            compare(findText(screen, ":JOIN"), null)
            verify(hasIcon(screen, "down"))
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            tryVerify(function() { return page.item !== null && page.item.objectName === "lanGet" })
            verify(router.viewCovered)
            verify(router.coverInFrame)
            verify(!screen.visible)
            tryVerify(function() { return page.item.activeFocus })
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.lanGot, [7])
            arcadeBackend.setLanGame(7, { state: "ready", set: "mslug", password: false, watch: false, engine: "" })
            keyClick(Qt.Key_Return)
            tryCompare(page, "item", null)
            compare(shownFile(router), "Play.qml")
            tryCompare(shown(router), "phase", "running", 6000)
            compare(arcadeBackend.lanJoined, [7])
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            tryCompare(router, "viewCovered", false)
            compare(shown(router), screen)
            tryVerify(function() { return screen.activeFocus })
            // The recomp engine's: what it needs, the engine marked missing.
            keyClick(Qt.Key_Down)
            verify(findText(screen, "Select to download what it needs here: CPS-2 Recomp (some 700 MB), then tfight.zip, 0.4 MB") !== null)
            verify(findText(screen, ":DOWNLOAD") !== null)
            verify(findText(screen, ":DETAILS") !== null)
            compare(screen.roomLines.map(function(line) { return line.label }),
                    ["Game", "Files", "Engine", "Host", "Address", "Port", "Version", "Players", "Match", "Connection",
                     "Can Join"])
            compare(screen.roomLines[10].value, "Once Downloaded")
            screen.navigateTo("RecompRoom.qml", { room: 8, lan: true }, {})
            tryVerify(function() { return page.item !== null && page.item.lines !== undefined })
            compare(page.item.lines.slice(0, 3).map(function(line) { return line.label }), ["Download", "Game", "Files"])
            verify(findText(page.item, ":DOWNLOAD") !== null)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return page.item !== null && page.item.objectName === "lanGet" })
            tryVerify(function() { return page.item.activeFocus })
            keyClick(Qt.Key_Escape)
            tryVerify(function() { return page.item !== null && page.item.lines !== undefined })
            tryVerify(function() { return page.item.activeFocus })
            keyClick(Qt.Key_Escape)
            tryCompare(page, "item", null)
            tryVerify(function() { return screen.activeFocus })
            compare(root.backs, 0)
        }
        // One with a password: typed first, the page gone with it.
        function test_rootLanGetPassword() {
            arcadeBackend.lanGameStore.games = { 7: slug({ state: "ready", set: "mslug", password: true, watch: false, engine: "" }) }
            var router = openRoot({ screen: "Arcade" })
            var page = findChild(router, "pageLayer")
            shown(router).navigateTo("LanGet.qml", { room: 7 }, {})
            tryVerify(function() { return page.item !== null && page.item.objectName === "lanGet" })
            tryVerify(function() { return page.item.activeFocus })
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.lanJoined, [])
            verify(page.item !== null)
            var prompt = findText(router, "Password", false)
            verify(prompt !== null)
            // Back from it: the page again, still ready.
            keyClick(Qt.Key_Escape)
            tryVerify(function() { return page.item !== null && page.item.activeFocus })
            keyClick(Qt.Key_Return)
            keyClick("a")
            keyClick("b")
            keyClick(Qt.Key_Return)
            tryCompare(page, "item", null)
            compare(shownFile(router), "Play.qml")
            tryVerify(function() { return arcadeBackend.lanJoined.length === 1 }, 6000)
        }
        // In the tree: the line says so, and select opens the page.
        function test_lanGetTree() {
            arcadeBackend.entries = Object.assign({}, arcadeBackend.entries, {
                "top": [{ name: "LAN Games", path: "lan", isFolder: true }].concat(arcadeBackend.entries.top),
                "lan": [{ name: "Metal Slug (ann)", path: "lan:7", isFolder: false, kind: "room", game: "", get: true,
                          room: 7, host: "ann", lan: true,
                          detail: "Hosted by ann at 192.168.1.20 on this network • Not in your games folder: mslug.zip, 12 MB to download" }]
            })
            var games = open("Games.qml")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(games, "Metal Slug (ann)") !== null })
            keyClick(Qt.Key_Down)
            verify(findText(games, "Not in your games folder: mslug.zip, 12 MB to download\nSelect to download it") !== null)
            verify(findText(games, ":DOWNLOAD") !== null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "LanGet.qml")
            compare(root.navigations[0].params.room, 7)
        }

        // LAN Games in the tree: select joins a room at its host on the
        // local network, the line under the tree saying who hosts it and
        // their versions against ours; a game's options host it on the
        // network alone.
        function test_lanTree() {
            arcadeBackend.entries = Object.assign({}, arcadeBackend.entries, {
                "top": [{ name: "LAN Games", path: "lan", isFolder: true }].concat(arcadeBackend.entries.top),
                "lan": [{ name: "Street Fighter II (ann)", path: "lan:1", isFolder: false, kind: "room", game: "sf2",
                          room: 1, host: "ann", lan: true,
                          detail: "Hosted by ann at 192.168.1.20 on this network • sf2.zip • Its RetroArch is 1.21.0, yours 1.22.2" }]
            })
            arcadeBackend.lanHostable = ["pacman"]
            var games = open("Games.qml")
            // The network asked as LAN Games opens, and again while it is
            // open; not while it is shut.
            var lanRefresh = findChild(games, "lanRefresh")
            verify(!lanRefresh.running)
            compare(arcadeBackend.lanReads, 0)
            keyClick(Qt.Key_Right)
            tryVerify(function() { return lanRefresh.running }, 1000)
            tryCompare(arcadeBackend, "lanReads", 1, 1000)
            tryVerify(function() { return findText(games, "Its RetroArch is 1.21.0, yours 1.22.2") !== null }, 1000)
            verify(findText(games, ":JOIN") !== null)
            keyClick(Qt.Key_Right)
            compare(findText(games, "Add to Favorites"), null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Play.qml")
            compare(root.navigations[0].params.game, "sf2")
            compare(root.navigations[0].params.online.room, 1)
            compare(root.navigations[0].params.online.host, "ann")
            verify(root.navigations[0].params.online.lan)
            // Pac-Man, in Favorites: hosted on the network from its options,
            // the last of them; not online, with Online Play off.
            keyClick(Qt.Key_Left)
            tryVerify(function() { return !lanRefresh.running }, 1000)
            compare(arcadeBackend.lanReads, 1)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Host LAN Game") !== null }, 1000)
            compare(findText(games, "Host Online Game"), null)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 2)
            compare(root.navigations[1].params.game, "pacman")
            verify(root.navigations[1].params.online.hosting)
            verify(root.navigations[1].params.online.lan)
        }

        // The Arcade screen's LAN Games: no picture, the box in the frame's
        // place saying what the host answered with, its core and RetroArch
        // against ours, the help line saying who hosts the room first, select
        // joining it at its host; a game's options host it on the network
        // alone.
        function test_lanScreen() {
            arcadeBackend.filterList = [{ id: "lan", name: "LAN Games", sets: ["sf2"],
                                          rows: [{ set: "sf2", name: "Street Fighter II (ann)", favorite: false, room: 1,
                                                   host: "ann", lan: true,
                                                   detail: "Hosted by ann at 192.168.1.20 on this network • sf2.zip",
                                                   info: lanRoom(1, "Street Fighter II", "ann",
                                                                 { coreVersion: "v1.0.0.03", coreMatch: "same",
                                                                   retroarch: "1.21.0", retroarchMatch: "other" }) }] }]
                                        .concat(arcadeBackend.filterList)
            arcadeBackend.lanHostable = ["sf2"]
            moduleRoot.startFilter = "lan"
            var screen = openScreen()
            compare(screen.filterId, "lan")
            // The network asked as the screen comes up, and again while it is
            // up; not while a game is played, and at once after.
            var lanRefresh = findChild(screen, "lanRefresh")
            verify(lanRefresh.running)
            tryCompare(arcadeBackend, "lanReads", 1, 1000)
            arcadeBackend.running = true
            verify(!lanRefresh.running)
            arcadeBackend.running = false
            verify(lanRefresh.running)
            tryCompare(arcadeBackend, "lanReads", 2, 1000)
            // Nor under the screen saver: a cabinet left on this screen
            // doesn't ask the network for as long as it stands there.
            root.screenSaverActive = true
            verify(!lanRefresh.running)
            root.screenSaverActive = false
            verify(lanRefresh.running)
            verify(findText(screen, "Street Fighter II (ann)") !== null)
            verify(findText(screen, ":JOIN") !== null)
            // No picture: the box, in the frame's place from the column's
            // top, says what the host answered with, its core and RetroArch
            // against ours; the help line says who hosts it first, then the
            // game's full name and what it is.
            verify(screen.onRoom)
            verify(!screen.gameBox)
            verify(!findChild(screen, "preview").visible)
            var box = findChild(screen, "infoBox")
            compare(box.y, Math.round(screen.areaTop * screen.v))
            compare(findText(screen, "Hi-Score"), null)
            compare(screen.roomLines.map(function(line) { return line.label }),
                    ["Game", "File", "Host", "Address", "Core", "Version", "RetroArch", "System", "Password", "Connection"])
            compare(roomLineLabels(screen), screen.roomLines.map(function(line) { return line.label }))
            compare(screen.roomLines[4].icons, ["ok"])
            compare(screen.roomLines[5].icons, ["ok"])
            compare(screen.roomLines[6].icons, ["no"])
            compare(screen.roomLines[9].value, "LAN")
            verify(findText(screen, "192.168.1.20", true) !== null)
            verify(findText(screen, "sf2.zip", true) !== null)
            verify(findText(screen, "1.21.0", true) !== null)
            verify(findText(screen, "unix ARMv8", true) !== null)
            compare(screen.about.split("\n"),
                    ["Hosted by ann at 192.168.1.20 on this network • sf2.zip",
                     "Street Fighter II: The World Warrior (World 910522)", "Capcom", "1991", "2 Players", "CPS-1"])
            verify(findText(screen, "Hosted by ann at 192.168.1.20 on this network") !== null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].params.game, "sf2")
            compare(root.navigations[0].params.online.room, 1)
            compare(root.navigations[0].params.online.host, "ann")
            verify(root.navigations[0].params.online.lan)
            // All Games, on its first game, Street Fighter II again: the line
            // its own, the picture's frame back with the box under it and the
            // game's scores in it, and hosted on the network from its options.
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "all")
            compare(screen.currentSet, "sf2")
            compare(findText(screen, "Hosted by ann at 192.168.1.20 on this network"), null)
            verify(!screen.onRoom)
            verify(findChild(screen, "preview").visible)
            compare(box.y, Math.round(screen.infoTop * screen.v))
            verify(findText(screen, "Hi-Score") !== null)
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Host LAN Game") !== null }, 1500)
            keyRelease(Qt.Key_Return)
            compare(findText(screen, "Host Online Game"), null)
            keyClick(Qt.Key_Down)   // after Play, with what starts the game
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 2)
            compare(root.navigations[1].params.game, "sf2")
            verify(root.navigations[1].params.online.hosting)
            verify(root.navigations[1].params.online.lan)
        }

        // LAN Games with no game, there while LAN Play is on: why in the
        // list's place and on the help line, as the backend says it, and
        // nothing to select.
        function test_lanScreenEmpty() {
            arcadeBackend.filterList = [{ id: "lan", name: "LAN Games", sets: [], rows: [] }]
                                        .concat(arcadeBackend.filterList)
            moduleRoot.startFilter = "lan"
            var screen = openScreen()
            compare(screen.filterId, "lan")
            compare(screen.count, 0)
            verify(findText(screen, "No LAN Games") !== null)
            verify(findText(screen, "No one on this network hosts a game you have") !== null)
            // As the backend's word changes and the filters are read again.
            arcadeBackend.lanState = { name: "FinalBurn Neo Not Installed",
                                       detail: "LAN games play in FinalBurn Neo or a recomp engine: Settings → Arcade" }
            arcadeBackend.gamesChanged()
            verify(findText(screen, "FinalBurn Neo Not Installed") !== null)
            verify(findText(screen, "LAN games play in FinalBurn Neo or a recomp engine") !== null)
            compare(findText(screen, "No LAN Games"), null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 0)
            // On to All Games: none of it there.
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "all")
            compare(findText(screen, "FinalBurn Neo Not Installed"), null)
        }

        // A host's name ending in s takes the apostrophe alone.
        function test_playJoinsANameEndingInS() {
            var play = open("Play.qml", { game: "sf2", title: "Street Fighter II (james)",
                                          online: { room: 1, host: "james", lan: true } })
            verify(findText(play, "Joining james' game on this network") !== null)
            tryCompare(play, "phase", "running", 3000)
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
        }

        // A room on the local network joined from the game's screen says
        // whose game it is and joins it at its host; a game hosted there
        // says so and hosts it; and with Start Info Screen off, the router
        // joins and hosts straight from the list.
        function test_playLan() {
            var play = open("Play.qml", { game: "sf2", title: "Street Fighter II (ann)",
                                          online: { room: 1, host: "ann", lan: true } })
            verify(!play.takesCredits)
            verify(findText(play, "Joining ann's game on this network") !== null)
            tryCompare(play, "phase", "running", 3000)
            compare(arcadeBackend.lanJoined, [1])
            compare(arcadeBackend.joined, [])
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II", online: { hosting: true, lan: true } })
            verify(findText(play, "Hosting on this network: others join from LAN Games") !== null)
            tryCompare(play, "phase", "running", 3000)
            compare(arcadeBackend.lanHosted, ["sf2"])
            compare(arcadeBackend.hosted, [])
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            loader.source = ""
            appCore.added = []
            var router = openRoot({ start_info: false })
            router.playGame({ game: "sf2", title: "Street Fighter II (ann)", online: { room: 1, host: "ann", lan: true } }, {})
            tryVerify(function() { return arcadeBackend.lanJoined.length === 2 })
            compare(arcadeBackend.started, [])
            compare(arcadeBackend.joined, [])
            compare(appCore.added, [["com.osdos.arcade", "recent", "game:sf2"]])
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            compare(router.playing, null)
            router.playGame({ game: "sf2", title: "Street Fighter II", online: { hosting: true, lan: true } }, {})
            tryVerify(function() { return arcadeBackend.lanHosted.length === 2 })
            compare(arcadeBackend.lanHosted, ["sf2", "sf2"])
            compare(arcadeBackend.hosted, [])
            compare(arcadeBackend.started, [])
            compare(arcadeBackend.passwords, ["", "", "", ""])
        }

        // Whether anything on the screen shows this: a line drawn, not what
        // a password's keyboard holds (its text).
        function drawsText(item, text) {
            if (item.objectName !== "passwordKeys" && item.text !== undefined && item.visible
                    && String(item.text).indexOf(text) >= 0)
                return true
            for (var i = 0; i < item.children.length; i++) {
                if (drawsText(item.children[i], text))
                    return true
            }
            return false
        }

        // Hosting from a game's options: no password unless one is typed
        // (Host Password: None), so hosting stays one select. Typed on the
        // keyboard, a star for each letter, the options are back with Host
        // Password: Set and the cursor on Host Online Game, and the game
        // hosted takes it (Root.qml's netplayPassword), its page saying it
        // goes with one. Back from the keys leaves it as it was; the options
        // closed any other way forget it, and every game hosted asks again.
        function test_hostPassword() {
            arcadeBackend.hostable = ["pacman"]
            arcadeBackend.lanHostable = ["pacman"]
            var games = open("Games.qml")
            // Pac-Man's options, in Favorites: Host Online Game first.
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Host Password: None", true) !== null }, 1000)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            verify(root.navigations[0].params.online.hosting)
            compare(moduleRoot.netplayPassword, "")
            // Host Password, the last of the options: the keyboard, empty.
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Host Password: None", true) !== null }, 1000)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            var keys = findChild(games, "passwordKeys")
            verify(keys !== null && keys.visible)
            verify(keys.activeFocus)
            compare(keys.text, "")
            verify(keys.masked && keys.caseSensitive && keys.allowEmpty)
            verify(findText(games, "Host Password", true) !== null)
            verify(findText(games, "None lets anyone join", true) !== null)
            keyClick("S")
            keyClick("3")
            keyClick("#")
            verify(findText(games, "***", true) !== null)
            verify(!drawsText(games, "S3#"))
            keyClick(Qt.Key_Return)
            verify(!keys.visible)
            compare(keys.text, "")
            tryVerify(function() { return findText(games, "Host Password: Set", true) !== null }, 1000)
            // Back from the keys, opened on it: as it was, the cursor on
            // Host Password; ▼ round to Host Online Game, which hosts with it.
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            verify(keys.visible)
            compare(keys.text, "S3#")
            verify(findText(games, "***", true) !== null)
            keyClick(Qt.Key_Escape)
            verify(!keys.visible)
            compare(keys.text, "")
            tryVerify(function() { return findText(games, "Host Password: Set", true) !== null }, 1000)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 2)
            verify(root.navigations[1].params.online.hosting)
            verify(!root.navigations[1].params.online.lan)
            compare(moduleRoot.netplayPassword, "S3#")
            moduleRoot.netplayPassword = ""
            // Typed, then the options closed by back: forgotten.
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Host Password: None", true) !== null }, 1000)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            keyClick("x")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(games, "Host Password: Set", true) !== null }, 1000)
            keyClick(Qt.Key_Escape)
            compare(findText(games, "Host Password: Set", true), null)
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Host Password: None", true) !== null }, 1000)
            // On the local network: typed, the cursor back on Host Online
            // Game, then ▼ to Host LAN Game.
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            keyClick("y")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return findText(games, "Host Password: Set", true) !== null }, 1000)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 3)
            verify(root.navigations[2].params.online.lan)
            compare(moduleRoot.netplayPassword, "y")
            // The game started with it, which the router then forgets, its
            // page saying it goes with one.
            var play = open("Play.qml", root.navigations[2].params)
            verify(findText(play, "Hosting on this network with a password: others join from LAN Games") !== null)
            tryCompare(play, "phase", "running", 3000)
            compare(arcadeBackend.lanHosted, ["pacman"])
            compare(arcadeBackend.passwords, ["y"])
            compare(moduleRoot.netplayPassword, "")
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
        }

        // A room of Online Games' or LAN Games' with a password, on the
        // Arcade screen: the lock at its row's end, the box saying it has
        // one, the help line that it is typed as it is joined, and select
        // joining it as one whose password is asked for (Root.qml); one
        // without, no mark, and joined straight.
        function test_screenLockedRooms_data() {
            return [{ tag: "online", id: "online", lan: false }, { tag: "on the local network", id: "lan", lan: true }]
        }
        function test_screenLockedRooms(data) {
            var room = function(id, title, host, more) {
                return data.lan ? lanRoom(id, title, host, more)
                                : lobbyRoom(id, "FinalBurn Neo", title, host, Object.assign({ joinable: true }, more))
            }
            var ann = room(11, "Street Fighter II", "ann", { rom: "sf2", set: "sf2" })
            var bob = room(14, "Metal Slug", "bob", { rom: "mslug", set: "mslug", password: true })
            var row = function(r) {
                return { set: r.set, name: r.title + " (" + r.host + ")", favorite: false, room: r.id, host: r.host,
                         lan: data.lan, detail: "Hosted by " + r.host, password: r.password, info: r }
            }
            arcadeBackend.filterList = [{ id: data.id, name: data.lan ? "LAN Games" : "Online Games",
                                          sets: ["sf2", "mslug"], rows: [row(ann), row(bob)] }]
                                       .concat(arcadeBackend.filterList)
            moduleRoot.startFilter = data.id
            var screen = openScreen()
            compare(screen.current.room, 11)
            compare(marks(screen), ["lock"])
            compare(findText(screen, "It has a password"), null)
            keyClick(Qt.Key_Down)
            compare(screen.current.room, 14)
            verify(findText(screen, "It has a password: select to type it and join") !== null)
            var password = screen.roomLines.filter(function(line) { return line.label === "Password" })
            compare(password.length, 1)
            compare(password[0].value, "Yes")
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].params.game, "mslug")
            compare(root.navigations[0].params.online.room, 14)
            compare(root.navigations[0].params.online.lan, data.lan)
            verify(root.navigations[0].params.online.locked)
            keyClick(Qt.Key_Up)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 2)
            compare(root.navigations[1].params.online.room, 11)
            verify(!root.navigations[1].params.online.locked)
        }

        // A room with a password joined (online.locked): its password asked
        // for first, over the list, on the keyboard, a star for each letter
        // and none of them shown; OK joins with it, which the router then
        // forgets. A game whose host turned it away says so as it ends, and
        // chosen again asks again, the keys empty; back from them joins
        // nothing and leaves the list as it was, with its keys. Online with
        // Start Info Screen on, and on the local network straight from the
        // list.
        function test_rootJoinPassword_data() {
            return [{ tag: "online", lan: false, startInfo: true },
                    { tag: "on the local network, from the list", lan: true, startInfo: false }]
        }
        function test_rootJoinPassword(data) {
            var router = openRoot({ screen: "Arcade", start_info: data.startInfo })
            var screen = shown(router)
            var prompt = findChild(router, "joinPassword")
            var game = { game: "mslug", title: "Metal Slug (bob)",
                         online: { room: 14, host: "bob", lan: data.lan, locked: true } }
            router.playGame(game)
            verify(prompt.visible)
            verify(router.gameUp)
            var keys = findChild(prompt, "passwordKeys")
            verify(keys.activeFocus)
            verify(keys.masked && keys.caseSensitive && !keys.allowEmpty)
            verify(findText(prompt, "Join bob's game") !== null)
            verify(findText(prompt, "Password", true) !== null)
            compare(arcadeBackend.joined.concat(arcadeBackend.lanJoined), [])
            var typed = "Ab 1!"
            for (var i = 0; i < typed.length; ++i)
                keyClick(typed[i])
            compare(keys.text, typed)
            verify(findText(prompt, "*****", true) !== null)
            verify(!drawsText(router, typed))
            keyClick(Qt.Key_Return)
            verify(!prompt.visible)
            compare(keys.text, "")
            if (data.startInfo) {
                var play = shown(router)
                compare(play.game, "mslug")
                verify(findText(play, "Joining bob's game online with a password") !== null)
                keyClick(Qt.Key_Space)
                tryCompare(play, "phase", "running", 1000)
            } else {
                tryVerify(function() { return arcadeBackend.lanJoined.length === 1 })
            }
            compare(data.lan ? arcadeBackend.lanJoined : arcadeBackend.joined, [14])
            compare(arcadeBackend.passwords, [typed])
            compare(router.netplayPassword, "")
            // Turned away by its host: why, as the game ends.
            arcadeBackend.running = false
            arcadeBackend.finished(0, "failed", "Could not join the game: Incorrect password\n"
                                                + "The host didn't take the password: choose the game again to type it again")
            tryVerify(function() {
                return router.playing === null && !!shown(router)
                       && findText(shown(router), "The host didn't take the password") !== null
            }, 1000)
            verify(findText(shown(router), "Could not join the game: Incorrect password") !== null)
            keyClick(Qt.Key_Escape)
            compare(shown(router), screen)
            // Chosen again: asked again, nothing kept.
            router.playGame(game)
            verify(prompt.visible)
            compare(keys.text, "")
            keyClick("x")
            // Back: nothing joined, the list as it was, with its keys.
            keyClick(Qt.Key_Escape)
            verify(!prompt.visible)
            verify(!router.gameUp)
            compare(keys.text, "")
            compare(arcadeBackend.passwords, [typed])
            compare(router.netplayPassword, "")
            verify(screen.activeFocus)
            compare(shown(router), screen)
            compare(root.backs, 0)
        }

        // Where a player decides on a game over the local network, the
        // backend's warning of this machine's link (2.4 GHz Wi-Fi with
        // Bluetooth pads) and its advice on which machine should host: the
        // original screen's line and the Arcade screen's on a room there,
        // the warning before what is said of the room; Host LAN Game's line
        // under the options, and the page shown while hosting, the warning
        // first, then the advice, each a line of its own. With neither,
        // each says what it said before.
        function test_lanAdvice() {
            var warning = "Wi-Fi is on 2.4 GHz with Bluetooth pads: use 5 GHz or a cable"
            var advice = "The fastest machine on a cable should host"
            var detail = "Hosted by ann at 192.168.1.20 on this network • sf2.zip"
            arcadeBackend.linkWarning = warning
            arcadeBackend.advice = advice
            arcadeBackend.entries = Object.assign({}, arcadeBackend.entries, {
                "top": [{ name: "LAN Games", path: "lan", isFolder: true }].concat(arcadeBackend.entries.top),
                "lan": [{ name: "Street Fighter II (ann)", path: "lan:1", isFolder: false, kind: "room", game: "sf2",
                          room: 1, host: "ann", lan: true, detail: detail }]
            })
            arcadeBackend.lanHostable = ["pacman"]
            var games = open("Games.qml")
            keyClick(Qt.Key_Right)
            var line = null
            tryVerify(function() {
                line = findText(games, detail)
                return line !== null
            }, 1000)
            compare(line.text, warning + "\n" + detail)
            verify(arcadeBackend.linkAsked.indexOf(1) >= 0)
            // Host LAN Game, under the cursor: the warning, then the advice.
            keyClick(Qt.Key_Left)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Host LAN Game") !== null }, 1000)
            var note = findChild(games, "choiceNote")
            verify(note !== null && note.visible)
            compare(note.text, warning + "\n" + advice)
            verify(arcadeBackend.linkAsked.indexOf(-1) >= 0)
            // Another choice: nothing to say.
            keyClick(Qt.Key_Down)
            compare(note.text, "")
            verify(note.visible)
            keyClick(Qt.Key_Escape)
            loader.source = ""

            // Nothing to say: the room's own line, and no line for the choice.
            arcadeBackend.linkWarning = ""
            arcadeBackend.advice = ""
            games = open("Games.qml")
            keyClick(Qt.Key_Right)
            tryVerify(function() {
                line = findText(games, detail)
                return line !== null
            }, 1000)
            compare(line.text, detail)
            keyClick(Qt.Key_Left)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Host LAN Game") !== null }, 1000)
            verify(!findChild(games, "choiceNote").visible)
            keyClick(Qt.Key_Escape)
            loader.source = ""

            // The Arcade screen's line on a room: the warning first.
            arcadeBackend.linkWarning = warning
            arcadeBackend.advice = advice
            arcadeBackend.filterList = [{ id: "lan", name: "LAN Games", sets: ["sf2"],
                                          rows: [{ set: "sf2", name: "Street Fighter II (ann)", favorite: false, room: 1,
                                                   host: "ann", lan: true, detail: detail,
                                                   info: lanRoom(1, "Street Fighter II", "ann", {}) }] }]
                                        .concat(arcadeBackend.filterList)
            moduleRoot.startFilter = "lan"
            var screen = openScreen()
            compare(screen.about.split("\n").slice(0, 2), [warning, detail])
            loader.source = ""

            // Hosting: under what is hosted, the warning, then the advice;
            // hosting online or joining, neither.
            var play = open("Play.qml", { game: "sf2", title: "Street Fighter II", online: { hosting: true, lan: true } })
            verify(findText(play, "Hosting on this network: others join from LAN Games\n" + warning + "\n" + advice) !== null)
            loader.source = ""
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II", online: { hosting: true } })
            compare(findText(play, advice), null)
            loader.source = ""
            arcadeBackend.linkWarning = ""
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II", online: { hosting: true, lan: true } })
            verify(findText(play, "Hosting on this network: others join from LAN Games\n" + advice) !== null)
            arcadeBackend.advice = ""
            loader.source = ""
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II", online: { hosting: true, lan: true } })
            compare(findText(play, "Hosting on this network: others join from LAN Games").text,
                    "Hosting on this network: others join from LAN Games")
            loader.source = ""

            // A game hosted in a recomp engine: the warning alone, on both.
            arcadeBackend.linkWarning = warning
            arcadeBackend.advice = advice
            arcadeBackend.engines = { "sf2": "cps2recomp", "pacman": "cps2recomp" }
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II", online: { hosting: true, lan: true } })
            verify(findText(play, "Hosting on this network in CPS-2 Recomp: others join from LAN Games\n" + warning, true) !== null)
            loader.source = ""
            games = open("Games.qml")
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            tryVerify(function() { return findText(games, "Host LAN Game") !== null }, 1000)
            compare(findChild(games, "choiceNote").text, warning)
        }

        // Select plays the game as it is let go; held, it opens the game's
        // options, Play first, and plays nothing as it is let go. Only a press
        // the screen saw counts, and a held select is select alone.
        function test_screenSelect() {
            var screen = openScreen()
            keyPress(Qt.Key_Return)
            compare(root.navigations.length, 0)
            wait(300)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].params.game, "sf2")
            compare(findText(screen, "Add to Favorites"), null)
            // A release without its press.
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 1)
            // Another key while it is held.
            keyPress(Qt.Key_Return)
            keyClick(Qt.Key_Down)
            wait(1000)
            compare(findText(screen, "Add to Favorites"), null)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(screen.currentSet, "1942")
            // Held.
            keyClick(Qt.Key_Up)
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Add to Favorites") !== null }, 1500)
            verify(findText(screen, "Play at Startup") !== null)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 1)
            // A pad's Back button is Back in them, and keys they leave don't
            // buy credits behind them.
            verify(!screen.takesCoin)
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 0)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 2)
            compare(root.navigations[1].params.game, "sf2")
        }

        // The selected game's name, too long for its row, scrolls through;
        // the others' are cut short.
        function test_screenScroll() {
            var screen = openScreen()
            var name = findText(screen, "Street Fighter II", true)
            verify(name !== null)
            // Its line, in the room it scrolls through (a ScrolledText's).
            name = name.textItem
            compare(name.x, 0)
            tryVerify(function() { return name.x < 0 }, 4000)
            keyClick(Qt.Key_Down)
            tryCompare(name, "x", 0)
            verify(name.width < name.implicitWidth)
            wait(2000)
            compare(name.x, 0)
        }

        // A filter's name too long for the bar scrolls through it, the
        // page's number keeping its place; the next filter's name starts
        // from its beginning, and one that fits stands still.
        function test_screenBarScroll() {
            arcadeBackend.filterList = arcadeBackend.filterList.concat([
                { id: "genres/Shooter / Flying Vertical", name: "Shooter / Flying Vertical", sets: ["1942", "zerowing"] },
                { id: "publishers/Technos Japan Corporation", name: "Technos Japan Corporation", sets: ["tmnt"] }])
            var screen = openScreen()
            // The bar's own text, in the bar, which has the name as its text.
            var bar = findText(screen, "All Games", true)
            var label = null
            for (var i = 0; i < bar.children.length && !label; ++i)
                label = findText(bar.children[i], "All Games", true)
            verify(label !== null)
            // Its line, in the room it scrolls through (a ScrolledText's).
            label = label.textItem
            var page = findText(screen, "1/3", true)
            verify(page !== null)
            var pageX = page.mapToItem(screen, 0, 0).x
            wait(2000)
            compare(label.x, 0)

            keyClick(Qt.Key_Left)
            compare(label.text, "Technos Japan Corporation")
            compare(page.text, "1/1")
            verify(label.parent.clip)
            verify(label.parent.width < label.implicitWidth)
            verify(label.parent.mapToItem(screen, label.parent.width, 0).x < pageX)
            compare(page.mapToItem(screen, 0, 0).x, pageX)
            // Cut between two letters, as AppBar's title is.
            var cell = Qt.createQmlObject('import QtQuick; TextMetrics { text: "M" }', screen)
            cell.font = label.font
            var letters = label.parent.width / cell.advanceWidth
            fuzzyCompare(letters, Math.round(letters), 0.001)
            cell.destroy()
            // At its far end, the next name, as long, starts over.
            var far = label.parent.width - label.implicitWidth
            tryCompare(label, "x", far, 6000)
            keyClick(Qt.Key_Left)
            compare(label.text, "Shooter / Flying Vertical")
            tryCompare(label, "x", 0, 200)
            wait(1000)
            compare(label.x, 0)
            tryVerify(function() { return label.x < 0 }, 4000)

            // Back to one that fits: still.
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            compare(label.text, "All Games")
            tryCompare(label, "x", 0, 200)
            verify(!label.parent.clip)
            wait(2000)
            compare(label.x, 0)
        }

        // The column's ground, the scheme's background as solid as Info
        // Background says, under the picture's frame when there is none, and
        // in the box of the high scores.
        function test_screenGround() {
            var screen = openScreen()
            compare(screen.ground.a, 1)
            fuzzyCompare(screen.ground.b, 128 / 255, 0.01)
            compare(screen.ground.r, 0)
            loader.source = ""
            moduleRoot.infoBackground = 40
            screen = openScreen()
            fuzzyCompare(screen.ground.a, 0.4, 0.01)
            fuzzyCompare(screen.ground.b, 128 / 255, 0.01)
            verify(findText(screen, "No Picture") !== null)
        }

        // The hint bar's and the help line's room, when they are off, goes to
        // the list, a row more each, and to the box under the picture, a line
        // of the game's details more for the hint bar's and two for the help
        // line's; the high scores stay three.
        function test_screenRoom() {
            root.hintBar = false
            var screen = openScreen()
            compare(screen.perPage, 8)
            compare(screen.scoreRows, 3)
            compare(screen.detailRows, 2)
            loader.source = ""
            root.hintBar = true
            root.helpLine = false
            screen = openScreen()
            compare(screen.perPage, 8)
            compare(screen.scoreRows, 3)
            compare(screen.detailRows, 3)
            loader.source = ""
            root.hintBar = false
            screen = openScreen()
            compare(screen.perPage, 9)
            compare(screen.pages, 2)
            compare(screen.scores.length, 3)
            compare(findText(screen, "50,000"), null)
            compare(screen.detailRows, 4)
            verify(findText(screen, "System") !== null)
            verify(findText(screen, "CPS-1", true) !== null)
        }

        // The box under the picture: the high scores first, then the game's
        // maker, year, players and system over the play time, as many lines as
        // its height has room for, the help line saying the rest. An area too
        // short for a line under a picture as wide as the column's share
        // narrows the column, the box keeping the play time alone.
        function test_screenDetails() {
            moduleRoot.screenAdjustment = { top: 48, bottom: 60, left: 0, right: 0 }
            var screen = openScreen()
            compare(screen.scoreRows, 3)
            compare(screen.detailRows, 4)
            var topOf = function(text) { return findText(screen, text, true).mapToItem(screen, 0, 0).y }
            var lines = ["70,000", "Maker", "Year", "Players", "System", "Play Time"]
            for (var i = 1; i < lines.length; ++i)
                verify(topOf(lines[i - 1]) < topOf(lines[i]), lines[i - 1] + " over " + lines[i])
            verify(findText(screen, "Street Fighter II: The World Warrior (World 910522)", true) !== null)
            loader.source = ""
            moduleRoot.screenAdjustment = { top: -30, bottom: -105, left: 120, right: 120 }
            screen = openScreen()
            compare(screen.areaWidth, 960)
            compare(screen.columnWidth, 374)
            verify(screen.infoTop + 2 * screen.infoPadY + screen.textLines <= screen.listBottom)
            compare(screen.infoLines, 0)
            compare(findText(screen, "Hi-Score"), null)
            verify(findText(screen, "Play Time", true) !== null)
            verify(findText(screen, "Street Fighter II: The World Warrior (World 910522)  •  Capcom  •  1991  •  2 Players  •  CPS-1") !== null)
        }

        // A saved adjustment Screen Adjustment couldn't have made (config.json
        // edited, an older form): no side past the screen's edge, and a pair
        // of sides leaving less than the least room as the design has them,
        // the list keeping its rows.
        function test_screenAdjustmentLimits() {
            moduleRoot.screenAdjustment = { top: 500, bottom: 300, left: 400, right: 200 }
            var screen = openScreen()
            compare([screen.areaLeft, screen.areaTop, screen.areaRight, screen.areaBottom], [0, 0, 960, 720])
            loader.source = ""
            moduleRoot.screenAdjustment = { top: -100, bottom: -100, left: -200, right: 0 }
            screen = openScreen({ adjust: true })
            compare([screen.areaLeft, screen.areaTop, screen.areaRight, screen.areaBottom], [120, 90, 840, 645])
            compare(screen.perPage, 7)
            verify(screen.pitch >= screen.minPitch)
            // A move starts from the area shown, so what it saves is within
            // the limits.
            keyClick(Qt.Key_Down)
            compare(moduleRoot.screenAdjustment, { top: 0, bottom: 6, left: 0, right: 0 })
            loader.source = ""
            // The least room itself is kept.
            moduleRoot.screenAdjustment = { top: -60, bottom: -75, left: -60, right: -60 }
            screen = openScreen()
            compare([screen.areaWidth, screen.areaBottom - screen.areaTop], [600, 420])
        }

        // A detail too long for its line in the box scrolls through it, so it
        // shows whole.
        function test_screenLongDetail() {
            var info = Object.assign({}, arcadeBackend.gameInfo)
            info.sf2 = Object.assign({}, info.sf2, { maker: "Data East Corporation" })
            arcadeBackend.gameInfo = info
            var screen = openScreen()
            var value = findText(screen, "Data East Corporation", true)
            verify(value !== null)
            // Its line, in the room it scrolls through (a ScrolledText's).
            value = value.textItem
            compare(value.width, value.implicitWidth)
            verify(value.width > value.parent.width)
            tryVerify(function() { return value.x < 0 }, 4000)
        }

        // List Style Straight: the rows one under another as wide as the bar,
        // the selected one out to its left end; Curved, on an arc.
        function test_screenStraight() {
            moduleRoot.listStyle = "Straight"
            var screen = openScreen()
            var row = function(number) { return findText(screen, number).parent }
            compare(row("001").x, Math.round(screen.areaLeft * screen.u))
            compare(row("002").x, Math.round((screen.areaLeft + 16) * screen.u))
            compare(row("004").x, row("002").x)
            compare(row("007").x, row("002").x)
            fuzzyCompare(row("002").x + row("002").width, Math.round((screen.areaLeft + screen.listWidth) * screen.u), 1)
            fuzzyCompare(row("001").x + row("001").width, row("002").x + row("002").width, 1)
            loader.source = ""
            moduleRoot.listStyle = "Curved"
            screen = openScreen()
            verify(row("004").x > row("002").x)
        }

        // 3D Curved: a wheel opening with the first game in its top row, the
        // list from there down; ▲ ▼ move the game chosen up and down the
        // rows, the wheel turning a row once it would leave them, round from
        // the list's end to its start; the rows going back from it, wherever
        // it is, smaller and fainter, as far back as they go wheelReach rows
        // from it (five of nine), and nearer each other as they are smaller,
        // from the list's top to its foot: nine rows where Curved has seven.
        // The bar has the game of so many. Fewer games than rows lie from the
        // top row down, the others empty; without the hint bar, ten rows.
        function test_screenWheel() {
            moduleRoot.listStyle = "3D Curved"
            var screen = openScreen()
            var row = function(number) { var t = findText(screen, number); return t ? t.parent : null }
            var top = function(r) { return Math.round(screen.wheelTops[r] * screen.v) }
            var gap = function(a, b) { return b.y - (a.y + a.height) }
            verify(screen.wheel)
            compare(screen.rowsFit, 7)
            compare(screen.perPage, 9)
            compare(screen.middleRow, 4)
            compare(screen.currentSet, "sf2")
            compare(screen.selectedRow, 0)
            verify(findText(screen, "1/15") !== null)
            compare(row("001").y, top(0))
            compare(row("001").opacity, 1)
            compare(row("010"), null)
            // The game in the middle row (the wheel still): the rows go back
            // from it both ways.
            for (var m = 0; m < 4; ++m)
                keyClick(Qt.Key_Down)
            compare(screen.currentSet, "dkong")
            compare(screen.selectedRow, 4)
            verify(findText(screen, "5/15") !== null)
            var rows = ["001", "002", "003", "004", "005", "006", "007", "008", "009"].map(row)
            compare(rows[4].y, top(4))
            compare(row("010"), null)
            compare(rows[4].opacity, 1)
            // From the list's top to its foot.
            compare(rows[0].y, Math.round(screen.listTop * screen.v))
            fuzzyCompare(rows[8].y + rows[8].height, Math.round(screen.listBottom * screen.v), 1)
            for (var i = 0; i < 4; ++i) {
                verify(rows[i].y < rows[i + 1].y)
                verify(rows[i].opacity < rows[i + 1].opacity)
                verify(rows[i].height < rows[i + 1].height)
                verify(rows[i].x + rows[i].width < rows[i + 1].x + rows[i + 1].width)
                verify(rows[8 - i].opacity < rows[7 - i].opacity)
                verify(rows[8 - i].x + rows[8 - i].width < rows[7 - i].x + rows[7 - i].width)
                // Apart, and nearer the next as they go back.
                verify(gap(rows[i], rows[i + 1]) >= 1)
                verify(gap(rows[7 - i], rows[8 - i]) >= 1)
                verify(gap(rows[i], rows[i + 1]) <= gap(rows[3], rows[4]))
                // Their left ends on Curved's arc, the ends furthest left.
                compare(rows[i].x, Math.round((screen.areaLeft + 12
                                               + Math.round(24 * Math.sin(Math.PI * (i + 0.5) / 9))) * screen.u))
                compare(rows[8 - i].x, rows[i].x)
            }
            verify(rows[0].x < rows[1].x && rows[1].x < rows[2].x)
            // No two further apart than Curved's rows are.
            var curvedPitch = Math.floor((screen.listRoom - screen.rowHeight) / (screen.rowsFit - 1))
            for (i = 0; i < 8; ++i)
                verify(gap(rows[i], rows[i + 1]) <= Math.ceil((curvedPitch - screen.rowHeight) * screen.v))
            // The game chosen stands out of the arc to the left.
            compare(rows[4].x, Math.round((screen.areaLeft + 12 + 24 - 16) * screen.u))

            // Down moves it a row; the wheel stays, and the rows go back from
            // the game chosen now.
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "ffight")
            verify(findText(screen, "6/15") !== null)
            compare(screen.selectedRow, 5)
            compare(row("006").y, top(5))
            compare(row("006").opacity, 1)
            verify(row("005").opacity < 1)
            verify(row("001").opacity < row("002").opacity)
            compare(row("010"), null)
            compare(row("001").y, Math.round(screen.listTop * screen.v))
            // To the bottom row, and past it: the wheel turns a row.
            for (var d = 0; d < 3; ++d)
                keyClick(Qt.Key_Down)
            compare(screen.selectedRow, 8)
            verify(row("001") !== null)
            keyClick(Qt.Key_Down)
            compare(screen.selectedRow, 8)
            verify(findText(screen, "10/15") !== null)
            compare(row("001"), null)
            compare(row("010").y, top(8))
            fuzzyCompare(row("010").y + row("010").height, Math.round(screen.listBottom * screen.v), 1)
            // Up to the top row, the rows under it going back the further
            // they are, those five rows from it and more as far back as they
            // go; past it, the wheel turns back a row, and past the first
            // game, round to the list's end.
            for (var k = 0; k < 8; ++k)
                keyClick(Qt.Key_Up)
            compare(screen.selectedRow, 0)
            compare(row("002").y, top(0))
            var below = ["002", "003", "004", "005", "006", "007", "008", "009", "010"].map(row)
            for (var j = 0; j < 5; ++j)
                verify(below[j + 1].opacity < below[j].opacity)
            for (j = 6; j < 9; ++j)
                compare(below[j].opacity, below[5].opacity)
            fuzzyCompare(below[5].opacity, 0.4, 0.001)
            keyClick(Qt.Key_Up)
            compare(screen.selectedRow, 0)
            verify(findText(screen, "1/15") !== null)
            compare(row("001").y, top(0))
            compare(row("010"), null)
            keyClick(Qt.Key_Up)
            compare(screen.selectedRow, 0)
            verify(findText(screen, "15/15") !== null)
            compare(row("015").y, top(0))
            compare(row("009"), null)

            loader.source = ""
            moduleRoot.startFilter = "genres/Fighting"
            screen = openScreen()
            compare(screen.currentSet, "kinst")
            compare(screen.rows.filter(function(r) { return r !== null }).length, 2)
            compare(screen.rows[0].game.set, "kinst")
            compare(screen.rows[1].game.set, "sf2")
            compare(screen.selectedRow, 0)
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "sf2")
            compare(screen.selectedRow, 1)
            loader.source = ""
            root.hintBar = false
            screen = openScreen()
            compare(screen.rowsFit, 8)
            compare(screen.perPage, 10)
        }

        // The wheel with as many games as rows turns at its ends as it does
        // with more. The game kept as the list is read again keeps its row,
        // but for one found in another filter, which comes to the middle
        // row; a game played comes back to the row it was played from; and
        // fewer rows (Screen Adjustment) keep it in the last of them.
        function test_screenWheelRows() {
            moduleRoot.listStyle = "3D Curved"
            arcadeBackend.filterList[0].sets = arcadeBackend.filterList[0].sets.slice(0, 9)
            var screen = openScreen()
            compare(screen.count, 9)
            compare(screen.perPage, 9)
            compare(screen.selectedRow, 0)
            compare(screen.rows[0].place, 0)
            for (var i = 0; i < 8; ++i)
                keyClick(Qt.Key_Down)
            compare(screen.currentSet, "mslug")
            compare(screen.selectedRow, 8)
            compare(screen.rows[0].place, 0)
            // Past the bottom row: the wheel turns, round to the first game.
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "sf2")
            compare(screen.selectedRow, 8)
            compare(screen.rows[0].place, 1)
            for (i = 0; i < 8; ++i)
                keyClick(Qt.Key_Up)
            compare(screen.currentSet, "1942")
            compare(screen.selectedRow, 0)
            keyClick(Qt.Key_Up)
            compare(screen.currentSet, "sf2")
            compare(screen.selectedRow, 0)
            compare(screen.rows[0].place, 0)

            // Read again, a game more ahead of it.
            arcadeBackend.filterList[0].sets = ["kinst"].concat(arcadeBackend.filterList[0].sets)
            arcadeBackend.gamesChanged()
            compare(screen.count, 10)
            compare(screen.currentSet, "sf2")
            compare(screen.selectedRow, 0)

            // Its filter gone, its last favourite with it.
            loader.source = ""
            moduleRoot.startFilter = "favorites"
            screen = openScreen()
            compare(screen.filterId, "favorites")
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "sf2")
            compare(screen.selectedRow, 1)
            arcadeBackend.filterList.splice(1, 1)
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "all")
            compare(screen.currentSet, "sf2")
            compare(screen.selectedRow, 4)

            // Played from the eighth row, and back.
            loader.source = ""
            moduleRoot.startFilter = "all"
            screen = openScreen()
            for (i = 0; i < 7; ++i)
                keyClick(Qt.Key_Down)
            compare(screen.currentSet, "galaga")
            compare(screen.selectedRow, 7)
            keyClick(Qt.Key_Space)
            var played = root.navigations[root.navigations.length - 1]
            compare(played.path, "Play.qml")
            // The screen under the game, still on it in its row.
            compare(screen.currentSet, "galaga")
            compare(screen.selectedRow, 7)
            moduleRoot.screenAdjustment = { top: -30, bottom: -105, left: 0, right: 0 }
            compare(screen.perPage, 6)
            compare(screen.currentSet, "galaga")
            compare(screen.selectedRow, 5)
        }

        // Favorites with no game on it, and Online Games with no one hosting
        // one: there all the same, each saying why in the list's place and on
        // the help line, as the backend says it (filterStatus()), and nothing
        // to select; ◄ ► on to the next filter, on its first game.
        function test_screenEmptyLists() {
            arcadeBackend.filterList = [arcadeBackend.filterList[0],
                                        { id: "favorites", name: "Favorites", sets: [] },
                                        { id: "online", name: "Online Games", sets: [], rows: [] }]
            arcadeBackend.filterStates = {
                favorites: { name: "No Favorites", detail: "Hold select on a game and choose Add to Favorites: it comes here" },
                online: { name: "No Games Online",
                          detail: "No one in RetroArch's lobby hosts a game you have: host one from a game's options" }
            }
            moduleRoot.startFilter = "favorites"
            var screen = openScreen()
            compare(screen.filterId, "favorites")
            compare(screen.count, 0)
            verify(findText(screen, "No Favorites") !== null)
            verify(findText(screen, "Hold select on a game and choose Add to Favorites") !== null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 0)
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "online")
            compare(screen.count, 0)
            verify(findText(screen, "No Games Online") !== null)
            verify(findText(screen, "No one in RetroArch's lobby hosts a game you have") !== null)
            compare(findText(screen, "No Favorites"), null)
            // What the backend says changes with the lobby's read.
            arcadeBackend.filterStates.online = { name: "Lobby Not Reachable", detail: "RetroArch's lobby can't be reached" }
            arcadeBackend.gamesChanged()
            verify(findText(screen, "Lobby Not Reachable") !== null)
            compare(findText(screen, "No Games Online"), null)
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "all")
            compare(screen.selected, 0)
            compare(findText(screen, "Lobby Not Reachable"), null)
        }

        // The room under the list for the hint bar and the help line, in the
        // design's lines, as OSD/OS Setup's preview has it (arcadeLayout()):
        // with both, the hint bar alone, the help line alone, neither; the
        // help line on the hint bar.
        function test_screenFootRoom() {
            var screen = openScreen()
            var cases = [[true, true, 93], [true, false, 41], [false, true, 53], [false, false, 1]]
            for (var i = 0; i < cases.length; ++i) {
                root.hintBar = cases[i][0]
                root.helpLine = cases[i][1]
                compare(screen.areaBottom - screen.listBottom, cases[i][2])
            }
            compare(screen.hintBarHeight, 39)
        }

        // Border OFF: no frame round the picture or the box under it, the
        // picture filling its place.
        function test_screenBorder() {
            // In the screen's own look (ClassicLook.qml).
            var frames = function(screen) {
                var look = findChild(screen, "classicLook")
                var found = []
                for (var i = 0; i < look.children.length; ++i) {
                    var item = look.children[i]
                    if (item.border !== undefined && item.visible && item.x === Math.round(screen.columnX * screen.u))
                        found.push(item.border.width)
                }
                return found
            }
            var screen = openScreen()
            compare(frames(screen), [root.px, root.px])
            loader.source = ""
            moduleRoot.border = false
            screen = openScreen()
            compare(screen.frame, 0)
            compare(frames(screen), [0, 0])
        }

        // Screen Adjustment: a frame round the area, whose sides ▲ ▼ ◄ ► move
        // out, or in once select has switched, a step at a time, as far as the
        // screen's edge and no smaller than the list and the column need; the
        // list holding as many games as fit, the column its share of the
        // width; held select back as the design has it; saved a moment after
        // the last move, and as back leaves.
        function test_screenAdjust() {
            var screen = openScreen({ adjust: true })
            verify(screen.adjusting)
            verify(!screen.takesCoin)
            verify(findText(screen, "Screen Adjustment") !== null)
            verify(findText(screen, "[ESC]:DONE [▲▼◄►]:EXPAND [ENTER]:SHRINK HOLD:RESET") !== null)
            compare([screen.areaLeft, screen.areaTop, screen.areaRight, screen.areaBottom], [120, 90, 840, 645])
            compare(screen.perPage, 7)
            for (var i = 0; i < 9; ++i)
                keyClick(Qt.Key_Down)
            compare(moduleRoot.screenAdjustment.bottom, 54)
            compare(screen.perPage, 8)
            for (i = 0; i < 9; ++i)
                keyClick(Qt.Key_Down)
            compare(screen.areaBottom, 720)
            keyClick(Qt.Key_Right)
            compare(screen.areaRight, 846)
            compare(screen.columnWidth, 348)
            compare(screen.listWidth, 726 - 348 - 20)
            // In, from here on.
            keyClick(Qt.Key_Return)
            verify(screen.shrinking)
            verify(findText(screen, "[▲▼◄►]:SHRINK [ENTER]:EXPAND") !== null)
            keyClick(Qt.Key_Up)
            compare(screen.areaTop, 96)
            for (i = 0; i < 30; ++i)
                keyClick(Qt.Key_Left)
            compare(screen.areaWidth, 600)
            tryVerify(function() { return appCore.saved.screen_adjustment !== undefined })
            compare(appCore.saved.screen_adjustment, moduleRoot.screenAdjustment)
            // Held: back as the design has it.
            keyPress(Qt.Key_Return)
            wait(900)
            keyRelease(Qt.Key_Return)
            compare(moduleRoot.screenAdjustment, { top: 0, bottom: 0, left: 0, right: 0 })
            verify(screen.shrinking)
            keyClick(Qt.Key_Left)
            compare(moduleRoot.screenAdjustment.left, -6)
            keyClick(Qt.Key_Escape)
            compare(appCore.saved.screen_adjustment, { top: 0, bottom: 0, left: -6, right: 0 })
            compare(root.backs, 1)
            compare(root.navigations, [])
        }

        // Laid out in the adjusted area as it opens: a taller one holds more
        // games, the bar, the column and the bars where its sides are.
        function test_screenAdjusted() {
            moduleRoot.screenAdjustment = { top: 30, bottom: 54, left: 60, right: 0 }
            var screen = openScreen()
            verify(!screen.adjusting)
            compare(screen.perPage, 9)
            compare(screen.areaWidth, 780)
            verify(findText(screen, "[ESC]:BACK [5]:COIN [ENTER]:PLAY HOLD:OPTIONS") !== null)
        }

        // Nothing to list: what stands in the way, or that the games are
        // read; the list as soon as they have been.
        function test_screenEmpty() {
            arcadeBackend.filterList = []
            var screen = openScreen()
            verify(findText(screen, "No games found") !== null)
            verify(findText(screen, "Put MAME's ROM sets") !== null)
            // MAME missing on a system that can download it (Windows): the
            // screen says select does, and select starts it once.
            arcadeBackend.problem = "MAME is not installed"
            compare(findText(screen, "DOWNLOAD MAME"), null)
            arcadeBackend.mame = { mame: "", downloaded: false, canDownload: true, downloadVersion: "0.276",
                                   plugins: false, pluginsFolder: "" }
            tryVerify(function() { return findText(screen, "DOWNLOAD MAME") !== null }, 1000)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.mameDownloads, 1)
            tryVerify(function() { return findText(screen, "Downloading MAME… 20%") !== null }, 1000)
            keyClick(Qt.Key_Return)
            compare(arcadeBackend.mameDownloads, 1)
            arcadeBackend.mameDownloading = false
            arcadeBackend.problem = ""
            arcadeBackend.mame = { mame: "/usr/games/mame", downloaded: false, canDownload: false, plugins: true,
                                   pluginsFolder: "/usr/share/games/mame/plugins" }
            arcadeBackend.scanning = true
            verify(findText(screen, "Reading the games") !== null)
            compare(findText(screen, "Put MAME's ROM sets"), null)
            arcadeBackend.scanning = false
            arcadeBackend.filterList = [{ id: "all", name: "All Games", sets: ["sf2", "galaga"] }]
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "all")
            compare(screen.currentSet, "sf2")
            compare(findText(screen, "No games found"), null)
        }

        // Start Filter's; a filter that isn't there, All Games.
        function test_screenOpensOn() {
            moduleRoot.startFilter = "genres/Fighting"
            var screen = openScreen()
            compare(screen.filterId, "genres/Fighting")
            loader.source = ""
            moduleRoot.startFilter = "genres/Nothing"
            screen = openScreen()
            compare(screen.filterId, "all")
        }

        // A Start Filter with no games once MAME has answered gives way to
        // the one shown for good: a favourite added later doesn't take the
        // list from it. While MAME is asked, it is waited for.
        function test_screenFilterGone() {
            var all = arcadeBackend.filterList
            moduleRoot.startFilter = "favorites"
            arcadeBackend.filterList = all.filter(function(f) { return f.id !== "favorites" })
            var screen = openScreen()
            compare(screen.filterId, "all")
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "1942")
            arcadeBackend.filterList = all
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "all")
            compare(screen.currentSet, "1942")
            loader.source = ""
            moduleRoot.startFilter = "genres/Fighting"
            arcadeBackend.scanning = true
            arcadeBackend.filterList = all.filter(function(f) { return f.id === "favorites" })
            screen = openScreen()
            compare(screen.filterId, "favorites")
            arcadeBackend.scanning = false
            arcadeBackend.filterList = all
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "genres/Fighting")
        }

        // Games that come into the list as MAME answers for them: the cursor
        // stays on its game, the list there meanwhile.
        function test_screenListGrows() {
            var screen = openScreen()
            compare(screen.filterId, "all")
            keyClick(Qt.Key_Down)
            var set = screen.currentSet
            var all = arcadeBackend.filterList
            arcadeBackend.scanning = true
            verify(findText(screen, "Reading the games") !== null)
            // Changed in place, as the backend's lists are: read again as
            // it says so, not before.
            for (var i = 0; i < all.length; ++i) {
                if (all[i].id === "all")
                    all[i].sets = ["pacman", "xmen6p"].concat(all[i].sets)
            }
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "all")
            compare(screen.currentSet, set)
            compare(screen.selected, 3)
            arcadeBackend.scanning = false
            compare(screen.currentSet, set)
        }

        // One whose games are still to come (RetroAchievements' list being
        // read) is waited for once MAME has answered too, and opens on its
        // first game as they come; come without it, it gives way.
        function test_screenFilterPending() {
            var all = arcadeBackend.filterList
            moduleRoot.startFilter = "achievements"
            arcadeBackend.pendingFilters = ["achievements"]
            var screen = openScreen()
            compare(screen.filterId, "all")
            compare(screen.wanted, "achievements")
            arcadeBackend.pendingFilters = []
            arcadeBackend.filterList = all.concat([{ id: "achievements", name: "RetroAchievements",
                                                     sets: ["mslug", "sf2"] }])
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "achievements")
            compare(screen.currentSet, "mslug")
            loader.source = ""
            arcadeBackend.filterList = all
            arcadeBackend.pendingFilters = ["achievements"]
            screen = openScreen()
            compare(screen.filterId, "all")
            arcadeBackend.pendingFilters = []
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "all")
            compare(screen.wanted, "all")
        }

        // Opened while the games are read, the lists stand in for Start
        // Filter's, which then opens on its first game, not on the favourite
        // the screen stood on meanwhile; a game moved to meanwhile is kept.
        function test_screenWaitedFilterOpensAtItsStart() {
            var all = arcadeBackend.filterList
            arcadeBackend.scanning = true
            arcadeBackend.filterList = all.filter(function(f) { return f.id === "favorites" })
            var screen = openScreen()
            compare(screen.filterId, "favorites")
            compare(screen.currentSet, "galaga")
            arcadeBackend.scanning = false
            arcadeBackend.filterList = all
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "all")
            compare(screen.currentSet, "sf2")
            loader.source = ""
            arcadeBackend.scanning = true
            arcadeBackend.filterList = all.filter(function(f) { return f.id === "favorites" })
            screen = openScreen()
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Up)
            compare(screen.currentSet, "galaga")
            arcadeBackend.scanning = false
            arcadeBackend.filterList = all
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "all")
            compare(screen.currentSet, "galaga")
        }

        // A game the cursor was moved to that the filter shown next doesn't
        // have isn't kept: that filter opens on its first game, in the top
        // row on the wheel, not on whichever game has the cursor's old
        // place. So for Start Filter's come at last behind the lists, and
        // for the first filter as the one shown goes with the game.
        function test_screenFilterWithoutKeptGame_data() {
            return [{ tag: "arc", style: "Curved" }, { tag: "wheel", style: "3D Curved" }]
        }
        function test_screenFilterWithoutKeptGame(data) {
            moduleRoot.listStyle = data.style
            var shmups = ["1942", "1943", "aerofgt", "batsugun", "dodonpa", "esprade", "gunbird", "mmatrix",
                          "raiden", "rtype", "strikers", "zerowing"]
            var all = arcadeBackend.filterList.concat([{ id: "genres/Shmup", name: "Shmup", sets: shmups }])
            moduleRoot.startFilter = "genres/Shmup"
            arcadeBackend.scanning = true
            arcadeBackend.filterList = all.filter(function(f) { return f.id === "favorites" })
            var screen = openScreen()
            compare(screen.filterId, "favorites")
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "sf2")
            compare(screen.selected, 1)
            arcadeBackend.scanning = false
            arcadeBackend.filterList = all
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "genres/Shmup")
            verify(screen.count >= screen.perPage)
            compare(screen.selected, 0)
            compare(screen.currentSet, "1942")
            compare(screen.selectedRow, 0)
            // On its sixth game as the filter goes, and the game with it.
            for (var i = 0; i < 5; ++i)
                keyClick(Qt.Key_Down)
            compare(screen.currentSet, "esprade")
            arcadeBackend.filterList = all.filter(function(f) { return f.id !== "genres/Shmup" })
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "all")
            compare(screen.selected, 0)
            compare(screen.currentSet, "sf2")
            compare(screen.selectedRow, 0)
        }

        // The startup favourite plays at once, as if chosen in Favorites.
        function test_screenStartup() {
            var screen = openScreen({ startupPlay: { name: "Street Fighter II", path: "game:sf2" } })
            tryVerify(function() { return root.navigations.length === 1 })
            var nav = root.navigations[0]
            compare(nav.params.game, "sf2")
            // The screen there as it plays.
            compare(screen.filterId, "favorites")
            compare(screen.currentSet, "sf2")
        }

        // A recomp engine's game (CPS-2 Recomp's, SF3comp's, Spelunkomp's):
        // its pad's Back and Start held to come back, a tap opening its menu
        // (Linux); elsewhere pressed for its menu and Quit there; on the
        // loading screen too. No credits go in, COIN buying none: its coins
        // are its own. Programs with no menu (TAD reComp Programs') end on
        // the Coin and Start of the Game Buttons written for them, which the
        // pad's Arcade Buttons name (their Coin on its button 6 here), where
        // a menu opens on the pad's own Back and Start whatever they say.
        function test_playRecomp_data() {
            return [{ tag: "cps2recomp", name: "CPS-2 Recomp" }, { tag: "sf3comp", name: "SF3comp" },
                    { tag: "spelunkomp", name: "Spelunkomp" }]
        }
        function test_playRecomp(data) {
            moduleRoot.screen = "Arcade"
            moduleRoot.credits = 2
            inputManager.arcadeCoin = "6"
            arcadeBackend.engines = { sf2: data.tag }
            var play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            compare(play.wayBack, "hold")
            verify(play.recompGame)
            verify(findText(play, "Hold COIN + START to come back to OSD/OS") !== null)
            verify(findText(play, "A tap opens the game's menu") !== null)
            verify(findText(play, data.name + ": insert a coin in the game, or Free play in its menu") !== null)
            verify(!play.takesCoin)
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 2)
            keyClick(Qt.Key_Space)
            var loading = findChild(play, "gameLoading")
            verify(findText(loading, "Hold COIN + START to come back to OSD/OS\nA tap opens the game's menu\n"
                                     + "Esc on a keyboard, and Quit there", true) !== null)
            tryCompare(play, "phase", "running")
            loader.source = ""
            arcadeBackend.recompWay = "menu"
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            verify(findText(play, "Press COIN + START together") !== null)
            verify(findText(play, "for the game's menu, and Quit there") !== null)
            // Programs with no menu (TAD reComp Programs'): held, or Esc.
            loader.source = ""
            arcadeBackend.recompWay = "quit"
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            verify(findText(play, "Hold 6 + START for two seconds") !== null)
            verify(findText(play, "Hold COIN + START for two seconds") === null)
            verify(findText(play, "or Esc on a keyboard") !== null)
            verify(findText(play, "A tap opens the game's menu") === null)
            verify(findText(play, data.name + ": insert a coin in the game") !== null)
            // A pad with no Back: its Start alone.
            loader.source = ""
            arcadeBackend.recompWay = "hold"
            inputManager.noBack = true
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            verify(findText(play, "Hold START for five seconds") !== null)
            verify(findText(play, "Esc on a keyboard is the game's menu") !== null)
            inputManager.noBack = false
            arcadeBackend.recompWay = "hold"
            arcadeBackend.engines = {}
            moduleRoot.credits = 0
            inputManager.arcadeCoin = "COIN"
        }

        // The Arcade screen on a recomp engine's game, which takes no
        // credits: none shown over its picture, COIN neither offered nor
        // buying one, on Free Play too; those bought on another game are
        // there on the next that takes them.
        function test_screenRecompCredits() {
            arcadeBackend.engines = { "1942": "sf3comp" }
            var screen = openScreen()
            compare(screen.currentSet, "sf2")
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 1)
            verify(findText(screen, "[5]:COIN") !== null)
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "1942")
            verify(!screen.showsCredits)
            compare(findText(screen, "Credit "), null)
            compare(findText(screen, "[5]:COIN"), null)
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 1)
            moduleRoot.freePlay = true
            compare(findText(screen, "Free Play"), null)
            moduleRoot.freePlay = false
            keyClick(Qt.Key_Up)
            verify(findText(screen, "Credit 1") !== null)
        }
        // Played from the list, a recomp engine's game, and a room, leave the
        // credits bought for the next game that takes them.
        function test_rootCreditsKept() {
            var router = openRoot({ screen: "Arcade", start_info: false })
            var plays = function(set, online) {
                arcadeBackend.running = false
                verify(router.startGame(set, set, online))
                return router.credits
            }
            router.addCredit()
            router.addCredit()
            arcadeBackend.engines = { "1942": "sf3comp" }
            compare(plays("1942"), 2)
            compare(plays("sf2", { room: 1 }), 2)
            compare(plays("sf2", { hosting: true, lan: true }), 2)
            arcadeBackend.playResult = false
            verify(!router.startGame("sf2", "sf2"))
            compare(router.credits, 2)
            arcadeBackend.playResult = true
            compare(plays("sf2"), 0)
            compare(arcadeBackend.credited, [2, 2, 2])
            arcadeBackend.running = false
        }

        // A game whose set its engine needs unpacked first (a .7z in
        // SF3comp, the first time): the loading screen says so under
        // LOADING... while it is, how to come back still under it, and no
        // more once it is done.
        function test_playPreparing() {
            moduleRoot.screen = "Arcade"
            arcadeBackend.engines = { sf2: "sf3comp" }
            var play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            var line = "Unpacking the set for SF3comp, the first time only"
            keyClick(Qt.Key_Space)
            tryCompare(play, "phase", "running")
            var loading = findChild(play, "gameLoading")
            compare(findText(loading, line, true), null)
            arcadeBackend.preparing = line
            verify(loading.visible)
            verify(findText(loading, "Loading...", true) !== null)
            verify(findText(loading, line, true) !== null)
            verify(findText(loading, "Hold COIN + START to come back to OSD/OS", false) !== null)
            arcadeBackend.preparing = ""
            compare(findText(loading, line, true), null)
            verify(loading.visible)
            arcadeBackend.engines = {}
        }

        // From the Arcade screen: the credits going in, COIN for another and
        // START to play at once; MAME given them, and they are spent.
        function test_playArcade() {
            moduleRoot.screen = "Arcade"
            moduleRoot.credits = 2
            var play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            verify(findText(play, "Press COIN + START together") !== null)
            verify(findText(play, "2 credits go in as the game starts") !== null)
            verify(play.takesCoin)
            keyClick(Qt.Key_5)
            verify(findText(play, "3 credits go in as the game starts") !== null)
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 4)
            compare(play.phase, "opening")
            compare(root.backs, 0)
            keyClick(Qt.Key_Space)
            // The loading screen first, a moment before the game starts: the
            // game's name, LOADING... and how to come back, and it stays up
            // while the game runs.
            compare(play.phase, "loading")
            verify(!play.takesCoin)
            compare(arcadeBackend.started, [])
            var loading = findChild(play, "gameLoading")
            verify(loading.visible)
            verify(findText(loading, "Street Fighter II", true) !== null)
            // Nothing in brackets: no line for it.
            compare(loading.detail, "")
            verify(findText(loading, "Loading...", true) !== null)
            verify(findText(loading, "Press COIN + START together\nto come back to OSD/OS\nor Esc on a keyboard",
                            true) !== null)
            tryCompare(play, "phase", "running")
            verify(loading.visible)
            compare(arcadeBackend.started, ["sf2"])
            compare(arcadeBackend.credited, [4])
            compare(moduleRoot.credits, 0)
        }

        // Free Play: the screen says so in place of the credits, COIN buys
        // none and isn't offered, and every game starts with the most
        // credits there are, put in for the players.
        function test_screenFreePlay() {
            moduleRoot.freePlay = true
            var screen = openScreen()
            verify(screen.showsCredits)
            verify(!screen.buysCredits)
            verify(findText(screen, "Free Play") !== null)
            compare(findText(screen, "Credit 0"), null)
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 0)
            verify(findText(screen, "[ESC]:BACK [ENTER]:PLAY HOLD:OPTIONS", true) !== null)
        }

        function test_playFreePlay() {
            moduleRoot.screen = "Arcade"
            moduleRoot.freePlay = true
            var play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            verify(findText(play, "Free Play: 9 credits go in as the game starts") !== null)
            verify(!play.takesCoin)
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 0)
            keyClick(Qt.Key_Space)
            tryCompare(play, "phase", "running")
            compare(arcadeBackend.credited, [9])
        }

        // Opened for why a game played from the list didn't (Start Info
        // Screen off): that, at once, and nothing started.
        function test_playWhyNot() {
            moduleRoot.screen = "Arcade"
            var play = open("Play.qml", { game: "galaga", title: "Galaga", error: "MAME is not installed" })
            compare(play.phase, "error")
            verify(findText(play, "Could not play Galaga") !== null)
            verify(findText(play, "On Test OS: install mame", true) !== null)
            compare(findText(play, "Press COIN + START together"), null)
            loader.source = ""
            play = open("Play.qml", { game: "mslug", title: "Metal Slug", failed: true,
                                      message: "Missing sp-s2.sp1", output: "sp-s2.sp1 NOT FOUND" })
            compare(play.phase, "failed")
            verify(findText(play, "Could not play Metal Slug") !== null)
            verify(findText(play, "Missing sp-s2.sp1") !== null)
            verify(findText(play, "sp-s2.sp1 NOT FOUND") !== null)
            wait(3500)
            compare(arcadeBackend.started, [])
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            // One that was played and stopped, its host gone: that, under
            // its name.
            loader.source = ""
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II", failed: true, reason: "stopped",
                                      message: "The host left the game", output: "sp-s2.sp1 NOT FOUND" })
            compare(play.phase, "stopped")
            verify(findText(play, "Street Fighter II", true) !== null)
            compare(findText(play, "Could not play"), null)
            verify(findText(play, "The host left the game", true) !== null)
            compare(findText(play, "NOT FOUND"), null)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 2)
        }

        // On, from the Arcade screen, every game waits for it to be read.
        function test_playArcadeWaits() {
            moduleRoot.screen = "Arcade"
            var play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            wait(1500)
            compare(play.phase, "opening")
            tryCompare(play, "phase", "running", 3000)
        }

        // ── The module's router, Root.qml ────────────────────────────────

        // Root.qml as the module opens, with these settings of its own; and
        // the view it shows.
        function openRoot(settings) {
            appCore.settings = settings
            return open("Root.qml")
        }
        // The view it shows: Play.qml over the list (its playLayer) while
        // that is up, else the list's own view.
        function shownLoader(router) {
            var list = null
            for (var i = 0; i < router.children.length; ++i) {
                var child = router.children[i]
                if (child.source === undefined)
                    continue
                if (child.objectName === "playLayer") {
                    if (child.item)
                        return child
                } else if (!list) {
                    list = child
                }
            }
            return list
        }
        function shown(router) {
            var loader = shownLoader(router)
            return loader ? loader.item : null
        }
        // The file of the view it shows.
        function shownFile(router) {
            var loader = shownLoader(router)
            return loader ? String(loader.source).replace(/.*\//, "") : ""
        }
        // The list's own view, under Play.qml or not.
        function listView(router) {
            for (var i = 0; i < router.children.length; ++i) {
                var child = router.children[i]
                if (child.source !== undefined && child.objectName !== "playLayer")
                    return child.item
            }
            return null
        }

        // Screen unset, the module opens on the Arcade screen; set to
        // Original, on the tree.
        function test_rootScreen() {
            var router = openRoot({})
            verify(router.arcadeScreen)
            compare(shownFile(router), "ArcadeScreen.qml")
            router = openRoot({ screen: "Original" })
            verify(!router.arcadeScreen)
            compare(shownFile(router), "Games.qml")
        }

        // Start Info Screen off: select plays the game straight from the
        // list, on Recently Played, with the credits bought and player 1's
        // Select / OK (for a recomp engine's in-game menu). While it runs,
        // every key is kept from the list and the screen saver held off; as
        // it ends the list has the keys again, the game still selected.
        function test_rootStartInfoOff() {
            var router = openRoot({ screen: "Arcade", start_info: false })
            var screen = shown(router)
            compare(screen.currentSet, "sf2")
            keyClick(Qt.Key_5)
            keyClick(Qt.Key_Return)
            // The loading screen first, over the list: the game's name, what
            // it has in brackets on the line under it, LOADING... two lines
            // below, and nothing of how to come back with Start Info Screen
            // off.
            compare(arcadeBackend.started, [])
            var loading = findChild(router, "gameLoading")
            verify(loading.visible)
            // The list kept under it, not drawn: on a monitor turned on its
            // side it would show round the loading screen.
            verify(router.viewCovered)
            verify(!screen.visible)
            verify(findText(loading, "Street Fighter II: The World Warrior", true) !== null)
            verify(findText(loading, "(World 910522)", true) !== null)
            var line = findText(loading, "Loading...", true)
            verify(line !== null)
            compare(line.topPadding, 2 * line.contentHeight)
            compare(findText(loading, "Press"), null)
            tryVerify(function() { return arcadeBackend.started.length === 1 })
            compare(arcadeBackend.started, ["sf2"])
            compare(arcadeBackend.credited, [1])
            // Player 1's Select / OK told with it, for a recomp engine's menu.
            compare(arcadeBackend.menuSelect, ["a", "x"])
            compare(router.credits, 0)
            compare(appCore.added, [["com.osdos.arcade", "recent", "game:sf2"]])
            compare(shown(router), screen)
            compare(router.playing.game, "sf2")
            verify(router.gameUp)
            verify(loading.visible)
            verify(!screen.visible)
            verify(root.effectsResting)
            tryVerify(function() { return idleTracker.resets > 0 })
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Escape)
            keyClick(Qt.Key_Space)
            compare(screen.selected, 0)
            compare(root.backs, 0)
            compare(arcadeBackend.started, ["sf2"])
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            compare(router.playing, null)
            verify(!router.gameUp)
            verify(!loading.visible)
            verify(!root.effectsResting)
            compare(shown(router), screen)
            verify(screen.visible)
            compare(screen.currentSet, "sf2")
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "1942")
            // The original screen's tree too.
            loader.source = ""
            arcadeBackend.started = []
            router = openRoot({ screen: "Original", start_info: false })
            compare(shownFile(router), "Games.qml")
            var games = shown(router)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return arcadeBackend.started.length === 1 })
            compare(arcadeBackend.started, ["galaga"])
            compare(shown(router), games)
            arcadeBackend.finished(0, "ok", "")
            compare(router.playing, null)
        }

        // A game played out whose end has something to say (the Pi ran short
        // of power or throttled during it, GameSystem's notice) says it
        // under the game's name before the list, as one stopped does, from
        // Start Info Screen's page and from the list alike; one with nothing
        // to say goes straight back, as before.
        function test_noticeAfterAGame() {
            var throttled = "The Raspberry Pi slowed itself down during the game: it was too hot"
            var play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            tryCompare(play, "phase", "running", 3000)
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", throttled)
            compare(play.phase, "stopped")
            compare(root.backs, 0)
            verify(!findChild(play, "gameLoading").visible)
            verify(findText(play, "Street Fighter II", true) !== null)
            compare(findText(play, "Could not play"), null)
            verify(findText(play, throttled, true) !== null)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            loader.source = ""
            play = open("Play.qml", { game: "sf2", title: "Street Fighter II" })
            tryCompare(play, "phase", "running", 3000)
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            compare(root.backs, 2)
            loader.source = ""

            arcadeBackend.started = []
            var router = openRoot({ screen: "Arcade", start_info: false })
            var screen = shown(router)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return arcadeBackend.started.length === 1 })
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", throttled)
            compare(router.playing, null)
            play = shown(router)
            verify(play !== screen)
            compare(play.phase, "stopped")
            verify(findText(play, "1942 (Revision B)", true) !== null)
            verify(findText(play, throttled, true) !== null)
            compare(findText(play, "Could not play"), null)
            keyClick(Qt.Key_Escape)
            compare(shown(router), screen)
            compare(screen.currentSet, "1942")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return arcadeBackend.started.length === 2 })
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            compare(router.playing, null)
            compare(shown(router), screen)
            compare(root.backs, 2)
        }

        // A game MAME ended with an error, or one that never started, says
        // why on Play.qml; back from it lands on the game in the list.
        function test_rootWhyNot() {
            var router = openRoot({ screen: "Arcade", start_info: false })
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return arcadeBackend.started.length === 1 })
            compare(arcadeBackend.started, ["1942"])
            arcadeBackend.running = false
            arcadeBackend.finished(2, "failed", "Missing 1942.zip")
            var play = shown(router)
            compare(play.phase, "failed")
            // Still up, the list under why it didn't play (the Orb look's
            // start undone only back on it, OrbLook.qml).
            verify(router.gameUp)
            verify(findText(play, "Missing 1942.zip") !== null)
            verify(findText(play, "NOT FOUND (tried in mslug neogeo)") !== null)
            keyClick(Qt.Key_Escape)
            verify(!router.gameUp)
            var screen = shown(router)
            compare(screen.currentSet, "1942")
            compare(root.backs, 0)
            // A game stopped as its host left the game was played: its name
            // and that, not that it could not be played.
            keyClick(Qt.Key_Return)
            tryVerify(function() { return arcadeBackend.started.length === 2 })
            arcadeBackend.running = false
            arcadeBackend.finished(0, "stopped", "The host left the game")
            play = shown(router)
            compare(play.phase, "stopped")
            verify(findText(play, "1942 (Revision B)", true) !== null)
            compare(findText(play, "Could not play"), null)
            verify(findText(play, "The host left the game", true) !== null)
            compare(findText(play, "NOT FOUND"), null)
            keyClick(Qt.Key_Escape)
            compare(shown(router), screen)
            arcadeBackend.playResult = false
            arcadeBackend.error = "MAME is not installed"
            keyClick(Qt.Key_Return)
            tryVerify(function() { return shown(router).phase === "error" })
            play = shown(router)
            compare(router.playing, null)
            verify(!findChild(router, "gameLoading").visible)
            verify(findText(play, "On Test OS: install mame", true) !== null)
            // On Recently Played: the game as MAME started it, both times,
            // not as it couldn't.
            compare(appCore.added, [["com.osdos.arcade", "recent", "game:1942"],
                                    ["com.osdos.arcade", "recent", "game:1942"]])
        }

        // Start Info Screen on: how to come back first. The game goes on
        // Recently Played as it starts, not before: canceled on this screen,
        // it isn't.
        function test_rootStartInfoOn() {
            var router = openRoot({ screen: "Arcade" })
            var screen = shown(router)
            keyClick(Qt.Key_Return)
            var play = shown(router)
            compare(play.game, "sf2")
            compare(play.phase, "opening")
            compare(router.playing, null)
            verify(router.gameUp)
            // Over the list, which is kept, not drawn under it.
            compare(listView(router), screen)
            verify(!screen.visible)
            compare(arcadeBackend.started, [])
            compare(appCore.added, [])
            keyClick(Qt.Key_Escape)
            compare(shown(router), screen)
            verify(!router.gameUp)
            verify(screen.visible)
            compare(shown(router).currentSet, "sf2")
            compare(appCore.added, [])
            keyClick(Qt.Key_Return)
            play = shown(router)
            compare(play.phase, "opening")
            keyClick(Qt.Key_Space)
            // Its own loading screen, not the router's over the list.
            compare(play.phase, "loading")
            verify(findChild(play, "gameLoading").visible)
            verify(!findChild(router, "gameLoading").visible)
            tryCompare(play, "phase", "running")
            compare(arcadeBackend.started, ["sf2"])
            compare(appCore.added, [["com.osdos.arcade", "recent", "game:sf2"]])
            compare(appCore.lastAdded.name, "Street Fighter II: The World Warrior (World 910522)")
            // The game over: the list it was chosen on, the same one, there at
            // once with its keys, rather than loaded again behind the
            // game's loading screen.
            verify(router.gameUp)
            arcadeBackend.running = false
            arcadeBackend.finished(0, "ok", "")
            compare(shown(router), screen)
            verify(!router.gameUp)
            verify(screen.visible)
            compare(screen.currentSet, "sf2")
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "1942")
            compare(root.backs, 0)
        }

        // Game Details over the list, and back from it, at once or with a
        // window transition on, the change made a moment later (the
        // stand-in's changesDeferred, as WindowChange makes it): once the
        // page has gone the game's options it was opened from are there
        // again, and back from those the list has the keys, and Attract
        // Mode its turn.
        function test_rootPageBack_data() {
            return [{ tag: "at once", deferred: false }, { tag: "with a transition", deferred: true }]
        }
        function test_rootPageBack(data) {
            root.changesDeferred = data.deferred
            var router = openRoot({ screen: "Arcade", attract_mode: "In Order" })
            var screen = shown(router)
            var page = findChild(router, "pageLayer")
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Game Details", true) !== null }, 1500)
            keyRelease(Qt.Key_Return)
            keyClick(Qt.Key_Down)   // Game Details
            keyClick(Qt.Key_Return)
            tryVerify(function() { return page.item !== null })
            verify(page.item.activeFocus)
            verify(!screen.visible)
            verify(!screen.attractable)
            keyClick(Qt.Key_Escape)
            tryCompare(page, "item", null)
            verify(screen.visible)
            // The options it was opened from, the cursor on its line: again
            // from there, and back from them is the list.
            tryVerify(function() { return findText(screen, "Game Details", true) !== null }, 1000)
            verify(!screen.attractable)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return page.item !== null })
            verify(page.item.activeFocus)
            keyClick(Qt.Key_Escape)
            tryCompare(page, "item", null)
            tryVerify(function() { return findText(screen, "Game Details", true) !== null }, 1000)
            keyClick(Qt.Key_Escape)
            compare(findText(screen, "Game Details", true), null)
            verify(screen.activeFocus)
            verify(screen.attractable)
            keyClick(Qt.Key_Down)
            compare(screen.currentSet, "1942")
            compare(root.backs, 0)
        }

        // Game Details without a Web API key: ► opens the RetroAchievements
        // Account page over the list in its place, and back from it is Game
        // Details again, for the same game; back from that, the game's
        // options, then the list.
        function test_rootDetailsToAccount() {
            arcadeBackend.achievementsData = { sf2: { state: "nokey" } }
            var router = openRoot({ screen: "Arcade" })
            var screen = shown(router)
            var page = findChild(router, "pageLayer")
            keyPress(Qt.Key_Return)
            tryVerify(function() { return findText(screen, "Game Details", true) !== null }, 1500)
            keyRelease(Qt.Key_Return)
            keyClick(Qt.Key_Down)   // Game Details
            keyClick(Qt.Key_Return)
            tryVerify(function() { return page.item !== null && String(page.source).indexOf("Details.qml") >= 0 })
            keyClick(Qt.Key_Right)
            tryVerify(function() { return String(page.source).indexOf("Account.qml") >= 0 })
            tryVerify(function() { return page.item !== null && page.item.activeFocus })
            verify(findText(page.item, "Not Signed In", true) !== null)
            keyClick(Qt.Key_Escape)
            tryVerify(function() { return String(page.source).indexOf("Details.qml") >= 0 })
            tryVerify(function() { return page.item !== null && page.item.game === "sf2" })
            keyClick(Qt.Key_Escape)
            tryCompare(page, "item", null)
            verify(screen.visible)
            tryVerify(function() { return findText(screen, "Game Details", true) !== null }, 1000)
            keyClick(Qt.Key_Escape)
            verify(screen.activeFocus)
            compare(root.backs, 0)
        }

        // Settings → Arcade → Screen Adjustment opens the Arcade screen to
        // adjust, whichever screen lists the games, in the area saved (a side
        // saved as no number taken as 0); back from it leaves the module.
        function test_rootAdjust() {
            appCore.settings = { screen: "Original", screen_adjustment: { top: 6, bottom: -12, left: "x", right: 3 } }
            var router = open("Root.qml", { adjustScreen: true })
            var screen = shown(router)
            verify(screen.adjusting)
            compare(router.screenAdjustment, { top: 6, bottom: -12, left: 0, right: 3 })
            compare([screen.areaLeft, screen.areaTop, screen.areaRight, screen.areaBottom], [120, 84, 843, 633])
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // The module's own Hint Bar and Help Line are the Arcade screen's:
        // opened on it (to play, or to adjust), Main.qml goes by them
        // (hintBarShown, helpLineShown); on the tree, or on one of Settings →
        // Arcade's pages, by Settings' own (undefined), whatever they are.
        // Settings → Arcade's pages are in a monitor layout's frame, as
        // Settings' own are (inFrame); the Arcade screen draws its own.
        function test_rootOwnBars_data() {
            return [{ tag: "arcade screen", params: {}, own: true, file: "ArcadeScreen.qml" },
                    { tag: "screen adjustment", params: { adjustScreen: true }, own: true, file: "ArcadeScreen.qml" },
                    { tag: "mame", params: { mame: true }, own: false, file: "Mame.qml" },
                    { tag: "fbneo", params: { fbneo: true }, own: false, file: "Fbneo.qml" },
                    { tag: "recomp", params: { recomp: "cps2recomp" }, own: false, file: "Recomp.qml" },
                    { tag: "account", params: { achievements: true }, own: false, file: "Account.qml" },
                    { tag: "pictures", params: { pictures: true }, own: false, file: "Pictures.qml" },
                    { tag: "check roms", params: { romCheck: true }, own: false, file: "RomCheck.qml" },
                    { tag: "favorites", params: { favorites: true }, own: false, file: "Favorites.qml" },
                    { tag: "online name", params: { onlineName: true }, own: false, file: "OnlineName.qml" }]
        }
        function test_rootOwnBars(data) {
            appCore.settings = { screen: "Arcade", hint_bar: false, help_line: true }
            var router = open("Root.qml", data.params)
            compare(shownFile(router), data.file)
            compare(router.inFrame, !data.own)
            compare(router.hintBarShown, data.own ? false : undefined)
            compare(router.helpLineShown, data.own ? true : undefined)
            loader.source = ""
            appCore.settings = { screen: "Arcade", hint_bar: true, help_line: false }
            router = open("Root.qml", data.params)
            compare(router.hintBarShown, data.own ? true : undefined)
            compare(router.helpLineShown, data.own ? false : undefined)
            // The tree goes by Settings' own, as it always has.
            loader.source = ""
            appCore.settings = { screen: "Original", hint_bar: false, help_line: false }
            router = open("Root.qml", {})
            compare(router.hintBarShown, undefined)
            compare(router.helpLineShown, undefined)
        }

        // The visible marks at the rows' right ends (PixelIcon's mark): a
        // favourite's heart, Search's glass, a room's ▶ or lock.
        function marks(item) {
            var found = []
            if (item.mark !== undefined && item.visible && item.mark !== "")
                found.push(item.mark)
            for (var i = 0; i < item.children.length; ++i)
                found = found.concat(marks(item.children[i]))
            return found
        }
        // The labels of the lines the box shows of a room, from its top.
        function roomLineLabels(item) {
            var found = []
            if (item.objectName === "roomLine" && item.visible)
                found.push(item.label)
            for (var i = 0; i < item.children.length; ++i)
                found = found.concat(roomLineLabels(item.children[i]))
            return found
        }

        // A favourite's heart beside its name in every filter but Favorites,
        // where every game is one.
        function test_screenFavoriteHearts() {
            var screen = openScreen()
            compare(screen.filterId, "all")
            compare(marks(screen), ["heart", "heart"])
            loader.source = ""
            moduleRoot.startFilter = "favorites"
            screen = openScreen()
            compare(screen.filterId, "favorites")
            compare(screen.count, 2)
            compare(marks(screen), [])
            loader.source = ""
            moduleRoot.startFilter = "genres/Fighting"
            screen = openScreen()
            compare(screen.filterId, "genres/Fighting")
            compare(marks(screen), ["heart"])
        }

        // The whole lobby as a filter of the Arcade screen's, as filters()
        // and filterGames() give it.
        function lobbyFilter(rooms) {
            return { id: "lobby", name: "RetroArch Lobby", sets: rooms.map(function(r) { return r.set }),
                     rows: rooms.map(function(r) {
                         return { set: r.set, name: r.title + " (" + r.host + ")", favorite: false, room: r.id,
                                  host: r.host, lobby: r }
                     }) }
        }

        // RetroArch Lobby on the Arcade screen, with Online Play on: every
        // room, ▶ on the one to join and a lock on one with a password; no
        // room has a picture, the box in the frame's place, from the
        // column's top, saying what the lobby says of it, the room page's
        // lines, the help line the rest; select joins one, or with nothing
        // to join opens its page, as select held does for any; no credits
        // bought for a room; back from a room's page lands on it, one of a
        // game not in the folder too, which the cursor keeps to as the
        // lobby is read again.
        function test_screenLobby() {
            var rooms = [
                lobbyRoom(11, "FinalBurn Neo", "Street Fighter II", "ann",
                          { rom: "sf2", set: "sf2", country: "es", coreVersion: "v1.0.0.03", joinable: true,
                            coreMatch: "same", retroarchMatch: "other", players: 1, minutes: 5 }),
                lobbyRoom(14, "FinalBurn Neo", "Metal Slug", "bob",
                          { rom: "mslug", set: "mslug", password: true, connectable: false,
                            why: "Its host's connection takes no players" }),
                lobbyRoom(16, "Snes9x", "Super Mario Kart", "dee",
                          { why: "OSD/OS joins FinalBurn Neo's and TAD reComp's games alone: this one is Snes9x's" })]
            arcadeBackend.setLobby({ state: "ready", problem: "", yourCore: "v1.0.0.03", yourCoreState: "read",
                                     yourRetroArch: "1.19.1", yourRetroArchState: "read", rooms: rooms })
            arcadeBackend.filterList = arcadeBackend.filterList.concat([lobbyFilter(rooms)])
            moduleRoot.startFilter = "lobby"
            var screen = openScreen()
            compare(screen.filterId, "lobby")
            verify(findText(screen, "RetroArch Lobby", true) !== null)
            verify(findText(screen, "Street Fighter II (ann)") !== null)
            compare(marks(screen), ["play", "lock"])
            // The room to join: its game's, with no picture; the box, in the
            // frame's place from the column's top, has the room page's lines,
            // every one, the rest is on the help line, and no high scores.
            compare(screen.lobbyRoom.id, 11)
            verify(screen.isGame)
            verify(screen.onRoom)
            verify(!screen.gameBox)
            verify(!findChild(screen, "preview").visible)
            var box = findChild(screen, "infoBox")
            compare(box.y, Math.round(screen.areaTop * screen.v))
            compare(box.y + box.height, Math.round(screen.listBottom * screen.v))
            compare(findText(screen, "Hi-Score"), null)
            compare(screen.roomLines.map(function(line) { return line.label }),
                    ["Game", "ROM", "CRC", "Core", "Version", "RetroArch", "System", "Host", "Country", "Connection",
                     "Password", "Players", "Hosted", "Can Join"])
            compare(screen.roomRows, 15)
            compare(roomLineLabels(screen), screen.roomLines.map(function(line) { return line.label }))
            compare(screen.roomLines[3].icons, ["ok"])
            compare(screen.roomLines[4].icons, ["ok"])
            compare(screen.roomLines[5].icons, ["no"])
            verify(findText(screen, "Street Fighter II", true) !== null)
            verify(findText(screen, "1.22.2", true) !== null)
            verify(findText(screen, "ES", true) !== null)
            verify(findText(screen, "Direct", true) !== null)
            verify(findText(screen, "5M Ago", true) !== null)
            verify(findText(screen, "Select to join it") !== null)
            verify(findText(screen, "RetroArch 1.22.2 (yours 1.19.1)") !== null)
            verify(findText(screen, ":JOIN HOLD:DETAILS") !== null)
            // COIN buys nothing for a room.
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 0)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Play.qml")
            compare(root.navigations[0].params.game, "sf2")
            compare(root.navigations[0].params.online.room, 11)
            compare(root.navigations[0].params.online.host, "ann")
            compare(screen.filterId, "lobby")
            compare(screen.lobbyRoom.id, 11)
            // One with a password that can't be joined: its page, nothing
            // to join.
            keyClick(Qt.Key_Down)
            compare(screen.lobbyRoom.id, 14)
            verify(findText(screen, "Its host's connection takes no players") !== null)
            verify(findText(screen, ":DETAILS") !== null)
            compare(findText(screen, ":JOIN"), null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 2)
            compare(root.navigations[1].path, "Lobby.qml")
            compare(root.navigations[1].params.room, 14)
            compare(screen.lobbyRoom.id, 14)
            // Another core's, of no game of the folder: no picture either,
            // the box saying its game as its host has it, its core, marked as
            // not yours, and that it can't be joined.
            keyClick(Qt.Key_Down)
            compare(screen.lobbyRoom.id, 16)
            verify(!screen.isGame)
            verify(screen.onRoom)
            verify(!findChild(screen, "preview").visible)
            compare(findText(screen, "No Picture"), null)
            compare(findText(screen, "Not Recognized"), null)
            compare(screen.roomLines[0].value, "Super Mario Kart")
            compare(screen.roomLines[2].label, "Core")
            compare(screen.roomLines[2].value, "Snes9x")
            compare(screen.roomLines[2].icons, ["no"])
            compare(screen.roomLines[screen.roomLines.length - 1].label, "Can Join")
            compare(screen.roomLines[screen.roomLines.length - 1].value, "No")
            verify(findText(screen, "this one is Snes9x's") !== null)
            // Select held, on any: its page.
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)
            keyPress(Qt.Key_Return)
            tryVerify(function() { return root.navigations.length === 3 }, 1500)
            keyRelease(Qt.Key_Return)
            compare(root.navigations[2].path, "Lobby.qml")
            compare(root.navigations[2].params.room, 11)
            compare(root.navigations.length, 3)
            // Under a room's page, still on it.
            compare(screen.filterId, "lobby")
            compare(screen.lobbyRoom.id, 11)
            // The cursor kept on one of a game not in the folder as the lobby
            // is read again; under its page, on it, and on it still as the
            // lobby read again puts a room before it.
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            arcadeBackend.gamesChanged()
            compare(screen.lobbyRoom.id, 16)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 4)
            compare(root.navigations[3].params.room, 16)
            compare(screen.lobbyRoom.id, 16)
            // The rooms changed under the screen, as the backend's do, until
            // it says so: roomsChanged(), then gamesChanged().
            var lobby = arcadeBackend.filterList[arcadeBackend.filterList.length - 1]
            var more = lobbyFilter([lobbyRoom(17, "Genesis Plus GX", "Sonic the Hedgehog", "eve")].concat(rooms))
            lobby.sets = more.sets
            lobby.rows = more.rows
            arcadeBackend.roomsChanged()
            compare(screen.lobbyRoom.id, 16)
            arcadeBackend.gamesChanged()
            compare(screen.selected, 3)
            compare(screen.lobbyRoom.id, 16)
        }

        // RetroArch Lobby with no room: being read, not reached and why, or no
        // one hosting; nothing to join.
        function test_screenLobbyEmpty() {
            arcadeBackend.filterList = arcadeBackend.filterList.concat([lobbyFilter([])])
            moduleRoot.startFilter = "lobby"
            var screen = openScreen()
            compare(screen.filterId, "lobby")
            verify(findText(screen, "Reading RetroArch's lobby…") !== null)
            arcadeBackend.setLobby({ state: "failed", problem: "RetroArch's lobby can't be reached: Connection refused",
                                     rooms: [] })
            arcadeBackend.roomsChanged()
            tryVerify(function() { return findText(screen, "Lobby Not Reachable") !== null }, 1000)
            verify(findText(screen, "Connection refused") !== null)
            arcadeBackend.setLobby({ state: "ready", problem: "", rooms: [] })
            arcadeBackend.roomsChanged()
            tryVerify(function() { return findText(screen, "No one is hosting a game") !== null }, 1000)
            verify(findText(screen, "[ESC]:BACK", true) !== null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 0)
        }

        // A room's lines as the box has room for them, from its top: fewer
        // in a shorter area, more with the hint bar and the help line off,
        // every one once they all fit.
        function test_screenRoomRows() {
            var rooms = [lobbyRoom(11, "FinalBurn Neo", "Street Fighter II", "ann",
                                   { rom: "sf2", set: "sf2", country: "es", coreVersion: "v1.0.0.03", joinable: true,
                                     coreMatch: "same", retroarchMatch: "other", crc: "1A2B3C4D", subsystem: "neogeo",
                                     spectatePassword: true, players: 1, spectators: 0, minutes: 5 })]
            arcadeBackend.setLobby({ state: "ready", problem: "", yourCore: "v1.0.0.03", yourCoreState: "read",
                                     yourRetroArch: "1.19.1", yourRetroArchState: "read", rooms: rooms })
            arcadeBackend.filterList = arcadeBackend.filterList.concat([lobbyFilter(rooms)])
            moduleRoot.startFilter = "lobby"
            moduleRoot.screenAdjustment = { top: -135, bottom: 0, left: 0, right: 0 }
            var screen = openScreen()
            compare(screen.lobbyRoom.id, 11)
            compare(screen.roomLines.length, 17)
            compare(screen.roomRows, 10)
            compare(roomLineLabels(screen),
                    ["Game", "ROM", "CRC", "Core", "Version", "Subsystem", "RetroArch", "System", "Host", "Country"])
            root.hintBar = false
            root.helpLine = false
            compare(screen.roomRows, 14)
            compare(roomLineLabels(screen).length, 14)
            moduleRoot.screenAdjustment = { top: 0, bottom: 0, left: 0, right: 0 }
            compare(screen.roomRows, 18)
            compare(roomLineLabels(screen),
                    ["Game", "ROM", "CRC", "Core", "Version", "Subsystem", "RetroArch", "System", "Host", "Country",
                     "Connection", "Password", "Watch Password", "Players", "Spectators", "Hosted", "Can Join"])
        }

        // The lobby's page opened on a room (the Arcade screen's): that room's
        // lines at once, Join joining it, back leaving the page.
        function test_lobbyRoomPage() {
            arcadeBackend.setLobby({ state: "ready", problem: "", yourCore: "", yourCoreState: "read",
                                     yourRetroArch: "1.22.2", yourRetroArchState: "read", rooms: [
                lobbyRoom(11, "FinalBurn Neo", "Street Fighter II", "ann", { rom: "sf2", set: "sf2", joinable: true }),
                lobbyRoom(16, "Snes9x", "Super Mario Kart", "dee",
                          { why: "OSD/OS joins FinalBurn Neo's and TAD reComp's games alone: this one is Snes9x's" })] })
            var page = open("Lobby.qml", { room: 16 })
            compare(page.room.id, 16)
            verify(findText(page, "Snes9x • Hosted by dee") !== null)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            loader.source = ""
            page = open("Lobby.qml", { room: 11 })
            compare(page.lines[0].type, "join")
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].params.online.room, 11)
        }

        // Search, the last filter: its own row, then the games its words
        // find, its keys in the picture's frame, with no box on them while
        // the list has the keys and no credits over them, nor bought there.
        // ► goes onto them at their left end, as select on its own row does;
        // the list follows each letter typed, how many it finds in the bar,
        // none found said so; OK goes down to the first game found, back
        // returns to the list with the words kept; typing on a keyboard goes
        // onto the keys with the letter typed. ◄ ► pressed at the keys' ends
        // go round the filters, ► from Search on to the first, on the game
        // ◄ ► came to Search with. Coming back from a game found keeps the
        // words, and its own row keeps the cursor as the games are read
        // again; the screen opened afresh has none. On the wheel, Search's
        // row at its top, the first game found under it after OK.
        function test_screenSearch() {
            var all = arcadeBackend.filterList[0]
            arcadeBackend.filterList = arcadeBackend.filterList.concat([
                { id: "years/1990s", name: "1990s", sets: ["sf2", "ffight", "xmen6p", "dino"] },
                { id: "search", name: "Search", sets: [""].concat(all.sets) }])
            var screen = openScreen()
            compare(arcadeBackend.searches, [""])
            var keys = findChild(screen, "searchKeys")
            verify(!keys.visible)
            // ◄ from All Games round to it, the last.
            keyClick(Qt.Key_Left)
            compare(screen.filterId, "search")
            verify(screen.onSearch)
            verify(keys.visible)
            verify(!screen.typing)
            verify(!keys.live)
            compare(marks(screen).indexOf("search"), 0)
            verify(findText(screen, "15 Found", true) !== null)
            verify(findText(screen, ":SEARCH") !== null)
            verify(findText(screen, "► or select to type what to look for") !== null)
            compare(findText(screen, "Credit "), null)
            // COIN buys nothing where no credit is shown.
            keyClick(Qt.Key_5)
            compare(moduleRoot.credits, 0)
            // ► onto the keys, at the left end of their row.
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "search")
            verify(screen.typing)
            verify(keys.live)
            compare(keys.col, 0)
            verify(!screen.takesCoin)
            verify(findText(screen, ":DONE") !== null)
            // A letter at a time.
            keyClick(Qt.Key_S)
            compare(arcadeBackend.searchWords, "S")
            verify(findText(screen, "4 Found", true) !== null)
            keyClick(Qt.Key_T)
            verify(findText(screen, "2 Found", true) !== null)
            keyClick(Qt.Key_R)
            verify(findText(screen, "1 Found", true) !== null)
            verify(findText(screen, "STR", true) !== null)
            verify(findText(screen, "Street Fighter II", true) !== null)
            keyClick(Qt.Key_X)
            verify(findText(screen, "0 Found", true) !== null)
            verify(findText(screen, "No Game Found") !== null)
            keyClick(Qt.Key_Backspace)
            verify(findText(screen, "1 Found", true) !== null)
            compare(findText(screen, "No Game Found"), null)
            // OK: down to the game found, the keys still there, the box on the
            // game, no credits over the keys; it plays.
            keyClick(Qt.Key_Return)
            verify(!screen.typing)
            verify(keys.visible)
            compare(screen.currentSet, "sf2")
            verify(screen.gameBox)
            verify(findText(screen, "[ESC]:BACK [ENTER]:PLAY HOLD:OPTIONS", true) !== null)
            compare(findText(screen, "Credit "), null)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].params.game, "sf2")
            // Under it, the words kept, on the game.
            compare(screen.filterId, "search")
            compare(screen.currentSet, "sf2")
            compare(arcadeBackend.searches[arcadeBackend.searches.length - 1], "STR")
            compare(keys.text, "STR")
            verify(findText(screen, "STR", true) !== null)
            // Select on its own row: onto the keys; back returns to the list,
            // the words as typed. The row kept as the games are read again.
            keyClick(Qt.Key_Up)
            verify(screen.onSearch)
            arcadeBackend.gamesChanged()
            verify(screen.onSearch)
            keyPress(Qt.Key_Return)
            keyRelease(Qt.Key_Return)
            verify(screen.typing)
            keyClick(Qt.Key_G)
            compare(arcadeBackend.searchWords, "STRG")
            // A filter more meanwhile (an engine's sets checked): typing goes on.
            arcadeBackend.filterList = [arcadeBackend.filterList[0], { id: "engine", name: "Engine", sets: ["sf2"] }]
                                       .concat(arcadeBackend.filterList.slice(1))
            arcadeBackend.gamesChanged()
            compare(screen.filterId, "search")
            verify(screen.typing)
            arcadeBackend.filterList = arcadeBackend.filterList.filter(function(f) { return f.id !== "engine" })
            arcadeBackend.gamesChanged()
            verify(screen.typing)
            keyClick(Qt.Key_Escape)
            verify(!screen.typing)
            compare(arcadeBackend.searchWords, "STRG")
            compare(root.backs, 0)
            // Typed on a keyboard: onto the keys with it.
            keyClick(Qt.Key_A)
            verify(screen.typing)
            compare(arcadeBackend.searchWords, "STRGA")
            // ► at the keys' right end: the first filter, the list with the
            // keys.
            keys.moveTo(0, 0)
            for (var i = 0; i < 9; ++i)
                keyClick(Qt.Key_Right)
            compare(keys.col, 9)
            compare(screen.filterId, "search")
            keyClick(Qt.Key_Right)
            compare(screen.filterId, "all")
            verify(!screen.typing)
            verify(!keys.visible)
            keyClick(Qt.Key_Down)
            compare(screen.selected, 1)
            // ◄ at the keys' left end: the filter before Search, on its first
            // game, as ◄ ► open every filter.
            for (i = 0; i < 4; ++i)
                keyClick(Qt.Key_Up)
            compare(screen.currentSet, "xmen6p")
            keyClick(Qt.Key_Left)
            compare(screen.filterId, "search")
            keyClick(Qt.Key_Right)
            verify(screen.typing)
            keyClick(Qt.Key_Left)
            compare(screen.filterId, "years/1990s")
            verify(!screen.typing)
            compare(screen.selected, 0)
            compare(screen.currentSet, "sf2")
            keyClick(Qt.Key_Right)
            verify(screen.onSearch)
            keyClick(Qt.Key_Right)
            keys.moveTo(0, 0)
            for (i = 0; i < 10; ++i)
                keyClick(Qt.Key_Right)
            compare(screen.filterId, "all")
            compare(screen.selected, 0)
            compare(screen.currentSet, "sf2")
            // Afresh: no words.
            loader.source = ""
            screen = openScreen()
            compare(arcadeBackend.searchWords, "")
            compare(findChild(screen, "searchKeys").text, "")
            // On 3D Curved's wheel: its row at the top, the first game found
            // under it after OK, nothing typed.
            loader.source = ""
            moduleRoot.listStyle = "3D Curved"
            screen = openScreen()
            keys = findChild(screen, "searchKeys")
            keyClick(Qt.Key_Left)
            verify(screen.onSearch)
            compare(screen.selectedRow, 0)
            verify(screen.count > screen.perPage)
            keyClick(Qt.Key_Right)
            keys.moveTo(keys.rows.length - 1, keys.okCol)
            keyClick(Qt.Key_Return)
            verify(!screen.typing)
            compare(screen.selected, 1)
            compare(screen.selectedRow, 1)
        }

        // The Orb look's letters (ScrolledLetters.qml: a selected game's name
        // in its bar, the list's name on its tab), without the look, which
        // needs Qt Quick 3D. On and too long for their room they are whole,
        // not cut, and scrolled through after a pause, no further than their
        // end; not on they are cut short with the dots and stand still, as
        // do letters that fit; resting they are back at their start; and a
        // name put in their place starts from its own.
        function test_orbLettersScroll() {
            var component = Qt.createComponent(Qt.resolvedUrl("../../modules/arcade/views/ScrolledLetters.qml"))
            compare(component.status, Component.Ready, component.errorString())
            var longName = "Shooter / Flying Vertical and Sideways At Once"
            var title = createTemporaryObject(component, root, { width: 120, height: 40, on: true, text: longName, pixelSize: 36 })
            var row = createTemporaryObject(component, root, { y: 50, width: 120, height: 40, text: longName, pixelSize: 27 })
            var fits = createTemporaryObject(component, root, { y: 100, width: 400, height: 40, on: true, text: "Fits" })
            verify(title !== null && row !== null && fits !== null)
            compare(title.pixelSize, 36)
            tryVerify(function() { return title.scrolls })
            verify(title.scrollBy < 0)
            verify(!title.cut)
            compare(title.offset, 0)
            tryVerify(function() { return title.offset < -5 }, 4000, "scrolled after its pause")
            verify(title.offset >= title.scrollBy - 0.5)
            verify(!row.scrolls)
            verify(row.cut)
            compare(row.offset, 0)
            verify(!fits.scrolls)
            verify(!fits.cut)
            compare(fits.offset, 0)
            title.resting = true
            tryCompare(title, "offset", 0)
            verify(!title.scrolls)
            title.resting = false
            tryVerify(function() { return title.scrolls })
            title.text = "Fits"
            tryVerify(function() { return !title.scrolls })
            compare(title.offset, 0)
            title.text = "Another Very Long Name Of A List Indeed"
            tryVerify(function() { return title.scrolls })
            compare(title.offset, 0)
            tryVerify(function() { return title.offset < -5 }, 4000, "the new name scrolled from its start")
            // Selected, a row's name is whole and scrolled; let go of, cut.
            row.on = true
            tryVerify(function() { return row.scrolls && !row.cut })
            row.on = false
            tryVerify(function() { return !row.scrolls && row.cut })
            compare(row.offset, 0)
        }
    }
}
