#!/bin/bash
# The AppImage's AppRun (packaging/linux/AppRun) on a stand-in bundle: what the
# host had in each variable AppRun changes is kept for the programs the app
# starts (OSDOS_HOST_<NAME>, OSDOS_HOST_UNSET, OSDOS_BUNDLE), a value as it was
# however it is written, and a record already there is left as it is; the
# bundle's own settings are the app's, Qt's QML cache off among them unless
# the user set a QML cache variable.
#
#   apprun_test.sh <path to AppRun>
set -euo pipefail

apprun=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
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

# The bundle: AppRun, an "osdos" that writes down what it was started with,
# and an "mpv" that answers --version or not (without, AppRun reaches for the
# bundle's own Wayland libraries).
bundle="$work/bundle"
mkdir -p "$bundle/usr/bin" "$bundle/usr/lib/fallback"
cp "$apprun" "$bundle/AppRun"
chmod +x "$bundle/AppRun"
cat > "$bundle/usr/bin/osdos" << 'EOF'
#!/bin/sh
for name in LD_LIBRARY_PATH QT_QPA_PLATFORM QT_QUICK_CONTROLS_STYLE QT_PLUGIN_PATH \
            QML_DISABLE_DISK_CACHE QML_DISK_CACHE OSDOS_HOST_SAVED OSDOS_HOST_UNSET OSDOS_HOST_LD_LIBRARY_PATH \
            OSDOS_HOST_QT_QUICK_CONTROLS_STYLE OSDOS_HOST_QT_PLUGIN_PATH \
            OSDOS_HOST_QT_QPA_PLATFORMTHEME OSDOS_HOST_QT_QPA_PLATFORM OSDOS_BUNDLE; do
    if eval "[ -n \"\${$name+set}\" ]"; then
        eval "printf '%s=[%s]\n' $name \"\$$name\""
    else
        printf '%s unset\n' "$name"
    fi
done
EOF
cat > "$bundle/usr/bin/mpv" << EOF
#!/bin/sh
[ -e "$work/mpv-broken" ] && exit 1
exit 0
EOF
chmod +x "$bundle/usr/bin/osdos" "$bundle/usr/bin/mpv"

# Started as the AppImage's runtime starts it, from a clean environment with
# what the test gives it.
run() {
    env -i PATH="$PATH" HOME="$work" APPDIR="$bundle" "$@" "$bundle/AppRun"
}

# A host with its own libraries, a KDE style and plugin path, on X11, where the
# bundle needs its fallback libraries.
touch "$work/mpv-broken"
check "the host's values are kept and the bundle's are the app's" \
"LD_LIBRARY_PATH=[$bundle/usr/lib/fallback:$bundle/usr/lib:/host/lib]
QT_QPA_PLATFORM=[xcb]
QT_QUICK_CONTROLS_STYLE=[Basic]
QT_PLUGIN_PATH unset
QML_DISABLE_DISK_CACHE=[1]
QML_DISK_CACHE unset
OSDOS_HOST_SAVED=[1]
OSDOS_HOST_UNSET=[ QT_QPA_PLATFORM QT_QUICK_CONTROLS_FALLBACK_STYLE QT_STYLE_OVERRIDE QML2_IMPORT_PATH QML_IMPORT_PATH QML_DISABLE_DISK_CACHE]
OSDOS_HOST_LD_LIBRARY_PATH=[/host/lib]
OSDOS_HOST_QT_QUICK_CONTROLS_STYLE=[org.kde.desktop]
OSDOS_HOST_QT_PLUGIN_PATH=[/usr/lib/qt6/plugins]
OSDOS_HOST_QT_QPA_PLATFORMTHEME=[]
OSDOS_HOST_QT_QPA_PLATFORM unset
OSDOS_BUNDLE=[$bundle]" \
"$(run DISPLAY=:0 LD_LIBRARY_PATH=/host/lib QT_QUICK_CONTROLS_STYLE=org.kde.desktop \
       QT_PLUGIN_PATH=/usr/lib/qt6/plugins QT_QPA_PLATFORMTHEME=)"

# A host without them, where the bundle needs none of its own libraries: every
# name unset, and kept as unset.
rm -f "$work/mpv-broken"
check "a host without them has every name unset" \
"LD_LIBRARY_PATH unset
QT_QPA_PLATFORM unset
QT_QUICK_CONTROLS_STYLE=[Basic]
QT_PLUGIN_PATH unset
QML_DISABLE_DISK_CACHE=[1]
QML_DISK_CACHE unset
OSDOS_HOST_SAVED=[1]
OSDOS_HOST_UNSET=[ LD_LIBRARY_PATH QT_QPA_PLATFORM QT_QUICK_CONTROLS_STYLE QT_QUICK_CONTROLS_FALLBACK_STYLE QT_QPA_PLATFORMTHEME QT_STYLE_OVERRIDE QT_PLUGIN_PATH QML2_IMPORT_PATH QML_IMPORT_PATH QML_DISABLE_DISK_CACHE]
OSDOS_HOST_LD_LIBRARY_PATH unset
OSDOS_HOST_QT_QUICK_CONTROLS_STYLE unset
OSDOS_HOST_QT_PLUGIN_PATH unset
OSDOS_HOST_QT_QPA_PLATFORMTHEME unset
OSDOS_HOST_QT_QPA_PLATFORM unset
OSDOS_BUNDLE=[$bundle]" \
"$(run)"

# A value with spaces, quotes, a dollar and a backslash is kept as it is.
odd='/opt/a b/$HOME/"q"\x'
check "a value is kept as it is written" \
"OSDOS_HOST_QT_PLUGIN_PATH=[$odd]" \
"$(run QT_PLUGIN_PATH="$odd" | grep '^OSDOS_HOST_QT_PLUGIN_PATH=')"

# Started from the app's own environment (the record there already): the
# record stays the host's, not this environment's bundle values.
check "a record already there is left as it is" \
"OSDOS_HOST_SAVED=[1]
OSDOS_HOST_UNSET=[ QT_QPA_PLATFORM]
OSDOS_HOST_LD_LIBRARY_PATH=[/host/lib]
OSDOS_HOST_QT_QUICK_CONTROLS_STYLE unset" \
"$(run OSDOS_HOST_SAVED=1 'OSDOS_HOST_UNSET= QT_QPA_PLATFORM' OSDOS_HOST_LD_LIBRARY_PATH=/host/lib \
       LD_LIBRARY_PATH=/old/bundle/usr/lib QT_QUICK_CONTROLS_STYLE=Basic \
   | grep -E '^OSDOS_HOST_(SAVED|UNSET|LD_LIBRARY_PATH|QT_QUICK_CONTROLS_STYLE)')"

# Qt's QML cache is off, unless the user set a QML cache variable of their own.
check "a QML cache variable of the user's is left be" \
"QML_DISABLE_DISK_CACHE unset
QML_DISK_CACHE=[qmlc]" \
"$(run QML_DISK_CACHE=qmlc | grep -E '^QML_(DISABLE_)?DISK_CACHE')"
check "the user's own QML_DISABLE_DISK_CACHE is kept" \
"QML_DISABLE_DISK_CACHE=[0]" \
"$(run QML_DISABLE_DISK_CACHE=0 | grep '^QML_DISABLE_DISK_CACHE')"

# Without APPDIR (the bundle's AppRun run by hand), the bundle is AppRun's folder.
check "without APPDIR the bundle is AppRun's folder" \
"OSDOS_BUNDLE=[$bundle]" \
"$(env -i PATH="$PATH" HOME="$work" "$bundle/AppRun" | grep '^OSDOS_BUNDLE=')"

if [ "$failures" -ne 0 ]; then
    echo "$failures check(s) failed"
    exit 1
fi
echo "All checks passed"
