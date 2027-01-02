#!/bin/bash
# The jobs GitHub found no machine for, started again
# (scripts/rerun-without-machine.sh), against a stand-in gh that keeps a run
# of its own: which runs are started again, how often, and which are left,
# and a branch's runs that are red or not done yet found by its workflows.
#
#   rerun_without_machine_test.sh <path to rerun-without-machine.sh>
set -euo pipefail

script=$1
command -v jq >/dev/null || { echo "This test needs jq, as the script does" >&2; exit 1; }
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
        sed 's/^/    /' "$work/out"
        failures=$((failures + 1))
    fi
}

# The stand-in: a run whose first $NONE tries found no machine for macOS, and
# whose try after them ends as $THEN says. It answers with GitHub's own JSON,
# put through the script's --jq by jq, as gh does.
mkdir "$work/bin"
cat > "$work/bin/gh" <<'GH'
#!/bin/bash
set -euo pipefail
[ "$1" = api ]; shift
filter=. path=
while [ $# -gt 0 ]; do
    case $1 in
        --jq) filter=$2; shift 2 ;;
        -X) [ "$2" = POST ]; shift 2 ;;
        *) path=$1; shift ;;
    esac
done
try=$(cat "$WORK/try")
if [ "$try" -le "$NONE" ]; then ended=failure mac=cancelled; else ended=$THEN mac=$THEN; fi
# The answers GitHub fails to give before it gives one.
if [ "$(cat "$WORK/mute")" -gt 0 ]; then
    echo $(($(cat "$WORK/mute") - 1)) > "$WORK/mute"
    echo "gh: HTTP 502" >&2
    exit 1
fi
case $path in
    repos/me/it/actions/runs/7)
        # Not done yet for the first $BUSY looks at it.
        busy=$(cat "$WORK/busy")
        [ "$busy" -eq 0 ] || echo $((busy - 1)) > "$WORK/busy"
        jq -n --argjson try "$try" --arg ended "$ended" --arg home "${HOME_REPO:-me/it}" --argjson busy "$busy" \
            '{status: (if $busy > 0 then "in_progress" else "completed" end),
              conclusion: (if $busy > 0 then null else $ended end), run_attempt: $try, head_sha: "abc",
              head_branch: "a/branch", head_repository: {full_name: $home}}' ;;
    "repos/me/it/actions/workflows/mac.yml/runs?head_sha=abc&per_page=100")
        jq -n --arg ended "$ended" --argjson busy "$(cat "$WORK/busy")" \
            '{workflow_runs: [(if $busy > 0 then {id: 7, status: "in_progress", conclusion: null}
                               else {id: 7, status: "completed", conclusion: $ended} end),
                              {id: 6, status: "completed", conclusion: "success"}]}' ;;
    "repos/me/it/actions/workflows/other.yml/runs?head_sha=abc&per_page=100")
        echo '{"workflow_runs": [{"id": 5, "status": "completed", "conclusion": "action_required"}]}' ;;
    repos/me/it/commits/a%2Fbranch) jq -n --arg sha "${NEWEST:-abc}" '{sha: $sha}' ;;
    "repos/me/it/actions/runs/7/jobs?per_page=100&page=1")
        jq -n --arg mac "$mac" --arg other "${OTHER:-success}" \
            '{jobs: [{id: 1, name: "Linux", conclusion: $other}, {id: 2, name: "macOS arm64", conclusion: $mac},
                     {id: 3, name: "deploy", conclusion: "skipped"}]}' ;;
    "repos/me/it/actions/runs/7/jobs?per_page=100&page="[23]) echo '{"jobs": []}' ;;
    repos/me/it/check-runs/2/annotations)
        jq -n --arg why "${WHY:-The job was not acquired by Runner of type hosted even after multiple attempts}" \
            '[{message: $why}, {message: "Due to capacity constraints, queue times may be longer."}]' ;;
    repos/me/it/actions/runs/7/rerun-failed-jobs)
        echo $((try + 1)) > "$WORK/try"; echo '{}' ;;
    *) echo "gh: no such address: $path" >&2; exit 1 ;;
esac | jq -r "$filter"
GH
chmod +x "$work/bin/gh"

# The tries the run was at when the script was done with it.
tries_of() {
    echo 1 > "$work/try"
    echo "${mute:-0}" > "$work/mute"
    echo "${busy:-0}" > "$work/busy"
    env PATH="$work/bin:$PATH" WORK="$work" GITHUB_REPOSITORY=me/it PAUSE=0 "$@" \
        timeout 30 bash "$script" "${what[@]}" > "$work/out" 2>&1 || echo "exit $?"
    cat "$work/try"
}

is() { [ "$1" = "$2" ]; }
what=(7)

check "a job without a machine is started again until it has one" is "$(tries_of NONE=3 THEN=success)" 4
check "and no further once it failed of its own" is "$(tries_of NONE=1 THEN=failure)" 2
check "up to TRIES times, then a warning" is "$(tries_of NONE=99 THEN=success TRIES=4)" 5
check "the warning names the run" grep -q '^::warning::.*run 7 in 5 tries' "$work/out"
check "a run that succeeded is left" is "$(tries_of NONE=0 THEN=success)" 1
check "a run with another job that failed is left" is "$(tries_of NONE=9 THEN=success OTHER=failure)" 1
check "a job cancelled by someone is left" \
    is "$(tries_of NONE=9 THEN=success WHY='The run was canceled by @someone.')" 1
check "a run of a commit with a newer one after it is left" is "$(tries_of NONE=9 THEN=success NEWEST=def)" 1
check "a run of another repository's branch is left" is "$(tries_of NONE=9 THEN=success HOME_REPO=you/it)" 1
check "an answer GitHub fails to give is asked for again" is "$(mute=5 tries_of NONE=1 THEN=success)" 2
check "but not for ever" is "$(mute=99 tries_of NONE=1 THEN=success)" $'exit 1\n1'

what=(--branch a/branch mac.yml other.yml)
check "a branch's red run is started again, its other runs left" is "$(tries_of NONE=2 THEN=success)" 3
check "a run of it that is not done yet is waited for" is "$(busy=3 tries_of NONE=1 THEN=success)" 2
check "and left once it succeeded" is "$(busy=3 tries_of NONE=0 THEN=success)" 1
check "a branch with no red run is left" is "$(tries_of NONE=0 THEN=success)" 1
check "and says so" grep -qx "No run of a/branch's newest commit is red or not done yet." "$work/out"
what=(--branch gone/branch mac.yml)
check "a branch that is gone is left" is "$(tries_of NONE=2 THEN=success)" 1
check "and says so" grep -qx "There is no branch gone/branch." "$work/out"

[ "$failures" -eq 0 ]
