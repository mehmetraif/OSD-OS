# To do: display modes

Work planned for Settings → Screen → Display Output and the Arcade's video, kept here until it is done. Every resolution below comes from a standard or from MAME's own data, never from a guess; the sources are at the end.

## 1. Presets with square pixels on a 4:3 tube

A resolution is exactly 4:3 when its width is 4/3 of its height: its pixels are then square on a 4:3 screen. All of them below are in Settings → Screen → Display Output, beside 320x240 (JAMMA 240p, 320 across), 640x480 interlaced (JAMMA 480i, 640 across) and 640x480 (JAMMA 31 kHz). Their timings are held to the standards by `tests/display_output_test.cpp`; **none has been seen on a screen yet**.

- [x] **JAMMA 288p 15 kHz (384x288)**: PAL's square-pixel sampling, halved for progressive lines (half of 14.75 MHz, 472 pixels a line, 312 lines, 50 Hz). Pi 3, Pi 4 and Pi 5.
- [x] **JAMMA 576i 15 kHz (768x576)**: PAL's square-pixel sampling (14.75 MHz, 944 pixels a line, 625 lines, 50 fields a second). Pi 3 and Pi 4: the Pi 5 can't interlace beside the board's I2C on GPIO 1.
- [x] **JAMMA 25 kHz (512x384)**: the medium-resolution mode of Atari's Seattle and Vegas games, 23 working games in MAME 0.264. The timing is Switchres' for its `arcade_25` at 60 Hz (15.974 MHz, 640 pixels a line, 416 lines): the figures MAME's drivers give are those games' own, with other totals and rates. Pi 3, Pi 4 and Pi 5.
- [x] **SCART RGB at the same sizes**: 320x240 and 384x288 (Pi 3 and Pi 4), and 640x480 and 768x576 interlaced (Pi 3, Pi 4 and Pi 5, whose SCART leaves GPIO 1 free).
- [ ] **Tried on a screen**, each on the board it is for: the JAMMA ones on an arcade monitor, SCART RGB's on a TV. HDMI's of the next section on a 4:3 monitor.

## 2. Other standard modes

- [x] **31 kHz SD** on the JAMMA board: 720x480p 60 Hz (CEA-861 VIC 2, 27 MHz, 858x525) and 720x576p 50 Hz (VIC 17, 27 MHz, 864x625), for a 31 kHz or tri-sync monitor.
- [x] **HDMI fixed 4:3 modes** (VESA DMT), for a 4:3 flat panel or a PC CRT through an HDMI to VGA adapter, 640x480 to 1600x1200. HDMI otherwise takes whatever the screen reports. The last three below are left out: OSD/OS draws 1080 lines at most on HDMI, and no 4:3 panel has them. Each at 60 Hz unless noted; pixel clock, then line and frame totals:

  | Mode | Clock | Totals | Horizontal |
  |---|---|---|---|
  | 800x600 | 40.000 MHz | 1056x628 | 37.9 kHz |
  | 1024x768 | 65.000 MHz | 1344x806 | 48.4 kHz |
  | 1152x864 (75 Hz only) | 108.000 MHz | 1600x900 | 67.5 kHz |
  | 1280x960 | 108.000 MHz | 1800x1000 | 60.0 kHz |
  | 1400x1050 | 121.750 MHz | 1864x1089 | 65.3 kHz |
  | 1600x1200 | 162.000 MHz | 2160x1250 | 75.0 kHz |
  | 1792x1344 | 204.750 MHz | 2448x1394 | 83.6 kHz |
  | 1856x1392 | 218.250 MHz | 2528x1439 | 86.3 kHz |
  | 1920x1440 | 234.000 MHz | 2600x1500 | 90.0 kHz |

- [x] **No exit codes for them.** osdos-stop's codes are used up (20-39 write a preset, 40-59 the same and power off, 70 is the app's own), so a preset added since has none: it is written by name through `osdos-display.socket`, and the app then restarts or powers off as Quit does. Launcher API 14.

## 3. Each game in its own mode

The goal: a game played on its own lines and refresh rate, so that a 224-line game at 59.18 Hz no longer runs on a fixed 240-line 60 Hz picture, out of step or at the wrong speed. On a Pi 5 first, then on a Pi 4 (section 4).

It is built, behind **Settings → Arcade → Emulator Video → Game's Own Mode**: On for every game, Auto (the default) for none: a recomp engine's game whose menu or picture the display output's mode would squeeze gets that same mode on other columns, its lines and refresh rate as they are, as not every monitor set up at 50 Hz holds 60. It is offered on a Raspberry Pi with a 15 kHz JAMMA display output (on a Pi 4 and a Pi 3 its first game finds whether the firmware takes a mode: section 4), and on the image for PCs with a 15 kHz output of the PC's. A game has yet to be played on it on the device: what to try there is the last step below.

**How it is done.** OSD/OS sets the game's mode itself, once Qt has let go of the screen and before the emulator starts, and puts its own back as it takes the screen back (`DisplayHandoff::setMode()`; the hand-back restores what was saved before the mode was set, so the menus' mode comes back the way everything else does). Both emulators are then made to keep the mode they find.

- **The arithmetic is [Switchres](https://github.com/antonioginer/switchres)'s** (GPL-2.0+, so fine beside OSD/OS's GPL-3.0), written again in `src/modetest/GameMode` for the one case needed: a progressive mode from a width, a line count and a refresh rate, within a monitor's ranges. Its library was not taken in: `modeline.cpp` and `monitor.cpp` alone do not choose a mode (`display.cpp` does, with the display back ends it is built on: X11, SDL and KMS, each optional), they are GNU C++ with a log of their own, and what OSD/OS must never do (lines doubled or stretched into a range, a refresh rate lowered to fit, an interlaced mode) is most of what they do. The tests hold the arithmetic to the tool's eight modes, which Switchres itself worked out: each comes out again to the pixel, the line and the hertz of its pixel clock. Switchres takes the refresh rate in single precision, and so does this.
- **The monitor's ranges come from the display preset**: each 15 kHz JAMMA preset names Switchres's `arcade_15` in `display-presets.json` (15.625 to 16.2 kHz, 49.5 to 65 Hz, 192 to 288 lines). No other preset names a monitor, and none gets a mode.
- **The game's figures come from MAME**: `-listxml` gives each machine's `display` with its size, rotation and refresh rate. `games.json` keeps the first screen's refresh rate and the number of screens beside the size (its version 5). A game FinalBurn Neo plays takes MAME's figures for its set; FinalBurn Neo's own list gives a size and no refresh rate, so a set MAME doesn't know takes its parent's rate where MAME knows the parent at the same size, and gets no mode otherwise.
- **The mode is 1920 across** for every game, a super resolution: a game of any width fills it, and so does one that changes its width as it plays. The tool's two modes at the games' own widths held as well; using them would need each game's width to be right, for nothing a 15 kHz tube can show.
- **Keeping the mode.** Neither emulator keeps a mode that is not one of the connector's own, and the DPI panel lists the preset's one mode. SDL 2.32's KMSDRM driver (`KMSDRM_AddDisplay()`) looks the CRTC's mode up in the connector's list and, not finding it, takes the connector's preferred mode as the display's, which MAME then asks for (a fullscreen window of the display's size, no mode of its own without `-switchres`) and SDL sets at the first frame. RetroArch 1.20's KMS context (`gfx_ctx_drm_set_video_mode()`) asks for a mode of the size the CRTC is on among the connector's alone, and fails to start its video when there is none. So both are preloaded with `osdos_keepmode.so` (`src/modetest/KeepMode.c`), which shows them each connector as listing the one mode its CRTC is on: one mechanism for both, with no change to either. It needs them to reach libdrm through the dynamic linker, as Debian's SDL2 and RetroArch do.
- **What each emulator is told on its mode.** MAME: the screen's shape as a tube's and the game's lines whole, as on any tube, with `-nofilter`; never `-syncrefresh` nor `-switchres`, as MAME keeps the game's speed by its own clock whatever mode the screen is on. RetroArch: a second config over its own (`--appendconfig`) with `video_refresh_rate` the mode's, the picture's shape in the mode's pixels, `video_smooth` off and no mode asked for of its own. RetroArch plays a frame for each of the screen's, so its speed is the screen's: on the game's mode that is the game's own.
- **Safety**: a mode is made only within the monitor's ranges, and set only when its line rate is within 5% of the one the screen is on (`modetest::safeFor()`, in the hand-off itself, whatever was asked). A game of 25 or 31 kHz, an interlaced one, and one whose lines and rate need more than 16.2 kHz get no mode. A mode the kernel refuses leaves the screen as it was, and the game starts on the preset's mode.
- **Looked at and left**: RetroArch's CRT SwitchRes (`crt_switch_resolution`: it would choose modes by a `switchres.ini` of its own, apart from MAME's, and 1.20 crashes with it on a Pi 5, [#19255](https://github.com/libretro/RetroArch/issues/19255)); RetroArch's `crt_switch_timings`, by which its KMS context makes and sets a mode from a config line (it works in stock 1.20 and needs no preload, and is the way back should the preload not reach RetroArch on the device); a change to OSD/OS's RetroArch build (not needed); GroovyMAME, which stays the user's own to install (no ARM build of it was found); Batocera-CRT-Script (PC graphics cards only), and Recalbox's CRT system and RGB-Pi OS (made for their own boards, with no licence to take code under).

What the Pi 5's DPI driver allows (`drivers/gpu/drm/rp1/rp1-dpi/` in Raspberry Pi's kernel, rpi-6.12.y):

- The mode comes from the CRTC state, not from the device tree, so a program can set any timing at run time through KMS (libdrm).
- Its only check is the pixel clock, 1 to 200 MHz; it sets the clock from the video PLL for each mode.
- Interlace needs GPIO 1, 2 and 3 given to the DPI, so not with the JAMMA board, whose I2C is on GPIO 1: progressive modes only. The driver calls its interlace experimental, and refuses interlaced modes in a kernel built without RP1's PIO (`rp1dpi_pipe_mode_valid()`).
- The `vc4-kms-dpi-generic` panel lists one mode, but a mode set by a program isn't limited to the connector's list: confirmed on the Pi (the run below).

The steps:

- [x] **A test tool first**, `osdos-modetest` (`src/modetest`, in the app's `bin/`): on the DPI output, eight modes as Switchres works them out for a 15 kHz arcade monitor (its `arcade_15`), each for six seconds with a picture that says which it is, then the mode it found put back. The menu's 240 lines at 60 Hz first, for comparison; 224 lines at 59.19, 59.64 and 60.61 Hz, 240 at 57.55 Hz and 256 at 55.02 Hz at 1920 across; and two at the games' own 320 and 384 across, whose pixel clock is a sixth of that. It shows no mode whose line rate isn't within 5% of the one the screen is on.
- [x] **Run it on a Pi 5 with the JAMMA board.** Run on 2026-11-27, kernel 6.18.60+rpt-rpi-2712, on DPI-1 (`drm-rp1-dpi`) with the screen on the JAMMA 720x288 preset, at 15.625 kHz. The kernel took all eight modes and refused none, the two at the games' own widths among them (320x224 at a 6.525 MHz clock, 384x224 at 7.797 MHz). On the monitor nothing rolled or tore in any of the eight, and it never lost sync from one mode to the next. Whether all four white edges were in sight in each was not reported.
- [ ] **Run it with the SCART RGB board.** A Pi 5's SCART RGB presets are interlaced (480i, 576i), a TV's rates are narrower than an arcade monitor's, and its sync is a composite one on GPIO 1: its presets name no monitor until the tool has been run on it.
- [x] **The mode for a game**: worked out from MAME's figures within the preset's monitor range, 1920 across, for horizontal games of one screen (`mame::ownModeFor()`).
- [x] **MAME**: the mode set before the screen is handed to MAME and OSD/OS's own put back once it ends, MAME preloaded so that its SDL keeps it.
- [x] **FinalBurn Neo**: the same mode by the same means, RetroArch preloaded so that its KMS context keeps it. Not through RetroArch's CRT SwitchRes.
- [x] **Safety**: never a mode outside the scan rate of the preset in force. A 15 kHz preset gets 15 kHz modes only; a 25 or 31 kHz game stays on the preset's mode. Too high a rate can damage a 15 kHz monitor.
- [x] **Open questions**, answered from the sources and the run. Does MAME's SDL KMSDRM keep the mode it finds? No: it sets the connector's preferred mode, and RetroArch's KMS context finds none and gives up; `osdos_keepmode.so` is for both (above). Does the monitor lose sync for a moment at each switch? Not between the tool's modes on the JAMMA board's monitor.
- [ ] **A game on the device**, on a Pi 5 with the JAMMA board, Game's Own Mode on (`tests/README.md`, "On a Raspberry Pi", has the steps and what the log says):
  - By hand first, one emulator at a time: `osdos-modetest --game 224@59.185606 --run '<command>'` from Exit to Terminal, with MAME's command, then RetroArch's. It says whether the command's picture came up on the mode it was given.
  - A 224-line game in FinalBurn Neo and one in MAME, a 240-line game, and a vertical game, which must stay on the menus' mode. For each: the log's lines, the picture from edge to edge with its lines whole, no tremor every second or so in a scrolling picture, the sound in step, and the menus back on their own mode after.
  - Whether the preload reaches both emulators (`arcade's picture is up on its mode` in the log, against `a mode it set itself`). Should it not reach RetroArch, the game does not start there; `crt_switch_timings` is the way round.
  - What clock the PLL makes for each mode (`dmesg | grep -i dpi` after a game): a clock a few parts in ten thousand off the mode's shows in MAME as a frame repeated every so many seconds.
  - Whether the picture is as wide and as high as the menus' (the white edges of the tool's pattern, which the first run did not report).
- [ ] **Left for later**: a vertical game on a monitor turned on its side, whose lines are then the screen's too; a game of fewer than 192 lines, shown in the middle of the fewest the monitor takes; the games' own widths in place of 1920; a monitor of the user's own in place of `arcade_15`.

## 4. The same on a Pi 4

A Pi 4, and a Pi 3, runs its DPI from the firmware (`dpi_timings` in `config.txt`, under fake KMS, `vc4-fkms-v3d`): what a preset sets changes only with a reboot, and whether the firmware changes the mode while the Pi runs isn't written down anywhere.

- [x] **Asked on the device, by the app itself.** Under fake KMS the kernel knows the firmware's DPI as its main LCD, a DSI connector, and hands every mode it is given to the firmware, the LCD's too (`RPI_FIRMWARE_SET_TIMING`, `vc4_crtc_mode_set_nofb()` in `vc4_firmware_kms.c`), whatever the firmware then does. Game's Own Mode on **On** is offered on a Pi 4 and a Pi 3 as on a Pi 5: the first mode asked for comes after a trial of the screen's own mode 6 lines longer, its refresh rate measured before and after (`DisplayHandoff::firmwareTakesModes()`). Where it follows, games play on their modes; where it doesn't, none is set and the app says so once.
- [ ] **The answer, on a Pi 4 and on a Pi 3**: a game played with Game's Own Mode on **On**, then the log's `The display output is the Raspberry Pi's firmware's: it …` line, or `osdos-modetest`, which now says the refresh rate it measured on each mode. If modes are taken, the rest of this section isn't needed, and Auto can do on them what it does on a Pi 5 (`ArcadeBackend::recompColumns()`).
- [ ] **The DPI under full KMS** (`vc4-kms-v3d` with `vc4-kms-dpi-generic`, as the Pi 5's presets have it), where the kernel's own DPI driver sets the mode: a preset of it for the JAMMA and SCART RGB boards on a Pi 4, tried with `osdos-modetest`.
- [ ] **What full KMS changes on a Pi 4**, each tried on the device: video playback (mpv's flags there are the Pi 5's kind, not fake KMS's: [ARCHITECTURE.md → Per-device video decode profiles](../ARCHITECTURE.md#per-device-video-decode-profiles)), the screen's hand-off to mpv, MAME and RetroArch (DisplayHandoff), the boards' sound on GPIO 18 and 19 (`audremap`), and the sync a SCART RGB board needs.
- [ ] **Interlaced presets**: the kernel's own DPI driver refuses interlaced modes (`vc4_dpi_encoder_mode_valid()` in `vc4_dpi.c`), which the firmware's shows (JAMMA 480i and 576i are a Pi 4's and a Pi 3's today). Under full KMS those presets would stay the firmware's, on their one mode, and only the progressive ones move.
- [ ] **A Pi 3**: the same firmware DPI, so the same steps after the Pi 4.
- [ ] **Then section 3's on it**: under full KMS the output is a DPI connector as on a Pi 5, so Game's Own Mode sets its modes without the trial, with the same safety.

## 5. What MAME's games ask for

MAME 0.264's `-listxml`: 14,819 coin-operated machines, 14,711 of them raster. Below, the 4,414 working parents (driver status good or imperfect, clones left out).

| Horizontal rate | Games | Share |
|---|---|---|
| 15 kHz | 2,180 | 49.4% |
| Unknown (no raw timing in MAME, mostly older 15 kHz games) | 1,937 | 43.9% |
| 31 kHz | 138 | 3.1% |
| 25 kHz | 85 | 1.9% |
| Other | 74 | 1.7% |

| Lines | Share |
|---|---|
| 224 or fewer | 50.1% |
| 225 to 240 | 29.3% |
| 241 to 256 | 7.5% |
| 257 to 288 | 1.5% |
| 289 to 384 | 3.4% |
| 385 to 480 | 7.4% |
| More | 0.8% |

| Refresh | Share |
|---|---|
| 59.7 to 60.5 Hz | 58.4% |
| 59.0 to 59.7 Hz | 15.2% |
| 55 to 57 Hz | 10.2% |
| 60.5 to 62 Hz | 7.4% |
| 57.9 to 59.0 Hz | 3.4% |
| 50 Hz | 3.2% |

- Commonest sizes: 320x224 (8.9%), 256x224 (7.2%), 320x240 (7.2%), 256x224 vertical (6.5%), 320x200 (5.5%), 256x240 (5.1%), 640x480 (4.8%), 384x224 (2.7%). 21.5% are vertical.
- Exactly 4:3: 712 games, 320x240 (389), 640x480 (226), 256x192 (38), 512x384 (27), 288x216 (17), 400x300 (11), 576x432 (4).
- 25 kHz: 512x384 (23), 640x480 (23), 496x384 (20), 512x400 (12). 31 kHz: 640x480 (38), 543x465 (27), 640x240 (26), 724x483 (17).

## Sources

- [Linux `drm_edid.c`: VESA DMT and CEA-861 mode tables](https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/drm_edid.c)
- [SGI, Video Sampling: square-pixel and CCIR-601 rates](https://ftp.jurassic.nl/mirrors/ftp.sgi.com/sgi/video/rld/vidpage/sampling.html)
- [Raspberry Pi kernel, RP1 DPI driver (rpi-6.12.y)](https://github.com/raspberrypi/linux/tree/rpi-6.12.y/drivers/gpu/drm/rp1/rp1-dpi)
- [Raspberry Pi kernel, vc4's fake KMS and DPI drivers (rpi-6.12.y)](https://github.com/raspberrypi/linux/tree/rpi-6.12.y/drivers/gpu/drm/vc4): `vc4_firmware_kms.c`, `vc4_dpi.c`
- [RetroArch #19255: CRT SwitchRes on a Pi 5](https://github.com/libretro/RetroArch/issues/19255)
- SDL 2.32.4, `src/video/kmsdrm/SDL_kmsdrmvideo.c` (`KMSDRM_AddDisplay()`) and `SDL_kmsdrmopengles.c` (`KMSDRM_GLES_SwapWindow()`); MAME 0.276, `src/osd/sdl/window.cpp` (`sdl_window_info::complete_create()`) and `src/emu/render.cpp`; RetroArch 1.20.0, `gfx/drivers_context/drm_ctx.c`, `gfx/drivers/gl2.c` and `retroarch.c` (`driver_adjust_system_rates()`): what each does with the mode it finds, and how it paces a game.
- The run of `osdos-modetest` on a Raspberry Pi 5 with a JAMMA board, 2026-11-27 (section 3).
- [Switchres](https://github.com/antonioginer/switchres), and [RetroArch's CRT SwitchRes guide](https://docs.libretro.com/guides/crtswitchres/)
- [GroovyMAME's releases](https://github.com/antonioginer/GroovyMAME/releases), [Batocera-CRT-Script](https://github.com/ZFEbHVUE/Batocera-CRT-Script)
- [Recalbox RGB JAMMA 2: per-game modes on a Pi 5](https://www.recalbox.com/recalbox-rgb-jamma)
- [Museum of the Game: arcade monitor rates](https://arcade-museum.com/monitor.html)
- MAME 0.264's `-listxml` (Ubuntu 24.04's `mame` package), counted by display, scan rate and refresh.
