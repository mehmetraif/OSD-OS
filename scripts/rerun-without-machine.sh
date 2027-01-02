#!/usr/bin/env bash
# Starts a workflow run's jobs again when they are red for want of a machine
# alone (.github/workflows/no-machine.yml). GitHub gives up on a job after 15
# minutes when it has no machine free for it, macOS above all, and calls it
# cancelled, which leaves the run red though nothing of it failed. Waits for
# each try to end, up to TRIES of them.
#
# A run with any other red job is left to be looked at: one that failed, or
# one someone cancelled. So is one of a commit that is no longer its branch's
# newest, whose jobs would push the newer run's aside.
#
# With --branch it does so for every run of the branch's newest commit that is
# red or not done yet, among those of the workflows named, side by side.
#
#   GITHUB_REPOSITORY=<owner>/<repo> scripts/rerun-without-machine.sh <run id>
#   GITHUB_REPOSITORY=<owner>/<repo> scripts/rerun-without-machine.sh --branch <branch> <workflow file>...
set -euo pipefail

repo=${GITHUB_REPOSITORY:?}

if [ "${1:-}" = --branch ]; then
    branch=${2:?the name of a branch}
    shift 2
    ref=$(jq -rn --arg ref "$branch" '$ref | @uri')
    if ! newest=$(gh api "repos/$repo/commits/$ref" --jq .sha); then
        echo "There is no branch $branch."
        exit 0
    fi
    runs=$(for workflow in "$@"; do
        gh api "repos/$repo/actions/workflows/$workflow/runs?head_sha=$newest&per_page=100" \
            --jq '.workflow_runs[] | select((.status | IN("queued", "in_progress")) or
                (.conclusion | IN("cancelled", "failure"))) | .id'
    done)
    [ -n "$runs" ] || echo "No run of $branch's newest commit is red or not done yet."
    for run in $runs; do
        bash "$0" "$run" &
    done
    wait
    exit 0
fi

run=${1:?the id of a workflow run}
tries=${TRIES:-6}
pause=${PAUSE:-60}

leave() {
    echo "Run $run is left as it is: $1"
    exit 0
}

# The run as it is now: its state, how it ended, which try it is, its commit,
# its branch or tag, and the repository that is in.
look() {
    IFS=$'\t' read -r state ended attempt commit branch home < <(gh api "repos/$repo/actions/runs/$run" \
        --jq '[.status, .conclusion // "-", .run_attempt, .head_sha, .head_branch, .head_repository.full_name] | @tsv')
}

# Until the run is as asked. An answer GitHub fails to give is asked for
# again, but not for ever: ten in a row are no passing fault.
wait_until() {
    local unanswered=0
    until look && "$@"; do
        if [ -n "$state" ]; then
            unanswered=0
        elif ((++unanswered == 10)); then
            echo "::error::GitHub says nothing of run $run" >&2
            exit 1
        fi
        sleep "$pause"
    done
}
has_ended() { [ "$state" = completed ]; }
is_a_new_try() { [ "$attempt" != "$before" ]; }

for ((try = 1; ; try++)); do
    wait_until has_ended
    [ "$ended" != success ] || leave "it succeeded."
    [ "$home" = "$repo" ] || leave "its branch is in another repository."
    ref=$(jq -rn --arg ref "$branch" '$ref | @uri')
    newest=$(gh api "repos/$repo/commits/$ref" --jq .sha) || leave "$branch is gone."
    [ "$newest" = "$commit" ] || leave "$branch has a newer commit."

    red=$(for page in 1 2 3; do
        gh api "repos/$repo/actions/runs/$run/jobs?per_page=100&page=$page" \
            --jq '.jobs[] | select(.conclusion | IN("success", "skipped", "neutral") | not) | [.id, .conclusion, .name] | @tsv'
    done)
    [ -n "$red" ] || leave "no job of it is red."
    while IFS=$'\t' read -r job conclusion name; do
        [ "$conclusion" = cancelled ] || leave "$name ended as $conclusion."
        gh api "repos/$repo/check-runs/$job/annotations" --jq '.[].message' |
            grep -c 'not acquired by Runner' >/dev/null || leave "$name was cancelled, not without a machine."
        echo "$name got no machine (try $attempt of the run)."
    done <<<"$red"

    if ((try > tries)); then
        echo "::warning::GitHub had no machine for run $run in $try tries: start its failed jobs again by hand."
        exit 0
    fi
    gh api -X POST "repos/$repo/actions/runs/$run/rerun-failed-jobs" >/dev/null
    echo "Started again."
    # The run still says how it ended until the new try is made.
    before=$attempt
    wait_until is_a_new_try
done
