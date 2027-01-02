# Arcade

The Arcade module plays arcade games in MAME from a folder of ROM sets, a zip for each game. It lists the games on one of two screens and starts MAME full screen for the game you choose. A game FinalBurn Neo has can play in RetroArch instead, for RetroAchievements and for play with others ([FinalBurn Neo](#finalburn-neo), [Online and LAN Play](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play)).

It is off at first: turn it on in **Settings → Arcade → Enabled**.

<table>
<tr><th width="50%">The games</th><th width="50%">All Games</th></tr>
<tr><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade.png" width="100%" alt="Arcade: Recently Played, Favorites, Search, All Games, Players, Years and Makers; Players open on 1 Player, 2 Players, 4 Players and 6 Players" /></td><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-games.png" width="100%" alt="Arcade | All Games: 1943, Defender, Dig Dug, Donkey Kong, Frogger, Galaga (Namco rev. B) selected, Joust, Metal Slug, Ms. Pac-Man, Out Run; under them 1981, Namco, 2 players, galaga.zip" /></td></tr>
<tr><td>The games by players, decade and maker.</td><td>A game's year, maker, players and file under the tree.</td></tr>
<tr><th>Playing</th><th>A game that couldn't start</th></tr>
<tr><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-play.png" width="100%" alt="PLAY Galaga (Namco rev. B): press COIN + START together to come back to OSD/OS, or Esc on a keyboard" /></td><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-missing.png" width="100%" alt="Could not play Metal Slug: missing sp-s2.sp1, 000-lo.lo, sfix.sfix and 1 more, looked for in mslug.zip, neogeo.zip, and MAME's own lines" /></td></tr>
<tr><td>How to come back, in player 1's own buttons.</td><td>What the set lacked: here the Neo-Geo BIOS, neogeo.zip.</td></tr>
<tr><th>The Arcade screen</th><th>A game started from it</th></tr>
<tr><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-screen.png" width="100%" alt="The Arcade screen: ◄ Beat 'em Up ► 1/2 over seven games on an arc, Final Fight selected and marked a favorite; on the right its picture with Credit 2, and in a framed box under it Hi-Score 1ST 116,370 ACD, 2ND 89,760 .Z, 3RD 20,000 NIN, Maker Capcom and Play Time 1H 31M; under the list Final Fight (World, set 1) • 1989 • 2 Players, scrolling through" /></td><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-screen-play.png" width="100%" alt="Play ▶ Final Fight (World, set 1): press COIN + START together to come back to OSD/OS, or Esc on a keyboard; 2 credits go in as the game starts" /></td></tr>
<tr><td>One filter's games, with the selected game's picture, high scores and details. The pictures here are the games' own title screens, from progetto-SNAPS through ArcadeDB, and belong to the games' makers.</td><td>How to come back, and the credits going in.</td></tr>
<tr><th>The Arcade screen in the Orb look</th><th>A game starting in it</th></tr>
<tr><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-orb.png" width="100%" alt="The Arcade screen in the Orb look: the games on a glass panel at the right, the game's picture in a glass orb at the left, its high scores on a panel under it, BACK and PLAY buttons at the foot" /></td><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-orb-start.png" width="100%" alt="The Orb look as a game starts: the panels swung out and the screen going into the orb" /></td></tr>
<tr><td>The same screen in 3D: Settings → Look → Theme → Orb (<a href="#the-orb-look">The Orb look</a>).</td><td>The screen goes into the orb as the game starts.</td></tr>
</table>

## Setting it up

1. **MAME.** The OSD/OS image has MAME 0.276 and RetroArch, unless it was built with `OSDOS_ARCADE=0`. Elsewhere, install them (RetroArch is for step 5):

   | System | MAME | RetroArch |
   |---|---|---|
   | Raspberry Pi OS, Debian | `sudo apt install mame` | `sudo apt install retroarch` |
   | SteamOS, or a Linux with Flatpak | **MAME** from Discover (Desktop Mode), or `flatpak install flathub org.mamedev.MAME` | **RetroArch** from Discover, or `flatpak install flathub org.libretro.RetroArch` |
   | Mac | `brew install mame` | retroarch.com, or `brew install --cask retroarch` |
   | FreeBSD | `pkg install mame` | `pkg install retroarch` |
   | OpenBSD | `doas pkg_add mame` | `doas pkg_add retroarch` |
   | Windows | **Settings → Arcade → MAME → Download MAME**, or MAME from [mamedev.org](https://www.mamedev.org/) unpacked beside OSD/OS as a folder named `MAME` | **Settings → Arcade → FinalBurn Neo → Download RetroArch**, or RetroArch from retroarch.com unpacked beside OSD/OS as a folder named `RetroArch` |

   A MAME of your own goes in the data folder as `bin/mame` (`bin/mame.exe` on Windows), with its own folders beside it. The module looks there first, then for `mame` on the `PATH`, then for `/usr/games/mame`, `/usr/local/bin/mame` and `/opt/homebrew/bin/mame`, and on Linux last for Flathub's MAME, installed for the user or for everyone. On Windows it also looks for `mame.exe` beside OSD/OS, in a `MAME` or `mame` folder there, in `C:\mame` and in `MAME` under Program Files.
2. **The games.** Put the ROM sets in the games folder, one per game, named as MAME names the game, in lower case: `pacman.zip`, not `Pac-Man.zip`. A set is a zip, a 7z or a folder of the game's files.
   - BIOS sets (`neogeo.zip`) go beside them, or in a `bios` folder there.
   - Samples go in a `samples` folder there, a zip for each game (`dkong.zip`).

   The games folder is:
   - on the OSD/OS image, `Games/Arcade` on the card's OSD-OS partition (`/media/OSD-OS/Games/Arcade`);
   - elsewhere, `Games/Arcade` in the data folder's `media` folder;
   - or the folder **Settings → Arcade → Games Folder** names.
3. **Sets for this MAME.** A ROM set has to match the MAME that plays it: the image's is 0.276, and so are Debian trixie's and the one **Download MAME** brings on Windows. Homebrew on a Mac, Flathub and the BSDs' packages bring a MAME of their own, which follows MAME's releases and is newer today, so sets made for 0.276 may not all play there, nor theirs on the image: MAME renames, splits and redumps sets from one version to the next. `mame -version` in a terminal says which one a machine has. FinalBurn Neo, which comes with OSD/OS, is the same everywhere.
4. **Turn it on**: **Settings → Arcade → Enabled**.
5. **FinalBurn Neo** (optional), for online high scores and play with others. Its core comes with OSD/OS; it needs RetroArch.

ROM sets are copyrighted: use the games you are entitled to. MAME is free software (GPL-2.0 or later).

## Two screens

**Settings → Arcade → Screen** chooses how the games are listed, from the next time Arcade opens:

| Screen | What it is |
|---|---|
| **Original** | OSD/OS's own tree, by players, decade and maker ([below](#the-original-screen)) |
| **Arcade** (the default) | A cabinet's selection screen: one filter's games at a time, with the selected game's picture, high scores and details ([below](#the-arcade-screen)). It has a 3D look too ([The Orb look](#the-orb-look)) |

Both list the same games and share Recently Played and Favorites.

## The original screen

Arcade opens on a tree, which works as Local Files' does ([The tree](https://github.com/mehmetraif/OSD-OS/wiki/Local-Files#the-tree)).

| Folder | What it holds |
|---|---|
| **Online Games**, **LAN Games** | With **Online Play** or **LAN Play** on: the games others host that you have, and on your network the ones you don't too ([Playing together](#playing-together)) |
| **Recently Played** | The games played last, latest first, up to 30 |
| **Favorites** | The games added from a game's options, up to 100 |
| **Search** | The games whose name or set has every word typed |
| **All Games** | Every game, by name |
| **Players**, **Years**, **Makers** | The games by players at once, decade and maker: `Namco (Midway license)` is under **Namco** |
| **Not Recognized** | The files neither MAME nor FinalBurn Neo plays, and those whose name can't be a set's: `Street Fighter.zip`, or `PACMAN.ZIP` on a drive that tells cases apart |

The line under the tree describes the entry under the cursor. For a game it reads `1981 • Namco • 2 players • galaga.zip`, with `Imperfect in MAME` or `Not working in MAME` where MAME says so. What stands in the way of the list comes first: `The games folder can't be read: …`, `MAME is not installed` (while a game there needs MAME: not where the other engines play them all), `MAME could not list the games` ([Troubleshooting](#troubleshooting)).

### A game's options

Right on a game opens its options; on the Arcade screen, hold select. Back from what you open there (Game Details, a setting's choices, Add to Playlist) is the options again, the cursor on the line you left.

| Option | What it does |
|---|---|
| **Game Details** | The game's page ([Game Details](#game-details)) |
| **Vertical Games** | For a vertical game, while Settings → Screen → Rotation isn't turned: **Turned Right**, **Turned Left** or **Default**, as Settings → Arcade → Emulator Video → Vertical Games is ([A monitor on its side](#a-monitor-on-its-side-tate)) |
| **Difficulty** | For a game MAME plays whose board has a difficulty DIP switch ([Difficulty](#difficulty)) |
| **Add to Favorites** / **Remove from Favorites** | Puts it on Favorites, or takes it off. 100 at most: with that many, OSD/OS says **Favorites are full** and adds none until one is taken off |
| **Engine** | For a game both MAME and FinalBurn Neo have: **Auto**, **MAME** or **FinalBurn Neo** ([FinalBurn Neo](#finalburn-neo)) |
| **Host Online Game**, **Host LAN Game** | With **Online Play** or **LAN Play** on, for a game FinalBurn Neo or a recomp engine plays ([Playing together](#playing-together)) |
| **Play at Startup** / **Don't Play at Startup** | Starts the game every time OSD/OS starts, ahead of Settings → Startup → Start On. There is one for the whole app: choosing another replaces it |

## The Arcade screen

Arcade opens on a cabinet's selection screen, in letters sized for a CRT.

- **The list**, on the left: one filter's games, seven to a page. A heart marks a favorite.
- **The bar** over it: the filter, with ◄ ► while there are others, and the page (`1/4`).
- **The picture**, on the right, with the credits in its corner (`Credit 2`), and **the box** under it.
- **The help line**: the game's full name, then the details the box has no line for, as `Final Fight (World, set 1) • 1989 • 2 Players • CPS-1`.
- **The hint bar**: the keys.
- **The status icons**, at the right of the help line ([Status Icons](https://github.com/mehmetraif/OSD-OS/wiki/Settings#status-icons)).

**Border**, **Info Background**, **Hint Bar** and **Help Line** in Settings → Arcade change this screen ([Settings](#settings)). Hint Bar and Help Line apply here whatever Settings' own say.

| Key | Pad (JAMMA board) | Keyboard | What it does |
|---|---|---|---|
| ▲ ▼ | Joystick, D-pad | Arrows | The game before or after, round from the last to the first |
| ◄ ► | Joystick, D-pad | Arrows | The filter before or after |
| COIN | **COIN** (Back, Select, -) | **5** | Puts a credit in, up to 9 ([Credits](#credits)) |
| Select, START | Button 1 (A), **START** | **Enter**, **Space**, **1** | Plays the game, with the credits |
| Select, held | Button 1 (A), held | **Enter**, held | The game's options, after most of a second |
| Back | Button 2 (B) | **Esc**, **Backspace** | Leaves Arcade |

On a pad, COIN is its Back button, so here the pad's B is Back.

### List Style

<table>
<tr><th>Straight</th><th>Curved</th><th>3D Curved</th></tr>
<tr><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-list-straight.png" width="100%" alt="List Style Straight: seven games one under another as wide as the bar, Final Fight selected and out to the bar's left end" /></td><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-screen.png" width="100%" alt="List Style Curved: seven games on an arc, the middle of the page furthest right, Final Fight selected" /></td><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-list-3d-curved.png" width="100%" alt="List Style 3D Curved: nine games on the wheel, Final Fight a row under its middle, furthest out, the games over and under it smaller and fainter the further they are from it; the bar reads 4/9" /></td></tr>
</table>

**Settings → Arcade → List Style** lays the list out:

| List Style | How the games lie |
|---|---|
| **Straight** | One under another, a page at a time |
| **Curved** (the default) | On an arc, a page at a time |
| **3D Curved** | On a wheel, which turns once the selection reaches its top or bottom row. It holds nine games where Curved holds seven, and the bar shows the game (`12/512`) |

### The box under the picture

The box shows as many of these lines as it has room for, in this order:

1. **Play Time**, at the foot: how long the game has been played in OSD/OS (`1H 31M`, `Never`).
2. **Hi-Score**: the best three entries of the game's table, as the [High Scores](https://github.com/mehmetraif/OSD-OS/wiki/High-Scores) module reads it. `No Scores Yet` before the game has one.
3. **Achievements**, with a Web API key, for a game RetroAchievements has achievements of: those earned of all (`7/100`).
4. **Maker**, **Year**, **Players** and **System**, with `?` for what MAME doesn't say. System is the game's board: CPS-1, Neo-Geo, NAOMI…

**RA Hi-Score** takes Hi-Score's place for a game played in FinalBurn Neo with Online High Scores on: the top three of its RetroAchievements leaderboard ([FinalBurn Neo](#finalburn-neo)).

For a game without achievements, the list and the box hold:

| Room | List | Box |
|---|---|---|
| Hint Bar and Help Line on | 7 games | Hi-Score with three scores, Maker, Play Time |
| Hint Bar off | 8 games | Hi-Score with three scores, Maker, Year, Play Time |
| Help Line off | 8 games | Hi-Score with three scores, Maker, Year, Players, Play Time |
| Both off | 9 games | Hi-Score with three scores, Maker, Year, Players, System, Play Time |

[Screen Adjustment](#screen-adjustment) changes the room. A room under **Online Games**, **LAN Games** or **RetroArch Lobby** has no picture: the box takes the whole column and says what is known of the room.

### Screen Adjustment

<img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-screen-adjustment.png" width="100%" alt="Screen Adjustment: the Arcade screen inside a frame with an arrow beyond each side, ▲ above, ▼ below, ◄ and ► at the sides; the bar reads SCREEN ADJUSTMENT, the help line The frame's sides go to the screen's edges, and the hint bar [ESC]:DONE [▲▼◄►]:EXPAND [ENTER]:SHRINK HOLD:RESET" />

**Settings → Arcade → Screen Adjustment** opens the Arcade screen inside a frame, to fit it to your screen.

- ▲ ▼ ◄ ► move that side of the frame, a step at a time.
- Select switches between moving the sides out (**EXPAND**) and in (**SHRINK**).
- Select held puts the frame back where OSD/OS has it.
- Back keeps it and returns to Settings.

On a CRT, move each side to where the tube's edge cuts the picture off.

### Filters

◄ ► go round the filters [Menu Filters](#menu-filters) shows, in this order:

| Filter | What it holds |
|---|---|
| **All Games** | Every game, by name. Always there |
| **Favorites**, **Recently Played** | The favorites, by name; the games played last, up to 30 |
| **LAN Games**, **Online Games** | With **LAN Play** or **Online Play** on: the games hosted on your network, or in RetroArch's lobby and the recomp engines' lobbies, that you have, each marked with its engine (`[RA]`, `[CPS2R]`...). Select joins one. LAN Games has the ones you don't have too, marked **▼**: select downloads one from its host. With none, it says why. Online Games ends with **Join by Code**, which joins a recomp engine's match out of its lobby by its code |
| **RetroArch Lobby** | With **Online Play** on: every game hosted in RetroArch's lobby |
| **RetroAchievements** | With **Online High Scores** on and a Web API key: the games RetroAchievements has achievements or a leaderboard for that play in FinalBurn Neo |
| **Playable Online** | With **Online Play** on: the games FinalBurn Neo has that your machine has the memory to host, and the recomp engines' games |
| **Vertical Games** | The games whose screen stood upright in their cabinets |
| A genre (**Beat 'em Up**, **Fighting**, **Shmup**…) | The games of that genre ([Genres](#genres)) |
| **1 Player**…, **1980s**… | The games by players at once and by decade, **Year Unknown** last |
| A publisher (**Capcom**, **Namco**…) | The games of that maker, once turned on in Menu Filters. A company is one publisher: **Nintendo** covers Nintendo of America |
| **Not Recognized** | The files neither MAME nor FinalBurn Neo plays |
| **Search** | Last: the games its words find |

Three settings hide games from every filter and list, on both screens. Favorites and Recently Played keep the hidden games.

- **Hide Bootlegs** hides the sets marked as a bootleg or a hack, in the parentheses of the name (`Galaga (bootleg)`) or as the maker.
- **Hide Incomplete Games** hides the games [Check ROMs](#check-roms) found files missing of for every engine that knows them. A game a recomp engine plays, whose own check its set passed, stays.
- **Regions** hides the sets of the regions turned off: World, USA, Europe, Asia, Japan, Korea, China, Hong Kong, Taiwan, Hispanic, Brazil, Oceania and Others.

A set's region is the one in the parentheses of its name: `Street Fighter Alpha 3 (Euro 980904)`.

- `US` counts as USA, `Euro` as Europe and Sega's `Export` as World.
- A country counts as its region (Germany as Europe, Canada as USA, Australia as Oceania), and any other region as Others.
- A set of several regions is hidden once they all are off. A set whose name gives no region is always listed.

**Settings → Arcade → Start Filter** is the filter the screen opens on. One that isn't there, such as a genre no game has, opens on All Games.

### Search

Search is the last filter. While it is shown, the on-screen keyboard stands in the picture's frame.

- **►** from the list goes onto the keys. So does a letter typed on a keyboard.
- Each letter narrows the list at once. A game is found when its name or set has every word typed, in any order: `fighter street` finds Street Fighter II.
- **OK** goes down to the first game found. Back returns to the list with the words kept.
- COIN buys no credit while Search is shown.

### Menu Filters

<img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-menu-filters.png" width="100%" alt="Settings / Arcade / Menu Filters: the LISTS heading over Favorites, Recently Played, RetroAchievements, Playable Online, Vertical Games and Not Recognized, ON; the GENRES heading selected; the help line: Turns all of the choices under it on or off; the hint bar: [◄►]/[ENTER]:CHANGE ALL" />

**Settings → Arcade → Menu Filters** chooses the filters ◄ ► goes round. Its page lists them under five headings: **Lists**, **Genres**, **Players**, **Years** and **Publishers**.

- ◄, ► or select on a filter turns it **ON** or **OFF**.
- On a heading, they turn every filter under it on, or off once they all are on.
- Every filter is on until turned off, except the publishers, which are off until turned on.

### Genres

The genres come from **catver.ini**, progettosnaps.net's category list for MAME's games: a line for each game, such as `sf2=Fighter / Versus`.

- Put `catver.ini` in the games folder, or in `arcade` in the data folder.
- With neither and a connection, OSD/OS downloads the latest into `arcade` in the data folder. With no network it tries again by itself, a minute later at first, and an hour after the server didn't give it; **Read the Games Again** tries at once. Until it is there, **Menu Filters** has `Not Downloaded` on its **Genres** line, and why in the help line.

| Genre | catver.ini's categories |
|---|---|
| **Fighting** (Street Fighter II) | `Fighter / Versus`, `Versus Co-op`, `3D` and the other fighters |
| **Beat 'em Up** (Final Fight) | `Fighter / 2.5D`, `2D`, `Vertical`, `Field`, `Scrolling`; `Platform / Fighter` |
| **Shmup** (1942) | `Shooter / Flying` and every `Flying …`, `Gallery`, `Misc. Vertical`, `Misc. Horizontal` |
| **Run and Gun** (Metal Slug) | `Platform / Shooter …`, `Shooter / Walking` |
| **Light Gun** | `Shooter / Gun` |
| **Shooter** | The other shooters |
| **Platform** | The other platform games: `Run Jump`, `Fighter Scrolling`… |
| **Racing** | `Driving / …` |
| Any other (**Maze**, **Puzzle**, **Sports**…) | Its category up to the `/` |

### Pictures

A game's pictures are, in this order:

1. `titles/<set>.png` in the games folder, its title screen.
2. `snap/<set>_1.png`, `snap/<set>_2.jpg`… in the games folder: your own and those downloaded from RetroAchievements. They count up from 1; one after more than three numbers in a row are missing is taken for another machine's (a picture pack's `tmnt_104.png` is a pinball's, not Konami's TMNT's).
3. `snap/<set>.png` (or `.jpg`).
4. The first snapshot taken of it in MAME (F12 in the game), kept in `arcade/snap/<set>/`.

- A clone without pictures of its own shows its parent's.
- With more than one, the Arcade screen shows the next every 4 seconds.
- Without any, the frame says `No Picture` and the file it would be, with `No Web API Key` or `Web API Key Refused` where that is why.

**Settings → Arcade → Game Pictures** opens on **Source**, which sets where pictures are downloaded from: **Both** (the default: RetroAchievements, then progetto-SNAPS for the games still without a picture), **RetroAchievements**, **progetto-SNAPS**, or **Off**. Under it is **Download Pictures**, the cursor on it, then how many games have a picture, and whether each source is in use: **RetroAchievements** reads `No Key` without a Web API key and `Refused` when RetroAchievements turned the key down, its help line saying which.

#### Pictures from RetroAchievements

These need a **Web API Key** in **Settings → Arcade → RetroAchievements Account** ([FinalBurn Neo](#finalburn-neo)) and a connection. Online High Scores needn't be on.

- A game's title screen, a screenshot in play and its box art are downloaded the first time it is shown.
- They go in the games folder's `snap` folder with the first numbers free: `sf2_1.png`, `sf2_2.png`, `sf2_3.png`. A file already there is never written over.
- `snap/.retroachievements.json` notes what was downloaded. A picture you delete isn't downloaded again.

#### Pictures from progetto-SNAPS

[progetto-SNAPS](https://www.progettosnaps.net/), by AntoPISA, keeps a screenshot and the title screen of nearly every MAME game. OSD/OS gets them game by game from [ArcadeDB](https://adb.arcadeitalia.net/), by motoschifo. No key is needed.

- ArcadeDB is asked only about a game with no picture at all.
- The screenshot is saved as `snap/<set>.png` and the title screen as `titles/<set>.png`, never over a file there.
- `snap/.arcadedb.json` notes what ArcadeDB had. A set it had no pictures of is asked about again two months later.
- The pictures' copyright is the games' publishers'; they are free to use under fair use.

#### Download Pictures

**Settings → Arcade → Game Pictures → Download Pictures** looks for every game's pictures in the background, a game a second, as Game Pictures' Source allows.

- The Game Pictures page and the picture's frame say how far it has got (`Downloading 120/900`).
- Games whose pictures couldn't be had are tried again ten minutes later, up to three looks in a row.
- A look cut short goes on at the next start. **Read the Games Again** starts the same look.
- With less than 50 MB free on the games folder's disk it stops and the row says `Disk Full`. Free some room, then select **Download Pictures** again; it goes on by itself at the next start too.
- With nothing it could download, the row is dimmed and its help line says why: Source is Off, the Web API key is missing or refused while Source leaves progetto-SNAPS out, or the games folder's `snap` folder can't be written.

### Credits

COIN puts in a credit, up to 9, shown as `Credit 2` on the picture. The credits go in with the next game played in MAME, FinalBurn Neo or TAD reComp in RetroArch, 5 seconds after it starts.

- On a Mac, the BSDs and a Linux whose RetroArch is the distribution's, a game played in RetroArch takes none: insert a coin in the game. RetroArch has one way in for them, a port that other machines on the network reach too, except in the RetroArch OSD/OS brings on the image and in its Linux packages. On Windows they are put in by pressing the coin key, **5**, for you: keep RetroArch's window in front as the game starts.
- They are spent once the game starts, even if it then stops with an error.
- A game still starting up then may not count them all: insert a coin in the game.
- A game played with others takes none, nor does one a recomp engine plays ([CPS-2 Recomp](#cps-2-recomp) and the rest), on which the screen shows no credits and COIN buys none. Insert a coin in the game; the credits bought before stay for the next game that takes them.

**Free Play.** **Settings → Arcade → Play Mode** is **Credits** by default. **Free Play** puts 9 credits in with every game: the picture says `Free Play`, and COIN buys none.

### Attract Mode

**Settings → Arcade → Attract Mode** makes the Arcade screen go through its games on its own when left alone, a game every six seconds. It is Off by default.

- **In Order** goes down the list and round; **Random** picks a game at random each time.
- **Attract After** sets how long the screen is left alone first: 30 sec, 1 min (the default), 2 min or 5 min.
- The first button or key ends it and does nothing else. COIN also puts in a credit.
- It waits on Search, Online Games, LAN Games and RetroArch Lobby, and on a filter of fewer than two games.
- Where it can begin, the screen saver (Settings → Screen → Screen Saver) waits, whichever of the two times is shorter.

### The Orb look

<table>
<tr><th width="50%">The list</th><th width="50%">A game starting</th></tr>
<tr><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-orb.png" width="100%" alt="The Arcade screen in the Orb look: the games on a glass panel at the right, the game's picture in a glass orb at the left, its high scores on a panel under it, BACK and PLAY buttons at the foot" /></td><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-orb-start.png" width="100%" alt="The Orb look as a game starts: the panels swung out and the screen going into the orb" /></td></tr>
</table>

Settings → Look → **Theme** → **Orb** draws the Arcade screen in 3D, in x-ray glass. The keys do what they do on the screen above.

- The games are on a panel at the right, eight to a page. The game's pictures are in the orb at the left.
- Settings → Look → Effects → **Orb Fog** chooses the fog behind: **Picture** (the default) or **Live** (more work for a Raspberry Pi's GPU).
- A game started goes into the orb for about two and a half seconds, in which no key counts.
- Screen Adjustment, Hint Bar and Help Line apply; List Style, Border and Info Background don't, and Settings → Arcade shows them dimmed, the help line saying why.

The Orb look needs a GPU and Qt Quick 3D. Without them the screen is drawn flat, and the log says `[Arcade] the Orb look needs Qt Quick 3D: the Arcade screen's own is drawn`.

- The OSD/OS image and `install.sh` (both since 0.0.31) and the Mac and Windows builds bring Qt Quick 3D.
- Elsewhere, install `qml6-module-qtquick3d` and `qml6-module-qtquick3d-helpers` on Linux, `qt6-quick3d` on FreeBSD, `qt6-qtquick3d` on OpenBSD.

**A Raspberry Pi set up before 0.0.31** has no Qt Quick 3D, and Settings → System → Update doesn't install it. Install it once, from SSH or Exit to Terminal, as a user who can use `sudo`:

```sh
sudo apt update
sudo apt install qml6-module-qtquick3d qml6-module-qtquick3d-helpers
sudo reboot
```

Running `install.sh` again does the same ([Installation → Updating with install.sh](https://github.com/mehmetraif/OSD-OS/wiki/Installation#updating-with-installsh)). An image built without a password has no `sudo` ([The user, its password and sudo](https://github.com/mehmetraif/OSD-OS/wiki/The-OSD-OS-Image#the-user-its-password-and-sudo)): flash the image of 0.0.31 or later instead.

### Favorites as a file

**Settings → Arcade → Favorites** keeps the favorites as `osdos-favorites.txt` in the games folder. The page opens on **Export** and **Import**, how many favorites there are under them. **Export** writes it, a game's set a line, its title after a `#`:

```
# OSD/OS's Arcade favorites: a game's set a line, its title after the #.
1942         # 1942 (Revision B)
sf2          # Street Fighter II: The World Warrior
```

**Import** adds the games the file names that aren't favorites yet, up to 100 favorites in all. Anything after a `#` is left out, so a list typed by hand, one set a line, works too. [Export to OSD/OS Setup](https://github.com/mehmetraif/OSD-OS/wiki/Settings#export-to-osdos-setup) carries the favorites as well.

### Difficulty

**Difficulty**, in a game's options, sets the board's difficulty DIP switch before the game starts, as `Difficulty: Normal`. MAME keeps it for the game, as if set in its own menu (Tab → DIP Switches).

- **Which games**: those MAME plays whose switch it calls Difficulty, Game Difficulty or Difficulty Level. A game FinalBurn Neo plays has no Difficulty in its options.
- **Boards without the switch** (CPS2, CPS3, the Neo-Geo, most from the late 1990s on): set the difficulty in the game's service menu (F2 in MAME).

### A monitor on its side (TATE)

<img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/arcade-tate.png" width="360" alt="The Arcade screen on a monitor turned on its side: the game's picture, upright and 3:4, at the top left beside the box of its high scores and details, the bar and the games under them across the screen's width, the help line and the hint bar at the foot" />

Three settings turn the picture for a monitor on its side. **Turned Right** has the monitor's top on the right as you face it, **Turned Left** on the left.

| The monitor | Setting |
|---|---|
| Stays turned | **Settings → Screen → Rotation** |
| Is turned for vertical games | **Settings → Arcade → Emulator Video → Vertical Games**: only the vertical games are turned |
| Is turned for one game | **Vertical Games** in the game's options, which goes before Settings → Arcade → Emulator Video → Vertical Games |

With Settings → Screen → Rotation turned:

- The games stand upright on it: a vertical game fills the screen, a horizontal one lies across its middle.
- The Arcade screen takes a tall layout of its own. The Orb look isn't drawn.
- The menus keep their 4:3 design, in a band across the screen's middle. Videos are turned too.
- The controls stay as they are.

A desktop's monitor is turned in the system's display settings; OSD/OS then lays itself out the same way.

The recomp engines' programs turn only the games made for a monitor on its side, and not every way: **Spelunkomp** turns its vertical games for a monitor turned either way, **CPS-2 Recomp** turns Dimahoo for one Turned Left only, and **SF3comp** and **Neogecomp** turn none. A game they can't turn, a horizontal one with Settings → Screen → Rotation turned among them, plays in MAME or FinalBurn Neo on Auto, which turn every game; with the recomp engine chosen in its options, it stands up on the screen as it is.

## Game Details

**Game Details**, in a game's options, opens a page of the game. Under its title is a line of what it is: maker, year, players, system, play time, and what [Check ROMs](#check-roms) found missing (`2 Files Missing for MAME`). Its achievements on RetroAchievements follow.

- **How many**: `2 of 3 Earned • 35 of 40 Points`; without a signed-in account, `3 Achievements • 40 Points`.
- **The list**: **Earned**, then **Not Earned**. The help line says what the selected one asks for, and `Earned 2026-03-14 in Hardcore` or `Not Earned Yet`.
- **The badges** are saved in the games folder's `snap` folder as `achieve_sf2_12345.png` (`achieve_sf2_12345_lock.png` for the grey one).

The achievements are read with the account's **Web API Key**, and its **User Name** for which you have earned ([FinalBurn Neo](#finalburn-neo)). Without them the page says why:

- `Achievements need a Web API key`
- `RetroAchievements refused the Web API key`

With either of those two, **►** (`[►]:SET KEY`) opens **Settings → Arcade → RetroAchievements Account** over the list, and back from it returns to Game Details, the achievements read again. Not while [Cabinet Lock](https://github.com/mehmetraif/OSD-OS/wiki/Settings) keeps Settings shut.
- `RetroAchievements could not be reached`
- `RetroAchievements has no achievements for this game`

## Reading the games

Names, years, makers, players and systems come from MAME. Those of a set only FinalBurn Neo has come from FinalBurn Neo's list.

- Each time it opens, the module asks MAME about the sets new in the folder: all of them the first time.
- The first time, the tree shows `loading…` and `Reading the games…` until MAME has answered. After that the games it knows are listed at once, and the new ones come into the list as MAME answers, `Reading the games…` under it meanwhile.
- What MAME said is kept in `arcade/games.json` in the data folder until MAME itself changes.
- **Settings → Arcade → Read the Games Again** asks about every set again, then looks for every game's pictures.

## Check ROMs

**Settings → Arcade → Check ROMs** says whether each game's files are whole, for MAME and for FinalBurn Neo. Start it with **Check ROMs**, the page's first row, the cursor on it, which shows how far it has got: nothing starts it by itself. What the last check found is under it. It takes a few minutes on a Raspberry Pi, and a game started meanwhile holds it (`Waiting`). Started while the games are still being read, it waits for that too, and then checks them all.

<img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/check-roms.png" width="480" alt="Settings → Arcade → Check ROMs: the Check ROMs row first with the cursor on it, then Last Check Never and the counts of Complete, FinalBurn Neo Only, MAME Only, Incomplete and Not Checked games">

The page counts the games: **Complete** (whole for every engine that knows them), **FinalBurn Neo Only** and **MAME Only** (whole for one engine), **Incomplete** (whole for neither) and **Not Checked**. What the check found is used at once:

- **The engine**: with **Engine** at Auto, a game missing files for one engine plays in the other.
- **Online and LAN play**: a game missing files for FinalBurn Neo isn't offered for hosting, and a room of it can't be joined.
- The log names the files a game lacks.

A game whose file, parent or BIOS set changes is **Not Checked** until the next check; so is every game after an update of MAME or FinalBurn Neo. The results are kept in `arcade/romcheck.json` in the data folder.

## Playing

Select on a game in the tree, or select or START on the Arcade screen. The game starts under a loading screen, then MAME has the screen for as long as the game runs.

**Settings → Arcade → Start Info Screen**, On by default, shows a screen before the game: **PLAY ▶**, the game's name and how to come back.

- From the tree, the first game after OSD/OS starts waits a second and a half; the games after it don't wait.
- From the Arcade screen, every game waits three seconds. The screen says `2 credits go in as the game starts`, or `No credit: insert a coin in the game`. COIN puts in another; START or select starts at once.
- Back in that time cancels the game and keeps the credits.

Every engine's way to its menu and out of a game, in one table: the [cheat sheet](https://github.com/mehmetraif/OSD-OS/wiki/Cheat-Sheet#in-an-arcade-game).

**Coming back**: press **Coin and Start together** on any player's controller, or **Esc** on a keyboard. The screen names them as player 1's controller does: `COIN + START` on the JAMMA board's sticks, `BACK + START` on most pads, `SELECT + START` or `- + +` on a pad whose buttons are named so ([Button names](https://github.com/mehmetraif/OSD-OS/wiki/Controls#button-names)). A button changed in MAME's menu for UI Cancel replaces this way back. On the Pi, with a remote alone, **hold its Back for two seconds**: the game ends as by its own way back, in every engine.

A recomp engine's game ([CPS-2 Recomp](#cps-2-recomp), [SF3comp](#sf3comp), [Spelunkomp](#spelunkomp), [Neogecomp](#neogecomp)) opens its own menu on those (its training mode, every option, and **Quit game**): on Linux, the OSD/OS image too, **hold Coin and Start** (Back and Start on most pads) **for two seconds** to come back, a tap opening the menu; on Windows, macOS and the BSDs, press them for its menu and choose **Quit game** there. **Esc** on a keyboard opens its menu too. The screen before the game says which. [TAD reComp Programs](#tad-recomp)' games have no menu: hold Coin and Start for two seconds, or press Esc, on every system. There Coin and Start are those of player 1's [Game Buttons](https://github.com/mehmetraif/OSD-OS/wiki/Controls#game-buttons), which the programs read, and the screen before the game names them so.

MAME's own menu is **Tab** on a keyboard, or the controller's guide button: **MODE** on the JAMMA board.

A game that couldn't start, or that MAME ended with an error, shows what went wrong and MAME's last lines ([Troubleshooting](#troubleshooting)).

A game that ended as it should goes straight back to the list. On a Raspberry Pi that ran short of power or slowed itself down during the game, a screen with the game's name says so first, the first time each happens after OSD/OS starts ([The game's socket](https://github.com/mehmetraif/OSD-OS/wiki/The-OSD-OS-Image#the-games-socket)); back goes on to the list.

## Players and buttons

MAME's players are the ones **Settings → Controls → Players** sets ([Controls](https://github.com/mehmetraif/OSD-OS/wiki/Controls#players)): player 1's controller is MAME's joystick 1, up to player 6.

| On the controller | In MAME, for that player |
|---|---|
| Joystick or D-pad | The joystick |
| Buttons 1 to 6 (A, B, X, Y, LB, RB on a pad) | Buttons 1 to 6 |
| **Coin** (Back, Select) | Coin |
| **Start** | Start |

- On the JAMMA board that is the cabinet's own layout, with the kick harness's buttons 4 to 6.
- Change a game's buttons in MAME's menu (**Tab → Input Settings**); MAME keeps them in `arcade/cfg`.
- Two pads of the same model: MAME can't tell them apart by name. On Linux OSD/OS gives MAME the players' pads in their order, so each plays as its player; elsewhere one of them takes the place MAME's own order gives it.
- MAME takes the pads connected as the game starts: connect a player's pad before choosing the game.
- Buttons changed in MAME's own menu come before the Game Buttons; the log says which, as the game starts.
- Keyboards play with MAME's keys, in every engine alike: player 1 the arrows, Left Ctrl, Left Alt, Space, Left Shift, Z, X, C and V, **5** coin and **1** start; player 2 R, F, D, G, then A, S, Q, W, E, 6 and 2; player 3 I, K, J, L, then Right Ctrl, Right Shift, Enter, 7 and 3; player 4 the keypad's 8, 2, 4, 6, then its 0, . and Enter, 8 and 4.
- Six-player games take the JAMMA board's two sticks and four pads over USB or Bluetooth.

**Game Buttons.** A pad's own page in Settings → Controls says which of its buttons is each of a cabinet's: Button 1 to 8, Coin and Start ([Controls → Game Buttons](https://github.com/mehmetraif/OSD-OS/wiki/Controls#game-buttons)).

- A player whose pad has them plays every game with them, in MAME, and in FinalBurn Neo off line.
- A pad SDL knows by its kind starts on **Auto**: a game of five buttons or more (Street Fighter II, Mortal Kombat, Killer Instinct) on **Fighting 6**'s buttons, any other on **Neo Geo 4**'s. Which is which comes from MAME's own list of the games, which OSD/OS carries; a version of a game newer than that list goes by its original. Online, Auto plays as Engine's.
- What is changed in MAME's menu comes before them: **Input Settings → Input Assignments (general)** for every game (`arcade/cfg/default.cfg`), and a game's own for that game.
- In a game played with others, the host's layout holds for every player ([Players](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#players)).

## High scores

With **Save High Scores** on (the default), MAME runs with its hiscore plugin, which keeps the high score tables of the games that forget them when switched off.

- The tables are in `arcade/hiscore/<game>.hi` in the data folder, for the games MAME's `hiscore.dat` knows.
- Games that keep their own scores in NVRAM keep them in `arcade/nvram`.
- A table is saved when the game closes with Coin and Start, and a few seconds after a new score goes in.
- The [High Scores](https://github.com/mehmetraif/OSD-OS/wiki/High-Scores) module shows the tables.

## MAME's page

**Settings → Arcade → MAME** shows the MAME the games play in:

- **MAME**: **Installed**, with where it is on the help line; **Downloaded** for the one OSD/OS fetched; or **Not Installed**.
- **Hiscore Plugin**: whether it is beside MAME. A MAME of your own needs its `plugins` folder beside it.

**Download MAME**, on Windows only, shows while no MAME is found.

- It fetches MAME 0.276 for 64-bit Windows from mamedev's releases on GitHub, some 100 MB, and checks it against the SHA-256 mamedev publishes for it before any of it is unpacked.
- It unpacks into `arcade/mame` in the data folder, which takes up to half a gigabyte of memory and about 700 MB of disk.
- The row is then **Download MAME Again**, which replaces that folder whole.
- The same download starts with select on the `MAME is not installed` screen, where it says `DOWNLOAD MAME`.
- A download that fails says why and leaves what was there: `github.com answered 404`, `The file is not a 7z archive`, `The download has no mame.exe`, `The download is not the file expected` (its SHA-256 isn't the release's), or a disk that couldn't take it.
- When an update of OSD/OS plays with a newer MAME, the one downloaded before is replaced by itself, as RetroArch is. With no network it is tried again by itself, a minute later at first, and the row says `Not updated to …` with the reason until then.

## FinalBurn Neo

FinalBurn Neo is a second arcade emulator, played here in RetroArch as a libretro core. It plays the games it has, some 8,400 arcade sets, from the same games folder. It brings what MAME lacks: RetroAchievements, and play with others.

**Engine**, in a game's options, chooses which emulator plays the game:

| Engine | The game plays in |
|---|---|
| **Auto** (the default) | The recomp engine that plays its set, where one is installed ([CPS-2 Recomp](#cps-2-recomp) and those after it). Else FinalBurn Neo, for a game it has, while **Online High Scores** is **RetroAchievements**, **Online Play** or **LAN Play** is on, or no MAME is installed. MAME otherwise. A game one of the two says doesn't work in it plays in the other, where it works. In a recomp engine's own list (the **CPS-2 Recomp** filter or folder, and the others'), Auto is that engine for every game it plays. The option names its pick: `Engine: Auto (MAME)` |
| **MAME** | MAME, always. With none installed the option reads `MAME (Not Installed)` |
| **FinalBurn Neo** | FinalBurn Neo. MAME where FinalBurn Neo isn't installed or hasn't the set |
| **TAD reComp**, **CPS-2 Recomp**, **SF3comp**... | That recomp engine, offered for the sets it plays |

**Online High Scores**, **Online Play** and **LAN Play** don't take a game out of its recomp engine: it plays over the network there too ([The recomp engines' games](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#the-recomp-engines-games)). It has no RetroAchievements there: for them, set the game's **Engine** to **FinalBurn Neo**.

**Its sets**

- Most of a ROM set for MAME 0.276 plays in FinalBurn Neo too. A set that doesn't stops with a notice naming the files; **Engine: MAME** plays it.
- A Neo-Geo game needs `neogeo.zip`, beside the games or in their `bios` folder.
- It plays a zip or a 7z, not a folder of files.
- A set MAME doesn't know that FinalBurn Neo has is listed as a game, and always plays in FinalBurn Neo.

**Playing**

- Come back as from MAME. A keyboard plays players 1 to 4 with MAME's keys, as in MAME: **5** and **1** coin and start for player 1, the arrows, Left Ctrl, Left Alt, Space and so on, each button where the game has it.
- The JAMMA board's sticks, and a pad with Game Buttons of its own, have FinalBurn Neo's **6-Button Panel**: buttons 1 to 3 in the top row and 4 to 6 below.
- RetroArch's menu is **F1** on a keyboard. A change made there lasts that game; FinalBurn Neo's own **Core Options** are kept.
- A game's state is saved and loaded in that menu (**Quick Menu → Save State**, **Load State**), except in hardcore mode. RetroArch's other keyboard shortcuts (F2 and F4 for the states, Space to fast-forward, P to pause, R to rewind and the rest) are off: many are keys the games play with.
- On a Mac, RetroArch from retroarch.com or Homebrew reads pads through Apple's Game Controller framework rather than SDL. OSD/OS writes the buttons in its numbers, but the players have the pads in the order macOS gives them, four at most. RetroArch 1.22 and older give FinalBurn Neo a pad's buttons there where Apple puts them, whatever OSD/OS binds, so the 6-Button Panel and Game Buttons can't move them: the sticks follow the binds, and so do TAD reComp's buttons.

**Online High Scores**, set to **RetroAchievements**, plays FinalBurn Neo's games signed in to your RetroAchievements account, in **hardcore** mode: no save states, rewinding or cheats. Only hardcore scores go on the leaderboards.

- OSD/OS sets the core option **Allow patched romsets** to disabled before each such game, as hardcore needs.
- A cheat turned on in the core options pauses hardcore (`Hardcore paused. Setting not allowed: …`): turn it off in RetroArch's menu (F1 → Core Options).

Sign in under **Settings → Arcade → RetroAchievements Account**:

1. Make an account at retroachievements.org.
2. Type **User Name**, then **Password** (each reads **Not Set** until it is typed), then **Sign In**, which is dimmed until both are typed. The **Account** line says **Not Signed In**, then **Signing In** for a moment, then your user name.
   - **Not Signed In** again: RetroAchievements' reason is under **Password** (`Invalid User/Password combination`). Type it again.
   - **At the Next Game**: no connection. RetroArch signs in as the next FinalBurn Neo game starts.
3. Type the **Web API Key**: your account's key, from retroachievements.org's **Settings** page, under **Keys**. It is not the password. The page says **Working**, **Set** while it can't be checked, or **Refused**.

The key is for the leaderboards, the games' pictures and the achievements in Game Details. **Forget Web API Key** removes it; **Sign Out** forgets the account and its token. Each asks first ("Forget the Web API key?", "Sign out of RetroAchievements?"), with **Cancel** under the cursor. The password is never saved. On the OSD/OS image and a Raspberry Pi, the RetroArch that comes with OSD/OS sends it over https, and only to a server whose certificate it has checked. A system's own RetroArch built without TLS, as Debian's and Ubuntu's packages are, sends it over plain HTTP: use one you use nowhere else there.

**RA Hi-Score.** With Online High Scores on RetroAchievements and a key, the Arcade screen's box shows each FinalBurn Neo game's leaderboard, kept ten minutes. For a game with no leaderboard, or while it is read or can't be, the box shows this machine's own table. With no table either, it says `Reading…`, or `Not Reachable` without a connection or with a key refused.

The High Scores module shows MAME's tables only: a game played in FinalBurn Neo keeps no table on the machine.

### The core and RetroArch

FinalBurn Neo comes with OSD/OS on every system, built from one commit of it. RetroArch and MAME are the OSD/OS image's versions ([The same engines on every machine](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#the-same-engines-on-every-machine)).

**Settings → Arcade → FinalBurn Neo** opens on the core's download, the cursor on it, then shows RetroArch, the core, and how many games its list has.

- The core reads **With OSD/OS**, **Latest** after an upgrade, or **Installed**. Its line names the commit and date OSD/OS brought, as `77016b4 (261108)`.
- **Upgrade to Latest** fetches the core libretro builds every night, about 35 MB, into `arcade/retroarch` in the data folder. libretro gives no checksum for it, so OSD/OS can't check it as it does everything else it downloads to run: its own core comes checked with OSD/OS. Machines playing together need the same core, so play with others on OSD/OS's.
- **Download Latest Again** fetches a newer one. **Back to OSD/OS's Version**, under it, deletes it once you answer **Go Back** to "Go back to OSD/OS's version? The download is deleted" (**Cancel** is under the cursor). Core options, remap files, saves and save states stay.
- The BSDs have no such row. A build of OSD/OS from source without the core has **Download** instead.
- A download that brings nothing for a minute, or grows past 64 MB, is given up.

OSD/OS's core is in the bundle on a Mac and beside `osdos.exe` on Windows. Elsewhere it is in `lib/osdos/` under the app's folder (`/opt/osdos` on the image, `/usr/local` on the BSDs). Its licence is on **Settings → System → About**: it may be used and shared, never sold.

A remap file of your own (**Save Core Remap File**, **Save Content Directory Remap File** or **Save Game Remap File** in RetroArch's menu) is loaded in place of OSD/OS's, and a config override of yours that changes the controls (**Quick Menu → Overrides**) is laid over OSD/OS's settings. With either, the JAMMA board's sticks play the cabinet's buttons by number rather than on the 6-Button Panel, and a pad's Game Buttons are left out, played alone and hosted; the log names the file. Delete it to have OSD/OS's back.

**Download RetroArch**, on Windows only, shows while no RetroArch is found. It works as Download MAME does ([MAME's page](#mames-page)). libretro publishes no SHA-256 for its build, so the one OSD/OS checks the download against is that of the file as libretro's server had it when the version was chosen.

- It fetches RetroArch 1.20.0 for 64-bit Windows from libretro's build server, some 200 MB.
- It unpacks into `arcade/retroarch/RetroArch-Win64` in the data folder, which takes some 400 MB of memory and about 750 MB of disk.
- The row is then **Download RetroArch Again**.
- A RetroArch installed elsewhere (a `RetroArch` folder beside OSD/OS, `C:\RetroArch-Win64`, Program Files, Steam's) has no such row.
- Its own messages: `buildbot.libretro.com answered 404`, `The download has no retroarch.exe`.

## The engines as modules

The recomp engines, each a program per game, are the Arcade's modules: **Settings → Arcade** begins with them under **MODULES**, as TV / Movie's page has its modules. They are [CPS-2 Recomp](#cps-2-recomp), [SF3comp](#sf3comp), [Spelunkomp](#spelunkomp), [Neogecomp](#neogecomp) and [TAD reComp Programs](#tad-recomp). MAME and FinalBurn Neo are under **EMULATORS**, further down.

- **◄ ►** turns one on or off. One that isn't here yet asks first, with its size: **Download** fetches it, the row showing the percentage, **Waiting** while another's download goes on, or **Failed** with the reason on the help line.
- **On**, its games play in it and its list is in the Arcade.
- **Off**, its list is gone and its games play in the other engines. Its programs, settings and saves stay, so it is on again at once. A download under way is stopped.
- **Select** opens its page: **Enabled**, **Show on Main Menu**, its version, **Download Again**, the games it plays and **Remove**, which is what frees its room.
- **Show on Main Menu**, off unless you turn it on, gives the engine a row of its own on the main menu, after the modules'. It opens the Arcade on that engine's list, whatever Start Filter says.
- **After an OSD/OS update**, the engines that are here go up to the new version by themselves, on or off. An engine that comes new with the update is turned on and downloaded by itself too, where one you downloaded before is on; turn it off, and it stays off. With none of those on, nothing is downloaded. It happens quietly, a bit at a time: nothing is downloaded or unpacked while a video, a game or the browser is on the screen, and the engine's page says **Waiting** until a moment after it.
- An engine OSD/OS's package brings (SF3comp on a Raspberry Pi, four of them on FreeBSD and OpenBSD) is on from the start.
- A LAN game played in an engine that is off here turns it on as you join.

## CPS-2 Recomp

[CPS-2 Recomp](https://github.com/tmcleroy/cps2recomp), by Tommy McLeroy and its contributors, plays Capcom's CPS-2 and CPS-1 games as native programs, not emulated: each of its 103 games (Street Fighter Alpha 2, Darkstalkers, Marvel vs. Capcom...) is a program of its own, made from one exact ROM set, with a training mode, widescreen and its own menu. It is the Arcade's third engine, beside MAME and FinalBurn Neo.

**Installing it**

- On Linux (arm64 and x86_64, the OSD/OS image too), 64-bit Windows and macOS, turn **CPS-2 Recomp** on under **MODULES** in **Settings → Arcade** ([The engines as modules](#the-engines-as-modules)). OSD/OS asks first, saying how big it is, then fetches its project's release, the version OSD/OS pins, into `arcade/cps2recomp` in the data folder, the percentage on its row ([Engines and disk space](#engines-and-disk-space) has what the engines take). Its programs hold the games' code translated to C++, so OSD/OS never ships them: they come only when you ask, checked against the SHA-256 OSD/OS pins before anything of them is unpacked.
- Its page then has **Download Again**. After an OSD/OS update that pins a newer version, OSD/OS downloads it in place of the one you have by itself as it starts (or once the game it starts with has ended), and the page shows its progress; should that fail, the page's first line says why, the row reads **Update to** that version, and OSD/OS tries again: by itself while it runs where the network wasn't up yet, else at its next start. The games keep playing meanwhile: one the version you have plays goes on in it, also while the newer one downloads, which takes its place once you leave the game; one only the newer version plays goes to FinalBurn Neo or MAME until that is there. The same goes for SF3comp, Spelunkomp, Neogecomp and TAD reComp Programs, each that is installed. Its games' settings and saves, in `user/` in its folder, stay.
- One engine downloads at a time: asked while SF3comp's or Spelunkomp's goes on, the row reads **Waiting** and its download starts once the other's has ended.
- **Remove**, on its page, turns it off and takes it away, with those settings and saves, once you answer "Remove CPS-2 Recomp?".
- On FreeBSD and OpenBSD it comes with OSD/OS's package ([below](#on-freebsd-and-openbsd)). Elsewhere the row is dimmed.

**Its games**

- Once it is there, it is on. Each set of the games folder that is one of its games is checked file by file against the set its program is made from (their CRC-32s, from the zip's or 7z's table, nothing unpacked), and a set that passes plays in it on **Engine: Auto**. The page's **Games It Plays** counts them, without the sets of a game the version installed has no program for.
- A clone's set needs its parent's zip beside it, as in MAME. Another region's set of a game (Japan's, Asia's) plays where its own program and key files are there.
- It reads a set as a zip, a `.7z` or a folder, and its parent's archive beside it, as they are.
- A set that doesn't pass plays in MAME or FinalBurn Neo as before, and its [Game Details](#game-details) say which file: `CPS-2 Recomp: <file> is not the file its program is made from (CRC32 …, expected …)`.
- **Engine**, in a game's options, offers **CPS-2 Recomp** beside MAME and FinalBurn Neo for the sets it plays, and Auto reads `Auto (CPS-2 Recomp)`. MAME or FinalBurn Neo chosen is kept. On a monitor on its side, Auto passes a game to MAME or FinalBurn Neo where its recomp engine can't turn it ([A monitor on its side](https://github.com/mehmetraif/OSD-OS/wiki/Arcade#a-monitor-on-its-side-tate)).
- The Arcade screen has a **CPS-2 Recomp** filter, and the original screen a folder, of the games it plays. A game chosen there plays in CPS-2 Recomp, unless another **Engine** was chosen for it. Menu Filters and Start Filter offer it.
- Vampire Savior's definitive edition, whose program reads two sets at once, isn't offered.

**Playing**

- The game starts full screen. Insert a coin in the game with COIN, or set Free play in its menu: credits bought on the Arcade screen and **Play Mode** don't reach it.
- **Coin and Start together** open its menu: its training mode, every option, and **Quit game**. On Linux, the OSD/OS image too, **hold** them **for two seconds** to come back to the Arcade; on Windows, macOS and the BSDs, choose **Quit game** there. **Esc** on a keyboard opens its menu too.
- Each player's [Game Buttons](https://github.com/mehmetraif/OSD-OS/wiki/Controls#game-buttons) reach it: as a game starts, OSD/OS writes the player's Buttons 1 to 6, Coin and Start into the game's settings as its gamepad's punches and kicks (light, medium, heavy), coin and start. Auto plays a game of up to four buttons as Neo Geo 4 and any other as Fighting 6, as in MAME. With **Engine's**, its own layout stands, and what its menu's Controllers page sets; a JAMMA board's stick gets its buttons 1 to 8 in order, as in MAME. A button on the right stick (an N64 pad's C buttons) is none there: the programs bind buttons and triggers only. Each player gets the pad [Settings → Controls → Players](https://github.com/mehmetraif/OSD-OS/wiki/Controls) gives them, written into the game's Controllers settings; a pad that is no player's goes to the first player without one. Its programs find each pad as OSD/OS does: a pad their own SDL would drive through a driver of its own (some 8BitDo, Flydigi and ZUIKI pads, a Switch 2 controller, a Steam Controller) is read through the system's driver instead, so that it is known by the same ID. The log's `[Arcade] game starts in` line names each player's pad and that ID.
- A keyboard plays players 1 to 4 with MAME's keys ([Players and buttons](#players-and-buttons)), which OSD/OS writes into the game's settings as it starts; SF3comp, Spelunkomp and Neogecomp take them alike, TAD reComp Programs have them by themselves.
- Its menu confirms with the face button player 1's **Select / OK** is on in Settings → Controls: the right one where that is the only one, as on a pad set up the way Nintendo's are, else the bottom one, the other going back. With a JAMMA board's stick among the players, the shoulder buttons (the stick's Buttons 5 and 6) don't change its pages' tabs; **Left** and **Right** on the row of tabs do. The same holds for [SF3comp](#sf3comp) and [Neogecomp](#neogecomp).
- Its menu's Display page draws the picture, and its **Picture shape** is set for each game from **Screen Shape** and **Game Picture**. On a screen whose pixels aren't square (a TV's 720 x 480 over composite), OSD/OS sets it to **Fill**, which the TV shows 4:3: the game drawn 4:3 there would look narrower, black at its sides. **Fit to Screen** sets **Fill** on any screen. With square pixels the menu's own choice stands. A vertical game on a TV's or a cabinet's mode whose pixels aren't square (720 x 480, 720 x 240, 1920 x 240) can't keep its shape there, with any setting: its program draws it the cabinet's shape in those pixels, or over the whole screen, whichever is nearer. With [its own video mode](#a-games-own-video-mode), on a JAMMA cabinet, it keeps it. The rest of **Emulator Video** and **Show Stats** don't reach it. [A game's own video mode](#a-games-own-video-mode) does: the board's 224 lines at 59.64 Hz.
- On a Raspberry Pi's console, with no desktop, it draws through the SDL 3 that comes with the OSD/OS image and the Raspberry Pi tarball. Its Display page's **Shader** is off there whatever its menu says: a shader needs OpenGL 3.3, which a Raspberry Pi doesn't have. Chosen in its menu during a game, the game ends; it starts again without the shader.
- Each game keeps its settings, the board's memory (its high scores and the board's own settings), its save states and its screenshots in `arcade/cps2recomp/user/<the game's name>`, the folder its own launcher uses, so they last from one game to the next. The High Scores module doesn't read those scores.
- **Online Play** and **LAN Play** play its games in its own program: its matches are listed in **Online Games** and **LAN Games** with its mark, **Join by Code** joins one hosted out of its lobby, and **Host Online Game** and **Host LAN Game** host one ([The recomp engines' games](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#the-recomp-engines-games)).

### On FreeBSD and OpenBSD

CPS-2 Recomp publishes no release for FreeBSD or OpenBSD, so OSD/OS's package brings its own build of the game programs (in `/usr/local/lib/osdos/cps2recomp/`), made from its source with none of a game's code in them. It counts as installed: **Settings → Arcade → CPS-2 Recomp** is on from the start and its page says it is part of the package, with no Download or Remove, and its games play as above, from the same sets, from its own list or once you choose it under **Engine** in a game's options: its programs run them in the port's interpreters, slower than its releases and without its shader presets, so **Auto** plays a game MAME or FinalBurn Neo has in those; whether they stay in step online with the release builds on other systems is still to be tested. Their licences are in `/usr/local/share/osdos/cps2recomp/`.

## SF3comp

[SF3comp](https://github.com/tmcleroy/sf3comp), by Tommy McLeroy, plays Capcom's CPS-3 games, Street Fighter III, JoJo's Bizarre Adventure and Red Earth, as native programs, with a training mode, widescreen and its own menu. It is a recomp engine as [CPS-2 Recomp](#cps-2-recomp) is: it is downloaded, checked, chosen, played and left the same way, with a page, a filter and a folder of its own, except for the following.

- It has releases for Linux on a PC (x86_64), 64-bit Windows and macOS: **SF3comp** on in **Settings → Arcade** downloads it into `arcade/sf3comp`.
- It has none for Linux on arm64, so on a Raspberry Pi OSD/OS's package brings its own build of the game programs (in `/opt/osdos/lib/osdos/sf3comp/` on the OSD/OS image), as the FreeBSD and OpenBSD packages do (below). They hold none of a game's code and run the games on the project's interpreters, which the project puts at about a twentieth of its releases' speed: a game may play slower than the board on a Raspberry Pi 4. So **Auto** plays these games in FinalBurn Neo or MAME there; one chosen from SF3comp's own list plays in SF3comp, as does one with SF3comp chosen under **Engine** in its options.
- On FreeBSD and OpenBSD too, OSD/OS's package brings its own build of the game programs (in `/usr/local/lib/osdos/sf3comp/`), as it does CPS-2 Recomp's ([On FreeBSD and OpenBSD](#on-freebsd-and-openbsd)): made from its source with none of a game's code in them, it counts as installed, with no Download or Remove, and runs the games on the project's interpreter. Their licences are in `/usr/local/share/osdos/sf3comp/`.
- Its eight sets are the CPS-3's no-CD sets: `sfiiin` (New Generation), `sfiii2n` (2nd Impact), `sfiii3nr1` and `sfiii3n` (3rd Strike, 990512 and 990608), `sfiii4n` (3rd Strike's 4rd Arrange Edition), `jojon` (JoJo's Venture), `jojoban` (JoJo's Bizarre Adventure: Heritage for the Future) and `redearthn` (Red Earth). Each needs its parent's zip beside it (`sfiii`, `sfiii2`, `sfiii3`, `jojo`, `jojoba`, `redearth`).
- It reads a set as a zip, a `.7z` or a folder, as it is.
- 3rd Strike uses New Generation's and 2nd Impact's sets, where it finds them beside its own, for its definitive version's stages.
- [A game's own video mode](#a-games-own-video-mode): the board's 224 lines at 59.60 Hz. Its **Picture shape** and its buttons are set as CPS-2 Recomp's are.
- Each game keeps its settings and saves in `arcade/sf3comp/user/<the game's name>`, so they last from one game to the next. Its own launcher, should you open it, moves them into `arcade/sf3comp/user/SF3comp/Games`, and OSD/OS goes on with them there.
- Its pre-releases are taken as its releases are.

## Spelunkomp

[Spelunkomp](https://github.com/tmcleroy/spelunkomp), by Tommy McLeroy, plays arcade shooting games as native programs, with the boards' own slowdown, training tools and its own menu: games on Cave's CV1000 (Mushihimesama, Espgaluda II, Deathsmiles, DoDonPachi Dai-Fukkatsu...), Cave's 68000 board (DonPachi, DoDonPachi, ESP Ra.De., Guwange...), IGS's PGM (Ketsui, DoDonPachi Dai-Ou-Jou, Espgaluda...), Toaplan's second board (Batsugun, Truxton II, Battle Garegga, Armed Police Batrider...), Psikyo's boards (Samurai Aces, Gunbird and its sequel, the Strikers 1945 games, Tengai, Dragon Blaze...), Taito's F2 (Gun Frontier), Seta's boards (Daioh, Mad Shark, Storm Blade, Twin Eagle II), Seibu's boards (Raiden, Raiden II, Raiden DX, the three Raiden Fighters games and Viper Phase 1), Kaneko's Super Nova (Cyvern, Sengeki Striker) and Face's LINDA (Nostradamus). It is a recomp engine as [CPS-2 Recomp](#cps-2-recomp) is, except for the following.

- It has releases for Linux (arm64 and x86_64, the OSD/OS image too), 64-bit Windows and macOS: **Spelunkomp** on in **Settings → Arcade** downloads it into `arcade/spelunkomp`. On a Raspberry Pi's console it draws through the SDL 3 that comes with OSD/OS, as CPS-2 Recomp does.
- On FreeBSD and OpenBSD, OSD/OS's package brings its own build of the game programs (in `/usr/local/lib/osdos/spelunkomp/`), as it does CPS-2 Recomp's ([On FreeBSD and OpenBSD](#on-freebsd-and-openbsd)): made from its source with none of a game's code in them, it counts as installed, with no Download or Remove, and runs the games on the project's interpreters. Their licences are in `/usr/local/share/osdos/spelunkomp/`.
- Each version of a game is a set and a program of its own (DoDonPachi Dai-Fukkatsu 1.0 and 1.5, Mushihimesama Futari 1.0 and 1.5, Ketsui and its IKD 2007 Special...), 63 in all. A clone's set needs its parent's zip beside it, DoDonPachi II's the PGM BIOS, `pgm.zip`, and Cyvern's and Sengeki Striker's the Super Nova's, `skns.zip`. DoDonPachi Dai-Ou-Jou Blue Label (`ddpdojblue`), a set MAME doesn't know, isn't listed.
- Most of its games are vertical, so [a game's own video mode](#a-games-own-video-mode) is for its horizontal ones: Akai Katana, Deathsmiles and Deathsmiles MegaBlack Label, the CV1000's 240 lines at 60.02 Hz, and Sol Divide and Tengai, Psikyo's 224 lines at 60 and 59.92 Hz.
- Each game keeps its high scores, board settings, menu choices and save states in `arcade/spelunkomp/user/<the game's name>`, so they last from one game to the next. Its own launcher, should you open it, moves them into `arcade/spelunkomp/user/Spelunkomp/Games`, and OSD/OS goes on with them there.
- Each player's Game Buttons reach it as they reach CPS-2 Recomp: Buttons 1 to 4, Coin and Start. Its training tools keep their own buttons (rewind on the left trigger, the practice point on the shoulders, fast forward on the right trigger, the replay on the right stick's click), but a tool on a button the player's Game Buttons use is turned off for that player, so that the button only does what the layout says: with the Saturn layout, Coin on the left shoulder no longer goes back to the practice point, nor does Button 3 on the right shoulder set it. A tool moved to another button in its launcher's Controllers page keeps it. Its pinned release's menu confirms with the bottom face button and changes tabs on the shoulders whatever player 1's **Select / OK** or a JAMMA stick says.
- Its **Aspect** has no choice that fills the screen, so on a screen whose pixels aren't square (a TV's 720 x 480 over composite) its games look a little narrower than they should, black at their sides. OSD/OS leaves its menu's choice as it is. On a 15 kHz screen of 240 or 288 lines, where they would be a strip a third as wide as they should be, the game plays on an arcade monitor's mode or [a mode of its own](#a-games-own-video-mode), and where there is neither, Auto gives it to FinalBurn Neo or MAME.
- It has published pre-releases only, which are taken as releases would be.

## Neogecomp

[Neogecomp](https://github.com/tmcleroy/neogecomp), by Tommy McLeroy, plays SNK's Neo Geo MVS games as native programs, with a training mode, match replays and its own menu: 180 games, among them The King of Fighters '94 to 2003, Garou: Mark of the Wolves, The Last Blade and its sequel, Samurai Shodown II and V Special, Metal Slug 1 to 5 and X, Blazing Star, Pulstar, Shock Troopers and Windjammers. It is a recomp engine as [CPS-2 Recomp](#cps-2-recomp) is, except for the following.

- It has releases for Linux (arm64 and x86_64, the OSD/OS image too), 64-bit Windows and macOS: **Neogecomp** on in **Settings → Arcade** downloads it into `arcade/neogecomp`. On a Raspberry Pi's console it draws through the SDL 3 that comes with OSD/OS, as CPS-2 Recomp does.
- On FreeBSD and OpenBSD, OSD/OS's package brings its own build of the game programs (in `/usr/local/lib/osdos/neogecomp/`), as it does CPS-2 Recomp's ([On FreeBSD and OpenBSD](#on-freebsd-and-openbsd)): made from its source with none of a game's code in them, it counts as installed, with no Download or Remove, and runs the games on the project's interpreters. Their licences are in `/usr/local/share/osdos/neogecomp/`.
- Every game needs MAME's Neo Geo BIOS set, `neogeo.zip`, beside its own, for the MVS BIOS and the board's own ROMs (`sp-s2.sp1`, `sfix.sfix`, `sm1.sm1`, `000-lo.lo`). Twenty of its games are hacks and translations in a set of their own, such as The King of Fighters '94 Team Edit (`kof94te`), King of Gladiator (`kog`) and the English Samurai Shodown (`samshomm`): each needs its own set, the original game's (`kof94.zip`, `kof97.zip`, `samsho.zip`) and `neogeo.zip`, all in the games folder. One that MAME doesn't know is listed under Neogecomp's name for it; while a file of it is missing, it is under **Not Recognized**, whose line says which file and which set it may be in.
- [A game's own video mode](#a-games-own-video-mode): the board's 224 lines at 59.19 Hz.
- Each game keeps its settings and saves in `arcade/neogecomp/user/<the game's name>`, so they last from one game to the next.
- Each player's Game Buttons reach it as Buttons 1 to 4 (the board's A to D), Coin and Start, its training tools turned off on a button they use, as in [Spelunkomp](#spelunkomp).
- Its **Aspect** has no choice that fills the screen, so on a screen whose pixels aren't square (a TV's 720 x 480 over composite) its games look a little narrower than they should, black at their sides. OSD/OS leaves its menu's choice as it is. On a 15 kHz screen of 240 or 288 lines, where they would be a strip a third as wide as they should be, the game plays on an arcade monitor's mode or [a mode of its own](#a-games-own-video-mode), and where there is neither, Auto gives it to FinalBurn Neo or MAME.
- Online, a match is joined or watched by its code, and on the LAN a game hosted can be watched as well as joined ([The recomp engines' games](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#the-recomp-engines-games)).
- Its pre-releases are taken as its releases are.

## TAD reComp

[TAD reComp](https://github.com/mehmetraif/TAD-Corporation-Games-reComp) plays TAD Corporation's games natively, not emulated: Cabal, Toki (JuJu Densetsu), Blood Bros. and Exzisus, their twenty sets. It is a libretro core, which RetroArch plays the games with as it does FinalBurn Neo's, alone, online and on the LAN. Its core comes with OSD/OS, built from the commit OSD/OS pins; it needs RetroArch, as FinalBurn Neo does. Its own programs, a program per game, can be downloaded beside it (**TAD reComp Programs**, below).

- A game of its sets plays in it on **Auto** whenever the core and RetroArch are there; **MAME** or **FinalBurn Neo** chosen as the game's **Engine** plays it there instead. Its choice in the game's options is **TAD reComp**.
- **Its list**: the **TAD reComp** filter, Menu Filters and Start Filter choice and folder in **All Games**' tree hold the games it plays and their mods, whichever engine plays them.
- It plays a set's zip, never a `.7z` or a folder.
- **Mods**: a zip named after its set, a dash and the mod's own name (`bloodbroja-dB_Multi6-v0.1.zip`), plays in TAD reComp alone, which knows the game by the files in it. It is listed under its game's name with the mod's in brackets (**Blood Bros. [dB_Multi6-v0.1]**), and with six players where the zip holds TAD reComp's native program for them (`maincpu.native`), as Blood Bros.' 6-player mod does.
- Its buttons are a RetroPad's: Buttons 1 to 3 on B, A and Y, Coin and Start on Select and Start, the service switch on the left stick's click; the left stick moves as the joystick does, and Cabal's trackball is the right stick or a mouse. Game Buttons reach it by number, alone and online alike, and a JAMMA stick plays on its own buttons as it does in FinalBurn Neo online.
- Its DIP switches are its core options in RetroArch's menu; over the network every machine plays them at their defaults.
- It has no RetroAchievements: the core shows RetroArch none of a game's memory.
- **Playing together**: hosted or joined like FinalBurn Neo's games, in RetroArch's lobby and on the LAN. On the LAN each machine takes a port for each of its controllers, as many as the game has (six in the 6-player mod), the host's players first. A room's core says which engine joins it, so its game plays in TAD reComp on every machine, which needs the same set's or mod's zip and the same core (OSD/OS's of the same release).
- A set it couldn't load ends the game with its reason: `TAD reComp could not start the game: <why>`.
- **TAD reComp Programs**: **TAD reComp Programs** on in **Settings → Arcade** brings the project's release, the version OSD/OS pins, into `arcade/tadprograms`: a program per game, with the tadedit graphics editor, on every system: Linux (the OSD/OS image too), Windows, macOS, FreeBSD and OpenBSD. Once they are there, **Auto** plays each set they play in them, checked as the other recomp engines' sets are (a zip or a folder), and the game's **Engine** offers them as **TAD reComp Programs** beside **TAD reComp**. Their list, **TAD reComp Programs**, holds their games and the mods made of them. The core keeps what the programs don't do: a mod, a game played together, and on Auto a game on a monitor turned for good (**Settings → Screen → Rotation**). They have no menu: **hold Coin and Start for two seconds**, or press **Esc**, to come back; Coin and Start are those of player 1's Game Buttons. Each of up to six players' Game Buttons (Buttons 1 to 3, Coin and Start) and pad reach them as they reach [CPS-2 Recomp](#cps-2-recomp), so that every player keeps a seat of their own: with a JAMMA board's sticks and more pads, the fifth and sixth players too. Each game's settings and saves are in `arcade/tadprograms/user/<game>`.

## Engines and disk space

A recomp engine is a program per game, some 20 to 30 MB each, and every new version brings more of them. What an engine takes, without the games' own ROM sets (Linux, with the versions of December 2026; macOS's downloads are nearly twice as big):

| Engine | Download | On the disk | Kept packed |
|---|---|---|---|
| CPS-2 Recomp (103 games) | 850 MB | 2.4 GB | 0.9 GB |
| SF3comp (on a Raspberry Pi it comes with OSD/OS) | 360 MB | 1.1 GB | 0.4 GB |
| Spelunkomp (74 games) | 640 MB | 2.4 GB | 0.7 GB |
| Neogecomp (180 games) | 1.3 GB | 4.1 GB | 1.4 GB |
| TAD reComp Programs | 60 MB | 140 MB | 60 MB |

- **Packed, where room is short.** On Linux, the OSD/OS image too, where a download would leave less than 8 GB free, OSD/OS keeps the engine's programs packed, at about a third of their size. A game's program is unpacked as the game starts, a fraction of a second, and the last four stay so for the next time. Nothing else about the games changes. With more room, and on Windows and macOS, the programs are kept as they come.
- **Room is made first.** Engines an earlier OSD/OS kept whole are packed before the next download starts, in the background and never beside a game: the engine's page says `Starts once there is more room` meanwhile.
- **The download needs little more than itself**: what it holds is unpacked as it is read, and what has been read is given back to the disk. Where there is still too little, the page says so before the download goes on: `No room on the disk: it needs 1.4 GB free, and 0.9 GB are`. **Remove** an engine you don't play (one that is only off keeps its programs), or make room in the data folder.
- **A download cut short** by the network, or by OSD/OS closing as it came in, goes on from where it was the next time, within a week. RetroArch's, MAME's and FinalBurn Neo's do too.
- **Run from the ISO without installing it** (a PC or a virtual machine), OSD/OS is in memory, and has a quarter of it for everything it writes: 1 GB of 4 GB. CPS-2 Recomp and Neogecomp don't fit in that. Choose Settings → System → **Install to Disk** first; the engine's page says so too.
- **On an OSD/OS card** the engines are on the system's partition, not on the `OSD-OS` one with the films and games. It has 16 GB on a card of 32 GB or more written with an image after 0.0.60, 8 GB on a smaller card or one written before ([The OSD/OS image](https://github.com/mehmetraif/OSD-OS/wiki/The-OSD-OS-Image)). An update doesn't change it: only writing the image to the card again does.

## Playing together

**Online Play** and **LAN Play**, in Settings → Arcade, play the games FinalBurn Neo has with others, and the recomp engines' games in their own programs: see [Online and LAN Play](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play).

- **LAN Play**: up to six players across the machines of your network, with no internet. A player who doesn't have the game downloads it from its host, and its engine from the internet, and then joins ([A game you don't have](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#a-game-you-dont-have)).
- **Online Play**: through RetroArch's lobby and a relay, or a recomp engine's own lobby and service.
- **LAN Games**, **Online Games** and **RetroArch Lobby** list the games others host, LAN Games and Online Games each row with its engine's mark. **Join by Code**, Online Games' last row, joins a recomp engine's match out of its lobby by the code its host's game shows ([Join by Code](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#join-by-code)). **Host LAN Game** and **Host Online Game** host one, in the engine the game plays in.
- On a room of **LAN Games**, the line under the list (the help line on the Arcade screen) opens with `Wi-Fi is on 2.4 GHz with Bluetooth pads: use 5 GHz or a cable` where that is how this machine reaches the host. **Host LAN Game** says the same of this machine's link under the options while the cursor is on it, then `The fastest machine on a cable should host` where that applies, and the page shown while it hosts says both again ([Speed](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#speed)).
- A game hosted or joined plays in FinalBurn Neo whatever its **Engine** says, except a recomp engine's game, which plays in that engine's own program ([CPS-2 Recomp](#cps-2-recomp), [SF3comp](#sf3comp), [Spelunkomp](#spelunkomp), [Neogecomp](#neogecomp); [The recomp engines' games](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#the-recomp-engines-games)), and a TAD reComp game, which plays in TAD reComp's core even where its programs are installed ([TAD reComp](#tad-recomp)).

## The picture and the sound

- MAME and RetroArch draw the game in the display mode OSD/OS runs in (**Settings → Screen → Display Output**).
- On a Raspberry Pi whose screen is larger than 1920x1080 (a 4K TV), or runs at less than 50 Hz, a game asks for 1920x1080 at 60 Hz where the TV offers it, and the app's log says so: `arcade: the screen is 3840x2160 at 30 Hz: the game asks for 1920x1080 at 60 Hz`. A CRT's, JAMMA's and SCART's modes, and a 1080p screen, are left as they are.
- On a Raspberry Pi 5, MAME opens the output the display preset names. RetroArch opens the first output with a screen plugged in.
- The sound goes to the card **Settings → Sound → Audio Output** chose, or on a PC the output, such as its HDMI ([Audio Output](https://github.com/mehmetraif/OSD-OS/wiki/Audio-Output)). With no sound card that can play, the game plays without sound.
- A Pi 5's HDMI plays sound only while that port shows the picture. On the JAMMA board or composite, a USB sound card plays.

### Emulator Video

**Settings → Arcade → Emulator Video** sets how both MAME and FinalBurn Neo draw a game on your screen. The first value is the default.

| Setting | Values | What it does | Config key |
|---|---|---|---|
| Game Picture | Original, Fit to Screen | **Original**: the game in its own shape, with black around it. **Fit to Screen**: stretched over the whole screen; Screen Shape and Integer Scale are then dimmed | `modules.com.osdos.arcade.game_picture` |
| Screen Shape | Auto, 4:3, 16:9, Square Pixels | The shape of your screen. **Auto**: 4:3 on a CRT's display output (composite, SCART RGB, JAMMA; off the OSD/OS image, a mode of 576 lines or fewer) and on HDMI at an SD TV's 720×480 or 720×576; square pixels on any other HDMI mode. **4:3** on HDMI at 1280×720 or 1920×1080 is the frame's own 16:9: HDMI sends HD to every set as 16:9, and a set of the old shape shows it so, between black bars | `modules.com.osdos.arcade.screen_shape` |
| Integer Scale | Auto, On, Off | A game's lines drawn whole, once (twice on a 480-line output), with a thin border above and below. **Off** (the default): the picture fills the screen's height. **Auto**: on on a CRT's display output. A game with more lines than the screen fills it either way | `modules.com.osdos.arcade.integer_scale` |
| Vertical Games | Horizontal, Turned Right, Turned Left | Turns the vertical games for a monitor you turn on its side for them ([A monitor on its side](#a-monitor-on-its-side-tate)) | `modules.com.osdos.arcade.vertical_monitor` |
| Game's Own Mode | Auto, On, Off | Puts the screen on a game's own lines and refresh rate while it plays ([A game's own video mode](#a-games-own-video-mode)). **Auto** (the default): every game on the display output's own lines and refresh rate, a recomp engine's on wider pixels where its menu or picture would come out squeezed. **On**: every game the monitor has a mode for. **Off**: every game on the display output's mode. Only on a Raspberry Pi or a PC with a display output for a 15 kHz monitor: dimmed elsewhere ("Only on a Raspberry Pi or a PC with a display output for a 15 kHz monitor") | `modules.com.osdos.arcade.own_video_mode` |
| MAME Video | Auto, OpenGL, BGFX, Accelerated, Software | How MAME draws. **Auto** leaves it to MAME's own settings (Debian's `mame.ini` says OpenGL). Try another when a game shows no picture. On Windows, **Accelerated** is Direct3D (`-video d3d`) and **Software** is GDI (`-video gdi`) | `modules.com.osdos.arcade.video` |
| MAME Vsync | Auto, On, Off | Each frame of MAME's waits for the screen's refresh (`-waitvsync`), against tearing and judder. **Auto**: on on a Raspberry Pi 4 or 5 or a PC drawing on the console, off elsewhere. **Off** if a game runs slow with it | `modules.com.osdos.arcade.mame_vsync` |
| Frame Buffers | Auto, Two, Three | How many frames RetroArch keeps queued for the screen on the console (`video_max_swapchain_images`). **Two** shows each frame a refresh sooner than RetroArch's own **Three**, but a frame that comes late is held a whole refresh. **Auto**: Two on a Raspberry Pi 5, Three on the other Pis. A desktop's RetroArch keeps its own. Only on a Raspberry Pi: dimmed elsewhere ("Only on a Raspberry Pi") | `modules.com.osdos.arcade.frame_buffers` |

### Show Stats

**Settings → Arcade → Show Stats** puts a line in the top left corner of the game's picture while it plays, from the next game started: **FPS** the frame rate, **FPS + System** the machine's state after it. It is off by default.

- **FinalBurn Neo** shows RetroArch's own frame rate (`fps_show`), measured over a second's frames: `FPS:  59.94`. Played alone without RetroAchievements, OSD/OS draws it as RetroArch's message text rather than in RetroArch's widgets, whose box sits against the top right edge of the screen, where a CRT's overscan hides it: top left, a twentieth of the screen in from its edges, 16 pixels high at 720x240 and 20 at 720x480, so that the whole line fits across, 48 at most. RetroArch's other messages are not shown meanwhile, as is RetroArch's own way with its message text. Online, on the local network or signed in to RetroAchievements, RetroArch's widgets stay, for the ping, the players coming and going and the achievements, and the frame rate is in their box at the top right. **FPS + System** adds the machine's state in the RetroArch OSD/OS builds for its Linux arm64 package (a Raspberry Pi's, on the OSD/OS image or after `install.sh`): `FPS:  59.94 | CPU: 37% | 48C | THROTTLED`, the processor's load over the second, the temperature, and `UNDERVOLT` or `THROTTLED` while the Pi's firmware reports under-voltage or throttling now, each read once a second and left out where it can't be read. Any other RetroArch (Windows, macOS, a Linux desktop's own) shows the frame rate alone.
- **MAME** has no setting that puts its frame rate in a corner, so OSD/OS's script for the game draws the line itself, top left, a twentieth of the screen in from its edges, white on a dark box: `FPS:  59.94 | SPEED: 100%`, the game's frames over the last second and MAME's speed. **FPS + System** adds, on Linux, the processor's load over that second (`CPU: 37%`, all cores together), the temperature (`48C`) and `UNDERVOLT` or `THROTTLED` while a Raspberry Pi's firmware reports under-voltage or throttling now, each read once a second and left out where the machine doesn't have it. The script is the one the credits go in through (`coins.lua`), so the line and the credits come together.

### A game's own video mode

An arcade game was made for one picture: so many lines, so many times a second. Metal Slug has 224 lines at 59.19 Hz, Street Fighter II 224 at 59.64 Hz, R-Type 256 at 55.02 Hz. On a display output of 240 lines at 60 Hz, or 288 at 50 Hz, such a game plays out of step with the screen or at another speed, with a border above and below.

**Game's Own Mode** puts the screen on the game's own lines and refresh rate while it plays, in MAME, FinalBurn Neo and the recomp engines alike. **On** does it for every game the monitor has a mode for. **Auto**, the default, keeps every game on the display output's own signal: the same lines, the same refresh rate, so a monitor that holds the menus holds every game. It changes one thing, for a recomp engine's game that needs it: how many pixels a line has. These programs draw their menus, and Spelunkomp's and Neogecomp's their pictures too, as though the screen's pixels were square, so on 1920x288 or 720x240 they would come out a narrow strip in the middle; Auto gives them that output with 384 or 320 pixels across, or 1920.

- **Where**: a Raspberry Pi on one of the JAMMA display outputs for a 15 kHz arcade monitor (JAMMA 720x240, 320x240, 1920x240, 720x288 or 1920x288), or a PC with the [image for PCs](https://github.com/mehmetraif/OSD-OS/wiki/Display-Output#on-a-pc) on one of its 15 kHz outputs (240p or 288p), where it hasn't been tried on a monitor yet. The other outputs name no monitor to make a mode for.
- **On a Pi 4 or a Pi 3** the display output is run by the Pi's own firmware, which may or may not change its mode while the Pi runs: **On** finds out. The first game you play has OSD/OS try it for a moment (the picture moves a little) and measure whether the screen followed. If it did, games play on their own modes as on a Pi 5. If it didn't, they play on the display output's mode, and OSD/OS says so once as the first game ends: "This Raspberry Pi keeps its display output's mode: Game's Own Mode does nothing on it". **Auto** changes nothing on these two, so there **choose JAMMA 1920x240** for the recomp engines: their menus and pictures are right on it. On its other 15 kHz outputs CPS-2 Recomp's and SF3comp's pictures are right and their menus narrow, and Spelunkomp's and Neogecomp's games play in FinalBurn Neo or MAME on **Engine: Auto**.
- **Which games**: a horizontal game of one screen, 192 to 288 lines at 49.5 to 65 Hz, whose lines and rate fit under the monitor's 16.2 kHz. A vertical game, a game with two or three screens, a game with more lines (the 25 and 31 kHz games, and the interlaced ones) and a game MAME gives no figures for play on the display output's mode, as without the setting. In a recomp engine a vertical game stood up on the screen gets one too: the board's lines and rate, 320 pixels across for 240 lines, so its picture and its menu keep their shape (not on a PC, whose graphics cards make no picture so narrow).
- **What you see**, with **On**: the screen goes black for a moment as the game starts, the game fills it with each of its lines on one of the screen's, and the menus come back on the display output's mode as it ends. The picture is 1920 pixels across for every game, so a game of any width fills it, and it keeps its shape: the mode's picture is made the shape of the menus' on the glass, the one the monitor is set up for. A game of fewer lines than the display output's (224 on a 240-line output) fills that much less of the height and as much less of the width, a thin border all round; a game of as many lines is as wide and as high as the menus. A recomp engine's game across is told it is on an arcade monitor: its menu then comes in its compact letters, the size the monitor shows the game's own. A vertical game stood up on 240 lines is drawn whole, its height fitted to the screen.
- **Safety**: a mode is made only within the range of the monitor the display output names (15.625 to 16.2 kHz), and it is set only when its line rate is within 5% of the one the screen is on. A 15 kHz monitor is never given a faster mode.
- **The log** has a line for each game started: `journalctl -u osdos -b | grep -E "own mode|firmware's|arcade's (mode|picture)"`. On a Pi 4 or a Pi 3 the first one has `The display output is the Raspberry Pi's firmware's` before it, and whether it `takes the mode it is given` or `keeps its own mode`. It says which mode was asked for (`Game's own mode for mslug in MAME: 1920x224  15.684 kHz  59.19 Hz  39.132 MHz asked for`), or why there is none; whether the kernel took it (`arcade's mode set`, with `its picture shaped like the screen's` and the line's new timing); on **Auto**, that a recomp engine's game asked for `the screen's own mode … with 384 pixels across`; and, once the game's picture is up, whether the emulator kept it (`arcade's picture is up on its mode`).
- **If the picture rolls** in a game with **On** and the menus stand still, the monitor holds the display output's refresh rate and not the game's (a monitor set up on a 288-line output, 50 Hz, may not hold a game's 60): choose **Auto**, or set the monitor's vertical hold (**V-HOLD**) for 60 Hz.
- **If the screen stays wrong** after a game: OSD/OS notices when its menus no longer reach the screen and starts itself again. Failing that, switch the Pi off and on: nothing of a game's mode is saved, so it starts on the display output's own mode. Then set Game's Own Mode to **Off**.

`osdos-modetest` tries the same by hand, one emulator at a time: [The OSD/OS image](https://github.com/mehmetraif/OSD-OS/wiki/The-OSD-OS-Image).

## Settings

Settings → Arcade. Enabled comes first, then the rows in groups under headings the cursor steps over: **Games**, **Arcade Screen**, **Playing**, **Scores and Pictures**, **Online and LAN** and **Emulators**. The page is shared with the [High Scores](https://github.com/mehmetraif/OSD-OS/wiki/High-Scores) module, whose Enabled, a row named **High Scores**, follows them under a **High Scores** heading. The rows marked † can be used while Screen is Arcade, and are dimmed otherwise.

| Setting | Values | Default | What it does | Config key |
|---|---|---|---|---|
| Enabled | ON, OFF | OFF | Shows Arcade on the main menu. The games need MAME, and FinalBurn Neo's RetroArch | `modules.com.osdos.arcade.enabled` |
| **MODULES** | | | | |
| CPS-2 Recomp, SF3comp, Spelunkomp, Neogecomp, TAD reComp Programs | ON, OFF, and a page | OFF, ON for one the package brings | A recomp engine, downloaded as it is first turned on ([The engines as modules](#the-engines-as-modules)) | `modules.com.osdos.arcade.recomp_on.<id>` |
| Show on Main Menu (on each one's page) | ON, OFF | OFF | A row of its own on the main menu, for that engine's list | `modules.com.osdos.arcade.recomp_menu.<id>` |
| **GAMES** | | | | |
| Games Folder | Default, or a folder | Default | The folder of ROM sets ([Setting it up](#setting-it-up)) | `modules.com.osdos.arcade.games_directory` |
| Hide Bootlegs | ON, OFF | OFF | Hides bootleg and hack sets ([Filters](#filters)) | `modules.com.osdos.arcade.hide_bootlegs` |
| Hide Incomplete Games | ON, OFF | OFF | Hides the games Check ROMs found incomplete | `modules.com.osdos.arcade.hide_incomplete` |
| Regions | Each region ON or OFF | All ON | Hides a region's sets ([Filters](#filters)) | `modules.com.osdos.arcade.regions` |
| Read the Games Again | (action) | | [Reading the games](#reading-the-games) | |
| Favorites, Check ROMs | (pages) | | [Favorites as a file](#favorites-as-a-file), [Check ROMs](#check-roms) | |
| **ARCADE SCREEN** | | | | |
| Screen | Original, Arcade | Arcade | The tree, or the Arcade screen | `modules.com.osdos.arcade.screen` |
| Start Filter † | All Games, a list, LAN Games, Online Games, RetroArch Lobby, a genre, a number of players, a decade or a publisher | All Games | The filter the Arcade screen opens on | `modules.com.osdos.arcade.start_filter` |
| Menu Filters † | Each filter ON or OFF | All ON, the publishers OFF | The filters ◄ ► goes round | `modules.com.osdos.arcade.menu_filters` |
| List Style † | Straight, Curved, 3D Curved | Curved | How the Arcade screen's games lie | `modules.com.osdos.arcade.list_style` |
| Border † | ON, OFF | ON | The frames round the picture and the box | `modules.com.osdos.arcade.border` |
| Info Background † | A slider from TRANSPARENT to SOLID, 0 to 100 in steps of 10 | 100 (SOLID) | How much of the Background Effect shows under the picture and the box | `modules.com.osdos.arcade.info_background` |
| Screen Adjustment † | (opens the Arcade screen) | As OSD/OS lays it out | Fits the Arcade screen to your screen | `modules.com.osdos.arcade.screen_adjustment` |
| Hint Bar † | ON, OFF | ON | The keys at the foot of the Arcade screen | `modules.com.osdos.arcade.hint_bar` |
| Help Line † | ON, OFF | ON | The line under the list | `modules.com.osdos.arcade.help_line` |
| Attract Mode † | Off, In Order, Random | Off | The Arcade screen goes through its games when left alone | `modules.com.osdos.arcade.attract_mode` |
| Attract After † | 30 sec, 1 min, 2 min, 5 min | 1 min | How long the screen is left alone first. Dimmed while Attract Mode is Off ("Only with Attract Mode on") | `modules.com.osdos.arcade.attract_after` (`"30 Seconds"`, `"1 Minute"`, `"2 Minutes"`, `"5 Minutes"`) |
| **PLAYING** | | | | |
| Start Info Screen | ON, OFF | ON | The screen before a game ([Playing](#playing)) | `modules.com.osdos.arcade.start_info` |
| Play Mode | Credits, Free Play | Credits | COIN buys credits, or every game starts with 9 | `modules.com.osdos.arcade.play_mode` |
| Play at Startup | None, then the favorites | None | A favorite started as OSD/OS starts: the same setting as Settings → Startup → Play at Startup, one for the whole of OSD/OS | `modules.com.osdos.arcade.play_at_startup` |
| **SCORES AND PICTURES** | | | | |
| Save High Scores | ON, OFF | ON | Keeps the games' high score tables ([High scores](#high-scores)) | `modules.com.osdos.arcade.high_scores` |
| Online High Scores | Off, RetroAchievements | Off | FinalBurn Neo's games play in hardcore mode, with no save states, as RetroAchievements' leaderboards take only those; their scores go to RetroAchievements. Not a recomp engine's, unless the game's **Engine** is set to **FinalBurn Neo** | `modules.com.osdos.arcade.online_high_scores` |
| RetroAchievements Account | (page) | | Sign in and out, and the Web API key ([FinalBurn Neo](#finalburn-neo)) | |
| Game Pictures | (page) | | Source, Download Pictures, and how many games have a picture | |
| Source (on Game Pictures' page) | Both, RetroAchievements, progetto-SNAPS, Off | Both | Where pictures are downloaded from. **Both** is saved as `"RetroAchievements, then progetto-SNAPS"` | `modules.com.osdos.arcade.pictures_source` |
| **ONLINE AND LAN** | | | | |
| Online Play | Off, On | Off | Play over the internet, in FinalBurn Neo, or a recomp engine's game in its own program | `modules.com.osdos.arcade.online_play` |
| Relay Server | New York, Madrid, São Paulo, Singapore, Chuncheon | The nearest to the time zone | Where a game you host is relayed from. Unset, the one nearest the time zone of **Settings → System → Time Zone**: Madrid for Europe and Africa, São Paulo for South America, New York for the rest of the Americas, Chuncheon for Korea and Japan, Singapore for the rest of Asia and Oceania; New York for UTC. The row shows that one while nothing is saved, without saving it. Shown while Online Play is On | `modules.com.osdos.arcade.relay_server` |
| LAN Play | Off, On | Off | Play on the same network, in FinalBurn Neo, or a recomp engine's game in its own program | `modules.com.osdos.arcade.lan_play` |
| Share Games on LAN | Off, On | On | Whether a game you host on the network is sent to the players there who don't have it ([A game you don't have](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#a-game-you-dont-have)). Only the game being hosted, and only to your own network. **Off**: only players who have it can join. Shown while LAN Play is On | `modules.com.osdos.arcade.lan_share` |
| LAN Sync | Smooth, Responsive | Smooth | How a game you host keeps its machines together. **Smooth**: the joiners follow the host, so host on the fastest machine, on a cable. **Responsive**: every machine plays ahead, with a frame of input latency ([Speed](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#speed)). Shown while LAN Play is On | `modules.com.osdos.arcade.lan_sync` |
| Recomp Input Delay | Auto, 0 Frames to 4 Frames | Auto | How many frames your buttons wait before they count in a recomp engine's game over the network, so the game is seldom corrected and no sound is cut short by a correction. **Auto**: on the local network 1 frame on a cable and 2 over Wi-Fi; online, the game's own. CPS-2 Recomp's own Your input delay comes first; SF3comp takes the host's ([The recomp engines' games](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#the-recomp-engines-games)). Shown while Online Play or LAN Play is On | `modules.com.osdos.arcade.recomp_input_delay` |
| Online Name | (on-screen keyboard) | Online, the RetroAchievements account's, else OSD-OS, and none in a recomp engine's game; on the local network, the device's name | The name the others see, shown on the row: the one typed, else the default (with LAN Play on, the device's name). Shown while Online Play or LAN Play is On | `modules.com.osdos.arcade.online_name` |
| Show Ping | ON, OFF | OFF | Over the network, each player's ping on RetroArch's screen during the game ([How a game went](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#how-a-game-went)). Shown while Online Play or LAN Play is On | `modules.com.osdos.arcade.show_ping` |
| **EMULATORS** | | | | |
| Sound Buffer | Auto, RetroArch's | Auto | FinalBurn Neo's sound buffer. **Auto**: 48 ms, so the sound trails the picture less, and on a Raspberry Pi 4 RetroArch's 64 ms with a lighter resampler. **RetroArch's**: RetroArch's own 64 ms and resampler, if the sound crackles | `modules.com.osdos.arcade.sound_buffer` |
| CPU at Full Speed | ON, OFF | ON | While a game plays, in MAME or FinalBurn Neo, the Pi's CPU governor at `performance`, put back as the game ends, on the OSD/OS image or after `install.sh` ([The game's socket](https://github.com/mehmetraif/OSD-OS/wiki/The-OSD-OS-Image#the-games-socket)). A Pi already hot or throttled keeps its own. Only on a Raspberry Pi: dimmed elsewhere ("Only on a Raspberry Pi") | `modules.com.osdos.arcade.cpu_full_speed` |
| Show Stats | Off, FPS, FPS + System | Off | A line in the top left corner of the game's picture, from the next game started ([Show Stats](#show-stats)). **FPS**: the frame rate, and in MAME its speed. **FPS + System**: with the processor's load, the temperature, and `THROTTLED` or `UNDERVOLT` while a Raspberry Pi's firmware reports it: on Linux, and for FinalBurn Neo in the RetroArch of OSD/OS's Linux arm64 package | `modules.com.osdos.arcade.show_stats` |
| MAME, FinalBurn Neo | (pages) | | [MAME's page](#mames-page), [The core and RetroArch](#the-core-and-retroarch) | |
| Emulator Video | (page) | | Eight settings ([Emulator Video](#emulator-video)) | |

### How the values are saved

| Key | Saved as |
|---|---|
| `enabled`, `hide_bootlegs`, `hide_incomplete`, `border`, `hint_bar`, `help_line`, `start_info`, `high_scores`, `show_ping`, `cpu_full_speed` | `true` or `false` |
| `games_directory` | `""` for the default, else the folder's full path |
| `regions` | The regions turned on or off, by id: `{ "japan": false }`. The ids: `world`, `usa`, `europe`, `asia`, `japan`, `korea`, `china`, `hong_kong`, `taiwan`, `hispanic`, `brazil`, `oceania`, `others` |
| `start_filter` | The filter's id: `"all"`, `"favorites"`, `"recent"`, `"lan"`, `"online"`, `"lobby"` (RetroArch Lobby), `"achievements"` (RetroAchievements), `"netplay"` (Playable Online), `"vertical"` (Vertical Games), `"genres/<genre>"`, `"players/<n>"`, `"years/<decade>"` (`"years/1980s"`, `"years/unknown"`) or `"makers/<publisher>"` |
| `menu_filters` | The filters turned on or off, by the same ids: `{ "genres/Puzzle": false, "makers/Capcom": true }`, with `"unknown"` for Not Recognized. One not in it is on, except a publisher's |
| `play_at_startup` | The game's set (`"galaga"`), `""` for None. The app's own `startup_favorite` holds the same game |
| `info_background` | A number from 0 (transparent) to 100 (solid) |
| `screen_adjustment` | How far each side is moved out (in, below 0), in 960ths of the screen's width and 720ths of its height: `{ "top": 30, "bottom": 54, "left": 12, "right": 12 }` |
| `online_name` | The name, `""` for the default |
| `recomp_on`, `recomp_menu` | The recomp engines turned on or off, and those with a row on the main menu, by id: `{ "cps2recomp": true, "sf3comp": false }`. The ids: `cps2recomp`, `sf3comp`, `spelunkomp`, `neogecomp`, `tadprograms`. One not in `recomp_on` is on where it is installed. One turned on in the file is downloaded as OSD/OS starts |
| `recomp_known` | The engines this device has been offered, so that those an update brings are known. Leave it as it is |
| `engines` | Each game's Engine, by set, except Auto: `{ "sf2": "fbneo", "mslug": "mame" }` |
| `monitors` | Each game's Vertical Games option, by set, except Default: `{ "galaga": "Turned Right" }` |
| `difficulties` | Each game's Difficulty, by set, as MAME names the setting: `{ "dkong": "Hard" }` |
| Any other key | The option's text, as the tables have it: `"3D Curved"`, `"1 Minute"`, `"São Paulo"` |

The module's entry in `config.json`, in the data folder:

```json
{
    "modules": {
        "com.osdos.arcade": {
            "enabled": true,
            "games_directory": "/media/usb/MAME",
            "screen": "Arcade",
            "start_filter": "genres/Fighting",
            "menu_filters": { "genres/Puzzle": false, "makers/Capcom": true },
            "hint_bar": false,
            "high_scores": true,
            "video": "Software"
        }
    }
}
```

## Files it keeps

Everything MAME writes is in `arcade` in the data folder: `~/.local/share/OSD-OS/` on Linux and the OSD/OS image, `~/Library/Application Support/OSD-OS/` on a Mac, `%APPDATA%\OSD-OS\` on Windows.

| File | What it holds |
|---|---|
| `arcade/games.json` | What MAME said of each set |
| `arcade/romcheck.json` | What Check ROMs last found of each game |
| `arcade/playtime.json` | How long each game has been played, in seconds, by set |
| `arcade/coins.lua` | The script that puts the credits in |
| `arcade/catver.ini` | The games' genres, when they aren't in the games folder |
| `arcade/cfg/` | MAME's settings for each game, and `default.cfg` for all of them |
| `arcade/nvram/` | The games' NVRAM: their settings and, for many, their scores |
| `arcade/hiscore/` | The hiscore plugin's tables |
| `arcade/sta/`, `arcade/snap/`, `arcade/inp/`, `arcade/diff/` | Save states, snapshots, input recordings, and what a game with a hard disk writes to it |
| `arcade/ctrlr/osdos.cfg` | The players' controllers for MAME, written before each game |
| `arcade/retroachievements.json` | The RetroAchievements account: its user, token and Web API key, readable by you alone |
| `arcade/retroachievements-games.json` | RetroAchievements' list of arcade games, kept a week |
| `arcade/badges/` | The achievements' badges, when the games folder's `snap` can't be written |
| `arcade/pictures-wanted` | The marker of a Download Pictures look under way |
| `arcade/engine-versions.json` | The versions of RetroArch and the FinalBurn Neo cores online play compares rooms against, with each file's path, size and time; read again when one of them changes. Safe to delete |
| `arcade/cps2recomp/` | [CPS-2 Recomp](#cps-2-recomp), once downloaded: its programs (`<game>.gz` where they are kept [packed](#engines-and-disk-space)), its licences and `user/` with each game's settings and saves. Remove takes it all away |
| `arcade/sf3comp/`, `arcade/spelunkomp/`, `arcade/neogecomp/`, `arcade/tadprograms/` | [SF3comp](#sf3comp), [Spelunkomp](#spelunkomp), [Neogecomp](#neogecomp) and [TAD reComp Programs](#tad-recomp), once downloaded, as CPS-2 Recomp's. Remove takes each away |
| `arcade/recomp-<id>-check.json` | What a recomp engine's check said of each of its sets (`recomp-cps2recomp-check.json`, `recomp-sf3comp-check.json`, `recomp-spelunkomp-check.json`, `recomp-tadprograms-check.json`), kept while the set's files are as they were. Safe to delete |
| `arcade/retroarch/` | RetroArch's folder for FinalBurn Neo's games, readable by you alone. The rows below are in it |
| `retroarch.cfg`, `info/fbneo_libretro.info` | RetroArch's settings and the core's information, written before each game |
| `last.log`, `system/fbneo` | What RetroArch said in the last game; links to the BIOS sets (on Windows copies of them, named in `system/fbneo/osdos-bios-copies.txt`, and a copy of a set taken out of the `bios` folder is removed before the next game) |
| `saves`, `states`, `config` | The games' NVRAM, save states, and FinalBurn Neo's options (`config/FinalBurn Neo/FinalBurn Neo.opt`) |
| `remaps/FinalBurn Neo/FinalBurn Neo.rmp` | The 6-Button Panel for the JAMMA board's sticks, written before a game played off line. One of your own is kept |
| `cores/fbneo_libretro.so` (`.dylib` on a Mac, `.dll` on Windows), `fbneo-arcade.dat`, `fbneo-license.txt` | The core, its list and its licence, once downloaded |

Recently Played and Favorites are in `lists.json` with the other modules' lists.

In the games folder, the module reads `catver.ini` and the pictures in `snap` and `titles`. It writes the downloaded pictures and badges there, never over a file, with `snap/.retroachievements.json` and `snap/.arcadedb.json` ([Pictures](#pictures)).

MAME runs in `arcade`, with these arguments:

```sh
mame galaga \
    -rompath "/media/OSD-OS/Games/Arcade;/media/OSD-OS/Games/Arcade/bios" \
    -homepath ~/.local/share/OSD-OS/arcade \
    -cfg_directory ~/.local/share/OSD-OS/arcade/cfg \
    -nvram_directory ~/.local/share/OSD-OS/arcade/nvram \
    -input_directory ~/.local/share/OSD-OS/arcade/inp \
    -state_directory ~/.local/share/OSD-OS/arcade/sta \
    -snapshot_directory ~/.local/share/OSD-OS/arcade/snap \
    -diff_directory ~/.local/share/OSD-OS/arcade/diff \
    -ctrlrpath ~/.local/share/OSD-OS/arcade/ctrlr -ctrlr osdos \
    -skip_gameinfo \
    -comm_localhost 127.0.0.1 \
    -samplepath /media/OSD-OS/Games/Arcade/samples \
    -pluginspath /usr/share/games/mame/plugins -plugin hiscore \
    -aspect 4:3 -nounevenstretch -unevenstretchx \
    -autoboot_script ~/.local/share/OSD-OS/arcade/coins.lua
```

`-comm_localhost 127.0.0.1` keeps the link board of a game that has one (CPS-2's Communication setting, Model 1/2/3, System 32) listening on the machine itself rather than on every address: OSD/OS never links two machines through MAME. `;…/bios` and the arguments after `-comm_localhost` are given only when they apply: `-autoboot_script` with credits bought or [Show Stats](#show-stats) on. The settings add `-video …`, `-rol` or `-ror`, `-nokeepaspect` and `-sound none` where they ask for them.

Everything else is MAME's own settings: `/etc/mame/mame.ini` on the image, or a `mame.ini` of your own in `~/.mame`. A MAME of your own with its folders beside it runs in its own folder instead, and reads the `mame.ini` there.

## Troubleshooting

The [Troubleshooting](https://github.com/mehmetraif/OSD-OS/wiki/Troubleshooting#arcade) page has the messages of a list that can't be read and of a game that can't start. These are the others:

| Problem | What to do |
|---|---|
| No sound | Check **Settings → Sound → Audio Output**: on a Pi 5 with the JAMMA board, the USB sound card |
| Some of a game's sounds are missing | Put its sample set (`dkong.zip` for Donkey Kong) in a `samples` folder in the games folder |
| A player's controls are wrong | Check **Settings → Controls → Players**, then MAME's menu: **Tab → Input Settings** |
| High scores aren't kept | See [High scores](#high-scores) |
| Download Pictures says `Disk Full` | Less than 50 MB free on the games folder's disk: free some room, then select it again |
| Download Pictures says `Not Downloaded` | No connection, or a server asked for a pause ([Download Pictures](#download-pictures)). The log has each server's answer: `journalctl -u osdos -b \| grep Arcade` |
| The credits bought don't show in the game | The board was still starting up: insert a coin in the game with COIN. A game MAME shows a warning for first counts them once the warning is gone |
| `FinalBurn Neo is not installed`, `FinalBurn Neo Not Installed` | Install RetroArch, and download the core in **Settings → Arcade → FinalBurn Neo**, or set the game's **Engine** to MAME. On the BSDs a build from source needs `scripts/build-fbneo.sh` ([Building from source](https://github.com/mehmetraif/OSD-OS/wiki/Building-from-Source#freebsd-and-openbsd-amd64)) |
| `Missing …: FinalBurn Neo's sets aren't always MAME's`, `FinalBurn Neo could not start the game` | Set the game's **Engine** to **MAME**, or put a set made for FinalBurn Neo in the folder |
| `… closed unexpectedly`, `…'s program did not start`, `RetroArch did not start` | The engine crashed, or couldn't be started. Where another engine plays the game, the line under it names it (`Choose MAME for the game in its options`): set the game's **Engine** to it. With no other, download a recomp engine's programs again on its page |
| `It plays in …, which is off here` | Turn the engine on under **MODULES** in **Settings → Arcade** ([The engines as modules](#the-engines-as-modules)) |
| `TAD reComp could not start the game: <why>` | TAD reComp's core couldn't load the zip, for the reason after the colon. Put a whole set of the game in the folder, or set the game's **Engine** to **MAME** or **FinalBurn Neo**; a mod plays in TAD reComp alone |
| `Missing …: the set may be for another version of FinalBurn Neo` | Put a set made for this FinalBurn Neo in the folder, with its BIOS set (`neogeo.zip` for a Neo-Geo game) beside it or in the `bios` folder |
| The account says **Not Signed In** or **At the Next Game** | The reason is on the **Account** line. Type the password again and **Sign In**, once there is a connection |
| Coin, Start or a stick does nothing in a FinalBurn Neo game on the JAMMA board | Restart the cabinet once after updating OSD/OS. Check **Settings → Controls → Players** gives player 1 the P1 stick and player 2 the P2 one |
| `Lobby Not Reachable`, `No Games Online` | No connection or the lobby is down; or no one there hosts a game you have, without a password. It is read again every 20 seconds |
| `No LAN Games` | No one on your network hosts a game. One you don't have is listed only where its host is an OSD/OS with **Share Games on LAN** on. A guest Wi-Fi, a router's client isolation or a VPN lets no game be found. Both machines need an address of a private network ([LAN play](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#lan-play)). On a Mac, turn on **System Settings → Privacy & Security → Local Network** for OSD-OS |
| `Network Not Reachable` | This machine isn't on a network. It is asked again every 5 seconds. On a Mac, check **Local Network** as above |
| `Could not join the game: …` | The line says why, in RetroArch's words: `A netplay peer is running a different core`, another core on the host; `Netplay host full`, no port left. A host on Windows must let the game's ports through Windows Defender Firewall ([INSTALL.md → On Windows](https://github.com/mehmetraif/OSD-OS/blob/main/INSTALL.md#on-windows-x64) gives the rules) |
| `Core does not support netplay`, then `Failed to initialize netplay` | Update OSD/OS on the machines that host and join. `Failed to initialize netplay` alone follows a connection that failed, which the screen names |
| RetroArch's picture is on the other screen, or none | On a Pi with two screens plugged in, RetroArch opens the first. Unplug the other |
| A recomp engine's page says `Not updated: …` or `Not downloaded: …` | The reason is after the colon. `No room on the disk`: [Engines and disk space](#engines-and-disk-space). `Install OSD/OS to a disk first`: it runs from the ISO, in memory ([Installation](https://github.com/mehmetraif/OSD-OS/wiki/Installation#in-a-virtual-machine)). No connection: OSD/OS tries again by itself, or choose **Update to …**. The games play in the version you have, or in FinalBurn Neo or MAME, until then |
| A recomp engine's menu or picture is a narrow strip | On a Pi 5 or a PC, leave [Game's Own Mode](#a-games-own-video-mode) on **Auto**. On a Pi 4 or a Pi 3, choose **JAMMA 1920x240** in Settings → Screen → Display Output |
| A filter isn't among the Arcade screen's | It has no games, or **Menu Filters** has it off |

The app's log has the module's lines: `journalctl -u osdos -b | grep -E 'Arcade|Scripts'` with the service. To see all MAME says, run it by hand from a terminal with the [arguments above](#files-it-keeps).

## See also

- [Online and LAN Play](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play)
- [Controls](https://github.com/mehmetraif/OSD-OS/wiki/Controls)
- [Display Output](https://github.com/mehmetraif/OSD-OS/wiki/Display-Output) and [Audio Output](https://github.com/mehmetraif/OSD-OS/wiki/Audio-Output)
- [Scripts](https://github.com/mehmetraif/OSD-OS/wiki/Scripts): other games and emulators
- [The OSD/OS Image](https://github.com/mehmetraif/OSD-OS/wiki/The-OSD-OS-Image)
- [Settings](https://github.com/mehmetraif/OSD-OS/wiki/Settings) and [Configuration Files](https://github.com/mehmetraif/OSD-OS/wiki/Configuration-Files)
