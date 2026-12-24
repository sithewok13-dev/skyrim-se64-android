#include <stdio.h>
#include "../ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
/* Typed Win64 DirectInput 8 keyboard/Mouse2 bridge. Guest HWNDs remain
 * process-owned capabilities; the caller need not own the window thread.
 * Lifecycle calls share a recursive native gate, never thread-local devices.
 * SDL pumping stays on the platform event owner; workers read its snapshot. */
#include "dinput8_api.h"
#include "../abi.h"
#include <stdlib.h>
#include <pthread.h>
#include <time.h>
#include <SDL.h>
#include "dik_map64.h"
#include "../player_input_sdl64.h"
#include "../native_window_sdl.h"
enum{device_capacity=8,device_slots=32};
typedef struct{uint32_t offset,data,time,sequence;uint64_t app_data;}SeKeyEvent;
typedef struct{uint32_t refs,cooperation,format_ready,capacity,kind,acquired,head,count,lost,input_lost;uint64_t window,event_handle;SeKeyEvent*events;uint8_t keys[256];int32_t mouse_x,mouse_y,mouse_z;uint8_t mouse_buttons[8];}SeInputDevice;
struct SeDInput8{pthread_mutex_t gate;SDL_threadID event_thread;uint32_t sequence,event_time;int focus_ready,focused,pump_failed;SeDInput8FocusOperation focus_operation;void*focus_context;SeDInput8ClockOperation clock_operation;void*clock_context;uint64_t base,instance,window;void*native_window;uint32_t refs;unsigned events_owned,controllers_owned,controller_requested;SeDInput8EventOperation event_operation;void*event_context;SeInputDevice devices[device_capacity];SDL_GameController*controllers[4];int32_t controller_instance[4];uint32_t controller_packet[4];uint8_t controller_last[4][12],controller_last_valid[4];uint32_t touch_profile,touch_width,touch_height,touch_fingers;int32_t touch_x,touch_y;unsigned focus_trace;};
static const uint8_t iid_di8a[16]={0x30,0x80,0x79,0xbf,0x3a,0x48,0xa2,0x4d,0xaa,0x99,0x5d,0x64,0xed,0x36,0x97,0x00};
static const uint8_t iid_unknown[16]={0,0,0,0,0,0,0,0,0xc0,0,0,0,0,0,0,0x46};
static const uint8_t guid_keyboard[16]={0x61,0x2b,0x1d,0x6f,0xa0,0xd5,0xcf,0x11,0xbf,0xc7,0x44,0x45,0x53,0x54,0,0};
static const uint8_t guid_mouse[16]={0x60,0x2b,0x1d,0x6f,0xa0,0xd5,0xcf,0x11,0xbf,0xc7,0x44,0x45,0x53,0x54,0,0};
static const uint8_t iid_keyboard[16]={0x80,0x10,0xd4,0x54,0x15,0xdc,0x33,0x48,0xa4,0x1b,0x74,0x8f,0x73,0xa3,0x81,0x79};
static const uint8_t guid_key[16]={0x20,0x82,0x72,0x55,0x3c,0xd3,0xcf,0x11,0xbf,0xc7,0x44,0x45,0x53,0x54,0,0};
static const uint64_t thunk=UINT64_C(0x7008000000);
static int stop(SeCpu*c){return c->error=SE_TARGET;}
static int done(SeCpu*c,uint32_t value){c->r[0]=value;c->rip=se_load(c,c->r[4],8);if(!c->error)c->r[4]+=8;return c->error;}
SeDInput8*se_dinput8_new(uint64_t base,uint64_t instance){if(!base||(base&0xffff)||base>UINT64_MAX-65536||!instance)return NULL;SeDInput8*p=calloc(1,sizeof(*p));if(p){pthread_mutexattr_t attr;if(pthread_mutexattr_init(&attr)){free(p);return NULL;}
 if(pthread_mutexattr_settype(&attr,PTHREAD_MUTEX_RECURSIVE)||pthread_mutex_init(&p->gate,&attr)){pthread_mutexattr_destroy(&attr);free(p);return NULL;}
 pthread_mutexattr_destroy(&attr);p->base=base;p->instance=instance;p->event_thread=SDL_ThreadID();}return p;}
int se_dinput8_set_focus_provider(SeDInput8*p,SeDInput8FocusOperation op,void*ctx){if(!p||(!op&&ctx))return 0;p->focus_operation=op;p->focus_context=ctx;p->focus_ready=0;return 1;}
int se_dinput8_set_clock_provider(SeDInput8*p,SeDInput8ClockOperation op,void*ctx){if(!p||(!op&&ctx))return 0;p->clock_operation=op;p->clock_context=ctx;return 1;}
int se_dinput8_set_event_provider(SeDInput8*p,SeDInput8EventOperation operation,void*context){if(!p||(!operation&&context))return 0;p->event_operation=operation;p->event_context=context;return 1;}
static int has_devices(const SeDInput8*p){for(unsigned i=0;i<device_capacity;++i)if(p->devices[i].refs)return 1;return 0;}
static void close_context(SeDInput8*p){if(p->events_owned){p->events_owned=0;SDL_QuitSubSystem(SDL_INIT_EVENTS);}}
int se_dinput8_bind_window(SeDInput8*p,uint64_t handle,void*native_window){if(!p||!handle||!native_window)return 0;if(p->window)return p->window==handle&&p->native_window==native_window;p->window=handle;p->native_window=native_window;p->event_thread=SDL_ThreadID();return 1;}
void se_dinput8_delete(SeDInput8*p){if(p){for(unsigned i=0;i<device_capacity;++i)free(p->devices[i].events);for(unsigned i=0;i<4;++i)if(p->controllers[i])SDL_GameControllerClose(p->controllers[i]);close_context(p);if(p->controllers_owned)SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);pthread_mutex_destroy(&p->gate);free(p);}}
static int controller_count_locked(void*raw){
 SeDInput8*p=raw;if(!p)return -1;
#if defined(__ANDROID__)
 return 0; /* headless driver child: no JVM, SDL joystick init needs JNI (crashes in SDL_AndroidGetInternalStoragePath); pads arrive via the APK shared-memory XInput bridge */
#endif
 if(SDL_ThreadID()!=p->event_thread){int count=0;for(unsigned i=0;i<4;++i)count+=p->controllers[i]!=NULL;return count;}
 if(!p->controllers_owned){if(SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER))return -1;p->controllers_owned=1;}
 for(unsigned k=0;k<4;++k)if(p->controllers[k]&&!SDL_GameControllerGetAttached(p->controllers[k])){SDL_GameControllerClose(p->controllers[k]);p->controllers[k]=NULL;p->controller_last_valid[k]=0;}
 {
  for(int i=0;i<SDL_NumJoysticks();++i){if(!SDL_IsGameController(i))continue;SDL_JoystickID id=SDL_JoystickGetDeviceInstanceID(i);int known=0;for(unsigned k=0;k<4;++k)if(p->controllers[k]&&p->controller_instance[k]==id)known=1;if(known)continue;SDL_GameController*g=SDL_GameControllerOpen(i);if(!g)continue;int slot=-1;for(unsigned k=0;k<4;++k)if(!p->controllers[k]){slot=(int)k;break;}if(slot<0){SDL_GameControllerClose(g);break;}p->controllers[slot]=g;p->controller_instance[slot]=SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g));}}
 int n=0;for(unsigned i=0;i<4;++i)n+=p->controllers[i]!=NULL;return n;
}
static int controller_slot(SeDInput8*p,uint32_t user){if(!p||user>=4)return -1;if(se_dinput8_controller_count(p)<0)return -1;return p->controllers[user]?((SDL_GameControllerGetAttached(p->controllers[user]))?1:0):0;}
static uint16_t controller_buttons(SDL_GameController*g){static const struct{SDL_GameControllerButton s;uint16_t x;}map[]={{SDL_CONTROLLER_BUTTON_A,0x1000},{SDL_CONTROLLER_BUTTON_B,0x2000},{SDL_CONTROLLER_BUTTON_X,0x4000},{SDL_CONTROLLER_BUTTON_Y,0x8000},{SDL_CONTROLLER_BUTTON_BACK,0x0020},{SDL_CONTROLLER_BUTTON_START,0x0010},{SDL_CONTROLLER_BUTTON_LEFTSTICK,0x0040},{SDL_CONTROLLER_BUTTON_RIGHTSTICK,0x0080},{SDL_CONTROLLER_BUTTON_LEFTSHOULDER,0x0100},{SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,0x0200},{SDL_CONTROLLER_BUTTON_DPAD_UP,0x0001},{SDL_CONTROLLER_BUTTON_DPAD_DOWN,0x0002},{SDL_CONTROLLER_BUTTON_DPAD_LEFT,0x0004},{SDL_CONTROLLER_BUTTON_DPAD_RIGHT,0x0008}};uint16_t b=0;for(unsigned i=0;i<sizeof map/sizeof*map;++i)if(SDL_GameControllerGetButton(g,map[i].s))b|=map[i].x;return b;}
static int16_t controller_invert_axis(Sint16 value){return value==INT16_MIN?INT16_MAX:(int16_t)-value;}
static uint8_t controller_trigger(Sint16 v){return se_player_trigger64(v);}
static int controller_state_locked(void*raw,uint32_t user,uint8_t out[16]){SeDInput8*p=raw;if(!p||!out)return -1;if(se_dinput8_pump(p)<0)return -1;int present=controller_slot(p,user);if(present<=0)return present;SDL_GameController*g=p->controllers[user];int16_t axes[4]={SDL_GameControllerGetAxis(g,SDL_CONTROLLER_AXIS_LEFTX),controller_invert_axis(SDL_GameControllerGetAxis(g,SDL_CONTROLLER_AXIS_LEFTY)),SDL_GameControllerGetAxis(g,SDL_CONTROLLER_AXIS_RIGHTX),controller_invert_axis(SDL_GameControllerGetAxis(g,SDL_CONTROLLER_AXIS_RIGHTY))};uint16_t buttons=controller_buttons(g);uint8_t*payload=out+4;memcpy(payload,&buttons,2);payload[2]=controller_trigger(SDL_GameControllerGetAxis(g,SDL_CONTROLLER_AXIS_TRIGGERLEFT));payload[3]=controller_trigger(SDL_GameControllerGetAxis(g,SDL_CONTROLLER_AXIS_TRIGGERRIGHT));memcpy(payload+4,axes,8);if(!p->controller_last_valid[user]||memcmp(payload,p->controller_last[user],12)){++p->controller_packet[user];memcpy(p->controller_last[user],payload,12);p->controller_last_valid[user]=1;}memcpy(out,&p->controller_packet[user],4);return 1;}
static int controller_caps_locked(void*raw,uint32_t user,uint8_t out[20]){SeDInput8*p=raw;if(!p||!out)return -1;int present=controller_slot(p,user);if(present<=0)return present;memset(out,0,20);out[0]=1;out[1]=1;uint16_t buttons=0xf3ff;memcpy(out+4,&buttons,2);out[6]=out[7]=255;for(unsigned i=8;i<16;i+=2){uint16_t maximum=32767;memcpy(out+i,&maximum,2);}uint16_t vibration=SDL_GameControllerHasRumble(p->controllers[user])?65535:0;memcpy(out+16,&vibration,2);memcpy(out+18,&vibration,2);return 1;}
static int controller_vibrate_locked(void*raw,uint32_t user,uint16_t left,uint16_t right){SeDInput8*p=raw;if(!p)return -1;int present=controller_slot(p,user);if(present<=0)return present;if(!SDL_GameControllerHasRumble(p->controllers[user]))return 50;if(SDL_GameControllerRumble(p->controllers[user],left,right,UINT32_MAX))return -1;return 1;}
/* Shared pointers, packet counters and cached controller payloads use the
 * same recursive gate as DInput. Only the owner enumerates/opens/closes SDL
 * devices; guest workers may read SDL's synchronized hardware snapshots. */
int se_dinput8_controller_count(void*raw){SeDInput8*p=raw;if(!p||pthread_mutex_lock(&p->gate))return -1;p->controller_requested=1;int rc=controller_count_locked(raw);pthread_mutex_unlock(&p->gate);return rc;}
int se_dinput8_controller_state(void*raw,uint32_t user,uint8_t out[16]){SeDInput8*p=raw;if(!p||pthread_mutex_lock(&p->gate))return -1;int rc=controller_state_locked(raw,user,out);pthread_mutex_unlock(&p->gate);return rc;}
int se_dinput8_controller_caps(void*raw,uint32_t user,uint8_t out[20]){SeDInput8*p=raw;if(!p||pthread_mutex_lock(&p->gate))return -1;int rc=controller_caps_locked(raw,user,out);pthread_mutex_unlock(&p->gate);return rc;}
int se_dinput8_controller_vibrate(void*raw,uint32_t user,uint16_t left,uint16_t right){SeDInput8*p=raw;if(!p||pthread_mutex_lock(&p->gate))return -1;int rc=controller_vibrate_locked(raw,user,left,right);pthread_mutex_unlock(&p->gate);return rc;}
uint32_t se_dinput8_keymap(unsigned scancode){return dinput_dik_of((int)scancode);}
int se_dinput8_events_ready(void){return !!(SDL_WasInit(SDL_INIT_EVENTS)&SDL_INIT_EVENTS);}
/* SDK constants: DI_BUFFEROVERFLOW == S_FALSE; ACQUIRED != NOTACQUIRED. */
#define SE_DI_BUFFEROVERFLOW UINT32_C(1)
#define SE_DI_ACQUIRED UINT32_C(0x800700aa)
#define SE_DI_NOTACQUIRED UINT32_C(0x8007000c)
#define SE_DI_INPUTLOST UINT32_C(0x8007001e)
#define SE_DI_NOTBUFFERED UINT32_C(0x80040207)
/* OPT-IN keyboard diagnostic: active only while <run dir>/se64.kbddiag exists
 * (run dir = directory of SE64_LIVECTL_FILE / _ALT, like se64.nt). Checked at
 * most every 2 s; absent file/env = no output, no behaviour change. Output is
 * stderr only, rate-limited to 64 lines per 2 s window. */
#include <string.h>
#include <unistd.h>
static int kbddiag_on;static uint64_t kbddiag_checked,kbddiag_window,kbddiag_report;static unsigned kbddiag_lines,kbddiag_args_logged;
static uint64_t kbddiag_now(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;}
static int kbddiag_file_present(void){
 static const char*const names[2]={"SE64_LIVECTL_FILE","SE64_LIVECTL_FILE_ALT"};char path[512];
 for(unsigned i=0;i<2;++i){const char*v=getenv(names[i]);size_t n=v?strlen(v):0;
  if(n<8||n>480||strcmp(v+n-8,"se64.ctl"))continue;memcpy(path,v,n-8);memcpy(path+n-8,"se64.kbddiag",13);if(!access(path,F_OK))return 1;}
 return 0;
}
static int kbddiag_active(void){
 uint64_t now=kbddiag_now();
 if(!kbddiag_checked||now-kbddiag_checked>=2000){kbddiag_checked=now?now:1;int on=kbddiag_file_present();if(on!=kbddiag_on){kbddiag_on=on;fprintf(stderr,"kbddiag_switch on=%d\n",on);if(on)kbddiag_args_logged=0;}}
 return kbddiag_on;
}
static int kbddiag_line(void){
 if(!kbddiag_active())return 0;uint64_t now=kbddiag_now();
 if(now-kbddiag_window>=2000){if(kbddiag_lines>64)fprintf(stderr,"kbddiag_ratelimited dropped=%u\n",kbddiag_lines-64);kbddiag_window=now;kbddiag_lines=0;}
 return ++kbddiag_lines<=64;
}
static void clear_buffer(SeInputDevice*d){d->head=d->count=d->lost=0;}
static void lose_focus(SeDInput8*p,int focused){
 /* Diagnostic only: log the next device calls after a real focus transition. */
 if(!p->focus_ready||p->focused!=!!focused){p->focus_trace=48;fprintf(stderr,"dinput8_focus_transition focused=%d\n",!!focused);}
 p->focus_ready=1;p->focused=!!focused;if(focused)return;
 p->touch_fingers=0;
 for(unsigned i=0;i<device_capacity;++i){SeInputDevice*d=&p->devices[i];if(!d->refs)continue;
  if(d->cooperation&4){
   int was_acquired=d->acquired;
   memset(d->keys,0,sizeof d->keys);memset(d->mouse_buttons,0,sizeof d->mouse_buttons);d->mouse_x=d->mouse_y=d->mouse_z=0;
   if(was_acquired){d->acquired=0;d->input_lost=1;clear_buffer(d);
    if(d->event_handle&&p->event_operation)(void)p->event_operation(p->event_context,d->event_handle,1);
   }
  }
 }
}
static void queue_event(SeDInput8*p,SeInputDevice*d,uint32_t offset,uint32_t data,uint32_t sequence){
 if(!d->acquired)return;
 if(d->capacity&&d->events){
  /* DIPROP_BUFFERSIZE is the usable record count. On overflow retain the
   * captured prefix and stop buffering until a consuming GetDeviceData. */
  if(d->lost||d->count==d->capacity){d->lost=1;goto notify;}
  unsigned tail=(d->head+d->count)%d->capacity;d->events[tail]=(SeKeyEvent){offset,data,p->event_time,sequence,0};++d->count;
 }
 notify:
 if(d->event_handle&&p->event_operation)(void)p->event_operation(p->event_context,d->event_handle,1);
}
static uint32_t acquisition_error(const SeInputDevice*d){return d->input_lost?SE_DI_INPUTLOST:SE_DI_NOTACQUIRED;}
static int read_clock(SeDInput8*p,uint64_t*out){
 if(p->clock_operation)return p->clock_operation(p->clock_context,out);
#if defined(CLOCK_BOOTTIME) || defined(__APPLE__)
 struct timespec t;if(clock_gettime(SE64_OS_CLOCK_BOOTTIME,&t)||t.tv_sec<0)return 0;
 *out=(uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;return 1;
#else
 return 0;
#endif
}
static unsigned mouse_button_index(unsigned button){
 /* SDL order is left,middle,right; DIMOUSESTATE2 is left,right,middle. */
 return button==SDL_BUTTON_RIGHT?1:button==SDL_BUTTON_MIDDLE?2:button-1;
}
static void key_event(SeDInput8*p,const SDL_KeyboardEvent*e){
 uint32_t dik=dinput_dik_of((int)e->keysym.scancode);if(!dik||dik>=256)return;
 if(kbddiag_line()){unsigned n=0,acq=0;for(unsigned i=0;i<device_capacity;++i)if(p->devices[i].refs&&p->devices[i].kind==1){++n;acq+=!!p->devices[i].acquired;}
  fprintf(stderr,"kbddiag_sdl scancode=%d dik=0x%02x down=%d keyboards=%u acquired=%u focused=%d\n",(int)e->keysym.scancode,(unsigned)dik,e->type==SDL_KEYDOWN,n,acq,p->focused);}
 uint8_t value=e->type==SDL_KEYDOWN?0x80:0;uint32_t sequence=0;for(unsigned i=0;i<device_capacity;++i){SeInputDevice*d=&p->devices[i];if(d->refs&&d->kind==1&&d->keys[dik]!=value){d->keys[dik]=value;if(d->acquired){if(!sequence)sequence=++p->sequence;queue_event(p,d,dik,value,sequence);}}}
}
static void mouse_button_event(SeDInput8*p,const SDL_MouseButtonEvent*e){
 if(e->button<1||e->button>8)return;unsigned b=mouse_button_index(e->button);uint8_t v=e->type==SDL_MOUSEBUTTONDOWN?0x80:0;uint32_t sequence=0;
 for(unsigned i=0;i<device_capacity;++i){SeInputDevice*d=&p->devices[i];if(d->refs&&d->kind==2&&d->mouse_buttons[b]!=v){d->mouse_buttons[b]=v;if(d->acquired){if(!sequence)sequence=++p->sequence;queue_event(p,d,12+b,v,sequence);}}}
}
static void mouse_relative(SeDInput8*p,int32_t dx,int32_t dy){
 uint32_t sequence=0;for(unsigned i=0;i<device_capacity;++i){SeInputDevice*d=&p->devices[i];if(d->refs&&d->kind==2){if(!d->acquired)continue;d->mouse_x=(int32_t)((uint32_t)d->mouse_x+(uint32_t)dx);d->mouse_y=(int32_t)((uint32_t)d->mouse_y+(uint32_t)dy);if((dx||dy)&&!sequence)sequence=++p->sequence;if(dx)queue_event(p,d,0,(uint32_t)dx,sequence);if(dy)queue_event(p,d,4,(uint32_t)dy,sequence);}}
}
static void mouse_button(SeDInput8*p,unsigned button,int down){
 if(button>7)return;uint8_t v=down?0x80:0;uint32_t sequence=0;
 for(unsigned i=0;i<device_capacity;++i){SeInputDevice*d=&p->devices[i];if(d->refs&&d->kind==2&&d->mouse_buttons[button]!=v){d->mouse_buttons[button]=v;if(d->acquired){if(!sequence)sequence=++p->sequence;queue_event(p,d,12+button,v,sequence);}}}
}
/* Android touch -> mouse profile, a separate native provider. Only real host
 * SDL touch events drive it: a finger drag becomes relative mouse motion
 * (normalized deltas scaled by the platform window size given when the
 * profile is enabled), finger count maps to buttons 1=left,2=right,3=middle.
 * No state is invented without a host event and no guest-visible event is
 * fabricated when the profile is off (the default). */
static void touch_event(SeDInput8*p,const SDL_TouchFingerEvent*e){
 if(!p->touch_profile)return;
 if(e->type==SDL_FINGERDOWN||e->type==SDL_FINGERUP){
  if(e->type==SDL_FINGERDOWN){
   if(!p->touch_fingers){p->touch_x=(int32_t)(e->x*(int)p->touch_width);p->touch_y=(int32_t)(e->y*(int)p->touch_height);}
   if(p->touch_fingers<3)++p->touch_fingers;
  }else if(p->touch_fingers)--p->touch_fingers;
  /* Exactly the button for the current finger count stays down: 1 left,2 right,3 middle. */
  static const unsigned button_of[4]={7,0,1,2};
  for(unsigned fingers=1;fingers<4;++fingers)mouse_button(p,button_of[fingers],p->touch_fingers==fingers);
  return;
 }
 if(!p->touch_fingers)return;
 int32_t x=(int32_t)(e->x*(int)p->touch_width),y=(int32_t)(e->y*(int)p->touch_height),dx=x-p->touch_x,dy=y-p->touch_y;
 p->touch_x=x;p->touch_y=y;if(dx||dy)mouse_relative(p,dx,dy);
}
static int input_event_sink(const void*event,void*context){SeDInput8*p=context;const SDL_Event*e=event;
 uint64_t now;if(!read_clock(p,&now)){p->pump_failed=1;return 0;}p->event_time=(uint32_t)now;
 switch(e->type){case SDL_KEYDOWN:case SDL_KEYUP:key_event(p,&e->key);break;
 case SDL_MOUSEMOTION:mouse_relative(p,e->motion.xrel,e->motion.yrel);break;
 case SDL_MOUSEWHEEL:{uint32_t sequence=0;for(unsigned i=0;i<device_capacity;++i){SeInputDevice*d=&p->devices[i];if(d->refs&&d->kind==2){if(!d->acquired)continue;uint32_t delta=(uint32_t)e->wheel.y*120u;if(e->wheel.direction==SDL_MOUSEWHEEL_FLIPPED)delta=0u-delta;d->mouse_z=(int32_t)((uint32_t)d->mouse_z+delta);if(delta&&!sequence)sequence=++p->sequence;if(delta)queue_event(p,d,8,delta,sequence);}}break;}
 case SDL_MOUSEBUTTONDOWN:case SDL_MOUSEBUTTONUP:mouse_button_event(p,&e->button);break;
 case SDL_WINDOWEVENT:if(!e->window.windowID||SDL_GetWindowFromID(e->window.windowID)==p->native_window){
  if(e->window.event==SDL_WINDOWEVENT_FOCUS_LOST||e->window.event==SDL_WINDOWEVENT_HIDDEN||e->window.event==SDL_WINDOWEVENT_MINIMIZED)lose_focus(p,0);
  else if(e->window.event==SDL_WINDOWEVENT_FOCUS_GAINED)lose_focus(p,1);
 }break;
 case SDL_APP_WILLENTERBACKGROUND:lose_focus(p,0);break;
 case SDL_FINGERDOWN:case SDL_FINGERUP:case SDL_FINGERMOTION:touch_event(p,&e->tfinger);break;default:break;}return 1;}
uint32_t se_dinput8_touch_profile(SeDInput8*p,uint32_t mode,int width,int height){
 if(!p)return 0;if(mode&~1u)return p->touch_profile;
 uint32_t previous=p->touch_profile;p->touch_profile=mode?1:0;
 if(width>0)p->touch_width=(uint32_t)width;if(height>0)p->touch_height=(uint32_t)height;
 if(!p->touch_width)p->touch_width=1280;if(!p->touch_height)p->touch_height=720;
 p->touch_fingers=0;p->touch_x=p->touch_y=0;return previous;
}
static int foreground_keyboard_ready(const SeDInput8*p){
 int has_fg=0;
 for(unsigned i=0;i<device_capacity;++i){
  const SeInputDevice*d=&p->devices[i];
  if(d->refs&&d->kind==1&&(d->cooperation&4)){has_fg=1;if(d->acquired)return 1;}
 }
 return !has_fg;
}
int se_dinput8_pump(SeDInput8*p){
 if(!p||!p->events_owned)return 0;
 if(pthread_mutex_lock(&p->gate))return -1;p->pump_failed=0;int count=0;
 if(SDL_ThreadID()==p->event_thread){
  if((p->controllers_owned||p->controller_requested)&&controller_count_locked(p)<0){pthread_mutex_unlock(&p->gate);return -1;}
  se_native_sdl_set_keys_ready(foreground_keyboard_ready(p));
  count=se_native_sdl_pump_events(input_event_sink,p);
  /* A declared headless/focus provider may be installed by the platform.
   * Otherwise only the real native window owner queries SDL video focus. */
  int focus;if(p->focus_operation?p->focus_operation(p->focus_context,&focus):se_native_sdl_focus_state(p->native_window,&focus))lose_focus(p,focus);
 }
 /* SDL's event queue is process-wide. A worker poll observes the latest
  * synchronized DirectInput snapshot; it must never drain window/text events
  * that belong to the SDL owner. */
 if(kbddiag_active()){uint64_t now=kbddiag_now();if(now-kbddiag_report>=2000){kbddiag_report=now;
  for(unsigned i=0;i<device_capacity;++i){SeInputDevice*d=&p->devices[i];if(!d->refs||d->kind!=1)continue;unsigned down=0,first[4]={0};
   for(unsigned k=0;k<256;++k)if(d->keys[k]){if(down<4)first[down]=k;++down;}
   fprintf(stderr,"kbddiag_state object=0x%llx acquired=%u coop=0x%x buffer=%u queued=%u lost=%u down=%u first=0x%02x,0x%02x,0x%02x,0x%02x focused=%d owner=%d\n",(unsigned long long)(p->base+0x8100+16*i),d->acquired,d->cooperation,d->capacity,d->count,d->lost,down,first[0],first[1],first[2],first[3],p->focused,SDL_ThreadID()==p->event_thread);}}}
 if(p->pump_failed)count=-1;pthread_mutex_unlock(&p->gate);return count;
}
int se_dinput8_initial_caps(SeCpu*c,SeDInput8*p){
 uint32_t key=(uint32_t)se_winarg(c,0);if(c->error)return c->error;
 if(!p||!p->events_owned||!p->native_window||!p->window||key!=0x14)return stop(c);
 int count=0;const Uint8*keys=SDL_GetKeyboardState(&count);if(!keys||count<=SDL_SCANCODE_CAPSLOCK)return stop(c);
 /* Existing SDL snapshot; no event pumping/injection. This observed startup
  * CapsLock check does not implement the Win32 message-queue state model. */
 uint16_t state=(keys[SDL_SCANCODE_CAPSLOCK]?0x8000:0)|((SDL_GetModState()&KMOD_CAPS)?1:0);return done(c,state);
}
static int create_locked(SeCpu*c,SeDInput8*p){
 uint64_t instance=se_winarg(c,0),version=se_winarg(c,1),guid=se_winarg(c,2),output=se_winarg(c,3),outer=se_winarg(c,4);if(c->error)return c->error;
 if(!p||p->refs||has_devices(p)||instance!=p->instance||(uint32_t)version!=0x800||outer||!output)return stop(c);
 uint8_t*iid=se_ptr(c,guid,16,0);if(!iid||!se_ptr(c,output,8,1)||!se_ptr(c,p->base,65536,1)||!se_ptr(c,c->r[4],8,0))return c->error;
 if(memcmp(iid,iid_di8a,16))return stop(c);
 if(SDL_InitSubSystem(SDL_INIT_EVENTS))return done(c,0x80004005);
 p->events_owned=1;p->refs=1;
 for(unsigned i=0;i<11;++i)se_store(c,p->base+8*i,thunk+16*i,8);se_store(c,p->base+0x8000,p->base,8);se_store(c,output,p->base+0x8000,8);return done(c,0);
}
static int device_dispatch(SeCpu*c,SeDInput8*p,uint64_t target){
 const uint64_t device_thunk=thunk+0x1000;
 if(!p||!p->events_owned)fprintf(stderr,"dinput8_device_reject_context p=%p events_owned=%u\n",(void*)p,p?p->events_owned:0);
 if(!p||!p->events_owned||target<device_thunk||target>=device_thunk+device_slots*16||(target-device_thunk)%16)return stop(c);
 uint64_t object=se_winarg(c,0);if(c->error)return c->error;unsigned index=device_capacity;
 for(unsigned i=0;i<device_capacity;++i)if(object==p->base+0x8100+16*i){index=i;break;}
 if(index==device_capacity||!p->devices[index].refs||se_load(c,object,8)!=p->base+0x100){SeCpu peek=*c;peek.error=0;fprintf(stderr,"dinput8_device_reject object=0x%llx index=%u refs=%u table=0x%llx error=%d\n",(unsigned long long)object,index,index<device_capacity?p->devices[index].refs:0,(unsigned long long)se_load(&peek,object,8),c->error);return c->error?c->error:stop(c);}
 if(!se_ptr(c,c->r[4],8,0))return c->error;unsigned slot=(unsigned)((target-device_thunk)/16);uint32_t*refs=&p->devices[index].refs;
 if(slot==0){uint64_t guid=se_winarg(c,1),output=se_winarg(c,2);uint8_t*iid=se_ptr(c,guid,16,0);if(!iid||!output||!se_ptr(c,output,8,1))return c->error?c->error:stop(c);
  if(memcmp(iid,iid_unknown,16)&&memcmp(iid,iid_keyboard,16)){se_store(c,output,0,8);return done(c,0x80004002);}
  if(*refs==UINT32_MAX)return stop(c);++*refs;se_store(c,output,object,8);return done(c,0);
 }
 if(slot==1){if(*refs==UINT32_MAX)return stop(c);return done(c,++*refs);}
 if(slot==2){uint32_t left=--*refs;if(!left){free(p->devices[index].events);p->devices[index].events=NULL;p->devices[index].capacity=0;se_store(c,object,0,8);}if(!p->refs&&!has_devices(p))close_context(p);return done(c,left);}
 if(slot==3){ /* GetCapabilities(DIDEVCAPS*) */
  uint64_t out=se_winarg(c,1);if(c->error)return c->error;if(!out||!se_ptr(c,out,44,1))return c->error?c->error:done(c,0x80004003);
  if(se_load(c,out,4)!=44)return c->error?c->error:done(c,0x80070057);
  SeInputDevice*d=&p->devices[index];uint32_t values[11]={44,1,d->kind==1?0x13u:0x202u,d->kind==1?0u:3u,d->kind==1?256u:8u,0,0,0,0,0,0};
  for(unsigned i=0;i<11;++i)se_store(c,out+4*i,values[i],4);return c->error?c->error:done(c,0);
 }
 if(slot==6){
  uint64_t property=se_winarg(c,1),descriptor=se_winarg(c,2);if(c->error)return c->error;
  /* DIPROP_BUFFERSIZE is pseudo-REFGUID1, not a dereferenceable pointer.
   * DIPROPDWORD contains only DWORDs:20 bytes even with the Win64 ABI. */
  if(p->devices[index].acquired)return done(c,SE_DI_ACQUIRED);
  if(property!=1)return stop(c);if(!se_ptr(c,descriptor,20,0))return c->error;
  if(se_load(c,descriptor,4)!=20||se_load(c,descriptor+4,4)!=16||se_load(c,descriptor+8,4)||se_load(c,descriptor+12,4))return c->error?c->error:stop(c);
  uint32_t capacity=(uint32_t)se_load(c,descriptor+16,4);if(c->error)return c->error;if(capacity>4096)return stop(c);
  SeKeyEvent*events=capacity?calloc(capacity,sizeof(*events)):NULL;if(capacity&&!events)return done(c,0x8007000e);
  free(p->devices[index].events);p->devices[index].events=events;p->devices[index].capacity=capacity;clear_buffer(&p->devices[index]);return done(c,0);
 }
 if(slot==5){ /* GetProperty: this profile observes DIPROP_BUFFERSIZE only. */
  uint64_t property=se_winarg(c,1),descriptor=se_winarg(c,2);if(c->error)return c->error;
  if(!descriptor||!se_ptr(c,descriptor,20,1))return c->error?c->error:done(c,0x80004003);
  if(property!=1)return done(c,0x80004001); /* DIERR_UNSUPPORTED */
  if(se_load(c,descriptor,4)!=20||se_load(c,descriptor+4,4)!=16||se_load(c,descriptor+8,4)||se_load(c,descriptor+12,4))return c->error?c->error:done(c,0x80070057);
  se_store(c,descriptor+16,p->devices[index].capacity,4);return c->error?c->error:done(c,0);
 }
 if(slot==7||slot==8){
  SeInputDevice*d=&p->devices[index];
  if(slot==7){
   if(!d->format_ready||!d->cooperation)return done(c,0x80070057);
   if(se_dinput8_pump(p)<0)return stop(c);
   if((d->cooperation&4)&&!p->focus_ready)return stop(c);
   if((d->cooperation&4)&&!p->focused)return done(c,0x80070005);
   if(d->acquired)return done(c,1);
   /* Exclusive ownership is process-wide by physical device, never by the
    * calling thread. Nonexclusive instances can coexist with exclusive. */
   if(d->cooperation&1)for(unsigned i=0;i<device_capacity;++i){SeInputDevice*other=&p->devices[i];if(i!=index&&other->refs&&other->kind==d->kind&&other->acquired&&(other->cooperation&1))return done(c,0x80070005);}
   d->acquired=1;d->input_lost=0;clear_buffer(d);d->mouse_x=d->mouse_y=d->mouse_z=0;
   return done(c,0);
  }
  unsigned was_acquired=d->acquired;d->acquired=0;d->input_lost=0;clear_buffer(d);d->mouse_x=d->mouse_y=d->mouse_z=0;
  if(was_acquired&&d->event_handle&&p->event_operation)(void)p->event_operation(p->event_context,d->event_handle,1);
  return done(c,was_acquired?0:1);
 }
 if(slot==9){
  uint32_t bytes=(uint32_t)se_winarg(c,1);uint64_t output=se_winarg(c,2);if(c->error)return c->error;
  SeInputDevice*d=&p->devices[index];uint32_t need=d->kind==1?256:20;
  if(bytes!=need)return done(c,0x80070057);
  if(!se_ptr(c,output,need,1))return c->error;
  if(se_dinput8_pump(p)<0)return stop(c);
  if(!d->acquired)return done(c,acquisition_error(d));
  if(d->kind==1){for(unsigned k=0;k<256;++k)se_store(c,output+k,d->keys[k],1);}
  else{se_store(c,output,(uint32_t)d->mouse_x,4);se_store(c,output+4,(uint32_t)d->mouse_y,4);se_store(c,output+8,(uint32_t)d->mouse_z,4);for(unsigned b=0;b<8;++b)se_store(c,output+12+b,d->mouse_buttons[b],1);d->mouse_x=d->mouse_y=d->mouse_z=0;}
  return c->error?c->error:done(c,0);
 }
 if(slot==10){
  uint32_t record_size=(uint32_t)se_winarg(c,1);uint64_t output=se_winarg(c,2),count_ptr=se_winarg(c,3);uint32_t flags=(uint32_t)se_winarg(c,4);if(c->error)return c->error;
  SeInputDevice*d=&p->devices[index];
  if(record_size!=24||flags>1)return done(c,0x80070057);
  if(!se_ptr(c,count_ptr,4,1))return c->error;
  uint32_t count=(uint32_t)se_load(c,count_ptr,4);if(c->error)return c->error;
  /* Validate only the bounded records we can return, not INFINITE*24. NULL
   * means discard (or count without consuming for DIGDD_PEEK). */
  if(se_dinput8_pump(p)<0)return stop(c);
  if(!d->acquired)return done(c,acquisition_error(d));
  if(!d->capacity)return done(c,SE_DI_NOTBUFFERED);
  uint32_t take=count<d->count?count:d->count;
  if(output&&take&&!se_ptr(c,output,(uint64_t)take*24,1))return c->error;
  if(output)for(uint32_t i=0;i<take;++i){SeKeyEvent*v=&d->events[(d->head+i)%d->capacity];uint64_t at=output+(uint64_t)i*24;se_store(c,at,v->offset,4);se_store(c,at+4,v->data,4);se_store(c,at+8,v->time,4);se_store(c,at+12,v->sequence,4);se_store(c,at+16,v->app_data,8);}
  if(d->kind==1&&kbddiag_active()){
   if(!kbddiag_args_logged){kbddiag_args_logged=1;fprintf(stderr,"kbddiag_getdata_args object=0x%llx cbObjectData=%u dwFlags=%u requested=%u output=0x%llx\n",(unsigned long long)c->r[1],record_size,flags,count,(unsigned long long)output);}
   if(take&&kbddiag_line()){char text[160];int at=0;for(uint32_t i=0;i<take&&i<8&&at<140;++i){SeKeyEvent*v=&d->events[(d->head+i)%d->capacity];at+=snprintf(text+at,sizeof text-at," 0x%02x:%02x",v->offset,v->data&0xff);}
    fprintf(stderr,"kbddiag_getdata object=0x%llx count=%u peek=%d records=%s\n",(unsigned long long)c->r[1],take,flags==1,at?text:"");}}
  if(flags!=1){d->head=(d->head+take)%d->capacity;d->count-=take;}se_store(c,count_ptr,take,4);if(c->error)return c->error;
  uint32_t lost=d->lost;if(flags!=1)d->lost=0;
  return done(c,lost?SE_DI_BUFFEROVERFLOW:0);
 }
 if(slot==11){
  if(p->devices[index].acquired)return done(c,SE_DI_ACQUIRED);
  if(p->devices[index].kind==2){
   uint64_t format=se_winarg(c,1);if(c->error)return c->error;if(!se_ptr(c,format,32,0))return c->error;
   if(se_load(c,format,4)!=32||se_load(c,format+4,4)!=24||se_load(c,format+8,4)!=2||se_load(c,format+12,4)!=20||se_load(c,format+16,4)!=11)return c->error?c->error:stop(c);
   uint64_t objects=se_load(c,format+24,8);if(c->error)return c->error;if(!se_ptr(c,objects,11*24,0))return c->error;
   static const uint8_t axis_base[16]={0xe0,0x02,0x6d,0xa3,0xf3,0xc9,0xcf,0x11,0xbf,0xc7,0x44,0x45,0x53,0x54,0,0};
   for(unsigned i=0;i<11;++i){uint64_t object_format=objects+24*i,guid=se_load(c,object_format,8);uint32_t offset=(uint32_t)se_load(c,object_format+8,4),type=(uint32_t)se_load(c,object_format+12,4),flags=(uint32_t)se_load(c,object_format+16,4);if(c->error)return c->error;
    if(offset!=(i<3?4*i:i+9)||flags)return stop(c);
    if(i<3){uint8_t expected[16];memcpy(expected,axis_base,16);expected[0]+=(uint8_t)i;const uint8_t*given=se_ptr(c,guid,16,0);if(!given)return c->error;if(memcmp(given,expected,16)||type!=(i==2?UINT32_C(0x80ffff03):UINT32_C(0xffff03)))return stop(c);}
    else{uint32_t instance=(type>>8)&0xffff;if((type&~UINT32_C(0x80ffff00))!=0xc||(instance!=i-3&&instance!=0xffff))return stop(c);if(guid){uint8_t expected[16];memcpy(expected,axis_base,16);expected[0]=0xf0;const uint8_t*given=se_ptr(c,guid,16,0);if(!given)return c->error;if(memcmp(given,expected,16))return stop(c);}}
   }
   /* Canonical relative XYZ +8 button offsets; retain no guest pointers. */
   p->devices[index].format_ready=1;return done(c,0);
  }
  if(p->devices[index].kind!=1)return stop(c);
  uint64_t format=se_winarg(c,1);if(c->error)return c->error;if(!se_ptr(c,format,32,0))return c->error;
  /* Win64 DIDATAFORMAT32 / DIOBJECTDATAFORMAT24; only the canonical
   * c_dfDIKeyboard profile observed in this image. Copy semantics: keep no
   * guest descriptor pointers, validate every key before committing. */
  if(se_load(c,format,4)!=32||se_load(c,format+4,4)!=24||se_load(c,format+8,4)!=2||se_load(c,format+12,4)!=256||se_load(c,format+16,4)!=256)return c->error?c->error:stop(c);
  uint64_t objects=se_load(c,format+24,8);if(c->error)return c->error;if(!se_ptr(c,objects,256*24,0))return c->error;
  for(unsigned i=0;i<256;++i){uint64_t object_format=objects+24*i,guid=se_load(c,object_format,8);if(c->error)return c->error;
   const uint8_t*type=se_ptr(c,guid,16,0);if(!type)return c->error;
   if(memcmp(type,guid_key,16)||se_load(c,object_format+8,4)!=i||se_load(c,object_format+12,4)!=(UINT32_C(0x8000000c)|(i<<8))||se_load(c,object_format+16,4))return c->error?c->error:stop(c);
  }
  p->devices[index].format_ready=1;return done(c,0);
 }
 if(slot==25){if(se_dinput8_pump(p)<0)return stop(c);if(!p->devices[index].acquired)return done(c,acquisition_error(&p->devices[index]));return done(c,1); /* DI_NOEFFECT: interrupt-driven devices */}
 if(slot==13){
  uint64_t window=se_winarg(c,1);uint32_t flags=(uint32_t)se_winarg(c,2);if(c->error)return c->error;
  /* HWND belongs to the process, not necessarily the calling guest thread.
   * This binding represents one valid top-level window; high bits matter. */
  if(p->devices[index].acquired)return done(c,SE_DI_ACQUIRED);
  if(!p->native_window||!p->window||window!=p->window)return done(c,0x80070006); /* E_HANDLE */
  if((flags&~31u)||((flags&3)!=1&&(flags&3)!=2)||((flags&12)!=4&&(flags&12)!=8))return done(c,0x80070057);
  if((flags&16)&&p->devices[index].kind!=1)return done(c,0x80070057);
  /* Owner samples the declared focus without acquiring or grabbing input. */
  if(SDL_ThreadID()==p->event_thread){int focus;if(p->focus_operation?p->focus_operation(p->focus_context,&focus):se_native_sdl_focus_state(p->native_window,&focus))lose_focus(p,focus);}
  p->devices[index].window=window;p->devices[index].cooperation=flags;return done(c,0);
 }
 if(slot==12){ /* SetEventNotification(HANDLE), NULL disables notification. */
  uint64_t handle=se_winarg(c,1);if(c->error)return c->error;SeInputDevice*d=&p->devices[index];
  if(d->acquired)return done(c,SE_DI_ACQUIRED);
  if(handle)for(unsigned i=0;i<device_capacity;++i)if(i!=index&&p->devices[i].refs&&p->devices[i].event_handle==handle)return done(c,0x80070005); /* DIERR_HANDLEEXISTS == E_ACCESSDENIED */
  if(handle&&!p->event_operation)return stop(c);
  if(handle&&!p->event_operation(p->event_context,handle,0))return done(c,0x80070057);
  d->event_handle=handle;return done(c,0);
 }
 if(slot==17){ /* CreateDevice initializes the DirectInput device object. */
  uint64_t factory=se_winarg(c,1),instance=se_winarg(c,2);uint32_t version=(uint32_t)se_winarg(c,3);if(c->error)return c->error;
  if(factory!=p->base+0x8000||instance!=p->instance||version!=0x800)return done(c,0x80070057);
  return done(c,0x800704df); /* DIERR_ALREADYINITIALIZED / ERROR_ALREADY_INITIALIZED */
 }
 return stop(c);
}
static int dispatch_locked(SeCpu*c,SeDInput8*p,uint64_t target){
 if(target>=thunk+0x1000&&target<thunk+0x1000+device_slots*16)return device_dispatch(c,p,target);
 if(!p||!p->refs||!p->events_owned||target<thunk||target>=thunk+11*16||(target-thunk)%16||se_winarg(c,0)!=p->base+0x8000||se_load(c,p->base+0x8000,8)!=p->base)return c->error?c->error:stop(c);
 if(!se_ptr(c,c->r[4],8,0))return c->error;unsigned slot=(unsigned)((target-thunk)/16);
 if(slot==0){uint64_t guid=se_winarg(c,1),output=se_winarg(c,2);uint8_t*iid=se_ptr(c,guid,16,0);if(!iid||!output||!se_ptr(c,output,8,1))return c->error?c->error:stop(c);
  if(memcmp(iid,iid_unknown,16)&&memcmp(iid,iid_di8a,16)){se_store(c,output,0,8);return done(c,0x80004002);}
  if(p->refs==UINT32_MAX)return stop(c);++p->refs;se_store(c,output,p->base+0x8000,8);return done(c,0);
 }
 if(slot==1){if(p->refs==UINT32_MAX)return stop(c);return done(c,++p->refs);}
 if(slot==2){uint32_t left=--p->refs;if(!left&&!has_devices(p))close_context(p);return done(c,left);}
 if(slot==3){
  uint64_t guid=se_winarg(c,1),output=se_winarg(c,2),outer=se_winarg(c,3);if(c->error)return c->error;
  uint8_t*device=se_ptr(c,guid,16,0);if(!device||!output||!se_ptr(c,output,8,1))return c->error?c->error:stop(c);
  unsigned kind=!memcmp(device,guid_keyboard,16)?1:(!memcmp(device,guid_mouse,16)?2:0);if(outer||!kind)return stop(c);
  unsigned index=0;while(index<device_capacity&&p->devices[index].refs)++index;if(index==device_capacity)return stop(c);
  uint64_t object=p->base+0x8100+16*index,table=p->base+0x100;
  if(!se_ptr(c,object,8,1)||!se_ptr(c,table,device_slots*8,1))return c->error;
  if(kind==1){int keys=0;const Uint8*state=SDL_GetKeyboardState(&keys);if(!state||keys<SDL_NUM_SCANCODES)return done(c,0x80004005);}
  for(unsigned i=0;i<device_slots;++i)se_store(c,table+8*i,thunk+0x1000+16*i,8);
  p->devices[index]=(SeInputDevice){.refs=1,.kind=kind};se_store(c,object,table,8);se_store(c,output,object,8);return done(c,0);
 }
 return stop(c);
}

int se_dinput8_create(SeCpu*c,SeDInput8*p){if(!p)return stop(c);if(pthread_mutex_lock(&p->gate))return stop(c);int rc=create_locked(c,p);pthread_mutex_unlock(&p->gate);return rc;}
int se_dinput8_dispatch(SeCpu*c,SeDInput8*p,uint64_t target){if(!p)return stop(c);if(pthread_mutex_lock(&p->gate))return stop(c);uint64_t object=c->r[1];int rc=dispatch_locked(c,p,target);
 if(p->focus_trace&&target>=thunk+0x1000){unsigned slot=(unsigned)((target-thunk-0x1000)/16);if(slot>=7&&slot<=10){--p->focus_trace;fprintf(stderr,"dinput8_focus_trace slot=%u object=0x%llx result=0x%llx status=%d focused=%d\n",slot,(unsigned long long)object,(unsigned long long)c->r[0],rc,p->focused);}}
 pthread_mutex_unlock(&p->gate);return rc;}
