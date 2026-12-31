# Licences shown in About

Settings → System → About shows the licence of each piece of free software
OSD/OS uses. The GNU GPL v3 is OSD/OS's own `LICENSE`; these are the others,
which ship with every build:

- `GPL-2.0.txt`: the GNU General Public License, version 2, for MAME (version
  2 or later), hi2txt's game definitions, the 240p Test Suite's pictures
  in Settings → Screen → Test Patterns (version 2 or later, `assets/testpatterns`)
  and Switchres (version 2 or later), whose arithmetic for a game's own video
  mode `src/modetest/GameMode.cpp` has, written again for the one case
  OSD/OS needs, with its `arcade_15` monitor range.
- `RapidXML.txt`: RapidXML's, the Boost Software License 1.0 or the MIT
  License, as in `thirdparty/openhi2txt/thirdparty/rapidxml-1.13/LICENSE`.
- `libchdr.txt`: libchdr's, the BSD 3-Clause License, as in
  `thirdparty/openhi2txt/thirdparty/libchdr/LICENSE.txt`, which openhi2txt
  reads MAME's hard disk images with, with those of the decoders built into
  it: Zstandard's BSD License, and dr_flac's public domain dedication or MIT
  No Attribution, both copied from their source.
- `zlib.txt`: minizip's and zlib's notices, under the zlib License.
- `LZMA-SDK.txt`: the LZMA SDK's note, public domain, for its 7z decoder
  (`thirdparty/lzma`), which unpacks the MAME and RetroArch for Windows
  that the MAME and FinalBurn Neo pages download.
- `qrcodegen.txt`: Project Nayuki's QR Code generator library's notice,
  under the MIT License (`thirdparty/qrcodegen`), which draws the codes of
  Settings → System → Export to OSD/OS Setup.
- `LGPL-3.0.txt`: the GNU Lesser General Public License, version 3, for Qt,
  which the Windows folder, the Mac's app and the AppImage carry. Qt Quick
  3D (the Arcade's Orb look) is under the GPL v3. Qt's source:
  https://download.qt.io/official_releases/qt/.
- `Apache-2.0.txt`: the Apache License, version 2.0, for OpenSSL
  (https://www.openssl.org/source/), which those packages carry too.
- `Icons.txt`: the notices of the icons others drew: Weather Icons (SIL Open
  Font License 1.1), Phosphor Icons (MIT), Simple Icons (CC0) and Jellyfin's
  logo (CC BY-SA 4.0).
- `Hash-without-Sine.txt`: Dave Hoskins' notice, under the MIT License, for
  the hash in the shaders' `grain()`.
- `SDL3.txt`: SDL 3's, the zlib License (Sam Lantinga), with the BSD
  licences of HIDAPI and yuv2rgb, which are built into it, for the SDL 3
  library the Linux arm64 tarball carries (below).
- `ymfm.txt`: ymfm's, the BSD 3-Clause License (Aaron Giles), as in TAD
  reComp's `thirdparty/ymfm/LICENSE`, for the ymfm built into TAD reComp's
  libretro core, which every package carries (below).

The AppImage also carries mpv (GPL v2 or later, `GPL-2.0.txt`), built by
`scripts/build-mpv.sh` from https://github.com/mpv-player/mpv at the tag the
script names, with Ubuntu's FFmpeg and the libraries they need, whose
source is in Ubuntu's archive.

The Linux arm64 tarball, and so the OSD/OS image, also carries RetroArch
(GPL v3, OSD/OS's own `LICENSE`), built by `scripts/build-retroarch.sh` from
https://github.com/libretro/RetroArch at the commit `scripts/engines.env`
names, with TLS. It is a modified RetroArch: `scripts/retroarch-fixes.patch`
in OSD/OS's source changes it before the build, with fixes from RetroArch's
and BearSSL's later commits, the network gamepad bound to 127.0.0.1, a
game's password taken from its configuration as it is joined and each pad
kept in its own port as pads come and go, and
`scripts/retroarch-stats.patch` after it adds the machine's state after the
frame rate on the screen; each patch's header lists its changes. The licences of the libraries built into it from
its source (BearSSL, FLAC, rcheevos, SPIRV-Cross and others) are beside it,
in `share/osdos/retroarch/licenses.txt`.

The Linux arm64 tarball, and so the OSD/OS image, also carries SDL 3's
library (`lib/osdos/libSDL3.so.0`, zlib License, `SDL3.txt`), built by
`scripts/build-sdl3.sh`, unchanged, from https://github.com/libsdl-org/SDL's
release of the version `scripts/engines.env` names, with KMS/DRM, so that
the recomp engines' games draw on the console. The same licences are beside it,
in `share/osdos/sdl3/licenses.txt`.

FinalBurn Neo's licence comes with the core: on the OSD/OS image, or
downloaded with it from Settings → Arcade → FinalBurn Neo.

Every package also carries TAD reComp's libretro core (GPL-3.0-or-later,
OSD/OS's own `LICENSE`), built unchanged by `scripts/build-tadrecomp.sh` from
https://github.com/mehmetraif/TAD-Corporation-Games-reComp at the commit
`scripts/engines.env` names (`TADRECOMP_COMMIT`). Its licence, its
repository's `LICENSE`, is beside it: `tadrecomp-license.txt` beside
`osdos.exe` on Windows, `Contents/Resources/tadrecomp-license.txt` in the
Mac's app, `share/osdos/tadrecomp/license.txt` under the prefix elsewhere.
Built into it, as its `NOTICE` lists them, are ymfm, by Aaron Giles
(BSD-3-Clause, `ymfm.txt`), and libretro's API header, `libretro.h`, by the
RetroArch team (MIT License, in the file). It holds no game's code, ROM data
or graphics.

CPS-2 Recomp (https://github.com/tmcleroy/cps2recomp, GPL-3.0-only, OSD/OS's
own `LICENSE`) is not shipped for Linux, Windows and macOS: Settings → Arcade
→ CPS-2 Recomp downloads its project's release when the user asks, and its
licence, its `THIRD_PARTY_NOTICES.md` and the licences of what is built into
its programs come with that download, beside them. The same holds for the
three other recomp engines, SF3comp (https://github.com/tmcleroy/sf3comp),
Spelunkomp (https://github.com/tmcleroy/spelunkomp) and Neogecomp
(https://github.com/tmcleroy/neogecomp), all GPL-3.0-only, OSD/OS's own
`LICENSE`: Settings → Arcade → SF3comp, → Spelunkomp and → Neogecomp download
their projects' releases when the user asks, with their licences and notices
beside the programs. Their programs come with OSD/OS only in the FreeBSD and
OpenBSD packages, as CPS-2 Recomp's do (below).

The FreeBSD and OpenBSD packages also carry CPS-2 Recomp's game programs
(GPL v3, OSD/OS's own `LICENSE`), built by `scripts/build-cps2recomp.sh` from
https://github.com/tmcleroy/cps2recomp at the tag and commit
`scripts/engines.env` names, with none of a game's code in them (its
`NO_GAME_CODE` build: they play a player's own sets in its interpreters) and
without its launcher. They are a modified CPS-2 Recomp:
`scripts/cps2recomp-bsd.patch` in OSD/OS's source changes it before the build
so that it builds and runs on the two systems, and its header lists the
changes. Beside them, in `share/osdos/cps2recomp/`, are its licence
(`LICENSE.txt`), its `THIRD_PARTY_NOTICES.md`, the licences of the code built
into them (`licenses/`: FAAC's LGPL v2.1, from
https://github.com/knik0/faac's 2.2 release; libarchive's BSD-2-Clause; stb's
MIT; minih264's and minimp4's CC0; stb_vorbis' and dr_libs' public domain or
MIT; MAME's CPS-2 cipher and ymfm under the BSD-3-Clause licence, in the
notices; and the SIL Open Font License of Galmuri, Inter and Jersey 10, whose
letters they draw), the patch, and `SOURCE.txt`, which names the tag, the
commit, the libraries' archives and the patch.

The same packages carry Neogecomp's game programs (GPL v3, OSD/OS's own
`LICENSE`), built the same way by `scripts/build-recomp-bsd.sh` from
https://github.com/tmcleroy/neogecomp at the tag and commit
`scripts/engines.env` names, with none of a game's code in them and without
its launcher, and modified by `scripts/neogecomp-bsd.patch`, whose header
lists the changes. Beside them, in `share/osdos/neogecomp/`, are its licence
(`LICENSE.txt`), its `THIRD_PARTY_NOTICES.md`, the licences of the code built
into them (`licenses/`: FAAC's LGPL v2.1; libarchive's BSD-2-Clause licence,
from https://github.com/libarchive/libarchive's release; Neo Geo Launcher's
MIT licence, for its tables of the sets' files; minih264's and minimp4's
CC0; stb_vorbis' and dr_libs' public domain or MIT; MAME's Neo Geo driver
and ymfm under the BSD-3-Clause licence, in the notices), the patch, and
`SOURCE.txt`.

They carry Spelunkomp's and SF3comp's game programs the same way (GPL v3),
from https://github.com/tmcleroy/spelunkomp and
https://github.com/tmcleroy/sf3comp, modified by
`scripts/spelunkomp-bsd.patch` and `scripts/sf3comp-bsd.patch`, with their
licences in `share/osdos/spelunkomp/` and `share/osdos/sf3comp/`: each one's
`LICENSE.txt`, `THIRD_PARTY_NOTICES.md`, the patch, `SOURCE.txt` and
`licenses/`, libarchive's BSD-2-Clause licence and the SIL Open Font License
of Galmuri7, the in-game menu's Korean letters, in both, and in SF3comp's
FAAC's LGPL v2.1 and the video encoders' and sound decoders' statements
(Spelunkomp's programs record no video). MAME's drivers and chips, ymfm and
HyperSquid3 (Spelunkomp's) are under BSD licences, in the notices.
