<p align="center"><img src="docs/images/osdos-logo.svg" width="560" alt="OSD/OS: Smart TV for CRT" /></p>

<img src="docs/images/osdos-on-a-crt.jpg" width="100%" alt="OSD/OS's Settings on a Sony CRT" />

# OSD/OS

**Smart TV for CRT.** OSD/OS makes a TV, preferably a CRT, a smart TV with the look of a VCR. Flash it to an SD card, plug the Raspberry Pi into the TV, and it starts straight into OSD/OS. It also runs as an app on macOS, Windows, Linux, FreeBSD and OpenBSD.

- Films, streams and arcade games, with the arrows, select and back on a remote, a keyboard or a gamepad.
- Composite, SCART RGB or HDMI, and an arcade cabinet's own monitor through a Raspberry Pi to JAMMA board.

<p align="center"><img src="docs/images/default-look.gif" width="640" alt="OSD/OS as it comes, in two colors: the main menu, Local Files' tree, the Arcade screen's games on a 3D wheel, its filters and the games others host online, and Settings" /></p>

Out of the box it is plain: two colors, and nothing moving but the cursor. A theme changes the whole look at once. Ten come with it:

<table>
<tr>
<td width="25%"><img src="docs/images/theme-trinitron.gif" width="100%" alt="Theme: Trinitron" /></td>
<td width="25%"><img src="docs/images/theme-matrix.gif" width="100%" alt="Theme: Matrix" /></td>
<td width="25%"><img src="docs/images/theme-inferno.gif" width="100%" alt="Theme: Inferno" /></td>
<td width="25%"><img src="docs/images/theme-demoscene.gif" width="100%" alt="Theme: Demoscene" /></td>
</tr>
<tr><td align="center">Trinitron</td><td align="center">Matrix</td><td align="center">Inferno</td><td align="center">Demoscene</td></tr>
<tr>
<td><img src="docs/images/theme-late-show.gif" width="100%" alt="Theme: Late Show" /></td>
<td><img src="docs/images/theme-green-screen.gif" width="100%" alt="Theme: Green Screen" /></td>
<td><img src="docs/images/theme-arcade.gif" width="100%" alt="Theme: Arcade" /></td>
<td><img src="docs/images/theme-winter.gif" width="100%" alt="Theme: Winter" /></td>
</tr>
<tr><td align="center">Late Show</td><td align="center">Green Screen</td><td align="center">Arcade</td><td align="center">Winter</td></tr>
</table>

<table>
<tr>
<td width="50%"><img src="docs/images/orb-look.gif" width="100%" alt="Theme: Orb, the Arcade screen in 3D: the games on a glass panel at the right, the selected game's picture in a glass orb at the left and its high scores under it, going through All Games and Favorites, then Blood Bros. started, the screen going into the orb" /></td>
<td width="50%"><img src="docs/images/theme-cyberspace.gif" width="100%" alt="Theme: Cyberspace" /></td>
</tr>
<tr><td align="center">Orb</td><td align="center">Cyberspace</td></tr>
</table>

## What it does

### TV / Movie

- **Your videos in one place**: the SD card or a USB drive, Plex, Jellyfin, Emby, YouTube, Netflix and Prime Video, each a module.
- **One way to browse**: a tree with Recently Watched, Favorites and Search.
- **Playlists** across modules, streamed or downloaded.
- **Transparent Background**: the menus over a video that plays on.
- **And more**: Ambient:Mode, a 90s weather channel, NFC cards that play a film, and shell scripts.

### Arcade

- **Arcade games** from a folder of ROM sets, for up to six players, in seven engines; each game plays in the one that suits it (Auto), or the one you choose for it:

  | Engine | What it plays | Online Play | LAN Play | RetroAchievements | Where it comes from |
  |---|---|:---:|:---:|:---:|---|
  | [MAME](https://www.mamedev.org/) | Nearly every arcade game | — | — | — | On the OSD/OS image; Debian's and the BSDs' packages, Homebrew on a Mac; downloaded from Settings on Windows |
  | [FinalBurn Neo](https://github.com/finalburnneo/FBNeo) | Arcade games, and the ones played online and on the LAN | ✓ RetroArch's lobby | ✓ | ✓ hardcore | OSD/OS's own build of its cores, in every OSD/OS download |
  | [TAD reComp](https://github.com/mehmetraif/TAD-Corporation-Games-reComp) | TAD Corporation's Cabal, Toki, Blood Bros. and Exzisus natively, in RetroArch, and their mods (a 6-player Blood Bros.) | ✓ RetroArch's lobby | ✓ | — | OSD/OS's own build of its libretro core, in every OSD/OS download; its programs, a program per game, downloaded from Settings on every system (TAD reComp Programs) |
  | [CPS-2 Recomp](https://github.com/tmcleroy/cps2recomp) | 103 Capcom CPS-2 and CPS-1 games and regional versions as native programs, not emulated: training mode | ✓ its own lobby, rollback, Join by Code, watching | ✓ with watching | — | Downloaded from Settings on Linux, Windows and macOS; on FreeBSD and OpenBSD, OSD/OS's own build of it |
  | [SF3comp](https://github.com/tmcleroy/sf3comp) | Capcom's CPS-3 games (Street Fighter III, JoJo's Bizarre Adventure, Red Earth) as native programs: training mode, widescreen | ✓ its own lobby, Join by Code | ✓ | — | Downloaded from Settings on Linux on a PC, Windows and macOS; on a Raspberry Pi, FreeBSD and OpenBSD, OSD/OS's own build of it |
  | [Spelunkomp](https://github.com/tmcleroy/spelunkomp) | Arcade shooting games by Cave, Toaplan, Psikyo, Taito and others as native programs | ✓ its own lobby, Join by Code | ✓ | — | Downloaded from Settings on Linux, Windows and macOS; on FreeBSD and OpenBSD, OSD/OS's own build of it |
  | [Neogecomp](https://github.com/tmcleroy/neogecomp) | 180 SNK Neo Geo MVS games as native programs: training mode, match replays | ✓ its own lobby, Join by Code, watching | ✓ with watching | — | Downloaded from Settings on Linux, Windows and macOS; on FreeBSD and OpenBSD, OSD/OS's own build of it |

  MAME's games play online, on the LAN and with RetroAchievements in FinalBurn Neo, where it has them: Auto picks FinalBurn Neo while Online Play, LAN Play or Online High Scores' RetroAchievements is on. A recomp engine's game earns achievements in FinalBurn Neo, where it has the game, chosen as its Engine in its options.
- **A cabinet's selection screen**: a list, an arc or a 3D wheel, with pictures, high scores, filters, search and an attract mode.
- **JAMMA cabinets**: 15, 25 and 31 kHz modes, the cabinet's sticks and buttons, Cabinet Lock, and monitors on their side (TATE).
- **Play together**: LAN Play with no internet, up to six players across Raspberry Pis, PCs, Macs and the BSDs, and online play, with one Online Games list for RetroArch's lobby and the recomp engines' own lobbies (and Join by Code for a recomp match out of its lobby), and one LAN Games list for both on your network, each game marked with its engine and hosted from the same options, and downloaded from its host where you don't have it ([Online and LAN Play](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play)).
- **RetroAchievements**: achievements, leaderboards and game pictures.

### On every screen

- **Made for CRTs**: shapes kept on a tube's non-square pixels, 16:9 films fitted to 4:3, and test patterns to set the TV up.
- **Themes**: colors, skin, effects and menu music at once. A new one is a folder.
- **Menu Layout**: a list, a camcorder's menu, or a studio, broadcast or flat-panel monitor's.
- **Status icons** for Wi-Fi, Bluetooth and the arcade's online features.

The [feature list](https://github.com/mehmetraif/OSD-OS/wiki/Features) has the rest.

## Get it

- **The OSD/OS image** for a Raspberry Pi: download `OSD-OS-<version>-raspberry-pi.img.xz` from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest) and [flash it](os/README.md#flashing). [OSD/OS Setup](https://osdos.tv/setup/) sets the card up before its first start: display, Wi-Fi, accounts and every setting ([how](os/README.md#osdos-setup)).
- **The OSD/OS image for PCs**: `OSD-OS-<version>-pc-x86_64.img.xz` (or `-pc-arm64.img.xz`) from the same release starts a PC from a USB stick straight into OSD/OS, and can install itself to the PC's disk ([how](INSTALL.md#on-a-pc-from-a-usb-stick)). For a virtual machine there is an ISO, `OSD-OS-<version>-pc-x86_64.iso` or `-pc-arm64.iso` ([how](INSTALL.md#in-a-virtual-machine)).
- **As an app** on [Raspberry Pi OS](INSTALL.md#on-a-raspberry-pi), [macOS (ARM)](INSTALL.md#on-macos-arm), [SteamOS and other Linux x86_64](INSTALL.md#on-steamos--linux-x86_64) or [Windows 11 (x64)](INSTALL.md#on-windows-x64), or as a package on [FreeBSD](INSTALL.md#on-freebsd-amd64) and [OpenBSD](INSTALL.md#on-openbsd-amd64).
- **From a terminal**: `curl -fsSL https://osdos.tv/get.sh | sh` for the app, `curl -fsSL https://osdos.tv/get.sh | sh -s -- image` for the Raspberry Pi image (`pc` or `pc-arm64` in place of `image` for a PC's, `iso` or `iso-arm64` for the ISO), and `irm https://osdos.tv/get.ps1 | iex` in Windows PowerShell. Each checks the download's SHA-256 ([details](https://osdos.tv/)).

Tested on a Raspberry Pi 4, a Raspberry Pi 5 (8 GB) and a Windows 11 PC. On another board? Tell us in an [issue](https://github.com/mehmetraif/OSD-OS/issues).

## Learn more

- **[The website](https://osdos.tv/)** and **[the screen tour](docs/TOUR.md)**.
- **[The wiki](https://github.com/mehmetraif/OSD-OS/wiki)**: [installing](https://github.com/mehmetraif/OSD-OS/wiki/Installation), [using it](https://github.com/mehmetraif/OSD-OS/wiki/Using-OSD-OS), [the buttons on one page](https://github.com/mehmetraif/OSD-OS/wiki/Cheat-Sheet), [controls](https://github.com/mehmetraif/OSD-OS/wiki/Controls), [the Arcade](https://github.com/mehmetraif/OSD-OS/wiki/Arcade), [settings](https://github.com/mehmetraif/OSD-OS/wiki/Settings), [the image](https://github.com/mehmetraif/OSD-OS/wiki/The-OSD-OS-Image), [display](https://github.com/mehmetraif/OSD-OS/wiki/Display-Output) and [audio](https://github.com/mehmetraif/OSD-OS/wiki/Audio-Output) outputs, [modules](https://github.com/mehmetraif/OSD-OS/wiki/Modules), [themes](https://github.com/mehmetraif/OSD-OS/wiki/Themes), [troubleshooting](https://github.com/mehmetraif/OSD-OS/wiki/Troubleshooting) and the [FAQ](https://github.com/mehmetraif/OSD-OS/wiki/FAQ).
- **For developers**: [how it works](https://github.com/mehmetraif/OSD-OS/wiki/How-It-Works), [writing a module](https://github.com/mehmetraif/OSD-OS/wiki/Writing-a-Module), [building](BUILDING.md), [architecture](ARCHITECTURE.md) and [contributing](CONTRIBUTING.md).

## Credits and license

OSD/OS grew out of [240-MP](https://github.com/anthonycaccese/240-MP), Anthony Caccese's VCR-style frontend for CRTs and the app it all started from. It is a modified version of 240-MP, by Anthony Caccese and [its contributors](https://github.com/anthonycaccese/240-MP/graphs/contributors), under the same license, the GNU GPL v3.

OSD/OS is developed by mehmet raif tasdemir (darkBLACK). Its changes were written with [Claude Code](https://www.anthropic.com/claude-code), and its logos and the boot screen's cassette were made with [ChatGPT](https://chatgpt.com). The menus' typeface is [VCR OSD Mono](https://www.dafont.com/vcr-osd-mono.font) by Riciery Santos Leal (mrmanet). Everyone else it stands on is in the [credits](https://github.com/mehmetraif/OSD-OS/wiki/Credits), and in Settings → System → About on the device. The arcade games' title screens in the pictures here come from [progetto-SNAPS](https://www.progettosnaps.net/) through [ArcadeDB](https://adb.arcadeitalia.net/) and belong to the games' makers.

OSD/OS is free software under the [GNU General Public License v3.0](LICENSE). 240-MP is Copyright (C) 2026 Anthony Caccese and the 240-MP contributors; the modifications, from 2026 on, are Copyright (C) 2026 mehmet raif tasdemir (darkBLACK). The OSD/OS image's other software, each under its own licence, is listed in [os/NOTICE](os/NOTICE). Raspberry Pi, Netflix, Prime Video, YouTube, Plex, Jellyfin and Emby are their owners' trademarks; OSD/OS is not affiliated with or endorsed by any of them.
