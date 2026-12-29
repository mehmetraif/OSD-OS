#!/bin/bash
# scripts/web-player.sh, which the Netflix, Prime Video and YouTube modules
# run, with stand-ins for uname (an Arm Linux or a PC, a BSD or a Mac) and the
# browsers, on a desktop (DISPLAY set: the browser started straight away):
#
# - the user agent it gives the browser on Arm, with the browser's own
#   version, which is asked of the browser once and kept in the data folder
#   (web-player-browser) by the browser's file and time; asked again once the
#   browser has changed, or when what is kept can't be taken; never on a PC,
#   nor with a user agent given;
# - Flathub's Google Chrome, then its Chromium, where no browser is on the
#   PATH (SteamOS), each the user's installation before the system's, run with
#   `flatpak run`, which gives its sandbox the service's folder; and the hint
#   when there is none at all;
# - the BSDs' `chrome`, and on OpenBSD the profile in ~/.config/chromium;
# - on a Mac, Google Chrome's app, else Chromium's, run as the run itself, its
#   pid kept for --close, which asks that browser alone to quit; Safari through
#   open(1) where there is neither.
# - the extension made for each run: the on-screen keyboard
#   (web-keyboard.js) in the colours given, where they are colours, the title
#   opened from a search (web-title.js), a page left without being asked
#   (web-leave.js, in the page's own world) and Scaling's stylesheet.
# Audio Output's device apart (AUDIODEV) as Chromium's ALSA output device.
#
#   web_player_test.sh <path to web-player.sh>
set -euo pipefail

script=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

failures=0
check() {
    local name=$1 expected=$2 actual=$3
    if [ "$expected" == "$actual" ]; then
        echo "PASS: $name"
    else
        echo "FAIL: $name"
        diff <(printf '%s\n' "$expected") <(printf '%s\n' "$actual") || true
        failures=$((failures + 1))
    fi
}

# uname says what $FAKE_MACHINE is; Chromium notes each time it is asked its
# version, and what it was started with otherwise.
mkdir -p "$work/bin"
cat > "$work/bin/uname" << 'EOF'
#!/bin/sh
case "$1" in
    -m) echo "${FAKE_MACHINE:-aarch64}" ;;
    *) echo "${FAKE_SYSTEM:-Linux}" ;;
esac
EOF
cat > "$work/bin/chromium" << EOF
#!/bin/sh
if [ "\$1" = --version ]; then
    echo asked >> "$work/asked"
    echo "Chromium \${FAKE_VERSION:-126.0.6478.164} built on Debian GNU/Linux 12 (bookworm)"
    exit 0
fi
printf '%s\n' "\$@" > "$work/started"
EOF
chmod +x "$work/bin/uname" "$work/bin/chromium"
export PATH="$work/bin:/usr/bin:/bin"
export DATA_ROOT="$work/data"
export DISPLAY=:99
unset WAYLAND_DISPLAY OSDOS_WEB_PLAYER_UA MP240_WEB_PLAYER_UA FAKE_MACHINE FAKE_VERSION FAKE_SYSTEM \
    FLATPAK_USER_DIR FLATPAK_SYSTEM_DIR XDG_DATA_HOME AUDIODEV 2>/dev/null || true

asked() { [ -f "$work/asked" ] && wc -l < "$work/asked" | tr -d ' ' || echo 0; }
agent() { grep '^--user-agent=' "$work/started" | sed 's/.*Chrome\/\([^ ]*\) .*/\1/' || true; }
play() { rm -f "$work/started"; sh "$script" netflix https://www.netflix.com/ letterbox; }
kept="$work/data/web-player-browser"

play
check "Arm: the browser asked its version once" 1 "$(asked)"
check "Arm: its version in the user agent" 126.0.6478.164 "$(agent)"
check "Arm: the version kept with the browser's file and time" \
    "$work/bin/chromium $(stat -c %Y "$work/bin/chromium")
126.0.6478.164" "$(cat "$kept")"

play
check "the next run: not asked" 1 "$(asked)"
check "the next run: the kept version in the user agent" 126.0.6478.164 "$(agent)"

# The browser updated: another time, another version.
touch -d '2001-02-03 04:05:06' "$work/bin/chromium"
export FAKE_VERSION=127.0.6533.88
play
check "the browser changed: asked again" 2 "$(asked)"
check "the browser changed: its new version" 127.0.6533.88 "$(agent)"
play
check "then kept again" 2 "$(asked)"

# What is kept and isn't a version: asked, and written over.
printf '%s\n%s\n' "$work/bin/chromium $(stat -c %Y "$work/bin/chromium")" '1.2 --no-sandbox' > "$kept"
play
check "a kept line that isn't a version: asked" 3 "$(asked)"
check "a kept line that isn't a version: never on the command line" 0 "$(grep -c -- '--no-sandbox' "$work/started" || true)"
check "a kept line that isn't a version: the browser's own" 127.0.6533.88 "$(agent)"
# Cut short: asked.
printf '%s' "$work/bin/chromium" > "$kept"
play
check "a kept file cut short: asked" 4 "$(asked)"

# A user agent given: nothing asked.
export OSDOS_WEB_PLAYER_UA="Test Agent"
play
unset OSDOS_WEB_PLAYER_UA
check "a user agent given: not asked" 4 "$(asked)"
check "a user agent given: it" "--user-agent=Test Agent" "$(grep '^--user-agent=' "$work/started")"

# A PC: no user agent, nothing asked.
export FAKE_MACHINE=x86_64
play
check "a PC: not asked" 4 "$(asked)"
check "a PC: no user agent" "" "$(grep '^--user-agent=' "$work/started" || true)"
# What the browser opens first (the extension's page, below) goes on to it.
check "a PC: the page opened" https://www.netflix.com/ "$(tail -n 1 "$work/started" | cut -d'#' -f2-)"
check "Linux: --close without cage's socket fails, for the app to stop the run" 1 \
    "$(sh "$script" --close netflix >/dev/null 2>&1; echo $?)"

# A PATH with no browser on it: the tools the script uses, and nothing else.
tools="$work/tools"
mkdir -p "$tools"
for tool in mkdir rm cat readlink stat grep head mv ps sed sleep; do
    ln -s "$(command -v "$tool")" "$tools/$tool"
done
ln -s "$work/bin/uname" "$tools/uname"

# Flathub's browsers, as on SteamOS, which has no other: a stand-in flatpak,
# which notes what it runs.
mkdir -p "$work/flat"
cat > "$work/flat/flatpak" << EOF
#!/bin/sh
printf '%s\n' "\$@" > "$work/started"
EOF
chmod +x "$work/flat/flatpak"
# An app's launcher as Flatpak exports it: a link into the app's deployment.
# Asked its version, it says so; never run otherwise, as flatpak runs the app.
launcher() {
    local installation=$1 id=$2 deployed=$1/app/$2/x86_64/stable/active/export/bin/$2
    mkdir -p "$(dirname "$deployed")" "$installation/exports/bin"
    cat > "$deployed" << EOF
#!/bin/sh
if [ "\$1" = --version ]; then
    echo "\$0" >> "$work/asked-launcher"
    echo "Chromium 128.0.6613.84"
    exit 0
fi
echo "the launcher ran" > "$work/started"
EOF
    chmod +x "$deployed"
    ln -sfn "../../app/$id/x86_64/stable/active/export/bin/$id" "$installation/exports/bin/$id"
}
flat() { rm -f "$work/started"; PATH="$work/flat:$tools" FAKE_MACHINE=${FAKE_MACHINE:-x86_64} /bin/sh "$script" netflix https://www.netflix.com/ letterbox; }
export FLATPAK_USER_DIR="$work/fp-user" FLATPAK_SYSTEM_DIR="$work/fp-system"

check "no browser anywhere: not found" 127 "$(flat >/dev/null 2>&1; echo $?)"
check "no browser, no apt but Flatpak: Flathub's named" \
    "No Chromium found. Install Google Chrome (com.google.Chrome, with Widevine) or Chromium (org.chromium.Chromium) from Flathub: on SteamOS, with Discover in Desktop Mode" \
    "$(flat 2>&1 || true)"
mkdir -p "$work/apt"
printf '#!/bin/sh\n' > "$work/apt/apt-get"
chmod +x "$work/apt/apt-get"
check "no browser, with apt: Raspberry Pi OS's packages named" \
    "No Chromium found. On Raspberry Pi OS: sudo apt install chromium libwidevinecdm0 cage wtype" \
    "$(PATH="$work/apt:$work/flat:$tools" /bin/sh "$script" netflix https://www.netflix.com/ 2>&1 || true)"

# A file that isn't a program is no launcher.
mkdir -p "$work/fp-system/exports/bin"
: > "$work/fp-system/exports/bin/org.chromium.Chromium"
check "a launcher that isn't a program: not found" 127 "$(flat >/dev/null 2>&1; echo $?)"
rm -f "$work/fp-system/exports/bin/org.chromium.Chromium"

launcher "$work/fp-system" org.chromium.Chromium
flat || true
check "Flathub's Chromium: run through flatpak, which gives the sandbox the service's folder" \
    "run
--filesystem=$work/data/netflix
org.chromium.Chromium
--kiosk
--user-data-dir=$work/data/netflix/browser" "$(head -n 5 "$work/started")"
check "Flathub's Chromium: the page opened" https://www.netflix.com/ "$(tail -n 1 "$work/started" | cut -d'#' -f2-)"
check "its cache kept to 128 MB, and an older one's of video and sound to 64" \
    "--disk-cache-size=134217728 --media-cache-size=67108864" "$(grep -e '-cache-size=' "$work/started" | paste -sd' ' -)"
check "Flathub's Chromium: on a PC, not asked its version" 0 \
    "$([ -f "$work/asked-launcher" ] && wc -l < "$work/asked-launcher" | tr -d ' ' || echo 0)"

launcher "$work/fp-user" org.chromium.Chromium
launcher "$work/fp-system" com.google.Chrome
flat || true
check "Google Chrome, which has Widevine, before Chromium, the user's though it is" \
    com.google.Chrome "$(sed -n 3p "$work/started")"
check "Google Chrome, which takes no extension: the page straight away" https://www.netflix.com/ \
    "$(tail -n 1 "$work/started")"
launcher "$work/fp-user" com.google.Chrome
FAKE_MACHINE=aarch64 flat || true
check "Arm: the launcher asked its version, the user's installation's" \
    "$work/fp-user/exports/bin/com.google.Chrome" "$(cat "$work/asked-launcher")"
check "Arm: its version in the user agent flatpak runs it with" 128.0.6613.84 "$(agent)"
check "Arm: the version kept with the deployment's file" \
    "$(readlink -f "$work/fp-user/exports/bin/com.google.Chrome")" "$(head -n 1 "$kept" | cut -d ' ' -f 1)"

# The user's installation, where no FLATPAK_USER_DIR says: XDG_DATA_HOME's.
rm -rf "$work/fp-user" "$work/fp-system"
unset FLATPAK_USER_DIR
launcher "$work/xdg/flatpak" org.chromium.Chromium
XDG_DATA_HOME="$work/xdg" flat || true
check "the user's installation in XDG_DATA_HOME" org.chromium.Chromium "$(sed -n 3p "$work/started")"
# A browser on the PATH before Flathub's: the BSDs' chrome among them.
mkdir -p "$work/bsd"
cat > "$work/bsd/chrome" << EOF
#!/bin/sh
printf '%s\n' "\$@" > "$work/started"
EOF
chmod +x "$work/bsd/chrome"
rm -f "$work/started"
XDG_DATA_HOME="$work/xdg" PATH="$work/bsd:$work/flat:$tools" FAKE_MACHINE=x86_64 \
    /bin/sh "$script" netflix https://www.netflix.com/ letterbox || true
check "chrome on the PATH before Flathub's" "--kiosk" "$(head -n 1 "$work/started")"
unset FLATPAK_SYSTEM_DIR

# FreeBSD: Chromium's chrome, the profile in the data folder.
rm -f "$work/started"
FAKE_SYSTEM=FreeBSD PATH="$work/bsd:$tools" FAKE_MACHINE=amd64 /bin/sh "$script" netflix https://www.netflix.com/ panscan || true
check "FreeBSD: chrome on the data folder's profile" "--user-data-dir=$work/data/netflix/browser" \
    "$(grep '^--user-data-dir=' "$work/started")"
# OpenBSD: the profile, and the Scaling extension, where unveil lets its
# Chromium open them.
rm -rf "$work/started" "$work/data/youtube"
HOME="$work/home" FAKE_SYSTEM=OpenBSD PATH="$work/bsd:$tools" FAKE_MACHINE=amd64 \
    /bin/sh "$script" youtube https://accounts.google.com/ panscan || true
check "OpenBSD: the profile in Chromium's own folder" "--user-data-dir=$work/home/.config/chromium/osdos-youtube" \
    "$(grep '^--user-data-dir=' "$work/started")"
check "OpenBSD: the profile made" yes "$([ -d "$work/home/.config/chromium/osdos-youtube" ] && echo yes || echo no)"
check "OpenBSD: the service's folder made, for cage's socket, with no profile in it" "yes no" \
    "$([ -d "$work/data/youtube" ] && echo yes || echo no) $([ -e "$work/data/youtube/browser" ] && echo yes || echo no)"
check "OpenBSD: the Scaling extension beside it" \
    "--load-extension=$work/home/.config/chromium/osdos-youtube-extension" "$(grep '^--load-extension=' "$work/started")"
check "OpenBSD: the extension's stylesheet" 'video { transform: scale(1.333333) !important; }' \
    "$(cat "$work/home/.config/chromium/osdos-youtube-extension/scaling.css")"

# A Mac: Safari through open(1) where there is neither Chrome nor Chromium.
mkdir -p "$work/mac"
cat > "$work/mac/open" << EOF
#!/bin/sh
printf '%s\n' "\$@" > "$work/started"
EOF
chmod +x "$work/mac/open"
mac() { HOME="$work/home" FAKE_SYSTEM=Darwin PATH="$work/mac:$tools" /bin/sh "$script" "$@"; }
mkdir -p "$work/data/youtube"
printf '1\n' > "$work/data/youtube/pid"
rm -f "$work/started"
mac youtube https://accounts.google.com/ || true
check "Mac: Safari, a new instance waited for" "-W -n -a Safari https://accounts.google.com/" \
    "$(tr '\n' ' ' < "$work/started" | sed 's/ $//')"
check "Mac: Safari's run keeps no pid" no "$([ -e "$work/data/youtube/pid" ] && echo yes || echo no)"
check "Mac: --close can't ask Safari" 1 "$(mac --close youtube >/dev/null 2>&1; echo $?)"
# Chromium's app in ~/Applications: run as the run itself.
caches="--disk-cache-size=134217728 --media-cache-size=67108864"
chromium_app="$work/home/Applications/Chromium.app/Contents/MacOS/Chromium"
mkdir -p "$(dirname "$chromium_app")"
cat > "$chromium_app" << EOF
#!/bin/sh
printf '%s\n' "\$@" > "$work/started"
EOF
chmod +x "$chromium_app"
rm -f "$work/started"
mac youtube https://accounts.google.com/ || true
check "Mac: Chromium's app, on the service's profile" \
    "--kiosk --no-first-run --user-data-dir=$work/data/youtube/browser $caches https://accounts.google.com/" \
    "$(tr '\n' ' ' < "$work/started" | sed 's/ $//')"
# Google Chrome's before it, which stays open until it is asked to quit.
chrome_app="$work/home/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
mkdir -p "$(dirname "$chrome_app")"
cat > "$chrome_app" << EOF
#!/bin/sh
trap 'echo quit > "$work/quit"; exit 0' TERM
printf '%s\n' "\$@" > "$work/started"
while :; do sleep 0.1; done
EOF
chmod +x "$chrome_app"
rm -f "$work/started" "$work/quit"
# Started as a command of its own, not through mac(), so that $! is the run.
HOME="$work/home" FAKE_SYSTEM=Darwin PATH="$work/mac:$tools" /bin/sh "$script" youtube https://accounts.google.com/ &
run=$!
for _ in $(seq 50); do
    [ -s "$work/started" ] && break
    sleep 0.1
done
check "Mac: Google Chrome's app before Chromium's" \
    "--kiosk --no-first-run --user-data-dir=$work/data/youtube/browser $caches https://accounts.google.com/" \
    "$(tr '\n' ' ' < "$work/started" | sed 's/ $//')"
check "Mac: the run's pid is the browser's, kept" "$run" "$(cat "$work/data/youtube/pid")"
# Another service's --close asks nothing of it.
check "Mac: --close of a service with no run fails" 1 "$(mac --close netflix >/dev/null 2>&1; echo $?)"
check "Mac: --close asks the browser to quit" 0 "$(mac --close youtube >/dev/null 2>&1; echo $?)"
wait "$run" || true
check "Mac: the browser quit as asked" quit "$(cat "$work/quit" 2>/dev/null || true)"
# A pid kept that is now another program's: left alone.
sleep 30 &
other=$!
printf '%s\n' "$other" > "$work/data/youtube/pid"
check "Mac: --close of a pid that isn't the browser fails" 1 "$(mac --close youtube >/dev/null 2>&1; echo $?)"
check "Mac: that program left running" yes "$(kill -0 "$other" 2>/dev/null && echo yes || echo no)"
kill "$other" 2>/dev/null || true
wait "$other" 2>/dev/null || true

# Audio Output's device apart (AUDIODEV, a PC's HDMI): Chromium's ALSA output;
# none without it.
check "no AUDIODEV: no ALSA device" "" "$(grep '^--alsa-output-device=' "$work/started" || true)"
AUDIODEV=hdmi:CARD=PCH,DEV=0 play
check "AUDIODEV: Chromium's ALSA device" "--alsa-output-device=hdmi:CARD=PCH,DEV=0" \
    "$(grep '^--alsa-output-device=' "$work/started")"

# The extension: the keyboard in every page and frame, Scaling with it, and
# nothing left of an older run's or of the name it had.
extension="$work/data/netflix/extension"
scripts() {
    python3 -I - "$extension" << 'EOF'
import json, os, sys
folder = sys.argv[1]
manifest = json.load(open(os.path.join(folder, "manifest.json")))
assert manifest["key"] and manifest["permissions"] == ["privacy"], manifest
parts = manifest["web_accessible_resources"][0]["resources"][:1]
for one in manifest["content_scripts"]:
    # A title is the page's own, whatever frames it has. Leaving is asked of
    # the page's own scripts, and before they run.
    assert one["matches"] == ["<all_urls>"] and one.get("all_frames", False) == (one.get("js") != ["title.js"]), one
    leaving = one.get("js") == ["leave.js"]
    assert (one.get("world") == "MAIN") == leaving and (not leaving or one["run_at"] == "document_start"), one
    parts += one.get("js", []) + one.get("css", [])
missing = [part for part in parts if not os.path.isfile(os.path.join(folder, part))]
print(" ".join(parts), *("missing: " + part for part in missing))
EOF
}
mkdir -p "$work/data/netflix/scaling"
play
check "the extension loaded" "--load-extension=$extension" "$(grep '^--load-extension=' "$work/started")"
check "the keyboard in it" "start.html settings.js keyboard.js title.js leave.js" "$(scripts)"
check "the keyboard's script" "" "$(cmp "$(dirname "$script")/web-keyboard.js" "$extension/keyboard.js" 2>&1 || true)"
check "a title's script beside it" "" "$(cmp "$(dirname "$script")/web-title.js" "$extension/title.js" 2>&1 || true)"
check "a page's leaving beside them" "" "$(cmp "$(dirname "$script")/web-leave.js" "$extension/leave.js" 2>&1 || true)"
check "the menus' font with it" "" \
    "$(cmp "$(dirname "$script")/../assets/fonts/VCR_OSD_MONO_1.001.ttf" "$extension/font.ttf" 2>&1 || true)"
check "no colours given, on a desktop" 'globalThis.osdosKeyboard = { ink: "", paper: "", console: false }' \
    "$(cat "$extension/settings.js")"
check "an older run's Scaling extension gone" no "$([ -e "$work/data/netflix/scaling" ] && echo yes || echo no)"
sh "$script" netflix https://www.netflix.com/ panscan
check "Scaling beside the keyboard" "start.html settings.js keyboard.js title.js leave.js scaling.css" "$(scripts)"
OSDOS_KEYBOARD_COLORS="#FFcc00 #101820" play
check "the menus' colours" 'globalThis.osdosKeyboard = { ink: "#FFcc00", paper: "#101820", console: false }' \
    "$(cat "$extension/settings.js")"
for colors in '#ffffff' '#ffffff blue' '#ffffff #0000aa"+x' '" }; x = { "'; do
    OSDOS_KEYBOARD_COLORS=$colors play
    check "not two colours ($colors): the keyboard's own" \
        'globalThis.osdosKeyboard = { ink: "", paper: "", console: false }' "$(cat "$extension/settings.js")"
done
# Without the keyboard's script, Scaling alone, or no extension at all.
mkdir -p "$work/alone"
cp "$script" "$work/alone/web-player.sh"
sh "$work/alone/web-player.sh" netflix https://www.netflix.com/ 14:9
check "no keyboard's script: Scaling alone" "start.html scaling.css" "$(scripts)"
sh "$work/alone/web-player.sh" netflix https://www.netflix.com/
check "neither: no extension" "" "$(grep '^--load-extension=' "$work/started" || true)"
check "neither: the service's page straight away" https://www.netflix.com/ "$(tail -n 1 "$work/started")"
# The extension's start page, which goes on to the service, found by the name
# its key gives it; a folder whose name an address can't hold as it is.
play
check "the start page first" "file://$extension/start.html#https://www.netflix.com/" "$(tail -n 1 "$work/started")"
check "the name the start page knows the extension by" "$(
    grep -o '"key": "[^"]*"' "$extension/manifest.json" | cut -d'"' -f4 | base64 -d | sha256sum | cut -c1-32 \
        | tr '0-9a-f' 'a-p')" "$(grep -o 'chrome-extension://[a-p]*' "$extension/start.js" | cut -d/ -f3)"
DATA_ROOT="$work/50% #1?" play
check "the start page's address" "file://$work/50%25 %231%3F/netflix/extension/start.html#https://www.netflix.com/" \
    "$(tail -n 1 "$work/started")"

if [ "$failures" -gt 0 ]; then
    echo "$failures failed"
    exit 1
fi
echo "all passed"
