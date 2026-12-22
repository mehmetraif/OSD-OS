#!/bin/bash -e

# The Arcade module's engines in the image, at the versions every OSD/OS
# machine plays with (scripts/engines.env, which os/build.sh puts in
# files/):
#
# - FinalBurn Neo comes with the app (01-app): both of OSD/OS's cores, built
#   from the commit engines.env names, with FinalBurn Neo's list of arcade
#   games and its licence, in /opt/osdos/lib/osdos and
#   /opt/osdos/share/osdos/fbneo. An update of the app brings them along.
# - TAD reComp's core comes with the app too (01-app), built from the commit
#   engines.env names (scripts/build-tadrecomp.sh), beside FinalBurn Neo's
#   in /opt/osdos/lib/osdos, with its licence in
#   /opt/osdos/share/osdos/tadrecomp. It plays TAD Corporation's boards from
#   the user's own dumps; none comes with it.
# - MAME and RetroArch are Debian trixie's (00-packages-nr). Their versions
#   are the lowest any distribution of OSD/OS has, which engines.env pins
#   every machine to. A Debian whose versions have risen stops the build
#   here: engines.env rises with them (.github/workflows/engines.yml), and
#   the Windows downloads follow.
# - The RetroArch the games play in comes with the app too, beside the
#   cores (/opt/osdos/lib/osdos/retroarch, scripts/build-retroarch.sh): the
#   same version, built with TLS, where Debian's has none and asks
#   RetroAchievements over plain HTTP. Debian's package stays for what it
#   brings with it: the assets RetroArch's menu reads and every library the
#   app's own RetroArch needs. It is started here, in the image, to see that
#   it runs on them and is the version pinned.
# - CPS-2 Recomp's games are never on the image: the Arcade downloads them
#   from their own release when asked. What makes them draw on the console
#   without a desktop comes with the app (/opt/osdos/lib/osdos/libSDL3.so.0,
#   scripts/build-sdl3.sh: SDL 3 with KMS/DRM, which they take through SDL's
#   dynamic API), and their Vulkan driver, Mesa's v3dv, from 00-packages-nr.
#   The library is loaded here, in the image, to see that it loads on its
#   C library and is the version pinned, with KMS/DRM.
# - SF3comp's games, whose releases have no Linux arm64 archive (x86_64's,
#   which they have, the Arcade downloads when asked), come with the app
#   there instead (/opt/osdos/lib/osdos/sf3comp, with its licences in
#   /opt/osdos/share/osdos/sf3comp): built by OSD/OS from its source with no
#   game code (scripts/build-recomp-bsd.sh), each game's program running the
#   player's ROM set on the project's interpreters. Each is started here, in
#   the image, to see that it runs on its libraries.
#
# FinalBurn Neo's licence lets it be shared with its text, which goes with it,
# but never sold, nor used by a project that asks for donations; OSD/OS does
# neither, and no ROMs come with it.

# shellcheck source=/dev/null
. files/engines.env

for file in lib/osdos/fbneo_libretro.so lib/osdos/osdos_lan_libretro.so \
	share/osdos/fbneo/fbneo-arcade.dat share/osdos/fbneo/license.txt \
	lib/osdos/retroarch share/osdos/retroarch/licenses.txt; do
	if [ ! -s "${ROOTFS_DIR}/opt/osdos/${file}" ]; then
		echo "The app's tarball has no ${file}: FinalBurn Neo's cores and RetroArch come with the app" >&2
		exit 1
	fi
done
for file in lib/osdos/tadrecomp_libretro.so share/osdos/tadrecomp/license.txt; do
	if [ ! -s "${ROOTFS_DIR}/opt/osdos/${file}" ]; then
		echo "The app's tarball has no ${file}: TAD reComp's core comes with the app" >&2
		exit 1
	fi
done
for file in lib/osdos/libSDL3.so.0 share/osdos/sdl3/licenses.txt; do
	if [ ! -s "${ROOTFS_DIR}/opt/osdos/${file}" ]; then
		echo "The app's tarball has no ${file}: the SDL 3 CPS-2 Recomp's games draw on the console with comes with the app" >&2
		exit 1
	fi
done

machine=$(on_chroot <<< 'uname -m' | tail -n1)
case "${machine}" in
	aarch64) sf3comp_release=${SF3COMP_LINUX_ARM64_SHA256} ;;
	x86_64) sf3comp_release=${SF3COMP_LINUX_X86_64_SHA256} ;;
	*)
		echo "Which engines the app brings on ${machine} isn't known here" >&2
		exit 1
		;;
esac
if [ -z "${sf3comp_release}" ]; then
	if [ ! -s "${ROOTFS_DIR}/opt/osdos/share/osdos/sf3comp/SOURCE.txt" ]; then
		echo "The app's tarball has no share/osdos/sf3comp/SOURCE.txt: SF3comp's programs come with the app" >&2
		exit 1
	fi
	on_chroot <<'EOF'
set -e
found=
for program in /opt/osdos/lib/osdos/sf3comp/*; do
	[ -f "$program" ] && [ -x "$program" ] || continue
	"$program" --list-features > /dev/null
	found=1
done
[ -n "$found" ] || { echo "The app's tarball has no SF3comp program in lib/osdos/sf3comp" >&2; exit 1; }
EOF
fi

# Debian's version of a package, without its epoch, Debian's own changes and
# repacking: 1.20.0 of 1.20.0+dfsg-2, 0.276 of 0.276+dfsg.1-1.
upstream() {
	on_chroot <<EOF | tail -n1 | sed -e 's/^[0-9]*://' -e 's/[+~-].*$//'
dpkg-query -W -f '\${Version}\n' "$1"
EOF
}
retroarch=$(upstream retroarch)
mame=$(upstream mame)
if [ "${retroarch}" != "${RETROARCH_VERSION}" ] || [ "${mame}" != "${MAME_VERSION}" ]; then
	echo "Debian has RetroArch ${retroarch} and MAME ${mame}; scripts/engines.env pins" \
		"RetroArch ${RETROARCH_VERSION} and MAME ${MAME_VERSION}. Raise engines.env to Debian's" \
		"versions so that every machine plays with them." >&2
	exit 1
fi

# The app's own RetroArch, on the image's libraries: its version as it says
# it ("Version: 1.20.0 (Git ab3b175)").
own=$(on_chroot <<EOF | grep -a '^Version: ' | tail -n1
/opt/osdos/lib/osdos/retroarch --version 2>&1 || true
EOF
)
case "${own}" in
	"Version: ${RETROARCH_VERSION} (Git ${RETROARCH_COMMIT:0:7})"*) ;;
	*)
		echo "The app's own RetroArch does not start in the image as ${RETROARCH_VERSION}" \
			"(${RETROARCH_COMMIT:0:7}): '${own}'" >&2
		on_chroot <<EOF >&2 || true
/opt/osdos/lib/osdos/retroarch --version
EOF
		exit 1
		;;
esac
if [ ! -s "${ROOTFS_DIR}/etc/ssl/certs/ca-certificates.crt" ]; then
	echo "The image has no /etc/ssl/certs/ca-certificates.crt, which the app's own RetroArch checks" \
		"RetroAchievements' certificate against" >&2
	exit 1
fi

# The app's SDL 3 for CPS-2 Recomp's games, opened in the image as their SDL
# opens it (by its path): its version, and its video drivers, KMS/DRM among
# them. And Mesa's Vulkan driver for the Pi's GPU (v3dv), which they draw with.
sdl=$(on_chroot << 'EOF' | grep -a '^sdl ' | tail -n1
python3 -I -c '
import ctypes
sdl = ctypes.CDLL("/opt/osdos/lib/osdos/libSDL3.so.0")
sdl.SDL_GetVersion.restype = ctypes.c_int
sdl.SDL_GetVideoDriver.restype = ctypes.c_char_p
v = sdl.SDL_GetVersion()
drivers = [sdl.SDL_GetVideoDriver(i).decode() for i in range(sdl.SDL_GetNumVideoDrivers())]
print("sdl %d.%d.%d %s" % (v // 1000000, v // 1000 % 1000, v % 1000, " ".join(drivers)))
' 2>&1 || true
EOF
)
case " ${sdl} " in
	" sdl ${RECOMP_SDL_VERSION} "*" kmsdrm "*) ;;
	*)
		echo "The app's own SDL 3 does not load in the image as ${RECOMP_SDL_VERSION} with KMS/DRM: '${sdl}'" >&2
		exit 1
		;;
esac
# On a PC, Mesa's drivers for Intel's GPUs (anv) and AMD's (radv); on an arm64
# one, for Mali's (panvk), Adreno's (turnip) and AMD's.
case "${OSDOS_TARGET:-pi} ${machine}" in
	pi\ *) icds="broadcom" ;;
	*\ aarch64) icds="panfrost freedreno radeon" ;;
	*) icds="intel radeon" ;;
esac
for icd in ${icds}; do
	if ! compgen -G "${ROOTFS_DIR}/usr/share/vulkan/icd.d/${icd}_icd*.json" > /dev/null; then
		echo "The image has no Vulkan driver ${icd}_icd (mesa-vulkan-drivers)," \
			"which CPS-2 Recomp's games draw with" >&2
		exit 1
	fi
done

echo "RetroArch ${retroarch} (the app's own with TLS, ${own#Version: }), MAME ${mame}," \
	"FinalBurn Neo ${FBNEO_COMMIT:0:7}, TAD reComp ${TADRECOMP_COMMIT:0:7} and SDL ${RECOMP_SDL_VERSION} for CPS-2 Recomp's" \
	"games, as engines.env pins them"
