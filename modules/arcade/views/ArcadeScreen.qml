import QtQuick
import Components
import "Rooms.js" as Rooms

// The Arcade screen (Settings → Arcade → Screen: Arcade), a cabinet's
// selection screen in place of the original tree (Games.qml). The games of
// one filter (ArcadeBackend::filters) lie as Settings → Arcade → List Style
// says, one under another or on an arc a page at a time, or on a wheel
// turning once the game chosen reaches its top or bottom row, under a bar
// naming the filter and the page; on the right the game's pictures, one
// after another, with the credits bought, and under them a box of its high
// scores (the High Scores module's), what it is (ArcadeBackend::gameDetails)
// and how long it has been played, as many lines as fit; under them the
// help line with its full name and what the box has no line for, the
// status icons at its right, and the hint bar. The module's own
// Hint Bar and Help Line settings (Root.qml's, which root.hintBar and
// root.helpLine go by here) hide those, and their room goes to the list, a
// row more each, and to the box. Laid out in the design's units, a 960th of
// the width and a 720th of the height, in letters a CRT reads: none smaller
// than the hint bar's and the help line's, but for the wheel's rows going
// back; and in an area that Settings → Arcade → Screen Adjustment moves
// each side of, which then holds as many games and lines as fit.
//
// ▲ ▼ choose a game, from page to page (the wheel a row at a time) and
// round, as does the mouse over one of the rows (hoverAt()); ◄ ► go round
// the filters, each opening on its first game, at the top of the list. COIN (MAME's 5, which a pad's Coin, its Back unless its Arcade
// Buttons say, is here: takesCoin) buys a credit; select, let go, or START (Space, a pad's Start,
// or 1) plays the game with them (navigateTo Play.qml, which Root.qml plays
// as Start Info Screen says); select held opens its options (Play, Game
// Details, its favourite, Play at Startup, its engine, hosting it) and back
// leaves the module. Game Details (Details.qml) says what the game is and
// lists its achievements on RetroAchievements. It and a game's screen open
// over this one (Root.qml's pageLayer, playLayer), which coming back from
// either finds as it was left. Opened with the startup
// favourite (navParams.startupPlay), it plays that as soon as the folder has
// been read, the screen on it in Favorites.
//
// Search, the last filter, lists the games its words find under its own
// row, its keys in the picture's frame: ► from the list (or select on its
// own row, or typing on a keyboard) goes onto them, and the list follows
// each letter typed (searchFor()). OK goes down to the games found, back
// returns to the list with the words kept, and ◄ ► past the keys' ends go
// round the filters as from the list, ► on from Search to the first. With
// Online Play on, RetroArch Lobby lists every room of RetroArch's lobby, of
// every core (ArcadeBackend::lobby()), read again every 20 s while it is
// shown: ▶ marks one to join and a lock one with a password. Select joins
// one, or opens the room's page (Lobby.qml) where there is nothing to join,
// as select held does for any. Online Games and LAN Games list RetroArch's
// rooms and the recomp engines' (CPS-2 Recomp's, SF3comp's, Spelunkomp's)
// side by side, each marked with its engine ("[RA]", "[CPS2R]"): select
// joins one, or watches a recomp engine's under way, and select held opens a
// recomp engine's room's page (RecompRoom.qml). LAN Games and Online Games
// are there while no one hosts a game too, and Favorites and Recently
// Played with no game on them, the list saying why
// (ArcadeBackend::filterStatus()). On a room,
// Online Games', LAN Games' or
// RetroArch Lobby's, the picture's frame gives way to the box, which takes
// the whole column and says what the lobby, or the host on the local
// network, says of the room (Rooms.roomLines()), a line each as far as it
// has room, the help line the rest.
//
// Opened to adjust it (navParams.adjust, Screen Adjustment's), a frame lies
// round the area: ▲ ▼ ◄ ► move that side of it out, or in once select has
// switched to shrinking, the list and the column following at once; select
// held puts it back where the design has it, and back keeps it and leaves.
//
// A theme may give the screen its Orb look (OrbLook.qml, "arcade": "orb" in
// its theme.json), in 3D where the GPU draws the screen and Qt Quick 3D is
// there: the list on a glass panel a page at a time, the pictures in a glass
// orb, the box a panel under it and the hint bar its buttons, the whole
// nudged by each key; a game played starts once the camera has gone into the
// orb. The keys, the list and what is shown stay this screen's, as do the
// help line, Search's keys (over the orb) and the dialogs. The screen's own
// look (ClassicLook.qml: the bar, the rows, the picture and the box) is made
// only while the Orb look isn't up.
FocusScope {
    id: arcadeScreen

    property var navParams: ({})

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    focus: true

    // What stands in the way of the games, and whether they are being read
    // (the module's).
    readonly property string problem: moduleRoot.problem
    readonly property bool scanning: moduleRoot.scanning
    // Context properties read null while the module's Loader tears this view
    // down, hence the guards.
    readonly property var scoresBackend: typeof highScoresBackend !== "undefined" ? highScoresBackend : null
    // A pad's Coin (its Back unless its Arcade Buttons say) is COIN here, not
    // while the options (or a setting chosen over them) are up or Search's
    // keys have the keys, nor while the screen is adjusted (InputManager).
    readonly property bool takesCoin: !options.up && !typing && !adjusting

    // On a screen taller than it is wide (a monitor turned on its side for
    // vertical games: Settings → Screen → Rotation), the whole of it, not the
    // stage's 4:3 band across its middle (Main.qml's root.portrait): the
    // screen is moved up by the band's place (transform below), and its own
    // design is 720 by 960, the picture and the box side by side above the
    // list. The dialogs keep to the band.
    readonly property bool portrait: root.portrait
    transform: Translate { y: arcadeScreen.portrait ? -root.stageY : 0 }

    // The design's units: of 960 by 720, or on a tall screen 720 by 960.
    readonly property int designW: portrait ? 720 : 960
    readonly property int designH: portrait ? 960 : 720
    readonly property real u: root.sw / designW
    readonly property real v: (portrait ? root.canvasH : root.sh) / designH

    // The Orb look: the theme's (root.theme.arcade), where the GPU draws the
    // screen (not Qt Quick's software renderer); drawn once OrbLook.qml has
    // loaded, which it doesn't without Qt Quick 3D (this screen's own then).
    readonly property bool orbWanted: !!root.theme && root.theme.arcade === "orb"
                                      && GraphicsInfo.api !== GraphicsInfo.Software && !portrait
    readonly property bool orb: orbLook.status === Loader.Ready
    // A game starting in it, the camera going into the orb: no key counts.
    readonly property bool launching: orb && orbLook.item.launching
    // How far its panels have swung out for it, 0 to 1: the help line and
    // the status icons go with them.
    readonly property real orbGoing: orb ? orbLook.item.swing : 0
    // Its panel's rows.
    readonly property int orbRows: 8
    // A point of its design (its orb and panels, 120..840 by 90..610) in the
    // area: as large as fits above the help line and the hint bar's place
    // (listBottom), in the middle across, as Screen Adjustment moves the
    // area's sides. Its keys lie in the hint bar's place (orbFootY).
    readonly property real orbScale: Math.min(areaWidth / 720, (listBottom - areaTop) / 520)
    readonly property real orbLeft: areaLeft + (areaWidth - 720 * orbScale) / 2
    function orbX(x) { return orbLeft + (x - 120) * orbScale }
    function orbY(y) { return areaTop + (y - 90) * orbScale }
    readonly property real orbFootY: areaBottom - hintLine.height / (2 * v)
    // A dialog over the screen: the options, or a setting chosen over them.
    readonly property bool covered: options.up

    // The letters, in the design's lines: the hint bar's and the help
    // line's, 18 of 480 lines, and the games' names larger.
    readonly property int textLines: 27
    readonly property int textSize: Math.round(textLines * v)
    readonly property int nameLines: 30
    readonly property int nameSize: Math.round(nameLines * v)

    // The area everything lies in: from the bar's top and the help line's
    // left to the column's right and the hint bar's foot, as the design has
    // it, each side moved out (in, below 0) as far as Screen Adjustment says
    // (Root.qml's screenAdjustment), in the design's units, within what
    // adjustSide() allows (withinLimits()).
    readonly property var adjustment: withinLimits(moduleRoot.screenAdjustment)
    readonly property int baseLeft: portrait ? 50 : 120
    readonly property int baseTop: portrait ? 70 : 90
    readonly property int baseRight: portrait ? 670 : 840
    readonly property int baseBottom: portrait ? 895 : 645
    readonly property int areaLeft: baseLeft - adjustment.left
    readonly property int areaTop: baseTop - adjustment.top
    readonly property int areaRight: baseRight + adjustment.right
    readonly property int areaBottom: baseBottom + adjustment.bottom
    readonly property int areaWidth: areaRight - areaLeft
    // The foot of the area, in the design's lines: the hint bar on its
    // bottom (hintBarHeight), the help line on the hint bar (helpLineRoom),
    // a line (footGap) above each bar and above the area's foot. OSD/OS
    // Setup's preview (site/setup/js/preview/screens.mjs, arcadeLayout())
    // works the list's foot out with the same numbers.
    readonly property int hintBarHeight: 39
    readonly property int helpLineRoom: 52
    readonly property int footGap: 1
    // Where the list and the column end: above the help line, or above what
    // is in its place.
    readonly property int listBottom: areaBottom - footGap - (root.hintBar ? hintBarHeight + footGap : 0)
                                      - (root.helpLine ? helpLineRoom : 0)
    // Settings → Arcade → List Style (Root.qml's listStyle): the games one
    // under another (Straight) or on an arc (Curved), a page at a time; or
    // on a wheel (3D Curved), where the game chosen goes up and down its
    // rows, furthest out, the others going back and fading the further they
    // are from it, and the wheel turns a row once it would leave them.
    readonly property bool straight: moduleRoot.listStyle === "Straight"
    readonly property bool wheel: !orb && moduleRoot.listStyle === "3D Curved"
    // The rows under the bar, as many as fit minPitch lines apart (seven with
    // both bars, as the design has it), spread over the room; the wheel's, as
    // many as it holds packed as a wheel is (wheelRows()).
    readonly property int listTop: barTop + 57
    readonly property int listRoom: listBottom - listTop
    readonly property int rowHeight: 48
    readonly property int minPitch: 54
    readonly property int rowsFit: Math.floor((listRoom - rowHeight) / minPitch) + 1
    readonly property int perPage: orb ? orbRows : wheel ? wheelRows() : rowsFit
    readonly property int pitch: Math.floor((listRoom - rowHeight) / Math.max(1, perPage - 1))
    // The wheel's middle row (of an even number, the lower of the two), where
    // a game chosen afresh comes to (a filter, the screen opened), and how
    // many rows from the game chosen a row is as far back as the wheel goes:
    // a row more than its ends are from its middle, so with the game there
    // they aren't quite as far back.
    readonly property int middleRow: Math.floor(perPage / 2)
    readonly property int wheelReach: perPage - middleRow
    // On the wheel, the size of a row so many rows from the game chosen, as
    // far back as it is (depth, 0 to 1 wheelReach rows from it): 0.7 of a
    // row as far back as the wheel goes.
    function wheelSize(distance, reach) {
        return 1 - 0.3 * Math.min(1, distance / reach)
    }
    // The wheel's rows as a wheel seen from the front has them, with the
    // game chosen in the row selected: each the size it is, the gap to the
    // next as much smaller, from listTop to listBottom. Their tops, in the
    // design's lines, and how far minPitch is stretched (k above 1) or
    // squeezed between them to fill the room.
    function wheelLayout(rows, selected) {
        var sizes = []
        for (var i = 0; i < rows; ++i)
            sizes.push(wheelSize(Math.abs(i - selected), rows - Math.floor(rows / 2)))
        var between = 0   // from the first row's middle to the last's, in minPitches
        for (i = 0; i + 1 < rows; ++i)
            between += (sizes[i] + sizes[i + 1]) / 2
        var ends = rowHeight * (sizes[0] + sizes[rows - 1]) / 2
        var k = between > 0 ? (listRoom - ends) / (minPitch * between) : 1
        var tops = []
        var middle = listTop + rowHeight * sizes[0] / 2
        for (i = 0; i < rows; ++i) {
            if (i > 0)
                middle += minPitch * k * (sizes[i - 1] + sizes[i]) / 2
            tops.push(middle - rowHeight * sizes[i] / 2)
        }
        return { k: k, tops: tops }
    }
    // As many rows as the wheel holds wherever the game chosen is, its rows
    // at full size wheelGap lines apart at least.
    readonly property int wheelGap: 4
    function wheelRows() {
        if (listRoom < rowHeight)
            return 0
        var rows = 1
        for (var more = 2; more < 30; ++more) {
            for (var selected = 0; selected < more; ++selected) {
                if (wheelLayout(more, selected).k * minPitch < rowHeight + wheelGap)
                    return rows
            }
            rows = more
        }
        return rows
    }
    // The wheel's rows' tops with the game chosen where it is.
    readonly property var wheelTops: wheel ? wheelLayout(perPage, selectedRow).tops : []
    // The column right of the list, its share of the area's width, or
    // narrower where the height would leave the box under its picture no
    // line: the picture, 4:3 on the screen (the design's 345 by 259), and
    // infoGap under it a box down to the list's foot, its lines infoPadX and
    // infoPadY in from its frame. The list and the bar over it have the rest,
    // 20 short of it.
    readonly property int infoGap: 7
    readonly property int infoPadX: 10
    readonly property int infoPadY: 6
    // On a tall screen the column lies along the top: the picture at its
    // left, 3:4 for the vertical games such a screen is for, the box beside
    // it as tall, and the bar and the list under both, the area's width;
    // on Search the frame has the whole top for its keys.
    readonly property real pictureAspect: portrait ? 3 / 4 : 345 / 259
    readonly property int pictureRoom: listBottom - areaTop - infoGap - 2 * infoPadY - textLines
    readonly property int columnWidth: portrait ? (filterId === "search" ? areaWidth : Math.round(areaWidth * 0.38))
                                                : Math.min(Math.round(345 * areaWidth / 720), Math.floor(pictureRoom * pictureAspect))
    readonly property int columnX: portrait ? areaLeft : areaRight - columnWidth
    readonly property int pictureHeight: portrait ? Math.round(areaWidth * 0.38 / pictureAspect)
                                                  : Math.round(columnWidth / pictureAspect)
    readonly property int listWidth: portrait ? areaWidth : columnX - 20 - areaLeft
    readonly property int infoTop: portrait ? areaTop : areaTop + pictureHeight + infoGap
    // The list's bar: at the area's top, or under the column on a tall
    // screen.
    readonly property int barTop: portrait ? areaTop + pictureHeight + 14 : areaTop
    // On a room (onRoom) the box has the whole column, from the area's top,
    // where the picture's frame gives way to it, down to the list's foot:
    // what is said of the room takes the frame's room, and its lines start
    // at the box's top (roomTop).
    readonly property int boxTop: onRoom ? areaTop : infoTop
    readonly property int roomTop: areaTop + infoPadY
    // The box across: under the picture, the column's width; on a tall
    // screen beside it to the area's right (on a room, the whole top). Its
    // foot: the list's, or the picture's on a tall screen.
    readonly property int boxX: portrait && !onRoom ? columnX + columnWidth + 10 : columnX
    readonly property int boxWidth: portrait ? areaRight - boxX : columnWidth
    readonly property int boxBottom: portrait ? areaTop + pictureHeight : listBottom
    // The box's inside, across: where its lines start, and their width.
    readonly property int infoX: boxX + infoPadX
    readonly property int infoWidth: boxWidth - 2 * infoPadX
    // The box's lines, a scorePitch apart, as many as its height holds, in
    // this order: the play time, against its foot; the high scores' heading
    // with the first of them, scoreFirst under it; the next two; then the
    // game's maker, year, players and system (detailList), over the play
    // time. The help line says what the box has no line for.
    readonly property int scoresTop: infoTop + infoPadY
    readonly property int scoreFirst: 32
    readonly property int scorePitch: 29
    readonly property int playTimeTop: boxBottom - infoPadY - textLines
    readonly property int infoLines: Math.max(0, Math.floor((playTimeTop - 3 - textLines - scoresTop - scoreFirst)
                                                            / scorePitch) + 1)
    readonly property int scoreRows: orb ? 3 : Math.min(3, infoLines)
    readonly property int detailRows: Math.min(4, infoLines - scoreRows)

    // The filters with games (ArcadeBackend::filters), the one shown, and the
    // one wanted: Start Filter's, or the one ◄ ► came to, shown as soon as it
    // has games (while MAME is asked, only the lists have).
    property var filters: []
    property int filterIndex: 0
    property string wanted: moduleRoot.startFilter || "all"
    readonly property var filter: filters.length > 0 ? filters[Math.min(filterIndex, filters.length - 1)] : null
    readonly property string filterId: filter ? filter.id : ""
    // A list named after an engine plays its games in it. Kept as the screen
    // goes for a game's own (Details.qml, Play.qml), which are of its list.
    Binding {
        target: arcadeBackend
        property: "openList"
        value: arcadeScreen.filterId
        restoreMode: Binding.RestoreNone
    }
    readonly property int count: filter ? filter.count : 0
    // Online Games' last row, Join by Code (ArcadeBackend::codeRow()), is in
    // its count: what is said of its rooms goes by the rest (listed).
    readonly property bool codeRow: !!filter && !!filter.codeRow
    readonly property int listed: codeRow ? count - 1 : count
    // The game selected, by its place in the filter, and the page it is on.
    property int selected: 0
    readonly property int page: Math.floor(selected / perPage)
    readonly property int pages: Math.max(1, Math.ceil(count / perPage))
    // Counted up as what the filters hold changes, so the rows and the game
    // are read again.
    property int revision: 0
    // The place of the game in the wheel's top row, round from the list's
    // end to its start once the filter has a game for every row (else 0).
    property int wheelTop: 0
    // The games in the rows (gamesInRows()), and the row of the game
    // selected.
    readonly property var rows: (revision, gamesInRows())
    readonly property int selectedRow: wheel ? (count > 0 ? (selected - wheelTop + count) % count : 0)
                                             : selected - page * perPage
    readonly property var current: rows[selectedRow] ? rows[selectedRow].game : null
    // The wheel turned so the game selected is in that row.
    function placeWheel(row) {
        wheelTop = count >= perPage ? ((selected - row) % count + count) % count : 0
    }
    // Its rows changed (Screen Adjustment): the game keeps its row, the last
    // if there are fewer now. The style and the bars are read as the module
    // opens, before this screen is made.
    onPerPageChanged: if (wheel) placeWheel(Math.min(selectedRow, perPage - 1))
    // A { place, game } for each row, null for one with none: the page's; or
    // the wheel's, from its top row on.
    function gamesInRows() {
        var shown = []
        for (var r = 0; r < perPage; ++r)
            shown.push(null)
        if (!arcadeBackend || filterId === "" || count === 0)
            return shown
        // n games from place from on, in the rows from row down.
        var fill = function(row, from, n) {
            var games = n > 0 ? arcadeBackend.filterGames(filterId, from, n) : []
            for (var i = 0; i < games.length; ++i)
                shown[row + i] = { place: from + i, game: games[i] }
        }
        if (!wheel) {
            fill(0, page * perPage, perPage)
            return shown
        }
        // Round from the list's end to its start; fewer games than rows
        // from the top row down.
        if (count >= perPage) {
            var start = (wheelTop % count + count) % count
            var head = Math.min(perPage, count - start)
            fill(0, start, head)
            fill(head, 0, perPage - head)
        } else {
            fill(0, 0, count)
        }
        return shown
    }
    readonly property string currentSet: current && current.set ? current.set : ""
    // A game of the folder: not Search's own row, nor a room of the lobby of
    // a game not there.
    readonly property bool isGame: !!current && !current.unknown && currentSet !== ""
    // Search's own row, where its words are typed.
    readonly property bool onSearch: !!current && !!current.search
    // A room of RetroArch's whole lobby (the RetroArch Lobby filter's), as
    // lobby() has it. A room of any filter of rooms (Online Games', LAN
    // Games' or RetroArch Lobby's: onRoom), and what is said of it, for the
    // box (roomInfo): the lobby's room, or the row's info, what the lobby or
    // the host on the local network says of it (ArcadeBackend::rooms(),
    // lanRooms()); and which kind it is, for its lines. And the lobby as
    // read while a filter of rooms is shown: its state, why it couldn't be
    // read, and our own versions its rooms, and the local network's, are
    // matched against. A recomp engine's room, a match of its lobby's or a
    // game another OSD/OS announces (recompRoom: its info), is its own
    // kind, "recomp", online or on the local network. Online Games' Join by
    // Code (onCode) is a row of rooms too, of the kind "code": its box says
    // what it joins, how, and in which engines.
    readonly property var lobbyRoom: current && current.lobby ? current.lobby : null
    readonly property bool onRoom: !!current && current.room !== undefined
    readonly property bool onCode: !!current && !!current.joinCode
    readonly property var roomInfo: !current ? null : current.lobby ? current.lobby : current.info ? current.info : null
    readonly property var recompRoom: onRoom && roomInfo && roomInfo.kind === "recomp" ? roomInfo : null
    readonly property string roomKind: onCode ? "code" : lobbyRoom ? "lobby" : recompRoom ? "recomp"
                                       : current && current.lan ? "lan" : "online"
    readonly property bool roomFilter: filterId === "online" || filterId === "lan" || filterId === "lobby"
    readonly property var lobbyInfo: (revision, roomFilter && arcadeBackend ? arcadeBackend.lobby() : ({}))
    // What a filter says while it lists nothing (ArcadeBackend::filterStatus()):
    // LAN Games and Online Games while no one hosts a game (Online Games'
    // Join by Code apart), Favorites and Recently Played with no game on
    // them yet; RetroArch Lobby has the lobby's own state for it (lobbyInfo).
    readonly property var emptyInfo: (revision, filterId !== "" && listed === 0 && arcadeBackend
                                      ? arcadeBackend.filterStatus(filterId) : ({}))
    // Counted up as a game's pictures come in (RetroAchievements'), so its
    // details are read again.
    property int picturesRevision: 0
    readonly property var details: (revision, picturesRevision, arcadeBackend ? arcadeBackend.openList : "",
                                                                arcadeBackend && currentSet !== ""
                                                                ? arcadeBackend.gameDetails(currentSet) : ({}))
    // The game's pictures (gameDetails()'s, ArcadePictures::picturesOf), one
    // after another every few seconds while it has more than one, from the
    // first as it is chosen, but while a game plays; RetroAchievements'
    // downloaded as it is shown, with a Web API key (wantPictures()). None on
    // a room, where the box has the frame's room: none is shown, so none is
    // asked for.
    readonly property var pictures: isGame && !onRoom && filterId !== "search" && details.pictures ? details.pictures : []
    property int pictureIndex: 0
    onCurrentSetChanged: {
        pictureIndex = 0
        if (pictureTurn.running)
            pictureTurn.restart()
    }
    onDetailsChanged: {
        if (isGame && !onRoom && arcadeBackend)
            arcadeBackend.wantPictures(currentSet)
    }
    Timer {
        id: pictureTurn
        interval: 4000
        repeat: true
        // Not behind a game's screen nor under the screen saver: each turn
        // read a picture from the card for no one.
        running: arcadeScreen.pictures.length > 1 && arcadeScreen.visible && !moduleRoot.away
        onTriggered: arcadeScreen.pictureIndex = (arcadeScreen.pictureIndex + 1) % arcadeScreen.pictures.length
    }
    // Its achievements on RetroAchievements, counted, with a Web API key
    // (the box's first line while it has some): read again once
    // RetroAchievements has answered, and after the game has been played.
    property int achievementsRevision: 0
    readonly property var achievementCount: (revision, achievementsRevision,
                                             gameBox && arcadeBackend ? arcadeBackend.achievementCount(currentSet) : ({}))
    // Where the credits are shown: on a game played here, in MAME or
    // FinalBurn Neo, not where the coins go in in the game alone (a recomp
    // engine's program, or a RetroArch OSD/OS can't put them in: ownCoins),
    // on a room (a game over the network takes none) nor over Search's keys.
    // COIN buys one there, but on Free Play.
    readonly property bool showsCredits: isGame && !onRoom && filterId !== "search" && !details.ownCoins
    readonly property bool buysCredits: showsCredits && !moduleRoot.freePlay
    readonly property string creditLine: moduleRoot.freePlay ? "Free Play" : "Credit " + moduleRoot.credits
    // The column's ground, the scheme's background as solid as Settings →
    // Arcade → Info Background says (Root.qml's infoBackground), over Settings'
    // Background Effect. Main.qml names its colours; a color property reads
    // the name as the colour.
    readonly property color surface: root.surfaceColor
    readonly property color ground: Qt.rgba(surface.r, surface.g, surface.b, moduleRoot.infoBackground / 100)
    // The frame round the picture and the box, as wide as Settings → Arcade
    // → Border has it (Root.qml's border): a line, or none.
    readonly property int frame: moduleRoot.border ? root.px : 0
    // The game's high scores, read again once the High Scores module has
    // read MAME's files (a game just played), or for a game FinalBurn Neo
    // plays with Online High Scores on and a Web API key kept, its
    // RetroAchievements leaderboard's, once it has been read (board: its
    // state, "off" for any other game). This machine's own table for a game
    // RetroAchievements has no leaderboard of, and while a leaderboard is
    // read or can't be: the box is never empty for want of a leaderboard
    // while the machine has scores of its own.
    property int scoresRevision: 0
    readonly property var board: (scoresRevision, arcadeBackend && gameBox
                                                  ? arcadeBackend.leaderboard(currentSet) : ({ state: "off" }))
    readonly property bool onlineScores: board.state === "ready"
    readonly property var localScores: (scoresRevision, scoresBackend && gameBox
                                                        ? scoresBackend.topEntries(currentSet, scoreRows) : [])
    readonly property var scores: onlineScores ? (board.entries || []) : localScores

    // Screen Adjustment: whether ▲ ▼ ◄ ► move the sides in rather than out;
    // how far a press moves one, up to the screen's edge; and the least room
    // the list and the column need.
    readonly property bool adjusting: !!navParams.adjust
    property bool shrinking: false
    readonly property int adjustStep: 6
    readonly property int minAreaWidth: portrait ? 480 : 600
    readonly property int minAreaHeight: portrait ? 640 : 420

    // A saved adjustment as adjustSide() could have made it, whatever
    // config.json says: no side out past the screen's edge, and a pair of
    // sides that leaves less than the least room back where the design has
    // them.
    function withinLimits(saved) {
        var sides = { top: Math.min(baseTop, saved.top), bottom: Math.min(designH - baseBottom, saved.bottom),
                      left: Math.min(baseLeft, saved.left), right: Math.min(designW - baseRight, saved.right) }
        if (baseRight + sides.right - (baseLeft - sides.left) < minAreaWidth)
            sides.left = sides.right = 0
        if (baseBottom + sides.bottom - (baseTop - sides.top) < minAreaHeight)
            sides.top = sides.bottom = 0
        return sides
    }

    // One side of the area ("top", "bottom", "left" or "right") a step out,
    // or in while shrinking, as far as the screen's edge and the least room
    // allow.
    function adjustSide(side) {
        var across = side === "left" || side === "right"
        var room = side === "left" ? areaLeft : side === "top" ? areaTop
                 : side === "right" ? designW - areaRight : designH - areaBottom
        var spare = across ? areaWidth - minAreaWidth : areaBottom - areaTop - minAreaHeight
        var by = shrinking ? -Math.min(adjustStep, Math.max(0, spare)) : Math.min(adjustStep, Math.max(0, room))
        if (by === 0)
            return
        var moved = Object.assign({}, adjustment)
        moved[side] += by
        moduleRoot.screenAdjustment = moved
        saveAdjustment.restart()
    }
    function resetAdjustment() {
        moduleRoot.screenAdjustment = { top: 0, bottom: 0, left: 0, right: 0 }
        saveAdjustment.restart()
    }
    // Saved a moment after the last move rather than at every step of a held
    // key, and as the screen leaves.
    function keepAdjustment() {
        saveAdjustment.stop()
        appCore.save_setting(moduleRoot.moduleId, "screen_adjustment", moduleRoot.screenAdjustment)
    }
    Timer {
        id: saveAdjustment
        interval: 500
        onTriggered: arcadeScreen.keepAdjustment()
    }
    Component.onDestruction: {
        if (saveAdjustment.running && appCore)
            keepAdjustment()
    }

    function indexOfFilter(id) {
        for (var i = 0; i < filters.length; ++i) {
            if (filters[i].id === id)
                return i
        }
        return -1
    }

    // The filters read again, the wanted one shown if it has games, and the
    // game kept where it is in it, or landOn. A filter shown in the wanted
    // one's place while that one has no games yet (the folder read, MAME
    // asked) hands its game on only once ▲ ▼ have moved in it (browsed):
    // else the wanted one opens as the screen would have, on its first game,
    // at the top of the list.
    property bool browsed: false
    function reload(landOn) {
        if (!arcadeBackend)
            return
        var standIn = filterId !== "" && filterId !== wanted && !browsed
        // The row kept: the one the cursor is on, else landOn's game. A game
        // by its set; a room by its id too, as its game may be hosted twice,
        // or be none of the folder's (RetroArch Lobby's); Search's own row by
        // its place.
        var fromCurrent = !landOn && !!current && !standIn
        var from = landOn ? { set: landOn } : fromCurrent ? current : {}
        var keep = from.set || ""
        var keepRoom = from.room !== undefined ? from.room : -1
        // Where it is: its filter, and its row on the wheel.
        var keptFilter = filterId
        var keptRow = selectedRow
        reloading = true
        filters = arcadeBackend.filters()
        var at = indexOfFilter(wanted)
        filterIndex = Math.max(0, at)
        reloading = false
        // One with no games once MAME has answered gives way to the one
        // shown, which a favourite added later doesn't take the list from;
        // not one whose games are still to come (RetroAchievements' list).
        if (at < 0 && !scanning && filterId !== "" && !arcadeBackend.filterPending(wanted))
            wanted = filterId
        var place = filterId !== "" && (keep !== "" || keepRoom >= 0)
                    ? arcadeBackend.filterIndex(filterId, keep, keepRoom) : -1
        // In another filter than the one it was in (the wanted one's games
        // come at last, the one shown gone), the cursor's old place is some
        // other game's: a filter that hasn't the game kept opens on its
        // first. In its own, the cursor stays where the game was.
        var moved = filterId !== keptFilter
        selected = place >= 0 ? place : (standIn || moved ? 0 : Math.max(0, Math.min(selected, count - 1)))
        // On the wheel, the game kept keeps its row while its filter is the
        // one shown still; a game landed on, or one kept as its filter went,
        // comes to the middle row, and the screen opened afresh has the first
        // game in the top row, as a filter ◄ ► came to does, and one shown
        // without the game kept.
        var row = fromCurrent ? (!moved ? keptRow : place >= 0 ? middleRow : 0)
                : landOn ? middleRow : 0
        placeWheel(Math.min(row, perPage - 1))
        revision++
    }

    function move(delta) {
        if (count === 0)
            return
        browsed = true
        // The wheel turns a row as the game chosen would leave its rows,
        // round from the list's end to its start, before the game changes,
        // so it is never out of them.
        var row = selectedRow + delta
        if (wheel && count >= perPage && (row < 0 || row >= perPage))
            wheelTop = (wheelTop + delta + count) % count
        selected = (selected + delta + count) % count
        if (orb)
            orbLook.item.nudge(0, delta)
    }

    // The row under the mouse becomes the game chosen (Main.qml's
    // followPointer(); x, y in the screen's coordinates), while the list has
    // the keys: not under the options or a setting chosen over them, on
    // Search's keys or while the screen is adjusted. On the wheel the game
    // comes to that row,
    // the wheel still, as ▲ ▼ bring one; its rows move a little as the game
    // chosen changes (wheelLayout()), so only the middle half of a row
    // counts there, where the pointer stays in the row it chose.
    function hoverAt(x, y) {
        if (typing || adjusting || options.up || launching)
            return
        noteActivity()
        // The look's row there (rowAt()): the Orb look's bars, where the
        // camera sees them, or the screen's own rows.
        var look = orb ? orbLook.item : classicLook.item
        var hit = look ? rows[look.rowAt(x, y)] : null
        if (hit && hit.place !== selected) {
            browsed = true
            selected = hit.place
        }
    }

    // ◄ ►: the next filter, on its first game, at the top of the list (on
    // the wheel, in its top row); Search on its own row.
    function cycle(delta) {
        if (filters.length < 2)
            return
        filterIndex = (filterIndex + delta + filters.length) % filters.length
        wanted = filterId
        selected = 0
        placeWheel(0)
        if (orb)
            orbLook.item.nudge(delta, 0)
    }

    // A game played, or with online, a room of the lobby joined ({ room,
    // host }, locked: true for one whose password Root.qml asks for first)
    // or one hosted ({ hosting: true }), of the local network with lan: true
    // too. In the Orb look once the camera has gone into the orb, but at
    // once at startup.
    function play(set, name, online, atOnce) {
        var params = { game: set, title: name }
        if (online)
            params.online = online
        var go = function() { arcadeScreen.navigateTo("Play.qml", params, {}) }
        if (orb && !atOnce)
            orbLook.item.launch(go)
        else
            go()
    }
    function playCurrent() {
        // Nothing to play: select downloads MAME where it is what is
        // missing and the system can.
        if (filters.length === 0) {
            if (moduleRoot.canDownloadMame && !moduleRoot.downloadingMame)
                arcadeBackend.downloadMame()
            return
        }
        if (onSearch)
            enterKeys("")
        else if (onCode)
            openCode()
        else if (current && current.get)
            openGet()
        else if ((lobbyRoom && !lobbyRoom.joinable) || (recompRoom && !recompRoom.joinable))
            openRoom()
        else if (recompRoom)
            play(currentSet, Rooms.untagged(current.name), { room: current.room, host: current.host, lan: !!current.lan,
                                                             engine: recompRoom.engine, watch: Rooms.watched(recompRoom) })
        else if (current && current.room !== undefined)
            play(currentSet, Rooms.untagged(current.name), { room: current.room, host: current.host, lan: !!current.lan,
                                                             locked: lobbyRoom ? Rooms.locked(lobbyRoom) : !!current.password })
        else if (isGame)
            play(currentSet, details.name || current.name)
    }

    // Select held: a game's options; on a room of the lobby, or a recomp
    // engine's, its page; on Search's own row, its keys; on Join by Code,
    // the code's.
    function holdCurrent() {
        if (onCode)
            openCode()
        else if (lobbyRoom || recompRoom)
            openRoom()
        else if (onSearch)
            enterKeys("")
        else if (isGame && current.room === undefined)
            options.offer({ name: details.name || current.name, path: "game:" + currentSet, isFolder: false })
    }
    // A room of the lobby's page, everything the lobby says of it; a recomp
    // engine's, everything said of it (RecompRoom.qml).
    function openRoom() {
        if (recompRoom)
            navigateTo("RecompRoom.qml", { room: current.room, lan: !!current.lan }, {})
        else
            navigateTo("Lobby.qml", { room: current.room }, {})
    }
    // A LAN game's download, over the list (LanGet.qml): one that isn't in
    // the folder and its host sends, or whose engine isn't here.
    function openGet() {
        navigateTo("LanGet.qml", { room: current.room }, {})
    }
    // Join by Code's keys, over the list (JoinCode.qml).
    function openCode() {
        navigateTo("JoinCode.qml", {}, {})
    }

    // Search's keys, in the picture's frame while Search is shown: as each
    // letter goes in, the list is what the words find (searchFor()), its own
    // row showing them. Whether the keys have the keys.
    readonly property bool typing: searchKeys.activeFocus
    // Onto the keys: from the list's side, at their left end; typed on a
    // keyboard, with what was typed.
    function enterKeys(typed) {
        if (filterId !== "search")
            return
        searchKeys.moveTo(searchKeys.row, 0)
        searchKeys.forceActiveFocus()
        if (typed !== "")
            searchKeys.typeIn(typed)
    }
    // Back to the list, the keys' box gone: on OK, down to the first game
    // found.
    function leaveKeys(toFound) {
        searchKeys.focus = false
        arcadeScreen.forceActiveFocus()
        if (toFound && count > 1) {
            selected = 1
            placeWheel(Math.min(1, perPage - 1))
        }
    }
    // The games the words find: Search's rows counted again, the cursor on
    // its own row and, on the wheel, that row at the top.
    function searchFor(words) {
        var at = indexOfFilter("search")
        if (!arcadeBackend || at < 0)
            return
        var found = arcadeBackend.setSearch(words)
        var list = filters.slice()
        list[at] = Object.assign({}, list[at], { count: found })
        filters = list
        selected = 0
        placeWheel(0)
        revision++
    }
    // ◄ ► past the keys' ends: round the filters, as from the list.
    function keysPastEnd(direction) {
        leaveKeys(false)
        cycle(direction)
    }
    // Leaving Search any other way, its keys hand the screen its keys back.
    // The filters being read again: the one shown isn't left for the moment
    // between the new list and its place in it.
    property bool reloading: false
    onFilterIdChanged: if (!reloading && filterId !== "search" && typing) leaveKeys(false)
    function openDetails(set, title) {
        navigateTo("Details.qml", { game: set, title: title }, {})
    }

    // Whether the rooms are worth asking for again: the screen is shown, no
    // game is playing over it, and the screen saver isn't up (a cabinet left
    // on this screen asked the network every five seconds for as long as it
    // stood there, and the lobby every twenty on its filters).
    readonly property bool roomsShown: arcadeScreen.visible && !!arcadeBackend && !moduleRoot.away

    // The lobby read as its rooms become the filter shown, those of the
    // folder's games or all of them, and again while they are: not up to
    // 20 s old as they come up, nor after a game.
    Timer {
        objectName: "lobbyRefresh"
        interval: 20000
        repeat: true
        triggeredOnStart: true
        running: (arcadeScreen.filterId === "online" || arcadeScreen.filterId === "lobby") && arcadeScreen.roomsShown
        onTriggered: arcadeBackend.refreshRooms()
    }
    // The local network asked as the screen comes up, and again while it is
    // up, so that LAN Games comes as soon as someone there hosts a game, and
    // goes once they have stopped (with LAN Play off, the backend asks
    // nothing).
    Timer {
        objectName: "lanRefresh"
        interval: 5000
        repeat: true
        triggeredOnStart: true
        running: arcadeScreen.roomsShown
        onTriggered: arcadeBackend.refreshLanRooms()
    }

    // Attract Mode (Root.qml's attractMode): left alone for Attract After
    // with the keys, on a filter of games, the screen goes through them on
    // its own, the next or one at random every few seconds. The first key
    // ends it and does nothing else, but for a coin; a game moved to stays.
    // It holds the screen saver off from the moment it can begin
    // (attractable), not only while it goes on: the saver takes the keys,
    // which this wants here, so with a time shorter than Attract After it
    // came up first, and the wait began again from nothing as it woke.
    property bool attracting: false
    readonly property bool attractable: moduleRoot.attractMode !== "Off" && activeFocus && !covered && !typing
                                        && !adjusting && !launching && !roomFilter && filterId !== "search"
                                        && count > 1 && !moduleRoot.playing
    onAttractableChanged: if (!attractable) attracting = false
    Timer {
        objectName: "attractHold"
        interval: 10000
        repeat: true
        triggeredOnStart: true
        running: arcadeScreen.attractable
        onTriggered: if (idleTracker) idleTracker.resetActivity()
    }
    Timer {
        id: attractIdle
        objectName: "attractIdle"
        interval: moduleRoot.attractAfter * 1000
        running: arcadeScreen.attractable && !arcadeScreen.attracting
        onTriggered: if (arcadeScreen.attractable) arcadeScreen.attracting = true
    }
    Timer {
        objectName: "attractStep"
        interval: 6000
        repeat: true
        triggeredOnStart: true
        running: arcadeScreen.attracting
        onTriggered: arcadeScreen.attractNext()
    }
    // The next game, round from the last to the first, or one at random.
    function attractNext() {
        if (count < 2)
            return
        if (moduleRoot.attractMode !== "Random") {
            move(1)
            return
        }
        var place = Math.floor(Math.random() * (count - 1))
        browsed = true
        selected = place >= selected ? place + 1 : place
        if (wheel)
            placeWheel(middleRow)
        if (orb)
            orbLook.item.nudge(0, 1)
    }
    // Something done on the screen: no attract mode till it is left alone
    // again. True when it was going on.
    function noteActivity() {
        // Only a wait already going: the timer goes by its binding.
        if (attractIdle.running)
            attractIdle.restart()
        if (!attracting)
            return false
        attracting = false
        return true
    }

    // Select plays the game as it is let go, and opens its options once held
    // this long (while the screen is adjusted, switches between moving the
    // sides out and in, and held puts them back). Only a press this screen
    // saw counts, while the timer runs: one let go after the options or a
    // game took it doesn't.
    Timer {
        id: holdTimer
        interval: 800
        onTriggered: arcadeScreen.adjusting ? arcadeScreen.resetAdjustment() : arcadeScreen.holdCurrent()
    }

    // The startup favourite, played as if chosen in Favorites, as the view
    // opens. Waits here while the folder is read (ArcadeBackend reads it as
    // the module opens), and until the recomp engines have said whether one
    // of them plays it, which its engine and how to come back from it go by:
    // for them a few seconds at most.
    property var startupEntry: null
    Timer {
        id: startupLimit
        objectName: "startupLimit"
        interval: 5000
        onTriggered: arcadeScreen.playWaiting(true)
    }
    function playWaiting(late) {
        var entry = startupEntry
        if (!entry || arcadeBackend.reading)
            return
        startupEntry = null
        playAtStartup(entry, late)
    }
    function playAtStartup(entry, late) {
        var path = String(entry.path || "")
        if (path.indexOf("game:") !== 0)
            return
        var set = path.substring(5)
        if (arcadeBackend.reading || (!late && arcadeBackend.recompAwaited(set))) {
            startupEntry = entry
            if (!arcadeBackend.reading)
                startupLimit.start()
            return
        }
        startupLimit.stop()
        var game = arcadeBackend.gameDetails(set)
        if (!game.set || game.unknown)
            return
        // There as it plays, for a game played from the screen itself.
        wanted = "favorites"
        reload(set)
        play(set, game.name, undefined, true)
    }

    Component.onCompleted: {
        // The high scores kept, read before the first game's are asked for.
        if (scoresBackend)
            scoresBackend.refresh()
        // Search looks for nothing yet.
        if (arcadeBackend)
            arcadeBackend.setSearch("")
        searchKeys.text = arcadeBackend ? arcadeBackend.search() : ""
        reload()
        if (navParams.startupPlay)
            Qt.callLater(playAtStartup, navParams.startupPlay)
    }

    Connections {
        target: arcadeBackend
        function onGamesChanged() { arcadeScreen.reload() }
        function onReadingChanged() { arcadeScreen.playWaiting(false) }
        function onRecompChanged() { arcadeScreen.playWaiting(false) }
        // A game played from the screen itself (Start Info Screen off): its
        // play time, Recently Played, a snapshot taken in it and its high
        // scores, as the screen opening again would read them.
        function onFinished() {
            if (arcadeScreen.scoresBackend)
                arcadeScreen.scoresBackend.refresh()
            arcadeScreen.reload()
        }
    }
    Connections {
        target: arcadeScreen.scoresBackend
        ignoreUnknownSignals: true
        function onReadingChanged() {
            if (!arcadeScreen.scoresBackend.reading)
                arcadeScreen.scoresRevision++
        }
    }
    Connections {
        target: arcadeBackend
        ignoreUnknownSignals: true
        function onLeaderboardReady(set) {
            if (set === arcadeScreen.currentSet)
                arcadeScreen.scoresRevision++
        }
        function onGameAchievementsReady(set) {
            if (set === arcadeScreen.currentSet)
                arcadeScreen.achievementsRevision++
        }
        // Named after the game or its parent: read again either way.
        function onPicturesChanged() { arcadeScreen.picturesRevision++ }
        // Our versions the rooms are matched against, and what the lobby's
        // read says: the rows and the box read again, on any filter of
        // rooms, the cursor on the room it was on (reload(), while the rows
        // have it where it was, before a read that changed the rooms reloads
        // the filters again with gamesChanged()).
        function onRoomsChanged() {
            if (arcadeScreen.roomFilter)
                arcadeScreen.reload()
        }
    }

    Keys.onPressed: function(event) {
        // The attract mode's end, the key spent on it but a coin.
        if (noteActivity() && event.key !== Qt.Key_5) {
            event.accepted = true
            return
        }
        // Keys the options leave go no further.
        if (options.menuUp)
            return
        // A held select is select alone.
        if (!event.isAutoRepeat && event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter)
            holdTimer.stop()
        if (adjusting) {
            adjustKey(event)
            return
        }
        // COIN (5) and START (1) first, as a cabinet's buttons come as those
        // keys: on Search a keyboard's letters go onto the keys, its digits
        // through the on-screen ones.
        if (event.key === Qt.Key_5) {
            // COIN, a credit to put in as the game starts.
            if (!event.isAutoRepeat && arcadeScreen.buysCredits)
                moduleRoot.addCredit()
        } else if (launching) {
            // A game starting in the Orb look: but for a coin, which goes in
            // with it, no key counts.
        } else if (event.key === Qt.Key_Space || event.key === Qt.Key_1) {
            if (!event.isAutoRepeat)
                playCurrent()
        } else if (filterId === "search" && event.text.length === 1 && event.text > " ") {
            // Typed on a keyboard on Search: onto the keys, with it.
            enterKeys(event.text)
        } else if (event.key === Qt.Key_Up) {
            move(-1)
        } else if (event.key === Qt.Key_Down) {
            move(1)
        } else if (event.key === Qt.Key_Left) {
            cycle(-1)
        } else if (event.key === Qt.Key_Right) {
            // On Search, its keys lie to the right.
            if (filterId === "search")
                enterKeys("")
            else
                cycle(1)
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            if (!event.isAutoRepeat)
                holdTimer.restart()
        } else if (root.isBack(event)) {
            if (!event.isAutoRepeat)
                arcadeScreen.goBack()
        } else {
            return
        }
        event.accepted = true
    }

    Keys.onReleased: function(event) {
        if ((event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter) || event.isAutoRepeat)
            return
        event.accepted = true
        if (launching)
            return
        if (!holdTimer.running)
            return
        holdTimer.stop()
        if (adjusting)
            shrinking = !shrinking
        else
            playCurrent()
    }

    // Screen Adjustment's keys: ▲ ▼ ◄ ► move their side, select switches
    // between out and in (held, back as the design has it), and back keeps
    // the area and leaves.
    function adjustKey(event) {
        if (event.key === Qt.Key_Up) {
            adjustSide("top")
        } else if (event.key === Qt.Key_Down) {
            adjustSide("bottom")
        } else if (event.key === Qt.Key_Left) {
            adjustSide("left")
        } else if (event.key === Qt.Key_Right) {
            adjustSide("right")
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            if (!event.isAutoRepeat)
                holdTimer.restart()
        } else if (root.isBack(event)) {
            if (!event.isAutoRepeat) {
                keepAdjustment()
                arcadeScreen.goBack()
            }
        } else {
            return
        }
        event.accepted = true
    }

    // The screen's own look (ClassicLook.qml): the bar, the rows, the
    // picture's frame, the box and the line in the list's place, made only
    // while the Orb look isn't up. Before the Orb look's Loader, which then
    // loads first: with the Orb look up from the start, this one is never
    // made only to be dropped.
    Loader {
        id: classicLook
        anchors.fill: parent
        active: !arcadeScreen.orb
        source: "ClassicLook.qml"
    }

    // The Orb look, under the help line, Search's keys and the dialogs.
    Loader {
        id: orbLook
        anchors.fill: parent
        active: arcadeScreen.orbWanted
        source: "OrbLook.qml"
        onStatusChanged: if (status === Loader.Error) console.warn("[Arcade] the Orb look needs Qt Quick 3D: the Arcade screen's own is drawn")
    }

    // ---
    // The list
    // ---

    // The bar's right end: the page of so many; on the wheel, the game of so
    // many; on Search, how many games its words find, as they are typed.
    readonly property string barRight: adjusting ? ""
                                       : filterId === "search" ? (count - 1) + " Found"
                                       : count === 0 ? ""
                                       : wheel ? (selected + 1) + "/" + count
                                       : (page + 1) + "/" + pages

    // ---
    // The column: the picture, and the box of the high scores, the game's
    // details and the play time; on a room, the box alone, of what is said
    // of the room
    // ---

    // Why a game has no picture: RetroAchievements' pictures come with the
    // account's Web API key alone (Settings → Arcade → RetroAchievements
    // Account); or that every game's are being looked for (Download
    // Pictures), and how far that has got. "" for neither.
    readonly property string pictureNote: {
        if (!arcadeBackend)
            return ""
        var progress = arcadeBackend.picturesProgress || {}
        if (!!progress.active && !progress.again && progress.total > 0)
            return "Downloading " + Math.min(progress.done, progress.total) + "/" + progress.total
        return arcadeBackend.achievementsKeyRefused ? "Web API Key Refused"
             : !arcadeBackend.achievementsKey ? "No Web API Key" : ""
    }

    // The box is a game's (gameBox): its high scores, what it is and its
    // play time; not a room's, whose box says what is said of the room
    // (and whose scores aren't asked for).
    readonly property bool gameBox: isGame && !onRoom

    // What the game is, a line each in the box as it has room, over the play
    // time; the rest for the help line. In the order the box takes them:
    // value is the box's ("?" for what MAME doesn't say), told the help
    // line's. First, while RetroAchievements has some of the game (or is
    // being asked), its achievements: those earned of all (7/100), or all
    // with no account to say.
    readonly property var detailList: {
        var d = details
        var players = d.players > 0 ? d.players : 0
        var list = []
        var a = achievementCount
        if (a.state === "loading")
            list.push({ label: "Achievements", value: "…", told: "" })
        else if (a.state === "ready") {
            var count = a.progress ? a.earned + "/" + a.total : String(a.total)
            list.push({ label: "Achievements", value: count,
                        told: count + (a.total === 1 ? " Achievement" : " Achievements") })
        }
        return list.concat([{ label: "Maker", value: d.maker || "?", told: d.maker || "" },
                            { label: "Year", value: d.year || "?", told: d.year || "" },
                            { label: "Players", value: players > 0 ? String(players) : "?",
                              told: moduleRoot.players(players) },
                            { label: "System", value: d.system || "?", told: d.system || "" }])
    }

    // A room in the box, from its top: what the lobby, or its host on the
    // local network, says of it (Rooms.roomLines(): its game and file, its
    // core and RetroArch against yours, who hosts it and where, how it is
    // reached and so on), a line each, as many as the box has room for; the
    // help line has the rest.
    readonly property int roomRows: Math.max(0, Math.floor((playTimeTop - roomTop) / scorePitch) + 1)
    readonly property var roomLines: roomInfo ? Rooms.roomLines(roomInfo, lobbyInfo, roomKind) : []

    // The Orb look's panel under the orb, its lines { label, value, heading }:
    // the high scores' heading and three of them (or why there are none),
    // who made the game and when, how many play it and how long it has been
    // played; on a room, what is said of it, as far as there is room. The
    // help line says the rest.
    readonly property var orbShown: ["Maker", "Year", "Players"]
    readonly property var orbLines: {
        if (!orb)
            return []
        if (onRoom)
            return roomLines.filter(function(line) { return !line.minor }).slice(0, 6).map(function(line) {
                return { label: line.label || "", value: line.value || "", heading: false }
            })
        if (!gameBox)
            return []
        var lines = [{ label: onlineScores ? "RA Hi-Score" : "Hi-Score", value: "", heading: true }]
        if (scores.length === 0)
            lines.push({ label: board.state === "loading" ? "Reading…"
                                : board.state === "failed" ? "Not Reachable" : "No Scores Yet", value: "", heading: false })
        for (var i = 0; i < Math.min(3, scores.length); ++i)
            lines.push({ label: scores[i].rank + "  " + scores[i].score, value: scores[i].name, heading: false })
        while (lines.length < 4)
            lines.push({ label: "", value: "", heading: false })
        var d = details
        lines.push({ label: d.maker || "?", value: d.year || "?", heading: true })
        lines.push({ label: moduleRoot.players(d.players > 0 ? d.players : 0) || "? Players",
                     value: moduleRoot.playTime(d.playTime), heading: true })
        return lines
    }

    // What the game is, for the help line: its full name as MAME has it,
    // then those of its details the box has no line for, every one on a
    // room, whose box says what is said of the room instead; a room of the
    // local network's who hosts it and its versions against ours first,
    // after the warning of this machine's link to the host where there is
    // one (2.4 GHz Wi-Fi with Bluetooth pads, lanLinkWarning()), and that
    // its password is typed as it is joined, where it has one. A
    // room of the lobby's, RetroArch Lobby's or Online Games', what the
    // lobby says of it (Rooms.about()); Search's, what to do there; the
    // lobby's why it couldn't be read, and LAN Games' why it has no game.
    readonly property string about: onCode
        ? [Rooms.about(roomInfo, lobbyInfo), listed === 0 ? emptyInfo.detail || "" : ""].filter(Boolean).join("\n")
        : recompRoom && current.lan
        ? [arcadeBackend ? arcadeBackend.lanLinkWarning(current.room) : "", Rooms.about(recompRoom, lobbyInfo)]
            .filter(Boolean).join("\n")
        : roomInfo && roomKind !== "lan" ? Rooms.about(roomInfo, lobbyInfo)
        : onSearch ? (typing ? "The games found follow each letter typed: OK goes down to them, back to the list, and ◄ ► past the keys' ends go round the filters"
                             : "► or select to type what to look for: the games found follow each letter")
        : filterId === "lobby" && count === 0 ? lobbyInfo.problem || ""
        : listed === 0 && emptyInfo.detail ? emptyInfo.detail
        : (current && current.lan ? [arcadeBackend ? arcadeBackend.lanLinkWarning(current.room) : "",
                                     current.detail || "",
                                     current.get ? "Select to download it" : "",
                                     current.password ? "It has a password: select to type it and join" : ""]
                                    .filter(Boolean) : [])
          .concat([details.name || ""]).concat(boxLeaves().map(function(detail) {
              return detail.told
          })).join("\n")
    // What the help line says of the game, which the box has no line for:
    // every one on a room.
    function boxLeaves() {
        if (onRoom)
            return detailList
        if (orb)
            return detailList.filter(function(detail) { return orbShown.indexOf(detail.label) < 0 })
        return detailList.slice(detailRows)
    }

    // ---
    // Nothing to list
    // ---

    // No games: what stands in the way, and where the games go; while MAME is
    // asked, that it is.
    NoGames {
        visible: arcadeScreen.filters.length === 0
        anchors.verticalCenterOffset: arcadeScreen.portrait ? root.stageY : 0
        reading: arcadeScreen.scanning
    }

    // In the list's place: on RetroArch Lobby, that the lobby is being read,
    // can't be reached, or has no room; on any other filter with nothing on
    // it, what the backend says of it (emptyInfo: on LAN Games and Online
    // Games, that the network or the lobby is being asked, can't be, or has
    // no game of ours, or that FinalBurn Neo isn't installed, under its
    // Join by Code where it has one; on Favorites and Recently Played, that
    // no game is on them yet); under Search's own row, that its words find
    // no game.
    readonly property bool noneFound: filterId === "search" && count === 1
    readonly property string emptyLine: noneFound ? "No Game Found"
                                        : filterId === "lobby" && count === 0 ? Rooms.emptyLine(lobbyInfo)
                                        : listed === 0 && !!emptyInfo.name ? emptyInfo.name : ""
    // Its row: under Search's own, or Join by Code, else the first.
    readonly property int emptyRow: noneFound || (codeRow && listed === 0) ? 1 : 0

    // ---
    // Search's keys, in the picture's frame while Search is shown
    // ---

    // In the frame's padding, in the box's letters, or smaller where the
    // frame is too short for the line typed and the five rows of keys (a
    // key 1.4 letters high, OnScreenKeyboard's inline layout).
    // In the Orb look, over the orb, which gives way to them.
    readonly property int keysTop: orb ? Math.round(orbY(110)) : areaTop + infoPadY
    readonly property int keysHeight: orb ? Math.round(orbY(380) - orbY(110)) : pictureHeight - 2 * infoPadY
    readonly property int keysX: orb ? Math.round(orbX(140)) : columnX + infoPadX
    readonly property int keysWidth: orb ? Math.round(orbX(452) - orbX(140)) : columnWidth - 2 * infoPadX
    readonly property int keysFontSize: Math.min(textSize, Math.floor((keysHeight * v - 2 * root.px - 4) / 8.8))
    OnScreenKeyboard {
        id: searchKeys
        objectName: "searchKeys"
        inline: true
        allowEmpty: true
        visible: arcadeScreen.filterId === "search"
        x: Math.round(arcadeScreen.keysX * arcadeScreen.u)
        y: Math.round(arcadeScreen.keysTop * arcadeScreen.v)
        width: Math.round(arcadeScreen.keysWidth * arcadeScreen.u)
        height: Math.round(arcadeScreen.keysHeight * arcadeScreen.v)
        fontSize: arcadeScreen.keysFontSize
        onTextChanged: if (arcadeBackend && text !== arcadeBackend.search()) arcadeScreen.searchFor(text)
        onAccepted: arcadeScreen.leaveKeys(true)
        onCanceled: arcadeScreen.leaveKeys(false)
        onPastEnd: (direction) => arcadeScreen.keysPastEnd(direction)
    }

    // ---
    // The help line and the hint bar
    // ---

    // What the game is; why a set isn't a game. What stands in the way of
    // the list comes first. It makes room at its right for the status icons.
    HelpLine {
        id: helpBox
        visible: (arcadeScreen.adjusting || arcadeScreen.filters.length > 0) && !options.menuUp
        opacity: (shown ? 1 : 0) * (1 - arcadeScreen.orbGoing)
        width: Math.round(arcadeScreen.areaWidth * arcadeScreen.u) - (root.helpLine ? arcadeScreen.statusRoom : 0)
        text: arcadeScreen.adjusting ? "The frame's sides go to the screen's edges: ▲ ▼ ◄ ► move each, and the list holds as many games as fit"
              : arcadeScreen.problem !== "" ? moduleRoot.problemLine
              : arcadeScreen.scanning ? "Reading the games…"
              : arcadeScreen.details.unknown ? arcadeScreen.details.detail
              : arcadeScreen.about
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        // Over the hint bar's place, the area's foot.
        anchors.bottomMargin: arcadeScreen.height - Math.round((arcadeScreen.areaBottom - (root.hintBar ? arcadeScreen.hintBarHeight : 0))
                                                              * arcadeScreen.v)
        anchors.leftMargin: Math.round(arcadeScreen.areaLeft * arcadeScreen.u)
    }

    // What the hint bar says, as { key, word } pairs ("[ENTER]", "PLAY"),
    // which the Orb look lays out as its buttons: ▲ ▼ and ◄ ► go without
    // saying, the filter's bar showing ◄ ►, and START with select: the bar
    // has room for four, and with no help line, for the status icons at its
    // right end. COIN only where it buys a credit (buysCredits).
    readonly property var hintPairs: {
        var h = root.hints
        var back = function(word) { return { key: h.back, word: word } }
        var select = function(word) { return { key: h.select, word: word } }
        if (adjusting)
            return [back("DONE"), { key: h.arrows, word: shrinking ? "SHRINK" : "EXPAND" },
                    select(shrinking ? "EXPAND" : "SHRINK"), { key: "HOLD", word: "RESET" }]
        if (typing)
            return [back("DONE"), { key: h.arrows, word: "MOVE" }, select("TYPE")]
        // No BACK where it goes nowhere: the start module under Cabinet
        // Lock (Main.qml's leavingBarred).
        var leave = root.leavingBarred ? [] : [back("BACK")]
        if (filters.length === 0 || !current)
            return leave
        if (onSearch)
            return leave.concat([select("SEARCH")])
        if (onCode)
            return leave.concat([select("TYPE CODE")])
        if (lobbyRoom)
            return leave.concat(lobbyRoom.joinable ? [select("JOIN"), { key: "HOLD", word: "DETAILS" }]
                                                   : [select("DETAILS")])
        // A recomp engine's: joined, or watched under way, its page held.
        if (current.get)
            return leave.concat([select("DOWNLOAD")]).concat(recompRoom ? [{ key: "HOLD", word: "DETAILS" }] : [])
        if (recompRoom)
            return leave.concat(recompRoom.joinable
                                ? [select(Rooms.watched(recompRoom) ? "WATCH" : "JOIN"), { key: "HOLD", word: "DETAILS" }]
                                : [select("DETAILS")])
        if (current.room !== undefined)
            return leave.concat([select("JOIN")])
        if (current.unknown)
            return leave
        return leave.concat(buysCredits ? [{ key: h.coin, word: "COIN" }] : [])
                    .concat([select("PLAY"), { key: "HOLD", word: "OPTIONS" }])
    }
    HintBar {
        id: hintLine
        visible: !options.menuUp && !arcadeScreen.orb
        width: Math.round(arcadeScreen.areaWidth * arcadeScreen.u)
        rightPadding: root.sw * 0.0125 + (root.helpLine ? 0 : arcadeScreen.statusRoom) //8
        text: arcadeScreen.hintPairs.map(function(pair) { return pair.key + ":" + pair.word }).join(" ")
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        // On the area's foot (the screen's on a tall one, below the stage).
        anchors.bottomMargin: arcadeScreen.height - Math.round(arcadeScreen.areaBottom * arcadeScreen.v)
        anchors.leftMargin: Math.round(arcadeScreen.areaLeft * arcadeScreen.u)
    }

    // What is on (Settings → Look → Status Icons), at the screen's bottom right: at
    // the right of the help line, which makes room for them; with no help
    // line, at the hint bar's right end, in its letters' colour, while the
    // hint line still fits beside them (in the Orb look, at the right of its
    // keys, which make room); with neither, none.
    readonly property int statusRoom: statusRow.shown ? statusRow.width + Math.round(12 * u) : 0
    // The hint line at its smallest, which beside the icons must still fit.
    TextMetrics {
        id: hintProbe
        font.family: root.globalFont
        font.pixelSize: hintLine.smallest
        text: hintLine.text
    }
    StatusIcons {
        id: statusRow
        readonly property Item beside: root.helpLine ? helpBox : hintLine
        readonly property bool shown: root.statusIcons.length > 0
                                      && (root.helpLine || (root.hintBar && (arcadeScreen.orb
                                          || hintProbe.advanceWidth <= hintLine.width - hintLine.leftPadding
                                             - root.sw * 0.0125 - width - Math.round(12 * arcadeScreen.u))))
        visible: shown && (beside.visible || (beside === hintLine && arcadeScreen.orb && !options.menuUp))
        opacity: 1 - arcadeScreen.orbGoing
        color: root.helpLine || arcadeScreen.orb ? root.primaryColor : root.surfaceColor
        x: Math.round(arcadeScreen.areaRight * arcadeScreen.u) - width - (root.helpLine ? 0 : Math.round(root.sw * 0.0125))
        y: Math.round(beside.y + (beside.height - height) / 2)
    }

    // Screen Adjustment's frame, a little outside the area and inside the
    // screen, with an arrow beyond each side the way ▲ ▼ ◄ ► move it; none
    // beyond a side at the screen's edge, where there is no room.
    Item {
        id: adjustFrame
        readonly property int gap: 8
        visible: arcadeScreen.adjusting
        x: Math.round(Math.max(0, arcadeScreen.areaLeft - gap) * arcadeScreen.u)
        y: Math.round(Math.max(0, arcadeScreen.areaTop - gap) * arcadeScreen.v)
        width: Math.round(Math.min(arcadeScreen.designW, arcadeScreen.areaRight + gap) * arcadeScreen.u) - x
        height: Math.round(Math.min(arcadeScreen.designH, arcadeScreen.areaBottom + gap) * arcadeScreen.v) - y

        Rectangle {
            anchors.fill: parent
            color: "transparent"
            border.width: root.px
            border.color: root.primaryColor
            antialiasing: false
        }
        Repeater {
            model: [{ across: 0.5, down: 0, out: "▲", back: "▼" }, { across: 0.5, down: 1, out: "▼", back: "▲" },
                    { across: 0, down: 0.5, out: "◄", back: "►" }, { across: 1, down: 0.5, out: "►", back: "◄" }]
            Rectangle {
                required property var modelData
                width: mark.implicitWidth + 4 * root.px
                height: mark.implicitHeight
                visible: modelData.across === 0 ? adjustFrame.x >= width
                         : modelData.across === 1 ? adjustFrame.x + adjustFrame.width + width <= arcadeScreen.designW * arcadeScreen.u
                         : modelData.down === 0 ? adjustFrame.y >= height
                         : adjustFrame.y + adjustFrame.height + height <= arcadeScreen.designH * arcadeScreen.v
                x: modelData.across === 0.5 ? Math.round((adjustFrame.width - width) / 2)
                   : modelData.across === 0 ? -width : adjustFrame.width
                y: modelData.down === 0.5 ? Math.round((adjustFrame.height - height) / 2)
                   : modelData.down === 0 ? -height : adjustFrame.height
                color: root.surfaceColor
                antialiasing: false
                Text {
                    id: mark
                    textFormat: Text.PlainText
                    anchors.centerIn: parent
                    text: arcadeScreen.shrinking ? parent.modelData.back : parent.modelData.out
                    color: root.primaryColor
                    font.family: root.globalFont
                    font.pixelSize: arcadeScreen.textSize
                }
            }
        }
    }

    // On a tall screen the dialogs keep to the stage's band across its
    // middle: the ground over the rest of the screen while one is up, as
    // Main.qml's lies under the views, so that nothing of the screen shows
    // round it.
    OsdGround {
        visible: arcadeScreen.portrait && arcadeScreen.covered
        cover: false
        width: root.canvasW
        height: root.canvasH
        bandY: root.stageY
        wholeArea: Qt.rect(0, -root.stageY, root.canvasW, root.canvasH)
    }

    // A game's options, Play and Game Details first, for the game they were
    // opened for, whatever reload() does to the list under them.
    GameOptions {
        id: options
        // On the stage, which a tall screen's design is moved up from.
        y: arcadeScreen.portrait ? root.stageY : 0
        width: parent.width
        height: parent.height
        firstChoices: [{ label: "Play", action: "play", starts: true }, { label: "Game Details", action: "details", stays: true }]
        revision: arcadeScreen.revision
        onActivated: function(action) {
            if (action === "play")
                arcadeScreen.play(options.set, options.title)
            else if (action === "details")
                arcadeScreen.openDetails(options.set, options.title)
            else if (action === "host" || action === "hostLan")
                arcadeScreen.play(options.set, options.title, { hosting: true, lan: action === "hostLan" })
        }
        onChosen: arcadeScreen.revision++
        onFavoritesEdited: arcadeScreen.reload()
        onClosed: arcadeScreen.forceActiveFocus()
    }
}
