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
 * itself (se_native_sdl_pump_events), without pumping: on iOS only this main
 * thread pumps, so SDL's UIKit and GameController updates stay on it. Game
 * controllers are opened here too, before the driver's input code opens them
 * (which then only adds a reference), and kept until the app ends.
 *
 * Files: the app's Documents folder (Files > On My iPhone > the app) is the
 * run folder, as the Linux rig's run/: Game-image.bin, Game-input.bin and the
 * output native.bin; Game/ holds the game's Data. An optional se64.env there
 * sets the driver's environment (KEY=VALUE lines, # comments), as Android's
 * se64.env does. stderr goes to se64-driver-log.txt there.
 *
 * The game app (SkyrimSE): the player's own game folder goes into Game/
 * there; at start ios_game_setup.c makes the run folder's files from it
 * (Game-image.bin from their SkyrimSE.exe, the DirectX redist images from
 * its CABs, source-file.bin) or says in an alert what is missing. The
 * converted game is the app's SkyrimCode framework (SE64_BODY_BUNDLE). */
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

#include "ios_game_setup.h"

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

/* Game controllers: SDL's iOS joystick open (GCController handlers, haptics)
 * runs on the main thread. The driver's DInput/XInput code opens the same
 * devices on its thread later; SDL then only counts another reference. The
 * handles here are kept, detached ones too, until SDL_Quit, so the driver
 * thread never drops the last reference (which would run the device close
 * there). More than HELD devices in one run: the rest are left to the driver. */
#define HELD 16
static void open_controllers(void)
{
    static SDL_GameController *held[HELD];
    static SDL_JoystickID ids[HELD];
    static unsigned n;
    static int told;
    int count = SDL_NumJoysticks();
    for (int i = 0; i < count; ++i) {
        if (!SDL_IsGameController(i))
            continue;
        SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        int known = 0;
        for (unsigned k = 0; k < n; ++k)
            known |= ids[k] == id;
        if (known || id < 0)
            continue;
        if (n == HELD) {
            if (!told)
                fprintf(stderr, "ios_controller_limit %u: later controllers are opened by the driver thread\n", HELD);
            told = 1;
            return;
        }
        SDL_GameController *g = SDL_GameControllerOpen(i);
        if (!g)
            continue;
        held[n] = g;
        ids[n++] = id;
        const char *name = SDL_GameControllerName(g);
        fprintf(stderr, "ios_controller_open id=%d %s\n", (int)id, name ? name : "(no name)");
    }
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

    /* The run folder from the player's own files (first start), or an alert
     * saying what is missing and where it goes. */
    {
        static char msg[8192];
        int ready = se64_ios_game_setup(msg, sizeof msg);
        fflush(stderr);
        if (ready != 0) {
            SDL_Init(SDL_INIT_VIDEO);
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Skyrim: game files needed", msg, NULL);
            SDL_Quit();
            return 1;
        }
    }

    /* The converted game: the app's SkyrimCode framework. */
    {
        char fw[2048] = "", body[2304];
        CFURLRef url = CFBundleCopyPrivateFrameworksURL(CFBundleGetMainBundle());
        if (url) {
            CFURLGetFileSystemRepresentation(url, true, (UInt8 *)fw, sizeof fw);
            CFRelease(url);
        }
        snprintf(body, sizeof body, "%s/SkyrimCode.framework/SkyrimCode", fw);
        if (!fw[0] || access(body, R_OK)) {
            fprintf(stderr, "ios_body_missing %s\n", body);
            return fail("The app is incomplete: its SkyrimCode framework is missing.");
        }
        setenv("SE64_BODY_BUNDLE", body, 0);
    }

    /* The driver profile of the Android launcher (se64_main.c) and the
     * Linux rig (run.sh): only the bundle runs game code (no JIT, no
     * NT tier on iOS). */
    {
        static const char *const profile[][2] = {
            {"SE64_BODY_BUNDLE_STRICT", "1"}, {"SE64_JIT_LIB", "/nonexistent"}, {"SE64_NT_LIB", "/nonexistent"},
            {"SE64_FRAME_PNG_EVERY", "0"}, {"SE64_DRIVER_FAST", "1"}, {"SE64_QUIET_D3D11", "1"},
            {"SE64_TURN_QUANTUM", "262144"}, {"SE64_CHILD_DISPATCH", "1"}, {"SE64_MAIN_CONTINUE", "1"},
            {"SE64_MAIN_FULL_STACK", "1"}, {"SE64_D3D11_SINGLE_VIEWPORT", "1"}, {"SE64_D3D11_SINGLE_VIEWPORT_PROBE", "1"},
            {"SE64_CHILD_MS", "1000"}, {"SE64_MAIN_STEPS", "1000000000000000"}, {"SE64_MAIN_CALL_LIMIT", "2048"},
            {"SE64_CHILD_STEPS", "1000000000000000"}, {"SE64_CHILD_CALL_LIMIT", "2048"}, {"SE64_BODY_DIAGNOSTIC", "1"},
            {"SE64_DISPATCH_TRACE", "1"}, {"SE64_HEAP_ARENA", "1"}, {"SE64_HOST_POINTER_OUTSIDE", "1"},
            {"SE64_BODY_FAST", "1"}, {"SE64_PREFS_PROFILE", "default"}, {"SE64_REVERB_PROFILE", "approximate"},
        };
        for (unsigned i = 0; i < sizeof profile / sizeof profile[0]; ++i)
            setenv(profile[i][0], profile[i][1], 0);
        char path[2304];
        snprintf(path, sizeof path, "%s/redist-d3dx9_42.image", docs);
        setenv("SE64_REDIST_D3DX9_42_IMAGE", path, 0);
        snprintf(path, sizeof path, "%s/redist-x3daudio1_7.image", docs);
        setenv("SE64_REDIST_X3DAUDIO1_7_IMAGE", path, 0);
    }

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
     * runs. The driver takes the SDL events off the queue itself, never
     * pumping. The wait between pumps runs the main run loop, never a sleep:
     * with the main thread asleep UIKit holds touches back for seconds (the
     * Raze port's lesson). */
    open_controllers();
    while (!__atomic_load_n(&driver_done, __ATOMIC_ACQUIRE)) {
        SDL_PumpEvents();
        open_controllers();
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
