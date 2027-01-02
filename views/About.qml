import QtQuick
import Components

// ABOUT, from Settings: the wordmark with its tagline, then what OSD/OS is
// made of, who makes it and under which license, as menu lines
// whose help line carries each one's detail (it stays whatever Settings' HELP
// LINE says: these lines are the page); then, under ARCADE, the free software
// the games play in and read with, and the sites they are read from. Behind
// the LICENSE line is the licence itself: the notice the GNU GPL asks an
// interactive program to show (whose copyright, no warranty, the freedom to
// pass it on, where the licence is), then the licence's text, the LICENSE
// file every build carries next to the app (appCore.licenseText()), a page at
// a time; behind an arcade line, its licence's (assets/licenses, or FinalBurn
// Neo's as it was installed).
FocusScope {
    id: aboutRoot
    // In the layout's frame (Main.qml): its rows in the pane, beside the
    // column a layout keeps on the screen.
    readonly property bool inFrame: true

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    property var navParams: ({})
    property var navListState: navParams.navListState || ({})

    // Who makes OSD/OS, and whose work it carries on.
    readonly property string developer: "mehmet raif tasdemir (darkBLACK)"
    readonly property string developerUrl: "github.com/mehmetraif"
    readonly property string websiteUrl: "osdos.tv"
    readonly property string sourceUrl: "github.com/mehmetraif/OSD-OS"
    readonly property string upstreamAuthor: "Anthony Caccese"
    readonly property string upstreamUrl: "github.com/anthonycaccese/240-MP"
    readonly property string year: "2026"

    // The lines, which nothing changes while the page is up: a new list
    // would take the cursor back to the first line. A description's {select} is the select key's hint, put in
    // as the help line shows it (keyboard or gamepad).
    readonly property var rows: [
        { key: "build", label: "Build", value: root.appBuild,
          description: "Version " + root.appVersion + " • The commit this build was made from, and the day"
                       + " • A VCR-style smart TV experience for CRTs: films, streams and arcade games with high"
                       + " scores, RetroAchievements and netplay • Built for TVs and JAMMA cabinets, running on"
                       + " Raspberry Pi, macOS and Linux" },
        { key: "developer", label: "Developer", value: aboutRoot.developer,
          description: "OSD/OS is developed by " + aboutRoot.developer + " • " + aboutRoot.developerUrl },
        { key: "upstream", label: "Based On", value: "240-MP",
          description: "240-MP by " + aboutRoot.upstreamAuthor + " and its contributors, " + aboutRoot.upstreamUrl
                       + " • OSD/OS is a modified version of it, from " + aboutRoot.year + ", under the same license" },
        { key: "license", label: "License", value: "GNU GPL v3", license: "LICENSE",
          description: "Free software under the GNU General Public License, version 3: use it, share it and change it, under the same license"
                       + " • It comes with no warranty • {select} The notice and the license's text" },
        { key: "website", label: "Website", value: aboutRoot.websiteUrl,
          description: "OSD/OS's website: what it is and how it is set up, the latest release to download, and"
                       + " OSD/OS Setup, " + aboutRoot.websiteUrl + "/setup, which writes a card's first settings"
                       + " before it goes into the Pi" },
        { key: "source", label: "Source", value: aboutRoot.sourceUrl,
          description: "The source code, the releases and the issues • Changes are welcome: see CONTRIBUTING.md there" },
        { key: "code", label: "Written With", value: "Claude Code",
          description: "OSD/OS's changes to 240-MP were written with Claude Code, Anthropic's coding agent,"
                       + " as a large part of 240-MP's own code was" },
        { key: "artwork", label: "Artwork", value: "ChatGPT",
          description: "The OSD/OS logo, the channel logo over the picture and the boot screen's cassette"
                       + " were made with ChatGPT, OpenAI's assistant" },
        { key: "font", label: "VCR OSD Mono", value: "Riciery Santos Leal",
          description: "The menus' typeface, VCR OSD Mono, was created by Riciery Santos Leal (mrmanet),"
                       + " dafont.com/vcr-osd-mono.font • Free from its author, and here unchanged" },
        { key: "unifont", label: "Unifont", value: "SIL OFL 1.1", license: "assets/fonts/LICENSE-unifont.txt",
          licenseName: "GNU Unifont's license",
          description: "The characters VCR OSD Mono lacks: GNU Unifont by Roman Czyborra, Paul Hardy and others,"
                       + " unifoundry.com/unifont • Under the SIL Open Font License 1.1 • {select} The license's text" },
        { key: "built", label: "Built With", value: "Qt, SDL2, mpv",
          description: "Qt 6, SDL2 (zlib), OpenSSL, mpv and libmpv (GPL v2+)"
                       + " • On the OSD/OS image: yt-dlp (Unlicense), Deno (MIT), FFmpeg (LGPL/GPL), Chromium (BSD),"
                       + " FluidSynth (LGPL v2.1) and libopenmpt (BSD) for the menu music"
                       + " • The arcade's under ARCADE, below" },
        { key: "qt", label: "Qt", value: "LGPL v3", license: "assets/licenses/LGPL-3.0.txt",
          licenseName: "GNU Lesser General Public License, version 3",
          description: "Draws the menus: Qt 6, qt.io, free software under the GNU Lesser General Public License,"
                       + " version 3, which adds to the GPL v3, OSD/OS's own license"
                       + " • Qt Quick 3D, which draws the Arcade's Orb look, is under the GPL v3 • {select}"
                       + " The license's text" },
        { key: "openssl", label: "OpenSSL", value: "Apache 2.0", license: "assets/licenses/Apache-2.0.txt",
          licenseName: "Apache License, version 2.0",
          description: "Makes the key Plex's sign-in asks for, and secures the connections: OpenSSL, openssl.org"
                       + " • Under the Apache License, version 2.0 • {select} The license's text" },
        { key: "icons", label: "Icons", value: "OFL 1.1, MIT", license: "assets/licenses/Icons.txt",
          licenseName: "The icons' notices",
          description: "The Weather module's icons are Weather Icons by Erik Flowers, under the SIL Open Font"
                       + " License 1.1 • NFC Reader's logo is from Phosphor Icons, under the MIT License"
                       + " • Emby's is from Simple Icons (CC0), and Jellyfin's is the Jellyfin project's"
                       + " (CC BY-SA 4.0) • {select} The notices' text" },
        { key: "hash", label: "Hash without Sine", value: "MIT", license: "assets/licenses/Hash-without-Sine.txt",
          licenseName: "MIT License",
          description: "The grain of the screen effects and the moving backgrounds: Dave Hoskins' Hash without"
                       + " Sine, shadertoy.com/view/4djSRW • Under the MIT License • {select} The license's text" },
        { key: "testpatterns", label: "Test Patterns", value: "240p Test Suite", license: "assets/licenses/GPL-2.0.txt",
          licenseName: "GNU General Public License, version 2 or later",
          description: "Settings → Screen → Test Patterns' pictures, from the 240p Test Suite by Artemio Urbina and its"
                       + " contributors, the Monoscope by Keith Raney, github.com/ArtemioUrbina/240pTestSuite"
                       + " • Free software under the GNU General Public License, version 2 or later • {select}"
                       + " The license's text" },
        { key: "qrcodegen", label: "QR Code generator", value: "MIT", license: "assets/licenses/qrcodegen.txt",
          licenseName: "MIT License",
          description: "Draws the codes of Settings → System → Export to OSD/OS Setup: Project Nayuki's QR Code"
                       + " generator library, nayuki.io/page/qr-code-generator-library • Under the MIT License • {select}"
                       + " The license's text" },
        { key: "system", label: "Image OS", value: "Raspberry Pi OS",
          description: "The OSD/OS image is Raspberry Pi OS Lite (64-bit), which is based on Debian 13 (trixie),"
                       + " built with Raspberry Pi's pi-gen, and OSD/OS on top • Each package keeps its own license:"
                       + " /usr/share/doc on the image, and /usr/share/doc/osdos/NOTICE for the rest"
                       + " • Raspberry Pi is a trademark of Raspberry Pi Ltd, and Debian a registered trademark of"
                       + " Software in the Public Interest, Inc.; OSD/OS is not affiliated with or endorsed by either" },
        { key: "data", label: "Data", value: "TMDB, Open-Meteo",
          description: "This product uses the TMDB API but is not endorsed or certified by TMDB: the Netflix and"
                       + " Prime Video catalogues, with JustWatch's listings through it • Weather data by"
                       + " Open-Meteo.com, under CC BY 4.0, with the US National Weather Service's observations,"
                       + " weather.gov • Titles' pages on the services from Wikidata" },

        // The arcade's (Settings → Arcade, the High Scores module): the free
        // software its games play in and read with, each licence a page of
        // its own (`license`: a file of the app's, "fbneo" FinalBurn Neo's),
        // and the sites it reads from.
        { type: "section", label: "Arcade" },
        { key: "mame", label: "MAME", value: "GPL v2+", license: "assets/licenses/GPL-2.0.txt",
          licenseName: "GNU General Public License, version 2 or later",
          description: "The arcade machine emulator the games play in, by the MAME team, mamedev.org"
                       + " • Free software under the GNU General Public License, version 2 or later"
                       + " • Its hiscore plugin, which keeps the games' high score tables, by borgar (CC0), and its"
                       + " hiscore.dat by Leezer • {select} The license's text" },
        { key: "retroarch", label: "RetroArch", value: "GPL v3", license: "LICENSE",
          licenseName: "GNU General Public License, version 3",
          description: "Plays the games FinalBurn Neo and TAD reComp have, with RetroAchievements and online play, by libretro and its"
                       + " contributors, retroarch.com • Free software under the GNU General Public License, version 3,"
                       + " its rcheevos under the MIT License • On the OSD/OS image and a Raspberry Pi, OSD/OS's own"
                       + " build of it, with BearSSL (MIT) for RetroAchievements over https, modified with fixes and"
                       + " Show Stats' machine state, its changes public in OSD/OS's source (scripts/retroarch-fixes.patch,"
                       + " scripts/retroarch-stats.patch) • {select} The license's text" },
        { key: "fbneo", label: "FinalBurn Neo", value: "Non-commercial", license: "fbneo",
          licenseName: "FinalBurn Neo's license",
          description: "The arcade emulator RetroArch plays those games with, as a libretro core, by Team FB Neo,"
                       + " github.com/libretro/FBNeo • OSD/OS's packages carry its own builds, with the license:"
                       + " the core unchanged, and a LAN core for play on the local network, its changes public in"
                       + " OSD/OS's source (scripts/fbneo-lan.patch) • A build without them downloads the core from"
                       + " libretro's build server, buildbot.libretro.com"
                       + " • Free to use and share, never to sell; no ROMs come with it • {select}"
                       + " The license's text" },
        { key: "tadrecomp", label: "TAD reComp", value: "GPL v3+", license: "LICENSE",
          licenseName: "GNU General Public License, version 3 or later",
          description: "Native ports of TAD Corporation's Cabal, Toki, Blood Bros. and Exzisus as a libretro core,"
                       + " which RetroArch plays them and their mods with, alone and over the network, by the TAD"
                       + " reComp contributors, github.com/mehmetraif/TAD-Corporation-Games-reComp • OSD/OS's packages"
                       + " carry its own build, from the commit OSD/OS pins, with none of a game's code in it: it"
                       + " plays a player's own sets • Free software under the GNU General Public License, version 3"
                       + " or later • Built in: ymfm (BSD), its notice in assets/licenses/ymfm.txt • Its programs,"
                       + " a program per game with the tadedit graphics editor, are not shipped with OSD/OS:"
                       + " Settings → Arcade → TAD reComp Programs downloads the project's release, the version OSD/OS"
                       + " pins, on every system when you ask • They carry their notices (NOTICE beside them):"
                       + " ymfm, SDL 3, and Dear ImGui and Droid Sans in tadedit • {select} The license's text" },
        { key: "cps2recomp", label: "CPS-2 Recomp", value: "GPL v3", license: "LICENSE",
          licenseName: "GNU General Public License, version 3",
          description: "Native ports of Capcom's CPS-2 and CPS-1 games, a program per game, by Tommy McLeroy and its"
                       + " contributors, github.com/tmcleroy/cps2recomp • Not shipped with OSD/OS on Linux, Windows"
                       + " and macOS: Settings → Arcade → CPS-2 Recomp downloads its project's release, the version"
                       + " OSD/OS pins, when you ask, and OSD/OS starts its programs • Free software under the GNU General Public License, version 3"
                       + " only, its source at the release's tag • Its programs carry their own notices"
                       + " (THIRD_PARTY_NOTICES.md beside them): SDL 3, Dear ImGui, the Inter font, librashader,"
                       + " MAME's CPS-2 cipher and QSound, FAAC, zlib, the LZMA SDK, ymfm, and Switchres on Windows"
                       + " • {select} The license's text" },
        { key: "recompbsd", label: "CPS-2 Recomp BSD", value: "GPL v3", license: "LICENSE",
          licenseName: "GNU General Public License, version 3",
          description: "On FreeBSD and OpenBSD, OSD/OS's package brings CPS-2 Recomp's game programs itself, built"
                       + " from its source, github.com/tmcleroy/cps2recomp, with none of a game's code in them: they"
                       + " play a player's own sets in its interpreters • Free software"
                       + " under the GNU General Public License, version 3, changed for the two systems in OSD/OS's"
                       + " source (scripts/cps2recomp-bsd.patch) • Built in, with their notices beside the programs:"
                       + " FAAC (LGPL v2.1), MAME's CPS-2 cipher and ymfm (BSD) • {select} The license's text" },
        { key: "sf3comp", label: "SF3comp", value: "GPL v3", license: "LICENSE",
          licenseName: "GNU General Public License, version 3",
          description: "Native ports of Capcom's CPS-3 games (Street Fighter III, JoJo's Bizarre Adventure and Red"
                       + " Earth), a program per game, by Tommy McLeroy and its contributors,"
                       + " github.com/tmcleroy/sf3comp • Not shipped with OSD/OS on Linux, Windows and macOS: Settings → Arcade → SF3comp downloads its project's"
                       + " release, the version OSD/OS pins, when you ask, and OSD/OS starts its programs • Free"
                       + " software under the GNU General Public License, version 3 only, its source at the"
                       + " release's tag • Its programs carry their own notices (THIRD_PARTY_NOTICES.md beside"
                       + " them): SDL 3, Dear ImGui, the Inter font, librashader, MAME's CPS-3 driver, jtcores'"
                       + " SH7604 model, FAAC, zlib and flag-icons • {select} The license's text" },
        { key: "spelunkomp", label: "Spelunkomp", value: "GPL v3", license: "LICENSE",
          licenseName: "GNU General Public License, version 3",
          description: "Native ports of arcade shooting games by Cave, Toaplan, Psikyo, Taito and others, a"
                       + " program per game, by Tommy McLeroy and its contributors, github.com/tmcleroy/spelunkomp"
                       + " • Not shipped with OSD/OS on Linux, Windows and macOS: Settings → Arcade → Spelunkomp"
                       + " downloads its project's release, the version OSD/OS pins, when you ask, and OSD/OS"
                       + " starts its programs • Free software under the GNU General Public License, version 3"
                       + " only, its source at the release's tag • Its programs carry their own notices"
                       + " (THIRD_PARTY_NOTICES.md beside them): SDL 3, Dear ImGui, the Inter font, librashader,"
                       + " MAME's drivers of its boards, ymfm, HyperSquid3, flag-icons, the LZMA SDK, and Switchres"
                       + " on Windows • {select} The license's text" },
        { key: "neogecomp", label: "Neogecomp", value: "GPL v3", license: "LICENSE",
          licenseName: "GNU General Public License, version 3",
          description: "Native ports of SNK's Neo Geo MVS games, a program per game, by Tommy McLeroy and its"
                       + " contributors, github.com/tmcleroy/neogecomp • Not shipped with OSD/OS on Linux, Windows"
                       + " and macOS: Settings → Arcade → Neogecomp downloads its project's release, the version"
                       + " OSD/OS pins, when you ask, and OSD/OS starts its programs • Free software under the GNU"
                       + " General Public License, version 3 only, its source at the release's tag • Its programs"
                       + " carry their own notices (THIRD_PARTY_NOTICES.md beside them): SDL 3, Dear ImGui, the"
                       + " Inter font, librashader, MAME's Neo Geo driver, Neo Geo Launcher's tables of the sets'"
                       + " files, ymfm, minih264, minimp4, FAAC, flag-icons, the LZMA SDK, and Switchres on Windows"
                       + " • {select} The license's text" },
        { key: "openhi2txt", label: "openhi2txt", value: "GPL v3", license: "LICENSE",
          licenseName: "GNU General Public License, version 3",
          description: "Reads MAME's high score files into the High Scores tables, by inigomonyota,"
                       + " github.com/inigomonyota/openhi2txt • Free software under the GNU General Public License,"
                       + " version 3 • {select} The license's text" },
        { key: "hi2txt", label: "hi2txt", value: "GPL v2", license: "assets/licenses/GPL-2.0.txt",
          licenseName: "GNU General Public License, version 2",
          description: "How each game keeps its high score table: hi2txt's game definitions by GreatStone and their"
                       + " contributors, many from HiToText, greatstone.free.fr/hi2txt • Under the GNU General Public"
                       + " License, version 2 • {select} The license's text" },
        { key: "rapidxml", label: "RapidXML", value: "Boost or MIT", license: "assets/licenses/RapidXML.txt",
          licenseName: "Boost Software License 1.0, or the MIT License",
          description: "The XML reader openhi2txt is built with, by Marcin Kalicinski, rapidxml.sourceforge.net"
                       + " • Under the Boost Software License 1.0 or the MIT License, either • {select}"
                       + " The licenses' text" },
        { key: "libchdr", label: "libchdr", value: "BSD 3-Clause", license: "assets/licenses/libchdr.txt",
          licenseName: "libchdr's licenses",
          description: "Reads MAME's hard disk images for openhi2txt: libchdr by Romain Tisserand and its contributors,"
                       + " github.com/rtissera/libchdr, with the Zstandard, dr_flac and LZMA SDK decoders in it"
                       + " • Under the BSD 3-Clause License, its decoders under the BSD License, in the public domain"
                       + " or under MIT No Attribution • {select} The licenses' text" },
        { key: "zlib", label: "minizip, zlib", value: "zlib", license: "assets/licenses/zlib.txt",
          licenseName: "zlib License",
          description: "Open hi2txt's definitions and FinalBurn Neo's download: minizip by Gilles Vollant and zlib by"
                       + " Jean-loup Gailly and Mark Adler, zlib.net • Under the zlib License • {select}"
                       + " The license's text" },
        { key: "lzma", label: "LZMA SDK", value: "Public domain", license: "assets/licenses/LZMA-SDK.txt",
          licenseName: "The LZMA SDK's notice",
          description: "Unpacks the MAME and RetroArch for Windows downloaded from their releases, 7z archives: the"
                       + " LZMA SDK's decoder by Igor Pavlov, 7-zip.org/sdk.html • In the public domain • {select}"
                       + " The notice's text" },
        { key: "sdl3", label: "SDL 3", value: "zlib", license: "assets/licenses/SDL3.txt",
          licenseName: "SDL 3's licenses",
          description: "Draws the recomp engines' games on a Raspberry Pi's console, with no desktop: the Simple"
                       + " DirectMedia Layer by Sam Lantinga and its contributors, libsdl.org • OSD/OS's own build"
                       + " of it, unchanged, with KMS/DRM, on the OSD/OS image and a Raspberry Pi • Under the zlib"
                       + " License, with HIDAPI and yuv2rgb in it under BSD licenses • {select} The licenses' text" },
        { key: "switchres", label: "Switchres", value: "GPL v2+", license: "assets/licenses/GPL-2.0.txt",
          licenseName: "GNU General Public License, version 2 or later",
          description: "How a game's own video mode is worked out for a 15 kHz arcade monitor (Emulator Video's"
                       + " Game's Own Mode, osdos-modetest): Switchres's arithmetic and its arcade_15 monitor, by"
                       + " Chris Kennedy, Antonio Giner, Alexandre Wodarczyk and Gil Delescluse,"
                       + " github.com/antonioginer/switchres • Free software under the GNU General Public License,"
                       + " version 2 or later • {select} The license's text" },
        { key: "achievements", label: "RetroAchievements", value: "retroachievements.org",
          description: "Leaderboards and hardcore play for the games FinalBurn Neo plays, with your own account,"
                       + " read through its Web API, and the games' pictures and the achievements' badges from its"
                       + " media server • OSD/OS is not affiliated with RetroAchievements" },
        { key: "lobby", label: "Online Play", value: "lobby.libretro.com",
          description: "The online games to join, from libretro's lobby, which also lists the games you host, and"
                       + " libretro's relay servers, which carry a hosted game through when Relay Server is set" },
        { key: "snaps", label: "progetto-SNAPS", value: "progettosnaps.net",
          description: "The games' pictures, the Snapshots and Titles packs, and their genres, catver.ini, by AntoPISA,"
                       + " progettosnaps.net: put in the games folder, or downloaded, the pictures game by game through"
                       + " ArcadeDB and catver.ini from AntoPISA's MAME_SupportFiles on GitHub • Screenshots are free"
                       + " to use under fair use; their copyright is held by the companies that developed and"
                       + " published the games" },
        { key: "arcadedb", label: "ArcadeDB", value: "adb.arcadeitalia.net",
          description: "Arcade Database by motoschifo, adb.arcadeitalia.net, whose scraper service gives progetto-SNAPS'"
                       + " pictures of a set on request, as Game Pictures' Source allows, one request at a time • Names and"
                       + " images for informational purposes only, under fair use; all copyrights and trademarks"
                       + " belong to their holders" }
    ]

    // The notice at the head of the licence page: the GPL's own, for this
    // program.
    readonly property string notice:
        "OSD/OS " + root.appVersion + "\n"
        + "Copyright (C) " + aboutRoot.year + " " + aboutRoot.developer + "\n"
        + "A modified version of 240-MP, Copyright (C) " + aboutRoot.year + " " + aboutRoot.upstreamAuthor
        + " and the 240-MP contributors (" + aboutRoot.upstreamUrl + ").\n\n"
        + "This program is free software: you can redistribute it and/or modify it under the terms of the"
        + " GNU General Public License as published by the Free Software Foundation, version 3.\n\n"
        + "This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;"
        + " without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE."
        + " See the GNU General Public License below for more details, or at gnu.org/licenses/gpl-3.0.html."

    // Back from a licence's page, the cursor on its line again.
    Component.onCompleted: {
        if (navListState.currentIndex !== undefined) {
            list.currentIndex = Math.min(navListState.currentIndex, rows.length - 1)
            list.show(list.currentIndex)
        }
    }

    AppBar {
        iconSource: "../../assets/images/logo.svg"
        title: "About"
        subtitle: licensePage.visible ? licensePage.title : root.appVersion
        // The version is no step of the way here; a licence's name is.
        path: licensePage.visible ? ["About", licensePage.title] : ["About"]
    }

    // The wordmark, as on the logo: the letters in the scheme's colour, the
    // slash in its own three, and SMART TV FOR CRT under a rule, in the
    // deck's own letters so a CRT reads it.
    // In a monitor layout's frame (Main.qml's) the wordmark starts where
    // the frame has its rows, and the lines end at its help line.
    readonly property bool monitor: root.monitorFramed === true
    readonly property real markTop: monitor ? root.listY : root.bodyTop //100
    readonly property real linesTop: markTop + root.sh * 0.1666667 //180
    Item {
        id: mark
        visible: !licensePage.visible
        // In the middle of the pane.
        x: root.paneX + root.sw * 0.009375 //80
        y: aboutRoot.markTop //100
        width: root.paneWidth - root.sw * 0.01875 //480
        height: tagline.y + tagline.height

        Image {
            id: letters
            anchors.horizontalCenter: parent.horizontalCenter
            height: root.sh * 0.075 //36
            width: implicitWidth
            sourceSize.height: height
            source: root.iconUrl(root.primaryColor, Qt.resolvedUrl("../assets/images/logo-wordmark.svg"))
        }
        // The slash over the letters' own, in its colours: the same frame.
        Image {
            anchors.fill: letters
            sourceSize.width: letters.width
            sourceSize.height: letters.height
            source: "../assets/images/logo-slash.svg"
        }
        Rectangle {
            id: rule
            anchors.horizontalCenter: parent.horizontalCenter
            y: letters.height + root.px * 4
            width: Math.round(letters.width * 1.15)
            height: root.px
            color: root.primaryColor
            antialiasing: false
        }
        Text {
            id: tagline
            textFormat: Text.PlainText
            anchors.horizontalCenter: parent.horizontalCenter
            // Up by what it is larger on a screen of few lines, clear of the
            // list's ▲ under it.
            y: rule.y + rule.height + root.px * 3 - Math.floor(root.smallText - root.sh * 0.0291667)
            text: "SMART TV FOR CRT"
            color: root.primaryColor
            font.family: root.globalFont
            font.pixelSize: root.smallText //14
            font.letterSpacing: root.px * 2
        }
    }

    MenuList {
        id: list
        model: aboutRoot.rows
        visible: !licensePage.visible
        focus: !licensePage.visible
        // Under the wordmark: six lines, the rest on ▼, and room above them
        // for the ▲ clear of the tagline; a seventh with the hint bar off (its
        // help line stays, Help Line or not: these lines are the page), and
        // one with the title bar off.
        anchors.topMargin: aboutRoot.linesTop //180
        height: aboutRoot.monitor
                ? Math.max(1, Math.floor((root.listY + root.helpedListHeight - aboutRoot.linesTop)
                                         / root.menuRowHeight + 0.001)) * root.menuRowHeight
                : root.sh * 0.35 + root.titleRoom / 2 + root.hintRoom //168

        delegate: MenuRow {
            width: list.width
            height: root.menuRowHeight
            heading: modelData.type === "section"
            label: modelData.label
            value: modelData.value || ""
            // A line that leads to a page, or a licence's text, ends in a ►.
            opens: !!(modelData.page || modelData.license)
            selected: list.currentIndex === index
            // Read rather than chosen: a value too long for its line (the
            // developer, the source) scrolls through, selected or not.
            alwaysScroll: true
        }

        // The page a line leads to, or the licence it holds; select or ►.
        function openRow(row) {
            if (row && row.page)
                aboutRoot.navigateTo(row.page, {}, { currentIndex: currentIndex })
            else if (row && row.license)
                licensePage.open(row)
        }
        Keys.onReturnPressed: openRow(aboutRoot.rows[currentIndex])
        Keys.onRightPressed: openRow(aboutRoot.rows[currentIndex])
        Keys.onPressed: function(event) {
            if (root.isBack(event)) {
                aboutRoot.goBack()
                event.accepted = true
            }
        }
    }

    HelpLine {
        readonly property var row: aboutRoot.rows[list.currentIndex]
        always: true
        visible: !licensePage.visible
        text: row && row.description ? row.description.split("{select}").join(root.hints.select) : ""
    }

    HintBar {
        readonly property var row: aboutRoot.rows[list.currentIndex]
        visible: !licensePage.visible
        text: root.hintLine(["back:BACK", "navigate:NAVIGATE",
                             row && row.page ? "select:OPEN" : row && row.license ? "select:LICENSE" : ""])
    }

    // A licence, in place of the lines below the title bar: OSD/OS's with the
    // notice, another's under its name, then the text, a page at a time with
    // ▲ ▼.
    FocusScope {
        id: licensePage
        anchors.fill: parent
        visible: false

        property string title: "License"
        property string notice: ""
        property string text: ""

        function open(row) {
            title = row.key === "license" ? "License" : row.label + " License"
            notice = row.key === "license" ? aboutRoot.notice : row.label + "\n" + row.licenseName
            var t = row.license === "fbneo"
                    ? (typeof arcadeBackend !== "undefined" && arcadeBackend ? arcadeBackend.fbneoLicenseText() : "")
                    : (appCore ? appCore.licenseText(row.license === "LICENSE" ? "" : row.license) : "")
            text = t !== "" ? t
                 : row.license === "fbneo"
                   ? "FinalBurn Neo isn't installed: Settings → Arcade → FinalBurn Neo downloads it, with its license."
                 : row.license === "LICENSE"
                   ? "The license's text is missing from this build. It is at gnu.org/licenses/gpl-3.0.html."
                   : "The license's text is missing from this build."
            flick.contentY = 0
            visible = true
            forceActiveFocus()
        }
        function close() {
            visible = false
            list.forceActiveFocus()
        }

        Keys.onUpPressed: flick.scrollBy(-1)
        Keys.onDownPressed: flick.scrollBy(1)
        Keys.onPressed: function(event) {
            if (root.isBack(event)) {
                licensePage.close()
                event.accepted = true
            }
        }

        // Everything under the title bar, on the ground every view has; in
        // a monitor layout's frame, its pane, the frame left round it.
        OsdGround {
            y: root.barFoot //92
            width: parent.width
            height: parent.height - y
            inLayout: true
        }

        Rectangle {
            id: page
            objectName: "licenseBox"
            x: aboutRoot.monitor ? root.paneX + root.sw * 0.009375 : root.sw * 0.125 //80
            y: root.listY //120
            width: aboutRoot.monitor ? root.paneWidth - root.sw * 0.01875 : root.sw * 0.75 //480
            // Down to just above the hint bar, the help line's room included;
            // with the hint bar off, down to where its ▼ ends at the content
            // box's foot. In the frame, down to its pane's foot, the ▼'s
            // room left.
            height: aboutRoot.monitor ? root.paneBottom - root.listY - root.sh * 0.0291667
                                      : root.sh * 0.575 + root.titleRoom + (root.hintBar ? 0 : root.sh * 0.0416667) //276, 296
            color: "transparent"
            border.width: root.px
            border.color: root.primaryColor
            antialiasing: false

            // The text's room in the box. Only whole lines show in it, at
            // every scroll position (`window`): a strip for the ▲ at its top
            // only while there are lines above, for the ▼ at its foot only
            // while there are lines below, each as tall as a mark and its
            // gap (ScrollMarks: four pixels, three off the text).
            Item {
                id: room
                readonly property real markRoom: root.px * 7
                anchors.fill: parent
                anchors.margins: root.sw * 0.009375 //6

                Item {
                    id: window
                    objectName: "licenseWindow"
                    // The whole lines, in the room's terms.
                    readonly property var span: (flick.contentY, flick.contentHeight, flick.height,
                                                 room.markRoom, flick.shownSpan())
                    y: span.top
                    width: parent.width
                    height: span.bottom - span.top
                    clip: true

                    Flickable {
                        id: flick
                        objectName: "licenseFlick"
                        y: -window.y
                        width: room.width
                        height: room.height
                        contentHeight: column.height
                        interactive: false

                        // Each line's top and foot in the text, by its
                        // pitch: the notice's, then the license's.
                        function lines() {
                            var all = []
                            var add = function(text) {
                                for (var i = 0; i < text.lineCount; i++)
                                    all.push({ top: text.y + i * text.pitch, bottom: text.y + (i + 1) * text.pitch })
                            }
                            add(noticeText)
                            add(licenseText)
                            return all
                        }
                        // Where the whole lines in the room begin and end:
                        // those wholly between the strips the marks need now.
                        function shownSpan() {
                            var top = contentY
                            var bottom = contentY + height
                            var from = top + (top > 0.5 ? room.markRoom : 0)
                            var to = bottom - (bottom < contentHeight - 0.5 ? room.markRoom : 0)
                            var first = -1
                            var last = -1
                            var all = lines()
                            for (var i = 0; i < all.length; i++) {
                                if (all[i].top >= from - 0.5 && all[i].bottom <= to + 0.5) {
                                    if (first < 0)
                                        first = all[i].top
                                    last = all[i].bottom
                                }
                            }
                            return first < 0 ? { top: 0, bottom: 0 } : { top: first - top, bottom: last - top }
                        }

                        // A page at a time, with a little of the last one
                        // kept, the top line whole under the ▲'s strip.
                        function scrollBy(direction) {
                            var maxY = Math.max(0, contentHeight - height)
                            var target = Math.max(0, Math.min(maxY, contentY + direction * height * 0.8))
                            if (target > 0 && target < maxY) {
                                var all = lines()
                                for (var i = 0; i < all.length; i++) {
                                    if (all[i].top >= target + room.markRoom - 0.5) {
                                        target = Math.min(maxY, all[i].top - room.markRoom)
                                        break
                                    }
                                }
                            }
                            contentY = target
                        }

                        Column {
                            id: column
                            width: flick.width
                            spacing: root.sh * 0.0291667 //14

                            Text {
                                id: noticeText
                                // Each line the same height, a whole number
                                // of pixels, so where each is is known.
                                readonly property real pitch: Math.ceil(noticeMetrics.height)
                                width: parent.width
                                text: licensePage.notice
                                textFormat: Text.PlainText
                                color: root.primaryColor
                                font.family: root.globalFont
                                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                                font.pixelSize: root.noteText //16
                                lineHeightMode: Text.FixedHeight
                                lineHeight: pitch
                                FontMetrics {
                                    id: noticeMetrics
                                    font: noticeText.font
                                }
                            }
                            Text {
                                id: licenseText
                                readonly property real pitch: Math.ceil(licenseMetrics.height)
                                width: parent.width
                                text: licensePage.text
                                textFormat: Text.PlainText
                                color: root.primaryColor
                                font.family: root.globalFont
                                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                                font.pixelSize: root.smallText //14
                                lineHeightMode: Text.FixedHeight
                                lineHeight: pitch
                                FontMetrics {
                                    id: licenseMetrics
                                    font: licenseText.font
                                }
                            }
                        }
                    }
                }
            }
        }

        // In the box, over the strips the text leaves them while they show.
        ScrollMarks {
            objectName: "licenseMarks"
            anchors.fill: page
            anchors.margins: room.anchors.margins
            anchors.topMargin: room.anchors.margins + room.markRoom
            anchors.bottomMargin: room.anchors.margins + room.markRoom
            list: flick
        }

        HintBar {
            text: root.hintLine(["back:BACK", "navigate:SCROLL"])
        }
    }
}
