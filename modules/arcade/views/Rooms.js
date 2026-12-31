.pragma library

// What the RetroArch Lobby page (Lobby.qml), a recomp engine's room's page
// (RecompRoom.qml) and the Arcade screen's filters of rooms (RetroArch Lobby,
// Online Games and LAN Games) say of a room: a room as ArcadeBackend::lobby()
// has it (an Online Games row carries the same, as its info; a LAN Games
// row's info is what its host answered with, as lanRooms() has it, with its
// address and the game's file), with lobby its read (yourCore,
// yourRetroArch and their states); or a recomp engine's room, a match of its
// lobby's or a game another OSD/OS announces on the local network (kind
// "recomp": rooms()' and lanRooms()' info); or Online Games' last row, Join
// by Code (kind "code": ArcadeBackend::codeRow()'s info, its engines).

// How long ago a room was hosted: "5M Ago", "1H 20M Ago".
function ago(minutes) {
    return minutes >= 60 ? Math.floor(minutes / 60) + "H " + (minutes % 60) + "M Ago" : minutes + "M Ago"
}
function yesNo(on) { return on ? "Yes" : "No" }
// A room's version against yours (the backend's coreMatch, retroarchMatch):
// ok for the same, no for another, nothing where either isn't known.
function matchIcons(match) { return match === "same" ? ["ok"] : match === "other" ? ["no"] : [] }
// The same, after a room's version on a help line.
function yours(match, version) {
    return match === "same" ? " (yours too)" : match === "other" ? " (yours " + version + ")" : ""
}
// Why yours isn't known (the backend's yourCoreState, yourRetroArchState):
// program not installed, still being read, or it couldn't be.
function notKnown(state, program) {
    return state === "missing" ? program + " is not installed here"
         : state === "reading" ? "yours is still being read" : "yours couldn't be read"
}

// What the help line says of a room: its core and version, its ROM, who
// hosts it, its RetroArch, how it is reached, and whether it can be joined.
// A recomp engine's: recompAbout().
function about(r, lobby) {
    if (r.kind === "code")
        return codeAbout(r)
    if (r.kind === "recomp")
        return recompAbout(r)
    var parts = [r.core + (r.coreVersion ? " " + r.coreVersion : "") + yours(r.coreMatch, lobby.yourCore)]
    parts.push("ROM " + r.rom + (r.crc ? ", CRC " + r.crc : ""))
    parts.push("Hosted by " + r.host + (r.country ? " in " + r.country.toUpperCase() : ""))
    if (r.retroarch)
        parts.push("RetroArch " + r.retroarch + yours(r.retroarchMatch, lobby.yourRetroArch)
                   + (r.frontend ? " on " + r.frontend : ""))
    parts.push(r.relay !== "" ? "Through the relay " + r.relay : "Straight to the host")
    parts.push(!r.joinable ? r.why : locked(r) ? "It has a password: select to type it and join" : "Select to join it")
    return parts.join("\n")
}

// Whether its host asks for a password as it is joined: one to play, or
// one to watch alone, as RetroArch asks every machine joining such a host.
// Typed as it is joined (Root.qml), never a reason it can't be.
function locked(r) { return !!(r.password || r.spectatePassword) }

// A room's lines: what the lobby says of it, each with what the help line
// says of it; Join first for one that can be joined.
function linesOf(r, lobby) {
    var made = []
    var fbneo = r.core === "FinalBurn Neo"
    var coreHere = lobby.yourCoreState !== "missing"
    if (r.joinable)
        made.push({ type: "join", label: "Join",
                    description: "Play " + r.title + " with " + r.host + ", in FinalBurn Neo"
                                 + (locked(r) ? "\nIt has a password: you type it first" : "")
                                 + (r.coreMatch === "other" ? "\nYour core's version isn't theirs: the game may fall out of step" : "") })
    made.push({ label: "Game", value: r.title, description: r.title })
    if (r.rom !== "" && r.rom !== r.title)
        made.push({ label: "ROM", value: r.rom, description: "The game's file, as its host has it: " + r.rom })
    made.push({ label: "CRC", value: r.crc || "?",
                description: r.crc ? "The ROM's CRC: a copy of the same ROM has the same one" : "Its host's RetroArch doesn't say" })
    made.push({ label: "Core", value: r.core, icons: fbneo && coreHere ? ["ok"] : ["no"],
                description: !fbneo ? "The emulator it is played in: OSD/OS plays FinalBurn Neo's games alone"
                             : coreHere ? "The emulator it is played in: yours too"
                             : "The emulator it is played in: FinalBurn Neo, not installed here" })
    // Its version against yours; a room kept as it left the lobby keeps the
    // match it had, just its version once yours has been read since.
    if (r.coreVersion)
        made.push({ label: "Core Version", value: r.coreVersion, icons: matchIcons(r.coreMatch),
                    description: r.coreMatch === "same" ? "The same as yours: " + lobby.yourCore
                                 : r.coreMatch === "other" ? "Yours is " + lobby.yourCore
                                                             + ": another version, the game may fall out of step"
                                 : !fbneo || lobby.yourCoreState === "read" ? r.core + " " + r.coreVersion
                                 : "Its host's version: " + notKnown(lobby.yourCoreState, "FinalBurn Neo") })
    if (r.subsystem)
        made.push({ label: "Subsystem", value: r.subsystem, description: "The core's subsystem it is played in" })
    made.push({ label: "RetroArch", value: r.retroarch || "?", icons: matchIcons(r.retroarchMatch),
                description: r.retroarchMatch === "same" ? "The same as yours: RetroArch " + lobby.yourRetroArch
                             : r.retroarchMatch === "other" ? "Yours is " + lobby.yourRetroArch + ": another version"
                             : lobby.yourRetroArchState !== "read"
                               ? "The RetroArch its host plays it in: " + notKnown(lobby.yourRetroArchState, "RetroArch")
                             : "The RetroArch its host plays it in" })
    if (r.frontend)
        made.push({ label: "System", value: r.frontend, description: "What its host plays it on" })
    made.push({ label: "Host", value: r.host, description: "Who hosts it" })
    made.push({ label: "Country", value: r.country ? r.country.toUpperCase() : "?", description: "Where its host is" })
    made.push({ label: "Connection", value: r.relay !== "" ? "Relay" : "Direct",
                description: r.relay !== "" ? "Through the relay " + r.relay + ", for a host whose router turns players away"
                                            : "Straight to the host" })
    made.push({ label: "Password", value: yesNo(r.password),
                description: r.password ? "It has a password to play: you type it as you join"
                             : r.spectatePassword ? "None to play, but its host asks everyone joining for its password to watch"
                             : "Anyone can play" })
    if (r.spectatePassword)
        made.push({ label: "Watch Password", value: "Yes", description: "It has a password to watch" })
    if (r.players >= 0)
        made.push({ label: "Players", value: String(r.players), description: "Playing in it now" })
    if (r.spectators >= 0)
        made.push({ label: "Spectators", value: String(r.spectators), description: "Watching it now" })
    if (r.minutes >= 0)
        made.push({ label: "Hosted", value: ago(r.minutes), description: "How long ago it was hosted" })
    made.push({ label: "Can Join", value: yesNo(r.joinable),
                description: r.joinable ? "From here, in FinalBurn Neo" : r.why })
    return made
}

// What marks a room in a list: a lock one with a password, joined or not,
// ▶ any other to join, nothing the rest.
function mark(r) { return locked(r) ? "lock" : r.joinable ? "play" : "" }

// A room's name in Online Games or LAN Games without its engine's mark
// ("[CPS2R] Test Fighter (ann)": "Test Fighter (ann)"), as the game's screen
// and Recently Played name it.
function untagged(name) { return String(name || "").replace(/^\[[A-Z0-9]+\] /, "") }

// --- A game of the local network's that isn't in the games folder, whose
// host sends its files, or whose engine isn't here (an info's get: files,
// their names, and size, in bytes; engine, its name, and engineSize, about
// how large it is, where that is to download too, "" for one that is here and
// turned on for it) ---

// "96 MB", "0.4 MB" for one under a megabyte.
function megabytes(bytes) {
    var mb = (bytes || 0) / 1000000
    return (mb > 0 && mb < 1 ? Math.max(0.1, Math.round(mb * 10) / 10) : Math.round(mb)) + " MB"
}
// "mslug.zip and neogeo.zip, 12 MB", "CPS-2 Recomp (some 850 MB)", "CPS-2
// Recomp turned on", or an engine and files.
function getSays(get) {
    var names = (get && get.files) || []
    var engine = get && get.engine ? get.engine + (get.engineSize ? " (" + get.engineSize + ")" : " turned on") : ""
    if (names.length === 0)
        return engine
    return (engine !== "" ? engine + ", then " : "")
           + (names.length > 1 ? names.slice(0, -1).join(", ") + " and " : "") + names[names.length - 1]
           + ", " + megabytes(get.size)
}

// --- A recomp engine's room ---

// A version as the projects tag their releases, without its "v": "2.1.0".
function bareVersion(v) { return String(v || "").replace(/^v/, "") }
// Whether its host's engine is the version installed here, which alone
// plays with it.
function sameVersion(r) { return bareVersion(r.version) === bareVersion(r.yourVersion) }
// Whether its engine is installed here: a room of the local network is
// listed without it too, saying what it needs.
function engineHere(r) { return r.engineHere !== false }
// Whether it is watched rather than joined: under way, its host letting
// viewers in.
function watched(r) { return r.action === "watch" }

// What the help line says of a recomp engine's room: its engine and version
// against yours, who hosts it and where (its lobby and its code, or its
// address on the local network), and whether it can be joined or watched.
function recompAbout(r) {
    var parts = [r.core + " " + r.version + (!engineHere(r) ? " (not installed here)"
                                             : sameVersion(r) ? " (yours too)" : " (yours " + r.yourVersion + ")")]
    parts.push(r.lan ? "Hosted by " + r.host + " at " + r.address + " on this network"
                     : "Hosted by " + r.host + " in " + r.core + "'s lobby • Code " + r.code)
    parts.push(r.get ? "Select to download what it needs here: " + getSays(r.get)
               : !r.joinable ? r.why : watched(r) ? "Under way: select to watch it" : "Select to join it")
    return parts.join("\n")
}

// A recomp engine's room's lines, each with what the help line says of it:
// Join, or Watch for one under way, first where it can be; its game and the
// file it is played from here, its engine (its name, as the list's mark is
// its tag), its code in its lobby or its host's address and port on the
// local network, who hosts it, its version against yours, its players,
// whether it is under way, how long ago it was hosted, how it is reached,
// and whether it can be joined.
function recompLines(r) {
    var made = []
    var watch = watched(r)
    var where = r.lan ? " on this network" : " online"
    if (r.get)
        made.push({ type: "get", label: "Download",
                    description: "What " + r.title + " needs here, to play it with " + r.host + ": " + getSays(r.get) })
    if (r.joinable)
        made.push({ type: "join", label: watch ? "Watch" : "Join",
                    description: (watch ? "Watch " + r.title + " as " + r.host + " plays it"
                                        : "Play " + r.title + " with " + r.host) + where + ", in " + r.core })
    made.push({ label: "Game", value: r.title,
                description: r.hostTitle && r.hostTitle !== r.title ? "As its host's program names it: " + r.hostTitle
                                                                    : r.title })
    if (r.get && r.get.files.length > 0)
        made.push({ label: "Files", value: r.get.files.join(", "),
                    description: "Not in your games folder: its host sends them, " + megabytes(r.get.size) })
    else
        made.push({ label: "File", value: r.file || "None", description: r.file ? "The game's file in your folder, which you play it from"
                                                                                : "It isn't in your games folder" })
    made.push({ label: "Engine", value: r.core, icons: engineHere(r) ? ["ok"] : ["no"],
                description: "The recomp engine it is played in, a native port of the game: "
                             + (engineHere(r) ? "yours too" : "not installed here") })
    if (!r.lan)
        made.push({ label: "Code", value: r.code,
                    description: "Its code in " + r.core + "'s lobby, which its program joins it by" })
    made.push({ label: "Host", value: r.host, description: "Who hosts it" })
    if (r.lan) {
        made.push({ label: "Address", value: r.address || "?", description: "Its host's address on this network" })
        made.push({ label: "Port", value: String(r.port), description: "The UDP port its host's program plays at" })
    }
    made.push({ label: "Version", value: r.version || "?", icons: !engineHere(r) ? [] : sameVersion(r) ? ["ok"] : ["no"],
                description: !engineHere(r) ? "Its host's version: yours has to be the same to play together"
                             : sameVersion(r) ? "The same as yours: " + r.core + " " + r.yourVersion
                                            : "Yours is " + r.yourVersion + ": the two can't play together" })
    made.push({ label: "Players", value: String(r.players), description: "The players a match of it is for" })
    made.push({ label: "Match", value: watch ? "Under Way" : "Waiting",
                description: watch ? "Its players are in it: you can watch it" : "Its host waits for a player" })
    if (r.minutes >= 0)
        made.push({ label: "Hosted", value: ago(r.minutes), description: "How long ago it was hosted" })
    made.push({ label: "Connection", value: r.lan ? "LAN" : "Online",
                description: r.lan ? "Straight to its host on this network, without " + r.core + "'s service"
                                   : "Through " + r.core + "'s own service, which joins the two" })
    made.push({ label: "Can Join", value: r.get ? "Once Downloaded" : yesNo(r.joinable),
                description: !r.joinable ? r.why : watch ? "From here, to watch: the match is under way"
                                                         : "From here, in " + r.core })
    return made
}

// --- Online Games' Join by Code ---

// The engines that take a code, "CPS-2 Recomp, SF3comp or Spelunkomp".
function codeEngines(r) {
    var names = (r && r.engines) || []
    return names.length > 1 ? names.slice(0, -1).join(", ") + " or " + names[names.length - 1] : names.join("")
}

// What the help line says of it (the tree's too, whose rows have no box):
// what it joins, where the code comes from and what it is like, the engines
// that take one, and what the game must be.
function codeAbout(r) {
    return ["Join a match that isn't in its lobby, such as one hosted with Host Password",
            "Type the code its host's game shows: 6 letters and digits, as K7Q-M2X, the dash optional",
            "In " + codeEngines(r) + ", with the game in your library, its set check passed",
            "Select to type it"].join("\n")
}

// Its lines in the box, short enough for the narrowest box at 640x480, a
// line each: what it joins (a match not listed, Host Password's), what the
// code is like (6 of the services' letters and digits, "K7Q-M2X", the dash
// optional) and where it comes from, the engines installed that take one, a
// line each, and that the game must be in the library, its set check
// passed. The Orb look's panel, of six lines, leaves out those marked
// minor, which its help line says.
function codeLines(r) {
    var made = [{ label: "Match", value: "Not Listed" },
                { label: "E.g.", value: "Host Password", minor: true },
                { label: "Code", value: "6 Characters" },
                { label: "Kind", value: "Letters/Digits", minor: true },
                { label: "Example", value: "K7Q-M2X" },
                { label: "Dash", value: "Optional", minor: true },
                { label: "From", value: "Host's Screen" }]
    var names = (r && r.engines) || []
    for (var i = 0; i < names.length; i++)
        made.push({ label: i > 0 ? "" : names.length > 1 ? "Engines" : "Engine", value: names[i], minor: i > 0 })
    made.push({ label: "Game", value: "In Library" })
    made.push({ label: "Set Check", value: "Must Pass", minor: true })
    return made
}

// What the lobby says while it has no room to list: being read, not
// reached, or no one hosting.
function emptyLine(lobby) {
    return lobby.state === "failed" ? "Lobby Not Reachable"
         : lobby.state === "ready" ? "No one is hosting a game" : "Reading RetroArch's lobby…"
}

// The Arcade screen's box on a room, which has the picture's frame's room
// too: a line each of what is said of the room, from the box's top. A room
// of RetroArch's lobby (kind "lobby"), or one of Online Games' ("online",
// the same room as rooms() has it), has the room page's lines (linesOf(),
// but Join, and Core Version as Version, for the box's width): its game,
// ROM and CRC, its core, version and RetroArch against yours, its system,
// who hosts it and where, how it is reached, its passwords, how many play
// and watch, how long ago it was hosted, and whether it can be joined. One
// of the local network's ("lan") has what its host answered with: the game
// and its file in the folder, who hosts it and at which address, its core,
// version and RetroArch against yours, its system, its passwords, that it
// is reached over the local network, and the ROM's CRC and the core's
// subsystem where the host says; its core marked as missing here where it
// is (coreHere false: OSD/OS's own for CV1000 games); for a game its host
// sends or whose engine isn't here (get), what there is to download in its
// file's place. A recomp engine's ("recomp") has its page's lines
// (recompLines(), but Join, Watch and Download); Join by Code ("code"),
// codeLines(). The screen shows as many as the box has room for; the help
// line has the rest.
function roomLines(r, lobby, kind) {
    if (kind === "code")
        return codeLines(r)
    if (kind === "recomp")
        return recompLines(r).filter(function(line) { return !line.type })
    if (kind !== "lan") {
        return linesOf(r, lobby).filter(function(line) { return line.type !== "join" }).map(function(line) {
            return line.label === "Core Version" ? Object.assign({}, line, { label: "Version" }) : line
        })
    }
    var made = [{ label: "Game", value: r.title },
                r.get ? { label: "Download", value: r.get.engine ? r.get.engine : megabytes(r.get.size) }
                      : { label: "File", value: r.file || "?" },
                { label: "Host", value: r.host }, { label: "Address", value: r.address || "?" },
                { label: "Core", value: r.core,
                  icons: r.coreHere !== false && lobby.yourCoreState !== "missing" ? ["ok"] : ["no"] }]
    if (r.coreVersion)
        made.push({ label: "Version", value: r.coreVersion, icons: matchIcons(r.coreMatch) })
    made.push({ label: "RetroArch", value: r.retroarch || "?", icons: matchIcons(r.retroarchMatch) })
    if (r.frontend)
        made.push({ label: "System", value: r.frontend })
    made.push({ label: "Password", value: yesNo(r.password) })
    if (r.spectatePassword)
        made.push({ label: "Watch Password", value: "Yes" })
    made.push({ label: "Connection", value: "LAN" })
    if (r.crc)
        made.push({ label: "CRC", value: r.crc })
    if (r.subsystem)
        made.push({ label: "Subsystem", value: r.subsystem })
    return made
}
