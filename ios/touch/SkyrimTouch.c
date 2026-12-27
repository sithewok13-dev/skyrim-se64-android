/* Skyrim touch controls for iOS (Added, iOS): the C core. See SkyrimTouch.h. */
#include "SkyrimTouch.h"
#include <math.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static const float look_steps[] = { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f, 2.5f, 3.0f };
#define LOOK_STEPS ((int)(sizeof look_steps / sizeof look_steps[0]))
#define LOOK_DEFAULT 2
static const float sens_steps[] = { 1.0f, 1.5f, 2.0f, 3.0f };
#define SENS_STEPS 4
#define SENS_DEFAULT 1

/* Gyro: points of drag one radian of turning stands for, before SENS. */
#define GYRO_PT_PER_RAD 500.0f
/* The look's smoothing time constant, seconds. */
#define LOOK_TAU 0.035f

static _Atomic unsigned st_presents;
void SkyrimTouch_NotePresent(void) { atomic_fetch_add_explicit(&st_presents, 1, memory_order_relaxed); }

float SkyrimTouch_LookScale(const SkyrimTouch *t) { return look_steps[t->look_step]; }
float SkyrimTouch_GyroSens(const SkyrimTouch *t) { return sens_steps[t->sens_step]; }
const char *SkyrimTouch_GyroName(int mode)
{
    return mode == ST_GYRO_TOUCH ? "TOUCH" : mode == ST_GYRO_ALWAYS ? "ALWAYS" : "OFF";
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static void toast(SkyrimTouch *t, const char *text)
{
    snprintf(t->toast, sizeof t->toast, "%s", text);
    t->toast_until = t->now + 1.5;
    t->dirty++;
}

static void key_tap(SkyrimTouch *t, int sc)
{
    if (t->keyq_n + 1 >= ST_KEYQ)
        return;
    t->keyq_sc[t->keyq_n] = sc; t->keyq_down[t->keyq_n] = 1; t->keyq_n++;
    for (int i = 0; i < 3; ++i)
        if (!t->key_up_sc[i]) { t->key_up_sc[i] = sc; t->key_up_at[i] = t->now + 0.10; return; }
    /* no free slot: release at once */
    t->keyq_sc[t->keyq_n] = sc; t->keyq_down[t->keyq_n] = 0; t->keyq_n++;
}

int SkyrimTouch_PopKey(SkyrimTouch *t, int *sc, int *down)
{
    if (!t->keyq_n)
        return 0;
    *sc = t->keyq_sc[0]; *down = t->keyq_down[0];
    memmove(t->keyq_sc, t->keyq_sc + 1, sizeof(int) * (size_t)(t->keyq_n - 1));
    memmove(t->keyq_down, t->keyq_down + 1, sizeof(int) * (size_t)(t->keyq_n - 1));
    t->keyq_n--;
    return 1;
}

int SkyrimTouch_PopMouse(SkyrimTouch *t, int *dx, int *dy)
{
    if (!t->mouse_dx && !t->mouse_dy)
        return 0;
    *dx = t->mouse_dx; *dy = t->mouse_dy;
    t->mouse_dx = t->mouse_dy = 0;
    return 1;
}

static void pulse(SkyrimTouch *t, uint16_t bits, double len)
{
    for (int i = 0; i < 16; ++i)
        if (bits & (1u << i))
            if (t->press_until[i] < t->now + len) t->press_until[i] = t->now + len;
    t->dirty++;
}

static void set_button(SkyrimTouchButton *b, int kind, const char *label)
{
    memset(b, 0, sizeof *b);
    b->kind = kind;
    snprintf(b->label, sizeof b->label, "%s", label);
}

void SkyrimTouch_Init(SkyrimTouch *t)
{
    memset(t, 0, sizeof *t);
    t->look_step = LOOK_DEFAULT;
    t->sens_step = SENS_DEFAULT;
    t->gyro = ST_GYRO_OFF;
    t->opacity = 1.0f;
    t->look_full = 900.0f;
    t->look_dz = 0.20f;
    t->mouse_per_pt = 2.0f;
    t->stick_finger = -1;
    t->menu_stick = -1;
    t->save_row = 1;   /* the System list as it opens: QUICKSAVE, SAVE, LOAD, ... (to check on the device) */
    t->load_row = 2;
    struct { int id, kind; uint16_t bits; const char *label; } defs[] = {
        { ST_ATTACK, ST_KIND_TRIGGER, 0, "ATTACK" },
        { ST_BLOCK, ST_KIND_TRIGGER, 0, "BLOCK" },
        { ST_ACTIVATE, ST_KIND_PAD, ST_PAD_A, "ACTIVATE" },
        { ST_JUMP, ST_KIND_PAD, ST_PAD_Y, "JUMP" },
        { ST_SHOUT, ST_KIND_PAD, ST_PAD_RB, "SHOUT" },
        { ST_SPRINT, ST_KIND_PAD, ST_PAD_LB, "SPRINT" },
        { ST_SNEAK, ST_KIND_PAD, ST_PAD_L3, "SNEAK" },
        { ST_DRAW, ST_KIND_PAD, ST_PAD_X, "DRAW" },
        { ST_VIEW, ST_KIND_PAD, ST_PAD_R3, "VIEW" },
        { ST_TWEEN, ST_KIND_PAD, ST_PAD_B, "TWEEN" },
        { ST_FAVS, ST_KIND_PAD, ST_PAD_DUP, "FAVS" },
        { ST_WAIT, ST_KIND_PAD, ST_PAD_BACK, "WAIT" },
        { ST_JOURNAL, ST_KIND_PAD, ST_PAD_START, "JOURNAL" },
        { ST_M_A, ST_KIND_PAD, ST_PAD_A, "A\nSELECT" },
        { ST_M_B, ST_KIND_PAD, ST_PAD_B, "B\nBACK" },
        { ST_M_X, ST_KIND_PAD, ST_PAD_X, "X" },
        { ST_M_Y, ST_KIND_PAD, ST_PAD_Y, "Y" },
        { ST_M_LB, ST_KIND_PAD, ST_PAD_LB, "LB" },
        { ST_M_RB, ST_KIND_PAD, ST_PAD_RB, "RB" },
        { ST_M_LT, ST_KIND_TRIGGER, 0, "LT" },
        { ST_M_RT, ST_KIND_TRIGGER, 0, "RT" },
        { ST_MODE, ST_KIND_MODE, 0, "MENUS" },
        { ST_SAVE, ST_KIND_QUICK, 0, "SAVE" },
        { ST_LOAD, ST_KIND_QUICK, 0, "LOAD" },
        { ST_MENU, ST_KIND_MENU, 0, "MENU" },
        { ST_T_LOOK, ST_KIND_TRAY, 0, "LOOK" },
        { ST_T_SENS, ST_KIND_TRAY, 0, "SENS" },
        { ST_T_GYRO, ST_KIND_TRAY, 0, "GYRO" },
        { ST_T_OPACITY, ST_KIND_TRAY, 0, "OPACITY" },
        { ST_T_FPS, ST_KIND_TRAY, 0, "FPS" },
        { ST_T_KEYS, ST_KIND_TRAY, 0, "KEYS" },
    };
    for (unsigned i = 0; i < sizeof defs / sizeof defs[0]; ++i) {
        set_button(&t->b[defs[i].id], defs[i].kind, defs[i].label);
        t->b[defs[i].id].bits = defs[i].bits;
    }
    t->b[ST_ATTACK].trigger = 1; t->b[ST_BLOCK].trigger = 0;
    t->b[ST_M_RT].trigger = 1; t->b[ST_M_LT].trigger = 0;
    int opens[] = { ST_TWEEN, ST_FAVS, ST_WAIT, ST_JOURNAL };
    for (unsigned i = 0; i < 4; ++i) t->b[opens[i]].opens_menu = 1;
    for (int i = ST_ATTACK; i <= ST_VIEW; ++i) t->b[i].looks = 1;
    SkyrimTouch_SetScreen(t, 844, 390, 47, 0, 47, 21); /* iPhone 14 until the view says */
}

static void labels(SkyrimTouch *t)
{
    snprintf(t->b[ST_T_LOOK].label, sizeof t->b[0].label, "LOOK\n%gx", (double)look_steps[t->look_step]);
    snprintf(t->b[ST_T_SENS].label, sizeof t->b[0].label, "SENS\n%.1f", (double)sens_steps[t->sens_step]);
    snprintf(t->b[ST_T_GYRO].label, sizeof t->b[0].label, "GYRO\n%s", SkyrimTouch_GyroName(t->gyro));
    snprintf(t->b[ST_T_OPACITY].label, sizeof t->b[0].label, "OPACITY\n%d%%", (int)lroundf(t->opacity * 100.0f));
    snprintf(t->b[ST_T_FPS].label, sizeof t->b[0].label, "FPS\n%d", t->fps120 ? 120 : 60);
}

static void place(SkyrimTouchButton *b, float x, float y, float r) { b->x = x; b->y = y; b->r = r; }

void SkyrimTouch_Layout(SkyrimTouch *t)
{
    float s = t->scale;
    float L = t->inset_l + 8, R = t->w - t->inset_r - 8, T = t->inset_t + 10, B = t->h - t->inset_b - 8;
    int menus = t->layout == ST_LAYOUT_MENUS;
    for (int i = 0; i < ST_BUTTON_COUNT; ++i) t->b[i].shown = 0;

    /* The top row: the menu buttons (PLAY) or the shoulders (MENUS) at the left,
     * MENUS in the middle, SAVE, LOAD, MENU at the right. */
    float rt = 22 * s, pitch = 2 * rt + 14 * s, yt = T + rt;
    int left_play[] = { ST_TWEEN, ST_FAVS, ST_WAIT, ST_JOURNAL };
    int left_menus[] = { ST_M_LB, ST_M_RB, ST_M_LT, ST_M_RT };
    for (int i = 0; i < 4; ++i) {
        SkyrimTouchButton *b = &t->b[menus ? left_menus[i] : left_play[i]];
        place(b, L + rt + i * pitch, yt, rt); b->shown = 1;
    }
    place(&t->b[ST_MODE], t->w * 0.5f, yt, rt); t->b[ST_MODE].shown = 1;
    place(&t->b[ST_MENU], R - rt, yt, rt);
    place(&t->b[ST_LOAD], R - rt - pitch, yt, rt);
    place(&t->b[ST_SAVE], R - rt - 2 * pitch, yt, rt);
    t->b[ST_MENU].shown = t->b[ST_LOAD].shown = t->b[ST_SAVE].shown = 1;

    /* MENU's tray: a row under the top row, ending under MENU. */
    float rr = 22 * s, ty = yt + rt + 12 * s + rr, tp = 2 * rr + 10 * s;
    int tray[] = { ST_T_KEYS, ST_T_FPS, ST_T_OPACITY, ST_T_GYRO, ST_T_SENS, ST_T_LOOK };
    for (int i = 0; i < 6; ++i) {
        SkyrimTouchButton *b = &t->b[tray[i]];
        place(b, R - rr - i * tp, ty, rr); b->shown = t->tray_open;
    }
    t->slider_w = 240 * s;
    t->slider_x = R - 14 - t->slider_w;   /* its panel (14 pt round the track) ends under MENU */
    t->slider_y = ty + rr + 26 * s;

    /* The right-hand cluster: ATTACK in the corner (clear of it), two arcs. */
    float ra = 44 * s, cx = R - ra - 4 * s, cy = B - ra - 4 * s;
    float a1 = 100 * s, r1 = 27 * s, a2 = 168 * s, r2 = 25 * s;
    struct { int id; float arc, deg, r; } arc[] = {
        { ST_BLOCK, a1, 188, r1 }, { ST_ACTIVATE, a1, 150, r1 }, { ST_JUMP, a1, 115, r1 }, { ST_SHOUT, a1, 82, r1 },
        { ST_SPRINT, a2, 178, r2 }, { ST_SNEAK, a2, 152, r2 }, { ST_DRAW, a2, 127, r2 }, { ST_VIEW, a2, 104, 21 * s },
    };
    place(&t->b[ST_ATTACK], cx, cy, ra);
    place(&t->b[ST_M_A], cx, cy, ra);
    for (unsigned i = 0; i < sizeof arc / sizeof arc[0]; ++i) {
        float rad = arc[i].deg * 3.14159265f / 180.0f;
        place(&t->b[arc[i].id], cx + arc[i].arc * cosf(rad), cy - arc[i].arc * sinf(rad), arc[i].r);
    }
    /* MENUS: B, X, Y where BLOCK, ACTIVATE and JUMP are. */
    place(&t->b[ST_M_B], t->b[ST_BLOCK].x, t->b[ST_BLOCK].y, r1);
    place(&t->b[ST_M_X], t->b[ST_ACTIVATE].x, t->b[ST_ACTIVATE].y, r1);
    place(&t->b[ST_M_Y], t->b[ST_JUMP].x, t->b[ST_JUMP].y, r1);
    if (menus) {
        int ids[] = { ST_M_A, ST_M_B, ST_M_X, ST_M_Y };
        for (int i = 0; i < 4; ++i) t->b[ids[i]].shown = 1;
    } else {
        for (int i = ST_ATTACK; i <= ST_VIEW; ++i) t->b[i].shown = 1;
    }
    t->b[ST_MODE].dim = 0;
    t->stick_r = 56 * s;
    labels(t);
    t->dirty++;
}

void SkyrimTouch_SetScreen(SkyrimTouch *t, float w, float h, float l, float top, float r, float b)
{
    t->w = w; t->h = h; t->inset_l = l; t->inset_t = top; t->inset_r = r; t->inset_b = b;
    t->scale = clampf(h / 440.0f, 0.8f, 1.2f);
    SkyrimTouch_Layout(t);
}

void SkyrimTouch_ApplySettings(SkyrimTouch *t)
{
    if (t->look_step < 0 || t->look_step >= LOOK_STEPS) t->look_step = LOOK_DEFAULT;
    if (t->sens_step < 0 || t->sens_step >= SENS_STEPS) t->sens_step = SENS_DEFAULT;
    if (t->gyro < ST_GYRO_OFF || t->gyro > ST_GYRO_ALWAYS) t->gyro = ST_GYRO_OFF;
    t->opacity = clampf(roundf(t->opacity * 20.0f) / 20.0f, 0.2f, 1.0f);
    if (!(t->opacity == t->opacity)) t->opacity = 1.0f;
    t->fps120 = !!t->fps120; t->fps_shown = !!t->fps_shown;
    SkyrimTouch_Layout(t);
}

static float dist(float ax, float ay, float bx, float by) { return hypotf(ax - bx, ay - by); }

static int hit(const SkyrimTouch *t, float x, float y, int tray_only)
{
    int best = -1; float bd = 1e9f;
    for (int i = 0; i < ST_BUTTON_COUNT; ++i) {
        const SkyrimTouchButton *b = &t->b[i];
        if (!b->shown) continue;
        if (tray_only && b->kind != ST_KIND_TRAY && i != ST_MENU) continue;
        float d = dist(x, y, b->x, b->y);
        if (d <= b->r + 6 && d < bd) { bd = d; best = i; }
    }
    return best;
}

static SkyrimTouchFinger *finger(SkyrimTouch *t, long id)
{
    for (int i = 0; i < ST_MAX_TOUCHES; ++i)
        if (t->f[i].active && t->f[i].id == id) return &t->f[i];
    return NULL;
}

static void set_layout(SkyrimTouch *t, int layout)
{
    if (t->layout == layout) return;
    t->layout = layout;
    /* A slow drag or stick left over from the other layout lets go. */
    for (int i = 0; i < ST_MAX_TOUCHES; ++i) {
        SkyrimTouchFinger *f = &t->f[i];
        if (!f->active) continue;
        if (f->owner == ST_OWN_STICK || f->owner == ST_OWN_FREE || f->owner == ST_OWN_LOOK) f->owner = ST_OWN_SWALLOW;
    }
    t->stick_finger = -1; t->stick_x = t->stick_y = 0;
    t->menu_stick = -1; t->menu_lx = t->menu_ly = 0;
    t->b[ST_MODE].held = 0;
    SkyrimTouch_Layout(t);
}

static void slider_set(SkyrimTouch *t, float x)
{
    float v = 0.2f + 0.8f * clampf((x - t->slider_x) / t->slider_w, 0, 1);
    v = roundf(v * 20.0f) / 20.0f;
    if (v != t->opacity) { t->opacity = v; labels(t); t->dirty++; }
}

void SkyrimTouch_Down(SkyrimTouch *t, long id, float x, float y, double now)
{
    t->now = now;
    SkyrimTouchFinger *f = finger(t, id);
    if (f) SkyrimTouch_Cancel(t, id, now);
    f = NULL;
    for (int i = 0; i < ST_MAX_TOUCHES; ++i) if (!t->f[i].active) { f = &t->f[i]; break; }
    if (!f) return;
    memset(f, 0, sizeof *f);
    f->id = id; f->active = 1; f->x0 = f->x = f->lx = x; f->y0 = f->y = f->ly = y; f->t0 = now;
    int fi = (int)(f - t->f);

    if (t->hidden) {             /* a controller hid it: this touch only shows it */
        t->hidden = 0; t->dirty++;
        f->owner = ST_OWN_SWALLOW;
        return;
    }
    if (t->slider_open && fabsf(y - t->slider_y) <= 22 && x >= t->slider_x - 16 && x <= t->slider_x + t->slider_w + 16) {
        f->owner = ST_OWN_SLIDER; slider_set(t, x);
        return;
    }
    if (t->tray_open) {
        int b = hit(t, x, y, 1);
        if (b < 0) {             /* a touch off the tray closes it, nothing more */
            t->tray_open = t->slider_open = 0; SkyrimTouch_Layout(t);
            f->owner = ST_OWN_SWALLOW;
            return;
        }
        f->owner = ST_OWN_BUTTON; f->button = b; t->b[b].held = 1; t->dirty++;
        return;
    }
    int b = hit(t, x, y, 0);
    if (b >= 0) {
        f->owner = ST_OWN_BUTTON; f->button = b;
        SkyrimTouchButton *bt = &t->b[b];
        bt->held = 1;
        if (bt->kind == ST_KIND_PAD) pulse(t, bt->bits, ST_MIN_PRESS);
        else if (bt->kind == ST_KIND_TRIGGER) {
            if (t->trig_until[bt->trigger] < now + ST_MIN_PRESS) t->trig_until[bt->trigger] = now + ST_MIN_PRESS;
        }
        if (bt->kind == ST_KIND_PAD || bt->kind == ST_KIND_TRIGGER) t->haptic = t->haptic ? t->haptic : 1;
        t->dirty++;
        return;
    }
    if (t->layout == ST_LAYOUT_PLAY) {
        if (x < t->w * 0.45f && t->stick_finger < 0) {
            f->owner = ST_OWN_STICK; t->stick_finger = fi;
            float r = t->stick_r, L = t->inset_l + r + 4, Rr = t->w * 0.45f, B = t->h - t->inset_b - r - 4;
            t->stick_cx = clampf(x, L, Rr); t->stick_cy = clampf(y, t->inset_t + r + 60 * t->scale, B);
            t->stick_x = t->stick_y = 0;
            t->dirty++;
        } else
            f->owner = ST_OWN_LOOK;
        return;
    }
    f->owner = ST_OWN_FREE;
}

static void stick_from(float dx, float dy, float r, float dz, float *ox, float *oy)
{
    *ox = *oy = 0;
    float len = hypotf(dx, dy) / r;
    if (!(len > 0)) return;
    float ux = dx / (len * r), uy = dy / (len * r);
    if (len > 1) len = 1;
    float v = len <= dz ? 0 : (len - dz) / (1 - dz);
    *ox = ux * v; *oy = -uy * v;       /* screen down is stick down */
}

static uint16_t dir_bit(float dx, float dy)
{
    if (fabsf(dx) >= fabsf(dy)) return dx > 0 ? ST_PAD_DRIGHT : ST_PAD_DLEFT;
    return dy > 0 ? ST_PAD_DDOWN : ST_PAD_DUP;
}

static void menu_step(SkyrimTouch *t, SkyrimTouchFinger *f, uint16_t bit)
{
    pulse(t, bit, ST_DPAD_PULSE);
    f->dir_bits = bit; f->swiped++;
    f->next_repeat = t->now + ST_REPEAT_FIRST;
    f->x0 = f->x; f->y0 = f->y;
    t->haptic = t->haptic ? t->haptic : 1;
}

void SkyrimTouch_Move(SkyrimTouch *t, long id, float x, float y, double now)
{
    t->now = now;
    SkyrimTouchFinger *f = finger(t, id);
    if (!f) return;
    float px = f->x, py = f->y;
    f->x = x; f->y = y;
    switch (f->owner) {
    case ST_OWN_STICK:
        stick_from(x - t->stick_cx, y - t->stick_cy, t->stick_r, 0.08f, &t->stick_x, &t->stick_y);
        t->dirty++;
        break;
    case ST_OWN_LOOK:
        t->look_acc_x += (x - px) * look_steps[t->look_step];
        t->look_acc_y += (y - py) * look_steps[t->look_step];
        break;
    case ST_OWN_BUTTON: {
        SkyrimTouchButton *b = &t->b[f->button];
        if (b->looks) {
            t->look_acc_x += (x - px) * look_steps[t->look_step];
            t->look_acc_y += (y - py) * look_steps[t->look_step];
        }
        /* Slid off a hold button: cancelled. */
        if ((b->kind == ST_KIND_QUICK || b->kind == ST_KIND_MENU || b->kind == ST_KIND_TRAY || b->kind == ST_KIND_MODE)
            && !f->cancelled && dist(x, y, b->x, b->y) > b->r * 1.5f + 8) {
            f->cancelled = 1; b->ring = 0; b->held = 0; t->dirty++;
        }
        break;
    }
    case ST_OWN_SLIDER:
        slider_set(t, x);
        break;
    case ST_OWN_FREE: {
        int fi = (int)(f - t->f);
        if (f->dragging) {
            stick_from(x - f->dx0, y - f->dy0, t->stick_r, 0.08f, &t->menu_lx, &t->menu_ly);
            t->dirty++;
            break;
        }
        float dx = x - f->x0, dy = y - f->y0, d = hypotf(dx, dy);
        if (f->swiped) {                 /* swipe again without lifting */
            if (d >= ST_SWIPE_MIN) menu_step(t, f, dir_bit(dx, dy));
            break;
        }
        if (now - f->t0 <= ST_SWIPE_TIME) {
            if (d >= ST_SWIPE_MIN) menu_step(t, f, dir_bit(dx, dy));
        } else if (d > ST_TAP_SLOP && t->menu_stick < 0) {
            f->dragging = 1; f->dx0 = f->x0; f->dy0 = f->y0; t->menu_stick = fi;
            stick_from(x - f->dx0, y - f->dy0, t->stick_r, 0.08f, &t->menu_lx, &t->menu_ly);
            t->dirty++;
        }
        break;
    }
    default:
        break;
    }
}

static void tray_tap(SkyrimTouch *t, int b)
{
    char msg[48];
    switch (b) {
    case ST_T_LOOK:
        t->look_step = (t->look_step + 1) % LOOK_STEPS;
        snprintf(msg, sizeof msg, "Look speed %gx", (double)look_steps[t->look_step]); toast(t, msg); break;
    case ST_T_SENS:
        t->sens_step = (t->sens_step + 1) % SENS_STEPS;
        snprintf(msg, sizeof msg, "Gyro sensitivity %.1f", (double)sens_steps[t->sens_step]); toast(t, msg); break;
    case ST_T_GYRO:
        t->gyro = (t->gyro + 1) % 3;
        snprintf(msg, sizeof msg, "Gyro %s", SkyrimTouch_GyroName(t->gyro)); toast(t, msg); break;
    case ST_T_OPACITY:
        t->slider_open = !t->slider_open; break;
    case ST_T_FPS:
        t->fps_shown = !t->fps_shown; break;
    case ST_T_KEYS:              /* the iOS keyboard: its keys go to the game (names, the console) */
        t->keyboard_toggle = 1;
        t->tray_open = t->slider_open = 0; SkyrimTouch_Layout(t);
        toast(t, t->keyboard_shown ? "Keyboard hidden" : "Keyboard: its keys go to the game");
        t->haptic = 1;
        labels(t); t->dirty++;
        return;
    }
    t->settings_dirty = 1; t->haptic = 1;
    labels(t); t->dirty++;
}

static void tray_hold(SkyrimTouch *t, int b)
{
    switch (b) {
    case ST_T_LOOK: t->look_step = LOOK_DEFAULT; toast(t, "Look speed 1x"); break;
    case ST_T_OPACITY: t->opacity = 1.0f; toast(t, "Opacity 100%"); break;
    case ST_T_FPS:
        t->fps120 = !t->fps120;
        toast(t, t->fps120 ? "FPS 120 (from the next start)" : "FPS 60 (from the next start)"); break;
    default: return;          /* SENS and GYRO have no hold */
    }
    t->settings_dirty = 1; t->haptic = 2;
    labels(t); t->dirty++;
}

static void menu_tap(SkyrimTouch *t)
{
    if (t->menu_sends_start) pulse(t, ST_PAD_START, ST_MIN_PRESS);
    else key_tap(t, ST_KEY_ESCAPE);
    set_layout(t, ST_LAYOUT_MENUS);
    t->haptic = 1;
}

/* SAVE / LOAD tap: the game's own pause menu (its System page, where SAVE and
 * LOAD are), the d-pad stepped down to that row, and A if save_open. A tap
 * never saves or loads by itself: with save_open off (the default) the row is
 * only lit, and the player's next tap (A) opens the Save or Load screen. */
static void quick_tap(SkyrimTouch *t, int b)
{
    int rows = b == ST_SAVE ? t->save_row : t->load_row;
    if (rows < 0) rows = 0;
    if (rows > 6) rows = 6;
    if (t->menu_sends_start) pulse(t, ST_PAD_START, ST_MIN_PRESS);
    else key_tap(t, ST_KEY_ESCAPE);
    set_layout(t, ST_LAYOUT_MENUS);
    t->step_n = 0;
    double at = t->now + ST_STEP_FIRST;
    for (int i = 0; i < rows; ++i, at += ST_STEP_NEXT) { t->step_at[t->step_n] = at; t->step_bits[t->step_n++] = ST_PAD_DDOWN; }
    if (t->save_open && rows > 0) { t->step_at[t->step_n] = at; t->step_bits[t->step_n++] = ST_PAD_A; }
    toast(t, b == ST_SAVE ? (t->save_open ? "Save" : "Save: tap to open it") : (t->save_open ? "Load" : "Load: tap to open it"));
    t->haptic = 1;
}

static int save_finger_down(const SkyrimTouch *t)
{
    for (int i = 0; i < ST_MAX_TOUCHES; ++i) {
        const SkyrimTouchFinger *f = &t->f[i];
        if (f->active && f->owner == ST_OWN_BUTTON && f->button == ST_SAVE && !f->cancelled) return 1;
    }
    return 0;
}

static void finger_end(SkyrimTouch *t, SkyrimTouchFinger *f, int cancelled)
{
    int fi = (int)(f - t->f);
    switch (f->owner) {
    case ST_OWN_STICK:
        t->stick_finger = -1; t->stick_x = t->stick_y = 0; t->dirty++;
        break;
    case ST_OWN_BUTTON: {
        SkyrimTouchButton *b = &t->b[f->button];
        int was = f->cancelled || cancelled;
        b->held = 0; b->ring = 0;
        for (int i = 0; i < ST_MAX_TOUCHES; ++i)   /* another finger still on it */
            if (&t->f[i] != f && t->f[i].active && t->f[i].owner == ST_OWN_BUTTON && t->f[i].button == f->button && !t->f[i].cancelled) b->held = 1;
        if (!was) {
            if (b->kind == ST_KIND_PAD && b->opens_menu) set_layout(t, ST_LAYOUT_MENUS);
            else if (b->kind == ST_KIND_MODE) {
                set_layout(t, t->layout == ST_LAYOUT_PLAY ? ST_LAYOUT_MENUS : ST_LAYOUT_PLAY);
                toast(t, t->layout == ST_LAYOUT_MENUS ? "Menu controls" : "Game controls");
                t->haptic = 1;
            } else if (b->kind == ST_KIND_MENU && !f->hold_done) {
                if (t->tray_open) { t->tray_open = t->slider_open = 0; SkyrimTouch_Layout(t); }
                else menu_tap(t);
            } else if (b->kind == ST_KIND_TRAY && !f->hold_done)
                tray_tap(t, f->button);
            else if (b->kind == ST_KIND_QUICK && !f->hold_done && !(f->button == ST_LOAD && save_finger_down(t)))
                quick_tap(t, f->button);          /* SAVE wins a tie: LOAD's tap does nothing while SAVE is held */
        }
        t->dirty++;
        break;
    }
    case ST_OWN_FREE:
        if (f->dragging) { t->menu_stick = -1; t->menu_lx = t->menu_ly = 0; t->dirty++; }
        else if (!cancelled && !f->swiped && hypotf(f->x - f->x0, f->y - f->y0) <= ST_TAP_SLOP && t->now - f->t0 <= 0.35) {
            pulse(t, ST_PAD_A, ST_MIN_PRESS);
            t->haptic = t->haptic ? t->haptic : 1;
        }
        if (t->menu_stick == fi) { t->menu_stick = -1; t->menu_lx = t->menu_ly = 0; }
        break;
    case ST_OWN_SLIDER:
        t->settings_dirty = 1;
        break;
    default:
        break;
    }
    f->active = 0;
}

void SkyrimTouch_Up(SkyrimTouch *t, long id, float x, float y, double now)
{
    t->now = now;
    SkyrimTouchFinger *f = finger(t, id);
    if (!f) return;
    SkyrimTouch_Move(t, id, x, y, now);
    finger_end(t, f, 0);
}

void SkyrimTouch_Cancel(SkyrimTouch *t, long id, double now)
{
    t->now = now;
    SkyrimTouchFinger *f = finger(t, id);
    if (f) finger_end(t, f, 1);
}

void SkyrimTouch_CancelAll(SkyrimTouch *t, double now)
{
    for (int i = 0; i < ST_MAX_TOUCHES; ++i)
        if (t->f[i].active) SkyrimTouch_Cancel(t, t->f[i].id, now);
    memset(t->press_until, 0, sizeof t->press_until);
    t->trig_until[0] = t->trig_until[1] = 0;
    t->step_n = 0;
    t->look_vx = t->look_vy = t->look_acc_x = t->look_acc_y = 0;
}

void SkyrimTouch_ReleaseKeys(SkyrimTouch *t)
{
    for (int i = 0; i < 3; ++i)
        if (t->key_up_sc[i]) {
            if (t->keyq_n < ST_KEYQ) { t->keyq_sc[t->keyq_n] = t->key_up_sc[i]; t->keyq_down[t->keyq_n] = 0; t->keyq_n++; }
            t->key_up_sc[i] = 0;
        }
}

void SkyrimTouch_SetPadConnected(SkyrimTouch *t, int connected)
{
    connected = !!connected;
    if (connected == t->pad_connected) return;
    t->pad_connected = connected;
    if (connected) {
        SkyrimTouch_CancelAll(t, t->now);
        t->hidden = 1; t->tray_open = t->slider_open = 0;
        SkyrimTouch_Layout(t);
        toast(t, "Controller connected: touch the screen for the touch controls");
    } else {
        memset(&t->phys_pad, 0, sizeof t->phys_pad);
        t->hidden = 0;
        toast(t, "Controller disconnected");
    }
    t->dirty++;
}

void SkyrimTouch_SetPhysicalPad(SkyrimTouch *t, const SkyrimPad *p)
{
    if (p) t->phys_pad = *p; else memset(&t->phys_pad, 0, sizeof t->phys_pad);
}

const SkyrimPad *SkyrimTouch_Pad(const SkyrimTouch *t) { return &t->out; }

static int16_t thumb(float v)
{
    if (!(v == v)) return 0;
    if (v <= -1) return -32768;
    if (v >= 1) return 32767;
    return (int16_t)lroundf(v * 32767.0f);
}

static int16_t bigger(int16_t a, int16_t b) { return abs(b) > abs(a) ? b : a; }

static void hold_progress(SkyrimTouch *t)
{
    int save_held = 0;
    for (int i = 0; i < ST_MAX_TOUCHES; ++i) {
        SkyrimTouchFinger *f = &t->f[i];
        if (f->active && f->owner == ST_OWN_BUTTON && f->button == ST_SAVE && !f->cancelled && !f->hold_done) save_held = 1;
    }
    for (int i = 0; i < ST_MAX_TOUCHES; ++i) {
        SkyrimTouchFinger *f = &t->f[i];
        if (!f->active || f->owner != ST_OWN_BUTTON || f->cancelled || f->hold_done) continue;
        SkyrimTouchButton *b = &t->b[f->button];
        double held = t->now - f->t0;
        if (b->kind == ST_KIND_QUICK) {
            if (f->button == ST_LOAD && save_held) {       /* SAVE wins a tie */
                f->cancelled = 1; b->ring = 0; b->held = 0; t->dirty++;
                continue;
            }
            float ring = (float)clampf((float)(held / ST_QUICK_HOLD), 0, 1);
            if (ring != b->ring) { b->ring = ring; t->dirty++; }
            if (held >= ST_QUICK_HOLD) {
                f->hold_done = 1; b->ring = 0;
                key_tap(t, f->button == ST_SAVE ? ST_KEY_F5 : ST_KEY_F9);
                toast(t, f->button == ST_SAVE ? "Quick save" : "Quick load");
                t->haptic = 2;
                if (f->button == ST_SAVE) save_held = 0;
            }
        } else if (b->kind == ST_KIND_MENU || (b->kind == ST_KIND_TRAY &&
                   (f->button == ST_T_LOOK || f->button == ST_T_OPACITY || f->button == ST_T_FPS))) {
            float ring = held < 0.1 ? 0 : clampf((float)((held - 0.1) / (ST_MENU_HOLD - 0.1)), 0, 1);
            if (ring != b->ring) { b->ring = ring; t->dirty++; }
            if (held >= ST_MENU_HOLD) {
                f->hold_done = 1; b->ring = 0;
                if (b->kind == ST_KIND_MENU) {
                    t->tray_open = !t->tray_open; t->slider_open = 0;
                    SkyrimTouch_Layout(t); t->haptic = 2;
                } else
                    tray_hold(t, f->button);
            }
        }
    }
}

void SkyrimTouch_Tick(SkyrimTouch *t, double now, float gyro_yaw, float gyro_pitch)
{
    double dt = t->last_tick > 0 ? now - t->last_tick : 1.0 / 60;
    if (dt <= 0) dt = 1e-3;
    if (dt > 0.1) dt = 0.1;
    t->last_tick = now; t->now = now;

    hold_progress(t);

    /* MENUS: a swipe held after its step repeats. */
    for (int i = 0; i < ST_MAX_TOUCHES; ++i) {
        SkyrimTouchFinger *f = &t->f[i];
        if (f->active && f->owner == ST_OWN_FREE && f->swiped && !f->dragging && now >= f->next_repeat) {
            pulse(t, (uint16_t)f->dir_bits, ST_DPAD_PULSE);
            f->next_repeat = now + ST_REPEAT_NEXT;
        }
    }
    /* SAVE / LOAD taps' d-pad steps (and A), in order: one a tick, and the
     * rest kept at least ST_STEP_NEXT behind it, so a late tick never merges
     * two steps into one press (or presses A with the d-pad still down). */
    if (t->step_n > 0 && now >= t->step_at[0]) {
        pulse(t, t->step_bits[0], t->step_bits[0] == ST_PAD_A ? ST_MIN_PRESS : ST_DPAD_PULSE);
        memmove(t->step_at, t->step_at + 1, sizeof t->step_at[0] * (size_t)(t->step_n - 1));
        memmove(t->step_bits, t->step_bits + 1, sizeof t->step_bits[0] * (size_t)(t->step_n - 1));
        t->step_n--;
        if (t->step_n > 0 && t->step_at[0] < now + ST_STEP_NEXT) {
            double late = now + ST_STEP_NEXT - t->step_at[0];
            for (int i = 0; i < t->step_n; ++i) t->step_at[i] += late;
        }
    }
    /* Keys let go. */
    for (int i = 0; i < 3; ++i)
        if (t->key_up_sc[i] && now >= t->key_up_at[i] && t->keyq_n < ST_KEYQ) {
            t->keyq_sc[t->keyq_n] = t->key_up_sc[i]; t->keyq_down[t->keyq_n] = 0; t->keyq_n++;
            t->key_up_sc[i] = 0;
        }

    /* The pad from the touches. */
    SkyrimPad p; memset(&p, 0, sizeof p);
    int any_down = 0, look_down = 0;
    for (int i = 0; i < ST_MAX_TOUCHES; ++i) {
        SkyrimTouchFinger *f = &t->f[i];
        if (!f->active || f->owner == ST_OWN_SWALLOW) continue;
        any_down = 1;
        if (f->owner == ST_OWN_LOOK) look_down = 1;
        if (f->owner != ST_OWN_BUTTON) continue;
        SkyrimTouchButton *b = &t->b[f->button];
        if (b->looks) look_down = 1;
        if (b->kind == ST_KIND_PAD) p.buttons |= b->bits;
        else if (b->kind == ST_KIND_TRIGGER) { if (b->trigger) p.rt = 255; else p.lt = 255; }
    }
    for (int i = 0; i < 16; ++i) if (t->press_until[i] > now) p.buttons |= (uint16_t)(1u << i);
    if (t->trig_until[0] > now) p.lt = 255;
    if (t->trig_until[1] > now) p.rt = 255;
    float lx = t->layout == ST_LAYOUT_MENUS ? t->menu_lx : t->stick_x;
    float ly = t->layout == ST_LAYOUT_MENUS ? t->menu_ly : t->stick_y;
    p.lx = thumb(lx); p.ly = thumb(ly);

    /* The look: drags, and the gyro when it's on. */
    if (t->layout == ST_LAYOUT_PLAY && (t->gyro == ST_GYRO_ALWAYS || (t->gyro == ST_GYRO_TOUCH && any_down))) {
        float k = GYRO_PT_PER_RAD * sens_steps[t->sens_step];
        t->look_acc_x += gyro_yaw * k;
        t->look_acc_y -= gyro_pitch * k;
        if (gyro_yaw != 0 || gyro_pitch != 0) look_down = 1;
    }
    if (t->look_source == ST_LOOK_MOUSE) {
        float mx = t->look_acc_x * t->mouse_per_pt + t->mouse_rem_x, my = t->look_acc_y * t->mouse_per_pt + t->mouse_rem_y;
        int ix = (int)mx, iy = (int)my;
        t->mouse_rem_x = mx - (float)ix; t->mouse_rem_y = my - (float)iy;
        t->mouse_dx += ix; t->mouse_dy += iy;
        t->look_vx = t->look_vy = 0;
    } else {
        float vx = (float)(t->look_acc_x / dt), vy = (float)(t->look_acc_y / dt);
        float a = 1.0f - expf(-(float)dt / LOOK_TAU);
        t->look_vx += (vx - t->look_vx) * a;
        t->look_vy += (vy - t->look_vy) * a;
        if (!look_down && fabsf(t->look_vx) + fabsf(t->look_vy) < 5.0f) t->look_vx = t->look_vy = 0;
        float m = hypotf(t->look_vx, t->look_vy) / t->look_full;
        if (m > 0.02f) {
            float out = t->look_dz + (1.0f - t->look_dz) * (m > 1 ? 1 : m);
            float ux = t->look_vx / (m * t->look_full), uy = t->look_vy / (m * t->look_full);
            p.rx = thumb(ux * out);
            p.ry = thumb(-uy * out);  /* a drag up looks up */
        }
    }
    t->look_acc_x = t->look_acc_y = 0;
    t->touch_pad = p;

    /* Merge a real controller. */
    SkyrimPad o = p;
    if (t->pad_connected) {
        const SkyrimPad *q = &t->phys_pad;
        o.buttons |= q->buttons;
        if (q->lt > o.lt) o.lt = q->lt;
        if (q->rt > o.rt) o.rt = q->rt;
        o.lx = bigger(o.lx, q->lx); o.ly = bigger(o.ly, q->ly);
        o.rx = bigger(o.rx, q->rx); o.ry = bigger(o.ry, q->ry);
    }
    t->out = o;

    /* Lit buttons follow the pad bits they send. */
    if (t->toast[0] && now >= t->toast_until) { t->toast[0] = 0; t->dirty++; }

    /* The FPS readout: game frames shown per second. */
    if (t->fps_t0 <= 0) { t->fps_t0 = now; t->fps_frames = atomic_load_explicit(&st_presents, memory_order_relaxed); }
    else if (now - t->fps_t0 >= 1.0) {
        unsigned n = atomic_load_explicit(&st_presents, memory_order_relaxed);
        float v = (float)((double)(n - t->fps_frames) / (now - t->fps_t0));
        t->fps_frames = n; t->fps_t0 = now;
        if (v != t->fps_value) { t->fps_value = v; if (t->fps_shown) t->dirty++; }
    }
}
