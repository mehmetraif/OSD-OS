# To do: changes to offer CPS-2 Recomp and its sibling projects

Changes OSD/OS makes to [CPS-2 Recomp](https://github.com/tmcleroy/cps2recomp) (GPL-3.0), or works around, that would be better made in CPS-2 Recomp itself, and, under 5, in its sibling projects [SF3comp](https://github.com/tmcleroy/sf3comp) and [Spelunkomp](https://github.com/tmcleroy/spelunkomp) (GPL-3.0 too). They are kept here until they are offered and settled; each names what OSD/OS carries today. Nothing here has been sent upstream yet.

On 3 December 2026 none of 1 to 4 was in CPS-2 Recomp's issues or pull requests (165 issues and 419 pull requests, open and closed, read by title), nor 4 in SF3comp's or Spelunkomp's issues. Neither of 5's was in SF3comp's issues (31) or Spelunkomp's (35), open and closed, read by title on their public pages, nor in a search of their pull requests (SF3comp's for arm64, Spelunkomp's for MessageBox). The nearest are named under each.

## 1. FreeBSD and OpenBSD builds

OSD/OS builds the games for the BSDs without game code ([BUILDING.md → CPS-2 Recomp without game code](../BUILDING.md#cps-2-recomp-without-game-code)), with [scripts/cps2recomp-bsd.patch](../scripts/cps2recomp-bsd.patch) applied to v2.7.0. Each of its changes could go upstream as it is:

- [ ] **Threads**: link every game's program with CMake's `Threads::Threads` (`CMakeLists.txt`). FreeBSD's compiler links no thread library to a C++ program unless asked, and the link stops at `pthread_create`.
- [ ] **recomp-common's archive.h first**: put `recomp-common` first among each game's program's header folders (`CMakeLists.txt`). It comes after the libraries' folders as `recomp_archive`'s, and FreeBSD's and OpenBSD's `/usr/local/include` (SDL3's) has libarchive's `archive.h`, which `machine/romset.cpp` then takes for its own and does not build.
- [ ] **Byte order in the H.264 encoder**: `third_party/minih264e.h` reads the byte order from `__BYTE_ORDER` and `__BIG_ENDIAN`, which the BSDs' headers do not define (they have `_BYTE_ORDER` and `_BIG_ENDIAN`). On amd64 it takes the machine for big-endian and records byte-swapped video. Video recording came in with CPS-2 Recomp's #376 and #403, and #412 fixed its sizes; none speaks of byte order.
- [ ] **Online play's socket on OpenBSD**: OpenBSD has no IPv4-mapped addresses and refuses an IPv6 socket that also carries IPv4 (`port/netplay.cpp`). The program kept an IPv6-only socket that reached no IPv4 relay, STUN server or player; the patch falls back to its IPv4 socket.
- [ ] **Sender addresses on the IPv4 socket**: give a sender's address in the IPv4-mapped form the program compares every address in (`port/netplay.cpp`), or each packet is dropped as coming from someone else. Upstream's own check (`tools/check_netplay.cpp`) passes with and without it.
- [ ] **A name OpenBSD takes for a macro**: rename Warriors of Fate's `swap32` lambda (`games/wof/src/four_bosses.cpp`, 2.7.0). OpenBSD's `<sys/endian.h>`, which `<sys/types.h>` brings in, defines `swap32(x)` as a function-like macro, so the lambda's calls of two arguments do not compile there.
- [ ] **The BSDs in CPS-2 Recomp's own builds**: with these changes in, a build without game code for FreeBSD and OpenBSD could be one of its release targets, and OSD/OS's patch would go.

## 2. A console without a desktop

- [ ] **KMS/DRM in the Linux release's SDL**: the release programs link SDL 3 statically, built without KMS/DRM, so on a Linux console with no desktop (the OSD/OS image) they find no screen. OSD/OS gives them its own SDL 3 with KMS/DRM through SDL's dynamic API (`SDL3_DYNAMIC_API`, [scripts/build-sdl3.sh](../scripts/build-sdl3.sh), `src/util/RecompSdl.cpp`), which has to stay at the release's SDL version or newer. With KMS/DRM (and Vulkan or OpenGL ES for it) in the release's own SDL, the games would play on a console as they are.

## 3. Bugs found

- [ ] **`--net-forward off` never turns forwarding off**: `port/main.cpp` parses it as `o.net.forward = next() != "off";`, where `next()` returns a `const char *`, so it compares two pointers rather than the text, and is always true. `std::strcmp(next(), "off") != 0` (or a `std::string_view`) fixes it. SF3comp and Spelunkomp do not have this line. The option came in with CPS-2 Recomp's #480 (the router asked to open a port, UPnP or NAT-PMP).

## 4. Local network play

- [ ] **Finding a game on the local network**: CPS-2 Recomp, SF3comp and Spelunkomp play on a home network without their online service (`--host`, `--join ADDRESS[:PORT]`, `--net-service off`, UDP 7845), but the player who joins has to know the host's address. OSD/OS lists such games in its LAN Games itself; an announcement on the local network from the game, which any frontend could read, would make that the game's own.

OSD/OS now does this itself: while it hosts such a game from Host LAN Game, it answers other OSD/OS machines' LAN Games for it at its own UDP port 55436, which only OSD/OS reads ([ARCHITECTURE.md → Online and LAN play of a recomp engine's game](../ARCHITECTURE.md#arcade-mame-and-finalburn-neo)).

## 5. SF3comp and Spelunkomp

- [ ] **A Linux arm64 release of SF3comp**: SF3comp 0.3.0-beta.1 has archives for Linux x86_64, 64-bit Windows and macOS, but none for Linux arm64, so a Raspberry Pi cannot have it (its Settings → Arcade row is dimmed there). Its CI already builds and starts the programs on linux-arm64 (`.github/workflows/ci.yml`), but its release script (`tools/release/all.sh`) packs Linux for x86_64 only, where CPS-2 Recomp's and Spelunkomp's also make a `linux-arm64` archive. OSD/OS cannot fill the gap itself: the release programs hold the games' translated code, and OSD/OS never builds release programs with game code. Nearest: SF3comp's #61 (its launcher does not start on Linux) and Spelunkomp's #13 (an arm64 handheld), neither of which asks for an arm64 release.
- [ ] **An error a pad can close**: when Spelunkomp cannot load a set, it shows an SDL message box (`SDL_ShowSimpleMessageBox` in `port/main.cpp`, at 0.7.0-beta.1) whatever its options, `--fullscreen` included. On a desktop the box waits for a mouse or a keyboard, which a player with only a pad does not have, and the program does not end until it is closed. CPS-2 Recomp and SF3comp show one too (`SayFailed`), unless started with `--headless`, which also leaves out the game's window. An option that only writes the error and ends (or no box with `--fullscreen`), in all three, would let a frontend say what went wrong on its own screen. Nearest: none.
