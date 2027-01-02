#!/usr/bin/env bash
# The firewall's rules on a wire (firewall_test.sh runs this in a network
# namespace of its own): this device on 192.168.50.0/24, another machine at
# the wire's far end with addresses of several networks, each trying to
# connect to a port here. Only its own network's gets through, and one named
# in the user's file, and only to LAN Play's ports or one named there; a
# room's answer to a broadcast comes back; told again as this device moves to
# another network.
# A mount namespace too: /sys as it stands is the real network's.
#   unshare -n -m firewall_wire.sh <osdos-firewall.nft> <osdos-firewall-networks>
set -u
RULES="$1"
TELL="$2"
D="$(mktemp -d)"
follow=""
trap 'kill $(jobs -p) 2> /dev/null; [ -z "$follow" ] || kill -- "-$follow" 2> /dev/null; umount "$D/sys" 2> /dev/null; rm -rf "$D"' EXIT
fails=0
mkdir "$D/sys"
mount -t sysfs sysfs "$D/sys" || { echo "no /sys of its own"; exit 77; }
export OSDOS_FIREWALL_SYS="$D/sys/class/net" OSDOS_FIREWALL_ALSO="$D/also" OSDOS_FIREWALL_SSHD="$D"

# The other machine: a namespace held by a sleeping process.
unshare -n sleep 60 &
far=$!
for _ in $(seq 50); do [ "$(readlink /proc/$far/ns/net)" != "$(readlink /proc/self/ns/net)" ] && break; sleep 0.1; done
over() { nsenter -t "$far" -n "$@"; }
ip link add name here type veth peer name there
ip link set there netns "$far"
ip link set lo up
ip link set here up
ip addr add 192.168.50.1/24 dev here
over ip link set lo up
over ip link set there up
for address in 192.168.50.2/24 192.168.60.2/24 10.8.0.2/24 8.8.8.8/24 169.254.9.9/16; do
    over ip addr add "$address" dev there
done
over ip route add 192.168.70.1 dev there
# Each answered on the wire, whatever its network.
for network in 192.168.60.0/24 10.8.0.0/24 8.8.8.0/24 169.254.0.0/16; do ip route add "$network" via 192.168.50.2; done

# RetroArch's game here (TCP 55435), and a program of the user's (TCP 8080).
python3 - "$D/port" <<'P' &
import selectors, socket, sys
waiting = selectors.DefaultSelector()
for port in (55435, 8080):
    server = socket.socket()
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(("0.0.0.0", port)); server.listen(50)
    waiting.register(server, selectors.EVENT_READ)
open(sys.argv[1], "w").write("up")
while True:
    for key, _ in waiting.select():
        key.fileobj.accept()[0].close()
P
for _ in $(seq 50); do [ -s "$D/port" ] && break; sleep 0.1; done
port=55435
# Another OSD/OS, whose rooms answer what is asked of them as a broadcast from
# RetroArch's port, and another program there from a port of its own.
nsenter -t "$far" -n python3 - "$D/rooms" > /dev/null 2>&1 <<'P' &
import socket, sys
ask = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
ask.bind(("0.0.0.0", 55435))
other = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
other.bind(("0.0.0.0", 9999))
open(sys.argv[1], "w").write("up")
while True:
    _, asker = ask.recvfrom(100)
    other.sendto(b"other", asker)
    ask.sendto(b"room", asker)
P
for _ in $(seq 50); do [ -s "$D/rooms" ] && break; sleep 0.1; done
answers() {
    python3 -c '
import socket, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(0.6)
s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
s.sendto(b"RANQ", (sys.argv[1], 55435))
came = []
try:
    while True: came.append(s.recv(100).decode())
except OSError: print(" ".join(came) or "none")' "$1"
}
# Whether the machine at the far end connects from one of its addresses.
from() {
    over python3 -c '
import socket, sys
s = socket.socket(); s.settimeout(0.6); s.bind((sys.argv[1], 0))
try: s.connect((sys.argv[2], int(sys.argv[3]))); print("in")
except OSError: print("out")' "$1" "$here" "$port"
}
check() { [ "$(from "$2")" = "$3" ] || { echo "$1: $2 isn't $3"; fails=$((fails + 1)); }; }

here=192.168.50.1
check "no firewall" 192.168.50.2 in
check "no firewall" 192.168.60.2 in
nft -f "$RULES" || { echo "the rules weren't loaded"; exit 1; }
check "nothing told" 192.168.50.2 out
check "nothing told" 169.254.9.9 in
bash "$TELL" once 2> /dev/null || { echo "nothing was told"; exit 1; }
check "its own network" 192.168.50.2 in
port=8080; check "a port of no OSD/OS's" 192.168.50.2 out; port=55435
[ "$(answers 192.168.50.255)" = room ] || { echo "a room's answer to the broadcast: $(answers 192.168.50.255)"; fails=$((fails + 1)); }
for address in 192.168.60.2 10.8.0.2 8.8.8.8; do check "another network" "$address" out; done
printf '192.168.60.0/24\n8.8.8.0/24 # a public one, by name\ntcp 8080\n' > "$D/also"
bash "$TELL" once 2> /dev/null
check "one the user names" 192.168.60.2 in
check "one the user names" 8.8.8.8 in
port=8080; check "a port the user names" 192.168.50.2 in; check "...from no other network" 10.8.0.2 out; port=55435
check "and no other" 10.8.0.2 out
# Followed: this device on another network.
rm "$D/also"
setsid bash "$TELL" follow > /dev/null 2>&1 &
follow=$!
ip addr add 10.8.0.1/24 dev here
ip addr del 192.168.50.1/24 dev here
here=10.8.0.1
for _ in $(seq 10); do [ "$(from 10.8.0.2)" = in ] && break; sleep 0.1; done
check "its new network" 10.8.0.2 in
ip route replace 192.168.50.0/24 via 10.8.0.2
check "the one it left" 192.168.50.2 out
[ "$fails" = 0 ]
