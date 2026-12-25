#ifndef SE64_NATIVE_WINDOW_SDL_H
#define SE64_NATIVE_WINDOW_SDL_H
#include "window_geometry64.h"
/* Header stays SDL-free (the driver includes it without SDL flags): event is a const SDL_Event*. */
typedef int(*SeNativeSdlEventSink)(const void*event,void*);
/* Platform owns the SDL window before guest CreateWindow, as in the donor.
 * Current HOST proof is explicitly borderless/software, not game rendering. */
int se_native_sdl_frame(int width,int height,SeWindowFrame64*out);
int se_native_sdl_bind_window(const char*title,int x,int y,int width,int height,int visible,void**out);
int se_native_sdl_visibility(void*window,int*out);
int se_native_sdl_set_visible(void*window,int visible);
int se_native_sdl_foreground(void*window);
int se_native_sdl_focus_state(void*window,int*out);
/* 1 = companion present, 0 = absent, -1 = malformed/failed. */
int se_native_sdl_player_focus(int*out);
int se_native_sdl_player_connected(int*out);
int se_native_sdl_cursor_state(void*window,int*out);
int se_native_sdl_cursor_visible(void*window,int visible);
int se_native_sdl_vk_down(unsigned vk);
int se_native_sdl_inject_key(int scancode,int down);
int se_native_sdl_vk_toggled(unsigned vk);
int se_native_sdl_client_size(void*window,int*width,int*height);
int se_native_sdl_pending_input(int*out);
int se_native_sdl_cursor_position(int*x,int*y);
/* Single platform-owned SDL_PollEvent loop. The sink observes every drained
 * event so input and window/message adapters share one SDL event owner. */
int se_native_sdl_pump_events(SeNativeSdlEventSink,void*);
/* Gate .keys starting on an acquired foreground keyboard (default 1). */
void se_native_sdl_set_keys_ready(int ready);
/* Added (iOS): the app entry hands over the one full-screen SDL_WINDOW_VULKAN
 * window it made on the main thread; se_native_sdl_frame adopts it. */
void se_native_sdl_ios_adopt_window(void*window);
#endif
