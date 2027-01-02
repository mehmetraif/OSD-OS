# Building OSD/OS

If you are interested in building your own version of OSD/OS and adding things to it then this page should hopefully cover what you would need to get an environment set up.  I've included details for macOS on ARM (where I primarily build), Raspberry Pi OS, Linux x86_64 and Windows.  And if you create a feature you would like to contribute back to this repo please open a PR, I'd be glad to talk through it.

## macOS (ARM)

### Prerequisites (one-time)

**Set up Build tools:**

```bash
brew install cmake
```

**Install Qt 6.*:**

- Download from [qt.io/download](https://qt.io/download) or `brew install qt@6`.
- Install to `~/Qt/`
- With the installer, add **Qt Shader Tools** (under Additional Libraries; Homebrew's Qt includes it): it compiles the effects' shaders into the app. Optional: without it Settings leaves out the text, background and screen effects and the Ripple, Wave and Drop transitions, and a theme's with them.
- And **Qt Quick 3D** (Homebrew's Qt includes it): it draws the Arcade screen's Orb look (the Orb theme's). Optional, and only at run time: without it the Arcade screen keeps its own look.

**Install mpv (required for playback):**

```bash
brew install mpv
```

Note: OSD/OS uses mpv as an external subprocess for video playback. It does not link against libmpv at build time, so mpv only needs to be on your `PATH` when running the app. The Transparent Background setting (video played inside the app's window) opens Homebrew's libmpv at run time; it is built in when `pkg-config` finds mpv's headers, which `brew install mpv pkgconf` provides.

**Install FluidSynth and libopenmpt (optional, for menu music in MIDI or a tracker's module):**

```bash
brew install fluid-synth libopenmpt
```

A MIDI file is played by FluidSynth with a SoundFont, which Homebrew's FluidSynth doesn't bring: put a General MIDI `.sf2` (FluidR3_GM, TimGM6mb, …) in the data directory's `soundfonts` folder. Homebrew's mpv may not play XM, MOD, S3M or IT itself; libopenmpt's `openmpt123` makes them into a WAV for it.

**Install yt-dlp and Deno (optional, required only for the YouTube module):**

```bash
brew install yt-dlp deno
```

mpv's ytdl hook uses `yt-dlp` to resolve YouTube URLs at playback time, and the YouTube module's Search runs it too. Settings' Subscriptions and Playlists, and two optional files in the data directory beside them, add to the module's tree (`#` comments allowed in both files; each list only gates its own entries): `youtube_subscriptions.txt` (one channel ID per line — adds Subscriptions/Channels; see the wiki's [YouTube](https://github.com/mehmetraif/OSD-OS/wiki/YouTube#channels-and-subscriptions) page) and `youtube_playlists.txt` (one playlist URL or ID per line, optional `My Name | <url>` display-name prefix — adds Playlists; contents are fetched by running `yt-dlp` directly).

For full YouTube support, current yt-dlp versions also use an external JavaScript runtime. Deno is the recommended runtime. See yt-dlp's [EJS setup guide](https://github.com/yt-dlp/yt-dlp/wiki/EJS) for the currently supported runtimes and versions.

**Install MAME (optional, required only for the Arcade module):**

```bash
brew install mame
```

The Arcade module plays its games in MAME, a program of its own: it looks for `bin/mame` in the data directory first, then `mame` on the `PATH`. See the wiki's [Arcade](https://github.com/mehmetraif/OSD-OS/wiki/Arcade) page.

**Install RetroArch (optional, for the Arcade module's second engine, FinalBurn Neo):**

```bash
brew install --cask retroarch
```

The module finds `RetroArch.app` in `/Applications`. The release's DMG brings OSD/OS's FinalBurn Neo cores, built from the commit `scripts/engines.env` names, with the list of games and the licence ([FinalBurn Neo's cores](#finalburn-neos-cores)); a build from source has none, and Settings → Arcade → FinalBurn Neo downloads libretro's core, its list of games and its licence instead, unpacking the core with minizip (below), or `scripts/build-fbneo.sh` builds the pinned one. The DMG also brings TAD reComp's libretro core and its licence ([TAD reComp's core](#tad-recomps-core)), which `scripts/build-tadrecomp.sh` builds for a build from source.

**Install minizip (optional, for the High Scores module's tables and FinalBurn Neo's download):**

```bash
brew install minizip
```

The High Scores module reads MAME's high score files with openhi2txt (`thirdparty/openhi2txt`, built with the app), which opens hi2txt's game definitions (`modules/highscores/data/hi2txt.zip`) with minizip, linked into the app. Without it the module is there but shows no tables, and says why, and the Arcade module can't unpack the FinalBurn Neo core it downloads (one installed with RetroArch still plays). See the wiki's [High Scores](https://github.com/mehmetraif/OSD-OS/wiki/High-Scores) page.

**Install SDL2 (required, gamepad input):**

```bash
brew install sdl2
```

SDL2 is a build-time dependency — `InputManager` links against it for USB game controller support (see [Gamepad input](#gamepad-input-inputcfg)).

**Optional NFC Reader build support:**

- No extra package install is needed on macOS. The PN532 USB driver talks to the reader over plain termios and links nothing, and `PCSC.framework` is provided by the OS — so both reader drivers are always compiled in.

### Get the source

```bash
git clone https://github.com/mehmetraif/OSD-OS.git
cd OSD-OS
```

### Build

**First time, and after any CMakeLists.txt changes:**

```bash
cmake -B build -DCMAKE_PREFIX_PATH=~/Qt/6.11.0/macos . && cmake --build build
```

**For incremental builds:**

```bash
cmake --build build
```

### Run

You can either double-click `build/osdos.app` in Finder, or run from the terminal:

```bash
APP_ROOT=$(pwd) ./build/osdos.app/Contents/MacOS/osdos
```

### Configuration

On macOS all user configuration is stored at:

```
~/Library/Application Support/OSD-OS/
  config.json       ← app and module settings
  lists.json        ← the modules' favorites and recently watched (YouTube keeps its history in youtube_history.json)
  plex_auth.json    ← plex auth
  input.cfg         ← optional gamepad mapping overrides (see Gamepad input below)
```

Those are the main ones; the wiki's [Configuration files](https://github.com/mehmetraif/OSD-OS/wiki/Configuration-Files) page lists every file the app keeps there.

This directory is created automatically on first run. It is separate from the app itself, so deleting or rebuilding the app will not wipe your settings.

## Raspberry Pi OS (arm64)

### Prerequisites (one-time)

Run on the Pi with RPi OS Trixie (Debian 13):

```bash
sudo apt-get update
sudo apt-get install -y \
  build-essential cmake pkgconf \
  qt6-base-dev qt6-declarative-dev \
  qml6-module-qtquick qml6-module-qtquick-window \
  libqt6svg6 qt6-svg-dev qt6-svg-plugins qt6-wayland \
  qt6-shadertools-dev \
  libdrm-dev libxkbcommon-dev libssl-dev \
  libsdl2-dev libpcsclite-dev libmpv-dev libminizip-dev \
  mpv
```

`libmpv-dev` builds in Transparent Background, `libpcsclite-dev` the NFC Reader's PC/SC readers and `libminizip-dev` the High Scores module's tables (its static library is linked in, so nothing more is needed at run time); without one of them, the build goes on without its part.

`mpv` is the playback engine — OSD/OS launches it as a subprocess. No libmpv build dependency is required. `libmpv-dev` is optional: with its headers the Transparent Background setting is built in, which plays video inside the app's window through libmpv (`libmpv2`, opened at run time; `install.sh` and the OS image install it).

`qt6-shadertools-dev` is optional too: it compiles the effects' shaders (`shaders/`) into the app, for the text, background and screen effects and the Ripple, Wave and Drop transitions; without it they are left out. Nothing of it is needed at run time.

`qml6-module-qtquick3d` and `qml6-module-qtquick3d-helpers` (Qt 6.6 or later) draw the Arcade screen's Orb look, the Orb theme's, at run time only: nothing is built against them, and without them the Arcade screen keeps its own look (`install.sh` and the OS image install them). To compile a theme's own shader, `qt6-shader-baker` brings `qsb` (`/usr/lib/qt6/bin/qsb`; see the [theme template](docs/theme-template/)).

The menu music plays MIDI files with FluidSynth and a SoundFont, and a tracker's module mpv can't play with openmpt123, at run time only: `sudo apt install fluidsynth timgm6mb-soundfont openmpt123` (`install.sh` and the OS image install them). Without them those files don't play; recordings (MP3, OGG, FLAC, WAV …) need only mpv.

For the NFC Reader module, `libpcsclite-dev` is optional and only needed for PC/SC readers such as the ACR122U — it is detected automatically at configure time. A PN532 USB reader needs no build dependency at all.

Settings → Network → Bluetooth talks to BlueZ through Qt D-Bus, which `qt6-base-dev` includes; without it the row is left out. At run time it needs `bluez` (Raspberry Pi OS Lite has it), with the user the app runs as in the `bluetooth` group (`sudo usermod -aG bluetooth $USER`; `install.sh` and the OS image do this).

```bash
sudo apt-get install -y libpcsclite-dev
```

Either way, run the reader setup script once to grant device access (it installs a udev rule for PN532 readers, and `pcscd` plus a polkit rule when PC/SC is usable on the distro):

```bash
bash scripts/setup-nfc-reader.sh
```

For the YouTube module, additionally install `yt-dlp` — mpv's ytdl hook uses it to resolve YouTube URLs at playback time and it needs to be up to date.  The version bundled with mpv by default on the Raspberry Pi is out of date so you'll need to use wget to get the latest directly from yt-dlp's github.

```bash
sudo wget https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp -O /usr/local/bin/yt-dlp && sudo chmod a+rx /usr/local/bin/yt-dlp
```

For full YouTube support, yt-dlp also uses an external JavaScript runtime; install the recommended Deno runtime by following yt-dlp's [EJS setup guide](https://github.com/yt-dlp/yt-dlp/wiki/EJS), and make sure `deno` is on the `PATH` of the user or systemd service that runs OSD/OS.

The [OSD/OS](os/README.md) image comes with both: yt-dlp's nightly build in the data directory (`~/.local/share/OSD-OS/bin/yt-dlp`), which a timer updates after each boot and once a day, and Deno in `/usr/local/bin`.

If yt-dlp is current and Deno is detected but YouTube still returns `Sign in to confirm you're not a bot`, the response can be route-specific. On a system that already has working IPv6, compare:

```bash
yt-dlp --verbose --simulate --force-ipv4 \
  'https://www.youtube.com/watch?v=VIDEO_ID'
yt-dlp --verbose --simulate --force-ipv6 \
  'https://www.youtube.com/watch?v=VIDEO_ID'
```

If IPv4 returns the bot-check error while IPv6 succeeds, the failure is tied to the IPv4 route rather than the yt-dlp installation. A working IPv6 route may allow playback to proceed, but enabling it is a device and network configuration choice outside OSD/OS.

IPv6 is not an OSD/OS requirement, and OSD/OS should not enable or force it automatically; these commands are only a diagnostic.

For the Arcade module, install MAME, at run time only: `sudo apt install mame` (the OS image has it; `install.sh` doesn't install it). The module looks for `bin/mame` in the data directory first, then `mame` on the `PATH`, then `/usr/games/mame`. For its second engine, FinalBurn Neo, install RetroArch the same way (`sudo apt install retroarch`), with the user the app runs as in the `input` group (the release's arm64 tarball brings a RetroArch of its own, with TLS, which runs on the libraries that package brings: [RetroArch with TLS](#retroarch-with-tls)), then download the core in Settings → Arcade → FinalBurn Neo (an app built with minizip unpacks it; the OS image has the core already). See the wiki's [Arcade](https://github.com/mehmetraif/OSD-OS/wiki/Arcade) page.

### Get the source

```bash
git clone https://github.com/mehmetraif/OSD-OS.git
cd OSD-OS
```

### Build

**First time, and after any CMakeLists.txt changes:**

```bash
cmake -B build
```

**For incremental builds:**

```bash
cmake --build build
```

No `CMAKE_PREFIX_PATH` needed — Qt 6 from apt is found automatically.

### Run

**With a desktop** (RPi OS Full with a display server):

```bash
APP_ROOT=$(pwd) ./build/osdos
```

**Without a Desktop** (RPi OS Lite with no display server):

```bash
APP_ROOT=$(pwd) QT_QPA_PLATFORM=eglfs ./build/osdos
```

`eglfs` uses the KMS/DRM framebuffer directly without X11 or Wayland.

### Configuration

On Raspberry Pi OS all user configuration is stored at:

```
~/.local/share/OSD-OS/
  config.json      ← app and module settings
  lists.json       ← the modules' favorites and recently watched (YouTube keeps its history in youtube_history.json)
  plex_auth.json   ← plex auth
  input.cfg        ← optional gamepad mapping overrides (see Gamepad input below)
```

Those are the main ones; the wiki's [Configuration files](https://github.com/mehmetraif/OSD-OS/wiki/Configuration-Files) page lists every file the app keeps there.

This directory is created automatically on first run. It is separate from the app itself, so deleting or rebuilding the app will not wipe your settings.

## Linux x86_64 (AppImage)

For Intel/AMD desktops and the **Steam Deck**, OSD/OS ships as a self-contained **AppImage** — a single executable that bundles Qt, SDL2 and mpv, so it runs on immutable distros like SteamOS with no package-install step. (This differs from the Raspberry Pi arm64 build, which is a `.tar.gz` that relies on `apt` via `install.sh`.)

The app itself is architecture-agnostic — the same C++/QML builds on x86_64 unchanged. On a desktop compositor (SteamOS gamescope / KDE, X11/Wayland) it passes `--hwdec=vaapi,nvdec,vaapi-copy,nvdec-copy,no`, letting mpv pick VA-API on Intel/AMD GPUs and NVDEC on NVIDIA, and degrading to software otherwise (overridable via `mpv_video_args`). This is an explicit list rather than `auto-safe` because `auto-safe` also considers Vulkan video decode: on a host where neither NVDEC nor VA-API initialises, mpv reaches it, shows one frame and then deadlocks. Vulkan *output* is unaffected and still used.

### Prerequisites (one-time)

On a Debian/Ubuntu x86_64 build host:

```bash
sudo apt-get install -y build-essential cmake pkgconf \
  libdrm-dev libssl-dev libsdl2-dev libpcsclite-dev \
  libgl1-mesa-dev libxkbcommon-dev mpv
```

`libpcsclite-dev` is optional and only adds PC/SC reader support to the NFC module. It is listed here because CI builds with it, so the released AppImage bundles `libpcsclite.so.1` and PC/SC works on any host running `pcscd`. Leaving it out still produces a working build — the PN532 USB driver links nothing.

Qt 6 can come from your distro (`qt6-base-dev qt6-declarative-dev qt6-svg-dev qt6-shadertools-dev qml6-module-qtquick*`) or from the [Qt online installer](https://www.qt.io/download-qt-installer) with Qt Shader Tools (set `CMAKE_PREFIX_PATH` to it, matching CI's Qt 6.7). For the Orb look, add Qt Quick 3D, and **Qt Quick Timeline with it**: `linuxdeploy-plugin-qt` bundles every module of Qt Quick 3D, and AssetUtils' library links against Timeline's, so without Timeline that library is left out and the [audit](#host-library-audit) stops the build. CI's Qt has `qtshadertools qtquick3d qtquicktimeline`.

> **The bundled `mpv` should be modern (≥ 0.38)** — the app's "forced subtitles only" option (`--subs-with-matching-audio=forced`) was added in mpv 0.38, and distro packages are often older (Ubuntu 24.04 ships 0.37, 22.04 ships 0.34.1). An older mpv still plays (the app asks it its options once and gives it `--subs-fallback-forced=always` alone for Forced Only), but picks forced subtitles less finely. If your distro's mpv is too old, build one first and point `MPV_BIN` at it:
>
> ```bash
> MPV_BIN=$(scripts/build-mpv.sh) scripts/build-appimage.sh --configure
> ```
>
> `scripts/build-mpv.sh` compiles mpv 0.41 against your system FFmpeg (needs the meson + FFmpeg/libass/libplacebo/lua/vaapi `-dev` packages — see the CI job). If your distro already ships mpv ≥ 0.38, you can skip it and `build-appimage.sh` uses the system mpv. Note the build host sets the AppImage's glibc floor.

### Build the AppImage

```bash
# Configure + build, then bundle into a portable AppImage in one step:
CMAKE_PREFIX_PATH=/path/to/Qt/6.8.x/gcc_64 scripts/build-appimage.sh --configure
```

This produces `OSD-OS-linux-x86_64.AppImage` in the repo root. On first run the script downloads `linuxdeploy`, `linuxdeploy-plugin-qt` and `appimagetool` into `.appimage-tools/` (cached), with the runtime the AppImage starts with. Each is a release named in the script by its version and SHA-256: another file is refused, and a cached one of another version is fetched again. To raise one, change both lines together. Drop `--configure` if you have already built into `build/` yourself.

The script installs into an `AppDir` using the FHS layout (`usr/bin/osdos`, `usr/share/osdos`), bundles a copy of `mpv`, deploys Qt, then prunes host-provided GPU/driver libraries (VA-API, GL, libdrm…) so the target's own drivers are used. The desktop file and the AppStream metadata go in under one reverse-DNS name, `tv.osdos.osdos` (`packaging/linux/tv.osdos.osdos.desktop`, and `tv.osdos.osdos.appdata.xml` in `usr/share/metainfo`): appimagetool looks for the metadata by the desktop file's name, and where `appstreamcli` is installed it validates the two together (`validate-tree`), stopping the build on a warning.

#### Wayland client libraries and X11-only targets

Debian/Ubuntu build SDL2 and mpv with the Wayland backend on, so both hard-link `libwayland-client`, `libwayland-cursor` and `libwayland-egl`, and mpv additionally hard-links `libva-wayland`. The dynamic loader therefore needs all of them **even on a machine that will only ever run X11** — and minimal X11-only images (Batocera, other buildroot handhelds, slim containers) ship none of them, so the app used to die before `main()` with `error while loading shared libraries: libwayland-egl.so.1`.

`libvulkan.so.1` is carried for a subtler reason: Batocera *has* one, but built without Wayland support, so mpv died on `undefined symbol: vkCreateWaylandSurfaceKHR` (via libplacebo) even though every library resolved. None of these are driver libraries — the `libwayland` ones are protocol shims, `libva-wayland` is 27 KB of `vaGetDisplayWl` glue delegating to `libva.so.2`, and `libvulkan.so.1` is the Khronos *loader*, which `dlopen`s the host's ICD from `vulkan/icd.d`. Hardware decode therefore still runs on the host's own driver in every case. So the build stages a copy in `usr/lib/fallback/` instead of pruning them, and `packaging/linux/AppRun` prepends that directory to `LD_LIBRARY_PATH` **only when the host cannot satisfy them itself**. A real Wayland host keeps using its own copies, matching whatever its Mesa EGL loads.

`AppRun` decides by running both bundled binaries (`osdos` and `mpv`) through `LD_TRACE_LOADED_OBJECTS=1` and looking for `=> not found`, rather than checking whether files of that name exist. That distinction is load-bearing: Batocera keeps *32-bit* Wayland libraries in `/lib32` and registers them in `ld.so.cache` while shipping no 64-bit copies, so a filename check reports "the host has it" for libraries the 64-bit loader will correctly refuse. mpv is traced too because it is a separate executable with dependencies the app never has — `libva-wayland` is mpv's alone, so tracing only the app would miss a host that can start the UI but not play. Only the libraries we carry spares of are considered — a host missing Mesa reports `libGL => not found`, and reacting to that would wrongly pull our copies ahead of a host's working ones. A trace resolves libraries but not the symbols inside them, so `AppRun` additionally runs `mpv --version`: that is what catches a library which exists but is missing an entry point, and it is not something the build-time audit can ever detect — only the target can. `AppRun` also pins `QT_QPA_PLATFORM=xcb` when `DISPLAY` is set — the bundle ships the xcb platform plugin only.

#### The host's environment for the programs the app starts

What `AppRun` sets is for the bundle alone. Before it changes anything it keeps what the host had in each variable it touches: `OSDOS_HOST_<NAME>` for a value (an empty one too), the names that were unset in `OSDOS_HOST_UNSET`, and the bundle's folder in `OSDOS_BUNDLE`. A record already in the environment is left as it is, so it stays the host's. A program the app starts that is not one of the bundle's own (MAME, RetroArch, the web player's browser, a script, a yt-dlp or an mpv of the user's) is given the host's values back, nothing of the bundle in `LD_LIBRARY_PATH`, and no `APPDIR`, `APPIMAGE`, `ARGV0` or `OWD` (`childenv::forProgram()`, `src/util/ChildEnvironment.h`): with the bundle's library path such a program loaded the bundle's copies of libraries in place of its own, and a Qt program of the host's the bundle's style. The bundle's own programs (an ELF file in it, as its `mpv`) keep the app's environment, the fallback libraries with it. `tests/apprun_test.sh` runs `AppRun` on a stand-in bundle.

`AppRun` also turns Qt's QML cache off (`QML_DISABLE_DISK_CACHE=1`) unless the user set a QML cache variable: the cache is kept by each file's path, and the bundle is mounted at a new path every run, so it never found a file again and only grew ([ARCHITECTURE.md → Updates and the QML cache](ARCHITECTURE.md#updates-updatemanager-and-the-qml-cache)).

#### Host-library audit

After pruning, the script walks every ELF in the `AppDir`, collects the `DT_NEEDED` sonames, and fails the build if any of them is neither bundled nor allowed to come from the host. The allowed set is `ALLOWED_HOST_LIBS` (the upstream AppImage excludelist) plus whatever the pruning step just deleted, added automatically so the two lists can't drift apart. That set is the explicit promise about which machines can run the build — the Wayland breakage above was exactly this promise growing silently.

If the audit fails it prints each unsatisfied soname and the files needing it. Usually the fix is to bundle the library. Only add it to `ALLOWED_HOST_LIBS` if every supported target genuinely provides it; to unblock a release without editing the script, pass `ALLOW_HOST_LIBS_EXTRA="soname …"`.

### Run

```bash
chmod +x OSD-OS-linux-x86_64.AppImage
./OSD-OS-linux-x86_64.AppImage
```

Configuration lives at `~/.local/share/OSD-OS/` (same as the Pi). See [INSTALL.md](INSTALL.md) for the Steam Deck end-user flow (Desktop Mode + adding it to Steam for Gaming Mode).

`yt-dlp` is deliberately **not** bundled (it needs to be updatable independently of app releases). For the YouTube module on an immutable distro, drop a copy at `~/.local/share/OSD-OS/bin/yt-dlp` (`chmod +x`, update with `yt-dlp -U`); the app resolves it there first, then a `yt-dlp` sibling of the binary, then `PATH`, and hands the chosen path to mpv's ytdl hook via `--script-opts=ytdl_hook-ytdl_path=…` so both use the same copy. See the wiki's [YouTube](https://github.com/mehmetraif/OSD-OS/wiki/YouTube#how-osdos-finds-yt-dlp) page.

## Windows (x64)

A build for Windows 11 on x64, which each release publishes as `OSD-OS-<tag>-windows-x64.zip` ([INSTALL.md](INSTALL.md#on-windows-x64)): the menus, films from Local Files and the media servers, YouTube, the Arcade module with Windows builds of MAME and RetroArch, RetroAchievements, netplay and High Scores. What is the Pi's or a Linux desktop's is left out, as on macOS: Display Output, Audio Output's cards (the default device plays), Bluetooth and Wi-Fi (Windows' own settings), the JAMMA helper, Scripts, the NFC reader, the updater's install (it names a newer version, to download by hand) and, for now, Transparent Background. Nothing of it has been tried on a PC yet beyond the build: the **Windows build** workflow ([windows.yml](.github/workflows/windows.yml)) builds it on every pull request that touches the sources and uploads `osdos-windows-x64`, a copy to try.

### Prerequisites (one-time)

- **Visual Studio 2022 Build Tools** with the *Desktop development with C++* workload (MSVC, the Windows SDK, CMake and Ninja).
- **Qt 6.8** for MSVC 2022 64-bit from the Qt installer, with **Qt Shader Tools** (the effects' shaders) and **Qt Quick 3D** (the Arcade screen's Orb look; both optional, as on macOS).
- **vcpkg** for SDL2, OpenSSL and minizip (with zlib):

```bat
git clone https://github.com/microsoft/vcpkg C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat
C:\vcpkg\vcpkg install sdl2 openssl minizip --triplet x64-windows
```

- **mpv** (required for playback): a build from [mpv.io](https://mpv.io/installation/) (shinchiro's), its folder put beside `osdos.exe` as `mpv\`, or `mpv.exe` beside the app or on the `PATH`.
- **MAME** and **RetroArch** for Windows (optional, the Arcade module): `mame.exe` and RetroArch's folder on the `PATH`, or downloaded from the app: Settings → Arcade → MAME downloads mamedev's 64-bit build, Settings → Arcade → FinalBurn Neo downloads libretro's RetroArch and the Windows core.
- **yt-dlp** and **Deno** (optional, YouTube): `yt-dlp.exe` and `deno.exe` on the `PATH`.

### Build

In a *x64 Native Tools Command Prompt for VS 2022* (or after `vcvars64.bat`):

```bat
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_TOOLCHAIN_FILE=C:\vcpkg\scripts\buildsystems\vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows ^
  -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64 -DCMAKE_INSTALL_PREFIX=%CD%\install
cmake --build build --parallel
cmake --install build
C:\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe --release --qmldir . install\osdos\osdos.exe
copy build\*.dll install\osdos\
copy C:\vcpkg\installed\x64-windows\bin\libssl*.dll install\osdos\
```

(`6.8.3` stands for the Qt version installed.) vcpkg puts the libraries the app links beside the built binary (SDL2, OpenSSL's libcrypto, minizip, zlib); `windeployqt` adds Qt's libraries, plugins and QML modules; libssl is what Qt's TLS plugin opens at run time. The install is one folder, `install\osdos\`: `osdos.exe`, the libraries, Qt's plugins and QML modules, and the app's own files (`Main.qml`, `views\`, `modules\`, `assets\`, `scripts\`, `LICENSE`) together in it, as a Windows program is unpacked and run. The app takes the folder `Main.qml` is in beside its binary as its `APP_ROOT`, so the folder can be moved or unzipped anywhere whole; the `osdos-windows-x64` artifact is that folder, with FinalBurn Neo's cores, OSD/OS's LAN core among them, the list and licence beside `osdos.exe` (`fbneo_libretro.dll`, `osdos_lan_libretro.dll`, `fbneo-arcade.dat`, `fbneo-license.txt`; [FinalBurn Neo's cores](#finalburn-neos-cores)), which a build of your own takes from there or from the data folder's `arcade\retroarch\cores`, and with TAD reComp's core and its licence beside them (`tadrecomp_libretro.dll`, `tadrecomp-license.txt`; [TAD reComp's core](#tad-recomps-core)). The LZMA SDK's 7z decoder (`thirdparty/lzma`, public domain) is built in on every system (`cmake/lzma.cmake`, the static library `osdos_lzma`), for the MAME and RetroArch for Windows that Settings → Arcade → MAME and → FinalBurn Neo download as 7z archives (MAME's a self-extracting one); it needs no package.

### Run

```bat
install\osdos\osdos.exe
```

or, from the source tree, `set APP_ROOT=%CD%` then `build\osdos.exe` (with Qt's `bin` on the `PATH`). The build is a windowed program, which no console opens with: it writes its log to `osdos.log` in the data folder (`%APPDATA%\OSD-OS\`), the run before's kept as `osdos-previous.log`, and to the console it was started from, if any (`util/LogFile`). `osdos.exe` carries OSD/OS's icon, `packaging/windows/osdos.ico`, as its `IDI_ICON1` resource: Explorer shows it, and Qt gives it to the app's window, in the title bar and on the taskbar. The icon holds the sizes Windows asks for, 16 to 256 pixels; up to 48 they are drawn pixel by pixel, so that the frame and the stripes stay sharp, and above that they are the picture itself, scaled down. The same sizes, as PNGs in `assets/images/app-icon/`, are the window's icon on the other desktops that show one (X11, including XWayland, and the BSDs'): the app sets them as it starts (`main.cpp`); a Mac's Dock keeps the bundle's icon, `packaging/macos/osd-os.icns`, the same picture, as is the AppImage's, `packaging/linux/osd-os.png`.

### Configuration

```
%APPDATA%\OSD-OS\
  config.json       ← app and module settings
  lists.json        ← the modules' favorites and recently watched
  input.cfg         ← optional gamepad mapping overrides
```

## FreeBSD and OpenBSD (amd64)

A desktop app for the BSDs, as on a Mac: the menus, films from Local Files and the media servers, YouTube, the Arcade module with the system's MAME package and FinalBurn Neo in the system's RetroArch package (with RetroAchievements and online play), High Scores, Transparent Background with the system's libmpv, and the NFC Reader (a PN532 on a USB serial port, `cuaU*`, or a PC/SC reader with `pcsc-lite` installed). What is the Pi's or a Linux desktop's is left out, as on macOS: Display Output, Audio Output's cards (the default device plays), Bluetooth and Wi-Fi (the system's own tools), the JAMMA helper and the updater's install (it names the newer release's package and the command that installs it). Netflix and Prime Video are not there either: no browser on the BSDs has Widevine.

Each release carries a package of each system's, `OSD-OS-<tag>-freebsd-amd64.pkg` and `OSD-OS-<tag>-openbsd-amd64.tgz` (installing them: [INSTALL.md → On FreeBSD](INSTALL.md#on-freebsd-amd64), [On OpenBSD](INSTALL.md#on-openbsd-amd64)), with FinalBurn Neo's libretro core in it: libretro's build server builds none for either system, OpenBSD's packages have none and FreeBSD's port is years behind, so the core is built from libretro's source ([Packages](#packages) below). TAD reComp's libretro core is built from its source beside it, as on every system ([TAD reComp's core](#tad-recomps-core)). It also brings the game programs of CPS-2 Recomp, Neogecomp, Spelunkomp and SF3comp, built from their source with no game code, since none of the four projects publishes a release for either system ([CPS-2 Recomp without game code](#cps-2-recomp-without-game-code), [Neogecomp, Spelunkomp and SF3comp without game code](#neogecomp-spelunkomp-and-sf3comp-without-game-code) below). Nothing of it has been tried on a BSD machine yet beyond the virtual machines: the **FreeBSD build** and **OpenBSD build** workflows ([freebsd.yml](.github/workflows/freebsd.yml), [openbsd.yml](.github/workflows/openbsd.yml)) build it in a FreeBSD 15.1 or an OpenBSD 8.0 virtual machine on every pull request that touches the sources, the tests or the packaging scripts, run the tests there with the systems' Qt 6.11, build FinalBurn Neo's core and OSD/OS's own for CV1000 games on the local network ([FinalBurn Neo's cores](#finalburn-neos-cores)), TAD reComp's core and CPS-2 Recomp's programs (the other recomp engines' in a job each of their own), make the package, install it in the same machine as a user installs it, load the cores and start the recomp engines' programs and the app from it, remove it again, and upload the package as `osdos-freebsd-amd64` or `osdos-openbsd-amd64`.

### Prerequisites (one-time)

FreeBSD, as root (OpenSSL is the base system's):

```sh
pkg install cmake-core ninja pkgconf qt6-base qt6-declarative qt6-svg qt6-shadertools sdl2 minizip mpv
```

OpenBSD, as root (pkg-config and LibreSSL are the base system's):

```sh
pkg_add cmake ninja qt6-qtbase qt6-qtdeclarative qt6-qtsvg qt6-qtshadertools sdl2 minizip mpv
```

- **mpv** plays every video, and its libmpv is Transparent Background's: CMake finds the headers through pkg-config, and the app opens the library from `/usr/local/lib` at run time.
- Optional: `pcsc-lite` for PC/SC NFC readers (CMake finds it through pkg-config), the system's `mame` and `retroarch` packages for the Arcade module, `yt-dlp` (and Deno, where the system has a package) for YouTube, and Qt Quick 3D for the Arcade screen's Orb look (`qt6-quick3d` on FreeBSD, `qt6-qtquick3d` on OpenBSD; at run time only, the package doesn't bring it).
- For FinalBurn Neo's cores and the package ([Packages](#packages)): `gmake` and `bash`, and on FreeBSD `perl5` for FinalBurn Neo's makefile (OpenBSD's base system has Perl, and both have `patch`). TAD reComp's core builds with the CMake and Ninja above and the system's compiler.
- For CPS-2 Recomp's programs ([CPS-2 Recomp without game code](#cps-2-recomp-without-game-code)): `sdl3`, Python 3 (`python3` on FreeBSD, `python%3` on OpenBSD) and `curl`, which the programs ask CPS-2 Recomp's online service with and the package then depends on; `ccache`, if it is there, shares what every game's program compiles alike. Neogecomp's, Spelunkomp's and SF3comp's ([Neogecomp, Spelunkomp and SF3comp without game code](#neogecomp-spelunkomp-and-sf3comp-without-game-code)) need `sdl3` and, if it is there, `ccache`, and SF3comp's Python 3 too.
- For the regression tests: `bash`, Lua 5.4 (`lua54` on FreeBSD, `lua%5.4` on OpenBSD) and, on FreeBSD, the `dejavu` fonts the view tests draw their text with.

### Build

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/usr/local \
  -DCMAKE_INSTALL_PREFIX="$PWD/install"
cmake --build build --parallel
cmake --install build
```

### Run

```sh
install/bin/osdos
```

or, from the source tree, `APP_ROOT=$(pwd) ./build/osdos`. The install is laid out as on Linux, `bin/` and `share/osdos/`, which the app finds from its own folder. The regression tests build and run as on Linux ([tests/README.md](tests/README.md)):

```sh
cmake -S tests -B build-tests -G Ninja -DCMAKE_PREFIX_PATH=/usr/local
cmake --build build-tests --parallel
QT_QPA_PLATFORM=offscreen ctest --test-dir build-tests --output-on-failure
```

### Packages

A release's packages are made as the workflows make them, in two scripts that run on either system:

- [scripts/build-fbneo.sh](scripts/build-fbneo.sh) and [scripts/build-fbneo-lan.sh](scripts/build-fbneo-lan.sh), called by [scripts/build-fbneo-cores.sh](scripts/build-fbneo-cores.sh), build FinalBurn Neo's two cores from the commit [scripts/engines.env](scripts/engines.env) names, as on every system ([FinalBurn Neo's cores](#finalburn-neos-cores)), into `lib/osdos/` and `share/osdos/fbneo/` under the prefix, apart from any core of the system's. On the BSDs it is the makefile's own Unix build with the system's compiler, without `-no-undefined`, which OpenBSD can't link a library with, and with `GBAPPU_WORKER_DISABLE`, a switch of FinalBurn Neo's own that draws the Game Boy Advance's picture without a thread of its own: that thread is named with macOS's `pthread_setname_np` on every BSD, which compiles on neither FreeBSD nor OpenBSD, and no arcade game uses it. On OpenBSD a header of the build's own also goes before every source file (`-include`), which undefines the `swap16`, `swap32` and `swap64` macros its `<sys/endian.h>` defines: they take FinalBurn Neo's own names of those words for calls, so its recompiler's `swap32` member doesn't compile.
- [scripts/build-tadrecomp.sh](scripts/build-tadrecomp.sh) builds TAD reComp's libretro core from the commit the same file names, as on every system ([TAD reComp's core](#tad-recomps-core)), into `lib/osdos/` and its licence into `share/osdos/tadrecomp/license.txt` under the prefix.
- [scripts/build-cps2recomp.sh](scripts/build-cps2recomp.sh) builds CPS-2 Recomp's game programs from its source with no game code, with [scripts/cps2recomp-bsd.patch](scripts/cps2recomp-bsd.patch), into `lib/osdos/cps2recomp/` and their licences into `share/osdos/cps2recomp/` under the prefix ([CPS-2 Recomp without game code](#cps-2-recomp-without-game-code)).
- [scripts/build-recomp-bsd.sh](scripts/build-recomp-bsd.sh) builds Neogecomp's, Spelunkomp's and SF3comp's game programs from their source with no game code, each with its patch ([scripts/neogecomp-bsd.patch](scripts/neogecomp-bsd.patch), [scripts/spelunkomp-bsd.patch](scripts/spelunkomp-bsd.patch), [scripts/sf3comp-bsd.patch](scripts/sf3comp-bsd.patch)), into `lib/osdos/<id>/` and their licences into `share/osdos/<id>/` under the prefix ([Neogecomp, Spelunkomp and SF3comp without game code](#neogecomp-spelunkomp-and-sf3comp-without-game-code)).
- [scripts/bsd-package.sh](scripts/bsd-package.sh) makes the package from an install staged as it lies under `/usr/local`, with `pkg create` on FreeBSD or `pkg_create` on OpenBSD, in the folder it is given, named as the release names it: `OSD-OS-<tag>-freebsd-amd64.pkg`, or `OSD-OS-<number>-openbsd-amd64.tgz` with the tag's number alone (`OSD-OS-0.0.24-openbsd-amd64.tgz`), as OpenBSD's `pkg_add` takes a package's name from its file's and refuses one whose name inside differs. The packages it depends on are those the program's libraries come from, and the recomp engines' programs' where it brings them (`sdl3`), at the versions it was built with, and mpv and Qt's SVG module, which it uses without linking them, and with the recomp engines' programs `curl`. OpenBSD's packages are packed with gzip, which can't see that those programs, over 300 of some 6 MB each, are nearly the same: they go in the package as one zstd archive, `lib/osdos/recomp.tar.zst`, which `pkg_add` unpacks into `lib/osdos/<id>/` as it installs the package (`zstd`, a package Qt needs, is among its dependencies) and `pkg_delete` takes away with it. That makes the package a quarter of the size; what it takes once installed is the same, but for the archive itself.

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/usr/local \
  -DCMAKE_INSTALL_PREFIX=/usr/local -DAPP_VERSION=v0.0.24
cmake --build build --parallel
DESTDIR="$PWD/stage" cmake --install build
. scripts/engines.env
fetch -o fbneo-src.tar.gz "https://github.com/libretro/FBNeo/archive/${FBNEO_COMMIT}.tar.gz"   # ftp on OpenBSD
bash scripts/build-fbneo-cores.sh build stage/usr/local/lib/osdos stage/usr/local/share/osdos/fbneo/fbneo-arcade.dat \
  stage/usr/local/share/osdos/fbneo/license.txt
bash scripts/build-tadrecomp.sh download   # curl: on the machine, or on another and copied over
bash scripts/build-tadrecomp.sh build stage/usr/local/lib/osdos stage/usr/local/share/osdos/tadrecomp/license.txt
bash scripts/build-cps2recomp.sh download   # git and curl: on the machine, or on another and copied over
bash scripts/build-cps2recomp.sh build stage/usr/local/lib/osdos/cps2recomp stage/usr/local/share/osdos/cps2recomp
for id in $(bash scripts/build-recomp-bsd.sh list); do   # neogecomp spelunkomp sf3comp
  bash scripts/build-recomp-bsd.sh "$id" download   # git and curl, as above
  bash scripts/build-recomp-bsd.sh "$id" build "stage/usr/local/lib/osdos/$id" "stage/usr/local/share/osdos/$id"
done
bash scripts/bsd-package.sh stage v0.0.24 .
```

The version is the release's tag; anything else (`dev`) makes a package of version 0.0.0. On FreeBSD the package is called `osdos` (`pkg info osdos`), on OpenBSD `OSD-OS` (`pkg_info OSD-OS`). The app finds the cores, the list and the licence beside its own files (`libretro::packagedCore()` and `lanCorePath()` in [src/modules/arcade/Libretro.cpp](src/modules/arcade/Libretro.cpp)), so the same layout works from an install under any prefix.

The FreeBSD and OpenBSD workflows run all of this in their machine as [scripts/bsd-ci.sh](scripts/bsd-ci.sh), but for Neogecomp's, Spelunkomp's and SF3comp's programs, which a job each of their own builds ([Neogecomp, Spelunkomp and SF3comp without game code](#neogecomp-spelunkomp-and-sf3comp-without-game-code)), with the regression tests between the build and the cores, and then install the package as a user does, load the cores and start the app from it, and remove it again. The cores are loaded with `osdos --core-info`: TAD reComp's must name itself `TAD reComp`, its version ending in the pinned commit's first seven digits.

### CPS-2 Recomp without game code

CPS-2 Recomp ([github.com/tmcleroy/cps2recomp](https://github.com/tmcleroy/cps2recomp), GPL-3.0) publishes no build for FreeBSD or OpenBSD, and the programs its releases carry hold each game's code translated to C++, which OSD/OS never builds or ships. Its source also has a build with no game code, the one its own CI makes (`NO_GAME_CODE=1` in its `tools/release/lib.sh`): each game's program then plays the player's own ROM set in the port's 68000 and Z80 interpreters, and holds nothing of any game. The BSD packages bring that build, made by [scripts/build-cps2recomp.sh](scripts/build-cps2recomp.sh):

- **One program per game**, `lib/osdos/cps2recomp/<game>` under the prefix (`/usr/local/lib/osdos/cps2recomp/sfa2` for Street Fighter Alpha 2 from the package), for each game in the tag's `games/` (104 at 2.9.0, of which the Arcade plays 103: Vampire Savior's `vsav_definitive` reads two sets at once, which `scripts/make-recomp-sets.py` leaves out). Without the launcher, as OSD/OS starts each game's program itself, and without librashader (Rust) or the shader presets: a shader chosen on the program's Display page leaves the picture as it is, and the program says so in its log (`shader: no librashader.so beside the game ...; the picture is drawn without it`).
- **Pinned**: the tag is `CPS2RECOMP_VERSION` in [scripts/engines.env](scripts/engines.env) and its commit `CPS2RECOMP_COMMIT`; `download` fetches the tag with git and refuses it if it is another commit, and fetches the three libraries built into every program, each from the address and with the SHA-256 the source's CMake pins: FAAC 2.2 for the video recording's sound (`CMakeLists.txt`), libarchive for the `.rar` readers (`recomp-common/archive.cmake`), kept as a gzip'd tar too, as OpenBSD's `tar` reads no xz, and stb for the readers of the player's own pictures (`recomp-common/own_pictures.cmake`). `build` gives CMake their unpacked source (`FETCHCONTENT_SOURCE_DIR_FAAC`, `_LIBARCHIVE` and `_STB`), so the virtual machine's build downloads nothing.
- **In one folder**: the games are configured and built together (`GAMES`), as CPS-2 Recomp's own releases are, so what they share is compiled once and not once a game. A folder a game took 200 minutes for the 104 games on OpenBSD, nearly half of it in configuring.
- **Checked**: the configure must say each game has no translated code, each program must carry the words that build gives it (`cps2recomp: built with no translated code`), and each is started with no display and must list its features (`--list-features`), as CPS-2 Recomp's CI starts the programs it builds. Which ones it lists is not looked at, as no one of them is every game's: a home cartridge's game, Street Fighter Zero for the CPS Changer (`sfzch`), has no free play.
- **Licences**: `share/osdos/cps2recomp/` holds CPS-2 Recomp's licence (`LICENSE.txt`), its `THIRD_PARTY_NOTICES.md`, the licences its releases carry for the code built in from others (`licenses/`: FAAC's LGPL-2.1, libarchive's BSD-2-Clause, stb's MIT, the video encoders' and sound decoders' statements, and the SIL Open Font License of the fonts whose letters the programs draw), the patch, and `SOURCE.txt`, which names the tag, the commit, the libraries' archives and the patch.

It is a modified CPS-2 Recomp: before the build the script applies [scripts/cps2recomp-bsd.patch](scripts/cps2recomp-bsd.patch) (`patch --fuzz=0`, a dry run first; the build stops if it does not apply), whose header gives each change and why:

1. **Threads**: every game's program links CMake's `Threads::Threads`. FreeBSD's compiler links no thread library to a C++ program unless asked, and the link stopped at `pthread_create`. And `recomp-common` comes first among each program's header folders: the ROM sets' reader's `archive.h` was looked for there after the libraries' folders, and FreeBSD's and OpenBSD's `/usr/local/include` (SDL3's) has libarchive's `archive.h`, which the program took in its place and did not build.
2. **Byte order**: minih264's H.264 encoder, which the video recording uses, read the byte order from `__BYTE_ORDER` and `__BIG_ENDIAN`, which neither system's headers define (they have `_BYTE_ORDER` and `_BIG_ENDIAN`), so it took an amd64 machine for a big-endian one and would have written a byte-swapped stream; the two are defined from the systems' own.
3. **Online play's socket on OpenBSD**: OpenBSD has no IPv4-mapped addresses and refuses an IPv6 socket that is IPv4 too, which the program kept as an IPv6-only socket that reached no IPv4 relay, STUN server or player; the refusal now takes the IPv4 socket the program already falls back to.
4. **Addresses on that IPv4 socket**: a sender's address is given in the IPv4-mapped form the program resolves every address to, so that its packets are not dropped as coming from someone else. Its own netplay check (`tools/check_netplay.cpp`) passes before and after the patch on Linux.
5. **A name on OpenBSD**: Warriors of Fate's lambda that swaps two words of RAM (`games/wof/src/four_bosses.cpp`) is named `swap_ram32` instead of `swap32`, which OpenBSD's `<sys/endian.h>` defines as a function-like macro: it took the lambda's calls for its own and the file did not compile.

All five are to be offered to CPS-2 Recomp, with the other changes OSD/OS would rather see made there: [docs/TODO-cps2recomp-upstream.md](docs/TODO-cps2recomp-upstream.md).

None of it changes the version the programs say, their online protocol or what two programs send each other. Linux builds with the patch as without it: on Linux x86_64 with 4 cores, ccache and SDL 3.4.16, the 34 programs build in about 14 minutes (the first in a little over a minute, the rest sharing what ccache keeps), about 140 MB in all once stripped (up to 4.5 MB each), each needing SDL 3, zlib and the C and C++ libraries. CPS-2 Recomp's programs also ask its online service with `curl`, which the package depends on. A build anywhere else, with SDL 3 where CMake finds it:

```sh
bash scripts/build-cps2recomp.sh download
CMAKE_PREFIX_PATH=/path/to/sdl3 bash scripts/build-cps2recomp.sh build out/lib/osdos/cps2recomp out/share/osdos/cps2recomp
```

The workflows keep the programs between runs for the same version, commit, script and patch. CPS-2 Recomp rises with the scheduled raise (**Engines** in [GitHub Actions](#github-actions)), which sets `CPS2RECOMP_VERSION`, its archives' hashes, its list of sets and `CPS2RECOMP_COMMIT` together and says in its pull request that the patch has to be made again. By hand, or on that pull request's branch:

1. `CPS2RECOMP_COMMIT` is the new tag's commit: `git ls-remote https://github.com/tmcleroy/cps2recomp.git 'refs/tags/v<version>^{}'` (the line ending in `^{}` is the commit; a tag without one is the commit itself).
2. Make the patch again: unpack the new tag twice (`a/` and `b/`), make the changes in `b/` (each hunk that still applies as it was is taken as it is), `diff -ru a b`, and put the header back on with its version, commit and date. Check it with `patch -p1 --fuzz=0 --dry-run` in a fresh copy of the tag.
3. Build on Linux as above, and let the FreeBSD and OpenBSD workflows build, install and start the programs; a new game in `games/` is built with the rest.

Nothing of it has been tried on a BSD machine yet beyond the workflows' virtual machines, which start the programs with no display: a game played on a desktop, the video recording, and online play between this build's interpreters and the releases' translated programs are still to be tried.

### Neogecomp, Spelunkomp and SF3comp without game code

Neogecomp ([github.com/tmcleroy/neogecomp](https://github.com/tmcleroy/neogecomp)), Spelunkomp ([github.com/tmcleroy/spelunkomp](https://github.com/tmcleroy/spelunkomp)) and SF3comp ([github.com/tmcleroy/sf3comp](https://github.com/tmcleroy/sf3comp)), all GPL-3.0, by CPS-2 Recomp's author and on the same kit (SF3comp's in its `cps3recomp/` folder), publish no build for FreeBSD or OpenBSD either, and their releases' programs hold each game's code translated to C++. Their source has the same build with no game code (`NO_GAME_CODE=1` in their `tools/release/lib.sh`): each game's program plays the player's own ROM set on the project's interpreters and holds nothing of any game. The BSD packages bring that build, made by [scripts/build-recomp-bsd.sh](scripts/build-recomp-bsd.sh), the script for the kit's engines whose source builds a game's program with CMake alone (CPS-2 Recomp's writes a header for each game first, and keeps its own script):

- **One program per game**, `lib/osdos/<id>/<game>` under the prefix, for each game in the tag's `games/` (180 of Neogecomp's at 1.2.0, 74 of Spelunkomp's at 0.16.1-beta.1, 8 of SF3comp's at 1.0.0), without the launcher, librashader or the shader presets, as CPS-2 Recomp's.
- **Pinned**: the tag is `<PREFIX>_VERSION` in [scripts/engines.env](scripts/engines.env) and its commit `<PREFIX>_COMMIT`; `download` fetches the tag with git and refuses it if it is another commit, and the archives the programs compile in from the addresses and with the SHA-256 the source pins: libarchive's (`recomp-common/archive.cmake`) for all three, FAAC's (`CMakeLists.txt`) for Neogecomp and SF3comp, whose programs record video (Spelunkomp's don't), stb's (`recomp-common/own_pictures.cmake`) for Neogecomp and Spelunkomp, whose programs show the player's own pictures beside the game and draw the text over it in letters of their own, and libchdr's, libogg's and libvorbis's (`port/libchdr.cmake`, `port/vorbis.cmake`) for Neogecomp, whose programs make a soundtrack of the player's own CD, into `<id>-src.tar.gz`, `<id>-libarchive.tar.gz`, `<id>-faac.tar.gz` and so on. `build` gives CMake their unpacked source, and Neogecomp and Spelunkomp an empty folder of translations (`WORK_DIR`); SF3comp keeps its translations in the source's `work/`, which the tag has none of. SF3comp's configure also sets up its launcher, whose Dear ImGui and Inter it downloads itself, at the addresses and SHA-256 its source pins: the first game's configure does, the others' take them from its build, and nothing of them is in the programs. Its build writes each game's settings with Python 3.
- **Built together**: Neogecomp's and Spelunkomp's games are all built in one folder (`GAMES`, `GAMES_OUT`), as the projects build their releases, so what every game shares is compiled once; SF3comp's source builds a game per folder, and ccache shares what they compile alike.
- **Checked**: the source must have no `work/` folder; for each game the configure must say it found no translated code (`<game>: interpreted build: no translated code`, SF3comp's `sf3comp: <game>: no translated code of its own`) and nothing of a stage game's; Neogecomp's and Spelunkomp's programs must carry those words (`port/build_note.h`; SF3comp's have none); and each program is started with no display and lists its features (`--list-features`), as the projects' CI starts the programs it builds.
- **Licences**: `share/osdos/<id>/` holds the project's licence (`LICENSE.txt`), its `THIRD_PARTY_NOTICES.md`, the licences of the code built in from others (`licenses/`: libarchive's BSD-2-Clause, and where they are built in FAAC's LGPL-2.1, libchdr's, libogg's and libvorbis's BSD-3-Clause and stb's MIT, the video encoders' and sound decoders' statements, the MIT licence of Neogecomp's tables of the sets' files and the SIL Open Font License of the fonts whose letters they draw: Galmuri for their in-game menus' Korean, Inter and Jersey 10 for the text over Neogecomp's and Spelunkomp's games, and Anybody for Spelunkomp's), the patch, and `SOURCE.txt`, which names the tag, the commit and the patch.

Each is a modified build: before it the script applies the engine's patch the same way, whose header gives each change. They are CPS-2 Recomp's, the three sources having the same code there: the programs link `Threads::Threads`, online play's socket and its senders' addresses work on OpenBSD, and for Neogecomp and SF3comp, minih264 reads the systems' own byte order (1 to 4 above). Spelunkomp's and SF3comp's patches also give an IPv4 address its length (`sin6_len`) as the BSDs' addresses have it, which CPS-2 Recomp's and Neogecomp's source does already, so that the addresses online play resolves compare equal to those it receives. Spelunkomp's has one more part, for a release that built the programs of only some games and kept the version before's of the others (0.16.1-beta.1, whose own are Toaplan 2's games): the version each game's program says when two players meet is the one the release's program of that game says, and all of them go by the version before's online, which the patch writes on `VERSION`'s second line. The script gives it to the configure (`ONLINE_VERSION`) and names it in `SOURCE.txt`, where the app reads it. The part applies to that version alone, so a raise stops at it until it is looked at again. None of the three includes its archive reader's header where OpenBSD's libarchive could stand in for it, or has a name that OpenBSD's headers define, so none needs the other two. The patched files are checked on Linux by applying the patch to the tag; the workflows' virtual machines build the programs.

The workflows build each such engine's programs in a job of their own (**Recomp programs**, one for each id `scripts/build-recomp-bsd.sh list` prints), in a virtual machine of their own, since the package's job takes most of its time limit already. They keep them between runs for the same version, commit, release, script and patch, and hand them to the package's job as the artifact `recomp-<id>-freebsd` or `recomp-<id>-openbsd` (`recomp-<id>.tar.gz`, an archive that keeps the programs' modes), which [scripts/bsd-ci.sh](scripts/bsd-ci.sh) puts in the package and starts from it. A build anywhere else, with SDL 3 where CMake finds it:

```sh
bash scripts/build-recomp-bsd.sh spelunkomp download
CMAKE_PREFIX_PATH=/path/to/sdl3 bash scripts/build-recomp-bsd.sh spelunkomp build out/lib/osdos/spelunkomp out/share/osdos/spelunkomp
```

The three rise with the scheduled raise as CPS-2 Recomp does, `<PREFIX>_COMMIT` with each, and a patch is made again the same way. Another engine of the kit joins with a branch of its own in the script (its name, its prefix in `scripts/engines.env`, the folder of its kit, whether it records video, what its configure and its programs say of a build with no translated code, its target, whether it takes `WORK_DIR`, and what its configure downloads for its launcher), a `scripts/<id>-bsd.patch`, a `<PREFIX>_COMMIT` in `scripts/engines.env`, its folder in `scripts/bsd-package.sh`'s list, and its row's reason in the Arcade's manifest. The app needs nothing new: it finds the programs in `lib/osdos/<id>/` and their notes in `share/osdos/<id>/` by the engine's id.

#### SF3comp in the Linux arm64 package

SF3comp's releases have no Linux arm64 archive (`SF3COMP_LINUX_ARM64_SHA256` is empty), so the Linux arm64 package (the tarball, and so the OSD/OS image) brings its game programs itself, built by the same script with `RECOMP_FOR=linux-arm64`, as SF3comp's own CI builds them there (its `tools/release/linux.sh` with `NO_GAME_CODE=1`): the tag unchanged, no patch, and SDL 3 linked in. `download` then also fetches SDL's release archive of `RECOMP_SDL_VERSION`, held to `RECOMP_SDL_SHA256`; `build` makes a static SDL 3 of it with the features its configure finds, links every game's program to it and to the compiler's C++ and support libraries statically, as a release's programs are linked, and adds SDL's licence (`licenses/SDL3.txt`) in place of the patch. With SDL's dynamic API in them, the programs take OSD/OS's own SDL 3 on a console as a release's do ([SDL 3 for CPS-2 Recomp's games](#sdl-3-for-cps-2-recomps-games)). `RECOMP_FOR=linux-arm64 scripts/build-recomp-bsd.sh list` names every engine whose release has no Linux arm64 archive, and the OS image workflow's arm64 job builds each of them into `lib/osdos/<id>` and `share/osdos/<id>` under the install's prefix, kept between runs for the same versions, commits, SDL, script and runner image. The image's `08-arcade` stage starts each program with `--list-features` on the image's libraries. The programs run the games on the project's interpreters, which SF3comp puts at about a twentieth of a release's speed.

```sh
# On Debian or Ubuntu arm64, with SDL's development packages (.github/actions/sdl3), zlib, Ninja and Python 3:
RECOMP_FOR=linux-arm64 bash scripts/build-recomp-bsd.sh sf3comp download
RECOMP_FOR=linux-arm64 bash scripts/build-recomp-bsd.sh sf3comp build out/lib/osdos/sf3comp out/share/osdos/sf3comp
```

### Configuration

```
~/.local/share/OSD-OS/
  config.json       ← app and module settings
  lists.json        ← the modules' favorites and recently watched
  input.cfg         ← optional gamepad mapping overrides
```

## FinalBurn Neo's cores

Every package brings FinalBurn Neo's cores, built by OSD/OS from the one commit [scripts/engines.env](scripts/engines.env) names, so that every machine of a release plays the same cores and machines play together on the local network and online. The same file names the RetroArch and MAME versions every machine plays with, the OSD/OS image's (Debian trixie's), which the app downloads on Windows: the lowest every distribution can have. They rise together when that floor rises: [.github/workflows/engines.yml](.github/workflows/engines.yml) checks Debian's versions and FinalBurn Neo's newest commit every week and opens a pull request that raises the file ([ARCHITECTURE.md → Arcade](ARCHITECTURE.md#arcade-mame-and-finalburn-neo)).

- **The whole core**, `fbneo_libretro`, with FinalBurn Neo's list of arcade games (`fbneo-arcade.dat`), built by [scripts/build-fbneo.sh](scripts/build-fbneo.sh). Nothing of FinalBurn Neo's code is changed, and the core reports the version libretro's own build of the same commit reports.
- **The LAN core**, `osdos_lan_libretro`, for every game on the local network, built by [scripts/build-fbneo-lan.sh](scripts/build-fbneo-lan.sh): the whole core with [scripts/fbneo-lan.patch](scripts/fbneo-lan.patch), which names it `OSD-OS LAN Core` (RetroArch lets no machine with another core join) and seats the game's players in the order they first press COIN or START, the host's player 1 first, whichever machine and port they are on, so that every controller of every machine can take a port of netplay's and one no one plays holds no player; the seats go in the core's states, so every machine seats alike. For the games of Cave's CV1000 board (Akai Katana, Mushihime-sama, DoDonPachi DaiFukkatsu...) it also leaves the board's 128 MiB of video memory out of the states RetroArch's netplay keeps a ring of, too many of them for a Raspberry Pi's memory with the whole core, and has the game wait from power on until player 2 presses something, so that it starts on every machine at the same frame. Online play keeps the whole core, as every RetroArch in the lobby has it.

Both build with `make` (GNU make), a C and C++ compiler, `perl` and `patch`, each system's settings in [scripts/fbneo-make.sh](scripts/fbneo-make.sh), which both scripts source. On every system the compilers are told not to fuse a multiplication and an addition into one instruction (`-ffp-contract=off`, in `FBNEO_DEFINES` from the environment): GCC does by default on aarch64 and not on x86-64, so a game whose state holds a float could compute it differently on a Raspberry Pi than on a PC and fall out of step in a network game between them. No CPU flags are added, so every machine of a release plays the same cores; on Windows in MSYS2's UCRT64 shell (`pacman -S mingw-w64-ucrt-x86_64-gcc make perl patch`), MinGW-w64 on Windows' Universal C Runtime, which every Windows 10 and later has, where the DLLs are linked statically, so that they need no DLL of MinGW's beside them. [scripts/build-fbneo-cores.sh](scripts/build-fbneo-cores.sh) downloads the commit's source and builds each from a copy of its own of it, since the LAN core's patch goes in its copy:

```sh
bash scripts/build-fbneo-cores.sh download
bash scripts/build-fbneo-cores.sh build out out/fbneo-arcade.dat out/fbneo-license.txt
```

`out/` then has `fbneo_libretro.so` and `osdos_lan_libretro.so` (`.dylib` on a Mac, `.dll` on Windows), the list of games, and FinalBurn Neo's licence, which goes with every copy. A package has them where the app looks beside its own files (`libretro::packagedCore()`, `packagedDat()`, `lanCorePath()`): the Mac's bundle in `Contents/Frameworks`, signed with the app, with the list and the licence in `Contents/Resources` (`fbneo-arcade.dat`, `fbneo-license.txt`); the Windows folder beside `osdos.exe`, with `fbneo-arcade.dat` and `fbneo-license.txt`; the Linux tarball, the AppImage and the BSDs' packages in `lib/osdos/` under their prefix (`/opt/osdos/lib/osdos/` on the OSD/OS image), with `share/osdos/fbneo/fbneo-arcade.dat` and `license.txt`. A build of the app from source without them finds a core in the data folder (each system's **Configuration** above), as Settings → Arcade → FinalBurn Neo downloads it: `arcade/retroarch/cores/`. In the workflows the [fbneo-cores](.github/actions/fbneo-cores/action.yml) action builds both on the runner (`scripts/build-appimage.sh` takes them as `FBNEO_PREFIX`), keeps them in the cache for the same commit, patch and scripts, loads each once to see that it names itself as RetroArch matches the machines' cores, and puts them in place; the BSDs' workflows build them in their machines and load them from the installed package with `osdos --core-info`. Both machines of a LAN game of a CV1000 game play on the LAN core: an OSD/OS without it says so rather than playing the game on another.

## TAD reComp's core

Every package also brings TAD reComp's libretro core, `tadrecomp_libretro`. [TAD reComp](https://github.com/mehmetraif/TAD-Corporation-Games-reComp) (GPL-3.0-or-later) plays TAD Corporation's arcade boards (Blood Bros., Cabal, Toki and Exzisus) in native C++ from the user's own dumps: its source holds no game's code, ROM data or graphics, and none comes with the core. RetroArch plays the games with it, on one machine and over the network. [scripts/build-tadrecomp.sh](scripts/build-tadrecomp.sh) builds it from the one commit [scripts/engines.env](scripts/engines.env) names (`TADRECOMP_COMMIT`), so that every machine of a release plays the same core:

- **The core alone**, with CMake (Ninja where there is one) and the system's C++ compiler: the target `tadrecomp_libretro`, without TAD reComp's SDL 3 frontend, its editor or its tests (`-DTADRECOMP_FRONTEND=OFF -DTADRECOMP_EDITOR=OFF -DTADRECOMP_TESTS=OFF`), so the build downloads nothing, and without code generated from anyone's dumps (`TADRECOMP_RECOMP_DIR` empty). It takes well under a minute.
- **The commit in its version.** Nothing of TAD reComp's source is changed. The core names itself `TAD reComp`, and its version is the project's with the commit's first seven digits after it, `0.0.2 (788e529)`: CMake includes a file of the build's own right after the project's `project()` call (`CMAKE_PROJECT_TADreComp_INCLUDE`), which adds the commit to `PROJECT_VERSION`. RetroArch's netplay matches machines by their core's name and version, so builds of two commits must not pass for one another, the reason FinalBurn Neo's version carries its commit. The build stops if the core doesn't carry that version.
- **The same on every machine**: compiled with `-ffp-contract=off` from the environment (`CFLAGS`, `CXXFLAGS`), as FinalBurn Neo's cores are, so that no compiler fuses a multiplication and an addition (GCC does by default on aarch64, not on x86-64), and with no CPU flags.
- **Each system's file**: `tadrecomp_libretro.so` on Linux and the BSDs; `.dylib` on a Mac, for macOS 11 and later (`MACOSX_DEPLOYMENT_TARGET`); `.dll` on Windows, built in MSYS2's UCRT64 shell (`pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja`), MinGW-w64 on Windows' Universal C Runtime, which TAD reComp's CMake links statically (`-static -static-libgcc -static-libstdc++`), so that it needs no DLL of MinGW's beside it. Each is stripped (`strip -x` on a Mac, which keeps the symbols RetroArch loads it by).

```sh
bash scripts/build-tadrecomp.sh download
bash scripts/build-tadrecomp.sh build out out/tadrecomp-license.txt
```

`download` fetches GitHub's archive of the commit into `tadrecomp-src.tar.gz` in the current folder; `build` unpacks it, builds the core in `tadrecomp-build/`, and leaves `out/tadrecomp_libretro.so` (`.dylib`, `.dll`) and TAD reComp's licence, its repository's `LICENSE` (the GNU GPL version 3), which goes with every copy; ymfm, built into the core under the BSD 3-Clause License, has its licence in [assets/licenses/ymfm.txt](assets/licenses/ymfm.txt), which every package carries with the app. `download` and `build` are apart because a BSD's virtual machine builds the core from the archive its host downloaded, and Windows builds it in MSYS2's shell. A package has them where FinalBurn Neo's cores are: the Mac's bundle in `Contents/Frameworks`, signed with the app, with the licence in `Contents/Resources/tadrecomp-license.txt`; the Windows folder beside `osdos.exe`, with `tadrecomp-license.txt`; the Linux tarball, the AppImage and the BSDs' packages in `lib/osdos/` under their prefix (`/opt/osdos/lib/osdos/` on the OSD/OS image), with `share/osdos/tadrecomp/license.txt`. In the workflows the [tadrecomp-core](.github/actions/tadrecomp-core/action.yml) action builds it on the runner (`scripts/build-appimage.sh` takes it as `TADRECOMP_PREFIX`), keeps it in the cache for the same `scripts/engines.env` and script, loads it once to see that it names itself `TAD reComp` with the pinned commit in its version, and puts it in place; on Windows it installs MSYS2 in a folder of its own, beside the one the fbneo-cores action may have installed in the same job. The BSDs' workflows build it in their machines and load it from the installed package with `osdos --core-info`, and the OSD/OS image's build loads it in the image the same way (`os/stage-osdos/01-app`, with `08-arcade` requiring the core and its licence). `TADRECOMP_COMMIT` is the commit of the release whose programs `TADRECOMP_VERSION` pins (TAD reComp Programs, which Settings → Arcade downloads on every system), so the scheduled raise (**Engines** in [GitHub Actions](#github-actions)) moves the two together, the core's version following the release's, and starts the **TAD reComp core** workflow ([tadrecomp.yml](.github/workflows/tadrecomp.yml)) on its branch, which builds the new commit on every system's runner.

## RetroArch with TLS

The Linux arm64 package (the tarball, and so the OSD/OS image) brings a RetroArch of its own beside FinalBurn Neo's cores: `lib/osdos/retroarch` under its prefix (`/opt/osdos/lib/osdos/retroarch` on the image), with its licences in `share/osdos/retroarch/licenses.txt`. Debian's package of the version `scripts/engines.env` pins is built without TLS, so with it RetroAchievements' password and token cross the network over plain HTTP. [scripts/build-retroarch.sh](scripts/build-retroarch.sh) builds the same version from libretro's source at the commit the file names (`RETROARCH_COMMIT`, the version's tag), so machines play together as before:

- **It is a modified RetroArch 1.20.0.** Before the build the script applies [scripts/retroarch-fixes.patch](scripts/retroarch-fixes.patch), whose header lists each change and where it comes from: fixes from RetroArch's later commits (a client number a netplay host sends is checked before use, CVE-2025-9136 in `filestream_vscanf`, a NULL dereference when a frame's input is replayed) and from BearSSL's (a CBC record whose length is not a whole number of blocks is refused, and the certificate decoders stop at their first error), the network RetroPad that the credits go in through bound to `127.0.0.1` alone, so that no other machine can press its buttons, a game joined with a password sending the one its configuration gives (`netplay_password`), which OSD/OS asks for on its own screen, rather than opening RetroArch's menu dialog for it, and the SDL joypad driver keeping each pad in its own port as pads come and go (1.20.0 put a pad plugged in again into the port of SDL's device index, over another player's pad, and looked up an unplugged one's port by its instance ID, past the end of its ports after some 16 connections). After it the script applies [scripts/retroarch-stats.patch](scripts/retroarch-stats.patch), OSD/OS's own: a setting, `osdos_system_show` (false unless a configuration sets it), with which the frame rate on the screen (`fps_show`) is followed by the processor's load, the temperature and a mark while a Raspberry Pi's firmware reports under-voltage or throttling, read once per frame-rate update on Linux; Settings → Arcade → Show Stats' FPS + System writes it, and a stock RetroArch ignores it. None of it changes the version the program says or the netplay protocol, so it plays with a stock 1.20.0. Both patches are made against that commit (the second with the first applied), and the build stops if either does not apply (`patch --fuzz=0`, a dry run first): when `engines.yml` raises RetroArch, they have to be made again for the new tag.
- **TLS is BearSSL's**, which comes in RetroArch's source. It checks the server's certificate against the system's (`/etc/ssl/certs/ca-certificates.crt`), with its name and its dates, and hangs up on one that fails. RetroArch's other TLS, mbedTLS, which libretro's own builds have, takes whichever certificate comes.
- **The rest is as Debian builds it**, without FFmpeg, the Qt desktop menu, JACK, PipeWire, Video4Linux, libusb, Discord and xdelta patches, and with FLAC, glslang and SPIRV-Cross from RetroArch's own source. The program then needs only libraries that Debian's `retroarch` package brings, under names that are the same on the runner (Ubuntu) and on the image (Debian); the script stops at any other.

```bash
. scripts/engines.env
curl -fsSL "https://github.com/libretro/RetroArch/archive/${RETROARCH_COMMIT}.tar.gz" | tar -xz
bash scripts/build-retroarch.sh "RetroArch-${RETROARCH_COMMIT}" out out/retroarch-licenses.txt
sudo bash tests/retroarch_tls_test.sh "$PWD/out/retroarch"
```

The test starts it on a game against a stand-in for RetroAchievements' site, with certificates made on the spot ([tests/README.md](tests/README.md)). The app plays with the package's RetroArch ahead of the system's (`libretro::packagedProgram()`), after one of the user's own in the data folder's `bin/`: while the system's certificates file is there, which it would end without at its first request, and until it is found not to start (a library missing), when the system's is played with instead. In the workflows the [retroarch](.github/actions/retroarch/action.yml) action builds it on the arm64 runner, tries it, keeps it in the cache for the same commit, script, patch and test, and puts it in place; the image's build starts it once in the image (`os/stage-osdos/08-arcade/00-run.sh`). The AppImage and the other systems play in the system's RetroArch, or on Windows the one OSD/OS downloads, as before.

## SDL 3 for CPS-2 Recomp's games

The Linux arm64 package (the tarball, and so the OSD/OS image) brings SDL 3's library for CPS-2 Recomp's games: `lib/osdos/libSDL3.so.0` under its prefix (`/opt/osdos/lib/osdos/libSDL3.so.0` on the image), with its licences in `share/osdos/sdl3/licenses.txt`. Nothing of the games themselves is built or shipped for this, the Arcade downloads them from their own release, but for SF3comp's, which has none for Linux arm64 ([SF3comp in the Linux arm64 package](#sf3comp-in-the-linux-arm64-package)). Each game's program has SDL linked into it, built without KMS/DRM, so on a console without a desktop it finds no screen to draw on. Its SDL has SDL's dynamic API, though: started with `SDL3_DYNAMIC_API=<a libSDL3.so.0>`, it makes every SDL call through that library instead, and the app starts a game so on a console ([ARCHITECTURE.md](ARCHITECTURE.md#arcade-mame-and-finalburn-neo), `src/util/RecompSdl.h`). [scripts/build-sdl3.sh](scripts/build-sdl3.sh) builds it:

- **From SDL's own release archive** of the version [scripts/engines.env](scripts/engines.env) names (`RECOMP_SDL_VERSION`, `SDL3-<version>.tar.gz` from github.com/libsdl-org/SDL's release), checked against `RECOMP_SDL_SHA256` before anything of it is unpacked, and unchanged. SDL takes a library of its own version or a newer one and refuses an older one ("Couldn't override SDL library. Using a newer SDL build might help.", after which the game plays on its own SDL), so the version is the one the games' release is built with (`SDL_VERSION` in CPS-2 Recomp's `tools/release/lib.sh`, whose `SDL_SHA256` is the same archive's) or a newer one, and rises when theirs does.
- **With KMS/DRM** (libdrm, GBM and EGL), OpenGL ES and Vulkan, whose surface on a console is `VK_KHR_display`'s: SDL_GPU over Vulkan, which the games draw with (Mesa's v3dv on a Pi 4 and 5, `mesa-vulkan-drivers` on the image), and SDL's renderer over OpenGL ES, which they fall back to. Input from evdev through udev, so that pads, keyboards and a remote's keys reach the game with no display server; ALSA and PipeWire for the sound; X11, Wayland and PulseAudio as SDL builds them by default, where their development packages are. CMake is asked for each by name, and the script stops after it when one is missing, or when a library SDL would open is named by anything but its SONAME.
- **Needing only the C library, libdrm and GBM at start**: SDL opens each of the other libraries itself when a driver needs it, so the library loads on any Debian or Ubuntu of the same glibc or newer with libdrm and GBM (Mesa's, on the image). libdrm and GBM are linked in (`SDL_KMSDRM_SHARED=OFF`) so that SDL reaches libdrm through the dynamic linker, where `osdos_keepmode.so`, preloaded into a game whose own mode OSD/OS has set, shows it that mode as the connector's only one; a libdrm SDL opened itself would answer it with the connector's own list, and SDL would set the preferred mode of it at the game's first frame. The script checks the library's SONAME, that it exports `SDL_DYNAPI_entry` (what the games' SDL looks it up by), and, opened by its path as theirs opens it, its version, its revision (`SDL-release-<version>-…`) and its drivers: `kmsdrm` among the video drivers, `vulkan` among SDL_GPU's, `opengles2`, `vulkan` and `gpu` among the renderer's, `alsa` and `pipewire` among the sound's.

```bash
# On Debian or Ubuntu: the development packages .github/actions/sdl3 installs.
bash scripts/build-sdl3.sh sdl3-work out out/sdl3-licenses.txt
```

`sdl3-work/` keeps the archive (a later run takes it from there, checked again), the source, the build and an install staged in it; `out/` gets `libSDL3.so.0`, stripped, and the licences: SDL's zlib License, with HIDAPI's and yuv2rgb's BSD licences, which are built into it (the same as [assets/licenses/SDL3.txt](assets/licenses/SDL3.txt)). In the workflows the [sdl3](.github/actions/sdl3/action.yml) action builds it on the runner, keeps it in the cache for the same version, script and packages, checks it and puts it in place; [sdl3.yml](.github/workflows/sdl3.yml) builds it on the arm64 runner and on x86_64 for a change to any of them, uploads it as the artifact `sdl3-linux-arm64` (and `sdl3-linux-x86_64`), and proves the override with nothing of the games: `tests/recomp_sdl_override_test.sh` builds a program against a static SDL of the same version without KMS/DRM, as the games' release links it, and starts it with `SDL3_DYNAMIC_API` naming the library (the calls go to it: `kmsdrm` among the drivers, the library in the process's memory) and naming an older SDL 3 (Debian trixie's 3.2.10, refused with SDL's message, the program on its own SDL). The image's build loads it once in the image to see that it is the version pinned, with KMS/DRM (`os/stage-osdos/08-arcade/00-run.sh`). The AppImage and the other systems don't carry it: on a desktop the games' own SDL draws in their window.

## Gamepad input (input.cfg)

USB game controllers should work out of the box as SDL's built-in controller database normalizes most pads (Xbox, PlayStation, 8BitDo, NES-style clones etc...) to a standard layout. OSD/OS maps that stanard layout to its navigation actions:

| Controller input | Action |
|---|---|
| D-pad / left stick | navigate (up / down / left / right) |
| A | select |
| B/Select | back |
| Start | play / pause |
| LB / RB shoulder buttons | left / right (seek during playback) |

Controllers can be hotplugged at any time and during playback the same buttons drive mpv (seek, pause, quit) exactly like their keyboard equivalents.

**Overriding the mapping**

- Create an `input.cfg` file in the configuration directory.
- Add one binding per line, `<input> <action>`;
- Use `#` to start a comment, data is case-insensitive and you only need to include the things you want to change (anything not defined will fall back to defaults)
- The file is also live-reloaded while the app runs, so you can tune bindings without restarting.

Inputs use SDL controller names — short (`a`, `b`, `x`, `y`, `back`, `start`, `leftshoulder`, `rightshoulder`, `dpup`, `dpdown`, `dpleft`, `dpright`, ...) or the long `SDL_CONTROLLER_BUTTON_*` forms. Analog axes take a `+`/`-` direction suffix (`lefty-`, `triggerright+`). Actions: `up`, `down`, `left`, `right`, `select`, `back`, `play_pause`, and `none` to unbind a default.

**Button names are positional**: `a` means the *south* face button, `b` east, `x` west, `y` north, no matter what's "printed" on the buttons on your pad. Because of that you can also write the positions directly: `south`, `east`, `west`, `north`. So `south select` makes the bottom face button select on every pad alike.

**Footer labels** will attempt to adapt automatically and the on-screen hints show what's printed on the controller you touched last (pads with A on the right show B at south, pads with shapes show X/O/SQ/TR). If your controller reports the wrong type (which is common for pads with A on the right running in X-input mode) you can pick its Button Names on its page in Settings → Controls, or define the label you see with a `label` line in the input.cfg, which wins on every pad.

`input.cfg` is the map every pad starts from. A pad's own page in Settings → Controls changes that one model of pad over it (saved in `config.json` under `app.controllers`), so most people never need the file.

```
# input.cfg — example overrides
south                    select       # positions: south/east/west/north
SDL_CONTROLLER_BUTTON_A  select       # long names work
b                        back         # so do SDL short names ("b" = east)
x                        play_pause
rightshoulder            none         # unbind a default
lefty-                   up           # axes take a +/- suffix
triggerright+            play_pause
label south B                         # force the footer label to display "B" for the south button
label east  A                         # force the footer label to display "A" for the east button
```

Any bad lines are skipped with a warning in the log (line number included)

**Exotic controllers** — if SDL doesn't recognize your pad at all, drop a community [gamecontrollerdb.txt](https://github.com/mdqinc/SDL_GameControllerDB) into the configuration directory; it will be loaded at startup before controllers are opened.

## Video decode tuning (mpv_video_args)

OSD/OS detects your device at startup and attempts to launch with the most efficient video-output and hardware-decode flags for it. Currently the Pi 3 uses a low-CPU overlay path, the Pi 4 a hardware-decode + copy path, the Pi 5 the V3D Vulkan path, and macOS VideoToolbox. The exact flags and the reasoning per board are in [ARCHITECTURE.md → Per-device video decode profiles](ARCHITECTURE.md#per-device-video-decode-profiles).

**Overriding the decode flags**

If you find the need to tune for your hardware, you can type the flags in Settings → TV / Movie → **Video Arguments**, or add an `mpv_video_args` string under `"app"` in `config.json`.  It accepts a a space-separated list of mpv flags to replace the auto-detected `--vo` / `--hwdec` params that OSD/OS sets (and, on a Pi 5, the `--drm-*` ones that point mpv at the display preset's output).

```json
{
  "app": {
    "mpv_video_args": "--vo=drm --hwdec=v4l2m2m-copy"
  }
}
```

This config is read at each playback event, so a change applies on the next playback (no rebuild or restart needed). Only set video-output/decode flags here though; the app owns the rest (the IPC control channel, OSC, input) and for other mpv preferences (things like deinterlace, cache, subtitle styling, audio output device...) please just create a standard `~/.config/mpv/mpv.conf`. MPV will read that automatically every launch. Please check out [ARCHITECTURE.md → How mpv flags are layered](ARCHITECTURE.md#how-mpv-flags-are-layered-the-precedence-cascade) if you are interested in the background on this approach.

**Enabling crop on a Pi 3** — the Pi 3 default uses a zero-copy overlay path for performance, and a hardware overlay plane can't zoom/crop (`--panscan` blanks the video there), so the app doesn't offer crop on it. To allow crop on the Pi 3, set Settings → **1080p Playback** to Off (`smooth_playback`): mpv then takes the copy path, `--vo=drm --hwdec=v4l2m2m-copy`, so frames go through the scaler, where crop works. Setting those flags through `mpv_video_args` alone isn't enough, because whether the app offers crop follows the setting (`MpvController::cropUnavailable()`).

The trade-off with this approach: the copy path didn't look like it could reliabilty play back 1080p on the Pi 3 in my testing. I found it can easily peg the CPU and cause stuttering. So enabling crop on a Pi 3 means keeping your source content to **720p and below**. Ultimately its your call: smooth 1080p without crop (keep the default), or enable crop with a 720p ceiling (1080p Playback Off).

## Choosing the display (display_index)

On a multi-monitor machine (macOS or desktop Linux), the UI launches fullscreen on the primary display by default. To launch it on a different display (a dedicated TV, projector, or CRT) without making that display the OS primary, choose it in Settings → Screen → **Display**, which sets the app-level `display_index` setting. Video playback will also follow automatically and mpv will open fullscreen on the same display. There are three steps:

**1. Find the index of the display you want.** At startup the app logs every attached display with its index, name, and resolution, e.g.:

```
[main] display index 0: "DELL U2723QE" 3840x2160 at (0,0)
[main] display index 1: "SwitchResX4 - MACROSILICON" 1280x720 at (3840,0)
```

To see this output, launch the app from a terminal, or read it from Console.app / the log file — see [Debugging & logs](#debugging--logs) just below for where the output goes depending on how you launched. Pick the index whose name/resolution matches your target display.

**2. Add the setting** as an integer under `"app"` in `config.json` (macOS: `~/Library/Application Support/OSD-OS/config.json`, Linux: `~/.local/share/OSD-OS/config.json`):

```json
{
  "app": {
    "display_index": 1
  }
}
```

**3. Relaunch.** The UI opens fullscreen on that display. Index `0` (the default, or an unset/out-of-range value) is the primary screen — the prior behaviour.

Notes:

- The setting does nothing where there is only one display to pick: headless Raspberry Pi (EGLFS drives one output) and Steam Deck **gaming mode** (gamescope exposes a single virtual screen) and an out-of-range index falls back to `0` with a warning in the log.
- Display indices can shift if you re-plug dislays so if the UI comes up on the wrong screen after a display change then simply re-check the startup log and update the value.
- One desktop-Linux corner case: when the app runs on native Wayland but an X11 `DISPLAY` is also available, mpv is intentionally run through Xwayland (see `MpvController`), where display *names* don't line up — playback placement then falls back to index order, which matches in practice but is best-effort. If mpv can't resolve the display it warns and uses the current screen.

## Debugging & logs

OSD/OS logs to **stdout/stderr** via Qt's `qDebug` / `qWarning` (used throughout `AppCore`, `MpvController`, and the module backends). A Release build (every release, the image, the AppImage, and a build configured without `CMAKE_BUILD_TYPE`, which is Release by default), and a RelWithDebInfo one, define `QT_NO_DEBUG_OUTPUT` for the app, so only `qWarning` and `qInfo` lines show there; build with `-DCMAKE_BUILD_TYPE=Debug` to see the `qDebug` ones. The trick is knowing where that output goes depending on how you launched the app.

### Option 1: Running from source

Just run the binary in a terminal and the logs will print right there:

```bash
# macOS
APP_ROOT=$(pwd) ./build/osdos.app/Contents/MacOS/osdos

# Raspberry Pi
APP_ROOT=$(pwd) ./build/osdos                         # with a desktop
APP_ROOT=$(pwd) QT_QPA_PLATFORM=eglfs ./build/osdos   # headless / Lite
```

### Option 2: Raspberry Pi installed via `install.sh`

How you read logs depends on whether you installed the autostart service:

- **Run it by hand** — type `osdos` over SSH and logs print to that terminal. Use this while debugging. (Note: the launcher does **not** power off on exit, unlike the service.)
- **Via the systemd service** — the service sends output to the journal, so:
    ```bash
    journalctl -u osdos -b        # logs from this boot
    journalctl -u osdos -f        # follow live
    ```
    Heads-up: the autostart service runs `ExecStopPost=osdos-stop`, which **powers the Pi off when you quit** (exit 0). A crash or an error exit leaves the Pi on: systemd starts the app again five seconds later, and when it has failed three times in two minutes, puts a login prompt on `tty1` in its place (`OnFailure=osdos-terminal.service`); `journalctl -u osdos -b` then shows why. Stopping or restarting the service with `systemctl` leaves the Pi on too (installs set up before either changed need the installer re-run once). To debug without powering off, either pick **Exit to Terminal** in the Quit dialog (drops to a login shell on `tty1` without removing the service — `sudo systemctl start osdos` or `sudo reboot` to return to the service), or stop the service and run the binary directly:
    ```bash
    sudo systemctl stop osdos
    osdos
    ```

### mpv playback logs

During playback the app hands off to mpv as a subprocess (see [ARCHITECTURE.md → Playback Hand-off](ARCHITECTURE.md#playback-hand-off-mpvcontroller)). mpv keeps its own log, `osdos-mpv.log` (`--log-file`), next to its IPC socket (`osdos-mpv.sock`) in a folder only the app's user can open: `$XDG_RUNTIME_DIR` when the app is started from a terminal or a desktop (`/run/user/1000`, say), `/tmp/runtime-<user>` without a login session, as under the autostart service (`/tmp/runtime-pi` on the image), and the temp dir on macOS and Windows, the user's own there (see [ARCHITECTURE.md → Playback Hand-off](ARCHITECTURE.md#playback-hand-off-mpvcontroller), The run's files). What mpv prints goes into the app's own log as `[mpv]` lines — both useful when a video won't play or transcoding misbehaves.

### Crash and freeze reports

On Linux a crash writes its backtrace, and a main thread that hasn't answered for 5 s writes where it and every other thread are, to the log and to `crash-report.txt` or `stall-report.txt` in the data folder, which outlive a reboot where the Pi's journal doesn't ([ARCHITECTURE.md → Crash and stall reports](ARCHITECTURE.md#crash-and-stall-reports-utildiagnostics)). Under the autostart service, a main thread stuck for 20 s ends the app with exit code 70, and systemd starts it again. Under a debugger, which stops the app at a breakpoint, set `OSDOS_WATCHDOG=0`.

### Qt / QML debugging knobs

These environment variables help when the UI itself is misbehaving:

```bash
QT_LOGGING_RULES="qt.qml.*=true"   # verbose QML engine logging
QML_IMPORT_TRACE=1                 # trace QML import resolution (missing modules/components)
QT_QPA_EGLFS_DEBUG=1               # EGLFS/DRM detail on Raspberry Pi headless
```

Set them inline, e.g. `QML_IMPORT_TRACE=1 APP_ROOT=$(pwd) ./build/osdos`.

## GitHub Actions

Besides the release workflow below, twelve run on their own: **Website** ([pages.yml](.github/workflows/pages.yml)) builds the website (`scripts/build-site.py`: the landing page, with the terminal downloads `get.sh` and `get.ps1` beside it, and [OSD/OS Setup](os/README.md#osdos-setup) under `setup/`), tests it (`node --test tests/site/*.test.mjs`) and publishes it on the repository's GitHub Pages from `main`, again after each release the release workflow publishes (`workflow_run`) and once a day (`schedule`), and only builds and tests it for a pull request or another branch (Pages is turned on once, in the repository's **Settings → Pages**, with **GitHub Actions** as its source). Before it builds, it asks GitHub for the latest release, and the landing page's download buttons lead to that release's files, each with its name and size; without an answer they lead to the releases page. It asks for every release too, whose files' download counts the landing page shows by system, as of that day; without an answer the page has no count. The pages' visits, and the presses on the download buttons, are counted at [GoatCounter](https://www.goatcounter.com/), for the site whose code the workflow's `GOATCOUNTER` holds (`osdostv`: the numbers are read at `osdostv.goatcounter.com`, signed in); with it empty nothing is counted or sent. The site keeps a copy of that record, `release.json`, for the app's updater, the terminal downloads and `install.sh` to read when GitHub's API doesn't answer; **Regression tests** ([regression-tests.yml](.github/workflows/regression-tests.yml)) builds the app and runs the tests in `tests/` on Linux x64 and arm64 for every pull request that touches the app or its tests (its C++, QML, assets, shaders and scripts; see [tests/README.md](tests/README.md)), and once more on Raspberry Pi OS: a Debian 13 "trixie" container with Raspberry Pi's archive added as pi-gen adds it for the OS image, on arm64 (other workflows can call it too, `workflow_call`, and the release workflow does); **OS image** ([os-image.yml](.github/workflows/os-image.yml)) builds the OSD/OS image for a pull request that touches it (`scripts/build-recomp-bsd.sh` too, which builds SF3comp's programs for its arm64 tarball), and the PC image beside it, which it starts in QEMU with Secure Boot on and off ([os/README.md → The PC image](os/README.md#the-pc-image)), and the release workflow calls it too (`workflow_call`), for the Linux arm64 tarball and the image; **Windows build** ([windows.yml](.github/workflows/windows.yml)) builds the app for Windows x64 on `windows-2022` (Qt 6.8 from the Qt CDN, SDL2, OpenSSL and minizip from vcpkg, kept between runs), installs it, runs `windeployqt`, puts FinalBurn Neo's cores and TAD reComp's beside `osdos.exe` and uploads the whole as the artifact `osdos-windows-x64` for a pull request that touches the sources (see [Windows](#windows-x64)), and for a push to `main` that changes the workflow itself, for vcpkg's cache, and the release workflow calls it too (`workflow_call`); **FreeBSD build** ([freebsd.yml](.github/workflows/freebsd.yml)) and **OpenBSD build** ([openbsd.yml](.github/workflows/openbsd.yml)) build the app in a FreeBSD 15.1 or an OpenBSD 8.0 virtual machine on a Linux runner ([vmactions](https://github.com/vmactions)), with the system's Qt 6, SDL2 and minizip packages, run the regression tests there, build FinalBurn Neo's core from its source and the LAN core, TAD reComp's core, and CPS-2 Recomp's game programs with no game code (Neogecomp's, Spelunkomp's and SF3comp's in a job each of their own), make the system's package, install it there and start the recomp engines' programs and the app from it, and upload the package as `osdos-freebsd-amd64` or `osdos-openbsd-amd64`, for a pull request that touches the sources, the tests or the packaging scripts (see [FreeBSD and OpenBSD](#freebsd-and-openbsd-amd64)), and for a push to `main` that changes the engines (`scripts/engines.env`, their build scripts and patches), whose builds a release takes from `main`'s cache, and the release workflow calls them too (`workflow_call`); **FinalBurn Neo cores** ([fbneo.yml](.github/workflows/fbneo.yml)) builds OSD/OS's two FinalBurn Neo cores on each runner a package is built on, Linux x86_64 and arm64, macOS arm64 and Windows x64, for a pull request, and a push to `main`, that changes them, ahead of a release, whose own jobs build them for a tag alone, keeps each in the cache they take it from and uploads it as `fbneo-<system>` ([FinalBurn Neo's cores](#finalburn-neos-cores)); **TAD reComp core** ([tadrecomp.yml](.github/workflows/tadrecomp.yml)) does the same for TAD reComp's libretro core, for a pull request, and a push to `main`, that changes `scripts/engines.env`, `scripts/build-tadrecomp.sh` or its action, and uploads it as `tadrecomp-<system>` ([TAD reComp's core](#tad-recomps-core)); **RetroArch build** ([retroarch.yml](.github/workflows/retroarch.yml)) builds the Linux arm64 package's own RetroArch, with TLS, on the runner that package is built on, for a pull request, and a push to `main`, that changes it, starts it on a game against a stand-in for RetroAchievements' site, keeps it in the cache the release takes it from and uploads it as `retroarch-linux-arm64` ([RetroArch with TLS](#retroarch-with-tls)); **Engines** ([engines.yml](.github/workflows/engines.yml)) runs every day and opens a pull request that raises `scripts/engines.env` when Debian trixie's RetroArch or MAME, FinalBurn Neo's newest commit, or a recomp engine's release has risen, with FinalBurn Neo's range of commits and a diffstat of the parts OSD/OS leans on in its description, and starts that pull request's builds and tests itself (FinalBurn Neo cores, Windows, FreeBSD, OpenBSD, RetroArch and the regression tests, on its branch; the SDL 3 build too when the SDL rises), since GitHub starts no workflow for a pull request made with a workflow's own token (the repository has to let GitHub Actions create pull requests: Settings → Actions → General). For each recomp engine of `modules/arcade/recomp-projects.json` (CPS-2 Recomp's, SF3comp's, Spelunkomp's, Neogecomp's and TAD reComp Programs' rows; `CPS2RECOMP_*`, `SF3COMP_*`, `SPELUNKOMP_*`, `NEOGECOMP_*` and `TADRECOMP_*`, SF3comp, Spelunkomp and Neogecomp following pre-releases, SF3comp's Linux arm64 hash and TAD reComp's macOS hash empty as their releases have no archive for them) it takes the project's newest release (its pre-releases only where the row's `prereleases` is true), never one lower than the pin, whole or not at all: `<prefix>_VERSION`, the four archives' SHA-256 from the release's `SHA256SUMS.txt` (a system the version before had and the new one lacks leaves the project as it was and fails the run at its end; a system it never had stays empty, so not offered), the tag's commit where `<prefix>_COMMIT` is pinned (`CPS2RECOMP_COMMIT`, `NEOGECOMP_COMMIT`, `SPELUNKOMP_COMMIT` and `SF3COMP_COMMIT`, which the BSD packages build from: the pull request says that `scripts/<id>-bsd.patch` has to be made again, below; `TADRECOMP_COMMIT`, which every package's TAD reComp core is built from, the **TAD reComp core** workflow started with the others), its list of sets made again from the tag's `games/*/game.cfg` and `dat/*.dat` alone (a sparse checkout, `scripts/make-recomp-sets.py`; the DAT names a Neo Geo game's files), the row's `netplay.protocol`, the number its service lists matches by, from the tag's `netplay.h` (`kLobbyProtocol`, a number of the project's own added to `kProtocol`, else `kProtocol`; a warning to check it by hand where the header gives none), and the credits' links to the tag. `RECOMP_SDL_VERSION` and `RECOMP_SDL_SHA256` rise with it to the `SDL_VERSION` and `SDL_SHA256` of the release's `tools/release/lib.sh` (a comment after the value, as Spelunkomp's has, read past), which its games are built with, when that is newer, never lower: the games take OSD/OS's SDL 3 on a console only when it is their version or newer. The pull request lists each release taken and the SDL; and **No machine** ([no-machine.yml](.github/workflows/no-machine.yml)) starts a run's jobs again that GitHub found no machine for (`scripts/rerun-without-machine.sh`): it gives up on a job after 15 minutes without one, macOS's above all, and the run is red though nothing failed. It watches the workflows with a macOS job (FinalBurn Neo cores, TAD reComp core and Release), up to six more tries, and leaves a run alone that has a job which failed. The runs of the engine raise's pull request, which the workflow's own token starts, end without a word to it, so **Engines** starts it with them and it waits for them (`--branch engines/raise`), and it looks for them every three hours too; **Wiki** ([wiki.yml](.github/workflows/wiki.yml)) publishes `docs/wiki` to the [GitHub wiki](https://github.com/mehmetraif/OSD-OS/wiki) whenever it changes on `main`, replacing what the wiki had (GitHub makes a wiki's repository only once its first page is saved in the web interface, so that is done once first).

### Actions pinned by commit

Every action the workflows and the composite actions in `.github/actions/` use is named by the full commit of an exact release, with that version in a comment after it: `uses: actions/checkout@3d3c42e5aac5ba805825da76410c181273ba90b1 # v7.0.1`. A tag or a branch can be moved to other code at any time, and the release workflow runs its actions with the signing secrets and with write access to the releases, so a commit is the only name that keeps the code a run uses the code that was read. To raise one, pick the new release and look up its commit with `git ls-remote --tags https://github.com/<owner>/<name> <tag> '<tag>^{}'` (for an annotated tag, the `^{}` line is the commit), read its release notes for inputs that were renamed or removed, and replace both the commit and the comment in every file that uses it.

### How to trigger a build

Releases are built automatically when you push a version tag:

```bash
git tag v2026.06.04
git push origin v2026.06.04
```

And you can use pre-release tags to test CI without making a public release:

```bash
git tag v1.0.0-rc1
git push origin v1.0.0-rc1
```

Tags containing `-rc`, `-beta`, or `-alpha` are published as GitHub pre-releases.

A release can also be made on GitHub's **Releases** page (**Draft a new release**, a new tag, **Publish release**): the tag it makes starts the same workflow. GitHub makes such a release public, and the latest, at once, before any of its files is built, so the workflow's first job (`hold-release`) takes it back to a draft, and the `release` job publishes it once every file is attached, some twenty minutes later. Meanwhile the release shows as a draft on the Releases page, and a Pi's Settings → System → Update still reads the release before it as the latest, instead of a release without a package for it.

### What the workflow does

These build jobs run in parallel:

| Job | Runner | Output |
|---|---|---|
| `build-macos-arm64` | `macos-15` (Apple Silicon) | `OSD-OS-<tag>-macOS-arm64.dmg` |
| `build-linux-arm64` | `ubuntu-24.04-arm` and `ubuntu-24.04` (each arch's native runner), calling [os-image.yml](.github/workflows/os-image.yml): a tarball for each arch, then the Raspberry Pi's image from arm64's and a PC's image and ISO from each | `OSD-OS-<tag>-linux-arm64.tar.gz`, `OSD-OS-<tag>-linux-x86_64.tar.gz`, `OSD-OS-<tag>-raspberry-pi.img.xz`, `OSD-OS-<tag>-pc-x86_64.img.xz` and `.iso`, `OSD-OS-<tag>-pc-arm64.img.xz` and `.iso` |
| `build-linux-x86_64` | `ubuntu-24.04` | `OSD-OS-linux-x86_64.AppImage` (version-less — self-updates in place) |
| `build-windows-x64` | `windows-2022`, calling [windows.yml](.github/workflows/windows.yml) | The `osdos\` folder, which the `release` job zips as `OSD-OS-<tag>-windows-x64.zip` |
| `build-freebsd-amd64` | A FreeBSD 15.1 virtual machine on `ubuntu-24.04`, calling [freebsd.yml](.github/workflows/freebsd.yml) | `OSD-OS-<tag>-freebsd-amd64.pkg` |
| `build-openbsd-amd64` | An OpenBSD 8.0 virtual machine on `ubuntu-24.04`, calling [openbsd.yml](.github/workflows/openbsd.yml) | `OSD-OS-<number>-openbsd-amd64.tgz`, the tag's number without its `v` (`pkg_add` takes a package's name from its file's) |

Beside them, `regression-tests` runs the regression tests on the tagged commit, calling [regression-tests.yml](.github/workflows/regression-tests.yml): on Linux x64 and arm64, and on Raspberry Pi OS.

macOS job: installs Qt via the Qt CDN, builds, runs `macdeployqt` to embed Qt frameworks (including `libSDL2.dylib`; Homebrew's minizip is linked in), puts FinalBurn Neo's cores and TAD reComp's in the bundle's Frameworks ([FinalBurn Neo's cores](#finalburn-neos-cores), [TAD reComp's core](#tad-recomps-core)), signs, packages as `.dmg`. With the repository secrets `APPLE_CERT_P12_BASE64`, `APPLE_CERT_PASSWORD`, `APPLE_ID`, `APPLE_APP_PASSWORD` and `APPLE_TEAM_ID` it signs with the Developer ID and notarizes the `.dmg`, the hardened runtime letting in libraries others sign (`packaging/macos/osdos.entitlements`: Homebrew's libmpv, which plays a video inside the window, and libretro's FinalBurn Neo core, whose version the Arcade module asks) and letting that libmpv's LuaJIT make the code it compiles of the app's Lua scripts executable; without them (a fork) it signs ad hoc, and the release notes say how to open it the first time. mpv is not bundled — users install it via `brew install mpv`.

Linux arm64 job (the OS image workflow's first job): installs Qt from apt, builds, puts FinalBurn Neo's cores and TAD reComp's under the install's prefix, SDL 3 for CPS-2 Recomp's games ([SDL 3 for CPS-2 Recomp's games](#sdl-3-for-cps-2-recomps-games)) and SF3comp's game programs ([SF3comp in the Linux arm64 package](#sf3comp-in-the-linux-arm64-package)), package as `.tar.gz`. mpv and SDL2 are not bundled (minizip is linked in) — end users install them via `apt install mpv libsdl2-2.0-0` or by running the `install.sh` that is bundled with each release where they are installed as part of the dependency list.

Linux x86_64 job: installs Qt via the Qt CDN, builds the app, builds **mpv 0.41 from source** (`scripts/build-mpv.sh`, against 24.04's stock FFmpeg 6.1 — apt's mpv 0.37 is one release too old for the app's forced-subtitle option, and the savoury1 PPA for a newer one is now gated), then runs `scripts/build-appimage.sh` to bundle Qt, SDL2 **and** that mpv, with FinalBurn Neo's cores and TAD reComp's, into a self-contained `.AppImage`. Built on `ubuntu-24.04`, which sets a glibc 2.39 floor (a current Steam Deck and modern distros — not Ubuntu 22.04 / Debian 12 / older SteamOS). Nothing to install on the target — it runs on immutable distros like SteamOS.

OSD/OS image (that workflow's second job): once the arm64 tarball is built, builds the OSD/OS image from it with pi-gen ([os/README.md](os/README.md#building)) and names it after the tag, the first user's password from the secret `OS_FIRST_USER_PASS` if there is one (else the account is locked).

PC images (that workflow's third job, once per arch): built from each tarball with mkosi on the arch's own runner and started in QEMU ([os/README.md → The PC image](os/README.md#the-pc-image)). Each makes an ISO of the same system too, for virtual machines. For a branch the boot test also covers Secure Boot off, Install to Disk, from the ISO as well, and, on x86_64, a start by BIOS and NVIDIA's driver's approval; for a release's tag it is the first start of each alone, with Secure Boot on.

FreeBSD and OpenBSD jobs: in a virtual machine of the system's, as their workflows run for a pull request ([FreeBSD and OpenBSD](#freebsd-and-openbsd-amd64)): the app built against the system's Qt 6, SDL2 and minizip packages, the regression tests, FinalBurn Neo's core built from libretro's source and the LAN core (both kept between runs for the same commits and scripts), TAD reComp's core built from its source (kept the same way), CPS-2 Recomp's game programs built from its source with no game code (kept between runs for the same version, commit, script and patch), Neogecomp's, Spelunkomp's and SF3comp's from a job each of their own (kept the same way), the package made with the tag's version, installed in the same machine, the cores loaded and the recomp engines' programs and the app started from it, and removed again. Each names the release it is built on, and for, which the Downloads table gives.

A final `release` job waits for all seven builds and the regression tests, zips the Windows build's folder, then creates a GitHub Release, a draft until every artifact is attached (including `install.sh`) and public then, so nobody sees a release short of a file, with notes written for the tag, their links absolute. A release already published on the Releases page is that draft: the `hold-release` job, which runs as the workflow starts, took it back to one. A tag whose regression tests fail is not published: its builds are still made, and stay in the run's artifacts. The notes open with what the release brings since the previous tag, written by `scripts/release-notes.sh` from the commits' subject lines (merges left out): `feat:` commits under **What's New**, `fix:` commits under **Bug Fixes**, and every other commit under **Changelog**. A commit without a conventional-commit type goes under Bug Fixes when its subject starts with "Fix", under What's New when it starts with "Add", and under Changelog otherwise. Run the script locally to preview a release's notes: `scripts/release-notes.sh v1.2.0` (or `scripts/release-notes.sh <tag> <previous tag>`). The notes end with the **Downloads** in two tables: the images that are the operating system of a Raspberry Pi or a PC, and the app for the system a computer has. Each has a row per file, with the system it is for, what it is, and how it is installed and updated, in the order the release page lists the files under Assets, so that they read alike. GitHub sorts a release's files by name, case-blind, whatever order they are uploaded in, and offers no other order: `install.sh` first, then OpenBSD's package, named by the tag's number alone (`OSD-OS-0.0.24-openbsd-amd64.tgz`, as `pkg_add` takes a package's name from its file's; the release workflow has the name from the OpenBSD build), then the AppImage, then the others by the system in their names. The `release_downloads` test holds the table to that order. Under the table come a few lines: how to open the Mac app the first time when the DMG isn't notarized, how to get past Windows' check of `osdos.exe` the first time, the BSD packages' MAME and RetroArch, the terminal downloads (`get.sh`, `get.ps1`), and the machines OSD/OS is tested on. Each file is listed under Assets by its own name, the one the Downloads table gives it, with no label: the names never change, since every installed app's updater and `install.sh` look the files up by them. Releases v0.0.20 to v0.0.23 labelled their files with the system and what each is, which the release page showed in place of the names; the job sets those labels back to the files' names (a step that never holds a release back, and finds nothing to do once they are).

### Output

**While the workflow is running:**

Go to **Actions** → select the workflow run → each build job has an **Artifacts** section at the bottom where you can download that job's output before the release is published.

**After the workflow completes:**

Go to the repository on GitHub → **Releases** → select the release for the tag you set. All build artifacts (the OSD/OS images for the Raspberry Pi and for PCs, the `.dmg`, both Linux packages, the Windows zip, the FreeBSD and OpenBSD packages and `install.sh`) are listed under Assets by their file names, in the order of the notes' Downloads table, each with its SHA-256 digest.
