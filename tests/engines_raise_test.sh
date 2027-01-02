#!/bin/bash
# The daily engine raise (.github/workflows/engines.yml) with its pull request
# open: the branch engines/raise made again from the default branch, which may
# have moved since, with the commits added to it by hand and no others. The
# workflow's own lines, on a clone as deep as its checkout asks for, against a
# stand-in origin and gh.
#
#   engines_raise_test.sh <path to engines.yml>
set -euo pipefail

workflow=$1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

failures=0
check() {
    local name=$1
    shift
    if "$@"; then
        echo "PASS: $name"
    else
        echo "FAIL: $name"
        failures=$((failures + 1))
    fi
}

export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null
export GIT_AUTHOR_NAME=Test GIT_AUTHOR_EMAIL=test@example.com GIT_COMMITTER_NAME=Test GIT_COMMITTER_EMAIL=test@example.com
bot="41898282+github-actions[bot]@users.noreply.github.com"

# The branch's lines, from the look at the open pull request to the push, and
# the checkout's depth (1 where it names none, as the action has it).
# shellcheck disable=SC2016  # the workflow's own $(gh …), as written
sed -n '/^ *if \[ -n "\$(gh pr list --head engines\/raise/,/^ *git push -f origin engines\/raise$/p' "$workflow" |
    sed '/^ *git push -f origin engines\/raise$/q' > "$work/carry.sh"
check "the workflow's lines are found" grep -q 'git push -f' "$work/carry.sh"
depth=$(sed -n '/- name: Checkout$/,/^$/s/^ *fetch-depth: *\([0-9]*\).*/\1/p' "$workflow")
depth=${depth:-1}

mkdir "$work/bin"
printf '#!/bin/sh\necho 194\n' > "$work/bin/gh"
chmod +x "$work/bin/gh"

commit() { # <folder> <file> <text> <subject> [email]
    echo "$3" > "$1/$2"
    git -C "$1" add -A
    GIT_AUTHOR_EMAIL=${5:-test@example.com} git -C "$1" commit -q -m "$4"
}

# A default branch of a few commits, and an earlier raise open on it.
origin() { # <name>: at $work/<name>.git, worked on in $work/<name>
    git init -q -b main "$work/$1"
    commit "$work/$1" app one "The first commit"
    commit "$work/$1" app two "The app"
    commit "$work/$1" engines 1 "The engines"
    git -C "$work/$1" switch -q -c engines/raise
    commit "$work/$1" engines 2 "Raised to 2" "$bot"
    git clone -q --bare "$work/$1" "$work/$1.git"
    git -C "$work/$1" remote add origin "$work/$1.git"
}

publish() { git -C "$work/$1" push -q -f origin main engines/raise; }

# Today's raise to <engines>, in a clone of the origin as the workflow's is.
raise() { # <name> <engines>
    local -a deep=()
    [ "$depth" = 0 ] || deep=(--depth "$depth")
    rm -rf "$work/run"
    git clone -q "${deep[@]}" --branch main "file://$work/$1.git" "$work/run"
    git -C "$work/run" switch -q -C engines/raise
    commit "$work/run" engines "$2" "Raised to $2" "$bot"
    (cd "$work/run" && PATH="$work/bin:$PATH" bash -euo pipefail "$work/carry.sh") > "$work/log" 2>&1
}

subjects() { git -C "$work/$1.git" log --reverse --format=%s main..engines/raise | paste -sd,; }
tip() { git -C "$work/$1.git" rev-parse engines/raise; }
on_main() { [ "$(git -C "$work/$1.git" merge-base main engines/raise)" = "$(git -C "$work/$1.git" rev-parse main)" ]; }

origin moved
git -C "$work/moved" switch -q main
commit "$work/moved" app three "The app, since"
publish moved
check "a raise after the default branch moved goes through" raise moved 3
check "it is one commit" test "$(subjects moved)" = "Raised to 3"
check "it is on the default branch as it is now" on_main moved

origin byhand
commit "$work/byhand" patch new "The patch made again"
git -C "$work/byhand" switch -q main
commit "$work/byhand" app three "The app, since"
publish byhand
check "a raise over a commit added by hand goes through" raise byhand 3
check "the commit is carried over" test "$(subjects byhand)" = "Raised to 3,The patch made again"
check "both are on the default branch as it is now" on_main byhand

origin clash
commit "$work/clash" engines "2, by hand" "The engines by hand"
publish clash
before=$(tip clash)
check "a commit that no longer applies stops the raise" eval '! raise clash 3'
check "it is named" grep -q '::error::.*added to engines/raise by hand' "$work/log"
check "the branch stays as it was" test "$(tip clash)" = "$before"

origin same
publish same
before=$(tip same)
check "a raise to the same engines goes through" raise same 2
check "the branch and its checks stay" test "$(tip same)" = "$before"

# The checks started on the branch are the pull request's: each of those
# workflows skips the pull request itself, in every job that waits for no
# other, or it would be built a second time.
folder=$(dirname "$workflow")
started=$(sed -n 's/^ *workflows+\{0,1\}=(\(.*\))$/\1/p' "$workflow" | tr ' ' '\n' | sort -u)
check "the workflows started are found" grep -qx fbneo.yml <<< "$started"
skips() { # <workflow file>
    awk '/^jobs:/ { on = 1; next }
         on && /^  [a-z0-9-]+:$/ { if (job && !fine) exit 1; job = $1; fine = 0 }
         on && /^    (needs:|if: github\.event_name != .pull_request. \|\| github\.actor != .github-actions\[bot\].$)/ { fine = 1 }
         END { exit !(job && fine) }' "$folder/$1"
}
for name in $started; do
    check "$name skips the raise's own pull request" skips "$name"
done
check "the jobs without a machine are seen to" grep -q 'gh workflow run no-machine.yml' "$workflow"
check "which that workflow can be started for" grep -q '^  workflow_dispatch:$' "$folder/no-machine.yml"

[ "$failures" -eq 0 ]
