/* Skyrim touch controls for iOS (Added, iOS): the bridge into the driver.
 *
 * The driver reads its XInput pad from the 44-byte SeXInputShm64 that it maps
 * from the file named by SE64_INPUT_SHM (engine/input/xinput_shm64.h, the
 * Android overlay's bridge; child_xinput_open in the driver). On iOS the
 * overlay and the driver are one process: the app makes that file in its
 * temporary folder, sets SE64_INPUT_SHM before the driver thread starts, and
 * the overlay writes the pad there each frame (one writer, the main thread). */
#ifndef SKYRIM_TOUCH_BRIDGE_H
#define SKYRIM_TOUCH_BRIDGE_H
#include "SkyrimTouch.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Makes (or reuses) the file, maps it and writes an idle pad. 1 = ready. */
int SkyrimTouchBridge_Open(const char *path);
int SkyrimTouchBridge_Ready(void);
/* The pad, and the cursor the driver's GetCursorPos reports while the bridge
 * is in use (window pixels: the overlay keeps it at the window's centre). */
void SkyrimTouchBridge_Publish(const SkyrimPad *pad, int cursor_x, int cursor_y);
void SkyrimTouchBridge_Close(void);
#ifdef __cplusplus
}
#endif
#endif
