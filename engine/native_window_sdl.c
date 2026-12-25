#include "native_window_sdl.h"
#include <SDL.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include "player_input_sdl64.h"
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
static SDL_Window*surface_window;
#if defined(__APPLE__) && TARGET_OS_IPHONE
/* Added (iOS): UIKit owns the window. The app entry makes it on the main
 * thread (full screen, SDL_WINDOW_VULKAN, so SDL has loaded MoltenVK) and
 * hands it over; the driver thread never creates, sizes, moves, titles, shows
 * or hides it (UIKit calls off the main thread). The guest's client area is
 * the size it asked for; DXVK scales its back buffer to the CAMetalLayer. */
#define SE64_IOS_SDL64 1
static SDL_Window*ios_window;
static int ios_width,ios_height,ios_visible=1;
void se_native_sdl_ios_adopt_window(void*window){ios_window=window;}
#else
void se_native_sdl_ios_adopt_window(void*window){(void)window;}
#endif
static void close_surface(void){if(surface_window)SDL_DestroyWindow(surface_window);surface_window=NULL;SDL_Quit();}
int se_native_sdl_frame(int width,int height,SeWindowFrame64*out){
 if(!out||width<1||height<1||width>8192||height>8192)return 0;
#ifdef SE64_IOS_SDL64
 if(!surface_window)surface_window=ios_window;
 if(!surface_window){SDL_SetError("no iOS window handed over by the app");goto fail;}
 /* Added (iOS): SDL_GetWindowFlags sets no error, so say what is wrong
  * instead of printing whatever stale SDL error was left from before. */
 if(!(SDL_GetWindowFlags(surface_window)&SDL_WINDOW_VULKAN)){
  SDL_SetError("the iOS window handed over by the app was not made with SDL_WINDOW_VULKAN (flags 0x%x)",(unsigned)SDL_GetWindowFlags(surface_window));goto fail;}
 ios_width=width;ios_height=height;
 *out=(SeWindowFrame64){surface_window,0,0,0,0};return 1;
#endif
 int vulkan=getenv("SE64_NATIVE_VULKAN_WINDOW")!=NULL;
 if(!surface_window){
  if(SDL_InitSubSystem(SDL_INIT_VIDEO))goto fail;
  surface_window=SDL_CreateWindow("SE64 native platform surface",32,32,width,height,SDL_WINDOW_SHOWN|SDL_WINDOW_BORDERLESS|(vulkan?SDL_WINDOW_VULKAN:0));
  if(!surface_window)goto fail;atexit(close_surface);
 }else SDL_SetWindowSize(surface_window,width,height);
 int actual_width,actual_height,top,left,bottom,right;SDL_GetWindowSize(surface_window,&actual_width,&actual_height);
 if(actual_width!=width||actual_height!=height||SDL_GetWindowBordersSize(surface_window,&top,&left,&bottom,&right))goto fail;
 if(!(SDL_GetWindowFlags(surface_window)&SDL_WINDOW_BORDERLESS)||top||left||bottom||right)goto fail;
 if(!!(SDL_GetWindowFlags(surface_window)&SDL_WINDOW_VULKAN)!=vulkan)goto fail;
 SDL_Surface*surface=NULL;
 if(!vulkan){surface=SDL_GetWindowSurface(surface_window);if(!surface||SDL_FillRect(surface,NULL,SDL_MapRGB(surface->format,0,0,0))||SDL_UpdateWindowSurface(surface_window))goto fail;}
 SDL_PumpEvents();
 if(getenv("SE64_CAPTURE_PLATFORM_SURFACE")){
  if(surface&&SDL_SaveBMP(surface,"native-platform-surface.bmp"))fprintf(stderr,"native_surface_capture_failed %s\n",SDL_GetError());
  FILE*f=fopen("native-platform-surface.json","w");if(f){
   fprintf(f,"{\"backend\":\"SDL2\",\"driver\":\"%s\",\"window_id\":%u,\"width\":%d,\"height\":%d,\"left\":%d,\"top\":%d,\"right\":%d,\"bottom\":%d,\"borderless_platform_profile\":true,\"platform_geometry_capture_only\":true,\"game_rendering_verified\":false}\n",SDL_GetCurrentVideoDriver(),SDL_GetWindowID(surface_window),actual_width,actual_height,left,top,right,bottom);fclose(f);
  }
 }
 *out=(SeWindowFrame64){surface_window,left,top,right,bottom};return 1;
fail:fprintf(stderr,"native_SDL_window_failed %s\n",SDL_GetError());return 0;
}

int se_native_sdl_bind_window(const char*title,int x,int y,int width,int height,int visible,void**out){
 SeWindowFrame64 frame;if(!title||!out||!se_native_sdl_frame(width,height,&frame))return 0;
#ifdef SE64_IOS_SDL64
 (void)x;(void)y;ios_visible=!!visible;*out=surface_window;return 1;
#endif
 SDL_SetWindowTitle(surface_window,title);SDL_SetWindowPosition(surface_window,x,y);
 /* Opt-in declared host profile: pointer parked at the desktop's last pixel,
  * outside the bound window, before any show (no synthetic enter/motion). */
 if(getenv("SE64_HOST_POINTER_OUTSIDE")){SDL_Rect d;if(SDL_GetDisplayBounds(0,&d))return 0;int px=d.x+d.w-1,py=d.y+d.h-1;if(px<x+width&&py<y+height)return 0;
  SDL_WarpMouseGlobal(px,py);SDL_PumpEvents();SDL_FlushEvents(SDL_MOUSEMOTION,SDL_MOUSEWHEEL);fprintf(stderr,"native_pointer_outside x=%d y=%d\n",px,py);}
 if(visible)SDL_ShowWindow(surface_window);else SDL_HideWindow(surface_window);SDL_PumpEvents();
 if(strcmp(SDL_GetWindowTitle(surface_window),title))return 0;
 Uint32 flags=SDL_GetWindowFlags(surface_window);if(visible?!(flags&SDL_WINDOW_SHOWN):!(flags&SDL_WINDOW_HIDDEN))return 0;
 *out=surface_window;return 1;
}

int se_native_sdl_visibility(void*window,int*out){
 if(!surface_window||window!=surface_window||!out)return 0;
#ifdef SE64_IOS_SDL64
 *out=ios_visible;return 1;
#endif
 Uint32 flags=SDL_GetWindowFlags(surface_window);if(!(flags&(SDL_WINDOW_SHOWN|SDL_WINDOW_HIDDEN)))return 0;*out=!!(flags&SDL_WINDOW_SHOWN);return 1;
}
static void capture_visible_root(void){
 if(!getenv("SE64_CAPTURE_PLATFORM_ROOT"))return;SDL_Delay(20);
 FILE*in=fopen("xvfb/Xvfb_screen0","rb");if(!in)return;FILE*out=fopen("native-visible-root.xwd","wb");if(!out){fclose(in);return;}
 unsigned char bytes[16384];size_t n,total=0;while((n=fread(bytes,1,sizeof(bytes),in))){total+=n;if(total>32*1024*1024||fwrite(bytes,1,n,out)!=n)break;}fclose(in);fclose(out);
}
int se_native_sdl_set_visible(void*window,int visible){
 if(!surface_window||window!=surface_window||(visible!=0&&visible!=1))return 0;
#ifdef SE64_IOS_SDL64
 ios_visible=visible;return 1;
#endif
 if(visible)SDL_ShowWindow(surface_window);else SDL_HideWindow(surface_window);SDL_PumpEvents();
 int actual;if(!se_native_sdl_visibility(window,&actual)||actual!=visible)return 0;
 if(visible){if(!(SDL_GetWindowFlags(surface_window)&SDL_WINDOW_VULKAN)){SDL_Surface*s=SDL_GetWindowSurface(surface_window);if(!s||SDL_UpdateWindowSurface(surface_window))return 0;}capture_visible_root();}
 return 1;
}

int se_native_sdl_focus_state(void*window,int*out){
 if(!surface_window||window!=surface_window||!out)return 0;
#ifdef SE64_IOS_SDL64
 /* Added (iOS): only the main thread pumps (the app entry's loop); the
  * focus SDL keeps is read as it stands. */
#else
 SDL_PumpEvents();
#endif
 *out=SDL_GetKeyboardFocus()==surface_window;return 1;
}
int se_native_sdl_foreground(void*window){
 int visible;if(!se_native_sdl_visibility(window,&visible)||!visible)return 0;
#ifdef SE64_IOS_SDL64
 return 1; /* the app's only window: in front whenever the app is */
#endif
 SDL_RaiseWindow(surface_window);
 if(SDL_SetWindowInputFocus(surface_window))return 0;
 for(unsigned i=0;i<25;++i){int focused;if(!se_native_sdl_focus_state(window,&focused))return 0;if(focused)return 1;SDL_Delay(2);}return 0;
}

int se_native_sdl_cursor_state(void*window,int*out){
 if(!surface_window||window!=surface_window||!out)return 0;int state=SDL_ShowCursor(SDL_QUERY);if(state<0)return 0;*out=state!=0;return 1;
}
int se_native_sdl_cursor_visible(void*window,int visible){
 if(!surface_window||window!=surface_window||(visible!=0&&visible!=1)||SDL_ShowCursor(visible?SDL_ENABLE:SDL_DISABLE)<0)return 0;
 int actual;return se_native_sdl_cursor_state(window,&actual)&&actual==visible;
}
int se_native_sdl_client_size(void*window,int*width,int*height){
 /* Borderless platform window: the client area is the whole native window. */
 if(!window||!width||!height)return 0;
#ifdef SE64_IOS_SDL64
 if(window!=surface_window)return 0;if(ios_width>0&&ios_height>0){*width=ios_width;*height=ios_height;return 1;}
 SDL_GetWindowSize(window,width,height);return *width>0&&*height>0;
#endif
 int top=0,left=0,bottom=0,right=0;
 if(!(SDL_GetWindowFlags(window)&SDL_WINDOW_BORDERLESS)||SDL_GetWindowBordersSize(window,&top,&left,&bottom,&right)||top||left||bottom||right)return 0;
 SDL_GetWindowSize(window,width,height);return *width>0&&*height>0;
}
int se_native_sdl_pending_input(int*out){
 /* Already-queued SDL events only (no pump) that would be thread input on
  * Windows: quit, key/text, mouse, joystick/controller axis/button/hat/ball,
  * touch, gesture and drop. Window, keymap, clipboard, device add/remove,
  * audio and render events are not window-queue messages here. */
 if(!surface_window||!out)return 0;
 static const Uint32 ranges[][2]={{SDL_QUIT,SDL_QUIT},{SDL_KEYDOWN,SDL_TEXTINPUT},{SDL_MOUSEMOTION,SDL_MOUSEWHEEL},{SDL_JOYAXISMOTION,SDL_JOYBUTTONUP},
  {SDL_CONTROLLERAXISMOTION,SDL_CONTROLLERBUTTONUP},{SDL_FINGERDOWN,SDL_FINGERMOTION},{SDL_DOLLARGESTURE,SDL_MULTIGESTURE},{SDL_DROPFILE,SDL_DROPCOMPLETE}};
 int total=0;for(unsigned i=0;i<sizeof ranges/sizeof*ranges;++i){int n=SDL_PeepEvents(NULL,0,SDL_PEEKEVENT,ranges[i][0],ranges[i][1]);if(n<0)return 0;total+=n;}
 if(total){SDL_Event e[16];int n=SDL_PeepEvents(e,16,SDL_PEEKEVENT,SDL_FIRSTEVENT,SDL_LASTEVENT);fprintf(stderr,"native_queued_events n=%d:",n);
  for(int i=0;i<n;++i){fprintf(stderr," 0x%x",e[i].type);if(e[i].type==SDL_MOUSEMOTION)fprintf(stderr,"(%d,%d,rel%d,%d)",e[i].motion.x,e[i].motion.y,e[i].motion.xrel,e[i].motion.yrel);if(e[i].type==SDL_KEYDOWN||e[i].type==SDL_KEYUP)fprintf(stderr,"(k%d)",(int)e[i].key.keysym.scancode);}fputc('\n',stderr);}
 *out=total;return 1;
}
int se_native_sdl_cursor_position(int*x,int*y){
 if(!surface_window||!x||!y)return 0;SDL_GetGlobalMouseState(x,y);return 1;
}
/* Typed keyboard companion to SE64_INPUT_SHM. A request is immutable and
 * process-bound; it contains balanced ordinary SDL key transitions, never
 * WM_CHAR or guest memory patches. XInput's 44-byte v2 wire is untouched.
 * Only the existing SDL event owner calls this provider. No file => no work. */
#define SE_NATIVE_KEYS_MAX64 128u
typedef struct{
 uint64_t nonce,due;uint32_t pid,count,index,interval;int active,ack_pending;
 uint8_t bytes[32+4*SE_NATIVE_KEYS_MAX64],held[512];size_t size;
}SeNativeKeys64;
static uint32_t native_key_u32(const uint8_t*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint64_t native_key_u64(const uint8_t*p){return native_key_u32(p)|(uint64_t)native_key_u32(p+4)<<32;}
static unsigned native_key_scan(const uint8_t*p){return (unsigned)p[0]|(unsigned)p[1]<<8;}
/* Transactional decode. Duplicate immutable requests and old-process files
 * are ignored. Replacement while a request is active is an explicit error. */
static int native_keys_decode(SeNativeKeys64*q,const uint8_t*b,size_t size,uint32_t pid,uint64_t now){
 if(!q||!b||size<32||size>sizeof q->bytes)return -1;
 uint32_t count=native_key_u32(b+20),interval=native_key_u32(b+24);uint64_t nonce=native_key_u64(b+8);
 if(native_key_u32(b)!=UINT32_C(0x34364b53)||native_key_u32(b+4)!=1||!nonce||!count||count>SE_NATIVE_KEYS_MAX64||size!=32+4*count||interval<50||interval>2000||native_key_u32(b+28))return -1;
 if(native_key_u32(b+16)!=pid)return 0;
 if(nonce==q->nonce)return size==q->size&&!memcmp(b,q->bytes,size)?0:-1;
 if(q->active)return -1;
 uint8_t held[512]={0};
 for(unsigned i=0;i<count;++i){const uint8_t*r=b+32+4*i;unsigned scan=native_key_scan(r),down=r[2];
  if(!scan||scan>=512||down>1||r[3]||held[scan]==down)return -1;held[scan]=(uint8_t)down;
 }
 for(unsigned i=0;i<512;++i)if(held[i])return -1;
 SeNativeKeys64 next={0};next.nonce=nonce;next.pid=pid;next.count=count;next.interval=interval;next.due=now;next.active=1;next.size=size;memcpy(next.bytes,b,size);*q=next;return 1;
}
static int native_keys_step(SeNativeKeys64*q,uint64_t now,int(*sink)(int,int)){
 if(!q||!sink)return -1;if(!q->active||now<q->due)return 0;
 const uint8_t*r=q->bytes+32+4*q->index;unsigned scan=native_key_scan(r),down=r[2];
 if(!sink((int)scan,(int)down))return -1;q->held[scan]=(uint8_t)down;++q->index;
 if(q->index==q->count){q->active=0;q->ack_pending=1;}else q->due=now>UINT64_MAX-q->interval?UINT64_MAX:now+q->interval;
 return 1;
}
static int native_keys_cancel(SeNativeKeys64*q,int(*sink)(int,int)){
 if(!q||!sink)return -1;for(unsigned i=1;i<512;++i)if(q->held[i]){if(!sink((int)i,0))return -1;q->held[i]=0;}
 q->active=0;q->ack_pending=0;return 0;
}
static SeNativeKeys64 native_keys;
static int native_keys_ready=1;
void se_native_sdl_set_keys_ready(int ready){native_keys_ready=!!ready;}
static int native_keys_path(char*out,size_t size,const char*suffix){
 const char*path=getenv("SE64_INPUT_SHM");if(!path||!*path)return 0;int n=snprintf(out,size,"%s.keys%s",path,suffix);return n>0&&(size_t)n<size?1:-1;
}
static int native_keys_poll(void){
 char path[4096];int configured=native_keys_path(path,sizeof path,"");if(configured<=0)return configured;
 int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);if(fd<0)return errno==ENOENT?native_keys_cancel(&native_keys,se_native_sdl_inject_key):-1;
 uint8_t b[sizeof native_keys.bytes+1];size_t size=0;int failed=0;
 for(;;){ssize_t n=read(fd,b+size,sizeof b-size);if(n<0){if(errno==EINTR)continue;failed=1;break;}if(!n)break;size+=(size_t)n;if(size==sizeof b)break;}
 if(close(fd))failed=1;if(failed)return -1;
 struct timespec ts;if(clock_gettime(CLOCK_MONOTONIC,&ts))return -1;
 uint64_t now=(uint64_t)ts.tv_sec*1000+(uint64_t)ts.tv_nsec/1000000;
 int decoded=native_keys_decode(&native_keys,b,size,(uint32_t)getpid(),now);if(decoded<0)return -1;
 /* When unfocused or before a foreground keyboard re-acquires after focus
  * regain, defer starting a new .keys sequence instead of dropping & falsely
  * ACKing keys into an unacquired DirectInput device. */
 int focused=1;int present=se_native_sdl_player_focus(&focused);if(present<0)return -1;
 if((!native_keys_ready||(present&&!focused))&&native_keys.active&&!native_keys.index)return 0;
 return native_keys_step(&native_keys,now,se_native_sdl_inject_key)<0?-1:0;
}
/* Ack only AFTER the existing SDL sink accepted the last key release. */
static int native_keys_ack(void){
 if(!native_keys.ack_pending)return 0;char path[4096],text[96];if(native_keys_path(path,sizeof path,".ack")!=1)return -1;
 int n=snprintf(text,sizeof text,"%llu %u\n",(unsigned long long)native_keys.nonce,native_keys.index);
 int fd=open(path,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0600);if(fd<0)return -1;
 size_t at=0;while(at<(size_t)n){ssize_t w=write(fd,text+at,(size_t)n-at);if(w<0&&errno==EINTR)continue;if(w<=0){close(fd);return -1;}at+=(size_t)w;}
 if(close(fd))return -1;native_keys.ack_pending=0;return 0;
}

/* Physical input companion is optional; an existing malformed companion fails
 * explicitly. Only se_native_sdl_pump_events consumes it, on the SDL owner. */
static SePlayerInput64*player_shared;
static uint8_t player_keys[SDL_NUM_SCANCODES];
static unsigned player_mods;
static uint32_t player_mouse;
static uint32_t player_epoch;
static int player_open(void){
 if(player_shared)return se_player_valid64(player_shared)?1:-1;
 const char*base=getenv("SE64_INPUT_SHM");if(!base||!*base)return 0;
 char path[4096];int n=snprintf(path,sizeof path,"%s.player",base);if(n<0||(size_t)n>=sizeof path)return -1;
 int fd=open(path,O_RDWR|O_CLOEXEC|O_NOFOLLOW);if(fd<0)return errno==ENOENT?0:-1;
 struct stat st;if(fstat(fd,&st)||st.st_size!=(off_t)sizeof(SePlayerInput64)){close(fd);return -1;}
 void*m=mmap(NULL,sizeof(SePlayerInput64),PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);close(fd);if(m==MAP_FAILED)return -1;
 if(!se_player_valid64(m)){munmap(m,sizeof(SePlayerInput64));return -1;}player_shared=m;return 1;
}
int se_native_sdl_player_focus(int*out){
 int present=player_open();if(present<=0)return present;if(!out||atomic_load_explicit(&player_shared->failed,memory_order_acquire))return -1;
 uint32_t epoch;return se_player_focus_snapshot64(player_shared,&epoch,out);
}
int se_native_sdl_player_connected(int*out){int present=player_open();if(present<=0)return present;if(!out||atomic_load_explicit(&player_shared->failed,memory_order_acquire))return -1;*out=!!atomic_load_explicit(&player_shared->pad_connected,memory_order_acquire);return 1;}
static int player_pump(SeNativeSdlEventSink sink,void*context){
 int present=player_open();if(present<=0)return present;
 uint32_t epoch;int focused;if(se_player_focus_snapshot64(player_shared,&epoch,&focused)<0)return -1;int count=0;
 if(epoch!=player_epoch){
  /* Even loss+gain between two polls invalidates the previous acquisition. */
  SDL_Event e={0};e.type=SDL_WINDOWEVENT;e.window.event=SDL_WINDOWEVENT_FOCUS_LOST;
  memset(player_keys,0,sizeof player_keys);player_mods=0;player_mouse=0;if(!sink(&e,context))return -1;++count;
  if(focused){e.window.event=SDL_WINDOWEVENT_FOCUS_GAINED;if(!sink(&e,context))return -1;++count;}
  player_epoch=epoch;
 }
 for(unsigned i=0;i<SE_PLAYER_CAP64;++i){SePlayerEvent64 v;int rc=se_player_peek64(player_shared,&v);if(rc<0)return -1;if(!rc)break;
  /* A producer may publish a NEW focus generation after our snapshot.
   * Leave that future event queued; dropping it would lose a real key press. */
  if((int32_t)(v.epoch-epoch)>0)break;
  if(focused&&v.epoch==epoch){SDL_Event e;if(!se_player_to_sdl64(&v,&e)||!sink(&e,context))return -1;
   if(v.kind==SE_PLAYER_KEY64){player_keys[v.code]=(uint8_t)v.a;player_mods=(unsigned)v.b;}
   if(v.kind==SE_PLAYER_BUTTON64){uint32_t mask=SDL_BUTTON(v.code);if(v.a)player_mouse|=mask;else player_mouse&=~mask;}++count;
  }
  se_player_consume64(player_shared);
 }return count;
}
#ifdef SE64_IOS_SDL64
/* Added (iOS): SDL_PollEvent pumps first, and SDL's UIKit pump runs a run
 * loop and updates the joysticks (GameController) on the calling thread. On
 * iOS only the main thread pumps (ios/driver/ios_driver_main.c: SDL_PumpEvents
 * in its run-loop wait); the driver thread only takes what is already queued,
 * with SDL_PeepEvents (SDL's queue is locked, so this is safe across threads).
 * The sentinel SDL_PollEvent would have consumed is skipped (none is pushed
 * by a plain SDL_PumpEvents). A queue error is logged once and read as empty. */
static int native_sdl_take_event(SDL_Event*event){
 for(;;){
  int n=SDL_PeepEvents(event,1,SDL_GETEVENT,SDL_FIRSTEVENT,SDL_LASTEVENT);
  if(n<0){static int told;if(!told){told=1;fprintf(stderr,"native_sdl_peep_failed %s\n",SDL_GetError());}return 0;}
  if(!n)return 0;
  if(event->type==0x7F00u)continue; /* SDL_POLLSENTINEL */
  return 1;
 }
}
#else
static int native_sdl_take_event(SDL_Event*event){return SDL_PollEvent(event);}
#endif
int se_native_sdl_pump_events(SeNativeSdlEventSink sink,void*context){
 if(!sink)return -1;int count=player_pump(sink,context);if(count<0||native_keys_poll())return -1;SDL_Event event;while(native_sdl_take_event(&event)){++count;if(!sink(&event,context))return -1;}if(native_keys_ack())return -1;return count;
}
/* Windows virtual-key -> current SDL keyboard state (GetAsyncKeyState high bit).
 * Returns 1 down, 0 up, -1 for keys without a mapping in this table. */
int se_native_sdl_vk_down(unsigned vk){
 SDL_Scancode s=SDL_SCANCODE_UNKNOWN;
 if(vk>='A'&&vk<='Z')s=(SDL_Scancode)(SDL_SCANCODE_A+(vk-'A'));
 else if(vk>='1'&&vk<='9')s=(SDL_Scancode)(SDL_SCANCODE_1+(vk-'1'));
 else if(vk=='0')s=SDL_SCANCODE_0;
 else if(vk>=0x70&&vk<=0x7b)s=(SDL_Scancode)(SDL_SCANCODE_F1+(vk-0x70));
 else if(vk>=0x61&&vk<=0x69)s=(SDL_Scancode)(SDL_SCANCODE_KP_1+(vk-0x61));
 else switch(vk){
  case 0x01:case 0x02:case 0x04:case 0x05:case 0x06:{unsigned button=vk==1?SDL_BUTTON_LEFT:vk==2?SDL_BUTTON_RIGHT:vk==4?SDL_BUTTON_MIDDLE:vk==5?SDL_BUTTON_X1:SDL_BUTTON_X2;uint32_t buttons=player_shared?player_mouse:SDL_GetMouseState(NULL,NULL);return !!(buttons&SDL_BUTTON(button));}
  case 0x08:s=SDL_SCANCODE_BACKSPACE;break;case 0x09:s=SDL_SCANCODE_TAB;break;case 0x0d:s=SDL_SCANCODE_RETURN;break;
  case 0x10:{if(player_shared)return player_keys[SDL_SCANCODE_LSHIFT]||player_keys[SDL_SCANCODE_RSHIFT];int n=0;const Uint8*k=SDL_GetKeyboardState(&n);return k&&n>SDL_SCANCODE_RSHIFT?(k[SDL_SCANCODE_LSHIFT]||k[SDL_SCANCODE_RSHIFT]):0;}
  case 0x11:{if(player_shared)return player_keys[SDL_SCANCODE_LCTRL]||player_keys[SDL_SCANCODE_RCTRL];int n=0;const Uint8*k=SDL_GetKeyboardState(&n);return k&&n>SDL_SCANCODE_RCTRL?(k[SDL_SCANCODE_LCTRL]||k[SDL_SCANCODE_RCTRL]):0;}
  case 0x12:{if(player_shared)return player_keys[SDL_SCANCODE_LALT]||player_keys[SDL_SCANCODE_RALT];int n=0;const Uint8*k=SDL_GetKeyboardState(&n);return k&&n>SDL_SCANCODE_RALT?(k[SDL_SCANCODE_LALT]||k[SDL_SCANCODE_RALT]):0;}
  case 0x1b:s=SDL_SCANCODE_ESCAPE;break;case 0x20:s=SDL_SCANCODE_SPACE;break;
  case 0x25:s=SDL_SCANCODE_LEFT;break;case 0x26:s=SDL_SCANCODE_UP;break;case 0x27:s=SDL_SCANCODE_RIGHT;break;case 0x28:s=SDL_SCANCODE_DOWN;break;
  case 0xa0:s=SDL_SCANCODE_LSHIFT;break;case 0xa1:s=SDL_SCANCODE_RSHIFT;break;case 0xa2:s=SDL_SCANCODE_LCTRL;break;case 0xa3:s=SDL_SCANCODE_RCTRL;break;
  case 0xa4:s=SDL_SCANCODE_LALT;break;case 0xa5:s=SDL_SCANCODE_RALT;break;
  case 0x14:s=SDL_SCANCODE_CAPSLOCK;break;case 0x90:s=SDL_SCANCODE_NUMLOCKCLEAR;break;case 0x91:s=SDL_SCANCODE_SCROLLLOCK;break;case 0x13:s=SDL_SCANCODE_PAUSE;break;
  case 0x21:s=SDL_SCANCODE_PAGEUP;break;case 0x22:s=SDL_SCANCODE_PAGEDOWN;break;case 0x23:s=SDL_SCANCODE_END;break;case 0x24:s=SDL_SCANCODE_HOME;break;case 0x2d:s=SDL_SCANCODE_INSERT;break;case 0x2e:s=SDL_SCANCODE_DELETE;break;
  case 0x5b:s=SDL_SCANCODE_LGUI;break;case 0x5c:s=SDL_SCANCODE_RGUI;break;case 0x60:s=SDL_SCANCODE_KP_0;break;case 0x6a:s=SDL_SCANCODE_KP_MULTIPLY;break;case 0x6b:s=SDL_SCANCODE_KP_PLUS;break;case 0x6d:s=SDL_SCANCODE_KP_MINUS;break;case 0x6e:s=SDL_SCANCODE_KP_PERIOD;break;case 0x6f:s=SDL_SCANCODE_KP_DIVIDE;break;
  default:return -1;
 }
 if(player_shared)return !!player_keys[s];
 int n=0;const Uint8*k=SDL_GetKeyboardState(&n);return k&&(int)s<n?!!k[s]:0;
}
/* Test-only scripted input: queue a keyboard event exactly as a real SDL key press would arrive. */
int se_native_sdl_inject_key(int scancode,int down){
 if(scancode<=0||scancode>=SDL_NUM_SCANCODES)return 0;
 SDL_Event e;memset(&e,0,sizeof e);e.type=down?SDL_KEYDOWN:SDL_KEYUP;e.key.state=down?SDL_PRESSED:SDL_RELEASED;e.key.keysym.scancode=(SDL_Scancode)scancode;
 e.key.keysym.sym=SDL_GetKeyFromScancode((SDL_Scancode)scancode);e.key.timestamp=SDL_GetTicks();return SDL_PushEvent(&e)==1;
}
/* Lock-key toggle state for GetKeyState's low bit: 1/0, -1 when not a lock key. */
int se_native_sdl_vk_toggled(unsigned vk){
 SDL_Keymod m=player_shared?(SDL_Keymod)player_mods:SDL_GetModState();
 if(vk==0x14)return !!(m&KMOD_CAPS);
 if(vk==0x90)return !!(m&KMOD_NUM);
#ifdef KMOD_SCROLL
 if(vk==0x91)return !!(m&KMOD_SCROLL);
#else
 if(vk==0x91)return 0;
#endif
 return -1;
}
