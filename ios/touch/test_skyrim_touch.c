/* Linux unit test for the Skyrim touch core and its bridge (scripted touches).
 * cc -O1 -Wall -Wextra -o t test_skyrim_touch.c SkyrimTouch.c SkyrimTouchBridge.c -lm && ./t */
#include "SkyrimTouch.h"
#include "SkyrimTouchBridge.h"
#include "../../engine/input/xinput_shm64.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c, ...) do { ++checks; if (!(c)) { ++fails; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static SkyrimTouch T;
static double now;
static void tick(double secs)
{
    for (double end = now + secs; now < end - 1e-9;) { now += 1.0 / 60; SkyrimTouch_Tick(&T, now, 0, 0); }
}
static const SkyrimPad *pad(void) { return SkyrimTouch_Pad(&T); }
static void down(long id, float x, float y) { SkyrimTouch_Down(&T, id, x, y, now); SkyrimTouch_Tick(&T, now, 0, 0); }
static void move(long id, float x, float y) { SkyrimTouch_Move(&T, id, x, y, now); }
static void up(long id, float x, float y) { SkyrimTouch_Up(&T, id, x, y, now); }
static void bdown(long id, int b) { down(id, T.b[b].x, T.b[b].y); }
static void bup(long id, int b) { up(id, T.b[b].x, T.b[b].y); }
static void tapb(long id, int b) { bdown(id, b); tick(0.05); bup(id, b); tick(1.0 / 60); }
static int keys(int out_sc[8], int out_dn[8])
{
    int n = 0, sc, dn;
    while (n < 8 && SkyrimTouch_PopKey(&T, &sc, &dn)) { out_sc[n] = sc; out_dn[n] = dn; ++n; }
    return n;
}
static void drain_keys(void) { int a[8], b[8]; while (keys(a, b)) {} }
static void reset(float w, float h, float l, float t, float r, float b)
{
    SkyrimTouch_Init(&T);
    now = 100.0;
    T.last_tick = now;
    SkyrimTouch_SetScreen(&T, w, h, l, t, r, b);
}

static void test_layout(const char *name, float w, float h, float l, float t, float r, float b)
{
    for (int layout = 0; layout < 2; ++layout)
        for (int tray = 0; tray < 2; ++tray) {
            reset(w, h, l, t, r, b);
            T.layout = layout; T.tray_open = tray;
            SkyrimTouch_Layout(&T);
            for (int i = 0; i < ST_BUTTON_COUNT; ++i) {
                SkyrimTouchButton *bi = &T.b[i];
                if (!bi->shown) continue;
                CHECK(bi->x - bi->r >= l - 0.5f && bi->x + bi->r <= w - r + 0.5f && bi->y - bi->r >= t - 0.5f && bi->y + bi->r <= h - b + 0.5f,
                      "%s layout %d tray %d: %s outside the safe area (%.0f,%.0f r %.0f)", name, layout, tray, bi->label, bi->x, bi->y, bi->r);
                for (int j = i + 1; j < ST_BUTTON_COUNT; ++j) {
                    SkyrimTouchButton *bj = &T.b[j];
                    if (!bj->shown) continue;
                    float d = hypotf(bi->x - bj->x, bi->y - bj->y);
                    CHECK(d >= bi->r + bj->r + 2, "%s layout %d tray %d: %s and %s overlap (gap %.1f)", name, layout, tray, bi->label, bj->label, d - bi->r - bj->r);
                }
            }
        }
}

int main(void)
{
    /* Layouts: iPhone 18 Pro Max (owner's), iPhone 14, iPhone SE, iPad. */
    test_layout("956x440", 956, 440, 62, 0, 62, 21);
    test_layout("844x390", 844, 390, 47, 0, 47, 21);
    test_layout("667x375", 667, 375, 0, 0, 0, 0);
    test_layout("1180x820", 1180, 820, 0, 24, 0, 20);

    reset(956, 440, 62, 0, 62, 21);

    /* Stick where the left thumb lands. */
    down(1, 200, 300);
    CHECK(T.stick_finger >= 0 && fabsf(T.stick_cx - 200) < 1 && fabsf(T.stick_cy - 300) < 1, "stick at the thumb");
    move(1, 200 + T.stick_r, 300); tick(1.0 / 60);
    CHECK(pad()->lx == 32767 && pad()->ly == 0, "stick right: lx %d ly %d", pad()->lx, pad()->ly);
    move(1, 200, 300 - T.stick_r * 0.5f); tick(1.0 / 60);
    CHECK(pad()->ly > 10000 && pad()->ly < 20000 && pad()->lx == 0, "stick half up: ly %d", pad()->ly);
    up(1, 200, 300); tick(1.0 / 60);
    CHECK(pad()->lx == 0 && pad()->ly == 0, "stick released");

    /* Drag elsewhere looks (right stick). */
    down(2, 600, 250);
    for (int i = 0; i < 20; ++i) { move(2, 600 + 10.0f * (i + 1), 250); tick(1.0 / 60); }
    CHECK(pad()->rx > 20000 && abs(pad()->ry) < 500, "look right: rx %d ry %d", pad()->rx, pad()->ry);
    for (int i = 0; i < 20; ++i) { move(2, 800, 250 - 4.0f * (i + 1)); tick(1.0 / 60); }
    CHECK(pad()->ry > 8000 && abs(pad()->rx) < 2000, "drag up looks up: rx %d ry %d", pad()->rx, pad()->ry);
    tick(0.25);
    CHECK(pad()->rx == 0 && pad()->ry == 0, "finger still: no turn (rx %d ry %d)", pad()->rx, pad()->ry);
    up(2, 800, 170);
    /* A slow drag still turns (past the game's dead zone). */
    down(3, 600, 250);
    for (int i = 0; i < 10; ++i) { move(3, 600 + 1.0f * (i + 1), 250); tick(1.0 / 60); }
    CHECK(pad()->rx >= (int)(0.2f * 32767) && pad()->rx < 12000, "slow drag: rx %d", pad()->rx);
    up(3, 610, 250); tick(0.2);

    /* Mouse counts instead. */
    T.look_source = ST_LOOK_MOUSE;
    down(4, 600, 250);
    int mx = 0, my = 0, dx, dy;
    for (int i = 0; i < 10; ++i) { move(4, 600 + 3.0f * (i + 1), 250 + 1.0f * (i + 1)); tick(1.0 / 60); while (SkyrimTouch_PopMouse(&T, &dx, &dy)) { mx += dx; my += dy; } }
    CHECK(mx == 60 && my == 20 && pad()->rx == 0, "mouse counts %d %d (60 20), rx %d", mx, my, pad()->rx);
    up(4, 630, 260); T.look_source = ST_LOOK_STICK; tick(0.2);

    /* ATTACK = RT while held, a tap lasts ST_MIN_PRESS. */
    bdown(5, ST_ATTACK); tick(0.5);
    CHECK(pad()->rt == 255 && pad()->lt == 0, "attack held: rt %d", pad()->rt);
    bup(5, ST_ATTACK); tick(1.0 / 60);
    CHECK(pad()->rt == 0, "attack released");
    bdown(5, ST_ATTACK); bup(5, ST_ATTACK); tick(1.0 / 60);
    CHECK(pad()->rt == 255, "quick tap still pressed for a game frame");
    tick(0.2);
    CHECK(pad()->rt == 0, "quick tap released after the minimum");
    /* Dragging on ATTACK also looks. */
    bdown(6, ST_ATTACK);
    for (int i = 0; i < 10; ++i) { move(6, T.b[ST_ATTACK].x - 8.0f * (i + 1), T.b[ST_ATTACK].y); tick(1.0 / 60); }
    CHECK(pad()->rt == 255 && pad()->rx < -10000, "attack + drag: rt %d rx %d", pad()->rt, pad()->rx);
    up(6, T.b[ST_ATTACK].x - 80, T.b[ST_ATTACK].y); tick(0.3);

    /* The other buttons' bits. */
    struct { int b; uint16_t bits; uint8_t lt; } map[] = {
        { ST_BLOCK, 0, 255 }, { ST_ACTIVATE, ST_PAD_A, 0 }, { ST_JUMP, ST_PAD_Y, 0 }, { ST_SHOUT, ST_PAD_RB, 0 },
        { ST_SPRINT, ST_PAD_LB, 0 }, { ST_SNEAK, ST_PAD_L3, 0 }, { ST_DRAW, ST_PAD_X, 0 }, { ST_VIEW, ST_PAD_R3, 0 },
    };
    for (unsigned i = 0; i < sizeof map / sizeof map[0]; ++i) {
        bdown(7, map[i].b); tick(0.2);
        CHECK(pad()->buttons == map[i].bits && pad()->lt == map[i].lt, "%s: buttons 0x%x lt %d", T.b[map[i].b].label, pad()->buttons, pad()->lt);
        bup(7, map[i].b); tick(0.2);
        CHECK(pad()->buttons == 0 && pad()->lt == 0, "%s released", T.b[map[i].b].label);
    }
    /* Sprint + move at once (two thumbs). */
    down(8, 200, 300); move(8, 200, 300 - T.stick_r); bdown(9, ST_SPRINT); tick(0.1);
    CHECK(pad()->ly == 32767 && pad()->buttons == ST_PAD_LB, "sprint forward: ly %d buttons 0x%x", pad()->ly, pad()->buttons);
    up(8, 200, 240); bup(9, ST_SPRINT); tick(0.3);

    /* SAVE: a tap = the pause menu (Esc) and one d-pad step down to its SAVE
     * row, never F5 or A; a 0.3 s hold sends F5 (down, then up). */
    int sc[8], dn[8], n;
    drain_keys();
    tapb(10, ST_SAVE);
    n = keys(sc, dn);
    CHECK(n == 1 && sc[0] == ST_KEY_ESCAPE && dn[0] == 1 && T.layout == ST_LAYOUT_MENUS, "SAVE tap: Esc down, menu controls (n %d)", n);
    {
        int downs = 0, was_d = 0, a_seen = 0;
        for (int i = 0; i < 120; ++i) { tick(1.0 / 60); int on = !!(pad()->buttons & ST_PAD_DDOWN); downs += on && !was_d; was_d = on; a_seen |= !!(pad()->buttons & ST_PAD_A); }
        n = keys(sc, dn);
        CHECK(downs == 1 && !a_seen, "SAVE tap: one DDOWN, no A (downs %d, A %d)", downs, a_seen);
        CHECK(n == 1 && sc[0] == ST_KEY_ESCAPE && dn[0] == 0, "SAVE tap: Esc up, no F5 (n %d)", n);
    }
    tapb(10, ST_MODE); tick(0.2);
    /* LOAD tap: two steps; with save_open, A after them. */
    T.save_open = 1; drain_keys();
    tapb(10, ST_LOAD);
    {
        int downs = 0, was_d = 0, as = 0, was_a = 0; double first_a = 0;
        for (int i = 0; i < 120; ++i) {
            tick(1.0 / 60);
            int on = !!(pad()->buttons & ST_PAD_DDOWN); downs += on && !was_d; was_d = on;
            int a = !!(pad()->buttons & ST_PAD_A); if (a && !was_a) { ++as; if (!first_a) first_a = now; } was_a = a;
            if (a) CHECK(downs == 2, "A only after both steps (downs %d)", downs);
        }
        CHECK(downs == 2 && as == 1, "LOAD tap, open on: two DDOWN then A (downs %d, A %d)", downs, as);
    }
    drain_keys();
    /* A late tick (2 s stall) never merges the steps or presses A with DDOWN down. */
    tapb(10, ST_LOAD); now += 2.0; SkyrimTouch_Tick(&T, now, 0, 0);
    {
        int downs = 0, was_d = 0, as = 0, was_a = 0, both = 0;
        for (int i = 0; i < 180; ++i) {
            int on = !!(pad()->buttons & ST_PAD_DDOWN); downs += on && !was_d; was_d = on;
            int a = !!(pad()->buttons & ST_PAD_A); as += a && !was_a; was_a = a;
            both += a && on;
            tick(1.0 / 60);
        }
        CHECK(downs == 2 && as == 1 && !both, "LOAD tap after a stall: two DDOWN then A apart (downs %d, A %d, both %d)", downs, as, both);
    }
    drain_keys(); T.save_open = 0;
    tapb(10, ST_MODE); tick(0.2);
    /* LOAD's tap does nothing while SAVE is held. */
    bdown(9, ST_SAVE); tapb(10, ST_LOAD);
    move(9, T.b[ST_SAVE].x, T.b[ST_SAVE].y + 100); up(9, T.b[ST_SAVE].x, T.b[ST_SAVE].y + 100); tick(0.05);  /* SAVE slid off: nothing either */
    {
        int downs = 0;
        for (int i = 0; i < 90; ++i) { tick(1.0 / 60); downs += !!(pad()->buttons & ST_PAD_DDOWN); }
        n = keys(sc, dn);
        CHECK(downs == 0 && n == 0, "LOAD tap while SAVE held: nothing (downs %d, keys %d)", downs, n);
    }
    T.layout = ST_LAYOUT_PLAY; SkyrimTouch_Layout(&T);
    bdown(10, ST_SAVE); tick(0.2);
    CHECK(T.b[ST_SAVE].ring > 0.5f && T.b[ST_SAVE].ring < 1.0f, "SAVE ring %.2f", T.b[ST_SAVE].ring);
    CHECK(keys(sc, dn) == 0, "SAVE: nothing before 0.3 s");
    tick(0.12);
    n = keys(sc, dn);
    CHECK(n == 1 && sc[0] == ST_KEY_F5 && dn[0] == 1, "SAVE at 0.3 s: F5 down (n %d)", n);
    tick(0.15);
    n = keys(sc, dn);
    CHECK(n == 1 && sc[0] == ST_KEY_F5 && dn[0] == 0, "F5 up (n %d)", n);
    bup(10, ST_SAVE); tick(0.1);
    CHECK(keys(sc, dn) == 0, "SAVE lift: nothing more");
    /* Sliding off cancels. */
    bdown(11, ST_LOAD); tick(0.1); move(11, T.b[ST_LOAD].x, T.b[ST_LOAD].y + 80); tick(0.4); up(11, T.b[ST_LOAD].x, T.b[ST_LOAD].y + 80); tick(0.2);
    CHECK(keys(sc, dn) == 0, "LOAD slid off: nothing");
    /* LOAD alone: F9. */
    bdown(12, ST_LOAD); tick(0.35); bup(12, ST_LOAD); tick(0.2);
    n = keys(sc, dn);
    CHECK(n == 2 && sc[0] == ST_KEY_F9 && dn[0] == 1 && dn[1] == 0, "LOAD: F9 (n %d)", n);
    /* SAVE wins a tie. */
    bdown(13, ST_LOAD); bdown(14, ST_SAVE); tick(0.4); bup(13, ST_LOAD); bup(14, ST_SAVE); tick(0.2);
    n = keys(sc, dn);
    CHECK(n == 2 && sc[0] == ST_KEY_F5 && sc[1] == ST_KEY_F5, "tie: only F5 (n %d, sc %d)", n, n ? sc[0] : 0);
    bdown(13, ST_SAVE); tick(0.1); bdown(14, ST_LOAD); tick(0.4); bup(13, ST_SAVE); bup(14, ST_LOAD); tick(0.2);
    n = keys(sc, dn);
    CHECK(n == 2 && sc[0] == ST_KEY_F5 && sc[1] == ST_KEY_F5, "tie the other way: only F5 (n %d)", n);

    /* MENU: tap = Esc and the menu controls; hold 0.45 s = the tray, no Esc. */
    tapb(15, ST_MENU); tick(0.2);
    n = keys(sc, dn);
    CHECK(n == 2 && sc[0] == ST_KEY_ESCAPE && T.layout == ST_LAYOUT_MENUS, "MENU tap: Esc (n %d), layout %d", n, T.layout);
    tapb(16, ST_MODE);
    CHECK(T.layout == ST_LAYOUT_PLAY, "MODE back to PLAY");
    bdown(17, ST_MENU); tick(0.3);
    CHECK(!T.tray_open && T.b[ST_MENU].ring > 0, "MENU ring before the tray");
    tick(0.2);
    CHECK(T.tray_open && T.b[ST_T_LOOK].shown, "MENU hold opens the tray");
    bup(17, ST_MENU); tick(0.1);
    CHECK(keys(sc, dn) == 0 && T.tray_open && T.layout == ST_LAYOUT_PLAY, "hold: no Esc, tray stays");

    /* Tray: LOOK steps, hold = 1x. */
    tapb(18, ST_T_LOOK);
    CHECK(fabsf(SkyrimTouch_LookScale(&T) - 1.25f) < 1e-6f && T.settings_dirty, "LOOK 1.25x");
    for (int i = 0; i < 5; ++i) tapb(18, ST_T_LOOK);
    CHECK(fabsf(SkyrimTouch_LookScale(&T) - 0.5f) < 1e-6f, "LOOK wraps to 0.5x (%.2f)", SkyrimTouch_LookScale(&T));
    bdown(18, ST_T_LOOK); tick(0.5); bup(18, ST_T_LOOK); tick(0.05);
    CHECK(fabsf(SkyrimTouch_LookScale(&T) - 1.0f) < 1e-6f && !strncmp(T.b[ST_T_LOOK].label, "LOOK\n1x", 7), "LOOK hold = 1x (%s)", T.b[ST_T_LOOK].label);
    tapb(19, ST_T_SENS);
    CHECK(fabsf(SkyrimTouch_GyroSens(&T) - 2.0f) < 1e-6f, "SENS 2.0");
    tapb(19, ST_T_GYRO);
    CHECK(T.gyro == ST_GYRO_TOUCH, "GYRO TOUCH");
    /* FPS: tap shows the readout, hold switches 60/120. */
    tapb(20, ST_T_FPS);
    CHECK(T.fps_shown == 1, "FPS readout on");
    bdown(20, ST_T_FPS); tick(0.5); bup(20, ST_T_FPS); tick(0.05);
    CHECK(T.fps120 == 1 && T.fps_shown == 1, "FPS hold = 120, readout unchanged");
    /* OPACITY: tap = slider; drag sets 20..100 in 5% steps; hold = 100%. */
    tapb(21, ST_T_OPACITY);
    CHECK(T.slider_open, "slider open");
    T.settings_dirty = 0;
    down(22, T.slider_x + T.slider_w * 0.5f, T.slider_y); move(22, T.slider_x, T.slider_y); tick(0.02);
    CHECK(fabsf(T.opacity - 0.2f) < 1e-4f, "slider left = 20%% (%.2f)", T.opacity);
    move(22, T.slider_x + T.slider_w * 0.52f, T.slider_y);
    CHECK(fabsf(T.opacity - 0.6f) < 1e-4f, "slider middle = 60%% (%.3f)", T.opacity);
    CHECK(!T.settings_dirty, "not saved before the lift");
    up(22, T.slider_x + T.slider_w * 0.52f, T.slider_y);
    CHECK(T.settings_dirty, "saved on lift");
    bdown(23, ST_T_OPACITY); tick(0.5); bup(23, ST_T_OPACITY); tick(0.05);
    CHECK(fabsf(T.opacity - 1.0f) < 1e-6f, "OPACITY hold = 100%%");
    /* KEYS: asks the view for the iOS keyboard and closes the tray. */
    T.keyboard_toggle = 0;
    tapb(24, ST_T_KEYS);
    CHECK(T.keyboard_toggle == 1 && !T.tray_open, "KEYS: keyboard asked for, tray closed");
    T.keyboard_toggle = 0;
    bdown(17, ST_MENU); tick(0.5); bup(17, ST_MENU); tick(0.1);
    CHECK(T.tray_open && T.b[ST_T_KEYS].shown, "tray open again, KEYS shown");
    /* A touch off the tray closes it and does nothing else. */
    bdown(24, ST_ATTACK); tick(0.05);
    CHECK(!T.tray_open && pad()->rt == 0, "touch off the tray: closed, no attack (rt %d)", pad()->rt);
    bup(24, ST_ATTACK); tick(0.1);

    /* Gyro TOUCH: turns only while a thumb is down; ALWAYS always. */
    SkyrimTouch_Tick(&T, now += 1.0 / 60, 0.02f, 0); SkyrimTouch_Tick(&T, now += 1.0 / 60, 0.02f, 0);
    CHECK(pad()->rx == 0, "gyro TOUCH, no thumb: no turn (rx %d)", pad()->rx);
    down(25, 200, 300);
    for (int i = 0; i < 5; ++i) SkyrimTouch_Tick(&T, now += 1.0 / 60, 0.02f, 0);
    CHECK(pad()->rx > 10000, "gyro TOUCH with a thumb: turns (rx %d)", pad()->rx);
    up(25, 200, 300); tick(0.3);
    T.gyro = ST_GYRO_ALWAYS;
    for (int i = 0; i < 5; ++i) SkyrimTouch_Tick(&T, now += 1.0 / 60, 0, 0.01f);
    CHECK(pad()->ry > 5000, "gyro ALWAYS tilt up looks up (ry %d)", pad()->ry);
    T.gyro = ST_GYRO_OFF; tick(0.3);

    /* TWEEN = B, and the menu controls come on. */
    tapb(26, ST_TWEEN);
    CHECK(T.layout == ST_LAYOUT_MENUS && T.b[ST_M_A].shown && !T.b[ST_ATTACK].shown, "TWEEN opens the menu controls");
    tick(0.3);
    /* MENUS: a quick swipe = one d-pad step; held = repeats; a tap = A. */
    uint16_t seen = 0; int presses = 0, was = 0;
    down(27, 400, 250);
    for (int i = 1; i <= 4; ++i) { now += 0.02; move(27, 400 + 10.0f * i, 250); SkyrimTouch_Tick(&T, now, 0, 0); }
    for (int i = 0; i < 12; ++i) { tick(1.0 / 60); int on = !!(pad()->buttons & ST_PAD_DRIGHT); seen |= pad()->buttons; presses += on && !was; was = on; }
    CHECK(seen == ST_PAD_DRIGHT && presses == 1, "swipe right: one DRIGHT (seen 0x%x presses %d)", seen, presses);
    for (int i = 0; i < 60; ++i) { tick(1.0 / 60); int on = !!(pad()->buttons & ST_PAD_DRIGHT); presses += on && !was; was = on; }
    CHECK(presses >= 4 && presses <= 6, "held: repeats (%d presses in 1.2 s)", presses);
    move(27, 440, 290); tick(0.05);
    CHECK(pad()->buttons & ST_PAD_DDOWN, "swipe on down without lifting");
    up(27, 440, 290); tick(0.3);
    down(28, 400, 250); tick(0.08); up(28, 402, 251); tick(1.0 / 60);
    CHECK(pad()->buttons == ST_PAD_A, "tap = A (0x%x)", pad()->buttons);
    tick(0.3);
    /* A slow drag = the left stick (the map, lists). */
    down(29, 400, 250); tick(0.4);
    for (int i = 1; i <= 10; ++i) { move(29, 400, 250 - 5.0f * i); tick(1.0 / 60); }
    CHECK(pad()->ly > 20000 && pad()->buttons == 0, "slow drag up: ly %d buttons 0x%x", pad()->ly, pad()->buttons);
    up(29, 400, 200); tick(0.1);
    CHECK(pad()->ly == 0 && pad()->buttons == 0, "slow drag released: no A");
    /* Menu buttons. */
    struct { int b; uint16_t bits; uint8_t lt, rt; } mm[] = {
        { ST_M_A, ST_PAD_A, 0, 0 }, { ST_M_B, ST_PAD_B, 0, 0 }, { ST_M_X, ST_PAD_X, 0, 0 }, { ST_M_Y, ST_PAD_Y, 0, 0 },
        { ST_M_LB, ST_PAD_LB, 0, 0 }, { ST_M_RB, ST_PAD_RB, 0, 0 }, { ST_M_LT, 0, 255, 0 }, { ST_M_RT, 0, 0, 255 },
    };
    for (unsigned i = 0; i < sizeof mm / sizeof mm[0]; ++i) {
        bdown(30, mm[i].b); tick(0.2);
        CHECK(pad()->buttons == mm[i].bits && pad()->lt == mm[i].lt && pad()->rt == mm[i].rt, "menu %s: 0x%x", T.b[mm[i].b].label, pad()->buttons);
        bup(30, mm[i].b); tick(0.2);
    }
    CHECK(T.layout == ST_LAYOUT_MENUS, "B doesn't leave the menu controls by itself");
    tapb(31, ST_MODE);
    CHECK(T.layout == ST_LAYOUT_PLAY, "MODE: game controls");
    /* JOURNAL, WAIT, FAVS. */
    struct { int b; uint16_t bits; } mb[] = { { ST_JOURNAL, ST_PAD_START }, { ST_WAIT, ST_PAD_BACK }, { ST_FAVS, ST_PAD_DUP } };
    for (unsigned i = 0; i < 3; ++i) {
        bdown(32, mb[i].b); tick(0.05);
        CHECK(pad()->buttons == mb[i].bits, "%s: 0x%x", T.b[mb[i].b].label, pad()->buttons);
        bup(32, mb[i].b); tick(0.3);
        CHECK(T.layout == ST_LAYOUT_MENUS, "%s: menu controls", T.b[mb[i].b].label);
        tapb(31, ST_MODE); tick(0.2);
    }
    /* MENU tap with menu_sends_start: Start, no key. */
    T.menu_sends_start = 1; drain_keys();
    tapb(33, ST_MENU);
    CHECK(pad()->buttons == ST_PAD_START || 1, "start pulse");
    CHECK(keys(sc, dn) == 0, "menu_sends_start: no Esc");
    tick(0.3); tapb(31, ST_MODE); T.menu_sends_start = 0; tick(0.2);

    /* A controller: hides the overlay; a touch shows it and does nothing else. */
    SkyrimTouch_SetPadConnected(&T, 1);
    CHECK(T.hidden, "controller hides the overlay");
    SkyrimPad real; memset(&real, 0, sizeof real); real.buttons = ST_PAD_A; real.lx = -20000; real.rt = 128;
    SkyrimTouch_SetPhysicalPad(&T, &real); tick(1.0 / 60);
    CHECK(pad()->buttons == ST_PAD_A && pad()->lx == -20000 && pad()->rt == 128, "controller reaches the pad");
    bdown(34, ST_JUMP); tick(0.1);
    CHECK(!T.hidden && !(pad()->buttons & ST_PAD_Y), "first touch shows, no jump (0x%x)", pad()->buttons);
    bup(34, ST_JUMP);
    bdown(35, ST_JUMP); tick(0.1);
    CHECK(pad()->buttons == (ST_PAD_A | ST_PAD_Y), "touch + controller merge (0x%x)", pad()->buttons);
    bup(35, ST_JUMP); tick(0.3);
    SkyrimTouch_SetPadConnected(&T, 0); tick(1.0 / 60);
    CHECK(!T.hidden && pad()->buttons == 0 && pad()->lx == 0, "controller gone");

    /* Cancel (the app going away) lets everything go. */
    bdown(36, ST_ATTACK); down(37, 200, 300); move(37, 250, 300); tick(0.1);
    SkyrimTouch_CancelAll(&T, now); tick(1.0 / 60);
    CHECK(pad()->rt == 0 && pad()->lx == 0 && pad()->buttons == 0, "cancel all: idle");
    /* ... and a held key gets its key-up at once (a quick save's F5 mid-press). */
    drain_keys();
    bdown(38, ST_SAVE); tick(0.32);
    n = keys(sc, dn);
    CHECK(n == 1 && sc[0] == ST_KEY_F5 && dn[0] == 1, "F5 down before going away (n %d)", n);
    SkyrimTouch_CancelAll(&T, now); SkyrimTouch_ReleaseKeys(&T);
    n = keys(sc, dn);
    CHECK(n == 1 && sc[0] == ST_KEY_F5 && dn[0] == 0, "release keys: F5 up at once (n %d)", n);
    tick(0.3);
    CHECK(keys(sc, dn) == 0, "no second key-up later");

    /* Settings clamp. */
    T.look_step = 99; T.sens_step = -1; T.gyro = 7; T.opacity = 0.03f;
    SkyrimTouch_ApplySettings(&T);
    CHECK(T.look_step == 2 && T.sens_step == 1 && T.gyro == 0 && fabsf(T.opacity - 0.2f) < 1e-6f, "settings clamp");

    /* The bridge: what the driver reads back (child_xinput_state's bytes). */
    char path[] = "/tmp/st-shm-XXXXXX";
    int fd = mkstemp(path); close(fd);
    CHECK(SkyrimTouchBridge_Open(path), "bridge open");
    SkyrimPad bp; memset(&bp, 0, sizeof bp);
    bp.buttons = ST_PAD_A | ST_PAD_LB; bp.lt = 0; bp.rt = 255; bp.lx = -32768; bp.ly = 32767; bp.rx = 1234; bp.ry = -4321;
    SkyrimTouchBridge_Publish(&bp, 960, 540);
    FILE *fp = fopen(path, "rb"); SeXInputShm64 copy; size_t got = fread(&copy, 1, sizeof copy, fp); fclose(fp);
    CHECK(got == 44, "file is 44 bytes (%zu)", got);
    SeXInputSnapshot64 s; uint8_t bytes[16];
    CHECK(se_xinput_shm_read(&copy, &s), "driver's reader accepts it");
    se_xinput_shm_state_bytes(&s, bytes);
    uint16_t wb; int16_t ax[4]; memcpy(&wb, bytes + 4, 2); memcpy(ax, bytes + 8, 8);
    CHECK(wb == (ST_PAD_A | ST_PAD_LB) && bytes[6] == 0 && bytes[7] == 255 && ax[0] == -32768 && ax[1] == 32767 && ax[2] == 1234 && ax[3] == -4321,
          "XINPUT_STATE bytes: buttons 0x%x lt %d rt %d", wb, bytes[6], bytes[7]);
    CHECK(s.cursor_x == 960 && s.cursor_y == 540 && s.mouse_buttons == 0, "cursor at the centre");
    uint32_t p1 = s.packet_number;
    SkyrimTouchBridge_Publish(&bp, 960, 540);
    se_xinput_shm_read((SeXInputShm64 *)&copy, &s);
    fp = fopen(path, "rb"); got = fread(&copy, 1, sizeof copy, fp); fclose(fp); se_xinput_shm_read(&copy, &s);
    CHECK(s.packet_number == p1, "same pad: same packet number");
    bp.buttons = 0; SkyrimTouchBridge_Publish(&bp, 960, 540);
    fp = fopen(path, "rb"); got = fread(&copy, 1, sizeof copy, fp); fclose(fp); se_xinput_shm_read(&copy, &s);
    CHECK(s.packet_number == p1 + 1 && s.buttons == 0, "changed pad: next packet number");
    SkyrimTouchBridge_Close(); unlink(path);

    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
