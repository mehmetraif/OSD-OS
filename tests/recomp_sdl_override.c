/* A program with SDL 3 linked into it, as each of CPS-2 Recomp's games has
 * (tests/recomp_sdl_override_test.sh builds it against a static SDL and
 * starts it with SDL3_DYNAMIC_API): the SDL it was built with, the one that
 * answers its calls, that one's video drivers, SDL started and a window made
 * on the driver SDL_VIDEO_DRIVER names, and the SDL libraries in its memory. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    printf("built with: %d.%d.%d\n", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_MICRO_VERSION);
    const int version = SDL_GetVersion();
    printf("version: %d.%d.%d\n", SDL_VERSIONNUM_MAJOR(version), SDL_VERSIONNUM_MINOR(version),
           SDL_VERSIONNUM_MICRO(version));
    printf("revision: %s\n", SDL_GetRevision());
    printf("video:");
    for (int i = 0; i < SDL_GetNumVideoDrivers(); i++) {
        printf(" %s", SDL_GetVideoDriver(i));
    }
    printf("\n");
    if (SDL_Init(SDL_INIT_VIDEO)) {
        printf("started: %s\n", SDL_GetCurrentVideoDriver());
        SDL_Window *window = SDL_CreateWindow("recomp_sdl_override", 320, 224, 0);
        printf("window: %s\n", window ? "made" : SDL_GetError());
        if (window) {
            SDL_DestroyWindow(window);
        }
        SDL_Quit();
    } else {
        printf("not started: %s\n", SDL_GetError());
    }
    /* The SDL libraries the process has opened (none for its own SDL). */
    FILE *maps = fopen("/proc/self/maps", "r");
    if (maps) {
        char line[4096];
        char last[4096] = "";
        while (fgets(line, sizeof line, maps)) {
            const char *path = strchr(line, '/');
            if (path && strstr(path, "libSDL3") && strcmp(path, last) != 0) {
                snprintf(last, sizeof last, "%s", path);
                printf("loaded: %s", path);
            }
        }
        fclose(maps);
    }
    return 0;
}
