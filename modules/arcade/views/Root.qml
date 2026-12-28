import QtQuick
import Components

ModuleRouter {
    id: moduleRoot
    moduleId: "com.osdos.arcade"
    viewsUrl: Qt.resolvedUrl(".")

    // Settings → Arcade's, as the module opens. Screen: "Arcade", the
    // selection screen (ArcadeScreen.qml), unless it is set to "Original",
    // the tree (Games.qml). The selection screen's own are its Hint Bar and
    // Help Line, the filter it opens on, how its list lies, its column's
    // frames and ground. Start Info Screen is both's: how to come back,
    // before a game.
    property string screen: "Arcade"
    readonly property bool arcadeScreen: screen === "Arcade"
    property bool hintBar: true
    property bool helpLine: true
    property bool startInfo: true
    property string startFilter: "all"
    // List Style: "Straight", "Curved" or "3D Curved".
    property string listStyle: "Curved"
    // Border: the frames round the Arcade screen's picture and the box under
    // it.
    property bool border: true
    // Info Background: how solid the Arcade screen's column's ground is, 0
    // (transparent) to 100 (solid).
    property int infoBackground: 100
    // Screen Adjustment: how far each side of the Arcade screen's area is
    // moved out from where the design has it (in, below 0), in the design's
    // units, a 960th of the width and a 720th of the height.
    property var screenAdjustment: ({ top: 0, bottom: 0, left: 0, right: 0 })
    // Attract Mode: "Off", "In Order" or "Random"; and how long the Arcade
    // screen is left alone before it begins, in seconds.
    property string attractMode: "Off"
    property int attractAfter: 60
    // The Arcade screen's Hint Bar and Help Line, which Main.qml's hintBar and
    // helpLine go by while the module is open on it, its dialogs and all;
    // the original screen goes by Settings' own, and so does a page of
    // Settings → Arcade's the module was opened on instead (settingsPage).
    readonly property var hintBarShown: arcadeScreen && !settingsPage ? hintBar : undefined
    readonly property var helpLineShown: arcadeScreen && !settingsPage ? helpLine : undefined
    // Settings → Arcade's pages, by what Settings opens the module with
    // (navParams): MAME's, FinalBurn Neo's, a recomp engine's (its id: the
    // page's project), the
    // RetroAchievements account's, the game pictures', Check ROMs', the
    // favorites' and the online name's.
    readonly property var settingsPages: ({ mame: "Mame.qml", fbneo: "Fbneo.qml", recomp: "Recomp.qml",
                                            achievements: "Account.qml",
                                            pictures: "Pictures.qml", romCheck: "RomCheck.qml",
                                            favorites: "Favorites.qml", onlineName: "OnlineName.qml" })
    // The one opened on, "" for none: the module opened on a page of
    // Settings' rather than on the games, whose hints and help are Settings'
    // to show or hide. Screen Adjustment opens the Arcade screen itself,
    // which keeps its own.
    readonly property string settingsFile: {
        for (var key in settingsPages) {
            if (navParams[key])
                return settingsPages[key]
        }
        return ""
    }
    readonly property bool settingsPage: settingsFile !== ""
    // A settings page is in a monitor layout's frame (Settings → Look → Menu
    // Layout), as Settings' own pages are: it says so (inFrame), and Main.qml
    // draws the frame round it. The Arcade screen, a game and a page over the
    // list (Game Details, a room's) are not: Play.qml, a page over the list
    // or the loading screen of a game played from it (playing) covers it
    // (viewCovered), which is then neither drawn nor in the frame. On a
    // monitor turned on its side the Arcade screen is taller than the stage
    // the loading screen fills, and would show round it. A page over the
    // list that is a page of keys or a question, as Settings' are (Join by
    // Code's, JoinCode.qml; a LAN game's download, LanGet.qml), is in the
    // frame itself (coverInFrame), but under a
    // game's screen.
    viewCovered: !!playLayer.item || !!pageLayer.item || playing !== null
    coverInFrame: !playLayer.item && playing === null && !!pageLayer.item && pageLayer.item.inFrame === true

    // What stands in the way of the games (ArcadeBackend's problem), the
    // folder they go in, whether it can be read and whether they are being
    // read, for both lists of games and the screens with nothing to list.
    // The backend says an engine is missing in a sentence of its own (its
    // problem, a game's lastError()): missingProgram() reads which, the
    // program AppCore::installHint() says how to put on ("mame",
    // "retroarch"), "" for anything else.
    function missingProgram(message) {
        return message === "MAME is not installed" ? "mame"
             : message === "RetroArch is not installed" ? "retroarch" : ""
    }
    readonly property string problem: arcadeBackend ? arcadeBackend.problem : ""
    readonly property bool mameMissing: missingProgram(problem) === "mame"
    // For the help line: with how to put MAME on, for this system, where
    // that is what stands in the way.
    readonly property string problemLine: mameMissing ? problem + ". " + appCore.installHint("mame") : problem
    readonly property string gamesFolder: arcadeBackend ? arcadeBackend.gamesFolder() : ""
    readonly property bool folderReadable: arcadeBackend ? arcadeBackend.folderReadable : true
    readonly property bool scanning: arcadeBackend ? arcadeBackend.scanning : false
    // MAME downloaded from the lists where it is what is missing and the
    // system can (Windows): read again as a download starts and ends.
    property int mameRevision: 0
    readonly property bool canDownloadMame: (mameRevision, mameMissing && !!arcadeBackend
                                             && arcadeBackend.mameInfo().canDownload)
    readonly property bool downloadingMame: arcadeBackend ? arcadeBackend.mameDownloading : false

    // The credits bought on the Arcade screen with COIN: they go in the next
    // game started (startGame()), as many as ArcadeBackend puts in
    // (kMaxCredits), MAME's and FinalBurn Neo's alike. With Settings → Arcade
    // → Play Mode on Free Play every game starts with the most, and COIN
    // buys none. A game that takes none (over the network, or in a recomp
    // engine, whose program has its own coins) leaves them for the next.
    property int credits: 0
    readonly property int maxCredits: 9
    property bool freePlay: false
    function addCredit() {
        if (!freePlay)
            credits = Math.min(maxCredits, credits + 1)
    }

    // How long a game has been played, as its screens say it ("1H 31M",
    // "Never"), and how many play it ("2 Players", "" when MAME doesn't say).
    function playTime(seconds) {
        if (!seconds)
            return "Never"
        var minutes = Math.ceil(seconds / 60)
        return minutes >= 60 ? Math.floor(minutes / 60) + "H " + (minutes % 60) + "M" : minutes + "M"
    }
    function players(count) {
        return count > 0 ? count + (count === 1 ? " Player" : " Players") : ""
    }

    // The password of the next game over the network: typed as a room
    // that asks for one is joined (playGame()), or for a game hosted from
    // its options (GameOptions.qml). In memory alone, and only till that
    // game is started (startGame()) or isn't (closePlay()): never saved, so
    // every game asks again.
    property string netplayPassword: ""

    // Starts a game with the credits bought, which are then spent where it
    // takes them, and puts it on Recently Played (the newest 30); with online, joins a room of
    // the lobby ({ room }) or hosts the game ({ hosting: true }) instead, of
    // the local network with lan too, with netplayPassword, which is then
    // forgotten. A recomp engine's room ({ room, engine, watch }) is joined
    // or watched the same way: the backend knows it by its id; a recomp
    // engine's match found by its code ({ code, engine }: Join by Code's),
    // by that code. False, with arcadeBackend.lastError(), when it couldn't be
    // started: a game that never started, or was canceled before, isn't put
    // there (a LAN game joined is, as its host is asked for the ports: it
    // starts on the answer, or is said to have ended). Player 1's Select / OK
    // goes with it (playerOneSelect()), for a recomp engine's in-game menu.
    function startGame(set, title, online) {
        if (!arcadeBackend)
            return false
        var lan = !!online && !!online.lan
        var password = netplayPassword
        netplayPassword = ""
        arcadeBackend.setMenuSelect(playerOneSelect())
        var takesCredits = !online && !arcadeBackend.gameDetails(set).recompEngine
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
    // The inputs of player 1's pad that do Select / OK, as its page in
    // Settings → Controls lists them (input.cfg's tokens: "a" the bottom
    // face button, "b" the right one); [] for none, or no pad. Only
    // InputManager knows them, its profile's and input.cfg's together; a
    // recomp engine's in-game menu then confirms with the same button
    // (ArcadeBackend::setMenuSelect()).
    function playerOneSelect() {
        if (typeof inputManager === "undefined" || !inputManager)
            return []
        var players = inputManager.players || []
        var key = players.length > 0 ? players[0].playing : ""
        if (!key)
            return []
        var rows = inputManager.controllerPage(key).rows || []
        for (var i = 0; i < rows.length; ++i) {
            if (rows[i].action === "select")
                return (rows[i].inputs || []).map(function(input) { return input.input })
        }
        return []
    }

    // A game a view asks for (navigateTo Play.qml with its set and title,
    // and online, as startGame() takes it).
    // With Start Info Screen on, Play.qml says how to come back first, then
    // starts it. With it off the game starts from the list itself, under the
    // loading screen (GameLoading.qml), which stays on the screen while MAME
    // starts; the list has every key kept from it till the game ends
    // (keyCatcher), and Play.qml only says why a game didn't play, or why
    // it stopped. Either way the list stays loaded under the game, as it
    // was, and is on the screen again the moment the game ends. A room with
    // a password (online.locked) asks for it first (joinPassword), back from
    // the keys leaving everything as it was.
    function playGame(params) {
        if (params.online && params.online.locked) {
            joinPassword.join(params)
            return
        }
        if (startInfo) {
            openPlay(params)
            return
        }
        playing = { game: params.game, title: params.title, online: params.online }
        keyCatcher.forceActiveFocus()
        listLaunch.restart()
    }
    // Play.qml over the list (playLayer), rather than in its place: the list
    // is not loaded again behind a game's end, its picture, its 3D look and
    // its thousands of rows, while the screen waits on it.
    function openPlay(params) {
        root.changeWindow(playLayer, Qt.resolvedUrl("Play.qml"), { "navParams": params || {} })
    }
    function closePlay() {
        netplayPassword = ""
        if (playLayer.item)
            root.changeWindow(playLayer, "", {})
    }
    // Game Details, a room's page, Join by Code's keys and a LAN game's
    // download over the list too
    // (pageLayer): back from one is the list as it was left, at once, rather
    // than made again from nothing, its rows, its dialogs and, in the Orb
    // look, its 3D scene. The list rests under a page as it does under a
    // game's screen: it is not drawn, and the keys are the page's.
    function overList(path) {
        return path === "Details.qml" || path === "Lobby.qml" || path === "RecompRoom.qml"
               || path === "JoinCode.qml" || path === "LanGet.qml"
    }
    function openPage(path, params) {
        root.changeWindow(pageLayer, Qt.resolvedUrl(path), { "navParams": params || {} })
    }
    function closePage() {
        if (pageLayer.item)
            root.changeWindow(pageLayer, "", {})
    }
    // The keys to what is in front: a game's screen, or while a game from
    // the list runs, the keys kept from it (keyCatcher); else a page over the
    // list, else the list. As a layer's view goes (its onItemChanged), not as
    // it is asked to: with a window transition on, root.changeWindow() makes
    // the change a moment later, and the keys given back before it would be
    // the view's that goes.
    function focusFront() {
        var front = playLayer.item || (playing !== null ? keyCatcher : null) || pageLayer.item || currentView
        if (front)
            front.forceActiveFocus()
    }
    // How long what is on the screen stays before MAME takes it, so that a
    // headless Pi hands that over, not a frame of what was there before.
    readonly property int handOverDelay: 150

    // The loading screen on the screen first, over the list and the window a
    // game may have been chosen in (its options), as a headless Pi hands it
    // over to MAME.
    Timer {
        id: listLaunch
        interval: moduleRoot.handOverDelay
        onTriggered: {
            var game = moduleRoot.playing
            if (!game || moduleRoot.startGame(game.game, game.title, game.online))
                return
            moduleRoot.playing = null
            moduleRoot.openPlay({ game: game.game, title: game.title,
                                  error: arcadeBackend ? arcadeBackend.lastError() : "" })
        }
    }
    // The game playGame() starts from the list, from the moment it is
    // chosen until it ends: { game, title, online }; null for
    // none. The loading screen covers the list meanwhile, which is not drawn
    // under it (viewCovered), and nothing of the menus moves behind it:
    // their effects rest, as for a game's own screen (Play.qml).
    property var playing: null
    onPlayingChanged: root.restFor(moduleRoot, playing !== null)
    Component.onDestruction: {
        root.restFor(moduleRoot, false)
        if (arcadeBackend) {
            arcadeBackend.openList = ""
            arcadeBackend.menuList = ""
        }
    }
    // A game chosen and not yet back on the list, whichever way it went:
    // started from the list (playing), or Play.qml over it, how to come back,
    // the game's own loading screen, or why it didn't play. Its end, by
    // either, is the list's again (OrbLook.qml's start undone); a room's
    // password asked for first, too.
    readonly property bool gameUp: playing !== null || !!playLayer.item || joinPassword.visible

    Connections {
        target: arcadeBackend
        ignoreUnknownSignals: true
        function onMameChanged() { moduleRoot.mameRevision++ }
        function onFinished(exitCode, reason, notice) {
            var ended = moduleRoot.playing
            if (!ended)
                return
            moduleRoot.playing = null
            moduleRoot.focusFront()
            // Back on the list, as after a video; else why it didn't play,
            // or why it stopped, or what a game played out has to say (the
            // Pi short of power or throttled during it): Play.qml's ended().
            if (reason !== "ok" || notice)
                moduleRoot.openPlay({ game: ended.game, title: ended.title, failed: true, reason: reason,
                                      message: notice, output: arcadeBackend.output() })
        }
    }

    // No one looks at the menus: a game has the screen, or the screen saver
    // is up. What the views do only to be seen (the pictures' turn, the rooms
    // asked for again, the Orb look's frames) rests meanwhile.
    readonly property bool away: (!!arcadeBackend && arcadeBackend.running) || root.screenSaverActive

    // A toggle of the module's, ON unless it is turned off.
    function isOn(value) {
        return value === undefined || value === null || value === true || String(value).toUpperCase() === "ON"
    }

    // A view's navigateTo: a game asked for, played as Start Info Screen
    // says; Game Details and a room's page, over the list; any other view
    // on the stack, as the router has it.
    opensOwn: function(path, params) {
        if (path === "Play.qml" && params && params.game)
            moduleRoot.playGame(params)
        else if (moduleRoot.overList(path))
            moduleRoot.openPage(path, params)
        else
            return false
        return true
    }

    // While a game from the list runs, every key (both read the controllers)
    // is kept from the list. A remote's Back, which no game reads, held for
    // two seconds ends the game, as on Play.qml.
    FocusScope {
        id: keyCatcher
        anchors.fill: parent
        Keys.onPressed: function(event) {
            event.accepted = true
            if (event.key === Qt.Key_Back && !event.isAutoRepeat)
                listRemoteHold.restart()
        }
        Keys.onReleased: function(event) {
            event.accepted = true
            if (event.key === Qt.Key_Back && !event.isAutoRepeat)
                listRemoteHold.stop()
        }
    }
    Timer {
        id: listRemoteHold
        interval: 2000
        onTriggered: {
            if (moduleRoot.playing && arcadeBackend && arcadeBackend.running)
                arcadeBackend.leaveGame()
        }
    }
    // A game played counts as activity: no screen saver comes up behind it.
    Timer {
        interval: 10000
        repeat: true
        triggeredOnStart: true
        running: arcadeBackend ? arcadeBackend.running : false
        onTriggered: if (idleTracker) idleTracker.resetActivity()
    }

    // Game Details or a room's page, over the list (openPage()), or the
    // RetroAchievements Account page Game Details opens for its Web API
    // key. A game asked for from it plays as one from the list does, the
    // page there again when it ends.
    Loader {
        id: pageLayer
        objectName: "pageLayer"
        anchors.fill: parent
        visible: !playLayer.item
        onLoaded: { if (item) item.forceActiveFocus() }
        onItemChanged: if (!item) moduleRoot.focusFront()

        Connections {
            target: pageLayer.item
            ignoreUnknownSignals: true
            function onNavigateTo(path, params) {
                // Join by Code's page goes once its match is chosen: the
                // game's end is the list again, the code being good for that
                // one match. So does a LAN game's download (doneOnPlay): one
                // with a password once that has been typed (joinPassword).
                if (path === "Play.qml" && params && params.game) {
                    var done = !!params.online && (!!params.online.code || !!pageLayer.item.doneOnPlay)
                    moduleRoot.playGame(params)
                    if (done && !params.online.locked)
                        moduleRoot.closePage()
                } else if (path === "Account.qml" || path === "LanGet.qml")
                    moduleRoot.openPage(path, params)
            }
            // A page opened from another over the list (Game Details'
            // RetroAchievements Account, a room's page's download, its
            // backTo): back is that page again; else the list.
            function onGoBack() {
                var from = pageLayer.item && pageLayer.item.navParams ? pageLayer.item.navParams.backTo : null
                if (from && from.path)
                    moduleRoot.openPage(from.path, from.params)
                else
                    moduleRoot.closePage()
            }
        }
    }

    // Play.qml, over the list (openPlay()): how to come back before a game,
    // its loading screen while it runs, why it didn't play. Back from it,
    // or the game played out, is the list again, where it was.
    Loader {
        id: playLayer
        objectName: "playLayer"
        anchors.fill: parent
        onLoaded: { if (item) item.forceActiveFocus() }
        onItemChanged: if (!item) moduleRoot.focusFront()

        Connections {
            target: playLayer.item
            ignoreUnknownSignals: true
            function onGoBack() { moduleRoot.closePlay() }
        }
    }

    // Over the list, a game played straight from it (playGame()): its
    // loading screen.
    GameLoading {
        anchors.fill: parent
        visible: moduleRoot.playing !== null
        title: moduleRoot.playing ? moduleRoot.playing.title || moduleRoot.playing.game : ""
    }

    // A room's password, over the list or the room's page, as one that asks
    // for one is joined (playGame()): typed, the game goes on as any other;
    // back, the keys go back to what is in front.
    PasswordPrompt {
        id: joinPassword
        objectName: "joinPassword"
        anchors.fill: parent
        property var game: null
        function join(params) {
            game = params
            promptText = "Join " + Words.possessive(params.online.host || "a player") + " game"
            subtitleText = params.title || params.game
            ask("")
        }
        onEntered: function(text) {
            var params = game
            game = null
            moduleRoot.netplayPassword = text
            moduleRoot.playGame(Object.assign({}, params, { online: Object.assign({}, params.online, { locked: false }) }))
            if (pageLayer.item && pageLayer.item.doneOnPlay)
                moduleRoot.closePage()
        }
        onCanceled: {
            game = null
            moduleRoot.focusFront()
        }
    }

    Component.onCompleted: {
        var settings = appCore ? appCore.get_settings() : {}
        var own = (settings.modules && settings.modules[moduleId]) || {}
        screen = own.screen === "Original" ? "Original" : "Arcade"
        hintBar = isOn(own.hint_bar)
        helpLine = isOn(own.help_line)
        startInfo = isOn(own.start_info)
        freePlay = own.play_mode === "Free Play"
        // A recomp engine's row on the main menu (ArcadeBackend::
        // get_menu_entries()) opens the games on its list.
        startFilter = navParams.engineList || own.start_filter || "all"
        if (arcadeBackend)
            arcadeBackend.menuList = navParams.engineList || ""
        listStyle = own.list_style || "Curved"
        attractMode = own.attract_mode === "In Order" || own.attract_mode === "Random" ? own.attract_mode : "Off"
        // Attract After, by the id saved (the row shows 30 sec, 1 min…).
        attractAfter = ({ "30 Seconds": 30, "2 Minutes": 120, "5 Minutes": 300 })[own.attract_after] || 60
        border = isOn(own.border)
        var ground = parseInt(own.info_background)
        infoBackground = isNaN(ground) ? 100 : Math.max(0, Math.min(100, ground))
        var saved = own.screen_adjustment || {}
        var sides = {}
        for (var side in screenAdjustment)
            sides[side] = parseInt(saved[side]) || 0
        screenAdjustment = sides
        // The folder looked at again, and MAME asked about any game new in
        // it, before the list asks for what is in it.
        if (arcadeBackend)
            arcadeBackend.refresh()
        // The startup favourite, when the app opens on one (Main.qml); or
        // one of Settings → Arcade's pages: the Arcade screen to adjust
        // (Screen Adjustment), or one of settingsPages.
        if (navParams.adjustScreen)
            navigateToView("ArcadeScreen.qml", { adjust: true })
        else if (settingsPage)
            navigateToView(settingsFile, settingsFile === "Recomp.qml" ? { project: navParams.recomp } : {})
        else
            navigateToView(arcadeScreen ? "ArcadeScreen.qml" : "Games.qml", { startupPlay: navParams.startupPlay,
                                                                                  openList: navParams.engineList })
    }
}
