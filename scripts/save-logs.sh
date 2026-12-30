#!/bin/sh
# OSD/OS's logs, copied where a computer reading the card finds them.
#
#   save-logs.sh <data folder> <card folder>
#
# The app runs this for Settings → Quit → Save Logs on the OSD/OS image
# (AppCore::saveLogs()), with its data folder and OSDOS_MEDIA_DIR, the card's
# OSD-OS partition, which Windows and macOS show as a drive of its own. The
# journal lives in memory there and is gone at the next start, so what a bug
# report wants is copied to that partition, into Logs/<date_time>/:
#
#   osdos.log            the app's journal since the Pi started
#   system.log           the whole journal since then (the kernel's and the
#                        other services' lines), its last 50000 lines
#   stall-report.txt     a freeze's report, and crash-report.txt a crash's,
#                        where there is one
#   retroarch-last.log   RetroArch's log of the last FinalBurn Neo game
#   app-this-run.log     what OSD/OS has logged since it started, from its own
#                        file (osdos.log in the data folder)
#   app-previous-run.log what the run before logged (osdos-previous.log): the
#                        one that froze or went black, after the Pi was
#                        switched off and on, as the journal is gone then
#
# Not mpv's own log (osdos-mpv.log in the app's run-time folder,
# /tmp/runtime-<user> under the service): it holds each video's full address,
# a media server's token with it, and the partition is anyone's to read.
#
# The newest ten folders are kept. Nothing is done when the folder isn't
# there or can't be written (the partition not mounted, or read-only). Prints
# the folder it wrote. Where one of them doesn't get there whole (a full
# partition) it says so and exits 1, with none of this copy left behind.
set -u

data=${1:-}
card=${2:-}
if [ -z "$data" ] || [ -z "$card" ]; then
    echo "usage: save-logs.sh <data folder> <card folder>" >&2
    exit 2
fi
if [ ! -d "$card" ] || [ ! -w "$card" ]; then
    exit 0
fi

logs="$card/Logs"
# Without colons: exFAT and Windows take none in a name.
dir="$logs/$(date +%Y-%m-%d_%H-%M-%S)"
not_saved() {
    rm -rf "$dir"
    echo "The OSD-OS partition is full or can't be written. Make room on it, then save them again" >&2
    exit 1
}
mkdir -p "$dir" 2> /dev/null || not_saved

# A secret in an address blanked on the way, as the app's own log does
# (src/util/RedactSecrets.h, whose every pattern is here too), whatever wrote
# the line: a media server's token (t=, token=, api_key=; an API key written
# anywhere, api-key=, ApiKey= or API_KEY=, in any case; Plex's X-Plex-Token,
# in a query or as a header, "X-Plex-Token: ...", up to a &, a space or a
# quote; and Jellyfin's and Emby's Token="..." in their Authorization
# header), and the sign-in before a host
# (scheme://user:password@host), the host kept. That sign-in in two steps:
# with a password (a name, a colon, and what follows is no port number), up
# to the word's last @, so that a password written with its own @, /, ? or #
# leaves no tail; then without one (a name alone, a password of digits), up
# to the last @ before the path. An @ in a path or a query alone is none.
# And the sign-in in a query (?username=...&password=...): the value of a
# key that is, or ends in, password, passwd, pwd or token, or is pass, pw,
# username, user, login or t, in any case, up to the next &; an empty value and
# a key that only holds one of the words (bypass, userid) are left.
# And a game's netplay password as RetroArch's config writes it
# (netplay_password = "...", netplay_spectate_password), or as JSON or an
# option has it: in quotes up to the closing one, without them to the line's
# end; an empty value left.
# Byte by byte (LC_ALL=C): under a UTF-8 locale sed matches no byte that isn't
# UTF-8, and a secret with one in it would stay.
hide() {
    LC_ALL=C sed -E \
        -e 's/([?&;]([Tt]|[Tt]oken|X-Plex-Token|api_?key|[Aa]pi[Kk]ey)=)[^&;[:space:]"]*/\1HIDDEN/g' \
        -e 's/(api[_-]?key=)[^&[:space:]]+/\1HIDDEN/gI' \
        -e 's/(X-Plex-Token"?[[:space:]]*[=:][[:space:]]*"?)[^&[:space:]"]+/\1HIDDEN/g' \
        -e 's/Token="[^"]+"/Token="HIDDEN"/g' \
        -e 's|://[^/?#[:space:]:@["]*:[0-9]*[^0-9/?#[:space:]][^[:space:]]*@|://HIDDEN@|g' \
        -e 's|://[^/?#[:space:]]*@|://HIDDEN@|g' \
        -e 's/([?&;]([[:alnum:]_.-]*(password|passwd|pwd|token)|pass|pw|username|user|login|t)=)[^&[:space:]]+/\1HIDDEN/gI' \
        -e 's/(netplay_(spectate_)?password"?[[:blank:]]*[=:][[:blank:]]*")[^"]+/\1HIDDEN/g' \
        -e 's/(netplay_(spectate_)?password"?[[:blank:]]*[=:][[:blank:]]*)[^"[:space:]][^"]*/\1HIDDEN/g'
}

# A flood folded: a line saying what one of the last four lines said (its
# time aside) is left out, and where they stop, one line says how many were
# and when the last was. A refused flip or a driver's error, many times a
# second, would otherwise fill the file and bury the rest.
fold() {
    awk '
    function flush() {
        if (folded) print "  ... " folded " more of the line(s) above, the last: " last
        folded = 0
    }
    {
        key = $0
        sub(/^[A-Z][a-z][a-z] +[0-9]+ [0-9:.]+ /, "", key)
        sub(/^[0-9][0-9]:[0-9][0-9]:[0-9][0-9][.0-9]* /, "", key)
        for (i = 1; i <= n; i++)
            if (recent[i] == key) { folded++; last = $0; next }
        flush()
        print
        if (n < 4) n++
        for (i = n; i > 1; i--) recent[i] = recent[i - 1]
        recent[1] = key
    }
    END { flush() }'
}

# What a pipe here ends with is its last command's: awk's, or sed's, which
# fail where the partition has no room for what they write.
full=""
# The small files first, on the card before the journal is read: a journal
# a flood has filled takes longest, and should the copy be cut short (the
# app's time limit, the Pi switched off), what matters most is there.
if [ -f "$data/osdos.log" ]; then
    hide < "$data/osdos.log" | fold 2> /dev/null > "$dir/app-this-run.log" || full=1
fi
if [ -f "$data/osdos-previous.log" ]; then
    hide < "$data/osdos-previous.log" | fold 2> /dev/null > "$dir/app-previous-run.log" || full=1
fi
for report in stall-report.txt crash-report.txt; do
    if [ -f "$data/$report" ]; then
        hide < "$data/$report" 2> /dev/null > "$dir/$report" || full=1
    fi
done
if [ -f "$data/arcade/retroarch/last.log" ]; then
    hide < "$data/arcade/retroarch/last.log" | fold 2> /dev/null > "$dir/retroarch-last.log" || full=1
fi
sync

if [ -z "$full" ] && command -v journalctl > /dev/null 2>&1; then
    journalctl -b --no-pager -o short-precise -u osdos.service 2>&1 | hide 2> /dev/null \
        | fold 2> /dev/null > "$dir/osdos.log" || full=1
    sync
    journalctl -b --no-pager -o short-precise -n 50000 2>&1 | hide 2> /dev/null \
        | fold 2> /dev/null > "$dir/system.log" || full=1
fi
[ -z "$full" ] || not_saved

# The oldest gone, past the newest ten: the shell lists them by name, which
# is by their time.
set -- "$logs"/????-??-??_??-??-??
if [ -d "$1" ]; then
    while [ "$#" -gt 10 ]; do
        rm -rf "$1"
        shift
    done
fi

# On the card before the Pi powers off; a card that failed as it was written
# says so here.
sync -f "$dir" 2> /dev/null || not_saved
echo "$dir"
