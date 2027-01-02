# The OSD/OS image

A Raspberry Pi OS Lite (64-bit, Trixie) image that boots straight into OSD/OS: flash it, plug the Pi into the TV, and the first thing on screen is the app. It is built with Raspberry Pi's own image builder, [pi-gen](https://github.com/RPi-Distro/pi-gen), so the kernel, firmware, Wi-Fi/Bluetooth drivers and the patched FFmpeg that mpv's Pi 4 HEVC decoding relies on are exactly Raspberry Pi OS's. This directory only adds one stage on top of Raspberry Pi OS Lite.

It is a folder of its own because the image is a build of its own: pi-gen's, not the app's CMake, run by its own workflow (`.github/workflows/os-image.yml`) from the app's release tarball, which it puts on the image as `scripts/install.sh` would.

For PCs, the same stage goes on Debian 13, on an image for a USB stick: see [The PC image](#the-pc-image).

## What it is built on

- **Raspberry Pi OS Lite (64-bit)**, the system without a desktop that Raspberry Pi makes for its boards. It is based on **Debian 13 "trixie"**: its packages are Debian's, with Raspberry Pi's own from Raspberry Pi's archive on top (the kernel, the firmware, a patched FFmpeg, Widevine and more).
- **pi-gen**, the tool Raspberry Pi builds Raspberry Pi OS with, at a pinned commit of its `arm64` branch (`PI_GEN_REF` in `build.sh`). Its stages 0 to 2 make Raspberry Pi OS Lite, and `stage-osdos` adds OSD/OS and everything below.
- The image's release name is **OSD/OS** (`PI_GEN_RELEASE`, written to `/boot/firmware/issue.txt`), not pi-gen's default, which pi-gen keeps for Raspberry Pi's own builds.
- What it is made of, and under which licences, is in [NOTICE](NOTICE); see [Licences](#licences).

<img src="boot-screen.gif" width="480" alt="The boot screen: the OSD/OS cassette, whose reels turn and whose tape winds from the left reel onto the right one as the progress bar fills, and the list of services coming up">

## What is different from a manual install

Compared with flashing Raspberry Pi OS Lite and running `scripts/install.sh` ([INSTALL.md](../INSTALL.md)):

- **The app comes first.** `osdos.service` starts as soon as the display driver is up (after `basic.target`), not after every other service (`multi-user.target`).
- **The rest waits for it.** Wi-Fi (NetworkManager), Bluetooth, mDNS (`avahi-daemon`) and, if enabled, SSH hold back until the app has drawn its first frame. Then they start one after another, in that order.
- **The boot screen.** While those services start, the app shows a pixel-art VHS cassette, the owner's drawing (made with ChatGPT) with OSD/OS on its label (`assets/images/cassette.png`, drawn by `views/Components/VhsCassette.qml`): its reels turn, and the tape winds off the left reel onto the right one as the progress bar fills, plus a line per service (`[ OK ] WI-FI`, …). It ends with a check that the network is actually online. The startup module opens once it is done, so modules that need the network find it ready. No key does anything while it is up but Ctrl+Q, which quits, and so powers the Pi off.
- **The menus' QML compiled ahead.** The app's QML is compiled into the QML cache of the user it runs as while the image is built (`osdos --compile-qml`, in `stage-osdos/01-app`), so that its first start doesn't compile it before the menus can be drawn. The cache is kept by each file's path and time: the start after an update compiles what its first screen needs, and the app then compiles the rest of the new version's QML in the background, at the lowest priority and never while a video or a game plays, so that the pages opened later don't wait for it. What the GPU compiles (its shaders) can't be made ahead, with no GPU in the build: the first start still does that.
- **A quiet boot.** There is no rainbow splash, no one-second firmware delay (`boot_delay=0`) and no kernel text, logo or cursor on `tty1`.
- **USB sticks polled every millisecond.** `usbhid.jspoll=1` in `cmdline.txt` has the kernel read USB joysticks and pads (an arcade stick's encoder) every millisecond, rather than at the 8 or 10 ms many ask for. A device that misbehaves at that rate works again with it taken out ([Troubleshooting → Arcade](https://github.com/mehmetraif/OSD-OS/wiki/Troubleshooting#arcade)).
- **Less running.** The image has:
  - no apt, man-db, e2scrub or dpkg-backup timers (they wake the SD card at random times, mid-movie included);
  - no `fstrim.timer`, whose weekly trim of the card, caught up soon after a boot that missed it, can hold its writes for seconds as a game starts. To trim by hand: `sudo fstrim -av`;
  - no cron;
  - no swap on the card. Raspberry Pi OS's `rpi-swap` makes compressed swap in RAM (zram) and, by default, a swap file on the card beside it, which idle pages are written back to on a timer. The image keeps zram alone (`/etc/rpi/swap.conf.d/osdos.conf`: `Mechanism=zram` under `[Main]`), and `rpi-swap` deletes a swap file left there. `swapon --show` lists `/dev/zram0` only;
  - no Raspberry Pi Connect agent.

  cloud-init applies Raspberry Pi Imager's settings on the first boot and is then switched off, because otherwise its stages delay every boot.
- **The streaming modules' browser is included.** Chromium with Widevine and the `cage` kiosk compositor, for the Netflix and Prime Video modules, which open each service's own player full screen, and for YouTube's sign-in; `wtype` closes the browser cleanly when BACK is held. They add about 400 MB; build with `OSDOS_STREAMING=0` to leave them out.
- **YouTube works out of the box.** The image has yt-dlp and Deno, the JavaScript runtime yt-dlp needs to play YouTube's videos ([its EJS notes](https://github.com/yt-dlp/yt-dlp/wiki/EJS)).
  - yt-dlp is its latest nightly build, the channel its own README recommends: YouTube changes often, and a yt-dlp a few weeks old soon stops finding videos.
  - It lives in the app's data directory (`~/.local/share/OSD-OS/bin/yt-dlp`), where the app looks first, and replaces itself with the newest build two minutes after each boot and once a day (`osdos-yt-dlp-update.timer`), while the YouTube module is on or a playlist has a YouTube video, and as the YouTube module opens, which waits for it before the first search or video where the copy is two weeks old or more; a run is skipped while an arcade game plays. A check is one small request to GitHub. Without a connection within five minutes, it waits for the next run; one that fails is tried again every ten minutes, five times in all.
  - yt-dlp's build is a zip of Python sources, and Python compiles nothing it imports from a zip once and for all: every run (each YouTube video, search and Info Screen) would parse and compile them again, about a second and a half on a Pi 4. So the image's copy carries its bytecode (`/usr/lib/osdos/yt-dlp-compile`, run as the image is built and after each update): a `.pyc` beside every `.py`, compiled by the image's Python with hash-based invalidation that skips the look at the source. The sources stay, for another Python and for `--update`, which writes each new build over the file; the zip is about 8 MB instead of 3. The rebuild is all or nothing (a folder beside the file, a check that the new zip runs, then a rename): on any failure the file stays as it was, sources only, and still runs.
  - The file never changes under a yt-dlp that runs from it. Python reads a zip's index as the process starts and opens the file again by its path for each later import, and yt-dlp imports most of its modules as it needs them, so a file replaced while mpv's hook, a search or the Info Screen runs from it fails that process at its next import (`bad local file header`): the video doesn't start, or the search fails. So the update (`yt-dlp-compile --update`, the unit's one step) runs `--update` on a copy beside the file, compiles the copy and checks that it runs, and puts it in the file's place by one rename once no process's command line names the file, looked for each second for up to ten minutes. Still in use then, the copy stays as the spare (`.yt-dlp-ready`), which the next run puts in place without downloading or compiling again. With nothing new and the file compiled already, nothing is swapped. A copy left by a run cut short is removed by the next; the folder never holds more than one.
  - ffmpeg comes with them, for the Playlists module's offline playlists: above 360p YouTube sends a video's picture and sound apart, and ffmpeg puts a download back together.
  - They add about 90 MB; build with `OSDOS_YOUTUBE=0` to leave them out.
- **MAME for arcade games.** Debian's MAME (0.276) and its data, among which the hiscore plugin that keeps the games' high scores, for the Arcade module, which plays the ROM sets copied into `Games/Arcade` on the card's OSD-OS partition ([Arcade](https://github.com/mehmetraif/OSD-OS/wiki/Arcade)). They add about 450 MB with what they depend on.
  - The module's second engine comes with them, for RetroAchievements' high scores and online play: Debian's RetroArch (about 200 MB more), for its assets and libraries, and OSD/OS's own build of the same version, which the games play in (`/opt/osdos/lib/osdos/retroarch`): built with TLS, so RetroAchievements' password and token go over https, to a server whose certificate is checked, where Debian's sends them over plain HTTP ([BUILDING.md → RetroArch with TLS](../BUILDING.md#retroarch-with-tls)). FinalBurn Neo, the core it plays the games with, and OSD/OS's own core for Cave's CV1000 games on the local network come with the app, in `/opt/osdos/lib/osdos/`, with FinalBurn Neo's list of arcade games and its licence in `/opt/osdos/share/osdos/fbneo/` ([BUILDING.md → FinalBurn Neo's cores](../BUILDING.md#finalburn-neos-cores)). So does TAD reComp's libretro core, for TAD Corporation's boards played from your own dumps, `/opt/osdos/lib/osdos/tadrecomp_libretro.so`, with its licence in `/opt/osdos/share/osdos/tadrecomp/` ([BUILDING.md → TAD reComp's core](../BUILDING.md#tad-recomps-core)). They are built from the commits `scripts/engines.env` names, as in every package of OSD/OS, and the image's MAME and RetroArch are the versions it names: every machine plays with the same engines.
  - For CPS-2 Recomp's games, which the Arcade downloads from their own release (none of them is on the image), Mesa's Vulkan driver (`mesa-vulkan-drivers`, v3dv for a Pi 4's and a Pi 5's GPU, with the Vulkan loader; some 11 MB to download, 71 MB installed), which they draw with through SDL_GPU, and OSD/OS's own SDL 3, which comes with the app (`/opt/osdos/lib/osdos/libSDL3.so.0`): built with KMS/DRM, which the games' own SDL lacks, so that they draw on the console with no desktop, as MAME does ([BUILDING.md → SDL 3 for CPS-2 Recomp's games](../BUILDING.md#sdl-3-for-cps-2-recomps-games)). The build loads that SDL once in the image and checks that v3dv is there.
  - Build with `OSDOS_ARCADE=0` to leave them all out.
- **Menu music in any format.** FluidSynth with a small General MIDI SoundFont (TimGM6mb, about 6 MB) plays a theme's or your own MIDI file, and openmpt123 a tracker's module mpv can't play itself (XM, MOD, S3M, IT).
- **Films go on the card.** On the first boot the system keeps 16 GiB of the card (8 on one smaller than 32 GB), and the rest becomes a partition of its own in exFAT, labelled **OSD-OS**, which Windows and macOS open too. Local Files opens its **Movies** folder, and offline playlists download into it. See [Films on the card](#films-on-the-card).
- **USB drives mount by themselves.** A USB stick or disk plugged in is mounted read-only and shows up in Local Files under its label. See [USB drives](#usb-drives).
- **Bluetooth switches on from the app.** Bluetooth is unblocked (`rfkill unblock bluetooth`) as bluetoothd starts, so Settings → Network → Bluetooth's switch is the only one. (The user the app runs as is in the `bluetooth` group, as with `install.sh`.)
  - bluetoothd runs without the profiles for sound, networking and the rest that nothing on the image uses (`/etc/systemd/system/bluetooth.service.d/osdos-noplugin.conf`: the packaged unit's own `ExecStart` with `--noplugin=a2dp,avrcp,network,sap,bap,bass,mcp,vcp,micp,ccp,csip,asha,midi`), so less of BlueZ answers a device in range. Keyboards, gamepads and remotes pair as before: their HID profiles (`input`, `hog`), battery and device information stay. OSD/OS plays no sound over Bluetooth. A unit whose `ExecStart` the build can't read is left as it is.
  - Raspberry Pi OS starts every radio blocked, so that Wi-Fi stays off until its country is set (`rfkill.default_state=0`), and then unblocks Bluetooth only on the adapters pi-gen knows by device path. The Pi 4 this was found on wasn't one of them: its adapter stayed blocked, and BlueZ couldn't turn it on.
- **Wi-Fi without power saving.** The Pi's Wi-Fi driver (`brcmfmac`) sleeps between packets unless told not to, and wakes for each one: latency spikes, a fraction of the throughput and connections that drop, which a LAN game feels as a stutter, a stream as a buffer run dry and SSH as a pause. A box on the mains has nothing to save, so NetworkManager is told to keep it awake (`/etc/NetworkManager/conf.d/osdos-wifi-powersave.conf`: `wifi.powersave = 2`) for every connection that keeps the default, those Imager, `network-config` and `nmcli` make among them; the connections Settings → Network → Wi-Fi and OSD/OS Setup make say so themselves (`powersave=2`), so `nmcli connection show` shows it on them. `iw dev wlan0 get power_save` says `off` once connected.
- **A network game's packets go first.** On Wi-Fi a packet waits for the air in one of four queues, picked by its DSCP mark, and a game's are unmarked: best effort, behind a film streaming to the next room. `osdos-netplay-priority.service` has nftables mark RetroArch's netplay and the recomp engines' LAN games on the local network CS4 (`/usr/lib/osdos/netplay-priority.nft`: TCP to and from port 55435, UDP to and from port 7845, at the private networks' addresses), which Wi-Fi sends from its video queue. Each machine marks what it sends, so a packet is ahead only when the machine that sent it marks: a Windows PC marks only under the QoS policy [INSTALL.md → On Windows](../INSTALL.md#on-windows-x64) gives, and without it what it sends a Pi waits as best effort. Roaming is left as Raspberry Pi OS has it: nothing on the image sets `brcmfmac`'s `roamoff`, NetworkManager's background scanning or a connection's BSSID. Whether the radio searches for access points during a game, and how often, isn't known yet: after each network game over Wi-Fi, OSD/OS's log says how many scans and roams the system saw, with the band and the signal at the start and the end (`arcade: system during the game:`, [The game's socket](https://github.com/mehmetraif/OSD-OS/wiki/The-OSD-OS-Image#the-games-socket)). Scans the radio's firmware makes by itself, without telling the kernel, don't show there.

- **Only the network the Pi is connected to can connect to it.** Every listener on the Pi answers on every address, IPv4 and IPv6: SSH when it is on, a LAN game's host (RetroArch's netplay on TCP and UDP 55435, with no password, and the seats OSD/OS gives on UDP 55436), avahi. With a global IPv6 address behind a router that doesn't filter, a forwarded port, a DMZ or a public IPv4 address, they would answer the internet too. `osdos-firewall.service` loads `/usr/lib/osdos/firewall.nft` before the network comes up (`network-pre.target`): a table of its own, `inet osdos_firewall`, whose input chain drops what nothing takes. It takes answers to what the Pi sent (DNS, NTP, updates, streams, the media servers, an online game through its relay), the loopback, ICMP and ICMPv6 (neighbour discovery and router advertisements), a DHCP or DHCPv6 server's answer, and, from the network it is connected to, SSH (TCP 22, and the port sshd's configuration names), LAN Play (TCP 55435 and 55436, UDP 55435, 55436 and 7845), mDNS (UDP 5353) and IGMP, where that is of a home network's kind (10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16, fc00::/7), and from link-local addresses. `osdos-firewall-networks.service` tells the rules which network that is, from the routes, and again at each change; `/etc/osdos-firewall-networks` has the line `home` for every network of those kinds (Settings' **Home Networks**), and lines of the user's own for a VPN's network or another, and for a port of a program of theirs (`tcp 8080`). ICMP redirects are dropped. What else listens on the Pi isn't reached from anywhere. A LAN game's room query is a broadcast, whose unicast answers connection tracking doesn't match: they are taken by the port they come from (UDP 55435 and 55436). `tests/firewall_test.sh` holds the ports against those the app uses. Nothing is forwarded (the Pi shares no connection and makes no hotspot), so there is no forward chain. Settings → System → **Firewall** turns it off and on ([The OSD/OS image → Firewall](https://github.com/mehmetraif/OSD-OS/wiki/The-OSD-OS-Image#firewall)). OSD/OS starts whether it loads or not; without nft it doesn't run.
- **`osdos.local` by IPv4.** avahi publishes and answers over IPv4 alone (`/etc/avahi/avahi-daemon.conf`: `use-ipv6=no`, `publish-aaaa-on-ipv4=no`), so the name never leads a computer to the Pi's global IPv6 address, which the firewall refuses. On a network with IPv6 alone, `osdos.local` doesn't resolve: use the address in Settings → System → System Information. Wide-area DNS-SD is off (`enable-wide-area=no`): nothing here uses it.
- **A game over the cable stays on the cable.** With a cable and Wi-Fi both up, Linux by default answers for the cable's address on Wi-Fi too, so another machine can send a game meant for the cable to the Pi's Wi-Fi. `/etc/sysctl.d/90-osdos-arp.conf` has each interface answer only for its own address (`net.ipv4.conf.all.arp_ignore = 1`, `arp_announce = 2`). Wi-Fi stays connected beside the cable, as the way out should the cable go.

A manual install gets Wi-Fi without power saving and the game's marking as well: `install.sh` writes the image's own files for them, which the release's tarball carries (`share/osdos/system`), checked against GitHub's SHA-256 with the rest of it. It installs the firewall too, and asks whether to turn it on, as that system is its owner's, who may run services on it: those that answer the network then are named in `/etc/osdos-firewall-networks` and stay reachable from it. Settings → System → **Firewall** changes it later. Everything else (the launcher, in-app updates, Exit to Terminal, the data directory in `~/.local/share/OSD-OS`) is the same as a manual install. The launcher, stop helper and terminal unit are taken from `scripts/install.sh` at build time. So are the five sockets through which the stop helper, as root, writes Display Output's At Next Start, sets the Wi-Fi country, names the device, sets the time zone, the keyboard, whether SSH runs and whether the firewall is on, and gives an arcade game the CPU at full speed for its length (`osdos-display.socket`, `osdos-wifi.socket`, `osdos-name.socket`, `osdos-system.socket`, `osdos-game.socket`), and the polkit rule that lets the user the app runs as use NetworkManager for Settings → Network → Wi-Fi (`/etc/polkit-1/rules.d/50-osdos-networkmanager.rules`). Run on the image, `install.sh` leaves the image's own `osdos.service` as it is, with its user, and brings the app, the launcher and those helpers up to date.

## Flashing

1. Download the image from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest), `OSD-OS-<version>-raspberry-pi.img.xz` (or take the `.img.xz` out of the zip an OS image workflow run's artifact comes in). From a terminal, `curl -fsSL https://osdos.tv/get.sh | sh -s -- image` downloads it into the current folder and checks it against the SHA-256 GitHub keeps for it (`iex "& { $(irm https://osdos.tv/get.ps1) } image"` in Windows PowerShell). In Raspberry Pi Imager, choose **Use custom** and pick it.
2. Raspberry Pi Imager 2 skips OS customisation for an image chosen with **Use custom**: it can't tell which kind the image takes. [OSD/OS Setup](#osdos-setup) takes its place, and does more: the device's name, Wi-Fi, `pi`'s password, SSH, the firewall, the time zone, the keyboard, the display output and OSD/OS's own settings, chosen on a page and copied to the card as one file. Imager's own customisation is still there through a local manifest, one that gives the image `"init_format": "cloudinit-rpi"` ([Imager's notes on it](https://github.com/raspberrypi/rpi-imager/tree/main/doc/local_json)). Imager 1 seems to apply it, but on Trixie its settings never take effect. Without either, Wi-Fi can be set up by hand: before the first boot, add it to `network-config` on the boot partition, following the example in that file. With Ethernet there is nothing to do.
3. The image's own user is `pi` (or whatever `FIRST_USER_NAME` was at build time), and the app runs as that user. Logging in is only needed for Exit to Terminal or SSH:
   - If the image was built with a password (`FIRST_USER_PASS`), you can log in as `pi`. The OS image workflow takes it from the repository secret `OS_FIRST_USER_PASS`, if there is one.
   - If it was built without one, the `pi` account has no password to log in with. Exit to Terminal then logs `pi` in by itself: whoever is at the keyboard could take the card out anyway. That shell has no root, though: `sudo` asks for the password `pi` doesn't have. It always asks: the build removes pi-gen's passwordless rule and stops at any `NOPASSWD` left, and the first boot takes it out of the rule cloud-init writes for Imager's users. For `sudo`, give `pi` a password on [OSD/OS Setup](#osdos-setup), or build the image with one. SSH needs an image built with `ENABLE_SSH=1` and a key (`PUBKEY_SSH_FIRST_USER`): a key alone doesn't turn it on. Or OSD/OS Setup, which turns SSH on with a password or keys, or Imager's customisation, which can turn it on with the user it creates. Settings → System → **SSH** then turns it off and on again on the device, with the password or keys those gave.

### OSD/OS Setup

[OSD/OS Setup](https://osdos.tv/setup/) is a page, published from `site/setup/` on the repository's GitHub Pages at `osdos.tv` (the website's root, `site/`, is OSD/OS's landing page), where what a card starts with is chosen before it goes into the Pi: first what it goes into, a TV or an arcade cabinet, then the display output, the device's name, Wi-Fi and its country, `pi`'s password, SSH and its keys, the firewall, the time zone, the keyboard, every setting of OSD/OS itself, with the chosen theme's main menu and Arcade screen shown as the app draws them, and the Arcade's RetroAchievements account. It runs in the browser, and nothing typed on it leaves the browser. It gives `osdos-setup.json`, or a zip with it and the chosen display output's `osdos-display.txt`:

1. Flash the image, then take the card out and put it back in: the computer shows the boot partition as **bootfs**. The PC image's USB stick has a **bootfs** too ([The PC image](#the-pc-image)), where the file goes the same way.
2. Copy `osdos-setup.json` there. With a display output chosen, also copy `osdos-display.txt` over the one there, so that a CRT has its picture from the first start.
3. Start the Pi. `/usr/local/sbin/osdos-setup` applies the file in two stages:
   - `osdos-setup-app.service`, before the app starts, takes the file off the boot partition at once (root's alone from then on, in `/var/lib/osdos-setup`; on the partition it is overwritten with zeros before it is deleted, so that its passwords don't stay in the free space, as far as the SD card's controller lets them go) and sets what the app reads as it starts: its settings and the RetroAchievements account.
   - `osdos-setup.service`, once the app is on screen, sets the rest while the boot screen shows **SETTINGS** (`[ OK ]` when all of it was set, `[FAIL]` when anything wasn't), overwrites the pending copy with zeros and deletes it (as each earlier copy was overwritten once a new one replaced it), then writes `osdos-setup.log` on the boot partition: what was done, and why anything wasn't. A display output that changes restarts the Pi once.

A cabinet's file (**Arcade Cabinet** on the page) starts on the Arcade screen: its Start On is the Arcade, which is turned on with it. The page also puts the TV / Movie settings out of sight (a switch shows them) and lists the JAMMA outputs first.

Each part is applied on its own, and one that can't be leaves the rest to go ahead:

- the device's name, the Wi-Fi country and the display output through the stop helper, as Settings does it (`osdos-stop device-name`, `wifi-country` and `next-start`), the Pi 5's SCART RGB line included; an output the Pi the card is in hasn't (one chosen for another) is left as it is;
- Wi-Fi as a NetworkManager connection (`/etc/NetworkManager/system-connections/osdos-setup-*.nmconnection`), joined as the network starts. With its country set, Wi-Fi is switched on for NetworkManager too: an image built without a country starts with it off;
- `pi`'s password as the page hashed it (SHA-512 crypt with 100,000 rounds, worked out in the browser), with `chpasswd -e`;
- SSH turned on or off with `systemctl`, its keys added to `pi`'s `~/.ssh/authorized_keys`, and password login on or off in `/etc/ssh/sshd_config.d/00-osdos-setup.conf`, the first of sshd's drop-ins. The page's **Password Login** starts off, and a password it sets has 8 characters at least and isn't one of the first anyone guesses (the page checks it: the card only sees its hash). Password login only with `pi`'s password set in the same file, never over the one an image was built with, which every card of it shares; and SSH never without a key or that password to log in with. Settings → System → **SSH** later turns the service on or off on the device (`osdos-stop system-setting`, `ssh on` or `ssh off` and nothing else: `systemctl enable` and `start`, or `disable` and `stop`), and leaves the password, the keys and the drop-in as the card wrote them; the next card's SSH setting wins over it. Turned on, it says when nobody could sign in yet (**No way in yet: give a key, or a password with Password Login, on OSD/OS Setup**): no key, and no password that logs in, `pi` having none in `/etc/shadow` or sshd taking none (its effective `PasswordAuthentication no` without keyboard-interactive through PAM, from `sshd -T` or else its files), which is all the helper answers;
- the firewall on or off through the stop helper, as Settings → System → **Firewall** has it done (`osdos-stop system-setting`, `firewall on`, `firewall home` or `firewall off`), after SSH, and only when the file says which (`system.firewall.enabled`, with `networks: "home"` for every home network): a card for a network on other addresses (public ones, a carrier's `100.64.0.0/10`) can turn it off before anything has to reach the Pi. The log says `Firewall: on`, `Firewall: on, for every home network` or `Firewall: off`, or why not (the helper's reason; on a card whose helper is older than the firewall, that its system can't set it);
- the time zone with `timedatectl`, the keyboard with `raspi-config`;
- OSD/OS's settings merged into its `config.json`: what the file doesn't name stays as it is;
- the RetroAchievements account handed to the app (`~/.local/share/OSD-OS/arcade/retroachievements-setup.json`, `pi`'s alone), which keeps the Web API key and has RetroArch sign in with the password, as Settings' Sign In does, once the network is up. The file goes once RetroAchievements has answered or a game has had the password.

sshd's own rules are the image's, in `/etc/ssh/sshd_config.d/90-osdos.conf`, read after OSD/OS Setup's drop-in and cloud-init's, whose settings win (sshd keeps the first value it reads): no password login unless a card or Raspberry Pi Imager's customisation turns it on (or an image built with `ENABLE_SSH=1`, a `FIRST_USER_PASS` and not `PUBKEY_ONLY_SSH=1`), no keyboard-interactive, no root, only the users of the `sudo` group (`pi`, and Imager's), three tries a connection, 20 seconds to sign in, and unauthenticated connections limited (`MaxStartups 3:50:10`). So Settings → System → **SSH** turned on with no card's password login lets keys alone in, never the password every card of an image built with one shares. `sudo sshd -T | grep -i -e passwordauth -e allowgroups -e maxauthtries` shows what sshd takes. A Pi set up with `install.sh` keeps its sshd as its owner has it.

`pi`'s own files are read and written by the applier run again as `pi`, never by root. A file it can't read is deleted, its passwords with it, and the log says why. What a start cut short (a power cut) leaves in `/var/lib/osdos-setup` is applied at the next. A file can go on a card that has already started too: it is applied at the next start. Like the files Raspberry Pi Imager's customisation leaves there, it is read from the boot partition, which anyone with the card can write, and until the card takes it, it holds the Wi-Fi and RetroAchievements passwords as they were typed (`pi`'s only as a hash): keep it to yourself. Set a thing in one place only, here or in Imager's customisation: Imager's time zone and keyboard are applied after these on the first start.

The page's **Import** reads a file it made back, to change it, or OSD/OS's own `config.json` for its settings; what the page doesn't have is left out, and it says what a file sets that gets one into the card (a password, SSH, its keys). The rows it offers come from the app itself (`scripts/build-site.py`: the modules' manifests, the display presets, the themes and skins, and Settings' own rows in `site/setup/schema-extra.json`), and `tests/site` checks them against `views/Settings.qml` and `Main.qml`. Its preview is the main menu and the Arcade screen drawn live as the app lays them out, with the app's own shaders (`shaders/`) running in the browser on WebGL 2. The website workflow (`.github/workflows/pages.yml`) builds, tests and publishes it from `main`, with the landing page.

OSD/OS on a computer (Windows, a Mac, the AppImage, Raspberry Pi OS with `install.sh`, a BSD) takes the page's settings too, its own and the RetroAchievements account: pasted in Settings (**Copy for a computer** on the page, then Settings → System → Paste OSD/OS Setup), or from `osdos-setup.json` in its data folder or beside it at the next start ([INSTALL.md](../INSTALL.md)). The rest is a card's alone.

### Films on the card

The first boot splits the card: the system keeps 16 GiB, or 8 GiB on a card smaller than 32 GB (`OSDOS_ROOT_SIZE` sets another size), and the rest becomes a partition of its own in exFAT, labelled **OSD-OS**. Windows and macOS open exFAT, so:

1. Quit OSD/OS (it powers the Pi off) and take the card out.
2. In the computer's card reader the card shows up as two drives, **bootfs** and **OSD-OS**. Copy films into the **Movies** folder on **OSD-OS** (made there from the first boot on), in folders if you like.
3. Windows also offers to format the system's partition, which it can't read. Always say no (**Cancel**): formatting it erases the system.
4. Put the card back in the Pi. Local Files opens the **Movies** folder on **OSD-OS** (`/media/OSD-OS/Movies`) until its Media Directory setting names another folder.

Arcade games go on it too, beside **Movies**, so they never show among the films: the Arcade module plays the MAME ROM sets in a **Games/Arcade** folder on it, which it makes the first time it opens, or which you can make on the computer ([Arcade](https://github.com/mehmetraif/OSD-OS/wiki/Arcade)).

The Pi writes to it too: the Playlists module downloads its offline playlists' videos into a **Playlists** folder in **Movies** (its Download Folder setting can name another), each video once, flushed to the card as it completes. Switching the Pi off at the wall in the middle of a download can still leave the partition untidy, so it is checked (`fsck.exfat`) before it is mounted when it is: `osdos-media-check.service` reads the VolumeDirty flag exFAT keeps in its boot sector while it is written to, and checks only when that is set or the boot sector isn't exFAT's, so a clean card no longer pays a full check at every boot before the app starts. Whatever goes wrong in the check, the partition is mounted as before; `journalctl -b -u osdos-media-check` says what it found. Nothing on it can run (it is mounted `noexec`): it only ever holds media, and anyone with the card can write it. A card flashed with an earlier image mounts it read-only (`ro` in `/etc/fstab`), where offline playlists' downloads fail with the folder named as the reason: flash the new image, or change `ro` to `rw,noexec,nosuid,nodev` (and the last `0` to `2`) on the film partition's line (`/media/240-MP`, as those images named it).

### USB drives

A USB stick or disk plugged into the Pi is mounted by itself, read-only, under `/media/usb`, in a folder named after its label, and Local Files lists it at the top of its tree as `USB: <label>`. Pulled out, its folder goes, and so does its row.

- **Read-only**, so a drive can be pulled out at any moment, mid-film included, with nothing on it half written. A file system with a journal (ext4, XFS, btrfs) is mounted without replaying it, which would write to the drive.
- **File systems:** FAT32, exFAT, NTFS (the kernel's `ntfs3`, or `ntfs-3g` where that is missing), ext2/3/4, HFS+ (a Mac's), XFS, btrfs, F2FS, and ISO 9660 and UDF (a disc in a USB drive). Their files belong to the user the app runs as, as the film partition's do. Nothing on a drive can run (`noexec`).
- **Two drives with one label:** the second is named after its device too (`KINGSTON (sdb1)`).
- **Never the system's own:** a partition already mounted (what `/etc/fstab` mounts, the card's OSD-OS partition) or on the disk the system boots from (a USB disk it boots from) is left alone.
- **How:** a udev rule (`/etc/udev/rules.d/99-osdos-usb-mount.rules`) starts `osdos-usb-mount@<device>.service` as a drive's partition comes; it runs `/usr/lib/osdos/usb-mount`, and stops, unmounting the drive, as it goes. `journalctl -u 'osdos-usb-mount@*'` says what each drive was mounted as, or why it couldn't be.
- A manual install (`scripts/install.sh`) doesn't do this: Raspberry Pi OS Lite mounts nothing by itself. Local Files still lists a drive mounted under `/media` some other way.

A card with less than 2 GiB to spare past the system gets no film partition, and the system takes all of it, as Raspberry Pi OS does. The system's part holds the Arcade's downloaded engines, some of them over a gigabyte: a card flashed with OSD/OS 0.0.60 or earlier keeps the 8 GiB it was split with, and only flashing it again makes that bigger. Where it is short, the engines' programs are kept packed ([ARCHITECTURE.md](../ARCHITECTURE.md)). The split replaces Raspberry Pi OS's first-boot resize (`raspberrypi-sys-mods`' `resize_early`, overridden in `/etc/initramfs-tools/scripts`), so it happens once, on a freshly flashed card. The disk keeps the identifier `cmdline.txt` and `/etc/fstab` find the partitions by (`PARTUUID`): pi-gen writes a few bytes of boot code into the image's MBR, without which `parted` in the initramfs gives the disk a new one as it changes the partition table. A first boot cut short between making the film partition and formatting it leaves the partition blank, and the next boot formats it, but only when `blkid` (which the initramfs carries for this) finds no file system on it at all: one with a file system of any kind, or one it can't read, is left as it is.

### Display output: HDMI, composite or SCART

**Settings → Screen → Display Output** switches where the picture goes, among the outputs the Pi has: OSD/OS reads the board's model and offers only those.

| Output | Preset (`osdos-display-….txt`) | Pi 3 | Pi 4 | Pi 5 |
|---|---|---|---|---|
| HDMI, resolution auto-detected, 1080p at 60 Hz at most (the default) | `hdmi` | ✓ | ✓ | ✓ |
| HDMI at a 4:3 mode of VESA's, for a 4:3 monitor or a PC's CRT through an HDMI to VGA adapter | `hdmi-640x480`, `hdmi-800x600`, `hdmi-1024x768`, `hdmi-1152x864` (75 Hz), `hdmi-1280x960`, `hdmi-1400x1050`, `hdmi-1600x1200` | ✓ | ✓ | ✓ |
| Composite NTSC / PAL, 4:3: the AV jack, or a Pi 5's TV pads | `crt-ntsc`, `crt-pal` | ✓ | ✓ | ✓ |
| Composite NTSC / PAL from a Pi 5's GPIO pins | `crt-gpio-ntsc`, `crt-gpio-pal` | | | ✓ |
| SCART RGB on the GPIO pins, NTSC timing (480i) / PAL timing (576i) | `scart-rgb-ntsc`, `scart-rgb-pal` | ✓ | ✓ | ✓ |
| The same with square pixels: 480i at 640 across, 576i at 768 | `scart-rgb-480i-640`, `scart-rgb-576i-768` | ✓ | ✓ | ✓ |
| SCART RGB on the GPIO pins, 240p at 720 or 320 across / 288p at 720 or 384 | `scart-rgb-240p`, `scart-rgb-240p-320`, `scart-rgb-288p`, `scart-rgb-288p-384` | ✓ | ✓ | |
| A JAMMA arcade cabinet through a Raspberry Pi to JAMMA board in RGB-Pi's layout, 240p: its picture, sound and controls | `jamma-240p` | ✓ | ✓ | ✓ |
| The same board in a 15 kHz monitor's other modes: 240p 320 across (Native) or 1920 (Super), 288p 720, 384 or 1920 across | `jamma-240p-native`, `jamma-240p-super`, `jamma-288p`, `jamma-288p-native`, `jamma-288p-super` | ✓ | ✓ | ✓ |
| The same board, interlaced: 480i at 720 or 640 across, 576i at 720 or 768 | `jamma-480i`, `jamma-480i-640`, `jamma-576i`, `jamma-576i-768` | ✓ | ✓ | |
| The same board for a medium resolution (25 kHz, 496×384 or 512×384) or VGA (31 kHz, 640×480, 720×480 or, at 50 Hz, 720×576) monitor, or a tri-sync one | `jamma-25k`, `jamma-25k-512`, `jamma-31k`, `jamma-31k-480p`, `jamma-31k-576p` | ✓ | ✓ | ✓ |

HDMI goes to 1080p at 60 Hz at most: a 4K TV would take a Pi 4 to 2160p at 30 Hz, where the menus, videos and games run at 30 frames a second, and a Pi 5 to 2160p, four times the pixels for a picture that is 1080p or less underneath. A Pi 4's firmware is offered no mode above 1080p60's pixel clock (`hdmi_pixel_freq_limit=148500000`); a Pi 5's launcher asks the HDMI display connected for `1920x1080@60` when it has that size (`# osdos-mode:` in the preset), for OSD/OS's screen and mpv's videos. A display without 1080p keeps the mode it gets ([Display Output → HDMI](https://github.com/mehmetraif/OSD-OS/wiki/Display-Output#hdmi)).

The Pi reads its display settings only as it powers on, so the switch is a restart:

1. Choose the kind of output, then its mode, then **Switch and Restart**, **At Next Start** or **Switch and Power Off**. OSD/OS writes that preset over `osdos-display.txt` on the boot partition (as root, through its stop helper `osdos-stop`: no `sudo`), and reboots, or stays on as it is until the next start, or powers off. The last two are for a screen that isn't here yet, as a JAMMA cabinet's.
2. On the new output it asks **Keep this display output?** first, over the boot screen. **Keep** keeps it. Without an answer within 30 seconds (a screen that shows nothing, a TV that can't show that standard), it goes back to the output before, restarting again, and says so.

From any computer, copy a preset over `osdos-display.txt` on the boot partition (the FAT one, **bootfs**), the way to put a card right that shows nothing. On a Pi 5 a SCART RGB preset also needs its composite sync: the line `options drm_rp1_dpi force_csync=1` in `/etc/modprobe.d/osdos-display.conf` (the setting writes it).

Only the Pi 4's HDMI and composite have been tested. The other outputs are starting points, there for the keep-or-go-back to fall back on:

- **Pi 4**: one output is on at a time. Its composite turns HDMI off, as Raspberry Pi's firmware does with `enable_tvout=1`, and so does its RGB, whose timing is the firmware's (`dpi_timings`). Should its 480i or 576i not hold, 240p and 288p are progressive (the menus then have half the lines).
- **JAMMA (Pi 3, Pi 4 and Pi 5)**: a Raspberry Pi to JAMMA board in RGB-Pi's layout (RGB-Pi's JAMMA board, Crown Arcade's) takes the picture in DPI "mode 6", not the VGA666's, so it has a preset of its own. It turns on I2C on GPIO 0 and 1, where `osdos-jamma.service` reads the board's two MCP23017s and plays the cabinet's joysticks and buttons as two gamepads ([Controls](https://github.com/mehmetraif/OSD-OS/wiki/Controls#a-jamma-cabinet)). On a Pi 4 or a Pi 3, whose DPI is the same firmware's, it moves the sound to GPIO 18 and 19, the board's amplifier. On a Pi 5 the DPI is the kernel's, set up as RGUI-Pi has it, on pins that leave GPIO 0 and 1 to I2C (`osdos-jamma-dpi`, an overlay the image compiles); a Pi 5's sound can't reach the amplifier, so it goes through a USB sound card (Settings → Sound → Audio Output). Its DPI interlaces only with GPIO 1, the board's I2C, so 480i and 576i are a Pi 4's or a Pi 3's. Every JAMMA preset reads the controls and leaves the sync to the board; their timings are Recalbox RGB JAMMA's and Switchres' for the same layout, VESA's for 31 kHz. The 25 and 31 kHz modes are for a monitor that takes them: too high a scan rate can damage a 15 kHz one, so OSD/OS says so before it switches, and the keep-or-go-back brings the old mode back in 30 seconds.
- **Pi 5**: it may keep HDMI on beside a CRT. The preset names the output OSD/OS and its videos use (`# osdos-output:` in it) and the mode (`# osdos-mode:`), whose lines make composite NTSC (480) or PAL (576): its composite chip takes the standard from them. At boot the launcher waits up to ten seconds for that composite or DPI output to register (it may come after HDMI's); should it never come, the launcher takes the first display connected instead, and logs why (`the display preset's … output never appeared`). Its RGB is the kernel's (`vc4-kms-dpi-generic`), 480i and 576i as Raspberry Pi added them in 2025, with the composite sync SCART needs made on GPIO 1. Netflix and Prime Video's browser picks a screen of its own.

#### The cables

GPIO pins carry 3.3 V and take nothing more: SCART's 5 V and 12 V must never reach them.

**Composite to SCART (or RCA).** On a Pi 4 (and 3), the AV jack carries the picture and the sound (a 4-pole plug, as camcorder cables have, wired in this order):

| Pi AV jack | SCART pin |
|---|---|
| Tip: left audio | 6 (audio in, left) |
| Ring 1: right audio | 2 (audio in, right) |
| Ring 2: ground | 4 (audio ground), 17 (video ground), 21 (shield) |
| Sleeve: composite video | 20 (video in) |

A Pi 5 has no AV jack: its composite comes from the two pads by HDMI 1 (J7, the picture and ground) and needs wires or a pin header soldered on, to SCART pin 20 and 17. It has no analog audio either: a USB sound card gives SCART pins 6 and 2 their sound, chosen in **Settings → Sound → Audio Output**. The **GPIO composite** of a Pi 5 is an 8-bit code on GPIO 4 (lowest bit) to 11, for a DAC to turn into the picture: the pads are the simpler way.

**SCART RGB on the GPIO pins** (Pi 4, Pi 5), in the layout of the VGA666 board, which the presets use:

| GPIO (header pin) | Signal | SCART pin |
|---|---|---|
| 16–21 (36, 11, 12, 35, 38, 40) | red, 6 bits, GPIO 21 the highest | 15 (red), ground 13 |
| 10–15 (19, 23, 32, 33, 8, 10) | green, 6 bits, GPIO 15 the highest | 11 (green), ground 9 |
| 4–9 (7, 29, 31, 26, 24, 21) | blue, 6 bits, GPIO 9 the highest | 7 (blue), ground 5 |
| 1 (28), Pi 5 | composite sync | 20 (through 680 Ω), ground 17 |
| 2 and 3 (3, 5), Pi 4 | vertical and horizontal sync, negative | joined into a composite sync, negative as SCART's: two diodes (cathodes to GPIO 2 and 3), their anodes pulled up to 3.3 V by 470 Ω, then 330 Ω to pin 20; or a 74HC86 powered from 3.3 V (at 5 V it can't read the GPIO's 3.3 V), as XNOR: GPIO 2 XOR GPIO 3, through a second gate with its other input at 3.3 V, then 680 Ω to pin 20 |
| 3.3 V (1) | RGB on | 16 (blanking) through 100 Ω (or 5 V, pin 2, through 180 Ω), ground 18 |
| GND (6, 9, …) | ground | 4, 5, 9, 13, 17, 18, 21 |

- Each colour's six pins meet at its SCART pin through resistors of 510 Ω (the highest bit), 1 kΩ, 2 kΩ, 3.9 kΩ, 8.2 kΩ and 16 kΩ (the lowest), as on the VGA666: about 0.7 V into the TV's 75 Ω. 549 Ω, 1.1 kΩ, 2.21 kΩ, 4.42 kΩ, 8.87 kΩ and 17.8 kΩ (E96) halve each step exactly; 1 % resistors are close enough for 6 bits.
- Sound: from the Pi 4's AV jack (tip, ring 1, ring 2 as above), whose pins are inside the Pi, clear of the GPIO pins, or a USB sound card (a Pi 5 has no jack), to pins 6, 2 and 4. **Settings → Sound → Audio Output** picks which plays.
- Pin 8 at 9.5–12 V (from a 12 V supply through 1 kΩ) switches most TVs to the SCART input, in 4:3. Without it, choose the input with the TV's remote.
- The picture rolls on a Pi 4: change the sync polarities in the preset's `dpi_timings` (its 2nd and 7th numbers) from 0 to 1.

The rest of `config.txt` matches the settings [INSTALL.md](../INSTALL.md) documents, including the per-model drivers and overclocking.

## Building

The image needs the app's arm64 tarball (`OSD-OS-<version>-linux-arm64.tar.gz`, as the release workflow builds it).

**On GitHub:**

1. Run the **OS image** workflow from the Actions tab (on a fork, enable Actions first). It builds the app from the chosen branch, then the image, on an arm64 runner. It also runs on pull requests that touch the image or the boot screen.
2. The image is the run's `osdos-image` artifact.

The run gives the `pi` user the repository secret `OS_FIRST_USER_PASS` as its password. Without that secret the account is locked.

The app in these images is built as `dev`, which turns its self-update off. That way a branch image can't swap itself for a release that doesn't have its changes.

**With a release:** a version tag, pushed or made by publishing a release on GitHub's Releases page (see [BUILDING.md](../BUILDING.md#github-actions)), builds the image from that release's own tarball and attaches it to the release as `OSD-OS-<tag>-raspberry-pi.img.xz`, the last of its files, as it is built last. The release is published only once the regression tests have passed on the tagged commit and every file is attached; one published on the Releases page is a draft again until then. Its app is the release's, and updates itself from later releases.

**Locally:** with Docker on an arm64 Linux host (an x86 host works too, through QEMU emulation, but takes hours), run:

```bash
FIRST_USER_PASS='…' os/build.sh path/to/OSD-OS-<version>-linux-arm64.tar.gz
```

The image lands in `os/work/pi-gen/deploy/`. `os/build.sh` fetches pi-gen at a pinned commit of its `arm64` branch and builds stages 0–2 (Raspberry Pi OS Lite), then `stage-osdos`. Settings, all through the environment:

| Variable | Default | |
|---|---|---|
| `FIRST_USER_PASS` | — | Password of the first user. Without one, the account is locked. |
| `FIRST_USER_NAME` | `pi` | The first user; the app runs as this user. |
| `OSDOS_DISPLAY` | `hdmi` | Initial display preset, by its name in the table [above](#display-output-hdmi-composite-or-scart) (`crt-pal` for `osdos-display-crt-pal.txt`). |
| `OSDOS_STREAMING` | `1` | `0` leaves out the Netflix and Prime Video modules' browser (Chromium, Widevine, cage, wtype), which YouTube's sign-in uses too. |
| `OSDOS_YOUTUBE` | `1` | `0` leaves out the YouTube module's yt-dlp, Deno and ffmpeg; the module then says yt-dlp is missing. |
| `OSDOS_ARCADE` | `1` | `0` leaves out MAME (`mame`, `mame-data`), RetroArch and FinalBurn Neo, and the Vulkan driver (`mesa-vulkan-drivers`); the Arcade module then says MAME is not installed. |
| `OSDOS_ROOT_SIZE` | `16`, or `8` on a card smaller than 32 GB | GiB the system keeps of the card; the rest becomes the film partition on the first boot. `0`: no film partition, the system takes the whole card. |
| `ENABLE_SSH` | `0` | `1` enables SSH (it then also waits for the app, after mDNS). |
| `TARGET_HOSTNAME` | `osdos` | The device's name on the network, every card's alike: name each in Raspberry Pi Imager's customisation, or in Settings → System → System Information once it has started. |
| `IMG_NAME` | `osdos` | |
| `WPA_COUNTRY`, `LOCALE_DEFAULT`, `KEYBOARD_KEYMAP`, `KEYBOARD_LAYOUT`, `TIMEZONE_DEFAULT`, `PUBKEY_SSH_FIRST_USER`, `PUBKEY_ONLY_SSH` | pi-gen's | Passed through to pi-gen. |
| `DEPLOY_COMPRESSION` | `xz` | Passed through to pi-gen, which would otherwise zip the image. |
| `OSDOS_TARBALL` | — | The OSD/OS release tarball to build the image with; the first argument, when given, wins. |
| `OSDOS_NATIVE` | `0` | `1` runs pi-gen's `build.sh` directly (a Debian host, as root) instead of in Docker. |
| `OSDOS_PREPARE_ONLY` | `0` | `1` sets up the pi-gen tree and its config, then stops. |
| `PI_GEN_REF` | pinned | pi-gen commit to build from. |
| `PI_GEN_REPO` | `https://github.com/RPi-Distro/pi-gen` | The pi-gen repository to fetch it from. |
| `WORK` | `os/work` | Where pi-gen is fetched and the image is built. |

## How the boot works

1. **Firmware.** It loads the kernel with no splash and no delay.
2. **Kernel.** It boots quietly and logs to `tty3`, so `tty1` stays black.
3. **systemd reaches `basic.target`.** With an `osdos-setup.json` on the boot partition, `osdos-setup-app.service` sets OSD/OS's own settings from it first ([OSD/OS Setup](#osdos-setup)). Then `osdos.service` starts: `wait-for-display` holds it (at most ten seconds) until the KMS driver has a display connector, then the launcher runs as in a manual install. A connector of the firmware's screen alone doesn't end the wait: the kernel can show the screen the firmware left (simpledrm, or efidrm and vesadrm on newer kernels, whose card's driver is `simple-framebuffer`, `efi-framebuffer` or `vesa-framebuffer`) before the GPU's driver (vc4, i915, amdgpu) loads, which then takes that card away.
4. **The first frame is on screen.** The app writes `/run/osdos/ready` (`OSDOS_READY_FILE`).
5. **The held-back units start.** These are the ones listed in `/etc/osdos/boot-units`, the rest of OSD/OS Setup's file first (`osdos-setup.service`, when the card has one). Each has a `osdos-defer.conf` drop-in that runs `/usr/lib/osdos/wait-for-app` before it starts and orders it after the unit before it.
   - `wait-for-app` returns as soon as the ready file exists, or after 20 seconds whatever happens.
   - It returns at once when the app isn't starting this boot at all.
   - It is a wait, not an `After=osdos.service` ordering, on purpose: the worst a wait can cost is its timeout, while an ordering cycle with an early-boot unit could stall the whole boot.
6. **The boot screen follows them.** `BootProgress` (`src/boot/`) polls `systemctl` for the units in `OSDOS_BOOT_UNITS_FILE`. It closes once every one has settled (started, failed, or skipped because its condition failed), or after a minute. Keys don't close it.

Outside this image neither environment variable is set, so `BootProgress` does nothing and a normal install is unaffected. It also stays out of the way when the app restarts after the boot has finished.

`/etc/osdos/boot-units` lists `unit|LABEL` pairs, and `unit|LABEL|optional` for a step listed only once its unit starts (OSD/OS Setup's SETTINGS, which on other starts never does). You can change a label there. To hold back another service, give it the same drop-in and add it to the list.

### Measuring

The app logs when its first frame appeared and when each service settled, relative to the app's start:

```bash
journalctl -b -u osdos | grep '\[boot\]'
systemd-analyze critical-chain osdos.service
systemd-analyze blame
```

## The PC image

The same stage on a PC: **Debian 13 "trixie"**, as a disk image for a USB stick the PC boots from, made with [mkosi](https://github.com/systemd/mkosi) (`os/pc`) from the app's tarball for the PC's processor: `OSD-OS-<version>-pc-x86_64.img.xz` for Intel's and AMD's, `OSD-OS-<version>-pc-arm64.img.xz` for an [arm64](#an-arm64-pc) one. Nothing needs installing: write it to a stick with Raspberry Pi Imager, balenaEtcher or `dd`, pick the stick in the PC's boot menu, and the app comes up first, as on a Pi. [INSTALL.md](../INSTALL.md#on-a-pc-from-a-usb-stick) has the steps. From the stick, [Install to Disk](#install-to-disk) puts it on the PC's own disk. [An ISO](#the-iso) of the same system is there for virtual machines.

- **Booting.** By UEFI, with Secure Boot on or off: Debian's shim, which Microsoft signs, then Debian's signed GRUB and kernel, with no menu. On x86_64 by BIOS too: GRUB in the stick's first sector and a 1 MiB partition of its own, with the same configuration. The kernel's command line is quiet, as on the Pi, with `usbhid.jspoll=1`.
- **Kernel, GRUB and shim updates.** Debian's packages install a kernel in `/boot` and shim and GRUB in `/usr/lib`, which the PC doesn't boot from, and nothing on the image runs `grub-install` to put them on the EFI system partition. (GRUB for BIOS stays as the image was made.) `/usr/lib/osdos/esp-update` does that instead:
  - **Kernels.** Debian's kernel hooks run it (`zz-osdos-esp` in `/etc/kernel/postinst.d` and `postrm.d`, after `initramfs-tools`' own, and in `/etc/initramfs/post-update.d` for an initrd made again). It copies each kernel and the initrd `initramfs-tools` made for it to `osdos-pc/<version>/` on the partition, and writes `grub/grub.cfg` anew, beside the old one, then renamed over it: the newest kernel is the default and the one before it the fallback, both booted with the command line the image was built with. The partition holds two, so the files of a kernel GRUB no longer boots, one Debian removed among them, are taken off. Until Debian's first kernel update the image's own kernel boots, with the initrds mkosi made for it; after it, the image's stays as the fallback until a second.
  - **shim and GRUB.** After each run of dpkg, apt (`/etc/apt/apt.conf.d/90osdos-esp-update`) has it copy Debian's signed GRUB, MokManager and shim to `EFI/BOOT` where they have changed, GRUB before shim, as a newer shim may refuse an older GRUB.
  - A kernel update with the partition not mounted fails, so apt says so; Debian's kernel and initrd stay in `/boot` for the next.
- **Graphics.** Intel and AMD, through Mesa, with their firmware and VA-API video decoding (`intel-media-va-driver`, `mesa-va-drivers`), and NVIDIA's cards with [NVIDIA's own driver](#nvidias-driver).
- **The stick.** Three partitions (four on x86_64), then one more from the first boot:
  - a 512 MiB EFI system partition, with shim, GRUB, MokManager and the kernels GRUB boots with their initrds, mounted at `/boot/efi` as Debian has it. Windows and macOS don't show it.
  - **bootfs**, 64 MiB of FAT of Windows' basic data type, which Windows and macOS show as a drive, as they do a Pi's boot partition. It is mounted at `/boot/firmware`, where the Pi has its boot partition: OSD/OS Setup's `osdos-setup.json` goes there, and `osdos-setup.log` comes back there, as on a Pi's card ([OSD/OS Setup](#osdos-setup)). A `README.txt` on it says so.
  - 1 MiB for GRUB for BIOS, on x86_64.
  - the system, ext4, which Windows and macOS don't open.
  - On the first boot `osdos-disk-layout.service` (`/usr/lib/osdos/disk-layout`, through `systemd-repart`) grows the system to 16 GiB and makes the rest of the stick the exFAT **OSD-OS** partition for films and games, as on a Pi's card. It leaves the partitions before the system as they are, by their type rather than their numbers, so bootfs, of the film partition's type too, is never taken for it. The film partition gets a UUID made for the build, and `/etc/fstab` and `osdos-media-check.service` name it by that, not by its label, so a stick started on a PC with OSD/OS on its disk mounts its own. With less than 2 GiB left over, the system takes the whole stick, and `fstab`'s line for the film partition goes. A first boot cut short (switched off at the wall) is gone on from at the next one: the file systems it hadn't made yet are made then, never over one that is whole or holds files.
- **OSD/OS Setup, not Raspberry Pi Imager's OS customisation.** Imager's customisation (the name, Wi-Fi, the user, SSH) is written for Raspberry Pi OS, into its `cmdline.txt` and cloud-init's files, which the PC image has neither of: it does nothing there. Give the stick an `osdos-setup.json` from [OSD/OS Setup](#osdos-setup) on its bootfs instead; the page's settings are the same, `osdos`'s password in place of `pi`'s, and the display output, which is the PC's own, aside.
- **The user** is `osdos` (`FIRST_USER_NAME`), with no password unless the image was built with one, as `pi` on the Pi's image.
- **What only a Pi has is left out:** `03-boot` (the firmware's `config.txt` and `cmdline.txt`, Display Output's presets), the JAMMA board's service and `rpi-swap`. Swap is in compressed memory alone, as on the Pi: `systemd-zram-generator`, half the RAM up to 4 GiB.
- **Netflix and Prime Video.** Debian's Chromium has no Widevine, the content protection their players need, and the image can't carry it, as Google alone may give it out. On x86_64 the app downloads it from Google the first time one of the two opens ([ARCHITECTURE.md](../ARCHITECTURE.md)). There is none for Linux on arm64, where the two don't play.
- **SSH's host keys** are each machine's own. Debian makes them as the package is installed, which would give every stick the same ones: the image leaves them out, and `osdos-ssh-keys.service` makes them before SSH first starts.
- **Settings without `raspi-config`.** Settings → System → Keyboard writes `/etc/default/keyboard`. Settings → Network → Wi-Fi's country is an option of the Wi-Fi driver (`/etc/modprobe.d/osdos-wifi-country.conf`), set at once with `iw`, and Wi-Fi is unblocked and switched on for NetworkManager with it, as `raspi-config` does on a Pi; `osdos-wifi-country.service` sets it again at each boot, before NetworkManager.
- **What starts.** mkosi applies systemd's presets to the image once it is built, and Debian's would turn every unit on, `systemd-networkd` beside NetworkManager among them. `/etc/systemd/system-preset/00-osdos.preset` lists the units the build enabled and turns every other off, so the apt timers, SSH (unless it is on) and the rest stay off, as on the Pi's image.

### Install to Disk

Settings → System → **Install to Disk**, on a PC started from the stick, puts the system on one of the PC's own disks, with its settings, Wi-Fi networks and games as they are, and the films where they fit. It lists the PC's disks by model, size and what is on them now (never the one it runs from; one too small or in use is dimmed, with why) and asks twice, as **everything on the chosen disk is erased**, another system there included: OSD/OS isn't installed beside Windows. Where the disk isn't blank, `disk-install` then asks itself, so that no fault in the app, which plays what comes from the network, is enough to erase a disk: it stops `osdos.service` and everything else of its user's (an SSH login of that user's too), makes the input devices root's, and puts the disk's name and what is on it on the console. A button held for three seconds on a real keyboard, remote or pad is yes; a short press, or a minute without one, is no, and nothing is erased. The app then starts again, on the page that shows how far it is. Then the stick is taken out, and the PC starts from the disk.

The app asks `osdos-disk.socket`, whose answers come from `/usr/lib/osdos/disk-install`, as root: `list`, and `install <disk> <id>`, the id being of the disk as it was listed, so that another in its place is refused. The work goes on in `osdos-disk-install.service`, whose progress is in `/run/osdos-disk/status`, whether the app is there or not. It lays the disk out as the stick (the EFI system partition, bootfs, the system and the film partition), each partition with an id of its own, copies the system file by file, writes the disk's own ids into `fstab` and GRUB's configuration, leaves out what is the stick's own (the machine's id, SSH's host keys), and adds a boot entry to the firmware. The files the PC boots with go on last: a disk left half done doesn't start, and the stick still does. A failure says what it was, and the disk can be tried again.

An x86_64 disk starts by UEFI and by BIOS, whichever the PC was started by as it was installed: GRUB for BIOS goes into its first sector too (`grub-bios-setup`, from Debian's `grub-pc-bin`). Where that fails on a PC started by UEFI, the installation goes on without it.

### The ISO

`OSD-OS-<version>-pc-x86_64.iso` and `OSD-OS-<version>-pc-arm64.iso` hold the same system for a virtual machine's disc drive: VMware and VirtualBox start it with the settings a new machine comes with. `os/pc/iso.sh` makes them from the image `build.sh` has just built.

- **What starts it.** A disc's El Torito entries, GRUB for BIOS (x86_64) and shim with Debian's signed GRUB for UEFI; the same two from a USB stick the ISO is written to, through the first sector and an EFI system partition. Secure Boot can stay on.
- **How it runs.** The system is a compressed, read-only file on the ISO (`osdos/system.squashfs`, zstd), which the initrd mounts with a layer in memory over it (`systemd.volatile=overlay`). Nothing is written to any disk, and what is set or downloaded is gone once the PC is off. The app says so first (`views/DiscWelcome.qml`) and offers Install to Disk.
- **Install to Disk from it** makes the same disk as from the stick. The boot partitions' files, which the stick copies from its own, come from the ISO's folders.
- **With the ISO still in** as the machine starts again, its GRUB looks for a disk OSD/OS is installed to (`grub/osdos-installed` on its EFI system partition) and starts that after five seconds, with the ISO's own system second on the menu.
- **What it needs.** A 64-bit processor and 2 GB of memory. GRUB says so where a virtual machine has less.

### NVIDIA's driver

The x86_64 image has Debian's packages of NVIDIA's own driver (`nvidia-kernel-dkms`, 550), for cards from Maxwell (GTX 750) on, built for the image's kernel as the image is, and again on the PC when apt brings a new kernel (DKMS). It starts only where there is such a card: `osdos-gpu.service` (`/usr/lib/osdos/gpu boot`) looks before the app does, loads NVIDIA's driver or, where that can't be, Linux's own, nouveau, and points EGL and Vulkan at the driver there is. A PC without an NVIDIA card is asked nothing and loads neither.

With **Secure Boot** on, Linux loads no driver whose signer the PC doesn't know. A key of OSD/OS's own can't ship in the image, as whoever has it could sign a driver for every PC that trusts it; so each PC makes its own, once it is asked to, and signs its own copy of the driver with it. The key is for the kernel's modules alone: shim takes no boot loader signed with it. Installed to a disk, the stick's copy of it is wiped. Settings → System → **NVIDIA Driver** then shows an eight-digit password and restarts the PC, and the PC's blue **MOK management** screen asks for it, once: **Enroll MOK → Continue → Yes**, the password, **Reboot**. Until then, and where it is refused, nouveau draws the picture. The same row turns NVIDIA's driver off and on. If the app doesn't come up with it, the next start goes back to nouveau by itself and the row says so.

### A 15 kHz monitor

Settings → Screen → **Display Output** puts the picture on an arcade monitor or a CRT TV on one of the PC's outputs. `/usr/lib/osdos/display` (`os/pc/files/display`) does it, as root, with Debian's own signed kernel, so that Secure Boot stays on: Linux systems for cabinets patch theirs for pixel clocks under 25 MHz, which Intel's and NVIDIA's drivers refuse, and this one's pictures are up to 1984 pixels across instead, whose clock is an ordinary one while the lines, their rate and the refresh rate are the monitor's.

- **How.** Such a monitor doesn't say what it takes, and a driver would then send it 1024x768. The helper writes an EDID of a monitor with one picture and no other, points the kernel at it for that output (`/sys/module/drm/parameters/edid_firmware`) and turns the output on (its `status`), whether or not the driver finds something plugged in. It runs before the app at each start (`osdos.service.d/display.conf`), once `wait-for-display` has the graphics card, and tells the launcher which card, output and mode it is. Nothing is put in the kernel's command line or the initrd, so a start without the helper is an ordinary one.
- **The pictures.** 1920x240 at 60 Hz and 1920x288 at 50 Hz, 1440x480 and 1440x576 interlaced, 1984x384 (25 kHz) and 640x480 (31 kHz), with the sync timings of the Pi's JAMMA presets. The menus are drawn 4:3 on all of them.
- **The way back.** An output is on trial from its first start until the app has drawn on it (`osdos-display-ready.path`): a start that never got there has the next one go back to the output before, as does a driver that doesn't take the picture, at once. After that the app asks whether to keep it. A monitor the driver saw once, unplugged with another display connected, leaves the picture to that display.
- **The start-up screens** are the firmware's and, until the app starts, the driver's: 31 kHz or more, whatever is chosen here. The questions say to turn a 15 kHz monitor on once OSD/OS is up.
- **What works where.** Read from the drivers' sources. The Radeon driver was seen to offer these pictures in a virtual machine, whose card can't draw any; none has been tried on a real card or monitor yet. VGA and DVI-I on Radeon cards (`radeon`, up to about the R9 280X), VGA on Intel's graphics, DVI-I on NVIDIA's up to the GTX 900 series. HDMI and DisplayPort through an adapter to VGA that passes 15 kHz. AMD's newer cards (`amdgpu`) have no analogue output and no interlaced picture.

### An arm64 PC

The arm64 image is for a computer or board whose own firmware starts it by **UEFI**, as a PC's does: Debian's shim and signed GRUB for arm64, on the same stick, laid out the same. Not for a Raspberry Pi, which has [its own image](#flashing). The kernel, Mesa and the firmware come from Debian's backports (`os/pc/mkosi.sandbox-arm64`), as the screens and GPUs of many arm64 boards aren't in Debian 13's own kernel; the rest is Debian 13's. The board's firmware must describe the board to Linux (ACPI, or a device tree of its own): the image brings no device trees. The NVIDIA driver and Widevine are x86_64's alone.

### Building it

**On GitHub:** the **OS image** workflow's **PC image** jobs build one image per processor, each on its own runner, after the app's tarballs, and start it in QEMU as a PC (`tests/pc_image_boot_test.py`), by UEFI with Secure Boot on and off, and by BIOS (x86_64): the app's first frame on a 640×480 screen, the power button shutting it down, the stick laid out on the first boot, and an OSD/OS Setup file on its bootfs applied; then OSD/OS installed to the virtual PC's disk and started from it, and, on x86_64, NVIDIA's driver approved on the MOK screen. The ISO is started from a stick, and installed from a disc drive to an empty disk, by BIOS on x86_64. The images are the run's `pc-image-x86_64` and `pc-image-arm64` artifacts, the ISOs `pc-iso-x86_64` and `pc-iso-arm64` (a week on a branch), the screens `pc-image-boot-test-…`. A release attaches all four.

**Locally:** on a Debian or Ubuntu host of the image's processor, as root (or with `sudo`):

```bash
FIRST_USER_PASS='…' os/pc/build.sh path/to/OSD-OS-<version>-linux-x86_64.tar.gz   # or -linux-arm64.tar.gz
```

It needs mkosi 25.3 (`pip install git+https://github.com/systemd/mkosi.git@v25.3`), systemd-repart 254 or later, apt with Debian's archive keyring (`debian-archive-keyring`), dosfstools, mtools, e2fsprogs, cpio, zstd, sfdisk and xz, and for the ISO squashfs-tools, xorriso and, on x86_64, `grub-common`. The image and the ISO land in `os/pc/work/deploy/`. `FIRST_USER_PASS`, `ENABLE_SSH`, `PUBKEY_ONLY_SSH`, `OSDOS_STREAMING`, `OSDOS_YOUTUBE`, `OSDOS_ARCADE` and `WORK` are as above; besides them:

| Variable | Default | |
|---|---|---|
| `FIRST_USER_NAME` | `osdos` | The user the app runs as. |
| `OSDOS_ROOT_SIZE` | `16` | GiB the system keeps of the stick; the rest becomes the film partition on the first boot. `0`: the system takes the whole stick. |
| `OSDOS_PC_CMDLINE` | — | More for the kernel's command line (`console=ttyS0,115200` to follow a boot in a virtual machine). |
| `OSDOS_PC_COMPRESS` | `1` | `0` leaves the image as `.img`, without xz. |
| `OSDOS_PC_ISO` | `1` | `0`: no ISO. |

To start it the way the CI does: `python3 tests/pc_image_boot_test.py <image> <folder> --secure-boot on` (QEMU with OVMF, or AAVMF for arm64; KVM when `/dev/kvm` opens), with `--install`, `--nvidia` and `--bios` for the rest, and the ISO in the image's place to try that.

## Licences

[NOTICE](NOTICE), which the image carries as `/usr/share/doc/osdos/NOTICE`, lists what the image is made of and under which licences:

- OSD/OS itself, under GPL-3.0, with its licence at `/opt/osdos/share/osdos/LICENSE` (and in Settings → System → About), and what is built into it or ships with it for the High Scores module: openhi2txt (GPL-3.0) with RapidXML (Boost or MIT), and hi2txt's game definitions (GPL-2.0, their licence beside them in `/opt/osdos/share/osdos/modules/highscores/data/`); and, for the Arcade module, the LZMA SDK's 7z decoder (public domain) and OSD/OS's own build of FinalBurn Neo for games on the local network (`/opt/osdos/lib/osdos/osdos_lan_libretro.so`, under FinalBurn Neo's licence, below, its text in `/opt/osdos/share/osdos/fbneo/license.txt`).
- Raspberry Pi OS's and Debian's packages, each with its own licence in `/usr/share/doc/<package>/copyright`. The list of them, with their versions, is on the image itself: `dpkg-query -W`. Their source is in the Debian and Raspberry Pi archives, and OSD/OS offers the source of the GPL and LGPL software on an image for three years after it is published.
- What the stage adds: yt-dlp (public domain), Deno (MIT, its licence in `/usr/local/share/doc/deno/LICENSE.md`, from `stage-osdos/06-youtube/files/deno-LICENSE.md`, which is bumped with `DENO_VERSION`), MAME (GPL-2.0 or later, Debian's `mame` and `mame-data` packages, with their copyright files in `/usr/share/doc`), RetroArch (GPL-3.0: Debian's `retroarch` package, and the app's own build of it with TLS, with the licences of what is built into it in `/opt/osdos/share/osdos/retroarch/licenses.txt`), SDL 3 for CPS-2 Recomp's games (the Simple DirectMedia Layer, by Sam Lantinga and its contributors, under the zlib License: the app's own build of it with KMS/DRM, `/opt/osdos/lib/osdos/libSDL3.so.0`, with HIDAPI and yuv2rgb in it under BSD licences, their texts in `/opt/osdos/share/osdos/sdl3/licenses.txt`), FinalBurn Neo (Team FB Neo's own licence, which lets it be shared with its text but never sold, nor used by a project that asks for donations; its full text in `/opt/osdos/share/osdos/fbneo/license.txt`), TAD reComp's libretro core (GPL-3.0-or-later, its licence in `/opt/osdos/share/osdos/tadrecomp/license.txt`, with ymfm in it under the BSD 3-Clause License, whose text NOTICE gives, and libretro.h under the MIT License) and Widevine, Google's proprietary module, from Raspberry Pi's archive as Raspberry Pi OS installs it.
- The notices for the data the modules show (TMDB, Open-Meteo, Wikidata), pi-gen's licence, the Raspberry Pi firmware's licence, which asks to be reproduced with it, and the trademarks: Raspberry Pi is a trademark of Raspberry Pi Ltd, Debian a registered trademark of Software in the Public Interest, Inc., and OSD/OS is endorsed by neither.

## Notes

- An image built from a release tarball keeps in-app updates, which install releases from [mehmetraif/OSD-OS](https://github.com/mehmetraif/OSD-OS). A release without `BootProgress` still runs on this image. It just never writes the ready file, so the held-back services start after their 20-second timeout instead of right away.
