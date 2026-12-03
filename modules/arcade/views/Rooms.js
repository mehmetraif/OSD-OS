.pragma library

// What the RetroArch Lobby page (Lobby.qml) and the Arcade screen's filters
// of rooms (RetroArch Lobby, Online Games and LAN Games) say of a room: a
// room as ArcadeBackend::lobby() has it (an Online Games row carries the
// same, as its info; a LAN Games row's info is what its host answered with,
// as lanRooms() has it, with its address and the game's file), with lobby
// its read (yourCore, yourRetroArch and their states).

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
function about(r, lobby) {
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
// is (coreHere false: OSD/OS's own for CV1000 games). The screen shows as
// many as the box has room for; the help line has the rest.
function roomLines(r, lobby, kind) {
    if (kind !== "lan") {
        return linesOf(r, lobby).filter(function(line) { return line.type !== "join" }).map(function(line) {
            return line.label === "Core Version" ? Object.assign({}, line, { label: "Version" }) : line
        })
    }
    var made = [{ label: "Game", value: r.title }, { label: "File", value: r.file || "?" },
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
