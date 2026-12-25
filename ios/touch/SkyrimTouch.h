/* Skyrim touch controls for iOS (Added, iOS): the C core.
 *
 * Plain C, no UIKit and no SDL, so the Linux unit test drives the same code
 * the phone runs. The UIKit view (SkyrimTouchView.m) feeds it touches in
 * points, ticks it from a display link and draws what it lays out.
 *
 * Skyrim is played with a gamepad, so the overlay is a virtual XInput pad:
 * the core's pad state goes into the driver's XInput bridge (the 44-byte
 * SeXInputShm64 the driver maps from SE64_INPUT_SHM, engine/input/
 * xinput_shm64.h). Quick save / quick load (F5 / F9) and the pause menu (Esc)
 * are keys, which the view sends as SDL key events (the driver's DirectInput
 * keyboard reads them). A tap on SAVE or LOAD opens the game's own pause menu
 * at its SAVE / LOAD row (Esc, then d-pad steps down the list; the rows are
 * SE64_TOUCH_SAVE_ROW / SE64_TOUCH_LOAD_ROW, default 1 and 2), and the next
 * tap opens the Save or Load screen (SE64_TOUCH_SAVE_OPEN=1: at once); only
 * a finished 0.3 s hold quick saves or loads. The look goes in as the right stick (default) or as
 * mouse counts (SE64_TOUCH_LOOK=mouse).
 *
 * Two layouts: PLAY (the game) and MENUS (the game's own menus, driven as a
 * pad: a swipe is a d-pad step, a tap is A, a slow drag is the left stick).
 * The overlay can't see which screen the game shows, so MENUS comes on by
 * itself when a button that opens a menu is pressed (TWEEN, FAVORITES, WAIT,
 * JOURNAL, MENU's tap) and the PLAY / MENUS button at the top switches back. */
#ifndef SKYRIM_TOUCH_H
#define SKYRIM_TOUCH_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* XInput wire bits (XINPUT_GAMEPAD_*). */
#define ST_PAD_DUP 0x0001u
#define ST_PAD_DDOWN 0x0002u
#define ST_PAD_DLEFT 0x0004u
#define ST_PAD_DRIGHT 0x0008u
#define ST_PAD_START 0x0010u
#define ST_PAD_BACK 0x0020u
#define ST_PAD_L3 0x0040u
#define ST_PAD_R3 0x0080u
#define ST_PAD_LB 0x0100u
#define ST_PAD_RB 0x0200u
#define ST_PAD_A 0x1000u
#define ST_PAD_B 0x2000u
#define ST_PAD_X 0x4000u
#define ST_PAD_Y 0x8000u

/* USB HID usage numbers, the same as SDL_Scancode's. */
#define ST_KEY_ESCAPE 41
#define ST_KEY_F5 62
#define ST_KEY_F9 66

typedef struct {
    uint16_t buttons;
    uint8_t lt, rt;              /* 0..255 */
    int16_t lx, ly, rx, ry;      /* XInput: +y is up */
} SkyrimPad;

enum {
    /* PLAY: the right-hand cluster */
    ST_ATTACK, ST_BLOCK, ST_ACTIVATE, ST_JUMP, ST_SHOUT,
    ST_SPRINT, ST_SNEAK, ST_DRAW, ST_VIEW,
    /* PLAY: the top row's menu buttons */
    ST_TWEEN, ST_FAVS, ST_WAIT, ST_JOURNAL,
    /* MENUS: the pad's face buttons and shoulders */
    ST_M_A, ST_M_B, ST_M_X, ST_M_Y, ST_M_LB, ST_M_RB, ST_M_LT, ST_M_RT,
    /* both */
    ST_MODE, ST_SAVE, ST_LOAD, ST_MENU,
    /* MENU's tray */
    ST_T_LOOK, ST_T_SENS, ST_T_GYRO, ST_T_OPACITY, ST_T_FPS, ST_T_KEYS,
    ST_BUTTON_COUNT
};

enum { ST_LAYOUT_PLAY = 0, ST_LAYOUT_MENUS = 1 };
enum { ST_GYRO_OFF = 0, ST_GYRO_TOUCH = 1, ST_GYRO_ALWAYS = 2 };
enum { ST_LOOK_STICK = 0, ST_LOOK_MOUSE = 1 };

/* What a button does. */
enum {
    ST_KIND_PAD,       /* pad bits while held (at least ST_MIN_PRESS) */
    ST_KIND_TRIGGER,   /* LT or RT full while held */
    ST_KIND_QUICK,     /* SAVE / LOAD: tap = the pause menu at SAVE / LOAD, a 0.3 s hold (ring) = quick save / load */
    ST_KIND_MENU,      /* tap = pause menu, 0.45 s hold = the tray */
    ST_KIND_MODE,      /* PLAY <-> MENUS */
    ST_KIND_TRAY       /* tray rows: tap, and 0.45 s hold where it has one */
};

typedef struct {
    float x, y, r;             /* centre and radius, points */
    int shown;
    int kind;
    uint16_t bits;             /* ST_KIND_PAD */
    int trigger;               /* ST_KIND_TRIGGER: 0 = LT, 1 = RT */
    int opens_menu;            /* pressing it switches to MENUS */
    int looks;                 /* a drag on it also looks (the PLAY cluster) */
    char label[24];
    /* live */
    int held;                  /* a finger is on it */
    float ring;                /* hold progress 0..1 (0 = no ring) */
    int dim;
} SkyrimTouchButton;

#define ST_MAX_TOUCHES 12
#define ST_KEYQ 16
#define ST_TOAST_LEN 64

typedef struct {
    long id;
    int active;
    int owner;                 /* ST_OWN_* */
    int button;                /* the button it's on (owner BUTTON) */
    float x0, y0, x, y, lx, ly;/* start, now, last look sample */
    double t0;
    int swiped;                /* MENUS: d-pad steps so far */
    double next_repeat;
    int dir_bits;              /* MENUS: the swipe's d-pad bit */
    int dragging;              /* MENUS: slow drag = left stick */
    float dx0, dy0;            /* MENUS: where the slow drag started */
    int hold_done;             /* hold action fired */
    int cancelled;
} SkyrimTouchFinger;

enum { ST_OWN_NONE, ST_OWN_STICK, ST_OWN_LOOK, ST_OWN_BUTTON, ST_OWN_FREE, ST_OWN_SLIDER, ST_OWN_SWALLOW };

typedef struct {
    /* screen, points */
    float w, h, inset_l, inset_t, inset_r, inset_b, scale;
    /* settings (the view loads and saves them) */
    int look_step;             /* index into the LOOK steps, default 1x */
    int sens_step;             /* 1.0 / 1.5 / 2.0 / 3.0, default 1.5 */
    int gyro;                  /* ST_GYRO_* */
    float opacity;             /* 0.2..1.0 */
    int fps120;                /* FPS 60 / 120 (the next start) */
    int fps_shown;
    int look_source;           /* ST_LOOK_* */
    float look_full;           /* right stick: points/s at full deflection */
    float look_dz;             /* right stick: the game's dead zone, made up */
    float mouse_per_pt;        /* mouse counts per point of drag */
    int menu_sends_start;      /* MENU's tap sends Start instead of Esc */
    /* SAVE / LOAD taps: the game's pause menu (as MENU's tap), then d-pad steps
     * down its list to the SAVE / LOAD row (0 = no steps), then A if *_open. */
    int save_row, load_row, save_open;
    int settings_dirty;        /* the view saves and clears it */
    /* state */
    int layout;
    int hidden;                /* a controller is in use: nothing drawn */
    int pad_connected;
    int tray_open, slider_open;
    int keyboard_toggle;       /* the tray's KEYS was tapped: the view shows / hides the iOS keyboard and clears it */
    int keyboard_shown;        /* the view says whether the iOS keyboard is up (KEYS lit) */
    float slider_x, slider_y, slider_w;
    SkyrimTouchButton b[ST_BUTTON_COUNT];
    SkyrimTouchFinger f[ST_MAX_TOUCHES];
    double now, last_tick;
    /* stick */
    int stick_finger;          /* index into f, -1 = none */
    float stick_cx, stick_cy, stick_r;
    float stick_x, stick_y;    /* -1..1, +y up */
    /* look */
    float look_acc_x, look_acc_y;   /* points since the last tick */
    float look_vx, look_vy;         /* smoothed points per second */
    float mouse_rem_x, mouse_rem_y;
    int mouse_dx, mouse_dy;         /* counts for the view to send */
    /* pad */
    double press_until[16];         /* pad bit index -> minimum release time */
    double trig_until[2];
    SkyrimPad touch_pad, phys_pad, out;
    int menu_stick;                 /* MENUS: finger index of the slow drag */
    float menu_lx, menu_ly;
    /* SAVE / LOAD taps' steps still to come */
    double step_at[8]; uint16_t step_bits[8]; int step_n;
    /* keys */
    int keyq_sc[ST_KEYQ], keyq_down[ST_KEYQ], keyq_n;
    double key_up_at[3]; int key_up_sc[3];
    /* feedback */
    char toast[ST_TOAST_LEN];
    double toast_until;
    int haptic;                     /* 1 tick, 2 success; the view clears it */
    unsigned dirty;                 /* bumped when anything drawn changes */
    unsigned fps_frames; double fps_t0; float fps_value;
} SkyrimTouch;

/* Timing (seconds) and sizes (points). */
#define ST_MIN_PRESS 0.15
#define ST_QUICK_HOLD 0.30
#define ST_MENU_HOLD 0.45
#define ST_SWIPE_MIN 24.0f
#define ST_SWIPE_TIME 0.30
#define ST_TAP_SLOP 12.0f
#define ST_REPEAT_FIRST 0.40
#define ST_REPEAT_NEXT 0.15
#define ST_DPAD_PULSE 0.12
#define ST_STEP_FIRST 0.70           /* SAVE / LOAD tap: the pause menu's first d-pad step */
#define ST_STEP_NEXT 0.25

void SkyrimTouch_Init(SkyrimTouch *t);
/* Screen size and the safe area's insets, points. Lays the buttons out. */
void SkyrimTouch_SetScreen(SkyrimTouch *t, float w, float h, float l, float top, float r, float b);
void SkyrimTouch_Layout(SkyrimTouch *t);
void SkyrimTouch_Down(SkyrimTouch *t, long id, float x, float y, double now);
void SkyrimTouch_Move(SkyrimTouch *t, long id, float x, float y, double now);
void SkyrimTouch_Up(SkyrimTouch *t, long id, float x, float y, double now);
void SkyrimTouch_Cancel(SkyrimTouch *t, long id, double now);
void SkyrimTouch_CancelAll(SkyrimTouch *t, double now);
/* Keys pressed and not yet let go (a SAVE/LOAD hold's F5 / F9, MENU's Esc)
 * are let go now: their key-ups go into the queue (the app going away). */
void SkyrimTouch_ReleaseKeys(SkyrimTouch *t);
/* Once a frame. gyro_yaw / gyro_pitch: radians the phone turned since the
 * last tick (+yaw = turn right, +pitch = tilt up), 0 without a gyro. */
void SkyrimTouch_Tick(SkyrimTouch *t, double now, float gyro_yaw, float gyro_pitch);
/* A real controller: connected or not, and its state each tick. */
void SkyrimTouch_SetPadConnected(SkyrimTouch *t, int connected);
void SkyrimTouch_SetPhysicalPad(SkyrimTouch *t, const SkyrimPad *p);
/* The merged pad (touch + controller) after the last tick. */
const SkyrimPad *SkyrimTouch_Pad(const SkyrimTouch *t);
/* Keys to send, in order. Returns 0 when there are none. */
int SkyrimTouch_PopKey(SkyrimTouch *t, int *scancode, int *down);
/* Mouse counts to send (ST_LOOK_MOUSE). Returns 0 when there are none. */
int SkyrimTouch_PopMouse(SkyrimTouch *t, int *dx, int *dy);
/* A game frame was shown (for the FPS readout); any thread. */
void SkyrimTouch_NotePresent(void);

float SkyrimTouch_LookScale(const SkyrimTouch *t);
float SkyrimTouch_GyroSens(const SkyrimTouch *t);
const char *SkyrimTouch_GyroName(int mode);
/* Settings the view keeps: clamps and lays out again. */
void SkyrimTouch_ApplySettings(SkyrimTouch *t);

#ifdef __cplusplus
}
#endif
#endif
