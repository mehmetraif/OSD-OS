#!/usr/bin/env bash
# ──────────────────────────────────────────────────────────────────────────────
# The OSD/OS stage (os/stage-osdos) made ready to build an image with: copied
# to where the image's builder reads it, with the pieces generated from this
# repository. Sourced by os/build.sh, which hands it to pi-gen for the
# Raspberry Pi image, and by os/pc/build.sh, which runs its scripts in mkosi
# for the PC image.
#
#   osdos_prepare_stage <stage directory to make> <app tarball>
#
# Reads OSDOS_STREAMING, OSDOS_YOUTUBE, OSDOS_ARCADE and OSDOS_ROOT_SIZE, as
# os/build.sh documents them.
# ──────────────────────────────────────────────────────────────────────────────

OSDOS_OS_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)

osdos_prepare_stage() {
    local STAGE=$1 TARBALL=$2
    local HERE="${OSDOS_OS_DIR}"
    local REPO_ROOT
    REPO_ROOT=$(cd "${HERE}/.." && pwd)
    cp -a "${HERE}/stage-osdos" "${STAGE}"
    mkdir -p "${STAGE}/01-app/files"
    # The streaming modules' browser is the bulk of the image; OSDOS_STREAMING=0
    # leaves it out (the modules then say what to install).
    if [ "${OSDOS_STREAMING:-1}" = "0" ]; then
        touch "${STAGE}/04-streaming/SKIP"
    fi
    # YouTube's yt-dlp and Deno; with OSDOS_YOUTUBE=0 the module says yt-dlp is
    # missing.
    if [ "${OSDOS_YOUTUBE:-1}" = "0" ]; then
        touch "${STAGE}/06-youtube/SKIP"
    fi
    # MAME for the Arcade module, and RetroArch with FinalBurn Neo, its second
    # engine; with OSDOS_ARCADE=0 the module says MAME is missing.
    if [ "${OSDOS_ARCADE:-1}" = "0" ]; then
        touch "${STAGE}/08-arcade/SKIP"
    fi
    # The film partition, unless OSDOS_ROOT_SIZE=0 leaves the card to the system.
    case "${OSDOS_ROOT_SIZE:-16}" in
        ''|*[!0-9]*) echo "error: OSDOS_ROOT_SIZE must be a whole number of GiB" >&2; exit 1 ;;
    esac
    if [ "${OSDOS_ROOT_SIZE:-16}" -eq 0 ]; then
        touch "${STAGE}/05-media/SKIP"
    fi
    # pi-gen silently skips a prerun.sh or NN-run.sh that isn't executable, which
    # would leave the stage without its root filesystem or the app. Don't rely on
    # the checkout having kept the bits (a ZIP download, a Windows clone).
    chmod +x "${STAGE}/prerun.sh" "${STAGE}"/*/[0-9][0-9]-run.sh

    # The launcher, the stop helper, the exit-to-terminal unit and the polkit rule
    # that lets the app's user use NetworkManager are taken verbatim from
    # scripts/install.sh, so the image and a manual install never drift apart.
    extract() {
        awk -v marker="$1" '
            $0 ~ "<< .?" marker ".?$" { on = 1; next }
            on && $0 == marker        { exit }
            on                        { print }
        ' "${REPO_ROOT}/scripts/install.sh"
    }
    extract LAUNCHER_SCRIPT > "${STAGE}/01-app/files/osdos-launcher"
    extract STOP_HELPER     > "${STAGE}/02-system/files/osdos-stop"
    extract TERMINAL_UNIT   > "${STAGE}/02-system/files/osdos-terminal.service"
    extract POLKIT_RULE     > "${STAGE}/02-system/files/50-osdos-networkmanager.rules"
    # The app's requests of root, each a socket and the unit behind it, written
    # from the installer's own lines (its ROOT_REQUESTS block).
    eval "$(awk '/# ROOT_REQUESTS_BEGIN$/ { on = 1; next }
                 /# ROOT_REQUESTS_END$/   { exit }
                 on                       { print }' "${REPO_ROOT}/scripts/install.sh")"
    [ "$(type -t root_request_service)" = function ] \
        || { echo "error: could not extract ROOT_REQUESTS from scripts/install.sh" >&2; exit 1; }
    for request in "${ROOT_REQUESTS[@]}"; do
        root_request_socket "${request}" > "${STAGE}/02-system/files/osdos-${request%%|*}.socket"
        root_request_service "${request}" > "${STAGE}/02-system/files/osdos-${request%%|*}@.service"
    done
    for f in 01-app/files/osdos-launcher 02-system/files/osdos-stop; do
        head -n1 "${STAGE}/${f}" | grep -q '^#!' \
            || { echo "error: could not extract ${f} from scripts/install.sh" >&2; exit 1; }
    done
    for f in "${STAGE}/02-system/files/osdos-terminal.service" \
             "${STAGE}"/02-system/files/osdos-*.socket "${STAGE}"/02-system/files/osdos-*@.service; do
        head -n1 "${f}" | grep -q '^\[Unit\]' \
            || { echo "error: could not extract ${f##*/} from scripts/install.sh" >&2; exit 1; }
    done
    grep -q '^polkit\.addRule(' "${STAGE}/02-system/files/50-osdos-networkmanager.rules" \
        || { echo "error: could not extract 50-osdos-networkmanager.rules from scripts/install.sh" >&2; exit 1; }

    cp "${TARBALL}" "${STAGE}/01-app/files/osdos.tar.gz"
    # The engines' versions every OSD/OS machine plays with, which the arcade
    # stage checks Debian's MAME and RetroArch against.
    mkdir -p "${STAGE}/08-arcade/files"
    cp "${REPO_ROOT}/scripts/engines.env" "${STAGE}/08-arcade/files/engines.env"
    # What the image is made of and under which licences, os/NOTICE.
    cp "${HERE}/NOTICE" "${STAGE}/01-app/files/NOTICE"
}
