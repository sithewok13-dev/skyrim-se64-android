/* Skyrim touch controls for iOS (Added, iOS): the UIKit view's entry points,
 * for ios/driver/ios_driver_main.c (plain C). */
#ifndef SKYRIM_TOUCH_VIEW_H
#define SKYRIM_TOUCH_VIEW_H
#ifdef __cplusplus
extern "C" {
#endif
/* Before the driver thread starts, after se64.env is read: makes the pad's
 * file and points the driver at it (SE64_INPUT_SHM), and sets the saved frame
 * cap (DXVK_FRAME_RATE, unless se64.env set it). SE64_TOUCH=0 in se64.env
 * turns the touch controls off (the driver then reads a real controller
 * through SDL, as before). Returns 1 when the touch controls are on. */
int SkyrimTouchView_Prepare(void);
/* On the main thread, once the SDL window exists: puts the overlay over the
 * game's view and starts its display link. */
void SkyrimTouchView_Attach(void *sdl_window);
/* On the main thread, as the app goes away (SDL_APP_WILLENTERBACKGROUND):
 * every touch lets go, held keys get their key-ups, and the pad the driver
 * reads goes neutral (a controller's too, until it is read again). */
void SkyrimTouchView_Release(void);
#ifdef __cplusplus
}
#endif
#endif
