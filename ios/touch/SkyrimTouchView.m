/* Skyrim touch controls for iOS (Added, iOS): the UIKit view.
 *
 * Takes every touch over the game (the SDL view under it gets none), feeds
 * them to the C core (SkyrimTouch.c), ticks it from a display link and draws
 * the buttons it lays out. Each tick the core's pad goes to the driver
 * through SkyrimTouchBridge (the XInput pad file), its keys (F5, F9, Esc) and
 * mouse counts as SDL events. A real controller (GameController framework)
 * hides the overlay until the next touch and is merged into the same pad.
 * The tray's KEYS shows SDL's iOS keyboard, whose keys go to the game as
 * SDL key events. Settings are kept in NSUserDefaults. */
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#import <CoreMotion/CoreMotion.h>
#import <GameController/GameController.h>
#include <SDL.h>
#include <SDL_syswm.h>
#include <stdlib.h>
#include <string.h>
#include "SkyrimTouch.h"
#include "SkyrimTouchBridge.h"
#include "SkyrimTouchView.h"

static SkyrimTouch g_touch;
static int g_prepared;
static SDL_Window *g_window;
/* The UIWindow SDL made. SDL swaps its root view controller's view when the
 * game's Vulkan surface is made (SDL_Metal_CreateView: the old view leaves
 * the window), so each frame puts the overlay back on top of whichever view
 * is the root now. */
static UIWindow *g_uiwindow;

static NSString *const kLookStep = @"iosTouchLookStep";
static NSString *const kSensStep = @"iosTouchGyroSens";
static NSString *const kGyro = @"iosTouchGyro";
static NSString *const kOpacity = @"iosTouchOpacity";
static NSString *const kMaxFps = @"iosTouchMaxFps";
static NSString *const kShowFps = @"iosTouchShowFps";

static void load_settings(SkyrimTouch *t)
{
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
    if ([d objectForKey:kLookStep]) t->look_step = (int)[d integerForKey:kLookStep];
    if ([d objectForKey:kSensStep]) t->sens_step = (int)[d integerForKey:kSensStep];
    if ([d objectForKey:kGyro]) t->gyro = (int)[d integerForKey:kGyro];
    if ([d objectForKey:kOpacity]) t->opacity = [d floatForKey:kOpacity];
    t->fps120 = [d integerForKey:kMaxFps] == 120;
    t->fps_shown = [d boolForKey:kShowFps];
    SkyrimTouch_ApplySettings(t);
}

static void save_settings(const SkyrimTouch *t)
{
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
    [d setInteger:t->look_step forKey:kLookStep];
    [d setInteger:t->sens_step forKey:kSensStep];
    [d setInteger:t->gyro forKey:kGyro];
    [d setFloat:t->opacity forKey:kOpacity];
    [d setInteger:t->fps120 ? 120 : 60 forKey:kMaxFps];
    [d setBool:t->fps_shown forKey:kShowFps];
}

int SkyrimTouchView_Prepare(void)
{
    const char *off = getenv("SE64_TOUCH");
    if (off && !strcmp(off, "0")) {
        fprintf(stderr, "ios_touch off (SE64_TOUCH=0)\n");
        return 0;
    }
    char path[1024];
    const char *given = getenv("SE64_INPUT_SHM");
    if (given && *given)
        snprintf(path, sizeof path, "%s", given);
    else
        snprintf(path, sizeof path, "%s/se64-touch-pad.bin", NSTemporaryDirectory().UTF8String);
    if (!SkyrimTouchBridge_Open(path)) {
        fprintf(stderr, "ios_touch pad file %s could not be made: touch controls off\n", path);
        return 0;
    }
    setenv("SE64_INPUT_SHM", path, 1);
    NSInteger fps = [[NSUserDefaults standardUserDefaults] integerForKey:kMaxFps];
    setenv("DXVK_FRAME_RATE", fps == 120 ? "120" : "60", 0);
    g_prepared = 1;
    fprintf(stderr, "ios_touch on: pad %s, DXVK_FRAME_RATE=%s\n", path, getenv("DXVK_FRAME_RATE"));
    return 1;
}

@interface SkyrimTouchView : UIView
@end

@implementation SkyrimTouchView {
    CADisplayLink *_link;
    CMMotionManager *_motion;
    double _lastMotion;
    unsigned _drawn;
    UIImpactFeedbackGenerator *_tick;
    UINotificationFeedbackGenerator *_success;
    int _windowId;
}

- (instancetype)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (!self) return nil;
    self.opaque = NO;
    self.backgroundColor = UIColor.clearColor;
    self.multipleTouchEnabled = YES;
    self.contentMode = UIViewContentModeRedraw;
    self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    _tick = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
    _success = [[UINotificationFeedbackGenerator alloc] init];
    _motion = [[CMMotionManager alloc] init];
    _motion.deviceMotionUpdateInterval = 1.0 / 120;
    _link = [CADisplayLink displayLinkWithTarget:self selector:@selector(frame:)];
    if (@available(iOS 15.0, *))
        _link.preferredFrameRateRange = CAFrameRateRangeMake(60, 120, 60);
    [_link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    [nc addObserver:self selector:@selector(padsChanged) name:GCControllerDidConnectNotification object:nil];
    [nc addObserver:self selector:@selector(padsChanged) name:GCControllerDidDisconnectNotification object:nil];
    [nc addObserver:self selector:@selector(resign) name:UIApplicationWillResignActiveNotification object:nil];
    [self padsChanged];
    return self;
}

- (UIView *)hitTest:(CGPoint)point withEvent:(UIEvent *)event
{
    return [self pointInside:point withEvent:event] ? self : nil;
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    UIEdgeInsets s = self.safeAreaInsets;
    CGSize z = self.bounds.size;
    SkyrimTouch_SetScreen(&g_touch, (float)z.width, (float)z.height, (float)s.left, (float)s.top, (float)s.right, (float)s.bottom);
    [self setNeedsDisplay];
}

- (void)safeAreaInsetsDidChange { [super safeAreaInsetsDidChange]; [self setNeedsLayout]; }

- (GCController *)pad
{
    for (GCController *c in GCController.controllers)
        if (c.extendedGamepad) return c;
    return nil;
}

- (void)padsChanged { SkyrimTouch_SetPadConnected(&g_touch, [self pad] != nil); [self setNeedsDisplay]; }

- (void)resign
{
    SkyrimTouch_CancelAll(&g_touch, CACurrentMediaTime());
    SkyrimTouch_ReleaseKeys(&g_touch);
    SkyrimTouch_SetPhysicalPad(&g_touch, NULL);
    SkyrimTouch_Tick(&g_touch, CACurrentMediaTime(), 0, 0);
    [self publish];
    [self sendKeys];
}

/* ---- touches ---- */

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    for (UITouch *t in touches) {
        CGPoint p = [t locationInView:self];
        SkyrimTouch_Down(&g_touch, (long)(uintptr_t)(__bridge void *)t, (float)p.x, (float)p.y, t.timestamp);
    }
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    for (UITouch *t in touches) {
        NSArray<UITouch *> *all = [event coalescedTouchesForTouch:t];
        if (!all.count) all = @[ t ];
        for (UITouch *c in all) {
            CGPoint p = [c locationInView:self];
            SkyrimTouch_Move(&g_touch, (long)(uintptr_t)(__bridge void *)t, (float)p.x, (float)p.y, c.timestamp);
        }
    }
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    for (UITouch *t in touches) {
        CGPoint p = [t locationInView:self];
        SkyrimTouch_Up(&g_touch, (long)(uintptr_t)(__bridge void *)t, (float)p.x, (float)p.y, t.timestamp);
    }
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    for (UITouch *t in touches)
        SkyrimTouch_Cancel(&g_touch, (long)(uintptr_t)(__bridge void *)t, t.timestamp);
}

/* ---- each frame ---- */

static int16_t axis(float v)
{
    if (v >= 1) return 32767;
    if (v <= -1) return -32768;
    return (int16_t)lroundf(v * 32767.0f);
}

- (void)readPad
{
    GCController *c = [self pad];
    GCExtendedGamepad *g = c.extendedGamepad;
    if (!g) { SkyrimTouch_SetPhysicalPad(&g_touch, NULL); return; }
    SkyrimPad p;
    memset(&p, 0, sizeof p);
    if (g.buttonA.pressed) p.buttons |= ST_PAD_A;
    if (g.buttonB.pressed) p.buttons |= ST_PAD_B;
    if (g.buttonX.pressed) p.buttons |= ST_PAD_X;
    if (g.buttonY.pressed) p.buttons |= ST_PAD_Y;
    if (g.leftShoulder.pressed) p.buttons |= ST_PAD_LB;
    if (g.rightShoulder.pressed) p.buttons |= ST_PAD_RB;
    if (g.dpad.up.pressed) p.buttons |= ST_PAD_DUP;
    if (g.dpad.down.pressed) p.buttons |= ST_PAD_DDOWN;
    if (g.dpad.left.pressed) p.buttons |= ST_PAD_DLEFT;
    if (g.dpad.right.pressed) p.buttons |= ST_PAD_DRIGHT;
    if (g.buttonMenu.pressed) p.buttons |= ST_PAD_START;
    if (g.buttonOptions.pressed) p.buttons |= ST_PAD_BACK;
    if (g.leftThumbstickButton.pressed) p.buttons |= ST_PAD_L3;
    if (g.rightThumbstickButton.pressed) p.buttons |= ST_PAD_R3;
    p.lt = (uint8_t)lroundf(g.leftTrigger.value * 255.0f);
    p.rt = (uint8_t)lroundf(g.rightTrigger.value * 255.0f);
    p.lx = axis(g.leftThumbstick.xAxis.value); p.ly = axis(g.leftThumbstick.yAxis.value);
    p.rx = axis(g.rightThumbstick.xAxis.value); p.ry = axis(g.rightThumbstick.yAxis.value);
    SkyrimTouch_SetPhysicalPad(&g_touch, &p);
}

/* Radians turned since the last frame: yaw about the world's up (+ = right),
 * pitch about the screen's left-right axis (+ = the top edge toward you: look up). */
- (void)gyroYaw:(float *)yaw pitch:(float *)pitch now:(double)now
{
    *yaw = *pitch = 0;
    int want = g_touch.gyro != ST_GYRO_OFF && _motion.deviceMotionAvailable;
    if (want && !_motion.deviceMotionActive) { [_motion startDeviceMotionUpdates]; _lastMotion = 0; }
    if (!want && _motion.deviceMotionActive) [_motion stopDeviceMotionUpdates];
    CMDeviceMotion *m = _motion.deviceMotion;
    if (!want || !m) return;
    double dt = _lastMotion > 0 ? now - _lastMotion : 0;
    _lastMotion = now;
    if (dt <= 0 || dt > 0.1) return;
    CMRotationRate r = m.rotationRate;
    CMAcceleration gr = m.gravity;
    double gl = sqrt(gr.x * gr.x + gr.y * gr.y + gr.z * gr.z);
    if (gl < 0.1) return;
    /* Screen right in the device's axes (portrait: x right, y up). */
    double rx = 1, ry = 0;
    UIInterfaceOrientation o = UIInterfaceOrientationLandscapeRight;
    if (@available(iOS 13.0, *)) o = self.window.windowScene.interfaceOrientation;
    if (o == UIInterfaceOrientationLandscapeRight) { rx = 0; ry = -1; }
    else if (o == UIInterfaceOrientationLandscapeLeft) { rx = 0; ry = 1; }
    else if (o == UIInterfaceOrientationPortraitUpsideDown) { rx = -1; ry = 0; }
    *yaw = (float)((r.x * gr.x + r.y * gr.y + r.z * gr.z) / gl * dt);
    *pitch = (float)((r.x * rx + r.y * ry) * dt);
}

- (void)publish
{
    int w = 0, h = 0;
    if (g_window) SDL_GetWindowSizeInPixels(g_window, &w, &h);
    SkyrimTouchBridge_Publish(SkyrimTouch_Pad(&g_touch), w / 2, h / 2);
}

/* The core's keys as SDL key events (the driver's DirectInput keyboard). */
- (void)sendKeys
{
    int sc, down;
    while (SkyrimTouch_PopKey(&g_touch, &sc, &down)) {
        SDL_Event e;
        memset(&e, 0, sizeof e);
        e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
        e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
        e.key.windowID = g_window ? SDL_GetWindowID(g_window) : 0;
        e.key.keysym.scancode = (SDL_Scancode)sc;
        e.key.keysym.sym = SDL_GetKeyFromScancode((SDL_Scancode)sc);
        e.key.timestamp = SDL_GetTicks();
        SDL_PushEvent(&e);
    }
}

- (void)frame:(CADisplayLink *)link
{
    double now = CACurrentMediaTime();
    UIView *host = g_uiwindow.rootViewController.view ?: g_uiwindow;
    if (host && (self.superview != host || host.subviews.lastObject != self)) {
        if (self.superview != host) {
            SkyrimTouch_CancelAll(&g_touch, now);   /* touches on the old view are lost */
            self.frame = host.bounds;
            fprintf(stderr, "ios_touch overlay moved onto %s\n", NSStringFromClass([host class]).UTF8String);
        }
        [host addSubview:self];                     /* also brings it to the front */
        [self setNeedsLayout];
    }
    [self readPad];
    float yaw, pitch;
    [self gyroYaw:&yaw pitch:&pitch now:now];
    SkyrimTouch_Tick(&g_touch, now, yaw, pitch);
    [self publish];

    [self sendKeys];
    /* The tray's KEYS: SDL's own iOS keyboard. Its keys come in as SDL key
     * events (letters, digits, Return, Backspace; shift for capitals), which
     * the driver's DirectInput keyboard reads, as the game's text boxes do. */
    if (g_touch.keyboard_toggle) {
        g_touch.keyboard_toggle = 0;
        /* By whether the keyboard is up, not SDL_IsTextInputActive(): SDL's
         * video start-up turns text input on (without the keyboard), so that
         * would read "on" at first and the first tap would only turn it off. */
        int up = g_window && SDL_IsScreenKeyboardShown(g_window);
        if (up) SDL_StopTextInput(); else SDL_StartTextInput();
        fprintf(stderr, "ios_touch keyboard %s\n", up ? "off" : "asked for");
    }
    int kb = g_window && SDL_IsScreenKeyboardShown(g_window);
    if (kb != g_touch.keyboard_shown) { g_touch.keyboard_shown = kb; g_touch.dirty++; }
    int dx, dy;
    if (SkyrimTouch_PopMouse(&g_touch, &dx, &dy)) {
        SDL_Event e;
        memset(&e, 0, sizeof e);
        e.type = SDL_MOUSEMOTION;
        e.motion.windowID = g_window ? SDL_GetWindowID(g_window) : 0;
        e.motion.xrel = dx; e.motion.yrel = dy;
        e.motion.timestamp = SDL_GetTicks();
        SDL_PushEvent(&e);
    }
    if (g_touch.haptic == 2) [_success notificationOccurred:UINotificationFeedbackTypeSuccess];
    else if (g_touch.haptic == 1) [_tick impactOccurred];
    g_touch.haptic = 0;
    if (g_touch.settings_dirty) { g_touch.settings_dirty = 0; save_settings(&g_touch); }
    if (g_touch.dirty != _drawn) { _drawn = g_touch.dirty; [self setNeedsDisplay]; }
}

/* ---- drawing ---- */

static UIColor *gold(CGFloat a) { return [UIColor colorWithRed:1 green:0.75 blue:0.24 alpha:a]; }

- (void)drawLabel:(NSString *)text at:(CGPoint)c radius:(CGFloat)r alpha:(CGFloat)a
{
    NSArray *lines = [text componentsSeparatedByString:@"\n"];
    NSUInteger longest = 1;
    for (NSString *l in lines) longest = MAX(longest, l.length);
    CGFloat size = MIN(r * 0.55, (r * 1.7) / (0.62 * longest));
    if (lines.count > 1) size = MIN(size, r * 0.42);
    /* Wide letters (W, M) beat the estimate: measure, and shrink so no word wraps. */
    CGFloat widest = 0;
    for (NSString *l in lines)
        widest = MAX(widest, [l sizeWithAttributes:@{ NSFontAttributeName: [UIFont systemFontOfSize:size weight:UIFontWeightBold] }].width);
    if (widest > r * 1.7) size *= r * 1.7 / widest;
    NSMutableParagraphStyle *ps = [[NSMutableParagraphStyle alloc] init];
    ps.alignment = NSTextAlignmentCenter;
    NSDictionary *at = @{ NSFontAttributeName: [UIFont systemFontOfSize:size weight:UIFontWeightBold],
                          NSForegroundColorAttributeName: [UIColor colorWithWhite:1 alpha:a],
                          NSParagraphStyleAttributeName: ps };
    CGSize box = [text boundingRectWithSize:CGSizeMake(r * 2, r * 2) options:NSStringDrawingUsesLineFragmentOrigin attributes:at context:nil].size;
    [text drawInRect:CGRectMake(c.x - r, c.y - box.height / 2, r * 2, box.height) withAttributes:at];
}

- (void)drawButton:(const SkyrimTouchButton *)b lit:(BOOL)lit alpha:(CGFloat)a
{
    CGRect rc = CGRectMake(b->x - b->r, b->y - b->r, b->r * 2, b->r * 2);
    UIBezierPath *c = [UIBezierPath bezierPathWithOvalInRect:rc];
    [(lit ? gold(0.45 * a) : [UIColor colorWithWhite:0 alpha:0.35 * a]) setFill];
    [c fill];
    c.lineWidth = 1.5;
    [(lit ? gold(a) : [UIColor colorWithWhite:1 alpha:0.45 * a]) setStroke];
    [c stroke];
    if (b->ring > 0) {
        UIBezierPath *ring = [UIBezierPath bezierPathWithArcCenter:CGPointMake(b->x, b->y) radius:b->r + 3
            startAngle:-M_PI_2 endAngle:-M_PI_2 + 2 * M_PI * b->ring clockwise:YES];
        ring.lineWidth = 3;
        [gold(a) setStroke];
        [ring stroke];
    }
    [self drawLabel:[NSString stringWithUTF8String:b->label] at:CGPointMake(b->x, b->y) radius:b->r alpha:a];
}

- (void)drawToast:(NSString *)text
{
    NSDictionary *at = @{ NSFontAttributeName: [UIFont systemFontOfSize:15 weight:UIFontWeightSemibold],
                          NSForegroundColorAttributeName: UIColor.whiteColor };
    CGSize s = [text sizeWithAttributes:at];
    CGRect box = CGRectMake((self.bounds.size.width - s.width) / 2 - 14, g_touch.inset_t + 70, s.width + 28, s.height + 12);
    [[UIColor colorWithWhite:0 alpha:0.7] setFill];
    [[UIBezierPath bezierPathWithRoundedRect:box cornerRadius:box.size.height / 2] fill];
    [text drawAtPoint:CGPointMake(box.origin.x + 14, box.origin.y + 6) withAttributes:at];
}

- (void)drawRect:(CGRect)rect
{
    SkyrimTouch *t = &g_touch;
    if (t->toast[0]) [self drawToast:[NSString stringWithUTF8String:t->toast]];
    if (t->hidden) return;
    CGFloat a = t->opacity;
    const SkyrimPad *pad = SkyrimTouch_Pad(t);

    /* The stick, where the thumb landed. */
    if (t->stick_finger >= 0) {
        CGFloat r = t->stick_r;
        UIBezierPath *base = [UIBezierPath bezierPathWithOvalInRect:CGRectMake(t->stick_cx - r, t->stick_cy - r, 2 * r, 2 * r)];
        [[UIColor colorWithWhite:0 alpha:0.25 * a] setFill]; [base fill];
        base.lineWidth = 1.5; [[UIColor colorWithWhite:1 alpha:0.4 * a] setStroke]; [base stroke];
        CGFloat kx = t->stick_cx + t->stick_x * r, ky = t->stick_cy - t->stick_y * r, kr = r * 0.42;
        UIBezierPath *knob = [UIBezierPath bezierPathWithOvalInRect:CGRectMake(kx - kr, ky - kr, 2 * kr, 2 * kr)];
        [[UIColor colorWithWhite:1 alpha:0.45 * a] setFill]; [knob fill];
    }
    if (t->layout == ST_LAYOUT_MENUS) {
        NSString *hint = @"Swipe: move   Tap: select   Hold and drag: stick";
        NSDictionary *at = @{ NSFontAttributeName: [UIFont systemFontOfSize:13 weight:UIFontWeightMedium],
                              NSForegroundColorAttributeName: [UIColor colorWithWhite:1 alpha:0.6 * a] };
        [hint drawAtPoint:CGPointMake(t->inset_l + 16, t->h - t->inset_b - 30) withAttributes:at];
    }
    if (t->tray_open) {
        const SkyrimTouchButton *l = &t->b[ST_T_LOOK], *r = &t->b[ST_T_KEYS];
        CGRect box = CGRectMake(l->x - l->r - 8, l->y - l->r - 8, r->x - l->x + l->r + r->r + 16, l->r * 2 + 16);
        [[UIColor colorWithWhite:0.08 alpha:0.85] setFill];
        [[UIBezierPath bezierPathWithRoundedRect:box cornerRadius:16] fill];
    }
    for (int i = 0; i < ST_BUTTON_COUNT; ++i) {
        const SkyrimTouchButton *b = &t->b[i];
        if (!b->shown) continue;
        BOOL tray = b->kind == ST_KIND_TRAY;
        BOOL lit = b->held;
        if (b->kind == ST_KIND_PAD && (pad->buttons & b->bits)) lit = YES;
        if (b->kind == ST_KIND_TRIGGER && (b->trigger ? pad->rt : pad->lt) > 0) lit = YES;
        if (i == ST_MODE && t->layout == ST_LAYOUT_MENUS) lit = YES;
        if (i == ST_MENU && t->tray_open) lit = YES;
        if (i == ST_T_FPS && t->fps_shown) lit = YES;
        if (i == ST_T_KEYS && t->keyboard_shown) lit = YES;
        if (i == ST_T_OPACITY && t->slider_open) lit = YES;
        if (i == ST_T_GYRO && t->gyro != ST_GYRO_OFF) lit = YES;
        /* OPACITY: every control follows it, MENU too; the tray's rows stay at full. */
        [self drawButton:b lit:lit alpha:tray ? 1.0 : a];
    }
    if (t->slider_open) {
        CGRect track = CGRectMake(t->slider_x, t->slider_y - 3, t->slider_w, 6);
        CGRect panel = CGRectInset(track, -14, -16);
        [[UIColor colorWithWhite:0.08 alpha:0.85] setFill];
        [[UIBezierPath bezierPathWithRoundedRect:panel cornerRadius:14] fill];
        [[UIColor colorWithWhite:1 alpha:0.3] setFill];
        [[UIBezierPath bezierPathWithRoundedRect:track cornerRadius:3] fill];
        CGFloat kx = t->slider_x + t->slider_w * (t->opacity - 0.2f) / 0.8f;
        [gold(1) setFill];
        [[UIBezierPath bezierPathWithOvalInRect:CGRectMake(kx - 9, t->slider_y - 9, 18, 18)] fill];
    }
    if (t->fps_shown) {
        const SkyrimTouchButton *s = &t->b[ST_SAVE];
        NSString *fps = t->fps_value > 0 ? [NSString stringWithFormat:@"%.1f fps", t->fps_value] : @"-- fps";
        NSDictionary *at = @{ NSFontAttributeName: [UIFont monospacedDigitSystemFontOfSize:12 weight:UIFontWeightSemibold],
                              NSForegroundColorAttributeName: [UIColor colorWithWhite:1 alpha:0.85] };
        CGSize z = [fps sizeWithAttributes:at];
        CGFloat y = t->tray_open ? t->slider_y + 22 : s->y + s->r + 4;
        [fps drawAtPoint:CGPointMake(s->x - z.width / 2, y) withAttributes:at];
    }
}

@end

static SkyrimTouchView *g_view;

void SkyrimTouchView_Attach(void *sdl_window)
{
    if (!g_prepared || g_view)
        return;
    g_window = (SDL_Window *)sdl_window;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(g_window, &info) || info.subsystem != SDL_SYSWM_UIKIT) {
        fprintf(stderr, "ios_touch no UIKit window: %s\n", SDL_GetError());
        return;
    }
    UIWindow *win = info.info.uikit.window;
    g_uiwindow = win;
    UIView *host = win.rootViewController.view ?: win;
    SkyrimTouch_Init(&g_touch);
    load_settings(&g_touch);
    const char *look = getenv("SE64_TOUCH_LOOK");
    if (look && !strcmp(look, "mouse")) g_touch.look_source = ST_LOOK_MOUSE;
    const char *menu = getenv("SE64_TOUCH_MENU");
    if (menu && !strcmp(menu, "start")) g_touch.menu_sends_start = 1;
    /* SAVE / LOAD taps: which row of the pause menu's list (d-pad steps from
     * the top) and whether to press A there (se64.env; see SkyrimTouch.h). */
    const char *row = getenv("SE64_TOUCH_SAVE_ROW");
    if (row && *row >= '0' && *row <= '6' && !row[1]) g_touch.save_row = *row - '0';
    row = getenv("SE64_TOUCH_LOAD_ROW");
    if (row && *row >= '0' && *row <= '6' && !row[1]) g_touch.load_row = *row - '0';
    const char *open = getenv("SE64_TOUCH_SAVE_OPEN");
    if (open && !strcmp(open, "1")) g_touch.save_open = 1;
    const char *full = getenv("SE64_TOUCH_LOOK_FULL");
    if (full && atof(full) > 50) g_touch.look_full = (float)atof(full);
    const char *dz = getenv("SE64_TOUCH_LOOK_DZ");
    if (dz && atof(dz) >= 0 && atof(dz) < 0.9) g_touch.look_dz = (float)atof(dz);
    g_view = [[SkyrimTouchView alloc] initWithFrame:host.bounds];
    [host addSubview:g_view];
    [host bringSubviewToFront:g_view];
    fprintf(stderr, "ios_touch overlay on: look %s, menu key %s, SAVE row %d, LOAD row %d, open %d\n",
            g_touch.look_source == ST_LOOK_MOUSE ? "mouse" : "right stick", g_touch.menu_sends_start ? "Start" : "Esc",
            g_touch.save_row, g_touch.load_row, g_touch.save_open);
}

void SkyrimTouchView_Release(void)
{
    if (g_view)
        [g_view resign];
}
