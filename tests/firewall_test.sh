#!/usr/bin/env bash
# The image's inbound filter (osdos-firewall: the rules nft reads and the
# unit that has it read them): an input chain that drops by default and
# takes only answers, the loopback, ICMP, DHCP's answers and, from the home
# network's addresses, SSH, LAN Play's ports and mDNS; those ports the ones
# the app and its games use, every one; no forward chain; a table of its own made anew as it
# is read; the unit loading it before the network, reading it where the
# stage puts it, and the stage enabling it; avahi made to answer by IPv4
# alone; LAN Play's sockets on IPv4, which the home addresses cover; and,
# the recomp engines' LAN games (recomp-projects.json's lan), UDP 7845,
# taken from the home network alone, their hosts asking the home router to
# forward no port; and, where nft is here
# and may ask the kernel (root), the rules themselves are ones it takes, and
# loading them twice in a network namespace of the test's own leaves one
# table, which the unit's stop takes away.
#   firewall_test.sh <os/stage-osdos/02-system> <src/modules/arcade/LanRooms.cpp> <modules/arcade/recomp-projects.json>
set -u

STAGE="$1"
LANROOMS="$2"
PROJECTS="$3"
RULES="$STAGE/files/osdos-firewall.nft"
UNIT="$STAGE/files/osdos-firewall.service"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fails=0
fail() { echo "FAIL: $1"; fails=$((fails + 1)); }
# The rules without their comments and blank lines, each line trimmed.
rules() { sed -e 's/#.*//' -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' "$RULES" | sed '/^$/d'; }
has() { rules | grep -qxF -- "$1" || fail "no line '$1'"; }

# A table of its own, made anew in the same read.
[ "$(rules | head -n 2)" = $'table inet osdos_firewall\ndelete table inet osdos_firewall' ] \
    || fail "the table isn't made anew as the rules are read"
[ "$(rules | grep -c '^table ')" = 2 ] || fail "the rules make another table"
# The input's chain, dropping what nothing takes, and the home network's
# ports', which only it jumps to; nothing forwarded.
has "type filter hook input priority filter; policy drop;"
[ "$(rules | grep '^chain ' | tr '\n' ' ')" = "chain home { chain input { " ] || fail "chains other than the two"
[ "$(rules | grep -c ' hook ')" = 1 ] || fail "a chain of its own beside the input's"
rules | grep -q 'hook forward\|hook output\|hook prerouting' && fail "a hook other than input"
# What it takes, and nothing more.
has "ct state established,related accept"
has 'iif "lo" accept'
has "meta l4proto { icmp, ipv6-icmp } accept"
has "meta nfproto ipv4 udp sport 67 udp dport 68 accept"
has "meta nfproto ipv6 udp sport 547 udp dport 546 accept"
has "ip saddr 169.254.0.0/16 jump home"
has "ip6 saddr fe80::/10 jump home"
has "ip saddr @home4 ip saddr @near4 jump home"
has "ip6 saddr @home6 ip6 saddr @near6 jump home"
has "ip saddr @also4 jump home"
has "ip6 saddr @also6 jump home"
[ "$(rules | grep -c 'jump\|goto')" = 6 ] || fail "$(rules | grep -c 'jump\|goto') rules lead to the ports, not 6"
has "tcp dport @lan_tcp accept"
has "udp dport @lan_udp accept"
has "udp sport { 55435, 55436 } udp dport 32768-60999 accept"
has "meta l4proto igmp accept"
has "tcp dport @also_tcp accept"
has "udp dport @also_udp accept"
[ "$(rules | grep -c 'accept$')" = 11 ] || fail "$(rules | grep -c 'accept$') rules accept, not 11"
# A redirect never, ahead of the answers it would pass for.
[ "$(rules | grep -A 3 '^type filter hook')" = $'type filter hook input priority filter; policy drop;\nicmp type redirect drop\nicmpv6 type nd-redirect drop\nct state established,related accept' ] \
    || fail "ICMP's redirects aren't dropped first"
# The home network's kinds of address, those alone: no carrier-grade NAT's
# (100.64/10), no global ones.
has "elements = { 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16 }"
has "elements = { fc00::/7 }"
[ "$(rules | grep -c '^elements = ')" = 4 ] || fail "a set other than the four with something in it"
# The networks connected to, the user's own and the user's own ports: empty
# until told.
[ "$(rules | grep '^set ' | sort | tr '\n' ' ')" = "set also4 { set also6 { set also_tcp { set also_udp { set home4 { set home6 { set lan_tcp { set lan_udp { set near4 { set near6 { " ] \
    || fail "the sets aren't the ten"
# The ports let in, each from where the app has it: RetroArch's game and its
# answer, the seats', rooms' and files' (Libretro.h), the recomp engines'
# (recomp-projects.json), SSH and mDNS. One added there and not here would be a
# game nobody could join.
port_set() { rules | sed -n "/^set $1 {/,/^}/p" | sed -n 's/^elements = { \(.*\) }$/\1/p' | tr -d ' ' | tr ',' '\n' | sort -n | paste -sd' '; }
LIBRETRO="$(dirname "$LANROOMS")/Libretro.h"
constant() { sed -n "s/^constexpr quint16 $1 = \([0-9]*\);.*/\1/p" "$LIBRETRO"; }
game=$(constant kLanPort) seats=$(constant kLanClaimPort)
[ -n "$game" ] && [ -n "$seats" ] || fail "Libretro.h names no LAN port"
recomps=$(grep -A 1 '"lan": *{' "$PROJECTS" | sed -n 's/.*"port": *\([0-9]*\).*/\1/p' | sort -u)
[ "$(port_set lan_tcp)" = "$(printf '%s\n' 22 "$game" "$seats" | sort -n | paste -sd' ')" ] || fail "the TCP ports let in: $(port_set lan_tcp)"
[ "$(port_set lan_udp)" = "$(printf '%s\n' 5353 "$game" "$seats" $recomps | sort -n | paste -sd' ')" ] || fail "the UDP ports let in: $(port_set lan_udp)"
[ "$(rules | sed -n 's/^udp sport { \(.*\) } udp dport.*/\1/p')" = "$game, $seats" ] || fail "the rooms' answers aren't taken from their ports"
# Nothing else in the app listens on the network: a new listener is looked at
# here. (ArcadeBackend's asks whether a port is free, and answers nothing.)
SRC="$(cd "$(dirname "$LANROOMS")/../.." && pwd)"
[ "$(grep -rlE '(->|\.)(bind|listen)\(QHostAddress' "$SRC" --include=*.cpp --include=*.h | sed "s#^$SRC/##" | sort | tr '\n' ' ')" \
    = "modules/arcade/ArcadeBackend.cpp modules/arcade/LanFiles.cpp modules/arcade/LanRooms.cpp " ] \
    || fail "something else in the app listens on the network: see what osdos-firewall.nft lets in"
# The only interface it names is the loopback, which is there before any
# other: the rules load before the network's interfaces exist.
[ "$(rules | grep -c 'iif\|oif')" = 1 ] || fail "the rules name an interface other than the loopback"

# The unit: before the network, the file where the stage puts it, its own
# table taken away as it stops, the state the app reads, and nothing held
# up by it but the network.
grep -qx 'ExecStart=/usr/sbin/nft -f /usr/lib/osdos/firewall.nft' "$UNIT" || fail "the unit doesn't read /usr/lib/osdos/firewall.nft"
grep -qx 'ExecReload=/usr/sbin/nft -f /usr/lib/osdos/firewall.nft' "$UNIT" || fail "the unit isn't read again in place"
grep -qx 'ExecStop=-/usr/sbin/nft delete table inet osdos_firewall' "$UNIT" || fail "the unit's stop doesn't take its table away"
grep -qx 'Before=network-pre.target' "$UNIT" || fail "the unit isn't loaded before the network"
grep -qx 'Wants=network-pre.target' "$UNIT" || fail "the unit doesn't pull network-pre.target in"
grep -qx 'DefaultDependencies=no' "$UNIT" || fail "the unit waits for basic.target"
grep -qx 'ConditionPathExists=/usr/sbin/nft' "$UNIT" || fail "the unit runs without nft"
grep -qx 'RuntimeDirectory=osdos-firewall' "$UNIT" || fail "the unit leaves no /run/osdos-firewall while loaded"
grep -qx 'WantedBy=multi-user.target' "$UNIT" || fail "the unit isn't wanted by multi-user.target"
grep -q '^TimeoutStartSec=' "$UNIT" || fail "the unit may wait forever"
# The networks told: as the rules are read, each time, and by a unit of its
# own, which comes and goes with this one.
grep -qx 'ExecStartPost=-/usr/lib/osdos/firewall-networks once' "$UNIT" || fail "the networks aren't told as the rules are read"
[ "$(grep '^ExecReload=' "$UNIT" | tail -n 1)" = 'ExecReload=-/usr/lib/osdos/firewall-networks once' ] \
    || fail "the networks aren't told as the rules are read again"
grep -qx 'Wants=osdos-firewall-networks.service' "$UNIT" || fail "the unit doesn't bring the one that follows the network"
FOLLOW="$STAGE/files/osdos-firewall-networks.service"
grep -qx 'ExecStart=/usr/lib/osdos/firewall-networks follow' "$FOLLOW" || fail "the following unit doesn't follow"
for line in After PartOf Requisite; do
    grep -qx "$line=osdos-firewall.service" "$FOLLOW" || fail "the following unit has no $line="
done
grep -qx 'Restart=always' "$FOLLOW" || fail "the following unit isn't begun again"
# OSD/OS never waits for it, nor it for OSD/OS.
grep -q 'wait-for-app\|osdos.service\|RequiredBy\|Requires=' "$UNIT" "$FOLLOW" && fail "the unit is tied to the app"
# shellcheck disable=SC2016  # the stage's own ${LIB} and ${ETC}, as written
grep -q 'install -m 644 files/osdos-firewall.nft "${LIB}/firewall.nft"' "$STAGE/00-run.sh" \
    || fail "00-run.sh doesn't install the rules where the unit reads them"
# shellcheck disable=SC2016
grep -q 'install -m 644 files/osdos-firewall.service files/osdos-firewall-networks.service "${ETC}/systemd/system/"' "$STAGE/00-run.sh" \
    || fail "00-run.sh doesn't install the units"
# shellcheck disable=SC2016
grep -q 'install -m 755 files/osdos-firewall-networks "${LIB}/firewall-networks"' "$STAGE/00-run.sh" \
    || fail "00-run.sh doesn't install what tells the networks"
grep -q 'osdos-firewall.service' "$STAGE/01-run-chroot.sh" || fail "01-run-chroot.sh doesn't enable the unit"

# avahi by IPv4 alone and without wide-area DNS-SD: the stage's own lines run
# on Raspberry Pi OS's file, as Debian ships it (in short), change those
# three lines and no others.
mkdir -p "$T/etc/avahi"
printf '%s\n' '[server]' '#host-name=foo' 'use-ipv4=yes' 'use-ipv6=yes' 'ratelimit-burst=1000' '' \
    '[wide-area]' 'enable-wide-area=yes' '' \
    '[publish]' 'publish-hinfo=no' '#publish-aaaa-on-ipv4=yes' '#publish-a-on-ipv6=no' > "$T/etc/avahi/avahi-daemon.conf"
cp "$T/etc/avahi/avahi-daemon.conf" "$T/before.conf"
awk '/^AVAHI=/ { on = 1 } on { print } on && /^fi$/ && ++ends == 2 { exit }' "$STAGE/00-run.sh" > "$T/avahi.sh"
grep -q 'use-ipv6=no' "$T/avahi.sh" || fail "00-run.sh's avahi lines not found"
ETC="$T/etc" bash -e "$T/avahi.sh" || fail "00-run.sh's avahi lines failed on Raspberry Pi OS's file"
[ "$(diff "$T/before.conf" "$T/etc/avahi/avahi-daemon.conf" | grep '^>')" = $'> use-ipv6=no\n> enable-wide-area=no\n> publish-aaaa-on-ipv4=no' ] \
    || fail "avahi's file isn't changed as it should be: $(diff "$T/before.conf" "$T/etc/avahi/avahi-daemon.conf")"
# A file with neither line stops the build rather than leave IPv6 on, and so
# does one without the wide-area line.
printf '[server]\nuse-ipv4=yes\n' > "$T/etc/avahi/avahi-daemon.conf"
ETC="$T/etc" bash -e "$T/avahi.sh" 2> /dev/null && fail "a file without the lines doesn't stop the build"
printf '[server]\nuse-ipv6=yes\n\n[publish]\n#publish-aaaa-on-ipv4=yes\n' > "$T/etc/avahi/avahi-daemon.conf"
ETC="$T/etc" bash -e "$T/avahi.sh" 2> /dev/null && fail "a file without the wide-area line doesn't stop the build"
grep -qx 'avahi-daemon' "$STAGE/00-packages-nr" || fail "the stage doesn't name avahi-daemon"

# LAN Play's sockets are IPv4's (the room query and its answers, the seats'
# claims): the home network's IPv4 addresses cover every packet of it. One
# on IPv6 would need the filter looked at again.
grep -q 'QHostAddress::AnyIPv4' "$LANROOMS" || fail "LanRooms.cpp binds no IPv4 socket"
grep -q 'QHostAddress::AnyIPv6\|QHostAddress::Any)' "$LANROOMS" \
    && fail "LanRooms.cpp binds a socket on IPv6: see what osdos-firewall.nft lets in"

# The recomp engines' LAN games: each project's lan port (UDP), its host's
# program's, taken from the home network's addresses alone, as every LAN
# game's is (above). No rule outside the home network's names a port but
# DHCP's, which would take it from anywhere; and every host's arguments turn
# the project's service off, without which its program asks the home router to
# forward the port to the internet (UPnP or NAT-PMP).
lan() { awk '/"lan": *\{/ { on = 1 } on { print } on && /\}/ { on = 0 }' "$PROJECTS"; }
ports=$(lan | grep '"port"' | sed 's/[^0-9]//g' | sort -u)
[ -n "$ports" ] || fail "recomp-projects.json names no LAN port"
for port in $ports; do
    grep -q "UDP[[:space:]#]*$port\b" "$RULES" || fail "osdos-firewall.nft doesn't say what it does with UDP $port"
done
[ "$(rules | sed -n '/^chain input {/,$p' | grep -c 'dport\|sport')" = 2 ] || fail "a rule outside the home network's names a port other than DHCP's"
blocks=$(lan | grep -c '"lan": *{')
hosts=$(lan | grep '"host"')
[ "$(grep -c . <<< "$hosts")" = "$blocks" ] || fail "a project's lan has no host arguments"
while IFS= read -r line; do
    grep -qF '"--net-service", "off"' <<< "$line" || fail "a LAN host keeps its service on: $line"
done <<< "$hosts"

# Which networks are told: stand-ins for ip and nft, and the interfaces'
# kinds: a cable and Wi-Fi on one network, a VPN and a TAP of one left out,
# a network behind a router, the default route and a global IPv6 one aside
# (the rules' home4 and home6 keep that from opening anything); the user's own,
# what isn't a network in the file left out.
TELL="$STAGE/files/osdos-firewall-networks"
mkdir -p "$T/bin" "$T/net/eth0" "$T/net/wlan0" "$T/net/wg0" "$T/net/tap0"
echo 1 | tee "$T/net/eth0/type" "$T/net/wlan0/type" "$T/net/tap0/type" > /dev/null
echo 65534 > "$T/net/wg0/type"
touch "$T/net/tap0/tun_flags"
cat > "$T/bin/ip" <<IP
#!/bin/sh
case "\$1" in
    -4) cat "$T/routes4" ;;
    -6) cat "$T/routes6" ;;
    monitor) cat "$T/changes" ;;
esac
IP
cat > "$T/bin/nft" <<NFT
#!/bin/sh
cat > "$T/given"
if [ -e "$T/refuse" ] && grep -q also4 "$T/given" && grep -q 'add element.*also4' "$T/given"; then exit 1; fi
{ cat "$T/given"; echo --; } >> "$T/nft"
NFT
chmod +x "$T/bin/ip" "$T/bin/nft"
cat > "$T/routes4" <<'R'
default via 192.168.1.1 dev eth0 proto dhcp src 192.168.1.20 metric 100
192.168.1.0/24 dev eth0 proto kernel scope link src 192.168.1.20 metric 100
192.168.1.0/24 dev wlan0 proto kernel scope link src 192.168.1.21 metric 600
192.168.9.0/24 via 192.168.1.1 dev eth0
10.8.0.0/24 dev wg0 proto kernel scope link src 10.8.0.2
10.9.0.0/24 dev tap0 proto kernel scope link src 10.9.0.2
unreachable 10.10.0.0/16
R
cat > "$T/routes6" <<'R'
2001:db8:1::/64 dev eth0 proto ra metric 100 pref medium
fd12:3456::/64 dev eth0 proto ra metric 100 pref medium
fe80::/64 dev eth0 proto kernel metric 1024 pref medium
default via fe80::1 dev eth0 proto ra metric 100 pref medium
R
printf '%s\n' '# the other house' '192.168.20.0/24   # by the router' ' fd77::/64' '' '10.1.0.0/16; drop' '$(touch x)' \
    'tcp 8080   # a page of its own' ' udp 5000-5010' 'tcp 1; drop' 'tcp 123456' 'sctp 9' > "$T/also"
# SSH where its configuration has it, a comment's and another word's left out.
mkdir -p "$T/ssh/sshd_config.d"
printf '#Port 22\nPort 2222\nX11Forwarding no\nPortable 7\n' > "$T/ssh/sshd_config"
printf 'port 2200\n' > "$T/ssh/sshd_config.d/own.conf"
export OSDOS_FIREWALL_SSHD="$T/ssh"
tell() { PATH="$T/bin:$PATH" OSDOS_FIREWALL_SYS="$T/net" OSDOS_FIREWALL_ALSO="$T/also" bash "$TELL" "$@" 2>> "$T/said"; }
rm -f "$T/nft"
tell once || fail "the networks aren't told"
set4='add element inet osdos_firewall near4 { 192.168.1.0/24 }'
set6=$'add element inet osdos_firewall near6 { 2001:db8:1::/64 }\nadd element inet osdos_firewall near6 { fd12:3456::/64 }\nadd element inet osdos_firewall near6 { fe80::/64 }'
flush() { echo "flush set inet osdos_firewall $1"; }
want="$(flush near4)
$set4
$(flush near6)
$set6
$(flush also4)
add element inet osdos_firewall also4 { 192.168.20.0/24 }
$(flush also6)
add element inet osdos_firewall also6 { fd77::/64 }
$(flush also_tcp)
add element inet osdos_firewall also_tcp { 2200 }
add element inet osdos_firewall also_tcp { 2222 }
add element inet osdos_firewall also_tcp { 8080 }
$(flush also_udp)
add element inet osdos_firewall also_udp { 5000-5010 }
--"
[ "$(cat "$T/nft")" = "$want" ] || fail "told: $(cat "$T/nft")"
# A line of the user's own nft won't have: the rest all the same.
touch "$T/refuse"; rm -f "$T/nft"
tell once || fail "a line of the user's own stops the rest"
grep -qxF "$set4" "$T/nft" || fail "the network connected to isn't told beside a bad line"
grep -q 'add element inet osdos_firewall also' "$T/nft" && fail "a bad line of the user's own is told"
rm "$T/refuse"
# Followed: told at the start, and once more for a burst that changed
# something, not for one that didn't; over when ip monitor is.
mkfifo "$T/changes"; rm -f "$T/nft"
tell follow & follow=$!
exec 3> "$T/changes"
told() { for _ in $(seq 50); do [ "$(grep -c '^--$' "$T/nft" 2> /dev/null)" = "$1" ] && return 0; sleep 0.1; done; return 1; }
told 1 || fail "following doesn't begin by telling"
printf '3: eth0 inet 192.168.1.20/24\nlocal 192.168.1.20 dev eth0\n' >&3
sleep 1
told 1 || fail "told again with nothing changed"
sed -i 's/192\.168\.1\./10.0.0./g' "$T/routes4"
printf '3: eth0 inet 10.0.0.20/24\nlocal 10.0.0.20 dev eth0\n' >&3
told 2 || fail "another network isn't told"
grep -qxF 'add element inet osdos_firewall near4 { 10.0.0.0/24 }' "$T/given" || fail "another network isn't told as it is: $(cat "$T/given")"
exec 3>&-
wait "$follow" && fail "the end of ip monitor isn't the unit's to begin again"
# Settings' Home Networks, a line of its own in the file: the whole private
# ranges, the user's own networks beside them; not the word in a comment.
echo 'home   # Settings' >> "$T/also"; rm -f "$T/nft"
tell once || fail "Home Networks aren't told"
[ "$(grep near "$T/given" | grep -c 'add element')" = 4 ] && grep -qxF 'add element inet osdos_firewall near4 { 172.16.0.0/12 }' "$T/given" \
    && grep -qxF 'add element inet osdos_firewall also4 { 192.168.20.0/24 }' "$T/given" || fail "Home Networks: $(cat "$T/given")"
sed -i 's/^home .*/# home/' "$T/also"; rm -f "$T/nft"
tell once
grep -qF 172.16.0.0 "$T/given" && fail "a comment lets every home network in"
# No ip: the whole private ranges, as before it was asked.
rm -f "$T/nft"; mkdir "$T/noip"
for tool in bash cat grep sed sort tr; do ln -s "$(command -v $tool)" "$T/noip/"; done
cp "$T/bin/nft" "$T/noip/nft"
PATH="$T/noip" OSDOS_FIREWALL_SYS="$T/net" OSDOS_FIREWALL_ALSO=/nowhere "$(command -v bash)" "$TELL" once 2> /dev/null
[ "$(grep -c 'add element.* near' "$T/nft")" = 4 ] && grep -qF '{ 192.168.0.0/16 }' "$T/nft" || fail "without ip the private ranges aren't taken: $(cat "$T/nft")"

# The rules themselves, where nft can be asked: a check that changes nothing,
# then, in a network namespace of the test's own, read twice and taken away.
if command -v nft > /dev/null 2>&1 && [ "$(id -u)" = 0 ] && nft list tables > /dev/null 2>&1; then
    out=$(nft -c -f "$RULES" 2>&1) || fail "nft doesn't take the rules: $out"
    if command -v unshare > /dev/null 2>&1 && unshare -n true 2> /dev/null; then
        out=$(unshare -n sh -c 'nft -f "$1" && nft -f "$1" && nft list tables && nft delete table inet osdos_firewall && echo gone && nft list tables' \
              sh "$RULES" 2>&1)
        [ "$out" = $'table inet osdos_firewall\ngone' ] || fail "read twice and taken away: $out"
        # A wire from another machine, in two namespaces: what gets through by
        # the network it comes from, and the networks told by the script.
        if command -v ip > /dev/null 2>&1 && unshare -n ip link add name here type veth peer name there 2> /dev/null; then
            out=$(unshare -n -m bash "${BASH_SOURCE[0]%/*}/firewall_wire.sh" "$RULES" "$TELL" 2>&1)
            case $? in
                0) ;;
                77) echo "note: $out: nothing sent through the rules" ;;
                *) fail "on a wire: $out" ;;
            esac
        else
            echo "note: no ip, or no wire between namespaces: nothing sent through the rules"
        fi
    else
        echo "note: no network namespace of the test's own: the rules weren't loaded"
    fi
else
    echo "note: nft not here, or not root: the rules weren't given to nft"
fi

if [ "$fails" = 0 ]; then
    echo "PASS"
    exit 0
fi
exit 1
