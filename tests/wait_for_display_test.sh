#!/usr/bin/env bash
# The image's wait for a display before the app starts (wait-for-display,
# osdos.service's ExecStartPre=), on a stand-in /sys/class/drm: it returns at
# once when a GPU's card has a connector, and waits while every card with a
# connector is the firmware's (simpledrm's simple-framebuffer, efidrm's and
# vesadrm's efi-framebuffer and vesa-framebuffer), which the GPU's driver
# removes as it loads, or while there is none; never longer than its limit,
# and never failing.
#   wait_for_display_test.sh <os/stage-osdos/02-system/files/wait-for-display>
set -u

SCRIPT="$1"
T="$(mktemp -d)"
trap 'kill $(jobs -p) 2> /dev/null; rm -rf "$T"' EXIT

failures=0
check() {  # what, expected, actual
    if [ "$2" != "$3" ]; then
        echo "FAIL: $1: expected '$2', got '$3'"
        failures=$((failures + 1))
    else
        echo "PASS: $1"
    fi
}

check "it looks at /sys/class/drm" 1 "$(grep -c '^DRM=/sys/class/drm$' "$SCRIPT")"
# 200 tries of 0.05 s: ten seconds at most.
check "it waits ten seconds at most" "1 1" "$(grep -c '^TRIES=200$' "$SCRIPT") $(grep -c 'sleep 0.05$' "$SCRIPT")"

# Here two seconds at most: 40 tries.
sed -e "s#^DRM=/sys/class/drm\$#DRM=$T/drm#" -e 's#^TRIES=200$#TRIES=40#' "$SCRIPT" > "$T/wait-for-display"
chmod +x "$T/wait-for-display"
mkdir -p "$T/drm" "$T/drivers"

# A card, its driver and a connector of it, as sysfs has them.
card() {  # card, driver ("" for none), connector
    mkdir -p "$T/drm/$1/device" "$T/drm/$1-$3"
    if [ -n "$2" ]; then
        mkdir -p "$T/drivers/$2"
        ln -sfn "$T/drivers/$2" "$T/drm/$1/device/driver"
    fi
    echo connected > "$T/drm/$1-$3/status"
}
reset() { rm -rf "$T/drm"; mkdir -p "$T/drm"; }
# How long it took, in tenths of a second, and how it ended.
run() {
    local start end status
    start=$(date +%s%N)
    "$T/wait-for-display"
    status=$?
    end=$(date +%s%N)
    echo "$(( (end - start) / 100000000 )) $status"
}
quick() { [ "${1% *}" -lt 5 ] && echo "quick ${1#* }" || echo "slow (${1% *} tenths) ${1#* }"; }
whole() { [ "${1% *}" -ge 19 ] && echo "whole ${1#* }" || echo "short (${1% *} tenths) ${1#* }"; }

check "no card: it waits its whole time, then goes on" "whole 0" "$(whole "$(run)")"

card card0 i915 HDMI-A-1
check "a GPU's card: at once" "quick 0" "$(quick "$(run)")"

reset
card card0 amdgpu DP-1
card card0 amdgpu HDMI-A-1
check "a GPU's card with two connectors: at once" "quick 0" "$(quick "$(run)")"

# The firmware's screen alone: each of its drivers waited past.
for driver in simple-framebuffer efi-framebuffer vesa-framebuffer; do
    reset
    card card0 "$driver" Unknown-1
    check "only $driver's card: it waits its whole time, then goes on" "whole 0" "$(whole "$(run)")"
done

# A card whose device has no driver named isn't the firmware's.
reset
card card0 "" Virtual-1
check "a card without a driver named: at once" "quick 0" "$(quick "$(run)")"

# The firmware's card first, then the GPU's beside it, as the GPU's driver
# loads: it returns once that is there, before its time is up.
reset
card card0 simple-framebuffer Unknown-1
( sleep 0.6; card card1 i915 eDP-1 ) &
result=$(run)
wait
took=${result% *}
check "the GPU's card after the firmware's: returned once it came" "yes 0" \
    "$([ "$took" -ge 5 ] && [ "$took" -lt 15 ] && echo yes || echo "no ($took tenths)") ${result#* }"

# The GPU's card numbered before the firmware's.
reset
card card0 i915 HDMI-A-1
card card1 simple-framebuffer Unknown-1
check "the GPU's card before the firmware's: at once" "quick 0" "$(quick "$(run)")"

echo "Totals: $failures failed"
[ "$failures" -eq 0 ]
