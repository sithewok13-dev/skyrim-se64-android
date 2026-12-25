/* iOS app entry for the SE64 host driver (Added, iOS).
 *
 * The app's executable is only this file: the driver itself is the
 * SE64Driver framework (the generated driver compiled with
 * -Dmain=se64_driver_main, its providers, the DXVK bridges, Bink and FFmpeg
 * for video and xWMA audio), and the converted game is the SkyrimCode
 * framework the driver loads.
 *
 * UIKit wants the main thread: SDL runs the app (SDL_UIKitRunApp), and
 * app_main makes the one full-screen SDL_WINDOW_VULKAN window there (SDL
 * loads MoltenVK for it), hands it to the driver
 * (se_native_sdl_ios_adopt_window) and then keeps pumping SDL events, which
 * also serves the main queue: DXVK's SDL2 WSI makes the CAMetalLayer-backed
 * Vulkan surface there (SDL_Vulkan_CreateSurface, VK_EXT_metal_surface). The
 * driver runs on its own big-stack thread (the host profile's 256 MB; the
 * main thread's stack is fixed at 1 MB on iOS) and drains the SDL event queue
 * itself (se_native_sdl_pump_events).
 *
 * Files: the app's Documents folder (Files > On My iPhone > the app) is the
 * run folder, as the Linux rig's run/: Game-image.bin, Game-input.bin and the
 * output native.bin; Game/ holds the game's Data. An optional se64.env there
 * sets the driver's environment (KEY=VALUE lines, # comments), as Android's
 * se64.env does. stderr goes to se64-driver-log.txt there. */
#define SDL_MAIN_HANDLED 1
#include <SDL.h>
#include <SDL_vulkan.h>
#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int se64_driver_main(int argc, char **argv);
void se_native_sdl_ios_adopt_window(void *window);

static char *driver_argv[5];
static int driver_rc;
static int driver_done;

static void *driver_thread(void *unused)
{
    (void)unused;
    driver_rc = se64_driver_main(4, driver_argv);
    fprintf(stderr, "ios_driver_exit rc=%d\n", driver_rc);
    fflush(stderr);
    __atomic_store_n(&driver_done, 1, __ATOMIC_RELEASE);
    return NULL;
}

/* KEY=VALUE lines; later lines win; values are taken as written. */
static void load_env_file(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char line[4096];
    unsigned n = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *p = line;
        while (*p == ' ' || *p == '\t')
            ++p;
        char *eq = strchr(p, '=');
        if (!*p || *p == '#' || !eq || eq == p)
            continue;
        *eq = 0;
        if (setenv(p, eq + 1, 1) == 0)
            ++n;
    }
    fclose(f);
    fprintf(stderr, "ios_env_file %s: %u settings\n", path, n);
}

static int fail(const char *what)
{
    fprintf(stderr, "ios_driver_stop %s\n", what);
    fflush(stderr);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Skyrim", what, NULL);
    return 1;
}

static int app_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    const char *home = getenv("HOME");
    char docs[2048];
    if (!home || snprintf(docs, sizeof docs, "%s/Documents", home) >= (int)sizeof docs || chdir(docs))
        return fail("The app's Documents folder is not available.");
    if (!freopen("se64-driver-log.txt", "a", stderr))
        fprintf(stdout, "stderr not redirected: %s\n", strerror(errno));
    setvbuf(stderr, NULL, _IOLBF, 0);
    fprintf(stderr, "ios_driver_start documents=%s\n", docs);

    /* Defaults first, se64.env may override them. */
    setenv("SE64_IOS_WINDOW", "1", 0);
    setenv("SE64_NATIVE_VULKAN_WINDOW", "1", 0);
    setenv("SE64_NATIVE_D3D11", "1", 0);
    setenv("SE64_NATIVE_DXGI", "1", 0);
    setenv("SE64_HOST_THREAD_STACK_MB", "256", 0);
    load_env_file("se64.env");

    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");
    SDL_SetHint(SDL_HINT_IDLE_TIMER_DISABLED, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "ios_sdl_init_failed %s\n", SDL_GetError());
        return fail("SDL could not start.");
    }
    SDL_Window *window = SDL_CreateWindow("Skyrim", 0, 0, 0, 0,
        SDL_WINDOW_FULLSCREEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALLOW_HIGHDPI |
        SDL_WINDOW_VULKAN | SDL_WINDOW_SHOWN);
    if (!window) {
        fprintf(stderr, "ios_window_failed %s\n", SDL_GetError());
        return fail("The game window (Vulkan on Metal) could not be made.");
    }
    {
        int w = 0, h = 0, pw = 0, ph = 0;
        SDL_GetWindowSize(window, &w, &h);
        SDL_Vulkan_GetDrawableSize(window, &pw, &ph);
        fprintf(stderr, "ios_window %dx%d points, %dx%d pixels\n", w, h, pw, ph);
    }
    se_native_sdl_ios_adopt_window(window);

    static const char *const need[] = { "Game-image.bin", "Game-input.bin" };
    for (unsigned i = 0; i < 2; ++i)
        if (access(need[i], R_OK)) {
            fprintf(stderr, "ios_missing %s\n", need[i]);
            return fail("Game-image.bin and Game-input.bin are not in the app's folder.");
        }
    driver_argv[0] = (char *)"se64-ios-driver";
    driver_argv[1] = (char *)"Game-image.bin";
    driver_argv[2] = (char *)"Game-input.bin";
    driver_argv[3] = (char *)"native.bin";
    driver_argv[4] = NULL;

    unsigned long mb = 256;
    const char *stack = getenv("SE64_IOS_DRIVER_STACK_MB");
    if (stack) {
        char *end = NULL;
        unsigned long v = strtoul(stack, &end, 10);
        if (end && !*end && v >= 8 && v <= 1024)
            mb = v;
    }
    pthread_attr_t attr;
    pthread_t thread;
    if (pthread_attr_init(&attr) || pthread_attr_setstacksize(&attr, (size_t)mb << 20))
        return fail("The driver thread's stack could not be set.");
    if (pthread_create(&thread, &attr, driver_thread, NULL)) {
        pthread_attr_destroy(&attr);
        return fail("The driver thread could not start.");
    }
    pthread_attr_destroy(&attr);
    fprintf(stderr, "ios_driver_thread stack=%lu MB\n", mb);

    /* UIKit's events and the main queue (DXVK's surface) while the driver
     * runs. The driver takes the SDL events off the queue itself. The wait
     * between pumps runs the main run loop, never a sleep: with the main
     * thread asleep UIKit holds touches back for seconds (the Raze port's
     * lesson). */
    while (!__atomic_load_n(&driver_done, __ATOMIC_ACQUIRE)) {
        SDL_PumpEvents();
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.004, false);
    }
    pthread_join(thread, NULL);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return driver_rc;
}

int main(int argc, char **argv)
{
    return SDL_UIKitRunApp(argc, argv, app_main);
}
