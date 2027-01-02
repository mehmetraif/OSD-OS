# Install OSD/OS

## On a Raspberry Pi

The simplest way is the **OSD/OS image**: download `OSD-OS-<version>-raspberry-pi.img.xz` from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest), flash it ([os/README.md](os/README.md#flashing)) and the Pi boots straight into OSD/OS. From a terminal, `curl -fsSL https://osdos.tv/get.sh | sh -s -- image` downloads it into the current folder and checks it against the SHA-256 GitHub keeps for it (`iex "& { $(irm https://osdos.tv/get.ps1) } image"` in Windows PowerShell). [OSD/OS Setup](https://osdos.tv/setup/) chooses its Wi-Fi, display output, password, SSH and settings before the first start, in one file for the card's boot partition ([os/README.md → OSD/OS Setup](os/README.md#osdos-setup)).

The following steps will instead set up an SD card for your Raspberry Pi with the latest version of OSD/OS (and optionally set it up to autostart after boot).  

Steps 1-4 are focused on setting up a new card with Raspberry Pi OS Lite (64-Bit) and include options for writing a config.txt that will output to a CRT or modern TV.  

However, if you already have Raspberry Pi OS set up and working for your TV then the specific OSD/OS install steps start at step 5.

### Requirements

- A RaspberryPi
    - The [Pi 4](https://www.raspberrypi.com/products/raspberry-pi-4-model-b/) fits in a nice sweet spot of performance + composite out and its the model I use daily so its the model I am most familiar with. It supports 1080p H264/HEVC playback well on both a CRT and over HDMI.
    - The [Pi 3B and 3B+](https://www.raspberrypi.com/products/raspberry-pi-3-model-b/) work well too with some caveats...  
        - The default configuration for Pi 3 supports smooth 1080p H264 playback at the expense of removing crop functionality.  If crop is important for your use case on a Pi 3 then set Settings → TV / Movie → **1080p Playback** to Off, with the caveat that 1080p H264 playback will no longer be smooth (720p and below will still work well). [Playback and mpv](https://github.com/mehmetraif/OSD-OS/wiki/Playback-and-mpv) in the wiki explains the two decode paths.
        - If you choose to boot a Pi 3/3B+ from USB mass storage instead of SD, some USB flash drives can hang during early boot. If that happens, try an SD card or a different USB drive first before assuming the OSD/OS install is the issue.
    - The [Pi 5](https://www.raspberrypi.com/products/raspberry-pi-5/) also works well but I've only tested over HDMI to a modern TV. The Pi 5 doesn't have a direct composite output port: its composite output is on two pads on the board, which [Display Output](https://github.com/mehmetraif/OSD-OS/wiki/Display-Output) in the wiki covers, along with SCART RGB.
    - What is known about each model is in the wiki's [Installation](https://github.com/mehmetraif/OSD-OS/wiki/Installation#supported-hardware) page. If you have a setup that is working for you and would like to help out others, please tell us in an [issue](https://github.com/mehmetraif/OSD-OS/issues) so it can go in the wiki.
- SD Card (minimum of 4GB) with RaspberryPi OS already set up
    - Note: installed this way, OSD/OS is only an application, not an OS, so you will need to make sure you have an OS setup and working with the display you'd like to use. The [OSD/OS image](os/README.md) is the other way round: it is the whole system.
    - In the below steps I provide an example using Raspberry Pi OS Lite that you can use to create a fresh SD card along with configs I've tested for CRT and HDMI output.
- A keyboard to navigate
- Internet Access (either WiFi or network cable will work)

### Optional

- A CRT TV and a composite cable
    - Composite out is my recommended way to use OSD/OS
    - it will also work over HDMI as well so just select the config that works for your setup in step 2 below.
    - This is the composite cable I use if you happen to have a CRT: https://www.adafruit.com/product/2881 (note: I've only tested composite on the Pi 3/4 - the Pi 5 works well over HDMI
- USB remote control
    - Keyboard input works well but if you want that experience of sitting back and playing video on a VCR then a remote will definitely help with that.
    - I use this one: https://www.amazon.com/dp/B01FVUGPE8
- USB game controller 
    - Most controllers (Xbox, PlayStation, 8BitDo, NES-style, etc.) should work out of the box: D-pad/left stick to navigate, A to select, B to go back, Start for play/pause.  
    - Controllers can be plugged in at any time, and the button mapping can be customized — see [BUILDING.md → Gamepad input](BUILDING.md#gamepad-input-inputcfg).
    - If a controller isn't detected, make sure your user is in the `input` group: `sudo usermod -aG input $USER` then reboot.

### Steps

1) Write RaspberryPi OS Lite (64-bit) to an SD Card

    I reccomend using [Raspberry Pi Imager](https://www.raspberrypi.com/software/), it handles everything from OS selection to preconfiguring networking and user set up in nice simple flow

    Here is what you should select for OS if using Raspberry Pi Imager:

    | OS > Raspberry Pi OS (other) | Raspberry Pi OS Lite (64-bit) |
    | --- | --- |
    | <img src="https://github.com/user-attachments/assets/bb9f7a47-12b7-4580-abf4-ec8ad22153ba" /> | <img src="https://github.com/user-attachments/assets/30c39fce-99f8-48c9-9ad0-2b39b52690c1" /> |

    I would also suggest filling out Hostname, User and Wifi in the customization section and enabling SSH there as it will save you from having to set those up manually later.

2) After the write is complete, reconnect the card to your PC and update your config.txt to one of the following (please make sure to choose the one that best matches your TV). The OSD/OS image comes set up instead, and switches between HDMI, composite and SCART RGB in Settings → Screen → Display Output ([os/README.md](os/README.md#display-output-hdmi-composite-or-scart)):

    **Option 1: For composite out on a CRT TV (NTSC)...**
    ```
    # --- Global ---
    auto_initramfs=1
    disable_splash=1
    disable_overscan=1
    dtparam=audio=on

    # Composite
    enable_tvout=1
    sdtv_mode=0      # 0 = NTSC, 2 = PAL
    sdtv_aspect=1    # 1 = 4:3

    # --- Pi 3B ---
    [pi3]

    # Drivers & Video
    dtoverlay=vc4-fkms-v3d,cma-256

    # Overclocking
    over_voltage=4
    arm_freq=1300
    core_freq=450
    sdram_freq=500

    # --- Pi 3B+ ---
    [pi3+]

    # Drivers & Video
    dtoverlay=vc4-fkms-v3d,cma-256

    # Overclocking
    over_voltage=2
    arm_freq=1500
    core_freq=500
    sdram_freq=500

    # --- Pi 4B ---
    [pi4]

    # Drivers & Video
    dtoverlay=vc4-fkms-v3d,cma-256

    # Overclocking
    over_voltage=2
    arm_freq=1800
    gpu_freq=600

    # --- Pi 5 ---
    [pi5]

    # Drivers & Video
    dtoverlay=vc4-kms-v3d,cma-512,composite=1
    
    # --- Global ---
    [all]
    ```

    or **Option 2: for HDMI out on a modern TV...**
    ```
    # --- Global ---
    auto_initramfs=1
    disable_splash=1
    disable_overscan=1

    # HDMI
    display_auto_detect=1
    hdmi_force_hotplug=1

    # --- Pi 3B ---
    [pi3]

    # Drivers & Video
    dtoverlay=vc4-fkms-v3d,cma-256

    # Overclocking
    over_voltage=4
    arm_freq=1300
    core_freq=450
    sdram_freq=500

    # --- Pi 3B+ ---
    [pi3+]

    # Drivers & Video
    dtoverlay=vc4-fkms-v3d,cma-256

    # Overclocking
    over_voltage=2
    arm_freq=1500
    core_freq=500
    sdram_freq=500

    # --- Pi 4B ---
    [pi4]

    # Drivers & Video
    dtoverlay=vc4-fkms-v3d,cma-256

    # Overclocking
    over_voltage=2
    arm_freq=1800
    gpu_freq=600

    # --- Pi 5 ---
    [pi5]

    # Drivers & Video
    dtoverlay=vc4-kms-v3d
    
    # --- Global ---
    [all]
    ```

3) Place the SD card in your Raspberry Pi and let it run through its first boot sequence

    - Raspberry Pi OS Lite does **not** boot to a desktop. On first boot you may see boot log text, a text login console, or sometimes just a blinking cursor for a bit while it finishes booting.

4) Once complete, SSH in and run `sudo raspi-config`

    - If you set the hostname/user in Raspberry Pi Imager, SSH should usually be as simple as `ssh your-user@your-hostname.local`
    - If `.local` doesn't resolve on your network, use the Pi's IP address instead (`ssh your-user@192.168.x.x`). You can find it in your router's client list or on the Pi itself with `hostname -I`

    - Turn on Auto Login: `System Options > Auto Login > Yes`
    - Expand filesystem: `Advanced Options > Expand Filesystem > Yes`
    - Select Finish and allow the Raspberry Pi to reboot

5) After that completes SSH in again and run the following to install the latest version of OSD/OS

    ```bash
    bash <(curl -fsSL https://github.com/mehmetraif/OSD-OS/releases/latest/download/install.sh)
    ```

    This will install all of the needed dependencies (note: over WiFi it will take about 20 mins to complete) 

    It also sets up the network as the OSD/OS image has it, from the image's own files, which the release's tarball carries (checked against GitHub's SHA-256 with the rest of it): Wi-Fi without power saving (`/etc/NetworkManager/conf.d/osdos-wifi-powersave.conf`), and a network game's packets marked for Wi-Fi's video queue (`osdos-netplay-priority.service`, with `nftables`). On a desktop Pi too, whose Wi-Fi then stays awake as well. It also installs the image's firewall (`osdos-firewall.service`: only the network it is connected to may connect to it, for SSH, LAN Play and its name) and asks whether to turn it on, as this is your own system: the programs of yours that answer the network at that moment are listed and stay reachable from it. **Settings → System → Firewall** changes it later. Once on, it stays on when `install.sh` is run again. With it on, a computer reaching the Pi from another network, over a VPN or over its global IPv6 address is refused, unless **Home Networks** is chosen or its network named ([Troubleshooting](https://github.com/mehmetraif/OSD-OS/wiki/Troubleshooting#a-computer-cant-reach-the-pi)).

    **Optional** 
    - You will get an option at the end of the install script that asks: `Install systemd autostart service? [y/N]` 
    - If you type `Y` and press enter it will set up OSD/OS to autostart when your Raspberry Pi boots to create a simple appliance experience (bascially a dedicated OSD/OS device).
    - If you choose that option please make sure to enter your primary user for the pi at the next prompt.  If you don't provide one it will set it up for the `pi` user.
    - If you ever need to inspect the autostart logs later, use `sudo journalctl -u osdos -f`

At this point you can type `osdos` at any time to start up the app.  And if you installed the autostart service then the next time you boot your Pi it will boot directly into OSD/OS.

### Post Install

**Modules**

- The Local Files and Playlists modules will be enabled by default and you can open settings to enable any other modules you would like to display.  
- Please see the [Modules](https://github.com/mehmetraif/OSD-OS/wiki/Modules) pages in the wiki for details on any additional set up that may be needed for the modules you'd like to use.

**CRT Ouput**

- On a CRT's display output (or a TV's mode off the image: 288 lines or fewer at least twice as many pixels wide, or 720×480 or 720×576) OSD/OS draws for the tube's 4:3, whose pixels aren't square: the menus, the games and the videos, mpv being told the screen is 4:3 (`--monitoraspect=4:3`).
- If video playback still looks slightly squeezed/stretched on your tube then please try these steps:
    - create an `mpv.conf` file in `~/.config/mpv`
    - in that file add a line with the following, the 4:3 OSD/OS gives mpv
        ```
        monitoraspect=1.333
        ```
    - raise or lower it a little until a circle in a 4:3 test pattern is round (I recommend adding one to the local files media directory for easy access if you need it).
- A `monitoraspect` (or `monitorpixelaspect`) line there takes the place of the 4:3 OSD/OS gives mpv. `monitoraspect` is the screen's shape, the same in every mode, where `monitorpixelaspect` is a pixel's and so changes with the mode.
- An earlier version of these steps suggested `monitorpixelaspect=0.888889`. OSD/OS now tells mpv the screen's shape itself, so remove that line: it is only right for 720×480, and in its place OSD/OS stops passing its 4:3.
- For an explanation on PAR along with other values you can try for both NTSC and PAL set ups; please see [this wiki entry](https://en.wikipedia.org/wiki/Pixel_aspect_ratio#Introduction) and thank you to DVDCreep for the findings [here](https://github.com/anthonycaccese/240-MP/discussions/267) that helped work this out.

**Audio**

- If analog / composite audio is unusually quiet:** 
    - OSD/OS keeps the card at 0 dB, its full level without a boost, as anything plays
    - Run `amixer sset PCM 100%` to raise the AV jack 4 dB above that, which OSD/OS leaves as it is (loud sound can clip there)
    - If that solves it and you want to keep the level across reboots, run `sudo alsactl store`
- If there is no audio at all:** 
    - **Settings → Sound → Audio Output** picks the card from the app, where plain ALSA plays (Raspberry Pi OS Lite, the OSD/OS image): it lists the cards there are, the AV jack, HDMI or a USB sound card, and plays through the one chosen from then on. The two options below choose outside the app, for every program or for mpv; a card chosen in Settings wins over both, and on **Auto** they apply. Without the first of them, Auto gives every player the first card that can play while ALSA's first card can't (a Pi 5's HDMI without the picture); the second still has the last word for mpv.
    - ALSA's `default` device resolves to whichever sound card enumerated first and sometimes that may not be the one your audio is actually plugged into, which will result in missing audio.
    - To see the cards your Pi enumerated run `cat /proc/asound/cards` (or `aplay -l`).  The short name in brackets is the card id you'll in one of the options below.  The ids you see will also depend on which config.txt from step 2 you used. (the Pi 3 / Pi 4 run fake KMS where analog / composite audio shows up as `Headphones`, while the Pi 5 blocks run Full KMS where HDMI audio shows up as `vc4hdmi0` and `vc4hdmi1`).  Any USB audio devices you've attached will have their own entries too, so please read the ids off your own Pi vs copying from here.
    - Once you have the ID for your audio device there are two options to fix it, please pick whichever fits your setup best:
        - **Option 1: change the default at the OS level**
            - Create `/etc/asound.conf` to set the card that ALSA should treat as the default, substituting the card id you read above:

                ```
                defaults.pcm.card "your-card-id"
                defaults.ctl.card "your-card-id"
                ```
            - Every program on the Pi picks this up (not just OSD/OS) so this is recommened if you want to set audio output for all applications you have running on your OS.  This works on Raspberry Pi OS Lite (the image these steps use), where plain ALSA is in charge of the `default` device.  If you are running a Desktop image instead then PipeWire typically owns `default` and you should pick your output there rather than in `/etc/asound.conf`.
        - **Option 2: change it for mpv only**
            - Create (or add to your existing) `~/.config/mpv/mpv.conf` and add a single line naming the device:
                ```
                audio-device=alsa/default:CARD=your-card-id
                ```
            - Run `mpv --audio-device=help` to see the exact device strings mpv will accept and copy the one that matches your audio output device. `default:CARD=` is ALSA's own way to the card: `plughw:` can't feed the Pi's HDMI under full KMS, which takes its samples framed as IEC958.
    - In both options the change applies the next time playback starts, as long as Settings → Sound → Audio Output is on Auto. Option 1 reaches everything that plays sound; Option 2 every mpv OSD/OS starts for a video, but not the menu music's (which runs mpv without a config) or the player inside the window under Transparent Background (libmpv, which reads no `mpv.conf`).  Please see [ARCHITECTURE.md → How mpv flags are layered](ARCHITECTURE.md#how-mpv-flags-are-layered-the-precedence-cascade) for how the two layer.

**Exit to Terminal and Restart**

- If you have the autostart service installed, the Quit dialog gains an `Exit to Terminal` option alongside `Power Off`. Choosing that will drop you to a login shell on the Pi instead of powering off, and leaves autostart intact for subsequent reboots. 
- It also offers `Restart`, which reboots the Pi. An install from before it was added needs `install.sh` run again to get it, since the service's stop helper is what reboots.
- To get back into OSD/OS from that shell you can do one of the following:
    1. (*Recommended*) type `sudo systemctl start osdos` to start up OSD/OS and the autostart service again
    2. type `sudo reboot` to reboot and start up the device from scratch (which will also restart the autostart service)
    3. type `osdos` which will relaunch the app unmanaged in your shell; here the Quit dialog shows the plain Yes/No menu and selecting Yes will just return you to the shell rather than powering off

### Update

**From within the app (recommended):** go to `Settings → System → Update`, check for updates, download, and choose Apply & Restart. Your settings will be retained. Only a newer release is ever offered, and if the power goes out while the update is being swapped in, the next start puts the previous version back whole and applies the update again.

> Installs made before in-app updates were possible need to re-run the install script **once** (just follow the steps below).  Doing that will pick up the new launcher.  There is a check on the Update screen that will let you know if that's the case for you.

**Via the install script** (also works any time; your settings will be retained):

1) SSH into your Raspberry Pi
2) Re-run the install script
    ```bash
    bash <(curl -fsSL https://github.com/mehmetraif/OSD-OS/releases/latest/download/install.sh)
    ```
3) When it asks to "`Install systemd autostart service? [y/N]`"
    - If you already have autostart set up please answer `Y`, which brings the service and its helpers up to date (the next prompt offers the user the service already runs as). Answering `N` keeps your existing service as it is and brings its helpers up to date, and the app files still go to its user, which in-app updates rely on
    - If you don't have autostart installed and want to keep it that way just answer `N`
    - And if you want to turn on autostart please answer `Y`
    - On the OSD/OS image you won't be asked: the script keeps the image's own service as it is and just brings the app and its helpers up to date
    - On a system that starts a desktop at boot (Raspberry Pi OS with desktop), the service can't have the screen: the script offers to boot to the console instead (the desktop stays installed; `sudo systemctl set-default graphical.target` brings it back). Keeping the desktop leaves autostart off, and you start OSD/OS from a terminal with `osdos`
    - If the script warns that the user can't write `/opt/osdos`, in-app updates won't be able to apply until that user can
4) Once that completes just run `sudo reboot` and when your pi restarts you'll be on the latest version

### Uninstall

1) If you installed the autostart service, stop and remove it first (stopping it from outside leaves the Pi on):

    ```bash
    sudo systemctl disable --now osdos.service osdos-display.socket osdos-wifi.socket osdos-name.socket osdos-system.socket osdos-game.socket
    sudo systemctl unmask getty@tty1.service autovt@.service
    sudo rm -f /etc/systemd/system/osdos.service /etc/systemd/system/osdos-terminal.service /usr/local/bin/osdos-stop
    sudo rm -f /etc/systemd/system/osdos-display.socket /etc/systemd/system/osdos-display@.service
    sudo rm -f /etc/systemd/system/osdos-wifi.socket /etc/systemd/system/osdos-wifi@.service
    sudo rm -f /etc/systemd/system/osdos-name.socket /etc/systemd/system/osdos-name@.service
    sudo rm -f /etc/systemd/system/osdos-system.socket /etc/systemd/system/osdos-system@.service
    sudo rm -f /etc/systemd/system/osdos-game.socket /etc/systemd/system/osdos-game@.service
    sudo rm -f /etc/polkit-1/rules.d/50-osdos-networkmanager.rules
    sudo systemctl disable --now osdos-netplay-priority.service
    sudo rm -f /etc/systemd/system/osdos-netplay-priority.service /usr/lib/osdos/netplay-priority.nft
    sudo systemctl disable --now osdos-firewall.service
    sudo rm -f /etc/systemd/system/osdos-firewall.service /etc/systemd/system/osdos-firewall-networks.service
    sudo rm -f /usr/lib/osdos/firewall.nft /usr/lib/osdos/firewall-networks /etc/osdos-firewall-networks
    sudo rm -f /etc/NetworkManager/conf.d/osdos-wifi-powersave.conf
    sudo systemctl daemon-reload
    ```

2) Then remove OSD/OS itself, and the udev rule the installer added, via terminal or over SSH. Your SD card is then free for other things:

    ```bash
    sudo rm -rf /opt/osdos
    sudo rm -f /usr/local/bin/osdos /etc/udev/rules.d/99-osdos-tty.rules
    ```

## On a PC, from a USB stick

The **OSD/OS image for PCs** is a whole system on a USB stick: the PC starts straight into OSD/OS, as a Raspberry Pi does, and what is on its own disk stays as it is until you choose [Install to Disk](#put-it-on-the-pcs-disk).

### Requirements

- A PC with a 64-bit Intel or AMD processor and 2 GB of memory or more, whether it starts by **UEFI** (nearly every PC since 2012) or by the older **BIOS**. Graphics by Intel, AMD, or NVIDIA from the GTX 750 on.
- Or a computer or board with an **arm64** processor whose firmware starts it by UEFI. For a Raspberry Pi, use [its own image](#on-a-raspberry-pi).
- A USB stick of 16 GB or more, whose contents are erased. A USB 3 stick or SSD starts faster.
- A keyboard, a remote or a gamepad.

### Steps

1. Download `OSD-OS-<version>-pc-x86_64.img.xz` from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest), or `OSD-OS-<version>-pc-arm64.img.xz` for an arm64 one. Don't unpack it. From a terminal, `curl -fsSL https://osdos.tv/get.sh | sh -s -- pc` (`pc-arm64` in place of `pc` for the arm64 one) downloads it into the current folder and checks it against the SHA-256 GitHub keeps for it (`iex "& { $(irm https://osdos.tv/get.ps1) } pc"` in Windows PowerShell).
2. Write it to the stick with [Raspberry Pi Imager](https://www.raspberrypi.com/software/) (**No filtering**, **Use custom**, and no OS customisation, which is for Raspberry Pi OS alone) or [balenaEtcher](https://etcher.balena.io/).
3. Optionally, put an `osdos-setup.json` from [OSD/OS Setup](https://osdos.tv/setup/) on the stick's **bootfs** drive: Wi-Fi, accounts and settings before the first start.
4. With the stick in, switch the PC on and open its boot menu (often F12, F11, F10, F8 or Esc right after switching on), and choose the stick, with **UEFI** in its name if it is listed twice.

The first start lays out the stick and takes a little longer. The rest of the stick becomes the **OSD-OS** drive for films and games, which Windows and macOS open too.

**If the PC refuses the stick** with a Secure Boot message, its firmware doesn't trust the certificate Linux's loaders are signed with: some newer PCs come that way. In the firmware's setup, under Secure Boot, turn on **Allow Microsoft 3rd Party UEFI CA**, or turn Secure Boot off.

### An NVIDIA card

With Secure Boot off, NVIDIA's driver starts by itself. With it on, the PC has to be told once to trust it: Settings → System → **NVIDIA Driver** shows a password and restarts the PC, and on the blue screen that follows press any key within ten seconds, choose **Enroll MOK → Continue → Yes**, type the password and choose **Reboot**. That takes a keyboard. Until then the picture comes from Linux's own driver, more slowly.

### An arcade monitor or a CRT TV

An arcade cabinet's 15 kHz monitor, or a CRT TV with a SCART socket, can be wired to one of the PC's own outputs, with Secure Boot left on. Set it up with an ordinary monitor or TV connected:

1. Settings → Screen → **Display Output**. Each output is listed with its pictures: **240p** for most arcade monitors and CRT TVs (**288p** at PAL's 50 Hz), **480i** and **576i** with twice the lines, which flicker, and **25 kHz** and **31 kHz** for medium resolution, VGA and tri-sync monitors.
2. Choose the output the CRT will be on, then **Switch and Power Off**.
3. Connect the CRT, but leave it off. Switch the PC on, and turn the CRT on once OSD/OS is up, half a minute or so later: **the PC's own start-up screens have a higher scan rate, which can damage a 15 kHz monitor**. A monitor with a sync guard, or a J-PAC between the PC and a cabinet's JAMMA harness, which lets only 15 kHz through, does this for you.
4. Choose **Keep** within 60 seconds, or the output before comes back by itself.

- **The output.** Best is an analogue one: VGA, or the analogue pins of DVI-I (AMD's cards up to about the R9 280X, NVIDIA's up to the GTX 900 series, a mainboard's VGA). HDMI and DisplayPort carry no analogue picture and need an adapter to VGA; the outputs are listed while something is on them, and not every adapter passes 15 kHz.
- **The cable.** The outputs have separate syncs. A cabinet's monitor takes them as they are or through its harness; SCART needs them combined into one, by a VGA to SCART cable or box made for 15 kHz.
- *This is new and hasn't been tried on a real monitor yet: please tell us how it goes in an [issue](https://github.com/mehmetraif/OSD-OS/issues).*

### Netflix and Prime Video

The first time one of them opens, OSD/OS downloads Widevine, the content protection both need, from Google (about 20 MB). On an arm64 PC there is none, and the two don't play.

### Put it on the PC's disk

Settings → System → **Install to Disk**, with the PC started from the stick. **It erases the whole disk you choose**, Windows included. Where there is something on it, the screen then asks once more in plain letters: hold any button of the remote, pad or keyboard for three seconds. A short press, or a minute without one, erases nothing. OSD/OS then comes back and shows how far it is. Your settings, Wi-Fi networks and games come along, and the films on the stick where they fit. When it is done, turn the PC off, take the stick out and switch it on again.

### In a virtual machine

For VMware, VirtualBox and other virtual machines there is an ISO, `OSD-OS-<version>-pc-x86_64.iso` (`-pc-arm64.iso` on an arm64 computer, such as an Apple Silicon Mac), which OSD/OS starts and installs from.

1. Download it from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest), or with `curl -fsSL https://osdos.tv/get.sh | sh -s -- iso` (`iex "& { $(irm https://osdos.tv/get.ps1) } iso"` in Windows PowerShell).
2. Make a new virtual machine and choose the ISO as its installer disc image. If it asks for the system, choose **Linux**, **Debian 64-bit**. Give it 4 GB of memory (2 GB at the least) and a disk of 32 GB or more. Its firmware can stay as it is, BIOS or UEFI.
3. Start it. OSD/OS comes up from the ISO after half a minute or so and asks whether to install: choose **Install to Disk**, then the disk.
4. When it is done, restart it. It starts from its disk, and the ISO can stay in.

**Try It First** leaves the disk alone: OSD/OS then runs from the ISO, in memory, and what you set or download is gone once the machine is off. Settings → System → **Install to Disk** installs it later.

For smoother menus, turn on the virtual machine's **3D graphics** (VMware: Display → Accelerate 3D graphics; VirtualBox: Display → Enable 3D Acceleration).

The ISO also starts a real PC, from a DVD or from a USB stick it was written to, to install OSD/OS to the PC's disk. To keep OSD/OS on a stick, use the image above.

### Update

Settings → System → **Update**, as on a Raspberry Pi.

### Uninstall

Nothing was installed until you chose Install to Disk: take the stick or the ISO out. Raspberry Pi Imager's **Erase** makes it an ordinary stick again.

## On macOS (ARM)

If you don't have a Raspberry Pi and would like to try OSD/OS, I also provide a build for macOS on Apple Silicon.  You can download a DMG archive from the latest release and run it on your mac following these steps...

### Requirements

- An Apple Silicon Mac running the latest version of macOS (it will not work on Intel based devices)
- Internet Access (either WiFi or network cable will work)

### Steps

1. Download the DMG archive from the latest release. Or in Terminal: `curl -fsSL https://osdos.tv/get.sh | sh` downloads it into the current folder and checks it against the SHA-256 GitHub keeps for it.
2. Mount it and move the osdos.app into your Applications folder
3. Make sure you have mpv installed (OSD/OS requires MPV for playback): `brew install mpv`. For menu music in MIDI or a tracker's XM, MOD, S3M or IT, also `brew install fluid-synth libopenmpt`, with a General MIDI SoundFont (`.sf2`) in the data folder's `soundfonts` (`~/Library/Application Support/OSD-OS/soundfonts/`).
4. Double click the app (`osdos.app`) and it should open full screen. If macOS refuses to open it because it can't check it (a release that isn't notarized; its notes say so), go to System Settings → Privacy & Security and choose **Open Anyway**, or run `xattr -dr com.apple.quarantine /Applications/osdos.app` and open it again. You need to do this only the first time you open it.
5. On macOS 15 or later, the first time OSD/OS looks on your local network (a Plex, Jellyfin or Emby server at home, LAN Play), macOS asks whether it may: choose **Allow**. To change it later: System Settings → Privacy & Security → Local Network.

### Post Install

**Modules**

- The Local Files and Playlists modules will be enabled by default and you can open settings to enable any other modules you would like to display. 
- Please see the [Modules](https://github.com/mehmetraif/OSD-OS/wiki/Modules) pages in the wiki for details on any additional set up that may be needed for the modules you'd like to use.
- **Netflix, Prime Video and YouTube's sign-in** open in Google Chrome (`brew install --cask google-chrome`), or Chromium, in `/Applications` or `~/Applications`; Netflix and Prime Video open in Safari where there is neither. Holding back on a gamepad closes Chrome or Chromium as `⌘Q` does, saving a fresh sign-in; Safari is quit with `⌘Q`.

**Settings from OSD/OS Setup**

- Choose the settings on [OSD/OS Setup](https://osdos.tv/setup/), press **Copy for a computer** there, then Settings → System → **Paste OSD/OS Setup** in OSD/OS and **Paste**: its own settings and the RetroAchievements account are set at once.
- Or save the page's `osdos-setup.json` in `~/Library/Application Support/OSD-OS/`, or in the folder `osdos.app` is in: OSD/OS applies it at its next start, says what it set, and deletes the file, which holds the account's password.
- The device's name, the display output, Wi-Fi and the system's settings are set on an OSD/OS card alone, and left as they are on a Mac.

### Update

**From within the app (recommended):** go to `Settings → System → Update`, check for updates, download, and choose Apply & Relaunch — the app will swap itself in `/Applications` and reopen on the new version. Your settings will be retained.

Or manually:
1. Download the DMG archive from the latest release
2. Mount it and move the osdos.app into your Applications folder to overwrite your existing version. *Your existing settings will be retained and it's safe to overwrite*
3. If macOS refuses to open the new version, allow it as in step 4 of the steps above.

### Uninstall

- Remove it just like you would any application on macOS
- Remove the configuration files in `~/Library/Application Support/OSD-OS/`

## On SteamOS / Linux x86_64

For **SteamOS** and other x86_64 Linux distros, OSD/OS ships as an **AppImage**. mpv is bundled, so there is nothing else to install; it runs on stock SteamOS without any additional package installs.

To turn a whole PC into an OSD/OS machine, the [image for PCs](#on-a-pc-from-a-usb-stick) is simpler. On a PC running **Debian 13 (trixie) without a desktop**, `install.sh` installs OSD/OS as on a Raspberry Pi ([step 5](#steps) above): the release's `OSD-OS-<version>-linux-x86_64.tar.gz` into `/opt/osdos`, with Debian's packages and, if you choose it, the service that starts the app on the console at boot. A minimal Debian may have no `curl`: install it first (`apt install curl`, as root). The script runs as root on a system without `sudo`, and it adds what Raspberry Pi OS Lite has and a minimal Debian may not (ALSA's mixer tools, NetworkManager, BlueZ, `iw`, `rfkill`). Settings → System → Update updates it from the same tarball. The settings that only a Raspberry Pi has (Display Output, the JAMMA board) aren't offered on a PC. Settings → System's Keyboard and Settings → Network → Wi-Fi's country are set without Raspberry Pi OS's `raspi-config` there: the keyboard in `/etc/default/keyboard`, and the country as the Wi-Fi driver's option in `/etc/modprobe.d/osdos-wifi-country.conf`, which the next start reads (the change applies at once too, and switches Wi-Fi on). That takes the launcher of an `install.sh` from this release or later (launcher API 13): where an older one installed OSD/OS, the two rows are dimmed and say so until `install.sh` is run again. Settings → Sound → Audio Output lists each of the PC's sound outputs apart, its HDMI and DisplayPort ports and its analog jack (**HDMI 0 (HDA Intel PCH)**, **Analog (HDA Intel PCH)**), and on **Auto** plays through the HDMI or DisplayPort output with a screen on it, else ALSA's default. An `/etc/asound.conf` as in the Raspberry Pi's [Post Install](#post-install) keeps Auto on ALSA's default; an `audio-device=` line in `mpv.conf` doesn't apply while Auto plays through HDMI ([Audio Output](https://github.com/mehmetraif/OSD-OS/wiki/Audio-Output#a-pcs-outputs)).

### Requirements

- SteamOS or an x86_64 Linux machine running a graphical session: X11, or Wayland with XWayland available (the AppImage ships Qt's `xcb` platform plugin)
- Internet access

The AppImage carries its own copy of the Wayland client libraries and uses them only if the system has none, so X11-only distributions that ship no Wayland at all (e.g. Batocera and similar buildroot-based images) should be able to run it too.

### Steps

> **Note for SteamOS**: please switch to Desktop Mode for the following steps

1. Download `OSD-OS-linux-x86_64.AppImage` from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest). Or from a terminal: `curl -fsSL https://osdos.tv/get.sh | sh` downloads it into the current folder, checks it against the SHA-256 GitHub keeps for it and makes it executable, which is step 2.
2. In your file manager, right-click the file → **Properties → Permissions** → tick *Is executable* (or run `chmod +x` on it from terminal).
3. Double-click to launch. The Local Files and Playlists modules are enabled by default; open Settings to enable others (see the [Modules](https://github.com/mehmetraif/OSD-OS/wiki/Modules) pages in the wiki for details on each).

### Post Install

**Modules**

- The Local Files and Playlists modules will be enabled by default and you can open settings to enable any other modules you would like to display. 
- Please see the [Modules](https://github.com/mehmetraif/OSD-OS/wiki/Modules) pages in the wiki for details on any additional set up that may be needed for the modules you'd like to use.

**SteamOS Gaming Mode**

- To run OSD/OS from SteamOS Gaming Mode...
- In Desktop Mode, open **Steam → Games → Add a Non-Steam Game to My Library**, click **Browse**, and select the AppImage (`OSD-OS-linux-x86_64.AppImage`).
- When in Gaming Mode it will appear in your library under "Non Steam Games".
- **Controllers:** start OSD/OS from Steam (Gaming Mode, or from the library in Desktop Mode), so that Steam Input hands it each controller as a pad of its own, the Steam Deck's built-in one included, and it hands them on to the Arcade's games. Started from the file manager while Steam runs, Steam's Desktop Configuration sends keys and mouse clicks for the Deck's controls as well, and each press may then act twice.
- **Arcade:** MAME and RetroArch can't be installed on SteamOS's system, but their Flathub apps can: **MAME** (`org.mamedev.MAME`) and **RetroArch** (`org.libretro.RetroArch`) from Discover in Desktop Mode. OSD/OS finds them there, plays MAME's games in MAME's app, and gives RetroArch's app FinalBurn Neo's core from the AppImage as a copy in its data folder. Put the games in `~/.local/share/OSD-OS/media/Games/Arcade`, or on the SD card with **Settings → Arcade → Games Folder**: both apps see them there.
- **Netflix, Prime Video and YouTube's sign-in:** they open in a browser, which SteamOS's system can't take either, but Flathub's can be installed from Discover in Desktop Mode: **Google Chrome** (`com.google.Chrome`), which has the Widevine Netflix and Prime Video need, or **Chromium** (`org.chromium.Chromium`). OSD/OS finds them there, Chrome first, and gives the browser its profile for each service in the data folder, where the sign-in is kept and YouTube reads it.
- **YouTube:** yt-dlp isn't inside the AppImage, and SteamOS's system can't take it, but OSD/OS looks in its data folder first: put yt-dlp from [github.com/yt-dlp/yt-dlp](https://github.com/yt-dlp/yt-dlp/releases/latest) at `~/.local/share/OSD-OS/bin/yt-dlp` and make it executable (`chmod +x`), where `yt-dlp -U` keeps it up to date.
- **What a screen says is missing:** under **… is not installed**, OSD/OS says what to do on SteamOS: the app's id to install from Discover, or the data folder's `bin` for yt-dlp, never a package. Fedora's Atomic desktops (Silverblue, Kinoite) and Bazzite get the same, with `flatpak install flathub` and the app's id.
- There is a set of artwork available [here](https://github.com/anthonycaccese/240-MP/discussions/249#discussioncomment-18115953) that can be used for Gaming Mode grid display.

**Settings from OSD/OS Setup**

- Choose the settings on [OSD/OS Setup](https://osdos.tv/setup/), press **Copy for a computer** there, then Settings → System → **Paste OSD/OS Setup** in OSD/OS and **Paste**: its own settings and the RetroAchievements account are set at once.
- Or save the page's `osdos-setup.json` in `~/.local/share/OSD-OS/`, or beside the AppImage: OSD/OS applies it at its next start, says what it set, and deletes the file, which holds the account's password.
- The device's name, the display output, Wi-Fi and the system's settings are set on an OSD/OS card alone, and left as they are on a computer.

### Update

- **From within the app (recommended):** go to `Settings → System → Update`, check for updates, download, and choose **Quit & Apply on Next Launch**. 
- The app verifies the download, swaps the new `.AppImage` over your current one in place (keeping a `.bak` of the previous version until the new one launches cleanly). The new file is copied beside the current one first and takes its name in a single step, so a power cut on the way leaves the old version or the new one, never half a file. 
- In Desktop Mode the app then starts again on the new version by itself. In **Gaming Mode** the app needs to close after applying; so simply relaunch it from your Steam library to pick up the new version (the file path is unchanged, so your existing shortcut will still work). 
- Your settings in `~/.local/share/OSD-OS/` are retained.
- If the app is stored in a read-only location the in-app update can't write to then the update screen simply point you at the [Releases page](https://github.com/mehmetraif/OSD-OS/releases/latest) to download and replace the `.AppImage` manually.

### Uninstall

- Delete the `.AppImage` file (and remove it from Steam if you added it as a non-Steam game)
- Remove the configuration files in `~/.local/share/OSD-OS/`

## On Windows (x64)

For Windows 11 on x64, OSD/OS comes as a zip: one folder, `osdos`, with `osdos.exe`, Qt and the libraries it needs, and OSD/OS's own files. Nothing is installed: the folder runs from wherever you put it. *It is tried on a Windows 11 PC, LAN Play with the Raspberry Pis included.*

### Requirements

- Windows 11 on an x64 PC
- Internet access
- mpv, which plays the videos (step 3)

### Steps

1. Download `OSD-OS-<version>-windows-x64.zip` from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest). Or in PowerShell: `irm https://osdos.tv/get.ps1 | iex` downloads it into the current folder, checks it against the SHA-256 GitHub keeps for it and unzips it there, which is step 2.
2. Unzip it where you want to keep OSD/OS, for example in `C:\Games`. It unpacks to one folder, `osdos`.
3. Download a Windows build of mpv from [mpv.io](https://mpv.io/installation/) and put its folder inside `osdos` as `mpv`, or `mpv.exe` beside `osdos.exe`; mpv anywhere on the `PATH` works too.
4. Double-click `osdos.exe`. Windows may stop the first start of a program it doesn't know yet (**Windows protected your PC**): choose **More info**, then **Run anyway**.

### Post Install

**Modules**

- The Local Files and Playlists modules will be enabled by default and you can open settings to enable any other modules you would like to display.
- Please see the [Modules](https://github.com/mehmetraif/OSD-OS/wiki/Modules) pages in the wiki for details on any additional set up that may be needed for the modules you'd like to use.

**Arcade**

- FinalBurn Neo's core comes with OSD/OS, beside `osdos.exe`. Settings → Arcade → **MAME** downloads MAME, and Settings → Arcade → **FinalBurn Neo** downloads RetroArch. All three are the versions the OSD/OS image has, so a PC plays online and over the local network with a Pi ([The same engines on every machine](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#the-same-engines-on-every-machine)).

**YouTube**

- Put `yt-dlp.exe` in the data folder's `bin` folder (`%APPDATA%\OSD-OS\bin\`), beside `osdos.exe` or on the `PATH`, and `deno.exe` on the `PATH`.

**A window on the desktop**

- Settings → Screen → **Window Mode** shows OSD/OS in a window on the desktop instead of the whole screen; F11 or Alt+Enter switches at any time.

**Settings from OSD/OS Setup**

- Choose the settings on [OSD/OS Setup](https://osdos.tv/setup/), press **Copy for a computer** there, then Settings → System → **Paste OSD/OS Setup** in OSD/OS and **Paste**: its own settings and the RetroAchievements account are set at once.
- Or save the page's `osdos-setup.json` in `%APPDATA%\OSD-OS\`, or in the `osdos` folder beside `osdos.exe`: OSD/OS applies it at its next start, says what it set, and deletes the file, which holds the account's password.
- The device's name, the display output, Wi-Fi and the system's settings are set on an OSD/OS card alone, and left as they are on a PC.

**LAN games through Windows Firewall**

- Windows Defender Firewall lets in nothing that no rule allows, and the machines joining a game on the local network have to reach the PC that hosts it: RetroArch's game at TCP port 55435 and its answer to the network's question at UDP 55435, OSD/OS's own answers at UDP 55436 (the ports it gives each machine joining, and a recomp engine's game it answers for), the files of the game it hosts at TCP 55436, for the players who don't have it, and a recomp engine's game at UDP 7845. Windows asks the first time each program waits on a port (**Windows Security Alert**), in a box a game on the whole screen may hide, and lets nothing in until it is answered. OSD/OS sets no rule and never asks for an administrator; to let these in from the PC's own network alone, run this once in PowerShell as administrator (Start, right-click **Terminal**, **Run as administrator**), on each Windows PC that plays on the local network:

  ```powershell
  New-NetFirewallRule -DisplayName "OSD/OS LAN Play (RetroArch)" -Group "OSD/OS" -Direction Inbound -Action Allow -Profile Private -RemoteAddress LocalSubnet -Protocol TCP -LocalPort 55435
  New-NetFirewallRule -DisplayName "OSD/OS LAN Play (rooms and ports)" -Group "OSD/OS" -Direction Inbound -Action Allow -Profile Private -RemoteAddress LocalSubnet -Protocol UDP -LocalPort 55435,55436
  New-NetFirewallRule -DisplayName "OSD/OS LAN Play (game files)" -Group "OSD/OS" -Direction Inbound -Action Allow -Profile Private -RemoteAddress LocalSubnet -Protocol TCP -LocalPort 55436
  New-NetFirewallRule -DisplayName "OSD/OS LAN Play (recomp engines)" -Group "OSD/OS" -Direction Inbound -Action Allow -Profile Private -RemoteAddress LocalSubnet -Protocol UDP -LocalPort 7845
  ```

  The rules go by the port, whichever program listens there, as RetroArch may be in one of several folders and the recomp engines are a program per game. They let in only the machines on the PC's own network (`LocalSubnet`), and only while Windows counts that network as private: Settings → Network & internet → the network's properties → **Network profile type** → **Private network** (Windows puts a network it joins for the first time on Public). They stay through restarts. `Get-NetFirewallRule -Group "OSD/OS"` shows them, and this removes them:

  ```powershell
  Remove-NetFirewallRule -Group "OSD/OS"
  ```

- A program turned away at Windows' question (**Cancel**), before the rules were set or after, keeps a rule that blocks it, and a rule that blocks wins over the rules above: answer **Allow** should Windows ask. This lists such rules for OSD/OS, for a RetroArch, and for the programs OSD/OS downloaded into its data folder (the recomp engines' among them); with `| Remove-NetFirewallRule` added at the end, it removes them:

  ```powershell
  Get-NetFirewallApplicationFilter | Where-Object Program -match '\\OSD-OS\\arcade\\|retroarch\.exe$|osdos\.exe$' | Get-NetFirewallRule | Where-Object { $_.Direction -eq 'Inbound' -and $_.Action -eq 'Block' }
  ```

**LAN games ahead on Wi-Fi**

- The OSD/OS image's Raspberry Pis mark the packets of a game on the local network CS4, the mark Wi-Fi sends ahead of other traffic. Windows doesn't let a program mark its own packets: a QoS policy does, and only an administrator can set one. OSD/OS sets none and never asks for an administrator; set it once yourself, in PowerShell run as administrator (Start, right-click **Terminal**, **Run as administrator**):

  ```powershell
  New-NetQosPolicy -Name OSDOS-LAN -AppPathNameMatchCondition retroarch.exe -IPProtocolMatchCondition TCP -IPPortMatchCondition 55435 -DSCPAction 32 -NetworkProfile All
  ```

  It marks RetroArch's TCP packets to and from port 55435, its game's, DSCP 32 (CS4), on every network the PC is on; a game online on that port is marked as well, which most internet providers clear. It stays through restarts. `Get-NetQosPolicy -Name OSDOS-LAN` shows it, and this removes it:

  ```powershell
  Remove-NetQosPolicy -Name OSDOS-LAN -Confirm:$false
  ```

  The recomp engines' LAN games (CPS-2 Recomp, SF3comp, Spelunkomp, Neogecomp) are a program per game, so their policy goes by the port alone, UDP 7845, whichever program sends:

  ```powershell
  New-NetQosPolicy -Name OSDOS-LAN-RECOMP -IPProtocolMatchCondition UDP -IPPortMatchCondition 7845 -DSCPAction 32 -NetworkProfile All
  ```

  `Remove-NetQosPolicy -Name OSDOS-LAN-RECOMP -Confirm:$false` removes it.

- It matters where the PC's packets reach a Pi over Wi-Fi, most when the PC hosts in **Smooth** ([Online and LAN Play → Speed](https://github.com/mehmetraif/OSD-OS/wiki/Online-and-LAN-Play#speed)). Some routers clear the mark. To see whether yours keeps it, on a Pi joined to the PC's game (with `tcpdump`: `sudo apt install tcpdump`), with the PC's address:

  ```sh
  sudo tcpdump -ni wlan0 -v -c 20 'tcp port 55435 and src host 192.168.1.30' | grep -o 'tos 0x[0-9a-f]*'
  ```

  `tos 0x80` on each line is CS4, as the PC marked it; `tos 0x0` is unmarked.

**The log**

- OSD/OS opens no console window. It writes its log to `%APPDATA%\OSD-OS\osdos.log`, the run before's kept as `osdos-previous.log`; started from a Command Prompt or PowerShell, it writes it there as well.

### Update

Settings → System → Update says when a newer version is out and names its zip, but on Windows it doesn't put the new version in place itself:

1. Download the new `OSD-OS-<version>-windows-x64.zip` from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest).
2. Close OSD/OS, delete the old `osdos` folder and unzip the new one in its place. *Your settings are in `%APPDATA%\OSD-OS\`, apart from the app, and stay as they are, as do the MAME and RetroArch it downloaded.*
3. If mpv was inside the old folder, put it in the new one again.

### Uninstall

- Delete the `osdos` folder
- Delete `%APPDATA%\OSD-OS\`: your settings, and the MAME and RetroArch OSD/OS downloaded
- If you set the QoS policy for LAN games, remove it: `Remove-NetQosPolicy -Name OSDOS-LAN -Confirm:$false`, in PowerShell run as administrator
- If you set the firewall rules for LAN games, remove them: `Remove-NetFirewallRule -Group "OSD/OS"`, in PowerShell run as administrator

## On FreeBSD (amd64)

For FreeBSD 15 on an amd64 PC, OSD/OS comes as a FreeBSD package, `OSD-OS-<version>-freebsd-amd64.pkg`: the app, and FinalBurn Neo's core for the Arcade module, built for FreeBSD from its source, as libretro has no FreeBSD build of it, and the game programs of CPS-2 Recomp, Neogecomp, Spelunkomp and SF3comp, built from their source with none of a game's code in them, as none of them has a FreeBSD release. Qt 6, SDL2, SDL 3, curl and mpv are FreeBSD's own packages. OSD/OS runs on your desktop, X11 or Wayland, on the whole screen or in a window. *The package is built, installed and started in a FreeBSD virtual machine for every release; it hasn't been tried on a FreeBSD computer yet.*

### Requirements

- FreeBSD 15 on an amd64 PC, with a desktop
- Internet access

### Steps

1. Download `OSD-OS-<version>-freebsd-amd64.pkg` from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest). Or from a terminal: `fetch -qo - https://osdos.tv/get.sh | sh` downloads it into the current folder, checks it against the SHA-256 GitHub keeps for it and gives the commands of step 2.
2. As root, install the packages it needs, then OSD/OS:
    ```sh
    pkg install -y qt6-base qt6-declarative qt6-svg sdl2 minizip mpv
    pkg add OSD-OS-<version>-freebsd-amd64.pkg
    ```
3. Start it from your desktop's terminal: `osdos`.

### Post Install

**Arcade**

- MAME and RetroArch are FreeBSD's packages: `pkg install mame retroarch` as root. FinalBurn Neo's core comes with OSD/OS; Settings → Arcade → FinalBurn Neo shows it, with the games it knows. With RetroArch there, FinalBurn Neo's games play with RetroAchievements and online play, as on the other systems.

**YouTube**

- `pkg install yt-dlp` as root.
- For **Sign In**, Chromium too: `pkg install chromium` as root, whose `chrome` opens Google's sign-in.

**Settings from OSD/OS Setup**

- Choose the settings on [OSD/OS Setup](https://osdos.tv/setup/), press **Copy for a computer** there, then Settings → System → **Paste OSD/OS Setup** in OSD/OS; or save the page's `osdos-setup.json` in `~/.local/share/OSD-OS/`, which OSD/OS applies at its next start.

**What a FreeBSD PC doesn't have**

- What is the Pi's stays the Pi's, as on a Mac: Display Output, Audio Output's cards (the default device plays), Bluetooth and Wi-Fi (the system's own tools) and the JAMMA board. Netflix and Prime Video aren't there: no browser on FreeBSD has the Widevine they need.

### Update

Settings → System → Update says when a newer version is out and names its package. Download it from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest) and add it as root, which puts it in the place of the version installed: `pkg add OSD-OS-<version>-freebsd-amd64.pkg`. *Your settings are in `~/.local/share/OSD-OS/` and stay as they are.*

### Uninstall

- `pkg delete osdos` as root
- Delete `~/.local/share/OSD-OS/`: your settings

## On OpenBSD (amd64)

For OpenBSD 8.0 on an amd64 PC, OSD/OS comes as an OpenBSD package, `OSD-OS-<number>-openbsd-amd64.tgz`: the app, and FinalBurn Neo's core for the Arcade module, built for OpenBSD from its source, as neither libretro nor OpenBSD's packages have one, and the game programs of CPS-2 Recomp, Neogecomp, Spelunkomp and SF3comp, built from their source with none of a game's code in them, as none of them has an OpenBSD release. Qt 6, SDL2, SDL 3, curl and mpv are OpenBSD's own packages, which come with it. OSD/OS runs on your desktop, on the whole screen or in a window. *The package is built, installed and started in an OpenBSD virtual machine for every release; it hasn't been tried on an OpenBSD computer yet.*

Unlike the release's other files, it is named by the release's number without its `v`: `OSD-OS-0.0.24-openbsd-amd64.tgz` for v0.0.24. `pkg_add` takes a package's name from its file's, so keep the name the file is downloaded with, or `pkg_add` refuses it. On the system the package is called `OSD-OS`.

The package is made for one release of OpenBSD, 8.0 for now: OpenBSD's libraries change from one release to the next, so a newer OpenBSD needs the OSD/OS package built for it.

### Requirements

- OpenBSD 8.0 on an amd64 PC, with a desktop
- Internet access

### Steps

1. Download `OSD-OS-<number>-openbsd-amd64.tgz` from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest). Or from a terminal: `ftp -MVo - https://osdos.tv/get.sh | sh` downloads it into the current folder under the name it has, checks it against the SHA-256 GitHub keeps for it and gives the command of step 2.
2. As root, add it: the packages it needs come with it from your mirror.
    ```sh
    pkg_add -D unsigned OSD-OS-<number>-openbsd-amd64.tgz
    ```
    *`-D unsigned` because the package isn't signed with OpenBSD's key, which signs OpenBSD's own packages alone.*
3. Start it from your desktop's terminal: `osdos`.

### Post Install

**Arcade**

- MAME and RetroArch are OpenBSD's packages: `pkg_add mame retroarch` as root. FinalBurn Neo's core comes with OSD/OS; Settings → Arcade → FinalBurn Neo shows it, with the games it knows. With RetroArch there, FinalBurn Neo's games play with RetroAchievements and online play, as on the other systems.

**YouTube**

- `pkg_add yt-dlp` as root.
- For **Sign In**, Chromium too: `pkg_add chromium` as root, whose `chrome` opens Google's sign-in. Its profile, with the sign-in, is kept in `~/.config/chromium/osdos-youtube`, as OpenBSD's Chromium can open nothing else of your home folder but Downloads (unveil).

**Settings from OSD/OS Setup**

- Choose the settings on [OSD/OS Setup](https://osdos.tv/setup/), press **Copy for a computer** there, then Settings → System → **Paste OSD/OS Setup** in OSD/OS; or save the page's `osdos-setup.json` in `~/.local/share/OSD-OS/`, which OSD/OS applies at its next start.

**What an OpenBSD PC doesn't have**

- What is the Pi's stays the Pi's, as on a Mac: Display Output, Audio Output's cards (the default device plays, through sndio), Bluetooth and Wi-Fi (the system's own tools) and the JAMMA board. Netflix and Prime Video aren't there: no browser on OpenBSD has the Widevine they need.

### Update

Settings → System → Update says when a newer version is out and names its package. Download it from the [latest release](https://github.com/mehmetraif/OSD-OS/releases/latest) and add it as root, which updates the version installed: `pkg_add -D unsigned OSD-OS-<number>-openbsd-amd64.tgz`. *Your settings are in `~/.local/share/OSD-OS/` and stay as they are.*

### Uninstall

- `pkg_delete OSD-OS` as root
- Delete `~/.local/share/OSD-OS/`: your settings
