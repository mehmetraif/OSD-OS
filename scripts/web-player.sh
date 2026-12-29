#!/bin/sh
# Opens a streaming service's own web player full screen, for OSD/OS's Netflix
# and Prime Video modules, and Google's sign-in for its YouTube module
# (src/modules/web_player/WebPlayerBackend.h):
#
#   web-player.sh <service> <url> [letterbox|14:9|panscan|anamorphic]
#   web-player.sh --close <service>
#
# The module runs this as a takeover: on a headless Pi the app has handed the
# screen over before this starts, and takes it back once everything this
# starts has exited. Closing the browser (Ctrl+W or Alt+F4), or holding BACK in
# OSD/OS, ends the run.
#
# Holding BACK runs --close, which closes the browser the way Ctrl+W does, so
# that it saves what it holds first: Chromium writes new cookies, a sign-in
# among them, only every half minute, and stopping it outright loses them. It
# types Ctrl+W into cage (0.1.5 or later, for its virtual keyboard) with wtype;
# on a Mac it asks the run's Chrome alone to quit (SIGTERM, which Chrome takes
# as it takes Cmd+Q). It exits non-zero where it can't, for the app to stop the
# run instead.
#
# Needs a Chromium-based browser with Widevine, which these players require.
# On Raspberry Pi OS: `sudo apt install chromium libwidevinecdm0`, and `cage`
# to give the browser a screen when there is no desktop, with `wtype` for
# --close. On SteamOS, whose system takes no packages: Google Chrome
# (com.google.Chrome, which has Widevine) or Chromium (org.chromium.Chromium)
# from Flathub, which Discover installs. On FreeBSD and OpenBSD, Chromium's
# `chrome` (which has no Widevine there: YouTube's sign-in only). On a Mac,
# Google Chrome or Chromium, else Safari.
#
# The third argument is the module's Scaling setting: how a 16:9 picture fills
# a 4:3 screen (letterbox by default). Chromium only; Safari and Google Chrome
# on a Mac keep the player's own letterbox.
#
# In Chromium the page's text fields open an on-screen keyboard, for a remote
# or a pad (web-keyboard.js, beside this script), put in through a small
# extension made for each run. Google Chrome takes no such extension, nor does a
# Mac's browser get one: they are typed in with a real keyboard. The same
# extension opens Prime Video's titles from its search (web-title.js), which
# stays at its results without it, and keeps the browser from asking whether to
# leave a page (web-leave.js).
#
# Environment (optional):
#   OSDOS_WEB_PLAYER_UA  the browser's user agent (default: see below; its
#                        240-MP name, MP240_WEB_PLAYER_UA, still works)
#   OSDOS_KEYBOARD_COLORS
#                        the on-screen keyboard's two colours, the letters'
#                        and the ground's (#rrggbb #rrggbb): the menus'
#   AUDIODEV             the ALSA device Chromium plays through where it plays
#                        through ALSA (no sound server): Settings → Sound →
#                        Audio Output sets it for a device ALSA's default on
#                        its card doesn't reach, a PC's HDMI
#                        (hdmi:CARD=PCH,DEV=0); without it ALSA's default, on
#                        the card ALSA_CARD names
set -u

DATA=${DATA_ROOT:-${XDG_DATA_HOME:-$HOME/.local/share}/OSD-OS}

if [ "${1:-}" = "--close" ] && [ $# -eq 2 ]; then
    if [ "$(uname -s)" = Darwin ]; then
        # On a Mac the run is the browser itself (see below), its pid kept:
        # asked to quit, as long as that pid is still the browser on this
        # service's profile. A Safari run keeps none.
        { [ -r "$DATA/$2/pid" ] && read -r PID < "$DATA/$2/pid"; } || exit 1
        case "$PID" in
            ''|*[!0-9]*) exit 1 ;;
        esac
        case "$(ps -ww -p "$PID" -o args= 2>/dev/null)" in
            *" --user-data-dir=$DATA/$2/browser "*) kill -TERM "$PID" && exit 0 ;;
        esac
        exit 1
    fi
    # Where the run's cage is (see the end), and wtype to type into it:
    # Ctrl+Shift+W, which closes the window with every tab a page has opened
    # in it. A moment first, for the browser to take the new keyboard's
    # keymap: keys typed straight away are sometimes lost.
    WAYLAND_FILE=$DATA/$2/wayland
    { [ -r "$WAYLAND_FILE" ] && command -v wtype >/dev/null 2>&1; } || exit 1
    { read -r RUNTIME_DIR && read -r SOCKET; } < "$WAYLAND_FILE" || exit 1
    export XDG_RUNTIME_DIR="$RUNTIME_DIR" WAYLAND_DISPLAY="$SOCKET"
    wtype -s 300 -M ctrl -M shift -k w -m shift -m ctrl || exit 1
    # A page can have the browser ask whether to leave it, and nothing closes
    # until that is answered. web-leave.js keeps it from asking; where the
    # browser took no extension it is answered here, a second on: Enter is
    # its Leave. With the browser gone by then there is nothing to type into.
    sleep 1
    wtype -s 200 -k Return >/dev/null 2>&1
    exit 0
fi

if [ $# -lt 2 ] || [ $# -gt 3 ]; then
    echo "usage: $0 <service> <url> [letterbox|14:9|panscan|anamorphic]"
    echo "       $0 --close <service>"
    exit 2
fi
SERVICE=$1
URL=$2
SCALING=${3:-letterbox}
SYSTEM=$(uname -s)
# The browser's own profile for this service, so its sign-in survives between
# runs, and the extension made for each run, the on-screen keyboard, the title
# opened from a search, a page left without being asked and Scaling (below).
# WebPlayerBackend::browserProfile() says where the profile is, and signOut()
# deletes it.
PROFILE=$DATA/$SERVICE/browser
EXTENSION=$DATA/$SERVICE/extension
# What it was called while Scaling was all it did.
OLD_EXTENSION=$DATA/$SERVICE/scaling
if [ "$SYSTEM" = OpenBSD ]; then
    # OpenBSD's Chromium opens only what its unveil(2) list names
    # (/etc/chromium/unveil.main): of the home folder, its own folders and
    # Downloads.
    PROFILE=$HOME/.config/chromium/osdos-$SERVICE
    EXTENSION=$HOME/.config/chromium/osdos-$SERVICE-extension
    OLD_EXTENSION=$HOME/.config/chromium/osdos-$SERVICE-scaling
fi
# The service's folder too, which is the profile's elsewhere: cage's socket
# is noted there (below).
mkdir -p "$DATA/$SERVICE" "$PROFILE"

# The most the browser's cache takes in each service's profile, 128 MB:
# Chromium's own limit goes by the disk's free room, hundreds of megabytes
# each, and the profiles are on the system's partition, where an update needs
# room too. An older Chromium keeps video and sound in a cache apart, 64 MB.
DISK_CACHE=134217728
MEDIA_CACHE=67108864

if [ "$SYSTEM" = Darwin ]; then
    # Google Chrome's app, else Chromium's, in /Applications or ~/Applications
    # (as WebPlayerBackend looks for them), its program run as this run
    # itself, on its own profile: one open(1) started would be LaunchServices'
    # child, which the app's stop doesn't reach, left open in kiosk mode. The
    # run's pid, the browser's, kept for --close.
    for NAME in "Google Chrome" Chromium; do
        for FOLDER in /Applications "$HOME/Applications"; do
            APP=$FOLDER/$NAME.app/Contents/MacOS/$NAME
            if [ -f "$APP" ] && [ -x "$APP" ]; then
                printf '%s\n' "$$" > "$DATA/$SERVICE/pid"
                exec "$APP" --kiosk --no-first-run --user-data-dir="$PROFILE" \
                    --disk-cache-size="$DISK_CACHE" --media-cache-size="$MEDIA_CACHE" "$URL"
            fi
        done
    done
    # Only open(1) hands Safari an address: a new instance, so -W waits for
    # exactly this one, which stays open until it is quit (Cmd+Q).
    rm -f "$DATA/$SERVICE/pid"
    exec open -W -n -a Safari "$URL"
fi

# The same browsers, in the same order, as WebPlayerBackend::browserProgram()
# looks for. `chrome` is FreeBSD's and OpenBSD's Chromium.
BROWSER=
for candidate in chromium chromium-browser google-chrome-stable google-chrome chrome; do
    if command -v "$candidate" >/dev/null 2>&1; then
        BROWSER=$candidate
        break
    fi
done
# Then on Linux Flathub's, which put no command on the PATH (SteamOS's, from
# Discover): Google Chrome, which has Widevine, then Chromium, each by the
# launcher Flatpak exports for it, the user's installation before the
# system's, as src/util/Flatpak.h finds them.
FLATPAK_APP=
if [ -z "$BROWSER" ] && [ "$SYSTEM" = Linux ]; then
    for APP in com.google.Chrome org.chromium.Chromium; do
        for PLACE in "${FLATPAK_USER_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/flatpak}" \
                     "${FLATPAK_SYSTEM_DIR:-/var/lib/flatpak}"; do
            if [ -f "$PLACE/exports/bin/$APP" ] && [ -x "$PLACE/exports/bin/$APP" ]; then
                BROWSER=$PLACE/exports/bin/$APP
                FLATPAK_APP=$APP
                break 2
            fi
        done
    done
fi
if [ -z "$BROWSER" ]; then
    if command -v flatpak >/dev/null 2>&1 && ! command -v apt-get >/dev/null 2>&1; then
        # A system that takes Flathub's apps rather than packages: SteamOS.
        echo "No Chromium found. Install Google Chrome (com.google.Chrome, with Widevine) or Chromium (org.chromium.Chromium) from Flathub: on SteamOS, with Discover in Desktop Mode"
    else
        echo "No Chromium found. On Raspberry Pi OS: sudo apt install chromium libwidevinecdm0 cage wtype"
    fi
    exit 127
fi

set -- \
    --kiosk \
    --user-data-dir="$PROFILE" \
    --disk-cache-size="$DISK_CACHE" \
    --media-cache-size="$MEDIA_CACHE" \
    --no-first-run \
    --noerrdialogs \
    --disable-infobars \
    --hide-crash-restore-bubble \
    --password-store=basic \
    --autoplay-policy=no-user-gesture-required \
    --ozone-platform-hint=auto \
    --enable-spatial-navigation
# Audio Output's device where it gives one apart (AUDIODEV, above): Chromium's
# ALSA output opens ALSA's default otherwise.
if [ -n "${AUDIODEV:-}" ]; then
    set -- "$@" --alsa-output-device="$AUDIODEV"
fi

# Scaling: a stylesheet on the player's picture, through the extension made for
# this run. Transforms rather than object-fit, so it works whether a player
# sizes its video element to the window or to the picture: for a 16:9 picture,
# 14:9 is 8/7 larger (thinner bars, a little of the sides cut), pan & scan 4/3
# (the sides cut), and anamorphic 4/3 taller only (squeezed to fill, for a TV
# set to 16:9).
CSS=
case "$SCALING" in
    14:9)       CSS='video { transform: scale(1.142857) !important; }' ;;
    panscan)    CSS='video { transform: scale(1.333333) !important; }' ;;
    anamorphic) CSS='video { transform: scaleY(1.333333) !important; }' ;;
esac

# Whether the browser has the screen to itself (cage, below).
CONSOLE=true
if [ -n "${WAYLAND_DISPLAY:-}" ] || [ -n "${DISPLAY:-}" ]; then
    CONSOLE=false
fi

# The page the browser opens first.
FIRST=$URL
rm -rf "$EXTENSION" "$OLD_EXTENSION"
mkdir -p "$EXTENSION"
SCRIPTS=
case "$0" in
    */*) HERE=${0%/*} ;;
    *)   HERE=. ;;
esac
if [ -r "$HERE/web-keyboard.js" ]; then
    # The colours as given only where they are colours: they go into a script.
    INK=${OSDOS_KEYBOARD_COLORS:-}
    PAPER=${INK#* }
    # One word alone would be both.
    [ "$PAPER" = "$INK" ] && PAPER=
    INK=${INK%% *}
    for COLOR in "$INK" "$PAPER"; do
        case "$COLOR" in
            '#'[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]) ;;
            *) INK=''; PAPER='' ;;
        esac
    done
    printf 'globalThis.osdosKeyboard = { ink: "%s", paper: "%s", console: %s }\n' \
        "$INK" "$PAPER" "$CONSOLE" > "$EXTENSION/settings.js"
    cat "$HERE/web-keyboard.js" > "$EXTENSION/keyboard.js"
    # The menus' font, which the keyboard does without where there is none.
    cat "$HERE/../assets/fonts/VCR_OSD_MONO_1.001.ttf" > "$EXTENSION/font.ttf" 2>/dev/null \
        || rm -f "$EXTENSION/font.ttf"
    SCRIPTS='{ "matches": ["<all_urls>"], "js": ["settings.js", "keyboard.js"], "run_at": "document_start",
      "all_frames": true, "match_about_blank": true }'
fi
if [ -r "$HERE/web-title.js" ]; then
    cat "$HERE/web-title.js" > "$EXTENSION/title.js"
    SCRIPTS="${SCRIPTS:+$SCRIPTS,
    }"'{ "matches": ["<all_urls>"], "js": ["title.js"], "run_at": "document_start" }'
fi
if [ -r "$HERE/web-leave.js" ]; then
    cat "$HERE/web-leave.js" > "$EXTENSION/leave.js"
    SCRIPTS="${SCRIPTS:+$SCRIPTS,
    }"'{ "matches": ["<all_urls>"], "js": ["leave.js"], "run_at": "document_start",
      "all_frames": true, "match_about_blank": true, "world": "MAIN" }'
fi
if [ -n "$CSS" ]; then
    printf '%s\n' "$CSS" > "$EXTENSION/scaling.css"
    SCRIPTS="${SCRIPTS:+$SCRIPTS,
    }"'{ "matches": ["<all_urls>"], "css": ["scaling.css"], "all_frames": true }'
fi
if [ -n "$SCRIPTS" ]; then
    # Chromium opens the first page before it has the extension, whose scripts
    # that page would go without. So it opens this one, which waits for the
    # extension and goes on through it: as the extension's own page it turns
    # off the windows Chromium opens of its own accord over a field, with what
    # was typed in it before or an offer to keep a password, which take the
    # arrows from the on-screen keyboard. The service's page is what follows
    # the #. (Not a service worker's work: Chromium keeps one in the profile,
    # and may not start it again.)
    printf '%s\n' '<!doctype html><meta charset="utf-8"><title>OSD/OS</title>' \
        '<style>html { background: #000 }</style><script src="start.js"></script>' > "$EXTENSION/start.html"
    cat > "$EXTENSION/start.js" <<'START'
const page = location.hash.slice(1)
const open = () => { if (/^https?:/.test(page)) location.replace(page) }
if (location.protocol === "chrome-extension:") {
    const offers = ["autofillAddressEnabled", "autofillCreditCardEnabled", "passwordSavingEnabled",
                    "translationServiceEnabled"]
    Promise.all(offers.map(offer => new Promise(done => {
        const setting = chrome.privacy.services[offer]
        if (!setting)
            return done()
        setting.set({ value: false }, () => { void chrome.runtime.lastError; done() })
    }))).then(open, open)
} else {
    const there = "chrome-extension://gpflcadlghjllmghdkhpfkohlclocfen/start.html"
    const until = Date.now() + 5000
    const look = () => fetch(there, { mode: "no-cors" }).then(
        () => location.replace(there + "#" + page),
        () => { if (Date.now() < until) setTimeout(look, 50); else open() })
    look()
}
START
    # The key gives the extension the name start.js knows it by.
    cat > "$EXTENSION/manifest.json" <<MANIFEST
{
  "manifest_version": 3,
  "name": "OSD/OS",
  "version": "1",
  "key": "MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEAnFtz5Gs1b++Kbso3pnP4L9mUeh3xJLTTXjOYvwGxSiV+8dvX9+IOp9BgACWi8pQ+cY0csXhSa23kVRiYS0QgEMOCMi2wfT0ZZeZZ8kUzdKQaZa1EXfm8KMdtmrp4QkqDJ9hBcatArNL5ffAWa33NiWQxY9uoxYRFr2UzgmJADWwe76jjwc/9B6B4Cw+ob8BxGekvMyA4Yucy9A4llOXLeRfDBmuPunreWbnS2TiTw5aw/1XjoWHu3VyQQi8+cz3lSiO7TrVf4DrF3mNFpiuNaVfOE3HsSscjIanIZj1wfuQM0qkLs904up5btn+4z+kEVSm3bsGH6q39W+/wr9Nu4QIDAQAB",
  "permissions": ["privacy"],
  "web_accessible_resources": [{ "resources": ["start.html", "font.ttf"], "matches": ["<all_urls>"] }],
  "content_scripts": [
    $SCRIPTS
  ]
}
MANIFEST
    set -- "$@" --load-extension="$EXTENSION"
    # Google Chrome takes no extension this way: straight to the service.
    case "$BROWSER$FLATPAK_APP" in
        *google-chrome*|*com.google.Chrome*) ;;
        *) FIRST="file://$(printf '%s' "$EXTENSION" | sed 's/%/%25/g; s/#/%23/g; s/?/%3F/g')/start.html#$URL" ;;
    esac
fi

# These players play on an Arm Linux browser only when it says it is ChromeOS,
# as Raspberry Pi OS's Chromium already does; say so here too, with the
# browser's real version, so other builds work the same. Asking it starts the
# browser once just for that, a second or more on a Pi: the answer is kept in
# the data folder's web-player-browser (the browser's file, resolved, and its
# time, then its version), and asked again only once the browser has changed.
UA=${OSDOS_WEB_PLAYER_UA:-${MP240_WEB_PLAYER_UA:-}}
case "$(uname -m)" in
    aarch64|arm64|armv7l|armv6l)
        if [ -z "$UA" ]; then
            VERSION=
            KEPT=$DATA/web-player-browser
            BROWSER_FILE=$(command -v "$BROWSER")
            BROWSER_FILE=$(readlink -f "$BROWSER_FILE" 2>/dev/null || printf '%s' "$BROWSER_FILE")
            BROWSER_TIME=$(stat -c %Y "$BROWSER_FILE" 2>/dev/null || true)
            STAMP=
            [ -n "$BROWSER_TIME" ] && STAMP="$BROWSER_FILE $BROWSER_TIME"
            if [ -n "$STAMP" ] && [ -r "$KEPT" ] \
                && { read -r KEPT_STAMP && read -r KEPT_VERSION; } < "$KEPT" && [ "$KEPT_STAMP" = "$STAMP" ]; then
                # Only a version's digits and dots: nothing else reaches the
                # command line from the file.
                case "$KEPT_VERSION" in
                    *[!0-9.]*|.*|'') ;;
                    *) VERSION=$KEPT_VERSION ;;
                esac
            fi
            if [ -z "$VERSION" ]; then
                VERSION=$("$BROWSER" --version 2>/dev/null | grep -oE '[0-9]+(\.[0-9]+)+' | head -n 1)
                # Whole or not at all: written beside it, then moved over it.
                if [ -n "$VERSION" ] && [ -n "$STAMP" ] \
                    && printf '%s\n%s\n' "$STAMP" "$VERSION" > "$KEPT.$$" 2>/dev/null; then
                    mv -f "$KEPT.$$" "$KEPT" 2>/dev/null || rm -f "$KEPT.$$"
                fi
            fi
            if [ -n "$VERSION" ]; then
                UA="Mozilla/5.0 (X11; CrOS aarch64 15917.71.0) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/$VERSION Safari/537.36"
            fi
        fi
        ;;
esac
if [ -n "$UA" ]; then
    set -- "$@" --user-agent="$UA"
fi

# A Flathub browser runs in its sandbox, which sees only what its app is given:
# Google Chrome's and Chromium's get Downloads, not the home folder. So this
# run gives it the service's folder (the profile and the extension) at
# the same path, where yt-dlp reads YouTube's sign-in too, through
# `flatpak run`, which looks for the app as its launcher does, the user's
# installation first. flatpak execs bubblewrap without a session of its own,
# so the browser stays in this run's process group, which the app's stop ends.
if [ -n "$FLATPAK_APP" ]; then
    set -- run --filesystem="$DATA/$SERVICE" "$FLATPAK_APP" "$@"
    BROWSER=$(command -v flatpak 2>/dev/null) || BROWSER=/usr/bin/flatpak
fi

# With a desktop, the browser's window simply covers OSD/OS's.
if [ "$CONSOLE" = false ]; then
    exec "$BROWSER" "$@" "$FIRST"
fi

# Without one, cage gives the browser the screen OSD/OS just handed over. The
# app holds no login seat for cage to share, so cage opens the display and the
# input devices itself, which the app's video and input groups allow.
if ! command -v cage >/dev/null 2>&1; then
    echo "cage is not installed: sudo apt install cage"
    exit 127
fi
export LIBSEAT_BACKEND="${LIBSEAT_BACKEND:-noop}"
# cage puts its socket in XDG_RUNTIME_DIR, which a service has no login
# session to provide: then a private one for this run, removed afterwards,
# even when OSD/OS ends the run (it signals the whole process group).
RUNTIME=
if [ -z "${XDG_RUNTIME_DIR:-}" ] || [ ! -w "${XDG_RUNTIME_DIR:-/nonexistent}" ]; then
    RUNTIME=$(mktemp -d "${TMPDIR:-/tmp}/osdos-$SERVICE.XXXXXX") || exit 1
    export XDG_RUNTIME_DIR="$RUNTIME"
fi
# Where cage's socket is, for --close: written from inside cage, which names
# it only to the browser.
WAYLAND_FILE=$DATA/$SERVICE/wayland
trap '[ -n "$RUNTIME" ] && rm -rf "$RUNTIME"; rm -f "$WAYLAND_FILE"' EXIT
trap 'exit 143' TERM INT HUP
cage -- sh -c 'printf "%s\n%s\n" "$XDG_RUNTIME_DIR" "$WAYLAND_DISPLAY" > "$1"; shift; exec "$@"' \
    web-player "$WAYLAND_FILE" "$BROWSER" "$@" --ozone-platform=wayland "$FIRST"
