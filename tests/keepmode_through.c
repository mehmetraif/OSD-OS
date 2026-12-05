/* A stand-in for OSD/OS's SDL 3 (scripts/build-sdl3.sh), for keepmode_test's
 * second build (keepmode_through_test): a library that needs libdrm.so.2
 * (keepmode_fake_drm.c) and asks it for connectors and CRTCs itself, as
 * SDL's KMS/DRM driver does. The test opens it with dlopen()'s RTLD_LOCAL,
 * as a recomp engine's game opens that SDL through SDL's dynamic API, so its
 * libdrm is none of the program's own libraries. */
#include <xf86drmMode.h>

drmModeConnectorPtr throughGetConnector(int fd, uint32_t id) {
    return drmModeGetConnector(fd, id);
}

drmModeConnectorPtr throughGetConnectorCurrent(int fd, uint32_t id) {
    return drmModeGetConnectorCurrent(fd, id);
}

void throughFreeConnector(drmModeConnectorPtr connector) {
    drmModeFreeConnector(connector);
}

drmModeCrtcPtr throughGetCrtc(int fd, uint32_t id) {
    return drmModeGetCrtc(fd, id);
}

void throughFreeCrtc(drmModeCrtcPtr crtc) {
    drmModeFreeCrtc(crtc);
}
