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
 * also serves the main queue. UIKit views are only made on this thread: the
 * window's Metal view (a CAMetalLayer) is made here at start-up, before the
 * driver starts, and DXVK's SDL2 WSI makes the Vulkan surface on the main
 * queue (SDL_Vulkan_CreateSurface, VK_EXT_metal_surface; dispatch_sync from
 * the driver thread, dxvk-se64-ios-wsi.patch), which this loop serves. The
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
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <os/proc.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../touch/SkyrimTouch.h"
#include "../touch/SkyrimTouchView.h"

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

/* ---- Memory figures for the phone (Added, iOS) ----
 * Log lines only, no change to the game: what iOS gives this app (page size,
 * RAM, the memory limit left, the address space at the NT tier's fixed
 * provider bands and how high the app can map), then every 30 s the
 * footprint (what iOS's memory limit counts) with its peak, and a line when
 * iOS reports memory pressure. See skyrim-ios-MEMPLAN.md. */
static uint64_t mem_peak;

static void mem_now(uint64_t *footprint, uint64_t *left)
{
    task_vm_info_data_t vi;
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    *footprint = 0;
    *left = (uint64_t)os_proc_available_memory();
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vi, &n) == KERN_SUCCESS)
        *footprint = vi.phys_footprint;
    if (*footprint > mem_peak)
        mem_peak = *footprint;
}

static void mem_line(const char *why)
{
    uint64_t fp, left;
    mem_now(&fp, &left);
    fprintf(stderr, "ios_mem %s footprint=%llu MB peak=%llu MB left=%llu MB limit~%llu MB\n", why,
        (unsigned long long)(fp >> 20), (unsigned long long)(mem_peak >> 20),
        (unsigned long long)(left >> 20), (unsigned long long)((fp + left) >> 20));
}

/* 0 when [base, base+len) could be held at exactly that address (then let go). */
static kern_return_t va_try(uint64_t base, uint64_t len)
{
    vm_address_t a = (vm_address_t)base;
    kern_return_t kr = vm_allocate(mach_task_self(), &a, (vm_size_t)len, VM_FLAGS_FIXED);
    if (kr == KERN_SUCCESS)
        vm_deallocate(mach_task_self(), a, (vm_size_t)len);
    return kr;
}

static void mem_start_report(void)
{
    uint64_t ram = 0;
    size_t sz = sizeof ram;
    sysctlbyname("hw.memsize", &ram, &sz, NULL, 0);
    fprintf(stderr, "ios_mem page=%lu ram=%llu MB\n", (unsigned long)vm_page_size,
        (unsigned long long)(ram >> 20));
    mem_line("start");
    /* The NT tier's fixed provider bands (engine/nt_driver64.h): NT also needs
     * the identity aperture and 4 KiB pages, so this only says whether the
     * band addresses themselves are free here. */
    static const uint64_t bands[5][2] = {
        { 0x7e30000000ULL, 0x10000 }, { 0x7e40000000ULL, 0x10000 }, { 0x7e60000000ULL, 0x10000 },
        { 0x7e80000000ULL, 0x10000 }, { 0x7f40000000ULL, 0x20000 } };
    for (unsigned i = 0; i < 5; ++i) {
        kern_return_t kr = va_try(bands[i][0], bands[i][1]);
        fprintf(stderr, "ios_va nt_band 0x%llx: %s (kr=%d)\n", (unsigned long long)bands[i][0],
            kr == KERN_SUCCESS ? "free" : "not available", kr);
    }
    /* How high one 16 KiB page can be held, in 256 MB steps from 0x7000000000
     * (the memory probe measured in 4 GB steps: 508 GB held, 512 GB not). */
    uint64_t top = 0;
    unsigned refused = 0;
    for (uint64_t a = 0x7000000000ULL; a < 0x8000000000ULL; a += 0x10000000ULL) {
        if (va_try(a, vm_page_size) == KERN_SUCCESS)
            top = a;
        else
            ++refused;
    }
    fprintf(stderr, "ios_va highest_page_held=0x%llx refused=%u of 256 (256 MB steps from 0x7000000000)\n",
        (unsigned long long)top, refused);
}

static void mem_pressure_watch(void)
{
    dispatch_source_t src = dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, 0,
        DISPATCH_MEMORYPRESSURE_WARN | DISPATCH_MEMORYPRESSURE_CRITICAL, dispatch_get_main_queue());
    if (!src)
        return;
    dispatch_source_set_event_handler(src, ^{
        unsigned long level = dispatch_source_get_data(src);
        mem_line(level & DISPATCH_MEMORYPRESSURE_CRITICAL ? "pressure=critical" :
                 level & DISPATCH_MEMORYPRESSURE_WARN ? "pressure=warn" : "pressure=normal");
    });
    dispatch_resume(src); /* kept for the app's life */
}

/* A first dxvk.conf in the app's folder when there is none (an existing one,
 * the player's own, is never touched; DXVK reads ./dxvk.conf). */
static void dxvk_conf_default(void)
{
    struct stat st;
    if (getenv("DXVK_CONFIG_FILE") || !lstat("dxvk.conf", &st) || errno != ENOENT)
        return;
    FILE *f = fopen("dxvk.conf", "wx");
    if (!f)
        return;
    fputs("# Written once by the app; edit or delete it (a new one is written only when none is here).\n"
          "dxvk.enableStateCache = True\n"
          "dxvk.numCompilerThreads = 3\n"
          "dxgi.maxFrameRate = 60\n"
          "dxgi.maxFrameLatency = 2\n"
          "d3d11.samplerAnisotropy = 8\n", f);
    fclose(f);
    fprintf(stderr, "ios_dxvk_conf written\n");
}

/* The app going away and coming back (SDL_APP_WILLENTERBACKGROUND, sent as
 * UIKit says the app resigns active, and SDL_APP_DIDENTERFOREGROUND). iOS
 * refuses GPU work from an app in the background: Metal fails it, MoltenVK
 * reports the device lost and DXVK can't go on. So the game stops drawing
 * first: this watch runs on the main thread inside UIKit's own call (SDL
 * calls event watches as the event is pushed), lets every touch and held
 * key go (the pad goes neutral), then closes the D3D11 bridge's gate
 * (se_d3d11_ios_background64 in libse64_d3d11_guest_bridge: the game's next
 * D3D11 call, its next Present at the latest, waits there) and waits, up to
 * 1.5 s for the calls inside to finish and 1.5 s for the GPU to go idle.
 * Coming back opens the gate. The events still reach the queue, so the
 * driver's input code sees them as before (it drops the input focus). */
typedef int (*IosBackgroundFn)(int on, unsigned wait_ms);
static IosBackgroundFn ios_background;
static int app_away;

static int app_events(void *unused, SDL_Event *e)
{
    (void)unused;
    if (e->type == SDL_APP_WILLENTERBACKGROUND) {
        if (__atomic_exchange_n(&app_away, 1, __ATOMIC_ACQ_REL))
            return 1;
        fprintf(stderr, "ios_app away: touches let go, the game's drawing pauses\n");
        SkyrimTouchView_Release();
        if (ios_background) {
            int rc = ios_background(1, 1500);
            fprintf(stderr, "ios_app away: pause rc=%d\n", rc);
        } else
            fprintf(stderr, "ios_app away: no pause in the D3D11 bridge (an older bridge): the game keeps drawing\n");
        mem_line("away");
    } else if (e->type == SDL_APP_DIDENTERFOREGROUND) {
        if (!__atomic_exchange_n(&app_away, 0, __ATOMIC_ACQ_REL))
            return 1;
        if (ios_background)
            ios_background(0, 0);
        fprintf(stderr, "ios_app back: the game draws again\n");
    }
    return 1;
}

/* The window's Metal view (its CAMetalLayer), made here on the main thread
 * at start-up, before the driver thread exists, and before the touch overlay
 * goes over it. SDL makes that view when a Vulkan surface is made for the
 * window (SDL_Vulkan_CreateSurface: UIKit_Metal_CreateView, a UIView), so a
 * throwaway instance and surface make it now; the view stays the window's
 * (SDL keeps it until the window goes). Not SDL_Metal_CreateView: on a
 * Vulkan window it drops SDL_WINDOW_VULKAN and unloads MoltenVK, and the
 * game's surface could then not be made. The game's own surface comes later,
 * also on the main queue (DXVK's WSI dispatches it here); SDL gives it a view
 * of its own and the overlay follows whichever view is the window's.
 * Vulkan's few structures are declared here (the app has SDL's headers,
 * not Vulkan's). Anything failing is logged and the start goes on. */
typedef struct {
    int32_t sType; const void *pNext; const char *pApplicationName; uint32_t applicationVersion;
    const char *pEngineName; uint32_t engineVersion; uint32_t apiVersion;
} IosVkApplicationInfo;
typedef struct {
    int32_t sType; const void *pNext; uint32_t flags; const IosVkApplicationInfo *pApplicationInfo;
    uint32_t enabledLayerCount; const char *const *ppEnabledLayerNames;
    uint32_t enabledExtensionCount; const char *const *ppEnabledExtensionNames;
} IosVkInstanceCreateInfo;
typedef void (*IosVkVoidFunction)(void);
typedef IosVkVoidFunction (*IosVkGetInstanceProcAddr)(VkInstance, const char *);
typedef int32_t (*IosVkCreateInstance)(const IosVkInstanceCreateInfo *, const void *, VkInstance *);
typedef void (*IosVkDestroyInstance)(VkInstance, const void *);
typedef void (*IosVkDestroySurfaceKHR)(VkInstance, VkSurfaceKHR, const void *);

static void metal_view_now(SDL_Window *window)
{
    IosVkGetInstanceProcAddr gipa = (IosVkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    IosVkCreateInstance create = gipa ? (IosVkCreateInstance)gipa(NULL, "vkCreateInstance") : NULL;
    unsigned n = 0;
    const char *ext[8];
    if (!create || !SDL_Vulkan_GetInstanceExtensions(window, &n, NULL) || n > 8 || !SDL_Vulkan_GetInstanceExtensions(window, &n, ext)) {
        fprintf(stderr, "ios_metal_view not made at start-up (no Vulkan entry or extensions: %s)\n", SDL_GetError());
        return;
    }
    IosVkApplicationInfo app = { 0, NULL, "SkyrimSE start-up view", 1, "se64", 1, (1u << 22) | (1u << 12) };
    IosVkInstanceCreateInfo ci = { 1, NULL, 0, &app, 0, NULL, n, ext };
    VkInstance inst = NULL;
    int32_t rc = create(&ci, NULL, &inst);
    if (rc != 0 || !inst) {
        fprintf(stderr, "ios_metal_view not made at start-up (vkCreateInstance %d)\n", (int)rc);
        return;
    }
    VkSurfaceKHR surface = 0;
    int ok = SDL_Vulkan_CreateSurface(window, inst, &surface) == SDL_TRUE;
    fprintf(stderr, "ios_metal_view %s\n", ok ? "made on the main thread at start-up" : SDL_GetError());
    IosVkDestroySurfaceKHR destroy_surface = (IosVkDestroySurfaceKHR)gipa(inst, "vkDestroySurfaceKHR");
    if (ok && destroy_surface)
        destroy_surface(inst, surface, NULL);
    IosVkDestroyInstance destroy = (IosVkDestroyInstance)gipa(inst, "vkDestroyInstance");
    if (destroy)
        destroy(inst, NULL);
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
    /* stderr into the log. Not freopen: it closes stderr even when the open
     * fails, and every later line would then go to a closed stream. The log
     * is opened first and put on fd 2 only when it opened; otherwise stderr
     * stays as it was (the device console). */
    {
        int fd = open("se64-driver-log.txt", O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd < 0)
            fprintf(stdout, "stderr not redirected: %s\n", strerror(errno));
        else {
            if (fd != STDERR_FILENO) {
                if (dup2(fd, STDERR_FILENO) < 0)
                    fprintf(stdout, "stderr not redirected: %s\n", strerror(errno));
                close(fd);
            }
        }
    }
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
    /* MoltenVK: let Metal compile pipelines on all cores (iOS 16.4+). */
    setenv("MVK_CONFIG_SHOULD_MAXIMIZE_CONCURRENT_COMPILATION", "1", 0);
    load_env_file("se64.env");
    mem_start_report();
    mem_pressure_watch();
    dxvk_conf_default();
    /* Added (iOS): the touch controls' virtual pad (ios/touch/). Before the
     * driver thread: it points the driver's XInput bridge at the pad's file. */
    int touch_on = SkyrimTouchView_Prepare();
    {
        /* The FPS readout counts the driver's Presents (engine/perfstats64.h). */
        void (**hook)(void) = (void (**)(void))dlsym(RTLD_DEFAULT, "se64_ios_present_hook");
        if (hook)
            *hook = SkyrimTouch_NotePresent;
        fprintf(stderr, "ios_touch present hook %s\n", hook ? "set" : "not found (FPS readout shows --)");
    }

    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");
    SDL_SetHint(SDL_HINT_IDLE_TIMER_DISABLED, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "ios_sdl_init_failed %s\n", SDL_GetError());
        return fail("SDL could not start.");
    }
    ios_background = (IosBackgroundFn)dlsym(RTLD_DEFAULT, "se_d3d11_ios_background64");
    fprintf(stderr, "ios_background pause %s\n", ios_background ? "found in the D3D11 bridge" : "not found (an older bridge)");
    SDL_AddEventWatch(app_events, NULL);
    SDL_Window *window = SDL_CreateWindow("Skyrim", 0, 0, 0, 0,
        SDL_WINDOW_FULLSCREEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALLOW_HIGHDPI |
        SDL_WINDOW_VULKAN | SDL_WINDOW_SHOWN);
    if (!window) {
        fprintf(stderr, "ios_window_failed %s\n", SDL_GetError());
        return fail("The game window (Vulkan on Metal) could not be made.");
    }
    metal_view_now(window);
    {
        int w = 0, h = 0, pw = 0, ph = 0;
        SDL_GetWindowSize(window, &w, &h);
        SDL_Vulkan_GetDrawableSize(window, &pw, &ph);
        fprintf(stderr, "ios_window %dx%d points, %dx%d pixels\n", w, h, pw, ph);
    }
    se_native_sdl_ios_adopt_window(window);
    if (touch_on)
        SkyrimTouchView_Attach(window);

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
    CFAbsoluteTime next_mem = CFAbsoluteTimeGetCurrent() + 30.0;
    while (!__atomic_load_n(&driver_done, __ATOMIC_ACQUIRE)) {
        SDL_PumpEvents();
        open_controllers();
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.004, false);
        if (CFAbsoluteTimeGetCurrent() >= next_mem) {
            mem_line("play");
            next_mem = CFAbsoluteTimeGetCurrent() + 30.0;
        }
    }
    mem_line("exit");
    pthread_join(thread, NULL);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return driver_rc;
}

int main(int argc, char **argv)
{
    return SDL_UIKitRunApp(argc, argv, app_main);
}
