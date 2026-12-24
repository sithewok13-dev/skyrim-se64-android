#include "xaudio27_api.h"
#include "abi.h"
#include "crt.h"
#include "xwma_native64.h"
#include "core_plan64.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dlfcn.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <stdatomic.h>
#include <errno.h>
#include <sched.h>
#include <sys/resource.h>
#include "original_reverb64.h"
#include "nt_diag64.h" /* R21 audiotf1: opt-in audio sub-category hooks (no-ops when off) */
/* Native reverb owns a separate private VM: its guest instructions do not
 * appear in the game's SeCpu::steps. Opt-in thread CPU accounting keeps that
 * cost distinct from turn waiting and from the AAudio data callback. */
typedef struct{int enabled;uint64_t calls,cpu_ns;}SeXAudioNativeCost64;
static _Thread_local SeXAudioNativeCost64 se_xaudio_native_cost64;
typedef struct{SeCpu*cpu;SeXAudioMixerTurn64 hooks;_Atomic uint32_t*busy;unsigned native_block;unsigned turnfree;}SeXAudioNativeTurn64;
static _Thread_local SeXAudioNativeTurn64 se_xaudio_native_turn64;
static uint64_t mixer_cpu_clock64(void){
 struct timespec ts;if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&ts))return 0;
 return (uint64_t)ts.tv_sec*UINT64_C(1000000000)+(uint64_t)ts.tv_nsec;
}
static int original_process_accounted64(const SeOriginalReverbOps64*ops,SeOriginalReverb64*object,
 const float*in,float*out,uint32_t frames,uint32_t flags,uint32_t enabled,uint32_t*out_flags,uint32_t*out_frames){
 SeXAudioNativeTurn64*t=&se_xaudio_native_turn64;
 /* The provider still owns audio_lock. Only the isolated original VM and
  * host-owned PCM are touched until resume. Contended guest API callers must
  * release their turns while waiting for that lock (alock below).
  * R21 audiotf2: a turn-free pass holds NO turn, so there is nothing to lend
  * around the isolated original DSP (the same exclusion native_effects_block64
  * already relies on: the mixer owns audio_lock across the whole pass). The
  * per-frame lend of the turn-bound mode would refuse (!t->held) and stop the
  * dedicated worker with SE_TARGET - the N3w live-flip worker death. */
 int suspended=t->cpu&&t->hooks.suspend&&!t->native_block&&!t->turnfree;
 if(suspended&&t->busy)atomic_fetch_add_explicit(t->busy,1,memory_order_acq_rel);
 if(suspended&&t->hooks.suspend(t->hooks.context,t->cpu)){
  if(t->busy)atomic_fetch_sub_explicit(t->busy,1,memory_order_release);return SE_TARGET;
 }
 uint64_t before=se_xaudio_native_cost64.enabled?mixer_cpu_clock64():0;
 int rc=ops->process(object,in,out,frames,flags,enabled,out_flags,out_frames);
 if(se_xaudio_native_cost64.enabled){se_xaudio_native_cost64.cpu_ns+=mixer_cpu_clock64()-before;se_xaudio_native_cost64.calls++;}
 int resume_bad=suspended&&t->hooks.resume(t->hooks.context,t->cpu);
 if(suspended&&t->busy)atomic_fetch_sub_explicit(t->busy,1,memory_order_release);
 if(resume_bad)return SE_TARGET;
 return rc;
}
/* Recorded legacy transports need not implement the opt-in endpoint query. */
#pragma weak se_audio_endpoint64
#pragma weak se_audio_state64

/* DirectX SDK June 2010 XAudio2.7 guest ABI. All SDK structures use pack(1).
 * These are guest-width records, never native pointers. SDK provenance and
 * independent layout extraction are recorded by check_xapo_sdk_layout.py. */
#include <stddef.h>
#define SE_XAPO_REVERB_BYTES 52u
#define SE_XAPO_REVERB_MAX_CHANNELS 2u
#define SE_XAPO_REVERB_MAX_RATE 48000u
#define SE_XAPO_REVERB_EARLY_CAP 14401u
#define SE_XAPO_REVERB_LINE_CAP 6724u
#define SE_XAPO_REVERB_REAR_CAP 241u
#pragma pack(push,1)
typedef struct {
 float wet_dry_mix;uint32_t reflections_delay;
 uint8_t reverb_delay,rear_delay,position_left,position_right,position_matrix_left,position_matrix_right;
 uint8_t early_diffusion,late_diffusion,low_eq_gain,low_eq_cutoff,high_eq_gain,high_eq_cutoff;
 float room_filter_freq,room_filter_main,room_filter_hf,reflections_gain,reverb_gain,decay_time,density,room_size;
} SeXapoReverbParameters64;
typedef struct {float wet_dry_mix;int32_t room,room_hf;float rolloff,decay,decay_hf;int32_t reflections;float reflections_delay;int32_t reverb;float reverb_delay,diffusion,density,hf_reference;} SeXapoI3dl2Parameters64;
typedef struct {uint8_t clsid[16];uint16_t name[256],copyright[256];uint32_t major,minor,flags,min_in,max_in,min_out,max_out;} SeXapoRegistration64;
typedef struct {uint64_t format;uint32_t max_frames;} SeXapoLock64;
typedef struct {uint64_t buffer;uint32_t flags,frames;} SeXapoProcess64;
typedef struct {uint64_t effect;uint32_t initial_state,output_channels;} SeXapoEffectDescriptor64;
typedef struct {uint32_t count;uint64_t descriptors;} SeXapoEffectChain64;
typedef struct {uint64_t peak,rms;uint32_t channels;} SeXapoMeter64;
#pragma pack(pop)
#define XAPO_SIZE(t,n) _Static_assert(sizeof(t)==(n),#t " SDK size")
#define XAPO_OFF(t,f,n) _Static_assert(offsetof(t,f)==(n),#t "." #f " SDK offset")
XAPO_SIZE(SeXapoReverbParameters64,52);
XAPO_OFF(SeXapoReverbParameters64,wet_dry_mix,0);XAPO_OFF(SeXapoReverbParameters64,reflections_delay,4);
XAPO_OFF(SeXapoReverbParameters64,reverb_delay,8);XAPO_OFF(SeXapoReverbParameters64,rear_delay,9);
XAPO_OFF(SeXapoReverbParameters64,position_left,10);XAPO_OFF(SeXapoReverbParameters64,position_right,11);
XAPO_OFF(SeXapoReverbParameters64,position_matrix_left,12);XAPO_OFF(SeXapoReverbParameters64,position_matrix_right,13);
XAPO_OFF(SeXapoReverbParameters64,early_diffusion,14);XAPO_OFF(SeXapoReverbParameters64,late_diffusion,15);
XAPO_OFF(SeXapoReverbParameters64,low_eq_gain,16);XAPO_OFF(SeXapoReverbParameters64,low_eq_cutoff,17);
XAPO_OFF(SeXapoReverbParameters64,high_eq_gain,18);XAPO_OFF(SeXapoReverbParameters64,high_eq_cutoff,19);
XAPO_OFF(SeXapoReverbParameters64,room_filter_freq,20);XAPO_OFF(SeXapoReverbParameters64,room_filter_main,24);
XAPO_OFF(SeXapoReverbParameters64,room_filter_hf,28);XAPO_OFF(SeXapoReverbParameters64,reflections_gain,32);
XAPO_OFF(SeXapoReverbParameters64,reverb_gain,36);XAPO_OFF(SeXapoReverbParameters64,decay_time,40);
XAPO_OFF(SeXapoReverbParameters64,density,44);XAPO_OFF(SeXapoReverbParameters64,room_size,48);
XAPO_SIZE(SeXapoI3dl2Parameters64,52);XAPO_OFF(SeXapoI3dl2Parameters64,room,4);XAPO_OFF(SeXapoI3dl2Parameters64,hf_reference,48);
XAPO_OFF(SeXapoI3dl2Parameters64,wet_dry_mix,0);
XAPO_OFF(SeXapoI3dl2Parameters64,room,4);
XAPO_OFF(SeXapoI3dl2Parameters64,room_hf,8);
XAPO_OFF(SeXapoI3dl2Parameters64,rolloff,12);
XAPO_OFF(SeXapoI3dl2Parameters64,decay,16);
XAPO_OFF(SeXapoI3dl2Parameters64,decay_hf,20);
XAPO_OFF(SeXapoI3dl2Parameters64,reflections,24);
XAPO_OFF(SeXapoI3dl2Parameters64,reflections_delay,28);
XAPO_OFF(SeXapoI3dl2Parameters64,reverb,32);
XAPO_OFF(SeXapoI3dl2Parameters64,reverb_delay,36);
XAPO_OFF(SeXapoI3dl2Parameters64,diffusion,40);
XAPO_OFF(SeXapoI3dl2Parameters64,density,44);
XAPO_OFF(SeXapoI3dl2Parameters64,hf_reference,48);
XAPO_OFF(SeXapoRegistration64,minor,1044);
XAPO_OFF(SeXapoRegistration64,min_in,1052);
XAPO_OFF(SeXapoRegistration64,max_in,1056);
XAPO_OFF(SeXapoRegistration64,min_out,1060);
XAPO_SIZE(SeXapoRegistration64,1068);XAPO_OFF(SeXapoRegistration64,name,16);XAPO_OFF(SeXapoRegistration64,copyright,528);
XAPO_OFF(SeXapoRegistration64,major,1040);XAPO_OFF(SeXapoRegistration64,flags,1048);XAPO_OFF(SeXapoRegistration64,max_out,1064);
XAPO_SIZE(SeXapoLock64,12);XAPO_OFF(SeXapoLock64,max_frames,8);
XAPO_SIZE(SeXapoProcess64,16);XAPO_OFF(SeXapoProcess64,flags,8);XAPO_OFF(SeXapoProcess64,frames,12);
XAPO_SIZE(SeXapoEffectDescriptor64,16);XAPO_OFF(SeXapoEffectDescriptor64,initial_state,8);XAPO_OFF(SeXapoEffectDescriptor64,output_channels,12);
XAPO_SIZE(SeXapoEffectChain64,12);XAPO_OFF(SeXapoEffectChain64,descriptors,4);
XAPO_SIZE(SeXapoMeter64,20);XAPO_OFF(SeXapoMeter64,rms,8);XAPO_OFF(SeXapoMeter64,channels,16);
#undef XAPO_SIZE
#undef XAPO_OFF
/* Independent four-line orthogonal feedback network, not Microsoft's
 * Princeton reverb. Every parameter controls its documented signal stage.
 * Mono ignores right-position fields; RearDelay only affects 5.1 rear outs.
 * Parameter changes preserve delay/filter history; Reset explicitly clears it.
 * See xapo27-profile.md for the approximation and unsupported graph profiles. */
typedef struct {
 uint32_t sample_rate,channels,output_channels,early_pos,rear_pos,line_pos[2][4],line_len[4],diff_pos,diff_len;
 float *early[2],*line[2][4];float rear[2][SE_XAPO_REVERB_REAR_CAP],diff[2][18];
 float low[2][4],high[2][4],room[2];
 float wet,early_gain,late_gain,main_gain,hf_gain,room_alpha,low_alpha,high_alpha;
 float feedback[4][3],early_diffusion,late_diffusion,density,position[2],matrix[2];
 SeXapoReverbParameters64 parameters;uint32_t initialized;
 SeOriginalReverb64*original;const SeOriginalReverbOps64*original_ops;int original_error;uint32_t original_hresult;
} SeXapoReverbDSP64;
static inline SeXapoReverbParameters64 se_xapo_reverb_default64(void){
 SeXapoReverbParameters64 p;memset(&p,0,sizeof(p));p.wet_dry_mix=100;p.reflections_delay=5;p.reverb_delay=5;p.rear_delay=5;
 p.position_left=p.position_right=6;p.position_matrix_left=p.position_matrix_right=27;p.early_diffusion=p.late_diffusion=8;
 p.low_eq_gain=8;p.low_eq_cutoff=4;p.high_eq_gain=8;p.high_eq_cutoff=4;p.room_filter_freq=5000;
 p.decay_time=1;p.density=p.room_size=100;return p;
}
static inline int se_xapo_reverb_parameters_valid64(const SeXapoReverbParameters64*p){
 return p&&isfinite(p->wet_dry_mix)&&p->wet_dry_mix>=0&&p->wet_dry_mix<=100&&p->reflections_delay<=300&&p->reverb_delay<=85&&p->rear_delay<=5&&
  p->position_left<=30&&p->position_right<=30&&p->position_matrix_left<=30&&p->position_matrix_right<=30&&p->early_diffusion<=15&&p->late_diffusion<=15&&
  p->low_eq_gain<=12&&p->low_eq_cutoff<=9&&p->high_eq_gain<=8&&p->high_eq_cutoff<=14&&isfinite(p->room_filter_freq)&&p->room_filter_freq>=20&&p->room_filter_freq<=20000&&
  isfinite(p->room_filter_main)&&p->room_filter_main>=-100&&p->room_filter_main<=0&&isfinite(p->room_filter_hf)&&p->room_filter_hf>=-100&&p->room_filter_hf<=0&&
  isfinite(p->reflections_gain)&&p->reflections_gain>=-100&&p->reflections_gain<=20&&isfinite(p->reverb_gain)&&p->reverb_gain>=-100&&p->reverb_gain<=20&&
  !isnan(p->decay_time)&&p->decay_time>=0.1f&&isfinite(p->density)&&p->density>=0&&p->density<=100&&isfinite(p->room_size)&&p->room_size>=0&&p->room_size<=100;
}
static inline void se_xapo_reverb_reset64(SeXapoReverbDSP64*d){
 if(!d||!d->initialized)return;
 if(d->original){d->original_error=d->original_ops->reset(d->original);return;}
 for(uint32_t ch=0;ch<d->channels;ch++){memset(d->early[ch],0,SE_XAPO_REVERB_EARLY_CAP*sizeof(float));for(uint32_t k=0;k<4;k++)memset(d->line[ch][k],0,SE_XAPO_REVERB_LINE_CAP*sizeof(float));}
 memset(d->rear,0,sizeof(d->rear));memset(d->diff,0,sizeof(d->diff));memset(d->low,0,sizeof(d->low));memset(d->high,0,sizeof(d->high));memset(d->room,0,sizeof(d->room));
 d->early_pos=d->rear_pos=d->diff_pos=0;memset(d->line_pos,0,sizeof(d->line_pos));
}
static inline void se_xapo_reverb_destroy64(SeXapoReverbDSP64*d){
 if(!d)return;if(d->original){if(d->initialized)d->original_error=d->original_ops->unlock(d->original);d->initialized=0;return;}for(uint32_t ch=0;ch<2;ch++){free(d->early[ch]);for(uint32_t k=0;k<4;k++)free(d->line[ch][k]);}memset(d,0,sizeof(*d));
}
static inline float xapo_alpha(float hz,uint32_t rate){return 1.0f-expf(-6.2831853071795864769f*hz/(float)rate);}
static inline void se_xapo_reverb_set_parameters64(SeXapoReverbDSP64*d,const SeXapoReverbParameters64*p){
 if(!d||!d->initialized||!se_xapo_reverb_parameters_valid64(p))return;d->parameters=*p;
 if(d->original){d->original_error=d->original_ops->parameters(d->original,&d->parameters,52,1);return;}
 static const float seconds[4]={0.0297f,0.0371f,0.0411f,0.0437f};float scale=0.5f+p->room_size/200.0f;
 d->wet=p->wet_dry_mix*0.01f;d->early_gain=powf(10,p->reflections_gain/20);d->late_gain=powf(10,p->reverb_gain/20);
 d->main_gain=powf(10,p->room_filter_main/20);d->hf_gain=powf(10,p->room_filter_hf/20);d->room_alpha=xapo_alpha(p->room_filter_freq,d->sample_rate);
 d->low_alpha=xapo_alpha(50.0f*(p->low_eq_cutoff+1),d->sample_rate);d->high_alpha=xapo_alpha(1000.0f+500.0f*p->high_eq_cutoff,d->sample_rate);
 d->early_diffusion=p->early_diffusion/15.0f;d->late_diffusion=p->late_diffusion/15.0f;d->density=p->density*0.01f;
 d->position[0]=p->position_left/30.0f;d->position[1]=p->position_right/30.0f;d->matrix[0]=p->position_matrix_left/30.0f;d->matrix[1]=p->position_matrix_right/30.0f;
 for(uint32_t k=0;k<4;k++){
  d->line_len[k]=(uint32_t)lrintf(seconds[k]*scale*d->sample_rate)+(p->reverb_delay*d->sample_rate)/1000u+1;
  float sec=(float)d->line_len[k]/d->sample_rate;
  float ratios[3]={powf(10,((float)p->low_eq_gain-8)/20),1,powf(10,((float)p->high_eq_gain-8)/20)};
  for(unsigned band=0;band<3;band++)d->feedback[k][band]=powf(10,-3.0f*sec/(p->decay_time*ratios[band]));
  for(unsigned ch=0;ch<d->channels;ch++)d->line_pos[ch][k]%=d->line_len[k];
 }
}
static inline int se_xapo_reverb_init64(SeXapoReverbDSP64*d,uint32_t rate,uint32_t channels,uint32_t out_channels,uint32_t frames){
 if(!d||rate<20000||rate>48000||channels<1||channels>2)return 0;
 if(d->original){d->original_error=d->original_ops->lock(d->original,rate,channels,out_channels,frames,&d->original_hresult);if(d->original_error||d->original_hresult)return 0;d->sample_rate=rate;d->channels=channels;d->output_channels=out_channels;d->initialized=1;return 1;}
 memset(d,0,sizeof(*d));d->sample_rate=rate;d->channels=d->output_channels=channels;d->diff_len=(17*rate)/48000u+1;
 for(uint32_t ch=0;ch<channels;ch++){d->early[ch]=calloc(SE_XAPO_REVERB_EARLY_CAP,sizeof(float));if(!d->early[ch])goto fail;for(uint32_t k=0;k<4;k++){d->line[ch][k]=calloc(SE_XAPO_REVERB_LINE_CAP,sizeof(float));if(!d->line[ch][k])goto fail;}}
 d->initialized=1;SeXapoReverbParameters64 defaults=se_xapo_reverb_default64();se_xapo_reverb_set_parameters64(d,&defaults);return 1;
fail:se_xapo_reverb_destroy64(d);return 0;
}
static inline void se_xapo_reverb_process_frame64(SeXapoReverbDSP64*d,const float*input,float*output,int enabled){
 if(!d||!d->initialized||!input||!output)return;
 if(d->original){uint32_t flags=1,frames=1;d->original_error=original_process_accounted64(d->original_ops,d->original,input,output,1,1,enabled!=0,&flags,&frames);if(!d->original_error&&(flags>1||frames!=1))d->original_error=SE_TARGET;return;}
 float dry[2]={input[0],d->channels==2?input[1]:input[0]};
 if(!enabled){for(unsigned ch=0;ch<d->output_channels;ch++)output[ch]=ch<d->channels?dry[ch]:0;return;}
 const SeXapoReverbParameters64*p=&d->parameters;uint32_t delay=(p->reflections_delay*d->sample_rate)/1000u;
 float early[2]={0},late[2]={0},wet[2]={0};
 for(unsigned ch=0;ch<d->channels;ch++){
  float in=dry[ch],tap=delay?d->early[ch][(d->early_pos+SE_XAPO_REVERB_EARLY_CAP-delay)%SE_XAPO_REVERB_EARLY_CAP]:in;d->early[ch][d->early_pos]=in;
  /* One allpass diffuser blended with the direct early tap. */
  float old=d->diff[ch][d->diff_pos],ap=old-0.5f*tap;d->diff[ch][d->diff_pos]=tap+0.5f*ap;
  early[ch]=tap+(ap-tap)*d->early_diffusion;
  float z[4],mix[4];for(unsigned k=0;k<4;k++)z[k]=d->line[ch][k][d->line_pos[ch][k]];
  mix[0]=0.5f*(z[0]+z[1]+z[2]+z[3]);mix[1]=0.5f*(z[0]-z[1]+z[2]-z[3]);mix[2]=0.5f*(z[0]+z[1]-z[2]-z[3]);mix[3]=0.5f*(z[0]-z[1]-z[2]+z[3]);
  for(unsigned k=0;k<4;k++){
   float v=z[k]+d->late_diffusion*(mix[k]-z[k]);
   d->low[ch][k]+=d->low_alpha*(v-d->low[ch][k]);d->high[ch][k]+=d->high_alpha*(v-d->high[ch][k]);
   float feedback=d->feedback[k][0]*d->low[ch][k]+d->feedback[k][1]*(d->high[ch][k]-d->low[ch][k])+d->feedback[k][2]*(v-d->high[ch][k]);
   uint32_t at=d->line_pos[ch][k];float injection=early[ch]*(k==0?1.0f:d->density)*0.125f;
   d->line[ch][k][at]=injection+feedback;d->line_pos[ch][k]=(at+1)%d->line_len[k];late[ch]+=z[k]*0.25f;
  }
 }
 for(unsigned ch=0;ch<d->channels;ch++){
  unsigned other=d->channels==2?1-ch:ch;float cross=d->matrix[ch]*0.5f;
  float e=early[ch]*(1-cross)+early[other]*cross,l=late[ch]*(1-cross)+late[other]*cross;
  float room=e*d->early_gain*(1-0.5f*d->position[ch])+l*d->late_gain*(0.25f+0.75f*d->position[ch]);
  d->room[ch]+=d->room_alpha*(room-d->room[ch]);wet[ch]=d->main_gain*(d->room[ch]+d->hf_gain*(room-d->room[ch]));
 }
 if(d->channels==1)wet[1]=wet[0];
 for(unsigned ch=0;ch<d->output_channels;ch++){
  if(ch<d->channels)output[ch]=dry[ch]*(1-d->wet)+wet[ch]*d->wet;
  else if(ch==4||ch==5){unsigned side=ch-4;uint32_t rear_delay=(p->rear_delay*d->sample_rate)/1000u;float r=rear_delay?d->rear[side][(d->rear_pos+SE_XAPO_REVERB_REAR_CAP-rear_delay)%SE_XAPO_REVERB_REAR_CAP]:wet[side];output[ch]=r*d->wet;}
  else output[ch]=ch==1?wet[1]*d->wet:0; /* no generated center or LFE */
 }
 d->rear[0][d->rear_pos]=wet[0];d->rear[1][d->rear_pos]=wet[1];
 d->early_pos=(d->early_pos+1)%SE_XAPO_REVERB_EARLY_CAP;d->rear_pos=(d->rear_pos+1)%SE_XAPO_REVERB_REAR_CAP;d->diff_pos=(d->diff_pos+1)%d->diff_len;
}
#define XAUDIO_ENGINE_SLOTS 32u
#define XAUDIO_VOICE_SLOTS 32u
#define XAUDIO_MAX_VOICES 768u
#define XAUDIO_MAX_BUFFERS 64u
#define XAUDIO_MAX_SENDS 8u
#define XAUDIO_MAX_EFFECTS 1u
#define XAUDIO_MAX_XAPOS 8u
#define XAUDIO2FX_VOLUMEMETER_BYTES 20u
#define XAUDIO_VOICE_THUNK UINT64_C(0x7009001000)
#define XAUDIO_VOICE_AREA UINT64_C(0x2000)
#define XAUDIO_VOICE_STRIDE UINT64_C(0x20)
#define XAUDIO_VOICE_VTABLE UINT64_C(0x8000)
/* One immutable vtable; disjoint 32-byte proxies at [0x2000,0x8000).
 * The old 0x300 stride collided with XAPO storage at 0xa000/0xb000.
 * Fill the existing proxy reservation without moving any published object,
 * vtable or XAPO identity. 768 is a simultaneous provider bound, not a
 * retail/game peak. Destroyed slots are still reused before extending it. */
#define XAUDIO_E_NOINTERFACE UINT32_C(0x80004002)
#define XAUDIO_E_FAIL UINT32_C(0x80004005)
#define XAUDIO_E_INVALIDARG UINT32_C(0x80070057)
#define XAUDIO2_MAX_AUDIO_CHANNELS 64u
#define XAUDIO2_MAX_VOLUME_LEVEL 16777216.0f /* XAUDIO2_MAX_VOLUME_LEVEL = 2^24 */
#define XAUDIO2_MIN_SAMPLE_RATE 1000u
#define XAUDIO2_MAX_SAMPLE_RATE 200000u
#define XAUDIO2_QUANTUM_DENOMINATOR 100u
#define XAUDIO2_MAX_MATRIX_COEFFICIENTS (XAUDIO2_MAX_AUDIO_CHANNELS*XAUDIO2_MAX_AUDIO_CHANNELS)
#define XAUDIO2_NATIVE_OUTPUT_CHANNELS 2u
#define XAUDIO2_NATIVE_OUTPUT_RATE 48000u
/* XAudio2 2.7 SDK error family (0x8896): an API call or one of its
 * arguments/data was illegal. Used for WMA buffer/table mismatches and
 * corrupt WMA packets surfaced at SubmitSourceBuffer (round21:se64-glm-xwma). */
#define XAUDIO2_E_INVALID_CALL UINT32_C(0x88960001)
#define XAUDIO2_E_XAPO_CREATION_FAILED UINT32_C(0x88960003)
#define XAPO_E_FORMAT_UNSUPPORTED UINT32_C(0x88970001)
#define XAUDIO_E_NOTIMPL UINT32_C(0x80004001)
#define XAUDIO_XAPO_VTABLE_OFFSET UINT64_C(0xa000)
#define XAUDIO_XAPO_PARAMETERS_VTABLE_OFFSET UINT64_C(0xa100)
#define XAUDIO_XAPO_REGISTRATION_OFFSET UINT64_C(0xa200)
#define XAUDIO_XAPO_FORMAT_OFFSET UINT64_C(0xa700)
#define XAUDIO_XAPO_OBJECT_OFFSET UINT64_C(0xb000)
#define XAUDIO_XAPO_OBJECT_STRIDE UINT64_C(0x20)
_Static_assert(XAUDIO_VOICE_AREA + XAUDIO_MAX_VOICES*XAUDIO_VOICE_STRIDE <= XAUDIO_VOICE_VTABLE,"voice proxies must not overlap shared vtable");
_Static_assert(XAUDIO_VOICE_VTABLE + XAUDIO_VOICE_SLOTS*8 <= XAUDIO_XAPO_VTABLE_OFFSET,"voice vtable must not overlap XAPO storage");
#define XAUDIO_DEVICE_DETAILS_BYTES 1068u
/* Native-mixer mode: the guest graph is mixed by a host thread that never
 * touches SeCpu. Guest voice callbacks are appended to a bounded event ring
 * and delivered later by the embedder on a guest execution turn. */
#define XAUDIO_EVENT_CAP 1024u
#define XAUDIO_ENGINE_CALLBACK_MAX 16u
#define XAUDIO_EVENT_STORAGE (XAUDIO_EVENT_CAP+XAUDIO_ENGINE_CALLBACK_MAX)
/* PCM snapshots and compressed submissions keep the existing per-buffer and
 * aggregate admission budgets. Decoded xWMA uses one256KiB window and one
 * <=256KiB packet carry per voice, regardless of a file's decoded length.
 * FFmpeg codec state is separate from these audio storage budgets. */
#define XAUDIO_NATIVE_BUFFER_MAX UINT32_C(64*1024*1024)
#define XAUDIO_NATIVE_TOTAL_MAX UINT64_C(256*1024*1024)
typedef struct{uint32_t voice,which;uint64_t value,object,registration;uint32_t error;}SeXAudioEvent;
typedef struct{uint64_t object,methods[3],registration;}SeXAudioEngineCallback;
typedef struct{uint64_t object,xapo,parameters;uint32_t locked,inplace;}SeXAudioGuestEffect64;
typedef struct{uint64_t data,context;uint32_t bytes,start,end,cursor,loop_begin,loop_end,loops_left,loops_total,flags,native_ready;uint8_t started;uint8_t*native;SeXwmaStream64*wma_stream;SeXwmaChunk64*wma_chunk;uint64_t wma_begin;}SeXAudioBuffer;
typedef struct{uint32_t type;float frequency,one_over_q;}SeXAudioFilterParameters;
typedef struct{SeXAudioFilterParameters parameters;float low[XAUDIO2_MAX_AUDIO_CHANNELS],band[XAUDIO2_MAX_AUDIO_CHANNELS];}SeXAudioFilter;
typedef struct{uint64_t object,callback_object,callbacks[7],flush_contexts[XAUDIO_MAX_BUFFERS],samples_played;uint32_t kind,alive,flags,creation_flags,channels,rate,processing_stage,bits,format,block_align,queued,head,tail,flush_count,reset_samples,wma_active,send_count,send_index[XAUDIO_MAX_SENDS],send_matrix_explicit[XAUDIO_MAX_SENDS],effect_count,effect_index[XAUDIO_MAX_EFFECTS],effect_enabled[XAUDIO_MAX_EFFECTS];SeXAudioGuestEffect64 guest_effect;SeXwmaDecoder64*wma;SeXwmaStream64*wma_stream;double phase,sample_frac;float max_ratio,ratio,volume,channel_volume[XAUDIO2_MAX_AUDIO_CHANNELS],matrix[16],send_matrix[XAUDIO_MAX_SENDS][XAUDIO2_MAX_MATRIX_COEFFICIENTS];SeXAudioBuffer buffers[XAUDIO_MAX_BUFFERS];
 /* Retail 2.7 getters report the last requested values, including changes
  * belonging to an uncommitted operation set. The mixer reads active state. */
 float requested_volume,requested_channels[XAUDIO2_MAX_AUDIO_CHANNELS];
 float requested_matrix[XAUDIO_MAX_SENDS][XAUDIO2_MAX_MATRIX_COEFFICIENTS];
 uint32_t send_flags[XAUDIO_MAX_SENDS];SeXAudioFilter filter,send_filter[XAUDIO_MAX_SENDS];
}SeXAudioVoice;
/* Bounded host-owned copies: guest arrays may be freed after a setter returns.
 * Capacity exhaustion is an explicit provider stop, never a Windows HRESULT. */
#define XAUDIO_MAX_OPERATIONS 1024u
typedef struct SeXAudioOperation{struct SeXAudioOperation*next;uint32_t id,voice,slot,index,bytes;unsigned char data[];}SeXAudioOperation;
typedef struct{uint64_t xapo_object,parameters_object;uint32_t alive,refs,generation,kind,attached_voice,locked,channels,rate,max_frames,meter_samples;float meter_peak[XAUDIO2_MAX_AUDIO_CHANNELS],meter_rms[XAUDIO2_MAX_AUDIO_CHANNELS],meter_sumsq[XAUDIO2_MAX_AUDIO_CHANNELS];SeXapoReverbParameters64 reverb_parameters;SeXapoReverbDSP64 reverb;}SeXAudioEffect;
struct SeXAudio27{uint64_t base,object,engine;uint32_t refs,generation,voice_count,xapo_generation;SeAudioBackend64*backend;SeXAudioVoice voices[XAUDIO_MAX_VOICES];SeXAudioEffect xapos[XAUDIO_MAX_XAPOS];void*original_library;const SeOriginalReverbOps64*original_ops;int approximate_reverb,null_mixer,reverb_bypass;int master_index,native_open,native_started,engine_started,virtual_null_device;FILE*null_sink;
 /* Fields below only change while the embedder owns the guest turn, except
  * where noted; the native mixer thread serializes through audio_lock. */
 pthread_mutex_t audio_lock;uint32_t native_mix,mixer_run,mix_skips,mix_errors,native_bytes,period_frames;double output_resample_phase;pthread_t mixer_thread;int mixer_joined,managed_mixer;
 SeXAudioEvent events[XAUDIO_EVENT_STORAGE];uint32_t event_head,event_count;SeXAudioEngineCallback engine_callbacks[XAUDIO_ENGINE_CALLBACK_MAX];uint32_t engine_callback_count,critical_error;_Atomic uint32_t callback_depth,foreign_retry;uint64_t next_registration;
 /* R21 audiotf1 'a': turnfree = the native mix pass runs under audio_lock only;
  * guest seams (callbacks, guest XAPO Process) borrow the turn for exactly the
  * guest invocation. pass_turnfree is the per-pass latch (written under
  * audio_lock; the switch applier also writes turnfree under audio_lock). */
 uint32_t turnfree,pass_turnfree;
 SeXAudioMixerGuest64 guest_mixer;SeXAudioMixerTurn64 native_turn;FILE*capture;uint64_t capture_frames;uint32_t capture_rate,capture_channels,mix_channels,callback_output;uint64_t delivered_frames;
 SeXAudioOperation*operations,*operation_tail;uint32_t operation_count;
 float*mix_bus;size_t mix_bus_cap;};
/* Guest callbacks can yield their process turn while another guest thread
 * calls XAudio. A global depth protects the live graph; this per-native-thread
 * scope distinguishes illegal same-callback lifecycle calls from another
 * thread that must wait for the processing pass to become idle. Scopes are
 * stack-owned, including reentrant guest XAPO calls from ordinary API threads. */
typedef struct SeXAudioCallbackScope64{SeXAudio27*proxy;struct SeXAudioCallbackScope64*previous;}SeXAudioCallbackScope64;
static _Thread_local SeXAudioCallbackScope64*callback_scope64;
static void callback_begin64(SeXAudio27*p,SeXAudioCallbackScope64*s){
 s->proxy=p;s->previous=callback_scope64;callback_scope64=s;p->callback_depth++;
}
static void callback_end64(SeXAudio27*p,SeXAudioCallbackScope64*s){
 callback_scope64=s->previous;p->callback_depth--;
}
/* R21 audiotf1 'a' (se64.nt "2a"): turn-free mixing. On Windows the XAudio2
 * engine thread is a native thread that mixes concurrently with the game; the
 * game only ever touches engine state through XAudio2 API calls (serialized
 * here by audio_lock) and owns a submitted buffer until its OnBufferEnd fires.
 * In native-mix mode the mixer reads ONLY the submit-time host PCM snapshot,
 * so the whole pass needs no process turn: it runs under audio_lock. Guest
 * code still requires the recompiler turn, so every guest seam (voice/engine
 * callback, guest XAPO Process) takes the worker turn for exactly the guest
 * invocation, with audio_lock dropped first exactly like the turn-bound path
 * (callbacks may call back into the API; nobody waits for audio_lock while
 * holding the turn, so turn and audio_lock never form a cycle).
 * Provable no-ops when 'a' is off: one TLS+flag load per seam. */
static _Thread_local unsigned se_xaudio_mixer_thread64; /* 1 on the native mixer thread */
static _Thread_local SeCpu*se_xaudio_tf_cpu64;          /* 'a': the dedicated worker CPU */
static _Thread_local unsigned se_xaudio_seam_depth64;   /* nested guest seams keep the first turn */
static _Thread_local SeCpu*se_xaudio_seam_cpu64;
/* returns 1 = this seam borrowed the turn, 0 = nothing to do, -1 = fatal */
static int seam_turn_in64(SeXAudio27*p,SeCpu**io){
 if(!p->pass_turnfree||!se_xaudio_mixer_thread64||se_xaudio_seam_depth64)return 0;
 SeCpu*c=*io;
 if(!c){ /* no inline context: fetch the worker CPU so the guest call really runs */
  c=se_xaudio_tf_cpu64;if(!c)return 0;
  *io=c;
 }
 if(p->guest_mixer.enter&&p->guest_mixer.enter(p->guest_mixer.context,&c))return -1;
 se_xaudio_seam_depth64=1;se_xaudio_seam_cpu64=c;
 return 1;
}
static void seam_turn_out64(SeXAudio27*p,int held){
 (void)p;
 if(held!=1||!se_xaudio_seam_depth64)return;
 SeCpu*c=se_xaudio_seam_cpu64;se_xaudio_seam_depth64=0;se_xaudio_seam_cpu64=NULL;
 if(c&&p->guest_mixer.leave)p->guest_mixer.leave(p->guest_mixer.context,c);
}
int se_xaudio27_foreign_callback64(SeXAudio27*p){
 if(!p)return SE_AUDIO_ARGUMENT;
 for(SeXAudioCallbackScope64*s=callback_scope64;s;s=s->previous)if(s->proxy==p)return 0;
 return atomic_load_explicit(&p->callback_depth,memory_order_acquire)!=0;
}
/* A lifecycle call (DestroyVoice / final Release) from an ordinary API thread can meet a processing pass that began after the route's graph wait
 * observed an idle mixer (the isolated reverb DSP runs outside the guest turn). Real XAudio2 blocks until the pass retires; the route retries the
 * refused call (which changed no state) after waiting again. The provider only raises this flag for a callback owned by ANOTHER native thread. */
static int foreign_refusal64(SeXAudio27*p,const char*what){
 if(!se_xaudio27_foreign_callback64(p))return 0;
 atomic_store_explicit(&p->foreign_retry,1,memory_order_release);
 static _Atomic unsigned logs;if(atomic_fetch_add(&logs,1)<16)fprintf(stderr,"xaudio27_foreign_callback_retry what=%s depth=%u\n",what,atomic_load_explicit(&p->callback_depth,memory_order_acquire));
 return 1;
}
int se_xaudio27_take_foreign_retry64(SeXAudio27*p){return p?(int)atomic_exchange_explicit(&p->foreign_retry,0,memory_order_acq_rel):0;}
static int endpoint_info64(SeXAudio27*p,SeAudioEndpoint64*out){
 *out=(SeAudioEndpoint64){.rate=48000,.channels=2,.channel_mask=3};
 if(se_audio_endpoint64&&se_audio_endpoint64(p->backend,p->engine,out)==SE_AUDIO_OK)return out->callback_mode!=0;
 return 0;
}
static const uint8_t clsid[16]={0x85,0x86,0x50,0x5a,0x54,0xa2,0xba,0x4f,0x9b,0x82,0x9a,0x24,0xb0,3,6,0xaf};
static const uint8_t iid[16]={0x58,0x1f,0xcf,0x8b,0xe7,0x9f,0x83,0x45,0x8a,0xc6,0xe2,0xad,0xc4,0x65,0xc8,0xbb};
static const uint8_t unknown[16]={0,0,0,0,0,0,0,0,0xc0,0,0,0,0,0,0,0x46};
static const uint8_t iid_legacy_xapo[16]={1,192,11,169,151,232,151,232,85,228,158,71,0,0,0,0};
static const uint8_t iid_legacy_parameters[16]={1,192,11,169,151,232,151,232,85,228,158,71,0,0,0,1};
static const uint8_t clsid_reverb[16]={0x0e,0x13,0x93,0x6a,0x53,0x1d,0xd1,0x41,0xa9,0xcf,0xe7,0x58,0x80,0x0b,0xb1,0x79};
static const uint8_t clsid_volume_meter[16]={0x5f,0x10,0xc1,0xca,0x9b,0x61,0x04,0x4d,0x83,0x1a,0x44,0xe1,0xcb,0xf1,0x2d,0x57};
/* CLSID_WICImagingFactory from the original static census (callsites
 * 0x140e5cb3e/0x140e5cc60, lazy accessor with graceful-failure caller).
 * Known but deliberately unimplemented: explicit stop, never an invented
 * HRESULT and never a fake REGDB_E_CLASSNOTREG. */
static const uint8_t clsid_wic[16]={0x62,0xf2,0xca,0xca,0x70,0x93,0x15,0x46,0xa1,0x3b,0x9f,0x55,0x39,0xda,0x4c,0x0a};
/* XAudio2 2.7 / June 2010 XAPO identities. Windows 8+ uses different
 * IIDs despite matching method order; asking a legacy guest effect for the
 * newer interface makes its genuine QueryInterface return E_NOINTERFACE. */
static const uint8_t iid_ixapo[16]={0x01,0xc0,0x0b,0xa9,0x97,0xe8,0x97,0xe8,0x55,0xe4,0x9e,0x47,0,0,0,0};
static const uint8_t iid_ixapo_parameters[16]={0x01,0xc0,0x0b,0xa9,0x97,0xe8,0x97,0xe8,0x55,0xe4,0x9e,0x47,0,0,0,1};
static int stop(SeCpu*c){return c->error=SE_TARGET;}
static int cocreate_locked(SeCpu*c,SeXAudio27*p,SeComThread*t,uint64_t logical);
static int dispatch_locked(SeCpu*c,SeXAudio27*p,uint64_t target);
static int xapo_dispatch_locked(SeCpu*c,SeXAudio27*p,uint64_t target,uint64_t object,int index,int parameters);
static int voice_dispatch_locked(SeCpu*c,SeXAudio27*p,uint64_t target);
static int done(SeCpu*c,uint64_t result,uint64_t ret){c->r[0]=result;c->rip=ret;c->r[4]+=8;return c->error;}
static int xapo_find(SeXAudio27*p,uint64_t object,int*parameters){
 if(!p||!object)return -1;
 for(unsigned i=0;i<p->xapo_generation;i++){
  SeXAudioEffect*x=&p->xapos[i];if(!x->alive)continue;
  if(object==x->xapo_object){if(parameters)*parameters=0;return (int)i;}
  if(object==x->parameters_object){if(parameters)*parameters=1;return (int)i;}
 }
 return -1;
}
static void xapo_release_internal(SeXAudioEffect*x){
 if(!x||!x->alive||!x->refs)return;
 if(--x->refs)return;
 se_xapo_reverb_destroy64(&x->reverb);if(x->reverb.original){int rc=x->reverb.original_ops->destroy(x->reverb.original);x->reverb.original=NULL;if(rc)x->reverb.original_error=rc;}x->alive=0;x->locked=0;x->attached_voice=UINT32_MAX;
}
static int xapo_build_tables(SeCpu*c,SeXAudio27*p){
 uint64_t vt=p->base+XAUDIO_XAPO_VTABLE_OFFSET,pvt=p->base+XAUDIO_XAPO_PARAMETERS_VTABLE_OFFSET;
 if(!se_ptr(c,vt,13*8,1)||!se_ptr(c,pvt,5*8,1))return c->error;
 for(unsigned i=0;i<13;i++)se_store(c,vt+8*i,SE_XAUDIO27_THUNK+16*i,8);
 for(unsigned i=0;i<5;i++)se_store(c,pvt+8*i,SE_XAUDIO27_THUNK+16*i,8);
 return c->error;
}
static int put_wide_ascii(SeCpu*c,uint64_t address,const char*text){
 for(uint32_t i=0;text[i];++i){if(i>=255)return stop(c);se_store(c,address+(uint64_t)i*2,(uint8_t)text[i],2);if(c->error)return c->error;}
 return SE_OK;
}
/* Host device names are UTF-8; XAUDIO2_DEVICE_DETAILS stores two UTF-16
 * strings. Reject malformed host names instead of truncating or misreporting
 * a physical endpoint. */
static int put_wide_utf8(SeCpu*c,uint64_t address,const char*text){
 const unsigned char*s=(const unsigned char*)text;uint32_t units=0;
 while(*s){uint32_t cp;unsigned n;
  if(*s<0x80){cp=*s;n=1;}
  else if((*s&0xe0)==0xc0){cp=*s&0x1f;n=2;if(cp<2)return stop(c);}
  else if((*s&0xf0)==0xe0){cp=*s&0x0f;n=3;}
  else if((*s&0xf8)==0xf0){cp=*s&7;n=4;}
  else return stop(c);
  for(unsigned i=1;i<n;i++){if(!s[i]||(s[i]&0xc0)!=0x80)return stop(c);cp=(cp<<6)|(s[i]&0x3f);}
  if((n==3&&cp<0x800)||(n==4&&cp<0x10000)||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return stop(c);
  if(cp<=0xffff){if(units>=255)return stop(c);se_store(c,address+(uint64_t)units++*2,cp,2);if(c->error)return c->error;}
  else{if(units>253)return stop(c);cp-=0x10000;se_store(c,address+(uint64_t)units++*2,0xd800+(cp>>10),2);if(c->error)return c->error;se_store(c,address+(uint64_t)units++*2,0xdc00+(cp&0x3ff),2);if(c->error)return c->error;}
  s+=n;
 }
 return SE_OK;
}
/* A machine with no enumerated output device still needs a real XAudio2
 * endpoint so the game's BSAudio factory can finish initialization. This is
 * an explicit virtual endpoint backed by the native backend's discard sink,
 * not a claim that a physical device exists. The virtual ID is stable and is
 * only exposed after the platform truthfully reports zero devices. */
static int device_count(SeCpu*c,SeXAudio27*p,int32_t*out){
 if(!p||!p->engine||!out)return stop(c);
 if(p->virtual_null_device){*out=1;return SE_OK;}
 /* The Android output opt-in changes only the native transport. Preserve the
  * accepted logical endpoint ID/count/format even when the physical route is
  * mono or surround. Do not force the backend null: it must still emit PCM. */
 SeAudioEndpoint64 endpoint;
 if(endpoint_info64(p,&endpoint)){p->virtual_null_device=1;*out=1;return SE_OK;}
 int32_t count=-1;int rc=se_audio_device_count64(p->backend,p->engine,&count);
 if(rc||count<0)return stop(c);
 if(!count){
  if(se_audio_force_null_sink64(p->backend,1)!=SE_AUDIO_OK)return stop(c);
  p->virtual_null_device=1;count=1;
 }
 *out=count;return SE_OK;
}
static int voice_index(SeXAudio27*p,uint64_t object){for(unsigned i=0;i<p->voice_count;i++)if(p->voices[i].alive&&p->voices[i].object==object)return (int)i;return -1;}
/* Default speaker-position mapping for the standard layouts. XAudio2 assigns
 * implicit layouts through 7.1; wider layouts require an explicit matrix.
 * Center and surround channels fold to the corresponding stereo side at
 * -3 dB, while LFE has no stereo destination. */
static void default_matrix(float*m,unsigned src,unsigned dst){
 memset(m,0,(size_t)src*dst*sizeof(float));if(!src||!dst)return;
 if(src==1){m[0]=1.0f;if(dst>1)m[1]=1.0f;return;}
 if(src>8||dst>8){for(unsigned s=0;s<src&&s<dst;s++)m[s*dst+s]=1.0f;return;}
 if(src==dst){for(unsigned s=0;s<src;s++)m[s*dst+s]=1.0f;return;}
 if(dst==2){
  m[0]=1.0f;if(src>1)m[1*2+1]=1.0f;
  if(src==3)return; /* FL, FR, LFE; stereo excludes LFE. */
  if(src==4){m[2*2+0]=0.7071067811865475f;m[3*2+1]=0.7071067811865475f;return;}
  m[2*2+0]=m[2*2+1]=0.7071067811865475f; /* center */
  if(src==5){m[3*2+0]=m[4*2+1]=0.7071067811865475f;return;}
  m[4*2+0]=m[5*2+1]=0.7071067811865475f; /* side pair */
  if(src==7){m[6*2+0]=m[6*2+1]=0.5f;return;}
  if(src==8){m[6*2+0]=m[7*2+1]=0.7071067811865475f;}
  return;
 }
 for(unsigned s=0;s<src;s++)m[s*dst+(s<dst?s:dst-1)]=1.0f;
}
static int reaches_master(SeXAudio27*p,unsigned from,unsigned target,unsigned depth){if(from==target)return 1;if(depth>XAUDIO_MAX_VOICES)return 0;SeXAudioVoice*v=&p->voices[from];for(unsigned i=0;i<v->send_count;i++)if(reaches_master(p,v->send_index[i],target,depth+1))return 1;return 0;}
static int source_copy_guest64(SeCpu*c,uint64_t address,uint64_t bytes,void*out){
 int saved=c->error;c->error=0;const void*p=se_ptr(c,address,bytes,0);int ok=p&&!c->error;c->error=saved;if(!ok)return 0;memcpy(out,p,(size_t)bytes);return 1;
}
static void rejection_log64(SeCpu*c,SeXAudio27*p,uint64_t target,const char*reason,int locked){
 if(!c)return;
 unsigned slot=target>=SE_XAUDIO27_VOICE_THUNK?(unsigned)((target-SE_XAUDIO27_VOICE_THUNK)/16):(unsigned)((target-SE_XAUDIO27_THUNK)/16);
 const char*method=target==SE_XAUDIO27_THUNK+128?"CreateSourceVoice":target==SE_XAUDIO27_THUNK+144?"CreateSubmixVoice":target==SE_XAUDIO27_THUNK+160?"CreateMasteringVoice":target==SE_XAUDIO27_VOICE_THUNK+336?"SubmitSourceBuffer":"route";
 flockfile(stderr);
 fprintf(stderr,"xaudio27_reject method=%s slot=%u reason=%s target=0x%llx status=%d",method,slot,reason,(unsigned long long)target,c->error);
 for(unsigned i=0;i<8;i++){SeCpu peek=*c;peek.error=0;uint64_t value=se_winarg(&peek,i);if(peek.error)fprintf(stderr," arg%u=unreadable",i);else fprintf(stderr," arg%u=0x%llx",i,(unsigned long long)value);}
 SeCpu peek=*c;peek.error=0;
 if(target==SE_XAUDIO27_THUNK+128){uint64_t fmt=se_winarg(&peek,2);uint8_t b[18];if(source_copy_guest64(&peek,fmt,sizeof b,b)){
  uint16_t tag,ch,align,bits,extra;uint32_t rate,avg;memcpy(&tag,b,2);memcpy(&ch,b+2,2);memcpy(&rate,b+4,4);memcpy(&avg,b+8,4);memcpy(&align,b+12,2);memcpy(&bits,b+14,2);memcpy(&extra,b+16,2);
  fprintf(stderr," format={%u,%u,%u,%u,%u,%u,%u}",tag,ch,rate,avg,align,bits,extra);
 }}
 unsigned sendarg=target==SE_XAUDIO27_THUNK+128?6:target==SE_XAUDIO27_THUNK+144?6:99;
 if(sendarg!=99){peek=*c;peek.error=0;uint64_t sends=se_winarg(&peek,sendarg);uint8_t h[12];
  if(!sends)fputs(" send_count=default",stderr);
  else if(source_copy_guest64(&peek,sends,sizeof h,h)){uint32_t n;uint64_t list;memcpy(&n,h,4);memcpy(&list,h+4,8);fprintf(stderr," send_count=%u descriptors=0x%llx",n,(unsigned long long)list);
   if(n<=XAUDIO_MAX_SENDS)for(unsigned i=0;i<n;i++){uint8_t d[12];if(!source_copy_guest64(&peek,list+(uint64_t)i*12,sizeof d,d)){fputs(" send_descriptor=unreadable",stderr);break;}uint32_t flags;uint64_t dest;memcpy(&flags,d,4);memcpy(&dest,d+4,8);fprintf(stderr," send%u={0x%x,0x%llx}",i,flags,(unsigned long long)dest);}
  }else fputs(" sends=unreadable",stderr);
 }
 if(p)fprintf(stderr," activity_depth=%u",atomic_load_explicit(&p->callback_depth,memory_order_acquire));
 int acquired=p&&!locked&&!pthread_mutex_trylock(&p->audio_lock);
 if(p&&(locked||acquired)){
  unsigned live=0;for(unsigned i=0;i<p->voice_count;i++)live+=p->voices[i].alive!=0;
  fprintf(stderr," graph_live=%u graph_slots=%u graph_capacity=%u master=%d callback_output=%d critical_error=0x%x native_bytes=%u\n",live,p->voice_count,XAUDIO_MAX_VOICES,p->master_index,p->callback_output,p->critical_error,p->native_bytes);
  for(unsigned i=0;i<p->voice_count;i++){SeXAudioVoice*v=&p->voices[i];if(!v->alive)continue;fprintf(stderr,"xaudio27_reject_voice index=%u object=0x%llx kind=%u channels=%u rate=%u stage=%u queued=%u callback=0x%llx effects=%u sends=",i,(unsigned long long)v->object,v->kind,v->channels,v->rate,v->processing_stage,v->queued,(unsigned long long)v->callback_object,v->effect_count);for(unsigned q=0;q<v->send_count;q++)fprintf(stderr,"%s%u",q?",":"",v->send_index[q]);fputc('\n',stderr);}
 }else fputs(" graph_snapshot=unavailable_locked_or_no_proxy\n",stderr);
 if(acquired)pthread_mutex_unlock(&p->audio_lock);
 funlockfile(stderr);
}
void se_xaudio27_log_rejection64(SeCpu*c,SeXAudio27*p,uint64_t target,const char*reason){rejection_log64(c,p,target,reason,0);}
static int create_reject_at64(SeCpu*c,SeXAudio27*p,uint64_t target,const char*reason,uint32_t hr,uint64_t ret,int fatal,unsigned line){
 fprintf(stderr,"xaudio27_create_guard file=xaudio27_api.c line=%u reason=%s hresult=0x%x fatal=%d\n",line,reason,hr,fatal);
 rejection_log64(c,p,target,reason,1);
 return c->error?c->error:fatal?stop(c):done(c,hr,ret);
}
#define create_reject64(c,p,target,reason,hr,ret,fatal) create_reject_at64(c,p,target,reason,hr,ret,fatal,__LINE__)
static int source_voice_stop64(SeCpu*c,const char*reason,uint32_t flags,float max_ratio,
                              uint64_t callback,uint64_t sends,uint64_t effects,
                              int have_format,uint32_t tag,uint32_t channels,uint32_t rate,
                              uint32_t avg,uint32_t align,uint32_t bits,uint32_t extra,
                              const char*detail){
 fprintf(stderr,"xaudio27_create_source_stop reason=%s detail=%s flags=0x%08x max_ratio=%.9g callback=0x%016llx sends=0x%016llx effects=0x%016llx",
  reason?reason:"unspecified",detail?detail:"none",flags,(double)max_ratio,
  (unsigned long long)callback,(unsigned long long)sends,(unsigned long long)effects);
 if(have_format)fprintf(stderr," tag=0x%04x channels=%u rate=%u avg_bytes_per_sec=%u block_align=%u bits=%u cbSize=%u",tag,channels,rate,avg,align,bits,extra);
 else fputs(" format=unread",stderr);
 if(!sends)fputs(" send_count=default",stderr);
 else {uint8_t h[12];if(!source_copy_guest64(c,sends,sizeof(h),h))fputs(" send_list=unreadable",stderr);else{uint32_t n;uint64_t list;memcpy(&n,h,4);memcpy(&list,h+4,8);fprintf(stderr," send_count=%u send_descriptors=0x%016llx",n,(unsigned long long)list);if(n<=XAUDIO_MAX_SENDS&&n&&list){uint8_t records[XAUDIO_MAX_SENDS*12];if(source_copy_guest64(c,list,(uint64_t)n*12,records)){fputs(" send_routes=[",stderr);for(uint32_t i=0;i<n;i++){uint32_t sf;uint64_t dest;memcpy(&sf,records+i*12,4);memcpy(&dest,records+i*12+4,8);fprintf(stderr,"%s{%u,0x%016llx}",i?",":"",sf,(unsigned long long)dest);}fputc(']',stderr);}else fputs(" send_routes=unreadable",stderr);}}}
 if(!effects)fputs(" effect_count=0",stderr);
 else {uint8_t h[12];if(!source_copy_guest64(c,effects,sizeof(h),h))fputs(" effect_chain=unreadable",stderr);else{uint32_t n;uint64_t list;memcpy(&n,h,4);memcpy(&list,h+4,8);fprintf(stderr," effect_count=%u effect_descriptors=0x%016llx",n,(unsigned long long)list);if(n&&n<=XAUDIO_MAX_EFFECTS&&list){uint8_t d[XAUDIO_MAX_EFFECTS*16];if(source_copy_guest64(c,list,(uint64_t)n*16,d)){for(uint32_t i=0;i<n;i++){uint64_t object;uint32_t enabled,outch;memcpy(&object,d+i*16,8);memcpy(&enabled,d+i*16+8,4);memcpy(&outch,d+i*16+12,4);fprintf(stderr," effect%u={0x%016llx,%u,%u}",i,(unsigned long long)object,enabled,outch);}}else fputs(" effect_entries=unreadable",stderr);}}}
 fputc('\n',stderr);
 return c->error?c->error:stop(c);
}
/* Parse a Win64 XAUDIO2_VOICE_SENDS into temporary state. A NULL sends pointer
 * means the XAudio default route to the mastering voice. */
static int parse_sends(SeCpu*c,SeXAudio27*p,unsigned source,unsigned source_channels,unsigned source_rate,unsigned source_kind,uint32_t source_stage,uint64_t address,uint32_t*out_count,uint32_t*out_index,uint32_t*out_flags,float out_matrix[XAUDIO_MAX_SENDS][XAUDIO2_MAX_MATRIX_COEFFICIENTS],const char**reject_reason){
 if(reject_reason)*reject_reason=NULL;
 (void)source_rate; /* XAudio2 converts voice input to the shared destination rate. */
 uint32_t count=0,index[XAUDIO_MAX_SENDS],route_flags[XAUDIO_MAX_SENDS]={0};float matrices[XAUDIO_MAX_SENDS][XAUDIO2_MAX_MATRIX_COEFFICIENTS];
 if(!address){if(p->master_index<0){if(reject_reason)*reject_reason="default_route_without_master";return stop(c);}count=1;index[0]=(uint32_t)p->master_index;default_matrix(matrices[0],source_channels,p->voices[index[0]].channels);}
 else {if(!se_ptr(c,address,12,0)){if(reject_reason)*reject_reason="send_header_memory";return c->error;}uint32_t n=(uint32_t)se_load(c,address,4);uint64_t list=se_load(c,address+4,8);if(c->error)return c->error;if(n>XAUDIO_MAX_SENDS||(n&&(!list||!se_ptr(c,list,(uint64_t)n*12,0)))){if(reject_reason)*reject_reason=n>XAUDIO_MAX_SENDS?"send_count_over_provider_limit":!list?"null_send_descriptors":"send_descriptor_memory_invalid";return c->error?c->error:stop(c);}count=n;
  uint32_t destination_rate=0;
  for(unsigned i=0;i<n;i++){uint32_t flags=(uint32_t)se_load(c,list+(uint64_t)i*12,4);uint64_t dest=se_load(c,list+(uint64_t)i*12+4,8);int di=voice_index(p,dest);if(c->error)return c->error;if((flags&~UINT32_C(0x80))||di<0||(unsigned)di==source||p->voices[di].kind==1){if(reject_reason)*reject_reason=(flags&~UINT32_C(0x80))?"unsupported_send_flags":di<0?"unknown_send_destination":(unsigned)di==source?"self_send":"send_targets_source_voice";return stop(c);}if(source_kind==3&&p->voices[di].kind==3&&p->voices[di].processing_stage<=source_stage){if(reject_reason)*reject_reason="submix_stage_not_downstream";return stop(c);}if(i&&p->voices[di].rate!=destination_rate){if(reject_reason)*reject_reason="send_destination_rates_differ";return stop(c);}destination_rate=p->voices[di].rate;route_flags[i]=flags;index[i]=(uint32_t)di;for(unsigned j=0;j<i;j++)if(index[j]==index[i]){if(reject_reason)*reject_reason="duplicate_send_destination";return stop(c);}default_matrix(matrices[i],source_channels,p->voices[di].channels);
  }
 }
 for(unsigned i=0;i<count;i++)if(reaches_master(p,index[i],source,0)){if(reject_reason)*reject_reason="send_graph_cycle";return stop(c);}
 memcpy(out_flags,route_flags,count*sizeof(uint32_t));memcpy(out_index,index,count*sizeof(uint32_t));memcpy(out_matrix,matrices,count*sizeof(matrices[0]));*out_count=count;return SE_OK;
}
static int route_matrices_ready(SeXAudio27*p,unsigned from,unsigned depth){
 if(depth>XAUDIO_MAX_VOICES)return 0;SeXAudioVoice*v=&p->voices[from];
 for(unsigned i=0;i<v->send_count;i++){SeXAudioVoice*d=&p->voices[v->send_index[i]];
  if((v->channels>8||d->channels>8)&&!v->send_matrix_explicit[i])return 0;
  if(d->kind==3&&!route_matrices_ready(p,v->send_index[i],depth+1))return 0;
 }
 return 1;
}
/* Temporary guest ABI records live below the import's return frame. They
 * never borrow provider-global storage: an effect may reenter other imports.
 * The lower call frame has the Win64 32-byte home area and stack arguments;
 * all effect records are above it and survive the guest call. */
#define XAUDIO_GUEST_SCRATCH_BYTES 2064u
typedef struct{uint64_t base;uint8_t saved[XAUDIO_GUEST_SCRATCH_BYTES];}SeXAudioScratch64;
static int guest_scratch_begin64(SeCpu*c,SeXAudioScratch64*s){
 if(c->r[4]<XAUDIO_GUEST_SCRATCH_BYTES||(c->r[4]&15)!=8)return c->error=SE_ALIGNMENT;
 s->base=c->r[4]-2048;uint8_t*mem=se_ptr(c,s->base-16,sizeof(s->saved),1);if(!mem)return c->error;
 memcpy(s->saved,mem,sizeof(s->saved));return SE_OK;
}
static int guest_scratch_end64(SeCpu*c,SeXAudioScratch64*s){
 if(c->error)return c->error;uint8_t*mem=se_ptr(c,s->base-16,sizeof(s->saved),1);if(!mem)return c->error;
 memcpy(mem,s->saved,sizeof(s->saved));return SE_OK;
}
static int guest_call64(SeCpu*c,SeXAudio27*p,SeXAudioScratch64*s,uint64_t target,const uint64_t*a,unsigned n,uint64_t*out){
 if(c->error)return c->error;if(!c->dispatch||!target||n>8)return stop(c);
 SeCpu before=*c;static const unsigned reg[4]={1,2,8,9};
 c->r[4]=s->base-8;for(unsigned i=0;i<n;i++){if(i<4)c->r[reg[i]]=a[i];else se_store(c,c->r[4]+32+(uint64_t)(i-4)*8,a[i],8);}
 if(c->error)return c->error;
 SeXAudioCallbackScope64 scope;callback_begin64(p,&scope);if(p->native_mix)pthread_mutex_unlock(&p->audio_lock);
 int rc=se_host_call64(c,target,SE_CRT_RESUME);
 if(p->native_mix)pthread_mutex_lock(&p->audio_lock);callback_end64(p,&scope);
 if(rc)return c->error;if(c->r[4]!=s->base-8)return stop(c);
 uint64_t result=c->r[0],steps=c->steps;SeRegion*regions=c->regions;size_t count=c->region_count;
 *c=before;c->steps=steps;c->regions=regions;c->region_count=count;if(out)*out=result;return SE_OK;
}
static int guest_method64(SeCpu*c,SeXAudio27*p,SeXAudioScratch64*s,uint64_t object,unsigned slot,const uint64_t*a,unsigned n,uint64_t*out){
 if(n>7||!object)return stop(c);uint64_t vt=se_load(c,object,8);if(c->error)return c->error;
 if(!vt||slot>12)return stop(c);uint64_t fn=se_load(c,vt+(uint64_t)slot*8,8);if(c->error)return c->error;
 uint64_t args[8]={object};for(unsigned i=0;i<n;i++)args[i+1]=a[i];return guest_call64(c,p,s,fn,args,n+1,out);
}
static int guest_effect_release64(SeCpu*c,SeXAudio27*p,SeXAudioGuestEffect64*x){
 if(!x->xapo&&!x->parameters)return SE_OK;SeXAudioScratch64 s;if(guest_scratch_begin64(c,&s))return c->error;
 if(x->locked&&guest_method64(c,p,&s,x->xapo,9,NULL,0,NULL))return c->error;x->locked=0;
 if(x->parameters&&guest_method64(c,p,&s,x->parameters,2,NULL,0,NULL))return c->error;x->parameters=0;
 if(x->xapo&&guest_method64(c,p,&s,x->xapo,2,NULL,0,NULL))return c->error;
 memset(x,0,sizeof(*x));return guest_scratch_end64(c,&s);
}
static int guest_effect_acquire64(SeCpu*c,SeXAudio27*p,uint64_t object,uint32_t channels,uint32_t rate,SeXAudioGuestEffect64*out){
 /* A queued-callback mixer cannot execute a guest XAPO. Reject before QI or
  * acquiring references; the guest-aware start path executes it on its turn. */
 if(p->native_mix&&!p->guest_mixer.enter)return stop(c);
 SeXAudioScratch64 s;if(guest_scratch_begin64(c,&s))return c->error;
 SeXAudioGuestEffect64 next={.object=object};uint64_t guid=s.base+128,result=s.base+144;
 for(unsigned i=0;i<16;i++)se_store(c,guid+i,iid_ixapo[i],1);se_store(c,result,0,8);
 uint64_t args[5]={guid,result},hr=0;
 if(guest_method64(c,p,&s,object,0,args,2,&hr))return c->error;
 if((uint32_t)hr){guest_scratch_end64(c,&s);return (uint32_t)hr;}
 next.xapo=se_load(c,result,8);if(c->error)return c->error;if(!next.xapo)return stop(c);
 for(unsigned i=0;i<16;i++)se_store(c,guid+i,iid_ixapo_parameters[i],1);se_store(c,result,0,8);
 if(guest_method64(c,p,&s,object,0,args,2,&hr))return c->error;
 if(!(uint32_t)hr){next.parameters=se_load(c,result,8);if(!next.parameters)return c->error?c->error:stop(c);}
 else if((uint32_t)hr!=XAUDIO_E_NOINTERFACE)goto failed;
 if(c->error)return c->error;
 /* Registration properties determine whether Process must be in-place.
  * Their allocation belongs to the caller and is always CoTaskMemFree'd. */
 se_store(c,result,0,8);args[0]=result;
 if(guest_method64(c,p,&s,next.xapo,3,args,1,&hr))return c->error;if((uint32_t)hr)goto failed;
 uint64_t props=se_load(c,result,8);if(c->error)return c->error;
 if(!props||!se_ptr(c,props,1068,0))return c->error?c->error:stop(c);
 uint32_t flags=(uint32_t)se_load(c,props+1048,4),minin=(uint32_t)se_load(c,props+1052,4),maxin=(uint32_t)se_load(c,props+1056,4),minout=(uint32_t)se_load(c,props+1060,4),maxout=(uint32_t)se_load(c,props+1064,4);
 args[0]=props;if(guest_call64(c,p,&s,UINT64_C(0x7001000bd0),args,1,NULL))return c->error;
 if(minin>1||maxin<1||minout>1||maxout<1||(flags&~UINT32_C(0x3f))||((flags&0x20)&&((flags&0x1f)!=0x1f))){hr=XAUDIO2_E_XAPO_CREATION_FAILED;goto failed;}
 next.inplace=(flags&0x10)!=0;
 uint64_t fmt=s.base+160,in=s.base+192,outp=s.base+208;
 se_store(c,fmt,3,2);se_store(c,fmt+2,channels,2);se_store(c,fmt+4,rate,4);se_store(c,fmt+8,(uint64_t)rate*channels*4,4);se_store(c,fmt+12,channels*4,2);se_store(c,fmt+14,32,2);se_store(c,fmt+16,0,2);
 se_store(c,in,fmt,8);se_store(c,in+8,4096,4);se_store(c,outp,fmt,8);se_store(c,outp+8,4096,4);
 args[0]=1;args[1]=in;args[2]=1;args[3]=outp;
 if(guest_method64(c,p,&s,next.xapo,8,args,4,&hr))return c->error;if((uint32_t)hr)goto failed;
 next.locked=1;*out=next;return guest_scratch_end64(c,&s);
failed:
 {uint32_t error=(uint32_t)hr;if(guest_effect_release64(c,p,&next))return c->error;guest_scratch_end64(c,&s);return error;}
}
static int guest_effect_parameters64(SeCpu*c,SeXAudio27*p,SeXAudioGuestEffect64*x,uint64_t data,uint32_t bytes,int set){
 if(!x->parameters)return XAUDIO_E_NOINTERFACE;
 if(!bytes||bytes>UINT32_C(1048576)||!data)return stop(c);
 if(!se_ptr(c,data,bytes,!set))return c->error;
 SeXAudioScratch64 s;if(guest_scratch_begin64(c,&s))return c->error;
 uint64_t args[2]={data,bytes};if(guest_method64(c,p,&s,x->parameters,set?3:4,args,2,NULL))return c->error;
 return guest_scratch_end64(c,&s);
}
static int guest_effect_process64(SeCpu*c,SeXAudio27*p,SeXAudioVoice*v,float*frame){
 if(!c)return SE_TARGET;
 SeXAudioScratch64 s;if(guest_scratch_begin64(c,&s))return c->error;
 uint64_t in=s.base+128,out=s.base+144,inbuf=s.base+256,outbuf=v->guest_effect.inplace?inbuf:s.base+512;
 for(unsigned i=0;i<v->channels;i++){uint32_t bits;memcpy(&bits,frame+i,4);se_store(c,inbuf+(uint64_t)i*4,bits,4);}
 se_store(c,in,inbuf,8);se_store(c,in+8,1,4);se_store(c,in+12,1,4);
 se_store(c,out,outbuf,8);se_store(c,out+8,0,4);se_store(c,out+12,1,4);
 uint64_t args[5]={1,in,1,out,v->effect_enabled[0]?1:0};
 if(guest_method64(c,p,&s,v->guest_effect.xapo,10,args,5,NULL))return c->error;
 uint32_t flags=(uint32_t)se_load(c,out+8,4),frames=(uint32_t)se_load(c,out+12,4);if(c->error)return c->error;
 if(flags>1||frames!=1)return stop(c);
 for(unsigned i=0;i<v->channels;i++){uint32_t bits=flags?(uint32_t)se_load(c,outbuf+(uint64_t)i*4,4):0;memcpy(frame+i,&bits,4);}
 return guest_scratch_end64(c,&s);
}
/* Submix/master XAPOs consume ONE interleaved processing block, not one
 * invocation per sample. Besides the callback overhead, per-sample calls reset
 * block statistics (for example a peak meter) and change their semantics.
 * Source effects keep their existing streaming path; batching those requires
 * separately preserving mid-buffer callback boundaries and SRC ordering.
 *
 * The mapped guest stack owns these temporary buffers on this audio CPU's
 * turn. Save/restore the entire window as with the ordinary ABI scratch. Both
 * buffers have the advertised LockForProcess capacity (4096 frames) and 16-byte
 * alignment. A short/unmapped stack fails before any guest writes/callbacks;
 * no guest address, register, heap handle or return frame is fabricated. */
static int guest_effect_block64(SeCpu*c,SeXAudio27*p,SeXAudioVoice*v,
                               float*block,uint32_t frames,uint32_t stride){
 if(!c||!frames||frames>4096||!v->channels||stride<v->channels)return c?stop(c):SE_TARGET;
 size_t capacity=(size_t)4096*v->channels*sizeof(float);
 size_t bytes=16+272+capacity*(v->guest_effect.inplace?1u:2u);
 if((c->r[4]&15)!=8||c->r[4]<bytes)return c->error=SE_ALIGNMENT;
 uint64_t first=c->r[4]-bytes;
 uint8_t*window=se_ptr(c,first,bytes,1);if(!window)return c->error;
 uint8_t*saved=malloc(bytes);if(!saved)return stop(c);memcpy(saved,window,bytes);
 SeXAudioScratch64 scratch;scratch.base=first+16;
 uint64_t in=scratch.base+128,out=scratch.base+144;
 uint64_t inbuf=(scratch.base+256+15)&~UINT64_C(15);
 uint64_t outbuf=v->guest_effect.inplace?inbuf:inbuf+capacity;
 for(uint32_t f=0;f<frames;f++){
  uint8_t*row=se_ptr(c,inbuf+(uint64_t)f*v->channels*4,(size_t)v->channels*4,1);
  if(!row){free(saved);return c->error;}memcpy(row,block+(size_t)f*stride,(size_t)v->channels*4);
 }
 se_store(c,in,inbuf,8);se_store(c,in+8,1,4);se_store(c,in+12,frames,4);
 se_store(c,out,outbuf,8);se_store(c,out+8,v->guest_effect.inplace?1:0,4);se_store(c,out+12,frames,4);
 uint64_t args[5]={1,in,1,out,v->effect_enabled[0]?1:0};
 int rc=guest_method64(c,p,&scratch,v->guest_effect.xapo,10,args,5,NULL);
 if(!rc){
  uint32_t flags=(uint32_t)se_load(c,out+8,4),produced=(uint32_t)se_load(c,out+12,4);
  if(c->error)rc=c->error;else if(flags>1||produced!=frames)rc=stop(c);
  if(!rc)for(uint32_t f=0;f<frames;f++){
   float*row=block+(size_t)f*stride;
   if(!flags)memset(row,0,(size_t)v->channels*4);
   else{const uint8_t*src=se_ptr(c,outbuf+(uint64_t)f*v->channels*4,(size_t)v->channels*4,0);
    if(!src){rc=c->error;break;}memcpy(row,src,(size_t)v->channels*4);}
  }
 }
 /* Keep the exact guest state on a callback fault for diagnostics. */
 if(!rc){window=se_ptr(c,first,bytes,1);if(!window)rc=c->error;else memcpy(window,saved,bytes);}
 free(saved);return rc;
}
static int effect_reject_at64(const char*stage,unsigned line,int result){
 fprintf(stderr,"xaudio27_effect_guard file=xaudio27_api.c line=%u stage=%s result=0x%x\n",line,stage,(unsigned)result);return result;
}
static int parse_effect_chain64(SeCpu*c,SeXAudio27*p,uint64_t chain,uint32_t voice_index,uint32_t channels,uint32_t rate,
                                uint32_t*count,uint32_t*effect_index,uint32_t*enabled,uint64_t*guest_object){
 *count=0;*guest_object=0;if(!chain)return SE_OK;
 if(!se_ptr(c,chain,sizeof(SeXapoEffectChain64),0))return effect_reject_at64(__func__,__LINE__,(c->error));
 uint32_t n=(uint32_t)se_load(c,chain,4);uint64_t descriptors=se_load(c,chain+4,8);if(c->error)return effect_reject_at64(__func__,__LINE__,(c->error));
 if(!n||n>XAUDIO_MAX_EFFECTS||!descriptors||!se_ptr(c,descriptors,(uint64_t)n*16,0))return effect_reject_at64(__func__,__LINE__,(c->error?c->error:XAUDIO_E_INVALIDARG));
 /* This provider currently has one modeled effect stage. Reject a larger
  * chain before acquiring any reference or changing voice state. */
 if(n!=1)return effect_reject_at64(__func__,__LINE__,(XAUDIO_E_INVALIDARG));
 uint64_t object=se_load(c,descriptors,8);uint32_t initial=(uint32_t)se_load(c,descriptors+8,4),out_channels=(uint32_t)se_load(c,descriptors+12,4);if(c->error)return effect_reject_at64(__func__,__LINE__,(c->error));
 int is_parameters=0,index=xapo_find(p,object,&is_parameters);
 if(index<0){
  if(!object||out_channels!=channels)return effect_reject_at64(__func__,__LINE__,(XAUDIO_E_INVALIDARG));
  if(p->native_mix&&!p->guest_mixer.enter)return effect_reject_at64(__func__,__LINE__,(stop(c)));
  *guest_object=object;effect_index[0]=UINT32_MAX;enabled[0]=initial!=0;*count=1;return SE_OK;
 }
 if(is_parameters)return effect_reject_at64(__func__,__LINE__,(XAUDIO_E_NOINTERFACE));
 SeXAudioEffect*x=&p->xapos[index];
 if(x->kind!=1&&x->kind!=2)return effect_reject_at64(__func__,__LINE__,(0x80004002));
 uint32_t max_channels=x->kind==1?SE_XAPO_REVERB_MAX_CHANNELS:XAUDIO2_MAX_AUDIO_CHANNELS;
 uint32_t min_rate=x->kind==1?20000u:1000u,max_rate=x->kind==1?SE_XAPO_REVERB_MAX_RATE:200000u;
 if(out_channels!=channels||channels<1||channels>max_channels||rate<min_rate||rate>max_rate)return effect_reject_at64(__func__,__LINE__,(XAPO_E_FORMAT_UNSUPPORTED));
 if(x->attached_voice!=UINT32_MAX&&x->attached_voice!=voice_index)return effect_reject_at64(__func__,__LINE__,(XAUDIO2_E_INVALID_CALL));
 if(x->locked&&(x->channels!=channels||x->rate!=rate||(x->kind==1&&x->reverb.output_channels!=out_channels)))return effect_reject_at64(__func__,__LINE__,(XAPO_E_FORMAT_UNSUPPORTED));
 if(x->kind==1&&!se_xapo_reverb_parameters_valid64(&x->reverb_parameters))return effect_reject_at64(__func__,__LINE__,(XAUDIO_E_INVALIDARG));
 if(x->refs==UINT32_MAX)return effect_reject_at64(__func__,__LINE__,(XAUDIO2_E_INVALID_CALL));
 effect_index[0]=(uint32_t)index;enabled[0]=initial!=0;*count=1;return SE_OK;
}
static int commit_effect_chain64(SeCpu*c,SeXAudio27*p,SeXAudioVoice*v,uint32_t voice_index,
                                 uint32_t count,const uint32_t*indices,const uint32_t*enabled,uint64_t guest_object){
 if(count>1)return effect_reject_at64(__func__,__LINE__,(XAUDIO_E_INVALIDARG));
 SeXAudioGuestEffect64 guest={0};
 if(guest_object){
  if(v->guest_effect.object==guest_object){v->effect_enabled[0]=enabled[0];return SE_OK;}
  int rc=guest_effect_acquire64(c,p,guest_object,v->channels,v->rate,&guest);if(rc)return effect_reject_at64(__func__,__LINE__,(rc));
 }
 SeXAudioEffect*next=NULL;
 if(count&&!guest_object){next=&p->xapos[indices[0]];if(!next->alive)return effect_reject_at64(__func__,__LINE__,(XAUDIO2_E_INVALID_CALL));
  if(next->attached_voice!=UINT32_MAX&&next->attached_voice!=voice_index)return effect_reject_at64(__func__,__LINE__,(XAUDIO2_E_INVALID_CALL));
  if(next->refs==UINT32_MAX)return effect_reject_at64(__func__,__LINE__,(XAUDIO2_E_INVALID_CALL));
  if(!next->locked){if(next->kind==1&&!se_xapo_reverb_init64(&next->reverb,v->rate,v->channels,v->channels,4096))return effect_reject_at64(__func__,__LINE__,(next->reverb.original_error?SE_TARGET:(next->reverb.original_hresult?next->reverb.original_hresult:XAUDIO2_E_XAPO_CREATION_FAILED)));next->rate=v->rate;next->channels=v->channels;next->max_frames=4096;}
  if(next->kind==1){if(!se_xapo_reverb_parameters_valid64(&next->reverb_parameters))return effect_reject_at64(__func__,__LINE__,(XAUDIO_E_INVALIDARG));se_xapo_reverb_set_parameters64(&next->reverb,&next->reverb_parameters);if(next->reverb.original_error)return effect_reject_at64(__func__,__LINE__,(SE_TARGET));}
 }
 if(!guest_object&&v->effect_count==count&&count&&v->effect_index[0]==indices[0]){v->effect_enabled[0]=enabled[0];next->attached_voice=voice_index;next->locked=1;return SE_OK;}
 if(v->guest_effect.xapo){if(guest_effect_release64(c,p,&v->guest_effect))return effect_reject_at64(__func__,__LINE__,(c->error));v->effect_count=0;}
 for(unsigned i=0;i<v->effect_count;i++){
  SeXAudioEffect*x=&p->xapos[v->effect_index[i]];x->attached_voice=UINT32_MAX;x->locked=0;se_xapo_reverb_destroy64(&x->reverb);xapo_release_internal(x);
 }
 v->effect_count=0;
 if(guest_object){v->guest_effect=guest;v->effect_index[0]=UINT32_MAX;v->effect_enabled[0]=enabled[0];v->effect_count=1;return SE_OK;}
 for(unsigned i=0;i<count;i++){
  SeXAudioEffect*x=&p->xapos[indices[i]];if(!x->alive||x->refs==UINT32_MAX)return effect_reject_at64(__func__,__LINE__,(SE_TARGET));
  x->attached_voice=voice_index;x->locked=1;x->rate=v->rate;x->channels=v->channels;x->refs++;v->effect_index[i]=indices[i];v->effect_enabled[i]=enabled[i];v->effect_count++;
 }
 return SE_OK;
}
static void requested_init64(SeXAudioVoice*v){
 v->filter.parameters=(SeXAudioFilterParameters){0,1,1};for(unsigned q=0;q<XAUDIO_MAX_SENDS;q++)v->send_filter[q].parameters=(SeXAudioFilterParameters){0,1,1};
 v->requested_volume=v->volume;
 memcpy(v->requested_channels,v->channel_volume,sizeof v->channel_volume);
 memcpy(v->requested_matrix,v->send_matrix,sizeof v->send_matrix);
}
static int apply_operation64(SeXAudio27*p,SeXAudioVoice*v,uint32_t slot,uint32_t index,const void*data,uint32_t bytes){
 switch(slot){
 case 3:case 4:v->effect_enabled[index]=slot==3;break;
 case 6:{SeXAudioEffect*x=&p->xapos[v->effect_index[index]];SeXapoReverbParameters64 parameters;memcpy(&parameters,data,sizeof parameters);se_xapo_reverb_set_parameters64(&x->reverb,&parameters);if(x->reverb.original_error)return SE_TARGET;x->reverb_parameters=parameters;break;}
 case 8:memcpy(&v->filter.parameters,data,sizeof(SeXAudioFilterParameters));break;
 case 10:memcpy(&v->send_filter[index].parameters,data,sizeof(SeXAudioFilterParameters));break;
 case 12:memcpy(&v->volume,data,4);break;
 case 14:memcpy(v->channel_volume,data,bytes);break;
 case 16:memcpy(v->send_matrix[index],data,bytes);v->send_matrix_explicit[index]=1;break;
 case 19:v->flags=(v->flags&~2u)|1u;break;
 case 20:{uint32_t flags;memcpy(&flags,data,4);v->flags=(v->flags&~3u)|(flags==0x20?2u:0u);break;}
 case 24:if(v->queued)v->buffers[v->head].loops_left=0;break;
 case 26:memcpy(&v->ratio,data,4);break;
 default:return SE_TARGET;
 }return SE_OK;
}
static int set_operation64(SeCpu*c,SeXAudio27*p,SeXAudioVoice*v,uint32_t slot,uint32_t id,uint32_t index,const void*data,uint32_t bytes){
 if(id==UINT32_MAX)return stop(c); /* SDK XAUDIO2_INVALID_OPSET */
 if(!id||!p->engine_started){int rc=apply_operation64(p,v,slot,index,data,bytes);return rc?stop(c):SE_OK;}
 if(p->operation_count==XAUDIO_MAX_OPERATIONS)return stop(c);
 SeXAudioOperation*o=malloc(sizeof(*o)+bytes);if(!o)return stop(c);
 *o=(SeXAudioOperation){.id=id,.voice=(uint32_t)(v-p->voices),.slot=slot,.index=index,.bytes=bytes};
 if(bytes)memcpy(o->data,data,bytes);
 if(p->operation_tail)p->operation_tail->next=o;else p->operations=o;
 p->operation_tail=o;p->operation_count++;return SE_OK;
}
static int commit_operations64(SeCpu*c,SeXAudio27*p,uint32_t id){
 if(id==UINT32_MAX)return stop(c);
 SeXAudioOperation**at=&p->operations;p->operation_tail=NULL;
 while(*at){SeXAudioOperation*o=*at;
  if(!id||o->id==id){SeXAudioVoice*v=&p->voices[o->voice];
   if(v->alive&&apply_operation64(p,v,o->slot,o->index,o->data,o->bytes))return stop(c);
   *at=o->next;free(o);p->operation_count--;
  }else{p->operation_tail=o;at=&o->next;}
 }return SE_OK;
}
static int voice_operations64(SeXAudio27*p,SeXAudioVoice*v){
 for(SeXAudioOperation*o=p->operations;o;o=o->next)if(o->voice==(uint32_t)(v-p->voices))return 1;
 return 0;
}
static void cancel_voice_operations64(SeXAudio27*p,SeXAudioVoice*v){
 SeXAudioOperation**at=&p->operations;p->operation_tail=NULL;
 while(*at){SeXAudioOperation*o=*at;if(o->voice==(uint32_t)(v-p->voices)){*at=o->next;free(o);p->operation_count--;}else{p->operation_tail=o;at=&o->next;}}
}
static uint32_t free_voice64(SeXAudio27*p){
 for(uint32_t i=0;i<p->voice_count;i++)if(!p->voices[i].alive)return i;
 return p->voice_count;
}
static void se_xaudio_diet_read_env64(SeXAudio27*p){
 const char*nm=getenv("SE64_AUDIO_NULL_MIXER");p->null_mixer=nm&&!strcmp(nm,"1");
 const char*rb=getenv("SE64_REVERB_BYPASS");p->reverb_bypass=rb&&!strcmp(rb,"1");
}
SeXAudio27*se_xaudio27_new(uint64_t base,SeAudioBackend64*b){if(!b||base<=UINT32_MAX||(base&65535)||base>UINT64_MAX-65536)return NULL;SeXAudio27*p=calloc(1,sizeof(*p));if(p){if(pthread_mutex_init(&p->audio_lock,NULL)){free(p);return NULL;}p->base=base;p->backend=b;p->master_index=-1;p->mixer_joined=1;const char*profile=getenv("SE64_REVERB_PROFILE");p->approximate_reverb=profile&&!strcmp(profile,"approximate");se_xaudio_diet_read_env64(p);}return p;}
int se_xaudio27_delete(SeXAudio27*p){if(!p)return SE_AUDIO_ARGUMENT;if(p->refs||p->engine)return SE_AUDIO_BUSY;if(p->mixer_run||!p->mixer_joined||p->capture)return SE_AUDIO_BUSY;for(unsigned i=0;i<XAUDIO_MAX_XAPOS;i++){se_xapo_reverb_destroy64(&p->xapos[i].reverb);if(p->xapos[i].reverb.original)p->xapos[i].reverb.original_ops->destroy(p->xapos[i].reverb.original);}if(p->original_library)dlclose(p->original_library);if(p->null_sink)fclose(p->null_sink);free(p->mix_bus);pthread_mutex_destroy(&p->audio_lock);free(p);return SE_AUDIO_OK;}
/* Guest-turn state is only contested once the native mixer thread exists; the
 * synchronous render path keeps its single-thread behaviour unchanged. */
static int alock(SeCpu*c,SeXAudio27*p,const char**why){
 if(why)*why=NULL;
 if(!p->native_mix)return SE_OK;
 if(!p->native_turn.suspend){int rc=pthread_mutex_lock(&p->audio_lock);if(rc&&why)*why="audio_mutex_lock";return rc?stop(c):SE_OK;}
 for(;;){
  if(!p->native_mix)return SE_OK;
  SeXAudioMixerTurn64 hooks=p->native_turn;
  int rc=pthread_mutex_trylock(&p->audio_lock);if(!rc)return SE_OK;
  if(rc!=EBUSY){if(why)*why="audio_mutex_trylock";return stop(c);}
  if(hooks.suspend(hooks.context,c)){if(why)*why="audio_lock_suspend_turn";return stop(c);}
  rc=pthread_mutex_lock(&p->audio_lock);
  if(!rc)rc=pthread_mutex_unlock(&p->audio_lock);
  int resumed=hooks.resume(hooks.context,c);
  if(rc||resumed){if(why)*why=rc?"audio_mutex_wait_or_unlock":"audio_lock_resume_turn";return stop(c);}
  /* Acquire only while holding the guest turn. Another caller may have
   * changed the graph while this import was parked; ordinary validation of
   * its original arguments happens after this returns with the lock. */
 }
}
static void aunlock(SeXAudio27*p){if(p->native_mix)pthread_mutex_unlock(&p->audio_lock);}
/* Copy guest PCM into host memory for mixer-thread reads. Called on a guest
 * turn; total native audio bytes stay bounded by the documented caps. */
static int copy_native(SeCpu*c,SeXAudio27*p,uint64_t data,uint32_t bytes,uint8_t**out){
 *out=NULL;if(bytes>XAUDIO_NATIVE_BUFFER_MAX||(uint64_t)p->native_bytes+bytes>XAUDIO_NATIVE_TOTAL_MAX)return SE_AUDIO_LIMIT;
 uint8_t*n=malloc(bytes);if(!n)return SE_AUDIO_NATIVE;
 const uint8_t*src=se_ptr(c,data,bytes,0);
 if(src)memcpy(n,src,bytes);
 else for(uint64_t o=0;o<bytes;o++){n[o]=(uint8_t)se_load(c,data+o,1);if(c->error){free(n);return c->error;}}
 p->native_bytes+=bytes;*out=n;return SE_AUDIO_OK;}
static void release_wma_owner64(SeXAudio27*p,SeXAudioVoice*v){
 if(v->wma_stream){p->native_bytes-=(uint32_t)se_xwma_stream_release64(v->wma,v->wma_stream);v->wma_stream=NULL;}
 v->wma_active=0;
}
static void free_native(SeXAudio27*p,SeXAudioVoice*v,SeXAudioBuffer*b){
 if(b->wma_stream){p->native_bytes-=(uint32_t)se_xwma_stream_retire64(v->wma,b->wma_stream,b->wma_chunk);b->wma_stream=NULL;b->wma_chunk=NULL;}
 if(b->native){p->native_bytes-=b->bytes;free(b->native);b->native=NULL;}
}
typedef struct{
 uint64_t desc,wma,data,context,table,produced;uint32_t flags,bytes,begin,length,loop_begin,loop_length,loops,count,decoded,ready;
}SeXAudioSubmit64;
static int submit_reject64(SeCpu*c,SeXAudio27*p,SeXAudioVoice*v,const SeXAudioSubmit64*s,const char*reason,uint32_t hr,uint64_t ret,int target){
 fprintf(stderr,"xaudio27_submit_reject reason=%s status=%s hresult=0x%x voice=%u desc=0x%llx wma=0x%llx flags=0x%x audio_bytes=%u data=0x%llx play_begin=%u play_length=%u loop_begin=%u loop_length=%u loop_count=%u context=0x%llx table=0x%llx packets=%u decoded_bytes=%u produced_bytes=%llu ready_bytes=%u queued=%u native_bytes=%u stream_active=%u\n",
  reason,c->error?"guest_memory":target?"SE_TARGET":"HRESULT",hr,(unsigned)(v-p->voices),(unsigned long long)s->desc,(unsigned long long)s->wma,s->flags,s->bytes,(unsigned long long)s->data,s->begin,s->length,s->loop_begin,s->loop_length,s->loops,(unsigned long long)s->context,(unsigned long long)s->table,s->count,s->decoded,(unsigned long long)s->produced,s->ready,v->queued,p->native_bytes,v->wma_active);
 if(c->error)return c->error;return target?stop(c):done(c,hr,ret);
}
static int submit_buffer64(SeCpu*c,SeXAudio27*p,SeXAudioVoice*v,uint64_t ret){
 SeXAudioSubmit64 s={0};s.desc=se_winarg(c,1);s.wma=se_winarg(c,2);
#define SUB_FAIL(reason,hr) return submit_reject64(c,p,v,&s,reason,hr,ret,0)
#define SUB_STOP(reason) return submit_reject64(c,p,v,&s,reason,0,ret,1)
 if(c->error)SUB_STOP("argument_stack_memory");
 if(v->kind!=1)SUB_FAIL("not_source_voice",XAUDIO_E_INVALIDARG);
 if(!s.desc)SUB_FAIL("null_buffer_descriptor",XAUDIO_E_INVALIDARG);
 if(v->queued==XAUDIO_MAX_BUFFERS)SUB_FAIL("buffer_queue_full",XAUDIO_E_INVALIDARG);
 if(!se_ptr(c,s.desc,44,0))SUB_STOP("buffer_descriptor_memory");
 s.flags=(uint32_t)se_load(c,s.desc,4);s.bytes=(uint32_t)se_load(c,s.desc+4,4);s.data=se_load(c,s.desc+8,8);
 s.begin=(uint32_t)se_load(c,s.desc+16,4);s.length=(uint32_t)se_load(c,s.desc+20,4);s.loop_begin=(uint32_t)se_load(c,s.desc+24,4);s.loop_length=(uint32_t)se_load(c,s.desc+28,4);s.loops=(uint32_t)se_load(c,s.desc+32,4);s.context=se_load(c,s.desc+36,8);
 if(c->error)SUB_STOP("buffer_fields_memory");
 if(s.flags&~UINT32_C(0x40))SUB_STOP("unsupported_buffer_flags");
 if(!!v->wma!=!!s.wma)SUB_FAIL("wma_descriptor_format_mismatch",XAUDIO2_E_INVALID_CALL);
 if(!s.bytes||!s.data||s.data>UINT64_MAX-s.bytes||s.loops>255)SUB_FAIL("invalid_data_size_pointer_or_loop_count",XAUDIO_E_INVALIDARG);
 uint32_t align=v->block_align,decoded=s.bytes;
 if(v->wma){
  uint32_t packet=se_xwma_packet_bytes64(v->wma);align=se_xwma_decoded_align64(v->wma);
  if(!packet||!align)SUB_STOP("decoder_geometry_unavailable");
  if(s.bytes%packet)SUB_FAIL("compressed_packet_alignment",XAUDIO2_E_INVALID_CALL);
  if(s.bytes>XAUDIO_NATIVE_BUFFER_MAX)SUB_STOP("compressed_buffer_capacity");
  /* SDK pack(1): XAUDIO2_BUFFER_WMA is exactly12 bytes on Win64. */
  if(!se_ptr(c,s.wma,12,0))SUB_STOP("wma_descriptor_memory");
  s.table=se_load(c,s.wma,8);s.count=(uint32_t)se_load(c,s.wma+8,4);
  if(c->error)SUB_STOP("wma_fields_memory");
  if(!s.table||!s.count||s.count!=s.bytes/packet)SUB_FAIL("packet_count_geometry",XAUDIO2_E_INVALID_CALL);
  if(!se_ptr(c,s.table,(uint64_t)s.count*4,0))SUB_STOP("packet_table_memory");
  uint32_t prev=0;
  for(uint32_t i=0;i<s.count;i++){
   uint32_t n=(uint32_t)se_load(c,s.table+(uint64_t)i*4,4);
   if(c->error)SUB_STOP("packet_entry_memory");
   if(n<prev)SUB_FAIL("packet_table_not_monotone",XAUDIO2_E_INVALID_CALL);
   if(n%align)SUB_FAIL("decoded_packet_alignment",XAUDIO2_E_INVALID_CALL);prev=n;
  }
  s.decoded=decoded=prev;
  if((uint64_t)p->native_bytes+s.bytes>XAUDIO_NATIVE_TOTAL_MAX)SUB_STOP("aggregate_compressed_capacity");
 }else if(s.bytes%align)SUB_FAIL("pcm_block_alignment",XAUDIO_E_INVALIDARG);
 uint32_t blocks=decoded/align;
 /* Validate play/loop bounds first (matching Windows XAudio2.7): Skyrim's
  * GetLoopPoints (0x140cc3a30) returns without writing loop_begin/loop_end
  * for xWMA (wFormatTag=0x0161), leaving uninitialized stack garbage in
  * LoopBegin/LoopLength; Skyrim's caller (0x140cc22c9) checks FAILED(hr) and
  * cancels the voice cleanly instead of terminating the process. */
 if(s.begin>blocks)SUB_FAIL("play_begin_past_end",XAUDIO_E_INVALIDARG);
 uint32_t length=s.length?s.length:blocks-s.begin,ll=s.loop_length;
 if(s.loops&&!ll&&s.loop_begin>=s.begin&&s.loop_begin<s.begin+length)ll=s.begin+length-s.loop_begin;
 if(!length||length>blocks-s.begin)SUB_FAIL("play_length_out_of_bounds",XAUDIO_E_INVALIDARG);
 if(s.loops&&(!ll||s.loop_begin<s.begin||s.loop_begin>=s.begin+length||ll>s.begin+length-s.loop_begin))SUB_FAIL("loop_region_out_of_bounds",XAUDIO_E_INVALIDARG);
 /* Original streamed descriptors play their complete decoded chunk. Return
  * XAUDIO2_E_INVALID_CALL rather than killing the game on unsupported WMA
  * subregion/streamed-loop requests (retail XAudio2.7 rejects via HRESULT). */
 if(v->wma&&!(s.flags&0x40)&&(s.begin||s.length))SUB_FAIL("unsupported_streamed_wma_play_region",XAUDIO2_E_INVALID_CALL);
 if(v->wma&&s.loops&&(!(s.flags&0x40)||v->wma_active||s.begin||(s.length&&s.length!=blocks)||s.loop_begin||(s.loop_length&&s.loop_length!=blocks)))SUB_FAIL("unsupported_wma_partial_or_streamed_loop",XAUDIO2_E_INVALID_CALL);
 SeXAudioBuffer b={.data=s.data,.context=s.context,.bytes=decoded,.start=s.begin,.end=s.begin+length,.cursor=s.begin,.loop_begin=s.loop_begin,.loop_end=s.loop_begin+ll,.loops_left=s.loops,.loops_total=s.loops,.flags=s.flags};
 if(v->wma){
  const uint8_t*src=se_ptr(c,s.data,s.bytes,0);if(!src)SUB_STOP("compressed_data_memory");
  SeXwmaStream64*stream=v->wma_stream;
  int created=!stream;if(created)stream=se_xwma_stream_new64();
  if(!stream)SUB_STOP("stream_storage_allocation");
  int rc=se_xwma_stream_append64(stream,src,s.bytes,decoded,&b.wma_chunk);
  if(rc){if(created)se_xwma_stream_release64(v->wma,stream);SUB_STOP("compressed_snapshot_allocation");}
  b.wma_stream=stream;b.wma_begin=se_xwma_chunk_begin64(b.wma_chunk);
  p->native_bytes+=s.bytes;v->wma_stream=stream;v->wma_active=1;
  if(s.flags&0x40){se_xwma_stream_seal64(stream);release_wma_owner64(p,v);}
 }else if(p->native_mix){
  int rc=copy_native(c,p,s.data,s.bytes,&b.native);
  if(rc)SUB_STOP(rc==SE_AUDIO_LIMIT?"pcm_native_capacity":rc==SE_AUDIO_NATIVE?"pcm_snapshot_allocation":"pcm_data_memory");
  b.native_ready=b.bytes;
 }
 if(v->reset_samples){v->samples_played=0;v->sample_frac=0;v->reset_samples=0;}
 v->buffers[v->tail]=b;if(!v->queued)v->phase=(double)s.begin;
 v->tail=(v->tail+1)%XAUDIO_MAX_BUFFERS;v->queued++;return done(c,0,ret);
#undef SUB_FAIL
#undef SUB_STOP
}
int se_xaudio27_set_null_sink64(SeXAudio27*p,const char*path){if(!p||p->engine)return SE_AUDIO_BUSY;if(p->null_sink){fclose(p->null_sink);p->null_sink=NULL;}if(!path)return 0;p->null_sink=fopen(path,"wb");return p->null_sink?0:SE_AUDIO_NATIVE;}
int se_xaudio27_cocreate(SeCpu*c,SeXAudio27*p,SeComThread*t,uint64_t logical){
 if(c->error)return c->error;if(!p)return c->error=SE_TARGET;int rc;if(alock(c,p,NULL))return c->error;rc=cocreate_locked(c,p,t,logical);aunlock(p);return rc;}
static int original_reverb_load64(SeXAudio27*p){
 if(p->original_ops)return 0;
 const char*profile=getenv("SE64_REVERB_PROFILE");if(profile&&strcmp(profile,"original")&&strcmp(profile,"approximate"))return SE_TARGET;
 const char*path=getenv("SE64_ORIGINAL_REVERB_LIBRARY");if(!path||!*path)path="libse64_original_reverb.so";
 void*library=dlopen(path,RTLD_NOW|RTLD_LOCAL);if(!library)return SE_TARGET;
 const SeOriginalReverbOps64*(*get_ops)(void)=NULL;void*symbol=dlsym(library,"se_original_reverb_ops64");memcpy(&get_ops,&symbol,sizeof get_ops);
 const SeOriginalReverbOps64*ops=get_ops?get_ops():NULL;
 if(!ops||ops->abi!=SE_ORIGINAL_REVERB_ABI64||ops->size!=sizeof *ops||!ops->create||!ops->destroy||!ops->registration||!ops->initialize||!ops->parameters||!ops->lock||!ops->unlock||!ops->reset||!ops->process||!ops->frames){dlclose(library);return SE_TARGET;}
 p->original_library=library;p->original_ops=ops;return 0;
}
static int cocreate_locked(SeCpu*c,SeXAudio27*p,SeComThread*t,uint64_t logical){
 if(c->error)return c->error;
 uint64_t g=se_winarg(c,0),outer=se_winarg(c,1),ctx=se_winarg(c,2),gi=se_winarg(c,3),out=se_winarg(c,4);if(c->error)return c->error;
 if(!p||!t||!logical||t->thread!=logical||!pthread_equal(t->owner,pthread_self())||!t->process||!t->references||t->mode||t->apartment!=SE_COM_MTA||outer||(uint32_t)ctx!=1||!out)return stop(c);
 const uint8_t*a=se_ptr(c,g,16,0),*b=se_ptr(c,gi,16,0);if(!a||!b||!se_ptr(c,out,8,1))return c->error;
 uint64_t ret=se_load(c,c->r[4],8);if(c->error)return c->error;
 if(!memcmp(a,clsid_reverb,16)||!memcmp(a,clsid_volume_meter,16)){
  uint32_t kind=!memcmp(a,clsid_reverb,16)?1u:2u;
  int original=kind==1&&!p->approximate_reverb;
  int wants_unknown=!memcmp(b,unknown,16),wants_ixapo=!memcmp(b,original?iid_legacy_xapo:iid_ixapo,16),wants_parameters=!memcmp(b,original?iid_legacy_parameters:iid_ixapo_parameters,16);
  if(!wants_unknown&&!wants_ixapo&&!wants_parameters){se_store(c,out,0,8);return done(c,0x80004002,ret);}
  if(p->xapo_generation>=XAUDIO_MAX_XAPOS)return stop(c);
  unsigned index=p->xapo_generation;SeXAudioEffect*x=&p->xapos[index];
  uint64_t object=p->base+XAUDIO_XAPO_OBJECT_OFFSET+(uint64_t)index*XAUDIO_XAPO_OBJECT_STRIDE;
  uint64_t parameters_object=object+8;
  if(!se_ptr(c,object,16,1)||!se_ptr(c,p->base+XAUDIO_XAPO_VTABLE_OFFSET,13*8,1)||!se_ptr(c,p->base+XAUDIO_XAPO_PARAMETERS_VTABLE_OFFSET,5*8,1))return c->error;
  SeOriginalReverb64*original_object=NULL;if(original){if(original_reverb_load64(p))return stop(c);uint32_t hr=0;int rc=p->original_ops->create(&original_object,&hr);if(rc)return stop(c);if(hr){se_store(c,out,0,8);return done(c,hr,ret);}if(!original_object)return stop(c);}
  if(xapo_build_tables(c,p)){if(original_object)p->original_ops->destroy(original_object);return c->error;}
  memset(x,0,sizeof(*x));x->reverb.original=original_object;x->reverb.original_ops=original?p->original_ops:NULL;x->xapo_object=object;x->parameters_object=parameters_object;x->alive=1;x->refs=1;x->generation=index+1;x->kind=kind;x->attached_voice=UINT32_MAX;x->reverb_parameters=se_xapo_reverb_default64();
  se_store(c,object,p->base+XAUDIO_XAPO_VTABLE_OFFSET,8);
  se_store(c,parameters_object,p->base+XAUDIO_XAPO_PARAMETERS_VTABLE_OFFSET,8);
  se_store(c,out,wants_parameters?parameters_object:object,8);
  if(c->error){if(original_object)p->original_ops->destroy(original_object);memset(x,0,sizeof(*x));return c->error;}
  p->xapo_generation++;return done(c,0,ret);
 }
 if(!memcmp(a,clsid_wic,16))return stop(c); /* known class, deliberately unimplemented */
 if(memcmp(a,clsid,16)){se_store(c,out,0,8);return done(c,0x80040154,ret);} /* REGDB_E_CLASSNOTREG */
 /* E_NOINTERFACE for an unsupported IID is answered at class-object time,
  * independent of per-instance state: Windows never reports a capacity or
  * duplicate-instance failure for a QI the class object cannot satisfy. */
 if(memcmp(b,iid,16)&&memcmp(b,unknown,16)){se_store(c,out,0,8);return done(c,0x80004002,ret);}
 if(p->refs||p->engine||p->generation>=64)return stop(c);
 uint64_t object=p->base+0x1000+(uint64_t)(p->generation+1)*16;
 if(!se_ptr(c,p->base,XAUDIO_ENGINE_SLOTS*8,1)||!se_ptr(c,object,8,1))return c->error;
 for(unsigned i=0;i<XAUDIO_ENGINE_SLOTS;++i)se_store(c,p->base+8*i,SE_XAUDIO27_THUNK+16*i,8);
 ++p->generation;p->object=object;p->refs=1;p->critical_error=0;se_store(c,object,p->base,8);se_store(c,out,object,8);return done(c,0,ret);
}
static int xapo_read_parameters(SeCpu*c,uint64_t address,SeXapoReverbParameters64*out){
 if(!address||!out||!se_ptr(c,address,SE_XAPO_REVERB_BYTES,0))return c->error?c->error:stop(c);
 uint8_t raw[SE_XAPO_REVERB_BYTES];for(unsigned i=0;i<sizeof(raw);i++)raw[i]=(uint8_t)se_load(c,address+i,1);
 if(c->error)return c->error;memcpy(out,raw,sizeof(raw));return SE_OK;
}
static int xapo_write_parameters(SeCpu*c,uint64_t address,const SeXapoReverbParameters64*in){
 if(!address||!in||!se_ptr(c,address,SE_XAPO_REVERB_BYTES,1))return c->error?c->error:stop(c);
 uint8_t raw[SE_XAPO_REVERB_BYTES];memcpy(raw,in,sizeof(raw));for(unsigned i=0;i<sizeof(raw);i++)se_store(c,address+i,raw[i],1);
 return c->error;
}
static int xapo_format(SeCpu*c,uint64_t address,uint32_t kind,uint32_t*out_channels,uint32_t*out_rate){
 if(!address||!se_ptr(c,address,18,0))return c->error?c->error:stop(c);
 uint32_t tag=(uint32_t)se_load(c,address,2),channels=(uint32_t)se_load(c,address+2,2),rate=(uint32_t)se_load(c,address+4,4);
 uint32_t avg=(uint32_t)se_load(c,address+8,4),align=(uint32_t)se_load(c,address+12,2),bits=(uint32_t)se_load(c,address+14,2),extra=(uint32_t)se_load(c,address+16,2);
 if(c->error)return c->error;
 uint32_t max_channels=kind==1?6u:XAUDIO2_MAX_AUDIO_CHANNELS;
 uint32_t min_rate=kind==1?20000u:1000u,max_rate=kind==1?SE_XAPO_REVERB_MAX_RATE:200000u;
 if(tag!=3||channels<1||channels>max_channels||(kind==1&&channels!=1&&channels!=2&&channels!=6)||rate<min_rate||rate>max_rate||
    bits!=32||align!=channels*4||avg!=rate*align||extra)return XAPO_E_FORMAT_UNSUPPORTED;
 *out_channels=channels;*out_rate=rate;return SE_OK;
}
static void xapo_meter_record64(SeXAudioEffect*x,const float*frame){
 if(!x||!frame||!x->channels||x->channels>XAUDIO2_MAX_AUDIO_CHANNELS)return;
 for(uint32_t ch=0;ch<x->channels;ch++){float magnitude=fabsf(frame[ch]);if(magnitude>x->meter_peak[ch])x->meter_peak[ch]=magnitude;x->meter_sumsq[ch]+=frame[ch]*frame[ch];}
 if(x->meter_samples<UINT32_MAX)x->meter_samples++;
}
static int xapo_meter_get64(SeCpu*c,SeXAudioEffect*x,uint64_t address){
 if(!address||!se_ptr(c,address,XAUDIO2FX_VOLUMEMETER_BYTES,0))return c->error?c->error:0x80070057;
 uint64_t peak=(uint64_t)se_load(c,address,8),rms=(uint64_t)se_load(c,address+8,8);uint32_t channels=(uint32_t)se_load(c,address+16,4);if(c->error)return c->error;
 if(!x->locked||channels!=x->channels||(!peak&&!rms))return 0x80070057;
 if((peak&&!se_ptr(c,peak,(uint64_t)channels*4,1))||(rms&&!se_ptr(c,rms,(uint64_t)channels*4,1)))return c->error;
 for(uint32_t ch=0;ch<channels;ch++){
  if(peak){uint32_t b;memcpy(&b,&x->meter_peak[ch],4);se_store(c,peak+(uint64_t)ch*4,b,4);}
  if(rms){float value=x->meter_samples?sqrtf(x->meter_sumsq[ch]/(float)x->meter_samples):0.0f;uint32_t b;memcpy(&b,&value,4);se_store(c,rms+(uint64_t)ch*4,b,4);}
 }
 if(c->error)return c->error;
 return 0;
}
/* Use the existing, typed process CoTaskMemAlloc route. Returning a pointer
 * into provider proxy storage would violate XAPO's caller-owned lifetime. */
static uint64_t xapo_task_alloc64(SeCpu*c,uint32_t bytes){
 if(!c->dispatch){stop(c);return 0;}
 SeCpu before=*c;uint8_t saved[48];
 uint8_t*frame=se_ptr(c,c->r[4]-48,48,1);if(!frame)return 0;memcpy(saved,frame,48);
 c->r[1]=bytes;int rc=se_crt_callback(c,UINT64_C(0x7001000bf0));uint64_t result=c->r[0];
 uint64_t steps=c->steps;int error=c->error;SeRegion*regions=c->regions;size_t region_count=c->region_count;
 *c=before;c->steps=steps;c->regions=regions;c->region_count=region_count;memcpy(frame,saved,48);
 if(rc){c->error=error?error:rc;return 0;}return result;
}
static int xapo_write_registration(SeCpu*c,SeXAudio27*p,SeXAudioEffect*x,uint64_t out){
 if(!out||!se_ptr(c,out,8,1))return c->error?c->error:stop(c);
 uint64_t base=xapo_task_alloc64(c,sizeof(SeXapoRegistration64));if(c->error)return c->error;if(!base){se_store(c,out,0,8);return (int)UINT32_C(0x8007000e);}
 if(x->reverb.original){uint8_t value[1068];uint32_t hr=0;int rc=x->reverb.original_ops->registration(x->reverb.original,value,&hr);if(rc)return stop(c);if(hr)return (int)hr;uint8_t*dest=se_ptr(c,base,1068,1);if(!dest)return c->error;memcpy(dest,value,1068);se_store(c,out,base,8);return c->error;}
 uint64_t name=base+16,copyright=base+528;
 if(!se_ptr(c,base,1068,1))return c->error;
 for(unsigned i=0;i<1068;i++)se_store(c,base+i,0,1);
 const uint8_t*class_id=x->kind==1?clsid_reverb:clsid_volume_meter;
 for(unsigned i=0;i<16;i++)se_store(c,base+i,class_id[i],1);
 se_store(c,base+1040,1,4);se_store(c,base+1044,0,4);
 se_store(c,base+1048,x->kind==1?0x1e:0x3f,4); /* reverb permits 5.1 output; meter requires in-place */
 se_store(c,base+1052,1,4);se_store(c,base+1056,1,4);se_store(c,base+1060,1,4);se_store(c,base+1064,1,4);
 const char*label=x->kind==1?"SE64 Native Reverb":"SE64 Native Volume Meter";
 if(put_wide_ascii(c,name,label)||put_wide_ascii(c,copyright,"Open implementation; DSP differs from Microsoft XAudio2."))return c->error;
 se_store(c,out,base,8);return c->error;
}
static int xapo_dispatch_locked(SeCpu*c,SeXAudio27*p,uint64_t target,uint64_t object,int index,int parameters){
 if(c->error)return c->error;
 if(index<0||index>=XAUDIO_MAX_XAPOS)return stop(c);
 SeXAudioEffect*x=&p->xapos[index];if(!x->alive||x->refs==0)return stop(c);
 uint64_t expected=parameters?p->base+XAUDIO_XAPO_PARAMETERS_VTABLE_OFFSET:p->base+XAUDIO_XAPO_VTABLE_OFFSET;
 if(se_load(c,object,8)!=expected)return c->error?c->error:stop(c);
 uint64_t ret=se_load(c,c->r[4],8);if(c->error){rejection_log64(c,p,target,"return_address_memory",1);return c->error;}
 unsigned slot=(unsigned)((target-SE_XAUDIO27_THUNK)/16);
 if(parameters&&slot>4)return stop(c);
 if(slot==0){uint64_t iidp=se_winarg(c,1),out=se_winarg(c,2);const uint8_t*q=se_ptr(c,iidp,16,0);if(!q||!out||!se_ptr(c,out,8,1))return c->error?c->error:stop(c);
  uint64_t result=0;if(!memcmp(q,unknown,16)||!memcmp(q,x->reverb.original?iid_legacy_xapo:iid_ixapo,16))result=x->xapo_object;else if(!memcmp(q,x->reverb.original?iid_legacy_parameters:iid_ixapo_parameters,16))result=x->parameters_object;
  if(!result){se_store(c,out,0,8);return done(c,0x80004002,ret);}if(x->refs==UINT32_MAX)return stop(c);x->refs++;se_store(c,out,result,8);return done(c,0,ret);}
 if(slot==1){if(x->refs==UINT32_MAX)return stop(c);return done(c,++x->refs,ret);}
 if(slot==2){uint32_t refs=x->refs;if(x->attached_voice==UINT32_MAX&&x->refs==1&&x->locked)return stop(c);xapo_release_internal(x);if(x->reverb.original_error)return stop(c);return done(c,refs-1,ret);}
 if(parameters){
  uint64_t data=se_winarg(c,1);uint32_t size=(uint32_t)se_winarg(c,2);if(c->error)return c->error;
  if(x->reverb.original){if(!x->locked||size!=52||!data)return stop(c);SeXapoReverbParameters64 value;if(slot==3){if(xapo_read_parameters(c,data,&value)||!se_xapo_reverb_parameters_valid64(&value))return c->error?c->error:stop(c);}else if(slot!=4)return stop(c);else if(!se_ptr(c,data,52,1))return c->error;int rc=x->reverb.original_ops->parameters(x->reverb.original,&value,52,slot==3);if(rc)return stop(c);if(slot==3)x->reverb_parameters=value;else if(xapo_write_parameters(c,data,&value))return c->error;return done(c,0,ret);}
  if(slot==3){SeXapoReverbParameters64 value;if(x->kind!=1||size!=SE_XAPO_REVERB_BYTES||xapo_read_parameters(c,data,&value))return c->error?c->error:stop(c);if(!se_xapo_reverb_parameters_valid64(&value))return stop(c);x->reverb_parameters=value;if(x->reverb.initialized)se_xapo_reverb_set_parameters64(&x->reverb,&value);return done(c,0,ret);}
  if(slot==4){if(x->kind==2){if(size!=XAUDIO2FX_VOLUMEMETER_BYTES)return stop(c);int mrc=xapo_meter_get64(c,x,data);return c->error?c->error:mrc?stop(c):done(c,0,ret);}if(x->kind!=1||size!=SE_XAPO_REVERB_BYTES||xapo_write_parameters(c,data,&x->reverb_parameters))return c->error?c->error:stop(c);return done(c,0,ret);}
  return stop(c);
 }
 if(slot==3){uint64_t out=se_winarg(c,1);if(c->error)return c->error;int rc=xapo_write_registration(c,p,x,out);return c->error?c->error:done(c,(uint32_t)rc,ret);}
 if(slot==4||slot==5){
  if(x->reverb.original)return stop(c); /* Original format negotiation is an explicit frontier. */
  uint64_t first=se_winarg(c,1),requested=se_winarg(c,2),supported=se_winarg(c,3);if(c->error)return c->error;
  uint32_t ch=0,rate=0;int rc=xapo_format(c,requested,x->kind,&ch,&rate);if(rc==SE_MEMORY||rc==SE_TARGET)return c->error;
  if(rc==SE_OK&&x->kind==1&&slot==4&&ch>2)rc=XAPO_E_FORMAT_UNSUPPORTED;
  if(rc==SE_OK&&first){uint32_t other_ch=0,other_rate=0;int other=xapo_format(c,first,x->kind,&other_ch,&other_rate);if(other==SE_MEMORY||other==SE_TARGET)return c->error;if(other!=SE_OK||rate!=other_rate||(x->kind==1?(slot==4?(ch>2||(other_ch!=ch&&other_ch!=6)):(other_ch>2||(ch!=other_ch&&ch!=6))):ch!=other_ch))rc=XAPO_E_FORMAT_UNSUPPORTED;}
  if(supported){if(!se_ptr(c,supported,8,1))return c->error;se_store(c,supported,0,8);if(rc==XAPO_E_FORMAT_UNSUPPORTED){uint64_t closest=xapo_task_alloc64(c,18);if(c->error)return c->error;if(!closest)return done(c,0x8007000e,ret);if(!se_ptr(c,closest,18,1))return c->error;se_store(c,closest,3,2);se_store(c,closest+2,2,2);se_store(c,closest+4,48000,4);se_store(c,closest+8,384000,4);se_store(c,closest+12,8,2);se_store(c,closest+14,32,2);se_store(c,closest+16,0,2);se_store(c,supported,closest,8);}}
  return done(c,rc,ret);
 }
 if(slot==6){uint64_t init=se_winarg(c,1);uint32_t size=(uint32_t)se_winarg(c,2);if(c->error)return c->error;if(x->reverb.original){if(init||size)return stop(c);uint32_t hr=0;if(x->reverb.original_ops->initialize(x->reverb.original,&hr))return stop(c);return done(c,hr,ret);}if(init||size)return done(c,0x80070057,ret);return done(c,0,ret);}
 if(slot==7){if(x->reverb.original&&!x->reverb.initialized)return stop(c);if(x->reverb.initialized)se_xapo_reverb_reset64(&x->reverb);if(x->reverb.original_error)return stop(c);memset(x->meter_peak,0,sizeof(x->meter_peak));memset(x->meter_rms,0,sizeof(x->meter_rms));memset(x->meter_sumsq,0,sizeof(x->meter_sumsq));x->meter_samples=0;return done(c,0,ret);}
 if(slot==8){
  uint32_t in_count=(uint32_t)se_winarg(c,1),out_count=(uint32_t)se_winarg(c,3);uint64_t in=se_winarg(c,2),out=se_winarg(c,4);if(c->error)return c->error;
  if(in_count!=1||out_count!=1||!in||!out||!se_ptr(c,in,sizeof(SeXapoLock64),0)||!se_ptr(c,out,sizeof(SeXapoLock64),0))return done(c,0x80070057,ret);
  uint64_t in_fmt=se_load(c,in,8),out_fmt=se_load(c,out,8);uint32_t inch=0,inrate=0,outch=0,outrate=0;
  int ir=xapo_format(c,in_fmt,x->kind,&inch,&inrate),or=xapo_format(c,out_fmt,x->kind,&outch,&outrate);if(c->error)return c->error;
  if(ir!=SE_OK||or!=SE_OK||inrate!=outrate||(x->kind==1?(inch>2||(outch!=inch&&outch!=6)):inch!=outch))return done(c,XAPO_E_FORMAT_UNSUPPORTED,ret);
  uint32_t max_frames=(uint32_t)se_load(c,in+8,4);uint32_t out_max_frames=(uint32_t)se_load(c,out+8,4);if(c->error)return c->error;
  if(!max_frames||!out_max_frames||x->locked||x->attached_voice!=UINT32_MAX)return done(c,XAUDIO2_E_INVALID_CALL,ret);
  if(x->kind==1){if(!se_xapo_reverb_init64(&x->reverb,inrate,inch,outch,max_frames<out_max_frames?max_frames:out_max_frames)){if(x->reverb.original_error)return stop(c);return done(c,x->reverb.original_hresult?x->reverb.original_hresult:XAUDIO2_E_XAPO_CREATION_FAILED,ret);}se_xapo_reverb_set_parameters64(&x->reverb,&x->reverb_parameters);if(x->reverb.original_error)return stop(c);}
  x->channels=inch;x->reverb.output_channels=outch;x->rate=inrate;x->max_frames=max_frames<out_max_frames?max_frames:out_max_frames;x->locked=1;return done(c,0,ret);
 }
 if(slot==9){if(x->attached_voice!=UINT32_MAX)return stop(c);se_xapo_reverb_destroy64(&x->reverb);if(x->reverb.original_error)return stop(c);x->locked=0;x->max_frames=0;memset(x->meter_peak,0,sizeof(x->meter_peak));memset(x->meter_sumsq,0,sizeof(x->meter_sumsq));x->meter_samples=0;return done(c,0,ret);}
 if(slot==10){
  uint32_t inc=(uint32_t)se_winarg(c,1),outc=(uint32_t)se_winarg(c,3),enabled=(uint32_t)se_winarg(c,5);uint64_t inp=se_winarg(c,2),outp=se_winarg(c,4);if(c->error)return c->error;
  if((x->kind!=1&&x->kind!=2)||!x->locked||inc!=1||outc!=1||!inp||!outp||!se_ptr(c,inp,16,0)||!se_ptr(c,outp,16,1))return stop(c);
  uint64_t inbuf=se_load(c,inp,8),outbuf=se_load(c,outp,8);uint32_t in_flags=(uint32_t)se_load(c,inp+8,4),in_frames=(uint32_t)se_load(c,inp+12,4),out_frames=(uint32_t)se_load(c,outp+12,4);if(c->error)return c->error;
  if(!inbuf||!outbuf||in_frames>out_frames||in_frames>x->max_frames||out_frames>x->max_frames||in_flags>1)return stop(c);
  uint64_t bytes=(uint64_t)in_frames*x->channels*4;uint64_t out_bytes=(uint64_t)in_frames*(x->kind==1?x->reverb.output_channels:x->channels)*4;if(bytes>UINT32_MAX||!se_ptr(c,inbuf,bytes,0)||!se_ptr(c,outbuf,out_bytes,1))return c->error?c->error:stop(c);
  uint32_t output_channels=x->kind==1?x->reverb.output_channels:x->channels;
  if(x->kind==2&&inbuf!=outbuf)return stop(c);
  if(inbuf!=outbuf&&inbuf<outbuf+out_bytes&&outbuf<inbuf+bytes)return stop(c);
  if(inbuf==outbuf&&output_channels!=x->channels)return stop(c);
  if(x->kind==1&&p->reverb_bypass){
   for(uint32_t f=0;f<in_frames;f++){
    float dry[SE_XAPO_REVERB_MAX_CHANNELS]={0};
    if(in_flags)for(uint32_t ch=0;ch<x->channels;ch++){uint32_t bits=(uint32_t)se_load(c,inbuf+((uint64_t)f*x->channels+ch)*4,4);memcpy(&dry[ch],&bits,4);}
    for(uint32_t ch=0;ch<output_channels;ch++){float val=ch<x->channels?dry[ch]:0.0f;uint32_t bits;memcpy(&bits,&val,4);se_store(c,outbuf+((uint64_t)f*output_channels+ch)*4,bits,4);}
   }
   se_store(c,outp+8,in_flags?1:0,4);se_store(c,outp+12,in_frames,4);return c->error?c->error:done(c,0,ret);
  }
  if(x->reverb.original){float*input=malloc(bytes?bytes:1),*output=malloc(out_bytes?out_bytes:1);if(!input||!output){free(input);free(output);return stop(c);}memcpy(input,se_ptr(c,inbuf,bytes,0),bytes);memcpy(output,se_ptr(c,outbuf,out_bytes,0),out_bytes);uint32_t flags=(uint32_t)se_load(c,outp+8,4),frames=out_frames;int rc=original_process_accounted64(x->reverb.original_ops,x->reverb.original,input,output,in_frames,in_flags,enabled,&flags,&frames);if(!rc){memcpy(se_ptr(c,outbuf,out_bytes,1),output,out_bytes);se_store(c,outp+8,flags,4);se_store(c,outp+12,frames,4);}free(input);free(output);return rc?stop(c):done(c,0,ret);}
  if(x->kind==2&&enabled){memset(x->meter_peak,0,sizeof(x->meter_peak));memset(x->meter_sumsq,0,sizeof(x->meter_sumsq));x->meter_samples=0;}
  for(uint32_t f=0;f<in_frames;f++){
   float frame[XAUDIO2_MAX_AUDIO_CHANNELS]={0},result[XAUDIO2_MAX_AUDIO_CHANNELS]={0};
   if(in_flags)for(uint32_t ch=0;ch<x->channels;ch++){uint32_t bits=(uint32_t)se_load(c,inbuf+((uint64_t)f*x->channels+ch)*4,4);memcpy(&frame[ch],&bits,4);}
   if(x->kind==1)se_xapo_reverb_process_frame64(&x->reverb,frame,result,enabled!=0);
   else{memcpy(result,frame,(size_t)x->channels*4);if(enabled)xapo_meter_record64(x,frame);}
   for(uint32_t ch=0;ch<output_channels;ch++){uint32_t bits;memcpy(&bits,&result[ch],4);se_store(c,outbuf+((uint64_t)f*output_channels+ch)*4,bits,4);}
  }
  se_store(c,outp+8,1,4);se_store(c,outp+12,in_frames,4);return c->error?c->error:done(c,0,ret);
 }
 if(slot==11||slot==12){uint32_t frames=(uint32_t)se_winarg(c,1);if(c->error)return c->error;if(!x->locked)return stop(c);if(x->reverb.original){uint32_t out=0;if(x->reverb.original_ops->frames(x->reverb.original,slot,frames,&out))return stop(c);return done(c,out,ret);}return done(c,frames,ret);}
 return stop(c);
}
int se_xaudio27_dispatch(SeCpu*c,SeXAudio27*p,uint64_t target){
 if(c->error)return c->error;if(!p){se_xaudio27_log_rejection64(c,p,target,"missing_proxy");return c->error=SE_TARGET;}int rc;const char*lock_reason=NULL;if(alock(c,p,&lock_reason)){se_xaudio27_log_rejection64(c,p,target,lock_reason?lock_reason:"audio_lock_unknown");return c->error;}rc=dispatch_locked(c,p,target);if(rc&&(target==SE_XAUDIO27_THUNK+128||target==SE_XAUDIO27_THUNK+144||target==SE_XAUDIO27_THUNK+160))rejection_log64(c,p,target,"provider_create_failure_snapshot",1);aunlock(p);return rc;}
/* Retail 2.7 DestroyVoice is void and silently leaves a voice with inbound
 * sends alive (its native base voice keeps that dependency count). Final
 * IXAudio2::Release instead owns and tears down the entire remaining graph. */
static int voice_has_inbound64(SeXAudio27*p,SeXAudioVoice*v){
 for(unsigned i=0;i<p->voice_count;i++)if(p->voices[i].alive&& &p->voices[i]!=v)
  for(unsigned j=0;j<p->voices[i].send_count;j++)if(p->voices[i].send_index[j]==(unsigned)(v-p->voices))return 1;
 return 0;
}
static int destroy_voice_locked64(SeCpu*c,SeXAudio27*p,SeXAudioVoice*v){
 cancel_voice_operations64(p,v);{while(v->queued){free_native(p,v,&v->buffers[v->head]);v->head=(v->head+1)%XAUDIO_MAX_BUFFERS;v->queued--;}v->flush_count=0;}release_wma_owner64(p,v);
  /* No callbacks can survive DestroyVoice, including events copied before
   * this turn. The audio lock waits for any native pass already in flight. */
  uint32_t keep=0;for(uint32_t q=0;q<p->event_count;q++){SeXAudioEvent e=p->events[(p->event_head+q)%XAUDIO_EVENT_STORAGE];if(e.voice==(uint32_t)(v-p->voices))continue;p->events[(p->event_head+keep++)%XAUDIO_EVENT_STORAGE]=e;}p->event_count=keep;
  if(v->kind==2){p->master_index=-1;if(p->native_open){se_audio_close64(p->backend,p->engine);p->native_open=0;p->native_started=0;}}if(v->guest_effect.xapo){if(guest_effect_release64(c,p,&v->guest_effect))return c->error;v->effect_count=0;}for(unsigned q=0;q<v->effect_count;q++){SeXAudioEffect*x=&p->xapos[v->effect_index[q]];x->attached_voice=UINT32_MAX;x->locked=0;se_xapo_reverb_destroy64(&x->reverb);xapo_release_internal(x);}v->effect_count=0;se_xwma_close64(v->wma);v->wma=NULL;v->alive=0;v->send_count=0;v->flags=0;return SE_OK;
}
static int dispatch_locked(SeCpu*c,SeXAudio27*p,uint64_t target){
 if(c->error)return c->error;
 if(!p||target<SE_XAUDIO27_THUNK||target>=SE_XAUDIO27_THUNK+XAUDIO_ENGINE_SLOTS*16||(target-SE_XAUDIO27_THUNK)%16)return stop(c);
 uint64_t this_object=se_winarg(c,0);if(c->error){rejection_log64(c,p,target,"engine_this_argument",1);return c->error;}int parameters=0,index=xapo_find(p,this_object,&parameters);
 if(index>=0)return xapo_dispatch_locked(c,p,target,this_object,index,parameters);
 if(!p->refs||this_object!=p->object){rejection_log64(c,p,target,!p->refs?"engine_not_live":"engine_object_identity",1);return stop(c);}
 if(se_load(c,p->object,8)!=p->base){rejection_log64(c,p,target,"engine_vtable_memory_or_identity",1);return c->error?c->error:stop(c);}
 uint64_t ret=se_load(c,c->r[4],8);if(c->error){rejection_log64(c,p,target,"return_address_memory",1);return c->error;}
 unsigned slot=(unsigned)((target-SE_XAUDIO27_THUNK)/16);
 if(p->critical_error&&slot>=3&&slot!=7&&slot!=12)return create_reject64(c,p,target,"engine_critical_error",p->critical_error,ret,0);
 if(p->callback_depth&&(slot==8||slot==9||slot==10||slot==11))return create_reject64(c,p,target,"lifecycle_inside_processing_callback",XAUDIO2_E_INVALID_CALL,ret,0);
 if(slot==0){uint64_t g=se_winarg(c,1),out=se_winarg(c,2);const uint8_t*b=se_ptr(c,g,16,0);if(!b||!out||!se_ptr(c,out,8,1))return c->error?c->error:stop(c);
  if(memcmp(b,iid,16)&&memcmp(b,unknown,16)){se_store(c,out,0,8);return done(c,0x80004002,ret);}
  if(p->refs==UINT32_MAX)return stop(c);++p->refs;se_store(c,out,p->object,8);return done(c,0,ret);
 }
 if(slot==1){if(p->refs==UINT32_MAX)return stop(c);return done(c,++p->refs,ret);}
 if(slot==2){
  if(p->callback_depth){foreign_refusal64(p,"Release");return stop(c);}
  if(p->refs==1&&p->native_mix&&!p->mixer_joined)return stop(c);
  if(p->refs==1){if(!se_ptr(c,p->object,8,1))return c->error;/* The final engine reference owns every remaining voice, including
    * mastering/submix voices whose earlier DestroyVoice was refused. The
    * embedding joins the mixer before this native endpoint is closed. */
   for(unsigned i=0;i<p->voice_count;i++)if(p->voices[i].alive){if(destroy_voice_locked64(c,p,&p->voices[i]))return c->error;}
   p->engine_started=0;
   if(p->engine){uint32_t left=UINT32_MAX;int rc=se_audio_engine_release64(p->backend,p->engine,&left);if(rc||left)return stop(c);p->engine=0;if(p->virtual_null_device){if(se_audio_force_null_sink64(p->backend,0)!=SE_AUDIO_OK)return stop(c);p->virtual_null_device=0;}}se_store(c,p->object,0,8);
   p->engine_callback_count=0;memset(p->engine_callbacks,0,sizeof(p->engine_callbacks));
   uint32_t keep=0;for(uint32_t q=0;q<p->event_count;q++){SeXAudioEvent e=p->events[(p->event_head+q)%XAUDIO_EVENT_STORAGE];if(e.voice==UINT32_MAX)continue;p->events[(p->event_head+keep++)%XAUDIO_EVENT_STORAGE]=e;}p->event_count=keep;
  }
  return done(c,--p->refs,ret);
 }
 if(slot==5){uint32_t flags=(uint32_t)se_winarg(c,1),processor=(uint32_t)se_winarg(c,2);if(c->error)return c->error;if(flags||processor!=UINT32_MAX||p->engine)return stop(c);
  uint64_t token=0;int rc=se_audio_engine_create64(p->backend,&token);if(rc==SE_AUDIO_NATIVE)return done(c,0x80004005,ret);if(rc||!token)return stop(c);p->engine=token;p->engine_started=1;return done(c,0,ret);
 }
 if(slot==6||slot==7){
  uint64_t object=se_winarg(c,1);if(c->error)return c->error;if(!p->engine)return stop(c);
  if(p->callback_depth)return slot==6?done(c,XAUDIO2_E_INVALID_CALL,ret):stop(c);
  if(!object)return done(c,XAUDIO_E_INVALIDARG,ret);
  if(slot==6){
   if(p->engine_callback_count==XAUDIO_ENGINE_CALLBACK_MAX||p->next_registration==UINT64_MAX||!se_ptr(c,object,8,0))return c->error?c->error:stop(c);
   uint64_t vt=se_load(c,object,8);if(c->error)return c->error;if(!vt||!se_ptr(c,vt,24,0))return c->error?c->error:stop(c);
   SeXAudioEngineCallback cb={.object=object};for(unsigned i=0;i<3;i++){cb.methods[i]=se_load(c,vt+(uint64_t)i*8,8);if(c->error)return c->error;if(!cb.methods[i])return done(c,XAUDIO_E_INVALIDARG,ret);}
   cb.registration=++p->next_registration;p->engine_callbacks[p->engine_callback_count++]=cb;return done(c,0,ret);
  }
  for(uint32_t i=0;i<p->engine_callback_count;i++)if(p->engine_callbacks[i].object==object){
   uint64_t registration=p->engine_callbacks[i].registration;
   /* Cancel this registration's pending events before allowing its object to
    * be freed. A later registration at the same guest address is independent. */
   uint32_t keep=0;for(uint32_t q=0;q<p->event_count;q++){SeXAudioEvent e=p->events[(p->event_head+q)%XAUDIO_EVENT_STORAGE];if(e.voice==UINT32_MAX&&e.registration==registration)continue;p->events[(p->event_head+keep++)%XAUDIO_EVENT_STORAGE]=e;}p->event_count=keep;
   memmove(&p->engine_callbacks[i],&p->engine_callbacks[i+1],(p->engine_callback_count-i-1)*sizeof(p->engine_callbacks[0]));p->engine_callback_count--;memset(&p->engine_callbacks[p->engine_callback_count],0,sizeof(p->engine_callbacks[0]));return done(c,0,ret);
  }
  return done(c,0,ret); /* void method: an absent registration has no effect */
 }
  if(slot==3){uint64_t out=se_winarg(c,1);if(c->error)return c->error;if(!p->engine||!out)return stop(c);if(!se_ptr(c,out,4,1))return c->error;int32_t count=-1;if(device_count(c,p,&count))return c->error;se_store(c,out,(uint32_t)count,4);return done(c,0,ret);}
 if(slot==4){
  uint32_t index=(uint32_t)se_winarg(c,1);uint64_t out=se_winarg(c,2);
  if(c->error)return c->error;if(!p->engine||!out)return stop(c);
  if(!se_ptr(c,out,XAUDIO_DEVICE_DETAILS_BYTES,1))return c->error;
  int32_t count=-1;if(device_count(c,p,&count))return c->error;if(index>=(uint32_t)count)return done(c,XAUDIO_E_INVALIDARG,ret);
  /* XAUDIO2_DEVICE_DETAILS is WCHAR[256], WCHAR[256], ROLE, then the
   * 40-byte WAVEFORMATEXTENSIBLE: 1068 bytes with no pointer fields. Legacy
   * transports and the Android logical endpoint use the declared stereo/48k
   * format. Physical transport negotiation must not alter these guest bytes. */
  char name[1024];const char*display=name;int name_rc=SE_AUDIO_UNSUPPORTED;
  if(p->virtual_null_device)display="SE64_Null_Sink";
  else{name_rc=se_audio_device_name64(p->backend,p->engine,index,name,sizeof(name));if(name_rc==SE_AUDIO_UNSUPPORTED)display="AAudio Default";else if(name_rc!=SE_AUDIO_OK)return stop(c);}
  for(uint32_t i=0;i<XAUDIO_DEVICE_DETAILS_BYTES;i++){se_store(c,out+i,0,1);if(c->error)return c->error;}
  if(p->virtual_null_device){if(put_wide_ascii(c,out,"SE64_Null_Sink")||put_wide_ascii(c,out+512,"Headless Null Audio Sink"))return c->error;}
  else if(put_wide_utf8(c,out,display)||put_wide_utf8(c,out+512,display))return c->error;
  se_store(c,out+1024,0x0f,4); /* GlobalDefaultDevice */
  SeAudioEndpoint64 endpoint={.rate=48000,.channels=2,.channel_mask=3};
  uint64_t f=out+1028;
  se_store(c,f,0xfffe,2);se_store(c,f+2,endpoint.channels,2);se_store(c,f+4,endpoint.rate,4);
  se_store(c,f+8,endpoint.rate*endpoint.channels*4,4);se_store(c,f+12,endpoint.channels*4,2);se_store(c,f+14,32,2);se_store(c,f+16,22,2);
  se_store(c,f+18,32,2);se_store(c,f+20,endpoint.channel_mask,4); /* valid bits; FL | FR */
  static const uint8_t ieee_float_guid[16]={3,0,0,0,0,0,0x10,0,0x80,0,0,0xaa,0,0x38,0x9b,0x71};
  for(uint32_t i=0;i<sizeof(ieee_float_guid);i++){se_store(c,f+24+i,ieee_float_guid[i],1);if(c->error)return c->error;}
  return done(c,0,ret);
 }
 if(slot==13){uint32_t id=(uint32_t)se_winarg(c,1);if(c->error)return c->error;if(!p->engine)return stop(c);if(commit_operations64(c,p,id))return c->error;return done(c,0,ret);}
 if(slot==11||slot==12){if(p->callback_depth)return stop(c);if(!p->engine)return stop(c);if(slot==11){p->engine_started=1;if(p->native_open){int rc=se_audio_start64(p->backend,p->engine);if(rc)return done(c,XAUDIO_E_FAIL,ret);p->native_started=1;}}else{if(commit_operations64(c,p,0))return c->error;p->engine_started=0;if(p->native_open&&p->native_started){se_audio_stop64(p->backend,p->engine);p->native_started=0;}}return done(c,0,ret);}
 if(slot==9){
  uint64_t out=se_winarg(c,1),sends=se_winarg(c,6),effects=se_winarg(c,7);uint32_t channels=(uint32_t)se_winarg(c,2),rate=(uint32_t)se_winarg(c,3),flags=(uint32_t)se_winarg(c,4),stage=(uint32_t)se_winarg(c,5);
  if(c->error)return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);if(!p->engine||!out||!channels||channels>XAUDIO2_MAX_AUDIO_CHANNELS||rate<XAUDIO2_MIN_SAMPLE_RATE||rate>XAUDIO2_MAX_SAMPLE_RATE)return create_reject64(c,p,target,"submix_engine_output_channels_or_rate",XAUDIO_E_INVALIDARG,ret,0);if(flags&~UINT32_C(8))return create_reject64(c,p,target,"submix_flags",0,ret,1);if(free_voice64(p)>=XAUDIO_MAX_VOICES)return create_reject64(c,p,target,"provider_voice_limit",0,ret,1);
  uint32_t i=free_voice64(p),n=0,indices[XAUDIO_MAX_SENDS],route_flags[XAUDIO_MAX_SENDS],effect_count=0,effect_index[XAUDIO_MAX_EFFECTS]={0},effect_enabled[XAUDIO_MAX_EFFECTS]={0};uint64_t guest_effect_object=0;float matrices[XAUDIO_MAX_SENDS][XAUDIO2_MAX_MATRIX_COEFFICIENTS];const char*send_reason=NULL;if(parse_sends(c,p,i,channels,rate,3,stage,sends,&n,indices,route_flags,matrices,&send_reason))return create_reject64(c,p,target,send_reason?send_reason:"submix_send_memory",0,ret,1);
  int erc=parse_effect_chain64(c,p,effects,i,channels,rate,&effect_count,effect_index,effect_enabled,&guest_effect_object);if(c->error)return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);if(erc)return create_reject64(c,p,target,"effect_chain_parse_or_commit",(uint32_t)erc,ret,erc==SE_TARGET);
  uint64_t area=p->base+XAUDIO_VOICE_AREA+(uint64_t)i*XAUDIO_VOICE_STRIDE,obj=area;if(!se_ptr(c,out,8,1)||!se_ptr(c,p->base+XAUDIO_VOICE_VTABLE,XAUDIO_VOICE_SLOTS*8,1)||!se_ptr(c,obj,8,1))return create_reject64(c,p,target,"create_guest_memory",0,ret,1);
  SeXAudioVoice*v=&p->voices[i];memset(v,0,sizeof(*v));v->kind=3;v->creation_flags=flags;v->channels=channels;v->rate=rate;v->processing_stage=stage;v->volume=1;for(unsigned q=0;q<channels;q++)v->channel_volume[q]=1;v->send_count=n;memcpy(v->send_flags,route_flags,n*sizeof(uint32_t));memcpy(v->send_index,indices,n*sizeof(uint32_t));memcpy(v->send_matrix,matrices,sizeof(matrices));
  erc=commit_effect_chain64(c,p,v,i,effect_count,effect_index,effect_enabled,guest_effect_object);if(c->error)return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);if(erc){memset(v,0,sizeof(*v));return create_reject64(c,p,target,"effect_chain_parse_or_commit",(uint32_t)erc,ret,erc==SE_TARGET);}
  requested_init64(v);for(unsigned q=0;q<XAUDIO_VOICE_SLOTS;q++)se_store(c,p->base+XAUDIO_VOICE_VTABLE+8*q,XAUDIO_VOICE_THUNK+q*16,8);v->object=obj;se_store(c,obj,p->base+XAUDIO_VOICE_VTABLE,8);v->alive=1;if(i==p->voice_count)p->voice_count++;se_store(c,out,obj,8);return done(c,0,ret);
 }
 if(slot==10){
  uint64_t out=se_winarg(c,1),effects=se_winarg(c,6);uint32_t channels=(uint32_t)se_winarg(c,2),rate=(uint32_t)se_winarg(c,3),flags=(uint32_t)se_winarg(c,4),device_index=(uint32_t)se_winarg(c,5);
  if(c->error)return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);
  /* An active native mixer owns its buffer/capture layout until joined. */
  if(p->native_mix&&p->master_index<0)return create_reject64(c,p,target,"master_recreate_before_mixer_join",0,ret,1);
  if(!p->engine||!out||p->master_index>=0||channels>XAUDIO2_MAX_AUDIO_CHANNELS||(rate&&(rate<XAUDIO2_MIN_SAMPLE_RATE||rate>XAUDIO2_MAX_SAMPLE_RATE||rate%XAUDIO2_QUANTUM_DENOMINATOR)))return create_reject64(c,p,target,"master_engine_output_channels_rate_or_duplicate",XAUDIO_E_INVALIDARG,ret,0);
  if(flags)return create_reject64(c,p,target,"master_flags",XAUDIO_E_INVALIDARG,ret,0);
  int32_t device_count_value=-1;if(device_count(c,p,&device_count_value))return create_reject64(c,p,target,"master_device_enumeration",0,ret,1);
  if(device_index>=(uint32_t)device_count_value)return create_reject64(c,p,target,"master_device_index",XAUDIO_E_INVALIDARG,ret,0);
  char device_name[1024];const char*native_device=NULL;
  if(!p->virtual_null_device){int name_rc=se_audio_device_name64(p->backend,p->engine,device_index,device_name,sizeof(device_name));if(name_rc==SE_AUDIO_OK)native_device=device_name;else if(name_rc!=SE_AUDIO_UNSUPPORTED)return create_reject64(c,p,target,"master_native_device_name",0,ret,1);}
  SeAudioEndpoint64 endpoint;int callback_output=endpoint_info64(p,&endpoint);
  if(callback_output&&channels&&channels!=1&&channels!=2&&channels!=6)return create_reject64(c,p,target,"master_callback_output_channels",XAUDIO_E_INVALIDARG,ret,0);
  if(free_voice64(p)>=XAUDIO_MAX_VOICES)return create_reject64(c,p,target,"provider_voice_limit",0,ret,1);uint32_t i=free_voice64(p),voice_channels=channels?channels:2,voice_rate=rate?rate:48000,effect_count=0,effect_index[XAUDIO_MAX_EFFECTS]={0},effect_enabled[XAUDIO_MAX_EFFECTS]={0};uint64_t guest_effect_object=0;int erc=parse_effect_chain64(c,p,effects,i,voice_channels,voice_rate,&effect_count,effect_index,effect_enabled,&guest_effect_object);if(c->error)return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);if(erc)return create_reject64(c,p,target,"effect_chain_parse_or_commit",(uint32_t)erc,ret,erc==SE_TARGET);uint64_t area=p->base+XAUDIO_VOICE_AREA+(uint64_t)i*XAUDIO_VOICE_STRIDE,obj=area;
  if(!se_ptr(c,out,8,1)||!se_ptr(c,p->base+XAUDIO_VOICE_VTABLE,XAUDIO_VOICE_SLOTS*8,1)||!se_ptr(c,obj,8,1))return create_reject64(c,p,target,"create_guest_memory",0,ret,1);
  if(i==p->voice_count)p->voice_count++;SeXAudioVoice*v=&p->voices[i];memset(v,0,sizeof(*v));v->kind=2;v->volume=1;v->channels=voice_channels;v->rate=voice_rate;for(unsigned q=0;q<v->channels;q++)v->channel_volume[q]=1;
  requested_init64(v);for(unsigned q=0;q<XAUDIO_VOICE_SLOTS;q++)se_store(c,p->base+XAUDIO_VOICE_VTABLE+8*q,XAUDIO_VOICE_THUNK+q*16,8);v->object=obj;se_store(c,obj,p->base+XAUDIO_VOICE_VTABLE,8);p->callback_output=callback_output;p->mix_channels=callback_output?voice_channels:2;
  SeAudioFormat64 f={XAUDIO2_NATIVE_OUTPUT_RATE,p->mix_channels,SE_AUDIO_FLOAT32_LE,65536-(65536%(p->mix_channels*4))};int open_rc=se_audio_open64(p->backend,p->engine,native_device,&f);p->native_open=open_rc==SE_AUDIO_OK;
  if(open_rc!=SE_AUDIO_OK&&!p->null_sink){memset(v,0,sizeof(*v));p->voice_count--;return create_reject64(c,p,target,"native_output_open_failed",XAUDIO_E_FAIL,ret,0);}
  erc=commit_effect_chain64(c,p,v,i,effect_count,effect_index,effect_enabled,guest_effect_object);if(c->error)return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);if(erc){if(open_rc==SE_AUDIO_OK)se_audio_close64(p->backend,p->engine);memset(v,0,sizeof(*v));if(i+1==p->voice_count)p->voice_count--;return create_reject64(c,p,target,"effect_chain_parse_or_commit",(uint32_t)erc,ret,erc==SE_TARGET);}
  v->alive=1;p->master_index=(int)i;se_store(c,out,obj,8);return done(c,0,ret);
 }
 if(slot==8){
  uint64_t out=se_winarg(c,1),fmt=se_winarg(c,2),cb=se_winarg(c,5),sends=se_winarg(c,6),effects=se_winarg(c,7);uint32_t flags=(uint32_t)se_winarg(c,3),rb=(uint32_t)se_winarg(c,4);float maxr;memcpy(&maxr,&rb,4);
  if(c->error)return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);if(!p->engine||!out||p->master_index<0||!isfinite(maxr)||maxr<1||maxr>1024)return create_reject64(c,p,target,"source_engine_output_master_or_ratio",XAUDIO_E_INVALIDARG,ret,0);
  /* The pinned retail 2.7 DLL accepts MUSIC (0x10), tracks it in an engine
   * list and reports it in GetVoiceDetails; it does not change source DSP.
   * There is no release-build invalid-bit mask: other inert DWORD bits are
   * retained too. USEFILTER (8) selects the independently replayed 2.7
   * state-variable filter. NOPITCH (2) fixes pitch at 1, and NOSRC (4)
   * implies NOPITCH and requires matching route rates. Out-of-profile pitch
   * changes/rate mismatches stop rather than inventing retail HRESULTs. See
   * xaudio27-source-flags64.md and oracle_xaudio27_flags64.py. */
  if(flags&4)flags|=2; /* retail NOSRC implies NOPITCH */
  if(free_voice64(p)>=XAUDIO_MAX_VOICES)return source_voice_stop64(c,"provider_voice_limit",flags,maxr,cb,sends,effects,0,0,0,0,0,0,0,0,"768 live voice slots");
  if(!se_ptr(c,out,8,1))return source_voice_stop64(c,"output_pointer_invalid",flags,maxr,cb,sends,effects,0,0,0,0,0,0,0,0,"guest output is not writable");if(!se_ptr(c,fmt,18,0))return source_voice_stop64(c,"format_pointer_invalid",flags,maxr,cb,sends,effects,0,0,0,0,0,0,0,0,"WAVEFORMATEX is not readable");uint32_t tag=(uint32_t)se_load(c,fmt,2),ch=(uint32_t)se_load(c,fmt+2,2),sr=(uint32_t)se_load(c,fmt+4,4),avg=(uint32_t)se_load(c,fmt+8,4),align=(uint32_t)se_load(c,fmt+12,2),bits=(uint32_t)se_load(c,fmt+14,2),extra=(uint32_t)se_load(c,fmt+16,2);if(c->error)return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);
  if(tag==0xfffe){
   static const uint8_t pcm_guid[16]={1,0,0,0,0,0,0x10,0,0x80,0,0,0xaa,0,0x38,0x9b,0x71};
   static const uint8_t float_guid[16]={3,0,0,0,0,0,0x10,0,0x80,0,0,0xaa,0,0x38,0x9b,0x71};
   if(extra!=22||!se_ptr(c,fmt,40,0))return create_reject64(c,p,target,"extensible_size_or_memory",XAUDIO_E_INVALIDARG,ret,0);
   uint32_t valid=(uint32_t)se_load(c,fmt+18,2),mask=(uint32_t)se_load(c,fmt+20,4);const uint8_t*sub=se_ptr(c,fmt+24,16,0);if(!sub)return create_reject64(c,p,target,"create_guest_memory",0,ret,1);
   if(valid!=bits)return create_reject64(c,p,target,"extensible_valid_bits",XAUDIO_E_INVALIDARG,ret,0);
   if(!memcmp(sub,pcm_guid,16))tag=1;else if(!memcmp(sub,float_guid,16))tag=3;else return create_reject64(c,p,target,"extensible_subformat",XAUDIO_E_INVALIDARG,ret,0);
   if(mask){unsigned set=0;for(uint32_t q=mask;q;q&=q-1)set++;if(set!=ch)return create_reject64(c,p,target,"extensible_channel_mask",XAUDIO_E_INVALIDARG,ret,0);}
  }
  /* WMA source voices: the WAVEFORMATEX describes the compressed xWMA stream
   * (nBlockAlign = fixed compressed packet size). The original GOG Data set
   * has five observed WMAUDIO2 tuples (music and FUZ dialogue), all
   * cbSize=0; other WMA tuples are outside the
   * decoder's declared game-asset profile.
   * The decoded voice stream is 16-bit PCM: block_align=channels*2 and all
   * buffer positions are decoded blocks. A format the native decoder cannot
   * open is outside the declared profile: explicit stop, never a fake voice. */
  SeXwmaDecoder64*wma=NULL;
  if(tag==0x161||tag==0x162){
   if(extra>18)return create_reject64(c,p,target,"xwma_extra_size",XAUDIO_E_INVALIDARG,ret,0); /* cbSize: 0|4 (0x161), 18 (0x162) checked by the decoder open */
   if(extra&&!se_ptr(c,fmt+18,extra,0))return create_reject64(c,p,target,"create_guest_memory",0,ret,1);
   SeXwmaFormat64 xf;memset(&xf,0,sizeof xf);xf.tag=(uint16_t)tag;xf.channels=(uint16_t)ch;xf.rate=sr;xf.byte_rate=avg;xf.block_align=(uint16_t)align;xf.bits=(uint16_t)bits;xf.extra_bytes=extra;
   uint8_t xb[18];const uint8_t*src=extra?se_ptr(c,fmt+18,extra,0):NULL;if(src)memcpy(xb,src,extra);else if(extra){for(uint32_t q=0;q<extra;q++)xb[q]=(uint8_t)se_load(c,fmt+18+q,1);if(c->error)return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);}
   xf.extra=extra?xb:NULL;int open_reason=SE_XWMA_OPEN_OK;wma=se_xwma_open_diagnostic64(&xf,&open_reason);if(!wma)return source_voice_stop64(c,"xwma_decoder_open_rejected",flags,maxr,cb,sends,effects,1,(uint32_t)xf.tag,xf.channels,xf.rate,xf.byte_rate,xf.block_align,xf.bits,xf.extra_bytes,se_xwma_open_reason_name64(open_reason));
   bits=16;align=ch*2;
  }
  else{
  if(tag!=1&&tag!=3)return source_voice_stop64(c,"unsupported_wave_format_tag",flags,maxr,cb,sends,effects,1,tag,ch,sr,avg,align,bits,extra,"provider implements PCM/float32/EXTENSIBLE and WMAUDIO2/3 only");if((tag==1&&bits!=8&&bits!=16)||(tag==3&&bits!=32))return create_reject64(c,p,target,"pcm_sample_bits",XAUDIO_E_INVALIDARG,ret,0);
  if(ch<1||ch>XAUDIO2_MAX_AUDIO_CHANNELS)return create_reject64(c,p,target,"pcm_channels",XAUDIO_E_INVALIDARG,ret,0);
  if(sr<XAUDIO2_MIN_SAMPLE_RATE||sr>XAUDIO2_MAX_SAMPLE_RATE)return create_reject64(c,p,target,"pcm_sample_rate",XAUDIO_E_INVALIDARG,ret,0);
  if(align!=ch*(bits/8))return create_reject64(c,p,target,"pcm_block_alignment",XAUDIO_E_INVALIDARG,ret,0);
  if(avg!=sr*align)return create_reject64(c,p,target,"pcm_average_byte_rate",XAUDIO_E_INVALIDARG,ret,0);
  if(extra&&((uint32_t)se_load(c,fmt,2)!=0xfffe))return create_reject64(c,p,target,"pcm_extra_size",XAUDIO_E_INVALIDARG,ret,0);
  }
  if(sends&&(!se_ptr(c,sends,8,0))){se_xwma_close64(wma);return create_reject64(c,p,target,"source_send_header_memory",0,ret,1);}
  uint64_t cbfunctions[7]={0};if(cb){if(!se_ptr(c,cb,8,0)){se_xwma_close64(wma);return create_reject64(c,p,target,"source_callback_object_memory",0,ret,1);}uint64_t vt=se_load(c,cb,8);if(c->error){se_xwma_close64(wma);return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);}if(!vt||!se_ptr(c,vt,56,0)){se_xwma_close64(wma);return source_voice_stop64(c,"callback_vtable_invalid",flags,maxr,cb,sends,effects,1,tag,ch,sr,avg,align,bits,extra,"callback object has no readable seven-entry vtable");}for(unsigned q=0;q<7;q++)cbfunctions[q]=se_load(c,vt+q*8,8);if(c->error){se_xwma_close64(wma);return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);}}
  const char*send_reject=NULL;uint32_t i=free_voice64(p),n=0,indices[XAUDIO_MAX_SENDS],route_flags[XAUDIO_MAX_SENDS],effect_count=0,effect_index[XAUDIO_MAX_EFFECTS]={0},effect_enabled[XAUDIO_MAX_EFFECTS]={0};uint64_t guest_effect_object=0;float matrices[XAUDIO_MAX_SENDS][XAUDIO2_MAX_MATRIX_COEFFICIENTS];int send_rc=parse_sends(c,p,i,ch,sr,1,0,sends,&n,indices,route_flags,matrices,&send_reject);if(send_rc){se_xwma_close64(wma);if(send_rc==SE_TARGET)return source_voice_stop64(c,"send_graph_rejected",flags,maxr,cb,sends,effects,1,tag,ch,sr,avg,align,bits,extra,send_reject);return create_reject64(c,p,target,"create_guest_memory",0,ret,1);}
  if(flags&4)for(unsigned q=0;q<n;q++)if(p->voices[indices[q]].rate!=sr){se_xwma_close64(wma);return source_voice_stop64(c,"nosrc_destination_rate_mismatch",flags,maxr,cb,sends,effects,1,tag,ch,sr,avg,align,bits,extra,"NOSRC requires matching route rates");}
  int erc=parse_effect_chain64(c,p,effects,i,ch,sr,&effect_count,effect_index,effect_enabled,&guest_effect_object);if(c->error){se_xwma_close64(wma);return create_reject64(c,p,target,"create_guest_memory",0,ret,1);}if(erc){se_xwma_close64(wma);return erc==SE_TARGET?source_voice_stop64(c,"effect_chain_rejected",flags,maxr,cb,sends,effects,1,tag,ch,sr,avg,align,bits,extra,"guest effect requires an unavailable native-mixer callback context"):create_reject64(c,p,target,"source_effect_parse_or_commit",(uint32_t)erc,ret,0);}
  uint64_t area=p->base+XAUDIO_VOICE_AREA+(uint64_t)i*XAUDIO_VOICE_STRIDE,obj=area;if(!se_ptr(c,p->base+XAUDIO_VOICE_VTABLE,XAUDIO_VOICE_SLOTS*8,1)||!se_ptr(c,obj,8,1)){se_xwma_close64(wma);return create_reject64(c,p,target,"create_guest_memory",0,ret,1);}
  SeXAudioVoice*v=&p->voices[i];memset(v,0,sizeof(*v));v->kind=1;v->creation_flags=flags;v->volume=1;v->ratio=1;v->channels=ch;v->rate=sr;v->bits=bits;v->format=tag;v->block_align=align;v->wma=wma;v->max_ratio=maxr;v->callback_object=cb;memcpy(v->callbacks,cbfunctions,sizeof(cbfunctions));for(unsigned q=0;q<ch;q++)v->channel_volume[q]=1;v->send_count=n;memcpy(v->send_flags,route_flags,n*sizeof(uint32_t));memcpy(v->send_index,indices,n*sizeof(uint32_t));memcpy(v->send_matrix,matrices,sizeof(matrices));
  erc=commit_effect_chain64(c,p,v,i,effect_count,effect_index,effect_enabled,guest_effect_object);if(c->error){se_xwma_close64(wma);memset(v,0,sizeof(*v));return create_reject64(c,p,target,"create_argument_or_fields_memory",0,ret,1);}if(erc){se_xwma_close64(wma);memset(v,0,sizeof(*v));return erc==SE_TARGET?source_voice_stop64(c,"effect_commit_rejected",flags,maxr,cb,sends,effects,1,tag,ch,sr,avg,align,bits,extra,"effect initialization or guest acquisition stopped"):create_reject64(c,p,target,"source_effect_parse_or_commit",(uint32_t)erc,ret,0);}
  requested_init64(v);for(unsigned q=0;q<XAUDIO_VOICE_SLOTS;q++)se_store(c,p->base+XAUDIO_VOICE_VTABLE+8*q,XAUDIO_VOICE_THUNK+q*16,8);v->object=obj;se_store(c,obj,p->base+XAUDIO_VOICE_VTABLE,8);v->alive=1;if(i==p->voice_count)p->voice_count++;se_store(c,out,obj,8);return done(c,0,ret);
 }
 fprintf(stderr,"xaudio27_explicit_stop interface=IXAudio2 slot=%u target=0x%llx\n",slot,(unsigned long long)target);
 return stop(c);
}

static int guest_float(SeCpu*c,uint64_t a,float*out){uint32_t b=(uint32_t)se_load(c,a,4);if(c->error)return c->error;memcpy(out,&b,4);return SE_OK;}
/* Preserve an interrupted guest turn across asynchronous guest callbacks.
 * Published memory/step changes survive; the interrupted register/flag state
 * and the provider's temporary callback frame are restored on success. A
 * genuine guest stop retains its exact CPU state for the caller to diagnose. */
static int callback_call64(SeCpu*c,uint64_t object,uint64_t fn,uint64_t value){
 if(!fn)return SE_OK;if(!c)return SE_TARGET;
 uint64_t saved=c->r[4];if(saved<0x60||(saved&7))return c->error=SE_ALIGNMENT;
 /* Both an import-entry RSP%16==8 and its genuine post-RET RSP%16==0
  * can be interrupted. Place our CALL frame below the live stack, aligned
  * independently; never rearm or replace the caller's original return slot. */
 uint64_t call_sp=(saved&~UINT64_C(15))-0x40,frame_low=call_sp-0x10;
 size_t frame_bytes=(size_t)(saved-frame_low);
 uint8_t*frame=se_ptr(c,frame_low,frame_bytes,1);if(!frame)return c->error;
 uint8_t bytes[0x58];memcpy(bytes,frame,frame_bytes);SeCpu before=*c;
 c->r[1]=object;c->r[2]=value;c->r[4]=call_sp;
 if(se_host_call64(c,fn,SE_CRT_RESUME))return c->error;
 if(c->r[4]!=call_sp)return c->error=SE_TARGET;
 uint64_t steps=c->steps;SeRegion*regions=c->regions;size_t count=c->region_count;
 *c=before;c->steps=steps;c->regions=regions;c->region_count=count;
 frame=se_ptr(c,frame_low,frame_bytes,1);if(!frame)return c->error;
 memcpy(frame,bytes,frame_bytes);return SE_OK;
}
static int voice_callback(SeCpu*c,SeXAudioVoice*v,unsigned which,uint64_t value){
 if(which>=7)return c?stop(c):SE_TARGET;
 return callback_call64(c,v->callback_object,v->callbacks[which],value);
}

int se_xaudio27_destroy_preflight64(SeCpu*c,SeXAudio27*p){
 if(c->error)return c->error;if(!p)return stop(c);
 if(alock(c,p,NULL))return c->error;
 uint64_t object=se_winarg(c,0);SeXAudioVoice*v=NULL;
 for(unsigned i=0;i<p->voice_count;i++)if(p->voices[i].alive&&p->voices[i].object==object){v=&p->voices[i];break;}
 int rc=SE_OK;
 if(!v||p->callback_depth){if(v)foreign_refusal64(p,"DestroyPreflight");rc=stop(c);}
 else if(se_load(c,object,8)!=p->base+XAUDIO_VOICE_VTABLE)rc=c->error?c->error:stop(c);
 else if(!se_ptr(c,c->r[4],8,0))rc=c->error;
 else if(voice_has_inbound64(p,v))rc=SE_XAUDIO27_DESTROY_BLOCKED;
 aunlock(p);return rc;
}


int se_xaudio27_release_preflight64(SeCpu*c,SeXAudio27*p,int*final){
 if(c->error)return c->error;if(!p||!final)return stop(c);
 if(alock(c,p,NULL))return c->error;
 int rc=SE_OK;uint64_t object=se_winarg(c,0);int parameters=0;
 /* XAPO interfaces share the engine method thunks but own independent COM
  * references. Their ordinary dispatch validates Release; they never join
  * the engine's processing thread. */
 if(!c->error&&xapo_find(p,object,&parameters)>=0){*final=0;aunlock(p);return SE_OK;}
 if(c->error)rc=c->error;
 else if(!p->refs||object!=p->object||p->callback_depth)rc=stop(c);
 else if(se_load(c,object,8)!=p->base)rc=c->error?c->error:stop(c);
 else if(!se_ptr(c,c->r[4],8,0)||(p->refs==1&&!se_ptr(c,object,8,1)))rc=c->error;
 if(!rc)*final=p->refs==1;
 aunlock(p);return rc;
}

int se_xaudio27_voice_dispatch(SeCpu*c,SeXAudio27*p,uint64_t target){
 if(c->error)return c->error;if(!p){se_xaudio27_log_rejection64(c,p,target,"missing_proxy");return c->error=SE_TARGET;}int rc;const char*lock_reason=NULL;if(alock(c,p,&lock_reason)){se_xaudio27_log_rejection64(c,p,target,lock_reason?lock_reason:"audio_lock_unknown");return c->error;}rc=voice_dispatch_locked(c,p,target);aunlock(p);return rc;}
/* R21 audiotf2 (se64.nt letter 'v'): turn-free IXAudio2Voice service for the three hot
 * in-world slots - SetVolume (12), SetOutputMatrix (16), IXAudio2SourceVoice::GetState (25).
 * Provider state of a running native mixer is guarded by audio_lock alone (the 'a' mixer pass
 * already mutates the same voices holding only audio_lock), and these slots touch nothing else:
 * slot 25 reads voice state and stores 20 guest bytes, 12/16 append to the provider-private
 * operation list (OperationSet != 0 after StartEngine) or apply in place, then store the
 * requested_* mirrors. No region registry, no heap, no turn-coordinated state.
 * The body is the UNCHANGED voice_dispatch_locked, so every observable result is the turn-bound
 * one. Returns 1 = served (CPU/guest/provider updated exactly as the turn-bound path would), 0 =
 * DECLINED with the CPU and the provider unchanged: the caller runs the unchanged turn-bound
 * path, which then reproduces any stop exactly (never fail). Declines: other slots, no native
 * mixer (then the TURN, not audio_lock, is the provider's guard), this host thread inside a
 * processing pass or callback of p (mixer thread / callback scope: the turn-bound seam laws),
 * audio_lock busy while the caller still holds the turn lazily (alock's suspend-before-wait law
 * is turn-bound - never wait for audio_lock holding the turn), and ANY error of the body: for
 * these three slots every error path (unknown/destroyed voice, vtable, return slot, out pointer,
 * INVALID_OPSET, operation capacity, allocation) returns before the first provider or guest
 * mutation, so restoring rip/rsp/rax/error makes the decline exact. turn_held: 1 = the calling
 * host thread still owns the process turn (lazy NT hold) -> trylock only. */
int se_xaudio27_voice_tf64(SeCpu*c,SeXAudio27*p,uint64_t target,int turn_held){
 if(!c||!p||c->error)return 0;
 if(target!=XAUDIO_VOICE_THUNK+12*16&&target!=XAUDIO_VOICE_THUNK+16*16&&target!=XAUDIO_VOICE_THUNK+25*16)return 0;
 if(se_xaudio_mixer_thread64||se_xaudio_seam_depth64)return 0;
 for(SeXAudioCallbackScope64*s=callback_scope64;s;s=s->previous)if(s->proxy==p)return 0;
 if(!__atomic_load_n(&p->native_mix,__ATOMIC_ACQUIRE))return 0;
 if(turn_held?pthread_mutex_trylock(&p->audio_lock):pthread_mutex_lock(&p->audio_lock))return 0;
 /* native_mix only drops to 0 under audio_lock: observed 1 here = every turn-bound caller
  * that can still mutate the graph also serializes on audio_lock until we unlock */
 if(!p->native_mix||!p->mixer_run){pthread_mutex_unlock(&p->audio_lock);return 0;}
 const uint64_t rip=c->rip,rsp=c->r[4],rax=c->r[0];
 int rc=voice_dispatch_locked(c,p,target);
 if(rc||c->error){c->rip=rip;c->r[4]=rsp;c->r[0]=rax;c->error=0;pthread_mutex_unlock(&p->audio_lock);return 0;}
 pthread_mutex_unlock(&p->audio_lock);
 return 1;
}
static int voice_dispatch_locked(SeCpu*c,SeXAudio27*p,uint64_t target){
 if(c->error)return c->error;
 if(!p||target<XAUDIO_VOICE_THUNK||target>=XAUDIO_VOICE_THUNK+XAUDIO_VOICE_SLOTS*16||(target-XAUDIO_VOICE_THUNK)%16)return stop(c);
 unsigned slot=(unsigned)((target-XAUDIO_VOICE_THUNK)/16);
 uint64_t object=se_winarg(c,0);if(c->error)return c->error;SeXAudioVoice*v=NULL;
 for(unsigned i=0;i<p->voice_count;i++)if(p->voices[i].alive&&p->voices[i].object==object){v=&p->voices[i];break;}
 if(!v||se_load(c,object,8)!=p->base+XAUDIO_VOICE_VTABLE){if(slot==21)fprintf(stderr,"xaudio27_submit_reject reason=%s object=0x%llx status=%d\n",!v?"unknown_voice_object":"voice_vtable_memory_or_identity",(unsigned long long)object,c->error?c->error:SE_TARGET);return c->error?c->error:stop(c);}
 uint64_t ret=se_load(c,c->r[4],8);if(c->error){if(slot==21)fprintf(stderr,"xaudio27_submit_reject reason=return_address_memory status=%d\n",c->error);return c->error;}
 if(p->critical_error&&slot!=18&&slot!=20&&slot!=22){if(slot==21)fprintf(stderr,"xaudio27_submit_reject reason=engine_critical_error hresult=0x%x\n",p->critical_error);return stop(c);}
 if(p->callback_depth&&slot==18){foreign_refusal64(p,"DestroyVoice");return stop(c);}
 if(p->callback_depth&&slot==2)return done(c,XAUDIO2_E_INVALID_CALL,ret);
 if(slot==0){uint64_t out=se_winarg(c,1);if(!out||!se_ptr(c,out,12,1))return c->error?c->error:stop(c);se_store(c,out,v->creation_flags,4);se_store(c,out+4,v->channels,4);se_store(c,out+8,v->rate,4);return done(c,0,ret);}
 if(slot==1){if(voice_operations64(p,v))return stop(c);uint64_t sends=se_winarg(c,1);uint32_t n=0,indices[XAUDIO_MAX_SENDS],route_flags[XAUDIO_MAX_SENDS];float matrices[XAUDIO_MAX_SENDS][XAUDIO2_MAX_MATRIX_COEFFICIENTS];if(parse_sends(c,p,(unsigned)(v-p->voices),v->channels,v->rate,v->kind,v->processing_stage,sends,&n,indices,route_flags,matrices,NULL))return c->error;if(v->creation_flags&4)for(unsigned q=0;q<n;q++)if(p->voices[indices[q]].rate!=v->rate)return stop(c);v->send_count=n;memcpy(v->send_flags,route_flags,n*sizeof(uint32_t));memcpy(v->send_index,indices,n*sizeof(uint32_t));memcpy(v->send_matrix,matrices,sizeof(matrices));memset(v->send_matrix_explicit,0,sizeof(v->send_matrix_explicit));memcpy(v->requested_matrix,v->send_matrix,sizeof v->send_matrix);for(unsigned q=0;q<XAUDIO_MAX_SENDS;q++){memset(&v->send_filter[q],0,sizeof v->send_filter[q]);v->send_filter[q].parameters=(SeXAudioFilterParameters){0,1,1};}return done(c,0,ret);}
 if(slot==2){if(voice_operations64(p,v))return stop(c);uint64_t chain=se_winarg(c,1);if(c->error)return c->error;uint32_t count=0,indices[XAUDIO_MAX_EFFECTS]={0},enabled[XAUDIO_MAX_EFFECTS]={0};uint32_t vi=(uint32_t)(v-p->voices);uint64_t guest_effect_object=0;int erc=parse_effect_chain64(c,p,chain,vi,v->channels,v->rate,&count,indices,enabled,&guest_effect_object);if(c->error)return c->error;if(erc)return erc==SE_TARGET?stop(c):done(c,(uint32_t)erc,ret);erc=commit_effect_chain64(c,p,v,vi,count,indices,enabled,guest_effect_object);if(c->error)return c->error;return erc?(erc==SE_TARGET?stop(c):done(c,(uint32_t)erc,ret)):done(c,0,ret);}
 if(slot==3||slot==4){uint32_t index=(uint32_t)se_winarg(c,1),op=(uint32_t)se_winarg(c,2);if(c->error)return c->error;if(index>=v->effect_count)return done(c,XAUDIO2_E_INVALID_CALL,ret);if(set_operation64(c,p,v,slot,op,index,NULL,0))return c->error;return done(c,0,ret);}
 if(slot==5){uint32_t index=(uint32_t)se_winarg(c,1);uint64_t out=se_winarg(c,2);if(c->error)return c->error;if(index>=v->effect_count||!out||!se_ptr(c,out,4,1))return c->error?c->error:done(c,XAUDIO2_E_INVALID_CALL,ret);se_store(c,out,v->effect_enabled[index]?1:0,4);return done(c,0,ret);}
 if(slot==6||slot==7){uint32_t index=(uint32_t)se_winarg(c,1),size=(uint32_t)se_winarg(c,3);uint64_t data=se_winarg(c,2);uint32_t op=slot==6?(uint32_t)se_winarg(c,4):0;if(c->error)return c->error;if(index>=v->effect_count)return done(c,XAUDIO2_E_INVALID_CALL,ret);if(v->guest_effect.xapo){if(op&&p->engine_started)return stop(c);int rc=guest_effect_parameters64(c,p,&v->guest_effect,data,size,slot==6);return c->error?c->error:done(c,(uint32_t)rc,ret);}SeXAudioEffect*x=&p->xapos[v->effect_index[index]];uint32_t expected=x->kind==2?XAUDIO2FX_VOLUMEMETER_BYTES:SE_XAPO_REVERB_BYTES;if(size!=expected||!data)return stop(c);
  if(slot==6){if(x->kind==2)return done(c,XAUDIO_E_NOTIMPL,ret);SeXapoReverbParameters64 value;if(xapo_read_parameters(c,data,&value))return c->error?c->error:stop(c);if(!se_xapo_reverb_parameters_valid64(&value))return stop(c);if(set_operation64(c,p,v,6,op,index,&value,sizeof value))return c->error;}
  else if(x->kind==2){int mrc=xapo_meter_get64(c,x,data);if(c->error)return c->error;if(mrc)return done(c,(uint32_t)mrc,ret);}
  else if(xapo_write_parameters(c,data,&x->reverb_parameters))return c->error?c->error:done(c,XAUDIO_E_INVALIDARG,ret);
  return done(c,0,ret);}
 if(slot>=8&&slot<=11){
  uint64_t dest=0,address;uint32_t op=0,index=0;SeXAudioFilter*f=&v->filter;
  if(slot>=10){dest=se_winarg(c,1);address=se_winarg(c,2);if(slot==10)op=(uint32_t)se_winarg(c,3);
   int di=!dest&&v->send_count==1?(int)v->send_index[0]:voice_index(p,dest),ri=-1;
   for(unsigned q=0;q<v->send_count;q++)if((int)v->send_index[q]==di){ri=(int)q;break;}
   if(c->error)return c->error;if(v->kind==2||ri<0||!(v->send_flags[ri]&0x80))return stop(c);index=(uint32_t)ri;f=&v->send_filter[index];
  }else{address=se_winarg(c,1);if(slot==8)op=(uint32_t)se_winarg(c,2);if(c->error)return c->error;if(v->kind==2||!(v->creation_flags&8))return stop(c);}
  if(!address)return stop(c);int get=slot==9||slot==11;if(!se_ptr(c,address,12,get))return c->error;
  if(get){uint32_t b;se_store(c,address,f->parameters.type,4);memcpy(&b,&f->parameters.frequency,4);se_store(c,address+4,b,4);memcpy(&b,&f->parameters.one_over_q,4);se_store(c,address+8,b,4);}
  else{SeXAudioFilterParameters value;value.type=(uint32_t)se_load(c,address,4);if(guest_float(c,address+4,&value.frequency)||guest_float(c,address+8,&value.one_over_q))return c->error;
   /* Invalid retail parameters are undefined SDK usage, not invented HRESULTs.
    * 2.7 supports only its four state-variable modes (no 2.8 one-pole modes). */
   if(value.type>3||!isfinite(value.frequency)||value.frequency<0||value.frequency>1||!isfinite(value.one_over_q)||value.one_over_q<=0||value.one_over_q>1.5f)return stop(c);
   if(set_operation64(c,p,v,slot,op,index,&value,sizeof value))return c->error;
  }return done(c,0,ret);
 }
 if(slot==12){uint32_t op=(uint32_t)se_winarg(c,2);float x;memcpy(&x,c->xmm[1],4);if(c->error)return c->error;if(!isfinite(x)||x< -XAUDIO2_MAX_VOLUME_LEVEL||x>XAUDIO2_MAX_VOLUME_LEVEL)return done(c,XAUDIO_E_INVALIDARG,ret);if(set_operation64(c,p,v,12,op,0,&x,4))return c->error;v->requested_volume=x;return done(c,0,ret);}
 if(slot==13){uint64_t out=se_winarg(c,1);if(!out||!se_ptr(c,out,4,1))return c->error?c->error:stop(c);uint32_t b;memcpy(&b,&v->requested_volume,4);se_store(c,out,b,4);return done(c,0,ret);}
 if(slot==14||slot==15){
  uint32_t n=(uint32_t)se_winarg(c,1);uint64_t a=se_winarg(c,2);
  if(c->error)return c->error;if(v->kind==2)return done(c,XAUDIO_E_INVALIDARG,ret);
  if(n!=v->channels||!a)return done(c,XAUDIO_E_INVALIDARG,ret);
  if(!se_ptr(c,a,(uint64_t)n*4,slot==15))return c->error;
  if(slot==14){uint32_t op=(uint32_t)se_winarg(c,3);if(c->error)return c->error;float values[XAUDIO2_MAX_AUDIO_CHANNELS];
   for(unsigned i=0;i<n;i++){if(guest_float(c,a+i*4,&values[i]))return c->error;if(!isfinite(values[i])||fabsf(values[i])>XAUDIO2_MAX_VOLUME_LEVEL)return done(c,XAUDIO_E_INVALIDARG,ret);}
   if(set_operation64(c,p,v,14,op,0,values,n*4))return c->error;memcpy(v->requested_channels,values,n*4);
  }else for(unsigned i=0;i<n;i++){uint32_t b;memcpy(&b,&v->requested_channels[i],4);se_store(c,a+i*4,b,4);}
  return done(c,0,ret);
 }
 if(slot==16||slot==17){
  uint64_t dest=se_winarg(c,1),a=se_winarg(c,4);
  uint32_t src=(uint32_t)se_winarg(c,2),dst=(uint32_t)se_winarg(c,3);
  if(c->error)return c->error;if(v->kind==2)return done(c,XAUDIO_E_INVALIDARG,ret);
  int di=!dest&&v->send_count==1?(int)v->send_index[0]:voice_index(p,dest),ri=-1;
  if(di>=0)for(unsigned q=0;q<v->send_count;q++)if(v->send_index[q]==(unsigned)di){ri=(int)q;break;}
  if(ri<0||src!=v->channels||dst!=p->voices[di].channels||!a)return done(c,XAUDIO_E_INVALIDARG,ret);
  /* Set reads caller coefficients; Get writes them. Preflight before changing
   * graph/guest state, including when the input matrix is read-only. */
  if(!se_ptr(c,a,(uint64_t)src*dst*4,slot==17))return c->error;

  /* IXAudio2Voice uses API index [destination * SourceChannels + source].
   * Keep the mixer/default matrices in their existing internal source-major
   * form; transpose only at the public API boundary, for both Set and Get.
   * https://learn.microsoft.com/en-us/windows/win32/api/xaudio2/nf-xaudio2-ixaudio2voice-setoutputmatrix */
  if(slot==16){
   uint32_t op=(uint32_t)se_winarg(c,5);if(c->error)return c->error;
   float matrix[XAUDIO2_MAX_MATRIX_COEFFICIENTS];
   for(unsigned d=0;d<dst;d++)for(unsigned s=0;s<src;s++){
    float x;if(guest_float(c,a+((uint64_t)d*src+s)*4,&x))return c->error;
    if(!isfinite(x)||fabsf(x)>XAUDIO2_MAX_VOLUME_LEVEL)return done(c,XAUDIO_E_INVALIDARG,ret);
    matrix[s*dst+d]=x;
   }
   if(set_operation64(c,p,v,16,op,(uint32_t)ri,matrix,src*dst*4))return c->error;memcpy(v->requested_matrix[ri],matrix,src*dst*4);
  }else for(unsigned d=0;d<dst;d++)for(unsigned s=0;s<src;s++){
   uint32_t bits;memcpy(&bits,&v->requested_matrix[ri][s*dst+d],4);se_store(c,a+((uint64_t)d*src+s)*4,bits,4);
  }
  return done(c,0,ret);
 }
 if(slot==18){
  if(voice_has_inbound64(p,v))return done(c,0,ret); /* void refusal, graph unchanged */
  if(destroy_voice_locked64(c,p,v))return c->error;
  return done(c,0,ret);
 }
 if(slot==19||slot==20){uint32_t flags=(uint32_t)se_winarg(c,1),op=(uint32_t)se_winarg(c,2);if(c->error)return c->error;
  if((slot==19&&flags)||(slot==20&&flags&&flags!=0x20))return stop(c);
  if(v->kind!=1||(slot==19&&!route_matrices_ready(p,(unsigned)(v-p->voices),0)))return done(c,XAUDIO2_E_INVALID_CALL,ret);
  if(set_operation64(c,p,v,slot,op,0,&flags,4))return c->error;return done(c,0,ret);}
 /* PCM snapshots and continuous xWMA packet streams share the queue. */
 if(slot==21)return submit_buffer64(c,p,v,ret);
 if(slot==22){
  if(v->kind!=1)return done(c,XAUDIO_E_INVALIDARG,ret);
  uint32_t retain=(v->queued&&(v->flags&1)&&v->buffers[v->head].started)?1u:0u;
  if(v->queued-retain>XAUDIO_MAX_BUFFERS-v->flush_count)return stop(c);
  for(uint32_t j=retain;j<v->queued;j++){SeXAudioBuffer*b=&v->buffers[(v->head+j)%XAUDIO_MAX_BUFFERS];v->flush_contexts[v->flush_count++]=b->context;free_native(p,v,b);}
  v->queued=retain;v->tail=(v->head+retain)%XAUDIO_MAX_BUFFERS;if(!retain)v->phase=0;if(!(v->flags&1))v->reset_samples=1;
  /* Keep the active buffer's compressed decoder lookahead alive even when
   * its supplying future output buffers were flushed. New submissions start
   * a fresh stream; they cannot inherit discarded chunks' sample positions. */
  if(v->wma_stream)se_xwma_stream_seal64(v->wma_stream);
  release_wma_owner64(p,v);
  return done(c,0,ret);
 }
 if(slot==23){if(v->kind!=1)return done(c,XAUDIO_E_INVALIDARG,ret);
  if(v->wma_stream){se_xwma_stream_seal64(v->wma_stream);release_wma_owner64(p,v);}
  if(v->queued)v->buffers[(v->tail+XAUDIO_MAX_BUFFERS-1)%XAUDIO_MAX_BUFFERS].flags|=0x40;return done(c,0,ret);}
 if(slot==24){uint32_t op=(uint32_t)se_winarg(c,1);if(c->error)return c->error;if(v->kind!=1)return done(c,XAUDIO_E_INVALIDARG,ret);if(set_operation64(c,p,v,24,op,0,NULL,0))return c->error;return done(c,0,ret);}
 if(slot==25){uint64_t out=se_winarg(c,1);if(c->error)return c->error;if(v->kind!=1)return stop(c);if(!out||!se_ptr(c,out,20,1))return c->error?c->error:done(c,XAUDIO_E_INVALIDARG,ret);se_store(c,out,v->queued?v->buffers[v->head].context:0,8);se_store(c,out+8,v->queued,4);se_store(c,out+12,v->samples_played,8);return done(c,0,ret);}
 if(slot==26){uint32_t op=(uint32_t)se_winarg(c,2);float x;memcpy(&x,c->xmm[1],4);if(c->error)return c->error;if(v->kind!=1)return done(c,XAUDIO_E_INVALIDARG,ret);if(v->creation_flags&2)return stop(c);if(isnan(x))return stop(c);if(x<1.0f/1024.0f)x=1.0f/1024.0f;if(x>v->max_ratio)x=v->max_ratio;if(set_operation64(c,p,v,26,op,0,&x,4))return c->error;return done(c,0,ret);}
 if(slot==27){uint64_t out=se_winarg(c,1);if(!out||!se_ptr(c,out,4,1))return c->error?c->error:stop(c);uint32_t b;memcpy(&b,&v->ratio,4);se_store(c,out,b,4);return done(c,0,ret);}
 if(slot==28){if(v->effect_count)return stop(c);uint32_t rate=(uint32_t)se_winarg(c,1);if(c->error)return c->error;if(v->kind!=1||v->flags&1||v->queued||rate<XAUDIO2_MIN_SAMPLE_RATE||rate>XAUDIO2_MAX_SAMPLE_RATE)return done(c,XAUDIO_E_INVALIDARG,ret);if(v->creation_flags&4)for(unsigned q=0;q<v->send_count;q++)if(p->voices[v->send_index[q]].rate!=rate)return stop(c);v->rate=rate;return done(c,0,ret);}
 fprintf(stderr,"xaudio27_explicit_stop interface=IXAudio2Voice slot=%u target=0x%llx\n",slot,(unsigned long long)target);
 return stop(c);
}
/* Sample fetch: native mixer mode reads host copies made on a guest turn;
 * synchronous mode reads guest memory lazily as frames are consumed. */
static int sample_at(SeCpu*c,SeXAudioVoice*v,SeXAudioBuffer*b,uint32_t frame,uint32_t channel,float*out){
 uint64_t off=(uint64_t)frame*v->block_align+(uint64_t)channel*(v->bits/8);
 if(b->native){
  if(v->format==3){uint32_t q;memcpy(&q,b->native+off,4);memcpy(out,&q,4);return SE_OK;}
  if(v->bits==16){int16_t q;memcpy(&q,b->native+off,2);*out=(float)q/32768.0f;}
  else{uint8_t q=b->native[off];*out=((float)q-128.0f)/128.0f;}
  return SE_OK;}
 if(!c)return SE_TARGET;
 uint64_t a=b->data+off;
 if(v->format==3){uint32_t q=(uint32_t)se_load(c,a,4);memcpy(out,&q,4);return c->error;}
 if(v->bits==16){int16_t q=(int16_t)se_load(c,a,2);if(c->error)return c->error;*out=(float)q/32768.0f;}
 else{uint8_t q=(uint8_t)se_load(c,a,1);if(c->error)return c->error;*out=((float)q-128.0f)/128.0f;}
 return c->error;}
/* In synchronous mode guest callbacks run inline exactly as before; in native
 * mixer mode the event is queued and delivered by the embedder's guest turn.
 * Native-mode callers hold audio_lock; synchronous callers hold nothing. */
static int push_event(SeCpu*c,SeXAudio27*p,unsigned voice,SeXAudioVoice*v,unsigned which,uint64_t value){
 /* Match synchronous callback_call64: no registered method means no event.
  * Empty notifications otherwise fill the deferred queue and stall PCM. */
 if(which>=7)return c?stop(c):SE_TARGET;
 if(!v->callbacks[which])return SE_OK;
 if(c){SeXAudioCallbackScope64 scope;callback_begin64(p,&scope);se_ntdiag_audio_out64();if(p->native_mix)pthread_mutex_unlock(&p->audio_lock);
  int held=seam_turn_in64(p,&c);
  int rc=held<0?stop(c):voice_callback(c,v,which,value);
  seam_turn_out64(p,held);
  if(p->native_mix)pthread_mutex_lock(&p->audio_lock);se_ntdiag_audio_in64();callback_end64(p,&scope);return rc;}
 if(p->event_count>=XAUDIO_EVENT_CAP)return SE_TARGET;
 p->events[(p->event_head+p->event_count)%XAUDIO_EVENT_STORAGE]=(SeXAudioEvent){voice,which,value,0,0,0};
 p->event_count++;return SE_OK;}
static int push_engine_callbacks(SeCpu*c,SeXAudio27*p,unsigned method,uint32_t error){
 if(method>2)return SE_TARGET;
 if(c){
  for(uint32_t i=0;i<p->engine_callback_count;i++){
   SeXAudioEngineCallback cb=p->engine_callbacks[i];SeXAudioCallbackScope64 scope;callback_begin64(p,&scope);se_ntdiag_audio_out64();
   if(p->native_mix)pthread_mutex_unlock(&p->audio_lock);
   int held=seam_turn_in64(p,&c);
   int rc=held<0?stop(c):callback_call64(c,cb.object,cb.methods[method],error);
   seam_turn_out64(p,held);
   if(p->native_mix)pthread_mutex_lock(&p->audio_lock);se_ntdiag_audio_in64();callback_end64(p,&scope);
   if(rc)return rc;
  }return SE_OK;
 }
 uint32_t limit=method==2?XAUDIO_EVENT_STORAGE:XAUDIO_EVENT_CAP;
 if(p->event_count>limit||p->engine_callback_count>limit-p->event_count)return SE_TARGET;
 for(uint32_t i=0;i<p->engine_callback_count;i++){
  SeXAudioEngineCallback*cb=&p->engine_callbacks[i];
  p->events[(p->event_head+p->event_count++)%XAUDIO_EVENT_STORAGE]=(SeXAudioEvent){UINT32_MAX,0x80u+method,cb->methods[method],cb->object,cb->registration,error};
 }return SE_OK;
}
/* The normal ring reserves one extra slot per registered engine callback so
 * even a full processing-pass queue cannot swallow the fatal notification. */
static void critical_error_locked64(SeCpu*c,SeXAudio27*p,uint32_t error){
 if(p->critical_error)return;
 p->critical_error=error;p->engine_started=0;p->mixer_run=0;
 if(push_engine_callbacks(c,p,2,error))p->mix_errors++;
}
/* Upper bound on events one pass can emit, so a pass never overflows the ring. */
static uint32_t pass_event_budget(SeXAudio27*p){
 uint32_t need=8+2*p->engine_callback_count;
 for(unsigned i=0;i<p->voice_count;i++){SeXAudioVoice*v=&p->voices[i];if(!v->alive||v->kind!=1||!v->callback_object)continue;
  need+=v->flush_count;
  if(!(v->flags&1))continue;need+=2+2*v->queued;
  for(unsigned q=0;q<v->queued;q++)need+=v->buffers[(v->head+q)%XAUDIO_MAX_BUFFERS].loops_left;}
 return need;}
static int process_voice_effects64(SeCpu*c,SeXAudio27*p,SeXAudioVoice*v,float*frame){
 if(v->guest_effect.xapo){se_ntdiag_audio_out64();int held=seam_turn_in64(p,&c);
  int rc=held<0?(c?(c->error=SE_TARGET):SE_TARGET):guest_effect_process64(c,p,v,frame);
  seam_turn_out64(p,held);se_ntdiag_audio_in64();return rc;}
 for(unsigned i=0;i<v->effect_count;i++){
  SeXAudioEffect*x=&p->xapos[v->effect_index[i]];
  if(x->kind==1){if(p->reverb_bypass)continue;float output[SE_XAPO_REVERB_MAX_CHANNELS]={0};se_xapo_reverb_process_frame64(&x->reverb,frame,output,v->effect_enabled[i]!=0);if(x->reverb.original_error)return c?(c->error=SE_TARGET):SE_TARGET;memcpy(frame,output,(size_t)v->channels*sizeof(float));}
  else if(x->kind==2&&v->effect_enabled[i])xapo_meter_record64(x,frame);
 }return SE_OK;
}
static void filter_frame64(SeXAudioFilter*f,float*frame,uint32_t channels);
/* A submix/master block below has no source callbacks, guest PCM or guest
 * effects. Keep every original one-frame DSP call and its ordering, but lend
 * the turn once across this native-only interval. Lending once per sample
 * makes a 480-frame pass queue behind every guest worker 480 times. The
 * audio mutex and activity depth still exclude graph/lifetime mutation.
 * Source voices and explicit guest XAPO Process calls retain their existing
 * callback/turn boundaries. Never access c until the same turn resumes. */
static int native_effects_block64(SeCpu*c,SeXAudio27*p,SeXAudioVoice*v,
 float*block,uint32_t frames,uint32_t stride,int filtering){
 if(v->guest_effect.xapo)return c?(c->error=SE_TARGET):SE_TARGET;
 SeXAudioNativeTurn64*t=&se_xaudio_native_turn64;int original=0,need_effects=0;
 for(unsigned i=0;i<v->effect_count;i++){
  SeXAudioEffect*x=&p->xapos[v->effect_index[i]];
  if(x->kind==1){if(!p->reverb_bypass){need_effects=1;if(x->reverb.original)original=1;}}
  else need_effects=1;
 }
 if(!filtering&&!need_effects)return SE_OK;
 /* 'a': the pass holds no turn, so there is nothing to lend for the isolated
  * original DSP; audio_lock alone provides the same exclusion the turn-bound
  * suspension dance provided (the mixer holds it across the whole pass). */
 int suspended=original&&t->cpu&&t->hooks.suspend&&!(p->pass_turnfree&&se_xaudio_mixer_thread64);
 if(suspended){
  if(t->native_block)return c?(c->error=SE_TARGET):SE_TARGET;
  if(t->busy)atomic_fetch_add_explicit(t->busy,1,memory_order_acq_rel);
  if(t->hooks.suspend(t->hooks.context,t->cpu)){
   if(t->busy)atomic_fetch_sub_explicit(t->busy,1,memory_order_release);
   return c?(c->error=SE_TARGET):SE_TARGET;
  }
  t->native_block=1;
 }
 int rc=SE_OK;
 for(uint32_t f=0;f<frames;f++){
  float*sample=block+(size_t)f*stride;
  if(filtering)filter_frame64(&v->filter,sample,v->channels);
  if(need_effects&&(rc=process_voice_effects64(NULL,p,v,sample)))break;
 }
 if(suspended){
  t->native_block=0;
  int resume_bad=t->hooks.resume(t->hooks.context,t->cpu);
  if(t->busy)atomic_fetch_sub_explicit(t->busy,1,memory_order_release);
  if(resume_bad)rc=SE_TARGET;
 }
 se_ntdiag_audio_in64(); /* turn was lent across the original DSP: native mixing continues */
 return rc&&c?(c->error=rc):rc;
}
/* Retail 2.7 state-variable filter, independently replayed at original
 * 0x180044940/0x180044bd0/0x18004483c. Scoped FP_CONTRACT OFF preserves
 * exact x86 MULSS then ADDSS rounding on ARM without volatile stack spills.
 * LowPass F=0 and HighPass F=1 follow the original APO's zero/reset path. */
#pragma STDC FP_CONTRACT OFF
static void filter_frame64(SeXAudioFilter*f,float*frame,uint32_t channels){
 SeXAudioFilterParameters*p=&f->parameters;
 const uint32_t type=p->type;
 const float freq=p->frequency,ooq=p->one_over_q;
 if(__builtin_expect((type==0&&freq==0)||(type==2&&freq==1),0)){
  memset(f->low,0,(size_t)channels*4);memset(f->band,0,(size_t)channels*4);memset(frame,0,(size_t)channels*4);return;
 }
 for(uint32_t ch=0;ch<channels;ch++){
  const float b0=f->band[ch],l0=f->low[ch];
  const float damp=ooq*b0;
  const float high=(frame[ch]-l0)-damp;
  const float move=freq*high;
  const float band=move+b0;
  const float lift=freq*band;
  const float low=lift+l0;
  f->low[ch]=low;f->band[ch]=band;
  frame[ch]=type==0?low:type==1?band:type==2?high:low+high;
 }
}
static inline void send_frame64(SeXAudio27*p,SeXAudioVoice*v,const float*src,float*bus,uint32_t frames,uint32_t frame,uint32_t bus_channels){
 const unsigned sc_cnt=v->channels;
 const float vol=v->volume;
 const float*const chv=v->channel_volume;
 for(unsigned si=0;si<v->send_count;si++){
  SeXAudioVoice*const d=&p->voices[v->send_index[si]];
  const float*input=src;float filtered[XAUDIO2_MAX_AUDIO_CHANNELS];
  if(__builtin_expect((v->send_flags[si]&0x80)!=0,0)){memcpy(filtered,src,(size_t)sc_cnt*4);filter_frame64(&v->send_filter[si],filtered,sc_cnt);input=filtered;}
  float*const dst=bus+((size_t)v->send_index[si]*frames+frame)*bus_channels;
  const unsigned dc_cnt=d->channels;
  const float*const mat=v->send_matrix[si];
  if(__builtin_expect(sc_cnt==1u&&dc_cnt==2u,1)){
   const float s0=input[0]*chv[0];
   dst[0]+=(s0*mat[0])*vol;
   dst[1]+=(s0*mat[1])*vol;
  }else if(__builtin_expect(sc_cnt==2u&&dc_cnt==2u,1)){
   const float s0=input[0]*chv[0],s1=input[1]*chv[1];
   dst[0]+=(s0*mat[0]+s1*mat[2])*vol;
   dst[1]+=(s0*mat[1]+s1*mat[3])*vol;
  }else{
   for(unsigned dc=0;dc<dc_cnt;dc++){float value=0;for(unsigned sc=0;sc<sc_cnt;sc++)value+=input[sc]*chv[sc]*mat[sc*dc_cnt+dc];dst[dc]+=value*vol;}
  }
 }
}
static void send_block64(SeXAudio27*p,SeXAudioVoice*v,const float*block,float*bus,uint32_t frames,uint32_t bus_channels){
 const unsigned sc_cnt=v->channels;
 const float vol=v->volume;
 const float*const chv=v->channel_volume;
 for(unsigned si=0;si<v->send_count;si++){
  SeXAudioVoice*const d=&p->voices[v->send_index[si]];
  const unsigned dc_cnt=d->channels;
  const float*const mat=v->send_matrix[si];
  float*const dst_base=bus+(size_t)v->send_index[si]*frames*bus_channels;
  if(__builtin_expect((v->send_flags[si]&0x80)!=0,0)){
   for(uint32_t f=0;f<frames;f++){
    float filtered[XAUDIO2_MAX_AUDIO_CHANNELS];
    memcpy(filtered,block+(size_t)f*bus_channels,(size_t)sc_cnt*4);
    filter_frame64(&v->send_filter[si],filtered,sc_cnt);
    float*const dst=dst_base+(size_t)f*bus_channels;
    for(unsigned dc=0;dc<dc_cnt;dc++){float value=0;for(unsigned sc=0;sc<sc_cnt;sc++)value+=filtered[sc]*chv[sc]*mat[sc*dc_cnt+dc];dst[dc]+=value*vol;}
   }
  }else if(__builtin_expect(sc_cnt==2u&&dc_cnt==2u,1)){
   const float c0=chv[0],c1=chv[1],m00=mat[0],m01=mat[1],m10=mat[2],m11=mat[3];
   for(uint32_t f=0;f<frames;f++){
    const float*const in=block+(size_t)f*bus_channels;
    float*const dst=dst_base+(size_t)f*bus_channels;
    const float s0=in[0]*c0,s1=in[1]*c1;
    dst[0]+=(s0*m00+s1*m10)*vol;
    dst[1]+=(s0*m01+s1*m11)*vol;
   }
  }else if(__builtin_expect(sc_cnt==1u&&dc_cnt==2u,1)){
   const float c0=chv[0],m00=mat[0],m01=mat[1];
   for(uint32_t f=0;f<frames;f++){
    const float*const in=block+(size_t)f*bus_channels;
    float*const dst=dst_base+(size_t)f*bus_channels;
    const float s0=in[0]*c0;
    dst[0]+=(s0*m00)*vol;
    dst[1]+=(s0*m01)*vol;
   }
  }else{
   for(uint32_t f=0;f<frames;f++){
    const float*const in=block+(size_t)f*bus_channels;
    float*const dst=dst_base+(size_t)f*bus_channels;
    for(unsigned dc=0;dc<dc_cnt;dc++){float value=0;for(unsigned sc=0;sc<sc_cnt;sc++)value+=in[sc]*chv[sc]*mat[sc*dc_cnt+dc];dst[dc]+=value*vol;}
   }
  }
 }
}
/* Documented source shortfall, not mastering output bytes. xWMA packet
 * boundaries cannot express this request and always report zero. Count the
 * currently playable source frames (including loop repeats) against this
 * pass's rate/pitch demand, rounding only the missing source frames upward.
 * This follows this provider's linear SRC; no undocumented retail-resampler
 * filter lookahead is claimed. The bounded queue cannot overflow double's
 * exact integer range (64 buffers of DWORD frame/255 loop counts). */
static uint32_t source_bytes_required64(const SeXAudioVoice*v,const SeXAudioVoice*m,uint32_t frames){
 if(v->wma||v->format==0x161||v->format==0x162)return 0;
 double need=(double)frames*(double)v->ratio*(double)v->rate/(double)m->rate;
 for(uint32_t q=0;q<v->queued&&need>0;q++){
  const SeXAudioBuffer*b=&v->buffers[(v->head+q)%XAUDIO_MAX_BUFFERS];
  double position=q?(double)b->cursor:(double)v->phase;
  if(position<b->end)need-=(double)b->end-position;
  if(b->loops_left&&b->loop_end>b->loop_begin){
   if(b->loops_left==255)return 0;
   need-=(double)(b->loop_end-b->loop_begin)*(double)b->loops_left;
  }
 }
 if(need<=0)return 0;
 double bytes=ceil(need)*(double)v->block_align;
 return bytes>=UINT32_MAX?UINT32_MAX:(uint32_t)bytes;
}
/* Retire before notifying: GetState from OnBufferEnd must not expose the
 * completed buffer as queued. A handler can safely Stop/Flush/Submit without
 * the render loop dereferencing the retired snapshot afterwards. */
static int source_finish_buffer64(SeCpu*c,SeXAudio27*p,unsigned slot,SeXAudioVoice*v){
 SeXAudioBuffer*b=&v->buffers[v->head];uint64_t context=b->context;
 int stream=(b->flags&0x40)!=0;
 if(stream&&b->wma_stream&&!p->null_mixer){int rc=se_xwma_stream_finish64(v->wma,b->wma_stream);if(rc){fprintf(stderr,"xaudio27_wma_processing_stop reason=final_dpds_decode_mismatch decoder_status=%d voice=%u\n",rc,slot);return c?stop(c):SE_TARGET;}}
 free_native(p,v,b);
 v->head=(v->head+1)%XAUDIO_MAX_BUFFERS;v->queued--;v->phase=0;
 if(push_event(c,p,slot,v,4,context))return SE_TARGET;
 if(stream){v->samples_played=0;v->sample_frac=0;if(push_event(c,p,slot,v,2,0))return SE_TARGET;}
 if(v->queued)v->phase=(double)v->buffers[v->head].cursor;
 return SE_OK;
}
/* audiodiet: SE64_AUDIO_NULL_MIXER=1 fast pass for headless world-hosts.
 * Skips bus allocation, PCM resampling/mixing, xWMA decoding, filters, sends,
 * submixes, mastering mix, and reverb XAPO DSP/lends, while advancing every
 * active source voice cursor with the exact same recurrence and firing every
 * IXAudio2VoiceCallback notification on exact buffer/loop/stream boundaries. */
static int mix_pass_null64(SeCpu*c,SeXAudio27*p,SeXAudioVoice*m,uint32_t frames){
 uint32_t snapshot_count=p->voice_count;
 for(unsigned vi=0;vi<snapshot_count;vi++){
  SeXAudioVoice*v=&p->voices[vi];
  if(!v->alive||v->kind!=1)continue;
  if(v->flush_count){
   for(unsigned j=0;j<v->flush_count;j++){
    int rc=push_event(c,p,vi,v,4,v->flush_contexts[j]);
    if(rc)return rc;
   }
   v->flush_count=0;
  }
  if(!(v->flags&1))continue;
  if(push_event(c,p,vi,v,0,source_bytes_required64(v,m,frames)))return SE_TARGET;
  for(uint32_t f=0;f<frames&&v->queued&&(v->flags&1);f++){
   SeXAudioBuffer*b=&v->buffers[v->head];
   uint32_t pos=(uint32_t)v->phase;
   if(!b->started){
    b->started=1;
    if(push_event(c,p,vi,v,3,b->context))return SE_TARGET;
    if(!(v->flags&1)||!v->queued)break;
    b=&v->buffers[v->head];pos=(uint32_t)v->phase;
   }
   if(b->loops_left&&b->loop_end>b->loop_begin&&pos>=b->loop_end){
    uint64_t context=b->context;
    if(b->loops_left!=255)b->loops_left--;
    v->phase=(double)b->loop_begin+(v->phase-(double)b->loop_end);
    if(push_event(c,p,vi,v,5,context))return SE_TARGET;
    if(!(v->flags&1)||!v->queued)break;
    b=&v->buffers[v->head];pos=(uint32_t)v->phase;
   }
   if(pos>=b->end){
    if(source_finish_buffer64(c,p,vi,v))return SE_TARGET;
    if(!v->queued||!(v->flags&1))break;
    b=&v->buffers[v->head];v->phase=(double)b->cursor;
    if(!b->started){
     b->started=1;
     if(push_event(c,p,vi,v,3,b->context))return SE_TARGET;
     if(!(v->flags&1)||!v->queued)break;
     b=&v->buffers[v->head];
    }
   }
   float advance=v->ratio*(float)v->rate/(float)m->rate;
   v->phase+=advance;
   double played=v->sample_frac+advance;
   uint64_t whole=(uint64_t)played;
   v->samples_played+=whole;
   v->sample_frac=played-(double)whole;
   if(!b->loops_left&&v->phase>=(double)b->end){
    if(source_finish_buffer64(c,p,vi,v))return SE_TARGET;
   }
  }
  if(push_event(c,p,vi,v,1,0))return SE_TARGET;
 }
 return SE_OK;
}
/* One processing pass over the voice graph (source -> submix -> mastering).
 * c is NULL in native mixer mode; all state touched here lives in *p. */
static int mix_pass(SeCpu*c,SeXAudio27*p,float*out,uint32_t frames,int*advanced){
 *advanced=1;
 /* Transient: the embedder destroyed the mastering voice on its own lock-held
  * turn and the glue stops this thread right after; until stop joins it, the
  * pass must skip (not dereference voices[-1]) - same signal as a tight event
  * ring. Normal runs never reach this: callers guard master_index at start. */
 if(p->master_index<0){*advanced=0;return SE_OK;}
 SeXAudioVoice*m=&p->voices[p->master_index];
 uint32_t output_channels=p->native_mix&&p->mix_channels?p->mix_channels:2;
 memset(out,0,(size_t)frames*output_channels*sizeof(float));
 if(p->critical_error||!p->engine_started)return SE_OK;
 if(p->native_mix&&!c&&XAUDIO_EVENT_CAP-p->event_count<pass_event_budget(p)){*advanced=0;return SE_OK;}
 for(unsigned xi=0;xi<p->xapo_generation;xi++){SeXAudioEffect*x=&p->xapos[xi];if(x->alive&&x->kind==2&&x->locked){memset(x->meter_peak,0,sizeof(x->meter_peak));memset(x->meter_sumsq,0,sizeof(x->meter_sumsq));x->meter_samples=0;}}
 if(push_engine_callbacks(c,p,0,0))return c?c->error:SE_TARGET;
 se_ntdiag_audio_in64(); /* R21 audiotf1: pure-native mixing span starts (PassStart callbacks done) */
 if(p->null_mixer){
  int nrc=mix_pass_null64(c,p,m,frames);
  if(nrc)return c&&c->error?c->error:nrc;
  if(push_engine_callbacks(c,p,1,0))return c?c->error:SE_TARGET;
  return SE_OK;
 }
 unsigned bus_channels=1;for(unsigned i=0;i<p->voice_count;i++)if(p->voices[i].alive&&p->voices[i].channels>bus_channels)bus_channels=p->voices[i].channels;
 size_t bus_samples=(size_t)p->voice_count*frames*bus_channels;
 if(bus_samples>p->mix_bus_cap){float*nb=realloc(p->mix_bus,bus_samples*sizeof(float));if(!nb)return SE_TARGET;p->mix_bus=nb;p->mix_bus_cap=bus_samples;}
 float*bus=p->mix_bus;
 if(bus_samples)memset(bus,0,bus_samples*sizeof(float));
 unsigned order[XAUDIO_MAX_VOICES],order_count=0;
 for(unsigned i=0;i<p->voice_count;i++)if(p->voices[i].alive&&p->voices[i].kind==1)order[order_count++]=i;
 unsigned source_count=order_count;
 for(unsigned i=0;i<p->voice_count;i++)if(p->voices[i].alive&&p->voices[i].kind==3){
  unsigned at=order_count++;while(at>source_count&&p->voices[order[at-1]].processing_stage>p->voices[i].processing_stage){order[at]=order[at-1];at--;}order[at]=i;
 }
 for(unsigned oi=0;oi<order_count;oi++){unsigned vi=order[oi];SeXAudioVoice*v=&p->voices[vi];
  if(v->kind==1){unsigned vi_slot=vi;
   if(v->flush_count){for(unsigned j=0;j<v->flush_count;j++){int rc=push_event(c,p,vi_slot,v,4,v->flush_contexts[j]);if(rc)return rc;}v->flush_count=0;}
   if(!(v->flags&1)){
    if(v->flags&2)for(uint32_t f=0;f<frames;f++){
     float src[XAUDIO2_MAX_AUDIO_CHANNELS]={0};
     if(v->creation_flags&8)filter_frame64(&v->filter,src,v->channels);
     if(v->effect_count&&process_voice_effects64(c,p,v,src))return c?c->error:SE_TARGET;
     send_frame64(p,v,src,bus,frames,f,bus_channels);
    }
    continue;
   }
   if(push_event(c,p,vi_slot,v,0,source_bytes_required64(v,m,frames)))return SE_TARGET;
   float advance=v->ratio*(float)v->rate/(float)m->rate;
   for(uint32_t f=0;f<frames&&v->queued&&(v->flags&1);f++){SeXAudioBuffer*b=&v->buffers[v->head];
    uint32_t pos=(uint32_t)v->phase;
    if(__builtin_expect(!b->started,0)){b->started=1;if(push_event(c,p,vi_slot,v,3,b->context))return SE_TARGET;if(!(v->flags&1)||!v->queued)break;b=&v->buffers[v->head];pos=(uint32_t)v->phase;advance=v->ratio*(float)v->rate/(float)m->rate;}
    if(__builtin_expect(b->loops_left&&b->loop_end>b->loop_begin&&pos>=b->loop_end,0)){uint64_t context=b->context;if(b->loops_left!=255)b->loops_left--;v->phase=(double)b->loop_begin+(v->phase-(double)b->loop_end);if(push_event(c,p,vi_slot,v,5,context))return SE_TARGET;if(!(v->flags&1)||!v->queued)break;b=&v->buffers[v->head];pos=(uint32_t)v->phase;advance=v->ratio*(float)v->rate/(float)m->rate;}
    if(__builtin_expect(pos>=b->end,0)){/* finish: OnBufferEnd, retire slot, then OnStreamEnd */
     if(source_finish_buffer64(c,p,vi_slot,v))return SE_TARGET;
     if(!v->queued||!(v->flags&1))break;b=&v->buffers[v->head];
     v->phase=(double)b->cursor;if(!b->started){b->started=1;if(push_event(c,p,vi_slot,v,3,b->context))return SE_TARGET;if(!(v->flags&1)||!v->queued)break;b=&v->buffers[v->head];}
     pos=(uint32_t)v->phase;advance=v->ratio*(float)v->rate/(float)m->rate;}
    float src[XAUDIO2_MAX_AUDIO_CHANNELS]={0};uint32_t next=pos+1;
#ifdef XWMA_MIX_DEBUG
    if(v->wma&&pos>=10238&&pos<=10250)fprintf(stderr,"MIXDBG pos=%u next=%u phase=%.9g frac=%.9g ch=%u\n",pos,next,v->phase,v->phase-floor(v->phase),v->channels);
#endif
    if(b->loops_left&&b->loop_end>b->loop_begin&&next>=b->loop_end)next=b->loop_begin;else if(next>=b->end)next=pos;
    float frac=(float)(v->phase-(double)pos);
    /* The decoder admits at most8 channels (production WMA2 at most2). */
    int16_t wa[8]={0},wz[8]={0};
    if(v->wma){int ready=0;int rc=se_xwma_stream_read64(v->wma,b->wma_stream,b->wma_begin+(uint64_t)pos*v->block_align,(uint8_t*)wa,v->block_align,&ready);
     if(rc){fprintf(stderr,"xaudio27_wma_processing_stop reason=incremental_decode decoder_status=%d voice=%u position=%u\n",rc,vi_slot,pos);return c?stop(c):SE_TARGET;}if(!ready)break;
     memcpy(wz,wa,v->block_align);
     if(frac!=0){rc=se_xwma_stream_read64(v->wma,b->wma_stream,b->wma_begin+(uint64_t)next*v->block_align,(uint8_t*)wz,v->block_align,&ready);if(rc)return c?stop(c):SE_TARGET;if(!ready)break;}
     for(unsigned ch=0;ch<v->channels;ch++){float a=(float)wa[ch]/32768.0f,z=(float)wz[ch]/32768.0f;src[ch]=a+(z-a)*frac;}
    }else if(__builtin_expect(b->native!=NULL&&v->format!=3&&v->bits==16,1)){
     const uint8_t*pa=b->native+(uint64_t)pos*v->block_align;
     const uint8_t*pz=b->native+(uint64_t)next*v->block_align;
     for(unsigned ch=0;ch<v->channels;ch++){int16_t qa,qz;memcpy(&qa,pa+ch*2,2);memcpy(&qz,pz+ch*2,2);float a=(float)qa/32768.0f,z=(float)qz/32768.0f;src[ch]=a+(z-a)*frac;}
    }else{
     for(unsigned ch=0;ch<v->channels;ch++){float a=0,z=0;
      if(sample_at(c,v,b,pos,ch,&a))return c?c->error:SE_TARGET;
      z=a;if(sample_at(c,v,b,next,ch,&z))return c?c->error:SE_TARGET;
      src[ch]=a+(z-a)*frac;}
    }
    if(v->creation_flags&8)filter_frame64(&v->filter,src,v->channels);
    if(v->effect_count&&process_voice_effects64(c,p,v,src))return c?c->error:SE_TARGET;
    send_frame64(p,v,src,bus,frames,f,bus_channels);
    v->phase+=advance;double played=v->sample_frac+advance;uint64_t whole=(uint64_t)played;v->samples_played+=whole;v->sample_frac=played-(double)whole;
    /* Completion belongs to this pass, including an exact quantum boundary.
     * Keep loop-end handling at the next source position while loops remain. */
    if(__builtin_expect(!b->loops_left&&v->phase>=(double)b->end,0)){
     if(source_finish_buffer64(c,p,vi_slot,v))return SE_TARGET;
     advance=v->ratio*(float)v->rate/(float)m->rate;
    }
   }
   if(push_event(c,p,vi_slot,v,1,0))return SE_TARGET;
  }else if(v->kind==3){
   float*block=bus+(size_t)vi*frames*bus_channels;
   if(v->guest_effect.xapo){
    if(v->creation_flags&8)for(uint32_t f=0;f<frames;f++)filter_frame64(&v->filter,block+(size_t)f*bus_channels,v->channels);
    se_ntdiag_audio_out64();int gb_held=seam_turn_in64(p,&c);
    int gb_rc=gb_held<0?(c?(c->error=SE_TARGET):SE_TARGET):guest_effect_block64(c,p,v,block,frames,bus_channels);
    seam_turn_out64(p,gb_held);se_ntdiag_audio_in64();
    if(gb_rc)return c?c->error:SE_TARGET;
    send_block64(p,v,block,bus,frames,bus_channels);
   }else{
    if(native_effects_block64(c,p,v,block,frames,bus_channels,(v->creation_flags&8)!=0))return c?c->error:SE_TARGET;
    send_block64(p,v,block,bus,frames,bus_channels);
   }
  }
 }
 float*master=bus+((size_t)p->master_index*frames)*bus_channels;
 if(m->guest_effect.xapo){se_ntdiag_audio_out64();int mb_held=seam_turn_in64(p,&c);
  int mb_rc=mb_held<0?(c?(c->error=SE_TARGET):SE_TARGET):guest_effect_block64(c,p,m,master,frames,bus_channels);
  seam_turn_out64(p,mb_held);se_ntdiag_audio_in64();
  if(mb_rc)return c?c->error:SE_TARGET;}
 if(!m->guest_effect.xapo&&native_effects_block64(c,p,m,master,frames,bus_channels,0))return c?c->error:SE_TARGET;
 if(p->native_mix&&p->callback_output){
  /* Preserve final mastering bus, including LFE and out-of-range headroom.
   * AAudio converts to the opened endpoint and saturates exactly once. */
  for(uint32_t f=0;f<frames;f++){float*sample=master+(size_t)f*bus_channels;for(unsigned ch=0;ch<output_channels;ch++)out[(size_t)f*output_channels+ch]=sample[ch]*m->volume*m->channel_volume[ch];}
 }else{
  float output_matrix[XAUDIO2_MAX_AUDIO_CHANNELS*2]={0};default_matrix(output_matrix,m->channels,2);
  for(uint32_t f=0;f<frames;f++){float*sample=master+(size_t)f*bus_channels;for(unsigned d=0;d<2;d++){float value=0;for(unsigned ch=0;ch<m->channels;ch++)value+=sample[ch]*m->volume*m->channel_volume[ch]*output_matrix[ch*2+d];out[f*2+d]=value;}}
  for(uint32_t i=0;i<frames*2;i++){if(out[i]>1)out[i]=1;if(out[i]<-1)out[i]=-1;}
 }
 if(push_engine_callbacks(c,p,1,0))return c?c->error:SE_TARGET;
 return SE_OK;}
/* round21:se64-glm-revfix Sink parameters snapshotted under audio_lock so the
 * mixer thread can deliver a finished pass WITHOUT holding the lock: the SDL
 * queue push and the capture/null-sink fwrite may block, and guest-turn API
 * callers (SetVolume & friends) take the same lock. `out` is thread-local and
 * every field the sink needs is in the snapshot; the only shared state the
 * stage still writes back (native_started) is committed by the caller under
 * the lock. */
typedef struct{SeAudioBackend64*backend;SeAudioEngine64 engine;FILE*sink;uint32_t channels,rate;int native_open,start;}SeXAudioSink64;
static SeXAudioSink64 sink_snapshot(SeXAudio27*p){
 SeXAudioVoice*m=&p->voices[p->master_index];
 SeXAudioSink64 k={p->backend,p->engine,p->null_sink,p->mix_channels?p->mix_channels:2,m->rate,p->native_open,p->native_started};
 return k;}
static void sink_commit(SeXAudio27*p,const SeXAudioSink64*k,uint64_t delivered){
 if(k->start)p->native_started=1;
 p->delivered_frames+=delivered;}
/* Deliver a finished pass to the native device (and record it when asked). */
static int output_stage(SeXAudio27*p,SeXAudioSink64*k,const float*out,uint32_t frames,uint64_t*delivered){
 *delivered=0;
 if(k->native_open){
  if(!k->start){if(se_audio_start64(k->backend,k->engine)!=SE_AUDIO_OK)return SE_AUDIO_NATIVE;k->start=1;}
  const float*native=out;float*converted=NULL;uint32_t output_frames=frames;
  if(k->rate!=XAUDIO2_NATIVE_OUTPUT_RATE){
   uint64_t capacity=((uint64_t)frames*XAUDIO2_NATIVE_OUTPUT_RATE+k->rate-1)/k->rate+2;
   if(capacity>UINT32_MAX/k->channels/sizeof(float))return SE_AUDIO_LIMIT;
   converted=malloc((size_t)capacity*k->channels*sizeof(float));if(!converted)return SE_AUDIO_NATIVE;
   double pos=p->output_resample_phase,step=(double)k->rate/(double)XAUDIO2_NATIVE_OUTPUT_RATE;output_frames=0;
   while(pos<(double)frames){uint32_t a=(uint32_t)pos,b=a+1<frames?a+1:a;float frac=(float)(pos-(double)a);
    for(uint32_t ch=0;ch<k->channels;ch++)converted[(size_t)output_frames*k->channels+ch]=out[(size_t)a*k->channels+ch]+(out[(size_t)b*k->channels+ch]-out[(size_t)a*k->channels+ch])*frac;
    output_frames++;pos+=step;
   }
   p->output_resample_phase=pos-(double)frames;native=converted;
  }
  int rc=se_audio_queue64(k->backend,k->engine,native,output_frames);free(converted);
  if(rc==SE_AUDIO_OK)*delivered=output_frames;
  if(rc!=SE_AUDIO_OK&&rc!=SE_AUDIO_LIMIT)return SE_AUDIO_NATIVE;
 }else if(k->sink){if(fwrite(out,sizeof(float),(size_t)frames*2,k->sink)!=(size_t)frames*2||fflush(k->sink))return SE_AUDIO_NATIVE;}
 return SE_AUDIO_OK;}
int se_xaudio27_render_turn64(SeCpu*c,SeXAudio27*p,float*out,uint32_t frames){
 if(c->error)return c->error;
 if(!p||!out||frames==0||frames>4096||p->master_index<0||!p->voices[p->master_index].alive)return c->error=SE_TARGET;
 if(p->native_mix||p->callback_output)return c->error=SE_TARGET; /* the native mixer thread owns the graph */
 int advanced=1;int rc=mix_pass(c,p,out,frames,&advanced);
 if(rc)return c->error=rc;
 if(!advanced)return c->error=SE_TARGET;
 SeXAudioSink64 k=sink_snapshot(p);uint64_t delivered=0;
 rc=output_stage(p,&k,out,frames,&delivered);sink_commit(p,&k,delivered);
 return rc?c->error=SE_TARGET:SE_OK;}
/* Mixer output-buffer allocation. Weak seam: the default is plain malloc;
 * a contract overrides it to inject allocation failure (check_xaudio27_mixfail64.c)
 * without touching global allocators or ASan's interceptor. */
__attribute__((weak)) void*se_xaudio27_mix_buffer_alloc64(size_t bytes){return malloc(bytes);}
static void mixer_fatal_callbacks64(SeXAudio27*p){
 if(!p->guest_mixer.enter||!p->critical_error)return;
 SeCpu*c=NULL;int rc=p->guest_mixer.enter(p->guest_mixer.context,&c);
 if(!rc&&c){if(!c->error)se_xaudio27_pump_callbacks64(c,p);p->guest_mixer.leave(p->guest_mixer.context,c);}
}
/* Clock/wait seams permit a deterministic contract without altering the
 * guest clock, CPU, device callback or global native time. Waits are always
 * outside both audio_lock and the guest execution turn. */
__attribute__((weak)) uint64_t se_xaudio27_mixer_clock64(void){
 struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);
 return (uint64_t)ts.tv_sec*UINT64_C(1000000000)+(uint64_t)ts.tv_nsec;
}
__attribute__((weak)) void se_xaudio27_mixer_wait64(uint64_t ns){
 struct timespec nap={(time_t)(ns/UINT64_C(1000000000)),(long)(ns%UINT64_C(1000000000))};
 nanosleep(&nap,NULL); /* EINTR retries the outer clock/stop/occupancy checks. */
}
/* Opt-in, bounded producer accounting. These are wall-clock/guest-step
 * counters, not native CPU time or an original concurrent oracle. */
typedef struct{uint64_t begin,last,attempts,passes,frames,guest_steps,mix_ns,clock_waits,queue_waits;
 uint64_t begin_cpu,mix_cpu_ns,turn_wait_ns,sink_ns,sink_cpu_ns;long native_tid;int enabled;}SeXAudioPacingDiag64;
static void mixer_pacing_diag64(SeXAudioPacingDiag64*d,uint32_t frames,uint32_t rate,int final){
 if(!d->enabled)return;uint64_t now=se_xaudio27_mixer_clock64();
 if(!final&&d->attempts!=1&&now-d->last<UINT64_C(30000000000))return;
 fprintf(stderr,"xaudio_mixer_pacing64 mono_ns=%llu elapsed_ns=%llu quantum=%u rate=%u attempts=%llu graph_passes=%llu graph_frames=%llu guest_steps=%llu mix_wall_ns=%llu clock_waits=%llu queue_waits=%llu final=%d native_tid=%ld thread_cpu_ns=%llu mix_cpu_ns=%llu turn_wait_ns=%llu sink_wall_ns=%llu sink_cpu_ns=%llu original_reverb_calls=%llu original_reverb_cpu_ns=%llu\n",
  (unsigned long long)now,(unsigned long long)(now-d->begin),frames,rate,(unsigned long long)d->attempts,(unsigned long long)d->passes,(unsigned long long)d->frames,(unsigned long long)d->guest_steps,(unsigned long long)d->mix_ns,(unsigned long long)d->clock_waits,(unsigned long long)d->queue_waits,final,d->native_tid,
  (unsigned long long)(mixer_cpu_clock64()-d->begin_cpu),(unsigned long long)d->mix_cpu_ns,(unsigned long long)d->turn_wait_ns,
  (unsigned long long)d->sink_ns,(unsigned long long)d->sink_cpu_ns,
  (unsigned long long)se_xaudio_native_cost64.calls,(unsigned long long)se_xaudio_native_cost64.cpu_ns);
 d->last=now;
}
/* audiostutter1: opt-in mixer tunables, all default OFF (unset = the exact
 * historical schedule: target 2 quanta, monotonic floor always first, no
 * scheduling change, no periodic line). Read once per mixer thread.
 *  SE64_AUDIO_TARGET_QUANTA=2..16  device occupancy target in mixer quanta
 *  SE64_AUDIO_REFILL=1             while occupancy < target the monotonic
 *      floor is skipped, so headroom lost to a late pass/turn is rebuilt
 *      (bounded by the same occupancy target; never above it)
 *  SE64_AUDIO_PRIO=fifo:1..99|nice:-20..19  mixer thread policy, fail open
 *  SE64_AUDIO_STATS=1  one xaudio_mixer_stats64 line per 10 s */
typedef struct{uint32_t quanta;int refill,stats;}SeXAudioTune64;
/* Added (iOS): placed here, after the last __LINE__ use, so the Linux build's
 * diagnostic line numbers stay as they were */
#include "ios_select64.h"
static void mixer_tune64(SeXAudioTune64*t){
 memset(t,0,sizeof(*t));const char*v=getenv("SE64_AUDIO_TARGET_QUANTA");
 if(v&&*v){char*e=NULL;long n=strtol(v,&e,10);if(!*e&&n>=2&&n<=16)t->quanta=(uint32_t)n;else fprintf(stderr,"xaudio_mixer_tune64 target_quanta invalid=%s ignored\n",v);}
 v=getenv("SE64_AUDIO_REFILL");t->refill=v&&!strcmp(v,"1");
 v=getenv("SE64_AUDIO_STATS");t->stats=v&&!strcmp(v,"1");
 v=getenv("SE64_AUDIO_PRIO");
 if(v&&*v){char*e=NULL;int rc=-1;long n;
  if(!strncmp(v,"fifo:",5)&&(n=strtol(v+5,&e,10),!*e&&n>=1&&n<=99)){
   struct sched_param sp={.sched_priority=(int)n};rc=pthread_setschedparam(pthread_self(),SCHED_FIFO,&sp);
   fprintf(stderr,"xaudio_mixer_prio64 request=%s rc=%d%s\n",v,rc,rc?" (refused, default policy kept)":"");
  }else if(!strncmp(v,"nice:",5)&&(n=strtol(v+5,&e,10),!*e&&n>=-20&&n<=19)){
#if defined(__APPLE__)
   /* Added (iOS): no nice value per thread id (setpriority would read the id as a
    * process id): refused, the default priority is kept */
   (void)n;errno=ENOTSUP;rc=-1;
   fprintf(stderr,"xaudio_mixer_prio64 request=%s rc=%d errno=%d (no per-thread nice here)\n",v,rc,errno);
#else
   errno=0;rc=setpriority(PRIO_PROCESS,(id_t)syscall(SYS_gettid),(int)n);
   fprintf(stderr,"xaudio_mixer_prio64 request=%s rc=%d errno=%d nice_now=%d\n",v,rc,rc?errno:0,getpriority(PRIO_PROCESS,(id_t)syscall(SYS_gettid)));
#endif
  }else fprintf(stderr,"xaudio_mixer_prio64 request=%s invalid ignored\n",v);
 }
 if(t->quanta||t->refill||t->stats)fprintf(stderr,"xaudio_mixer_tune64 target_quanta=%u refill=%d stats=%d\n",t->quanta?t->quanta:2,t->refill,t->stats);
}
/* Shared occupancy/target computation (unchanged formula; quanta 0 = 2).
 * Returns 1 with *occupancy and *target in device frames when a device clock is
 * available, else 0 (the monotonic floor alone paces). */
static int mixer_occupancy64(SeXAudio27*p,uint32_t frames,uint32_t rate,uint32_t quanta,uint64_t*occupancy,uint64_t*target_out){
 if(!se_audio_state64)return 0;
 SeAudioState64 state;int state_rc=se_audio_state64(p->backend,p->engine,&state);
 if(state_rc||!state.device_open||!state.channels)return 0;
 uint64_t quantum=((uint64_t)frames*XAUDIO2_NATIVE_OUTPUT_RATE+rate-1)/rate;
 uint64_t target=quantum*(quanta?quanta:2);
 if(p->callback_output){
  SeAudioEndpoint64 endpoint;endpoint_info64(p,&endpoint);
  uint64_t minimum=(uint64_t)endpoint.device_buffer_frames*2;
  if(target<minimum)target=minimum;
  uint64_t ceiling=state.buffer_frames>quantum?state.buffer_frames-quantum:1;
  if(target>ceiling)target=ceiling;
 }else if(state.buffer_frames&&target<(uint64_t)state.buffer_frames*2){
  /* SDL reports a device period here, not the capacity of its queue. */
  target=(uint64_t)state.buffer_frames*2;
  uint64_t capacity=UINT64_C(65536)/(state.channels*4u);
  uint64_t ceiling=capacity>quantum?capacity-quantum:1;
  if(target>ceiling)target=ceiling;
 }
 *occupancy=state.queued_bytes/((uint64_t)state.channels*4);*target_out=target;return 1;
}
typedef struct{uint64_t last,passes,late,refills,occ_sum,occ_n,occ_min,turn_max;}SeXAudioStats64;
static void mixer_stats64(SeXAudio27*p,SeXAudioStats64*st,uint64_t target,int final){
 uint64_t now=se_xaudio27_mixer_clock64();
 if(!final&&now-st->last<UINT64_C(10000000000))return;
 SeAudioEndpoint64 e;memset(&e,0,sizeof(e));endpoint_info64(p,&e);
 fprintf(stderr,"xaudio_mixer_stats64 mono_ns=%llu passes=%llu late=%llu refills=%llu occ_min=%llu occ_avg=%llu target=%llu turn_wait_max_ns=%llu underruns=%llu underrun_frames=%llu overruns=%llu xruns=%llu device_buffer=%u final=%d\n",
  (unsigned long long)now,(unsigned long long)st->passes,(unsigned long long)st->late,(unsigned long long)st->refills,
  (unsigned long long)(st->occ_n?st->occ_min:0),(unsigned long long)(st->occ_n?st->occ_sum/st->occ_n:0),(unsigned long long)target,(unsigned long long)st->turn_max,
  (unsigned long long)e.underruns,(unsigned long long)e.underrun_frames,(unsigned long long)e.overruns,(unsigned long long)e.xruns,e.device_buffer_frames,final);
 st->last=now;st->passes=st->late=st->refills=st->occ_sum=st->occ_n=st->turn_max=0;st->occ_min=UINT64_MAX;
}
/* audiodiet: opt-in mixer-only CPU affinity (SE64_AUDIO_CPUS) + one-time startup line.
 * Default OFF (all three unset): zero syscalls, zero log lines, byte-identical schedule. */
static int se_xaudio_parse_cpus64(const char*text,SeNativeMask64*out){
 if(!text||!*text||!out)return EINVAL;
 return se_native_cpuset_parse64(text,out);
}
static void mixer_audiodiet64(SeXAudio27*p){
 const char*nm_env=getenv("SE64_AUDIO_NULL_MIXER");
 const char*rb_env=getenv("SE64_REVERB_BYPASS");
 const char*cpus=getenv("SE64_AUDIO_CPUS");
 int any=(nm_env&&*nm_env)||(rb_env&&*rb_env)||(cpus&&*cpus)||p->null_mixer||p->reverb_bypass;
 if(!any)return;
 int aff_set=0,aff_rc=0,read_rc=0;
 SeNativeMask64 req={{0}},after={{0}};
 const char*cpus_label="inherit";
 if(cpus&&*cpus){
  if(se_xaudio_parse_cpus64(cpus,&req)==0){
   aff_set=1;cpus_label=cpus;
   aff_rc=se_native_sched_setmask64(NULL,&req);
   read_rc=se_native_sched_getmask64(NULL,&after);
  }else cpus_label="invalid";
 }
 flockfile(stderr);
 fprintf(stderr,"xaudio_audiodiet64 null_mixer=%d reverb_bypass=%d cpus=%s",p->null_mixer?1:0,p->reverb_bypass?1:0,cpus_label);
 if(aff_set){
  fprintf(stderr," affinity_rc=%d effective=",aff_rc);
  if(!read_rc)se_native_sched_mask_print64(stderr,&after);
  else fputs("unqueried",stderr);
 }else if(cpus&&*cpus)fprintf(stderr," ignored=%.64s",cpus);
 fputc('\n',stderr);
 funlockfile(stderr);
}
static void*mixer_thread(void*arg){
 SeXAudio27*p=arg;
 se_core_plan_thread64(SE_CORE_MIXER64); /* explicit mask: never inherit the creating guest thread's pin */
 mixer_audiodiet64(p);
 se_ntdiag_audio64=1; /* R21 audiotf1: audio/other split of THIS thread's turn-held time only */
 se_xaudio_mixer_thread64=1; /* R21 audiotf1 'a': guest seams on this thread borrow the turn */
 uint32_t frames=p->period_frames;
 uint32_t rate=p->capture_rate?p->capture_rate:48000;
 /* Round UP: even a nonintegral-nanosecond quantum cannot run faster than
  * its sample rate. Actual starts reset the deadline; there is no accumulated
  * catch-up debt after a delayed guest turn, slow effect, pause or lost device. */
 uint64_t period_ns=((uint64_t)frames*UINT64_C(1000000000)+rate-1)/rate,next_start=0;

 const char*diagnostic=getenv("SE64_AUDIO_PACING_DIAG");
 SeXAudioPacingDiag64 diag={.enabled=diagnostic&&!strcmp(diagnostic,"1")};
 diag.begin=diag.last=se_xaudio27_mixer_clock64();
 if(diag.enabled){diag.begin_cpu=mixer_cpu_clock64();diag.native_tid=(long)SE64_OS_GETTID();}
 se_xaudio_native_cost64=(SeXAudioNativeCost64){.enabled=diag.enabled};
 SeXAudioTune64 tune;mixer_tune64(&tune);
 SeXAudioStats64 stats={.last=se_xaudio27_mixer_clock64(),.occ_min=UINT64_MAX};uint64_t stats_target=0;
 uint32_t channels=p->mix_channels?p->mix_channels:2;
 float*out=se_xaudio27_mix_buffer_alloc64((size_t)frames*channels*sizeof(float));
 if(!out){pthread_mutex_lock(&p->audio_lock);p->mix_errors++;critical_error_locked64(NULL,p,UINT32_C(0x8007000e));pthread_mutex_unlock(&p->audio_lock);mixer_fatal_callbacks64(p);return NULL;}
 for(;;){
  pthread_mutex_lock(&p->audio_lock);int run=p->mixer_run;pthread_mutex_unlock(&p->audio_lock);if(!run)break;
  uint64_t now=se_xaudio27_mixer_clock64();
  if(now<next_start){uint64_t occ,tgt;
   if(!(tune.refill&&mixer_occupancy64(p,frames,rate,tune.quanta,&occ,&tgt)&&occ<tgt)){
    uint64_t ns=next_start-now;
    diag.clock_waits++;se_xaudio27_mixer_wait64(ns<UINT64_C(10000000)?ns:UINT64_C(10000000));continue;}
   stats.refills++;}
  /* Device occupancy provides backpressure on BOTH SDL/legacy and callback
   * transports. It is checked before acquiring the guest turn. The monotonic
   * floor above remains active when no device clock/state is available and
   * while a creator-mode event queue prevents a pass from advancing. */
  {uint64_t occ,target;
   if(mixer_occupancy64(p,frames,rate,tune.quanta,&occ,&target)){
    if(target&&occ>=target){
     diag.queue_waits++;se_xaudio27_mixer_wait64(UINT64_C(1000000));continue;}
    if(tune.stats){uint64_t quantum=((uint64_t)frames*XAUDIO2_NATIVE_OUTPUT_RATE+rate-1)/rate;
     stats_target=target;stats.occ_sum+=occ;stats.occ_n++;if(occ<stats.occ_min)stats.occ_min=occ;if(occ<quantum)stats.late++;}
   }
  }
  SeCpu*guest=NULL;int entered=0;
  int tf=__atomic_load_n(&p->turnfree,__ATOMIC_ACQUIRE); /* R21 audiotf1 'a': pass mode */
  if(p->guest_mixer.enter){
   if(tf){
    /* 'a': fetch the dedicated worker CPU once (one enter/leave pair); the
     * pass itself then runs under audio_lock only. The mixing reads submit-
     * time host PCM snapshots, so no turn is needed until a guest seam. */
    if(!se_xaudio_tf_cpu64){
     uint64_t wait_begin=diag.enabled?se_xaudio27_mixer_clock64():0;
     int entry=p->guest_mixer.enter(p->guest_mixer.context,&guest);
     if(diag.enabled)diag.turn_wait_ns+=se_xaudio27_mixer_clock64()-wait_begin;
     if(entry||!guest||guest->error){
      if(!entry&&guest)p->guest_mixer.leave(p->guest_mixer.context,guest);
      pthread_mutex_lock(&p->audio_lock);p->mix_errors++;critical_error_locked64(NULL,p,XAUDIO_E_FAIL);pthread_mutex_unlock(&p->audio_lock);break;}
     se_xaudio_tf_cpu64=guest;
     if(p->guest_mixer.leave(p->guest_mixer.context,guest)){
      se_xaudio_tf_cpu64=NULL;
      pthread_mutex_lock(&p->audio_lock);p->mix_errors++;critical_error_locked64(NULL,p,XAUDIO_E_FAIL);pthread_mutex_unlock(&p->audio_lock);break;}
    }
    guest=se_xaudio_tf_cpu64;
   }else{
    uint64_t wait_begin=(diag.enabled||tune.stats)?se_xaudio27_mixer_clock64():0;
    int entry=p->guest_mixer.enter(p->guest_mixer.context,&guest);
    if(diag.enabled||tune.stats){uint64_t waited=se_xaudio27_mixer_clock64()-wait_begin;if(diag.enabled)diag.turn_wait_ns+=waited;if(waited>stats.turn_max)stats.turn_max=waited;}
    if(entry||!guest||guest->error){
     if(!entry&&guest)p->guest_mixer.leave(p->guest_mixer.context,guest);
     pthread_mutex_lock(&p->audio_lock);p->mix_errors++;critical_error_locked64(NULL,p,XAUDIO_E_FAIL);pthread_mutex_unlock(&p->audio_lock);break;}
    entered=1;
   }
  }
  pthread_mutex_lock(&p->audio_lock);
  if(!p->mixer_run){pthread_mutex_unlock(&p->audio_lock);if(entered)p->guest_mixer.leave(p->guest_mixer.context,guest);break;}
  /* 'a' latch under the applier's lock; reconcile a flip that landed between
   * the decision above and this latch so every pass holds exactly what its
   * seams expect (audio_lock -> turn is safe: alock suspends a waiter's turn
   * before it waits for audio_lock, so no turn holder ever waits on us). */
  p->pass_turnfree=__atomic_load_n(&p->turnfree,__ATOMIC_ACQUIRE);
  if(p->pass_turnfree!=tf&&p->guest_mixer.enter){
   if(entered){
    if(p->guest_mixer.leave(p->guest_mixer.context,guest)){
     p->mix_errors++;critical_error_locked64(NULL,p,XAUDIO_E_FAIL);pthread_mutex_unlock(&p->audio_lock);break;}
    entered=0;
   }else if(!se_xaudio_tf_cpu64){
    int entry=p->guest_mixer.enter(p->guest_mixer.context,&guest);
    if(entry||!guest||guest->error){
     p->mix_errors++;critical_error_locked64(NULL,p,XAUDIO_E_FAIL);pthread_mutex_unlock(&p->audio_lock);break;}
    se_xaudio_tf_cpu64=guest;entered=1;
   }
  }
  /* Stamp AFTER turn acquisition: time blocked behind another guest thread
   * must not permit an immediate refill burst once that turn becomes free. */
  now=se_xaudio27_mixer_clock64();
  next_start=now>UINT64_MAX-period_ns?UINT64_MAX:now+period_ns;
  uint64_t before_steps=guest?guest->steps:0;int running=p->engine_started&&!p->critical_error;
  diag.attempts++;
  uint64_t mix_cpu_begin=diag.enabled?mixer_cpu_clock64():0;
  SeXAudioNativeTurn64 previous_turn=se_xaudio_native_turn64;
  /* R21 audiotf2: the pass latch reaches the isolated original DSP through this
   * TLS (original_process_accounted64), so a turn-free pass never tries to lend
   * the turn it does not hold. native_block stays 0 (only the per-block bracket
   * sets it); turnfree is 0 in the turn-bound default, byte-identical. */
  se_xaudio_native_turn64=(SeXAudioNativeTurn64){guest,p->native_turn,&p->callback_depth,0,(unsigned)(p->pass_turnfree&&se_xaudio_mixer_thread64)};
  int advanced=1;int rc=mix_pass(guest,p,out,frames,&advanced);
  se_xaudio_native_turn64=previous_turn;
  if(diag.enabled)diag.mix_cpu_ns+=mixer_cpu_clock64()-mix_cpu_begin;
  diag.mix_ns+=se_xaudio27_mixer_clock64()-now;
  if(guest&&guest->steps>=before_steps)diag.guest_steps+=guest->steps-before_steps;
  if(!rc&&advanced&&running){diag.passes++;diag.frames+=frames;}
  SeXAudioSink64 k={0};FILE*capture=NULL;
  if(rc){p->mix_errors++;critical_error_locked64(NULL,p,XAUDIO_E_FAIL);}
  else if(!advanced)p->mix_skips++;
  else{k=sink_snapshot(p);capture=p->capture;}
  pthread_mutex_unlock(&p->audio_lock);
  /* Audio callbacks execute on this native thread's dedicated guest turn;
   * blocking sink I/O and the period wait always run after releasing it. */
  int leave_bad=entered?p->guest_mixer.leave(p->guest_mixer.context,guest):0;
  if(rc||leave_bad){
   if(leave_bad){pthread_mutex_lock(&p->audio_lock);p->mix_errors++;critical_error_locked64(NULL,p,XAUDIO_E_FAIL);pthread_mutex_unlock(&p->audio_lock);}
   break;
  }
  if(advanced){
   uint64_t sink_begin=diag.enabled?se_xaudio27_mixer_clock64():0,sink_cpu_begin=diag.enabled?mixer_cpu_clock64():0;
   int capture_bad=capture&&fwrite(out,sizeof(float),(size_t)frames*channels,capture)!=(size_t)frames*channels;
   uint64_t delivered=0;int sink_bad=output_stage(p,&k,out,frames,&delivered);
   if(diag.enabled){diag.sink_ns+=se_xaudio27_mixer_clock64()-sink_begin;diag.sink_cpu_ns+=mixer_cpu_clock64()-sink_cpu_begin;}
   pthread_mutex_lock(&p->audio_lock);
   if(capture){if(capture_bad)p->mix_errors++;else p->capture_frames+=frames;}
   sink_commit(p,&k,delivered);
   if(capture_bad||sink_bad){p->mix_errors++;critical_error_locked64(NULL,p,XAUDIO_E_FAIL);}
   pthread_mutex_unlock(&p->audio_lock);
   if(capture_bad||sink_bad)break;
  }
  mixer_pacing_diag64(&diag,frames,rate,0);
  if(tune.stats){stats.passes++;mixer_stats64(p,&stats,stats_target,0);}
 }
 if(tune.stats)mixer_stats64(p,&stats,stats_target,1);
 mixer_fatal_callbacks64(p);mixer_pacing_diag64(&diag,frames,rate,1);se_xaudio_native_cost64.enabled=0;free(out);return NULL;
}
static void wav32(FILE*f,uint32_t v){unsigned char b[4]={v&255u,(v>>8)&255u,(v>>16)&255u,(v>>24)&255u};fwrite(b,1,4,f);}
static void wav16(FILE*f,uint32_t v){unsigned char b[2]={v&255u,(v>>8)&255u};fwrite(b,1,2,f);}
static int capture_open(SeXAudio27*p,const char*path,uint32_t rate){
 uint32_t channels=p->mix_channels?p->mix_channels:2;
 FILE*f=fopen(path,"wb");if(!f)return SE_AUDIO_NATIVE;
 fwrite("RIFF",1,4,f);wav32(f,0);fwrite("WAVEfmt ",1,8,f);wav32(f,16);wav16(f,3);wav16(f,channels);
 wav32(f,rate);wav32(f,rate*channels*4);wav16(f,channels*4);wav16(f,32);fwrite("data",1,4,f);wav32(f,0);
 if(fflush(f)){fclose(f);return SE_AUDIO_NATIVE;}
 p->capture=f;p->capture_channels=channels;p->capture_rate=rate;p->capture_frames=0;return SE_AUDIO_OK;}
static void capture_close(SeXAudio27*p){
 if(!p->capture)return;
 uint64_t bytes=p->capture_frames*p->capture_channels*4;
 if(!fseek(p->capture,4,SEEK_SET))wav32(p->capture,(uint32_t)(bytes+36));
 if(!fseek(p->capture,40,SEEK_SET))wav32(p->capture,(uint32_t)bytes);
 fclose(p->capture);p->capture=NULL;}
/* R21 audiotf1 'a': live switch applier (se64.nt "2a" through the driver's
 * audio hook -> the route's registration). Requires the native mixer plus the
 * route's suspend/resume turn hooks: only then does alock park a guest API
 * caller's turn before it waits for audio_lock, which is the no-cycle law the
 * turn-free pass depends on. Flips are taken at pass boundaries only. */
int se_xaudio27_mixer_set_turnfree64(SeXAudio27*p,int on){
 if(!p)return SE_AUDIO_ARGUMENT;
 if(on&&(!p->native_mix||!p->native_turn.suspend||!p->guest_mixer.enter))return SE_AUDIO_UNSUPPORTED;
 pthread_mutex_lock(&p->audio_lock);
 uint32_t was=p->turnfree;__atomic_store_n(&p->turnfree,on?1u:0u,__ATOMIC_RELEASE); /* R21 audiotf1: release-paired with the mixer's acquire latch (the mixer reads it outside audio_lock, so plain+lock would be a mixed-atomicity race) */
 pthread_mutex_unlock(&p->audio_lock);
 if(was!=p->turnfree)fprintf(stderr,"xaudio27_turnfree on=%u\n",p->turnfree);
 return SE_AUDIO_OK;
}
int se_xaudio27_mixer_set_turn_hooks64(SeXAudio27*p,const SeXAudioMixerTurn64*hooks){
 if(!p||!hooks||!hooks->suspend||!hooks->resume)return SE_AUDIO_ARGUMENT;
 if(!p->mixer_joined||p->native_mix)return SE_AUDIO_BUSY;
 p->native_turn=*hooks;return SE_AUDIO_OK;
}
static int mixer_start64(SeCpu*c,SeXAudio27*p,uint32_t period_frames,const char*capture_path,const SeXAudioMixerGuest64*guest,int managed){
 if(c&&c->error)return c->error;
 if(!c||!p||period_frames<16||period_frames>4096||(capture_path&&!*capture_path))return SE_AUDIO_ARGUMENT;
 if(!p->mixer_joined||p->capture||p->critical_error)return SE_AUDIO_BUSY;
 if(p->master_index<0||!p->voices[p->master_index].alive)return SE_AUDIO_ARGUMENT;
 SeXAudioVoice*m=&p->voices[p->master_index];
 if(p->callback_output){SeAudioState64 state;
  if(!se_audio_state64||se_audio_state64(p->backend,p->engine,&state))return SE_AUDIO_NATIVE;
  if(((uint64_t)period_frames*48000+m->rate-1)/m->rate>state.buffer_frames)return SE_AUDIO_LIMIT;
 }
 if(!guest)for(unsigned i=0;i<p->voice_count;i++)if(p->voices[i].alive&&p->voices[i].guest_effect.xapo)return SE_AUDIO_UNSUPPORTED;
 /* Snapshot already-queued PCM on this guest turn so the thread never reads
  * guest memory. */
 for(unsigned i=0;i<p->voice_count;i++){SeXAudioVoice*v=&p->voices[i];if(!v->alive||v->kind!=1)continue;
  for(unsigned q=0;q<v->queued;q++){SeXAudioBuffer*b=&v->buffers[(v->head+q)%XAUDIO_MAX_BUFFERS];
   if(b->native)continue;uint8_t*native=0;int rc=copy_native(c,p,b->data,b->bytes,&native);
   if(rc==SE_AUDIO_LIMIT||rc==SE_AUDIO_NATIVE)return SE_AUDIO_LIMIT;
   if(rc)return rc;b->native=native;}}
 if(capture_path){int rc=capture_open(p,capture_path,m->rate);if(rc)return rc;}
 se_xaudio_diet_read_env64(p);
 p->period_frames=period_frames;p->capture_rate=m->rate;p->mix_skips=0;p->mix_errors=0;
 if(guest)p->guest_mixer=*guest;else memset(&p->guest_mixer,0,sizeof(p->guest_mixer));
 p->native_mix=1;p->mixer_run=1;p->mixer_joined=0;
 p->managed_mixer=managed?1:0;
 if(managed)return SE_AUDIO_OK;
 if(pthread_create(&p->mixer_thread,NULL,mixer_thread,p)){p->mixer_run=0;p->native_mix=0;p->mixer_joined=1;capture_close(p);return SE_AUDIO_NATIVE;}
 return SE_AUDIO_OK;}
int se_xaudio27_mixer_start64(SeCpu*c,SeXAudio27*p,uint32_t frames,const char*path){
 return mixer_start64(c,p,frames,path,NULL,0);
}
int se_xaudio27_mixer_start_guest64(SeCpu*c,SeXAudio27*p,uint32_t frames,const char*path,const SeXAudioMixerGuest64*guest){
 if(!guest||!guest->enter||!guest->leave)return SE_AUDIO_ARGUMENT;
 return mixer_start64(c,p,frames,path,guest,0);
}
int se_xaudio27_mixer_prepare_current64(SeCpu*c,SeXAudio27*p,uint32_t frames,const char*path,const SeXAudioMixerGuest64*guest){
 if(!guest||!guest->enter||!guest->leave)return SE_AUDIO_ARGUMENT;
 return mixer_start64(c,p,frames,path,guest,1);
}
int se_xaudio27_mixer_run_current64(SeXAudio27*p){
 if(!p)return SE_AUDIO_ARGUMENT;
 pthread_mutex_lock(&p->audio_lock);
 if(p->managed_mixer!=1||p->mixer_joined){pthread_mutex_unlock(&p->audio_lock);return SE_AUDIO_BUSY;}
 p->managed_mixer=2;p->mixer_thread=pthread_self();pthread_mutex_unlock(&p->audio_lock);
 mixer_thread(p);
 pthread_mutex_lock(&p->audio_lock);p->managed_mixer=3;int rc=p->mix_errors?SE_AUDIO_NATIVE:SE_AUDIO_OK;pthread_mutex_unlock(&p->audio_lock);return rc;
}
int se_xaudio27_mixer_request_stop64(SeXAudio27*p){
 if(!p)return SE_AUDIO_ARGUMENT;
 pthread_mutex_lock(&p->audio_lock);if(p->mixer_joined){pthread_mutex_unlock(&p->audio_lock);return SE_AUDIO_BUSY;}
 p->mixer_run=0;pthread_mutex_unlock(&p->audio_lock);return SE_AUDIO_OK;
}
int se_xaudio27_mixer_finish_current64(SeXAudio27*p){
 if(!p)return SE_AUDIO_ARGUMENT;
 pthread_mutex_lock(&p->audio_lock);
 if(p->mixer_joined||p->mixer_run||(p->managed_mixer!=1&&p->managed_mixer!=3)){pthread_mutex_unlock(&p->audio_lock);return SE_AUDIO_BUSY;}
 p->mixer_joined=1;p->native_mix=0;p->managed_mixer=0;pthread_mutex_unlock(&p->audio_lock);capture_close(p);return SE_AUDIO_OK;
}
int se_xaudio27_mixer_stop64(SeXAudio27*p){
 if(!p)return SE_AUDIO_ARGUMENT;
 /* Keyed on mixer_joined, not mixer_run: after an internal failure (output-
  * buffer allocation) the thread clears mixer_run itself but stays unjoined;
  * stop must still join it and finalize the capture instead of reporting BUSY
  * and leaking the thread. Every other state (never started, already stopped)
  * keeps the old BUSY result. */
 if(p->mixer_joined||p->managed_mixer)return SE_AUDIO_BUSY;
 if(pthread_equal(pthread_self(),p->mixer_thread))return SE_AUDIO_BUSY;
 pthread_mutex_lock(&p->audio_lock);p->mixer_run=0;pthread_mutex_unlock(&p->audio_lock);
 pthread_join(p->mixer_thread,NULL);p->mixer_joined=1;
 capture_close(p);
 /* Back to single-thread semantics: queued events stay pumpable. */
 pthread_mutex_lock(&p->audio_lock);p->native_mix=0;pthread_mutex_unlock(&p->audio_lock);
 return SE_AUDIO_OK;}
int se_xaudio27_pending_callbacks64(SeXAudio27*p,uint32_t*out){
 if(!p||!out)return SE_AUDIO_ARGUMENT;
 pthread_mutex_lock(&p->audio_lock);*out=p->event_count;pthread_mutex_unlock(&p->audio_lock);
 return SE_AUDIO_OK;}
/* Deliver queued guest callbacks. Must run on a guest execution turn: guest
 * code runs here, never on the mixer thread. Each callback runs without
 * audio_lock so handlers may call back into the API. */
int se_xaudio27_pump_callbacks64(SeCpu*c,SeXAudio27*p){
 if(c->error)return c->error;
 if(!p)return c->error=SE_TARGET;
 /* Legal API calls from a handler must not deliver another callback before
  * the current handler returns. A snapshot budget also prevents a producer
  * outrunning slow lifted callbacks from monopolizing the owning guest turn. */
 if(p->callback_depth)return SE_OK;
 pthread_mutex_lock(&p->audio_lock);uint32_t budget=p->event_count;pthread_mutex_unlock(&p->audio_lock);
 for(uint32_t delivered=0;delivered<budget;delivered++){
  SeXAudioEvent e;
  pthread_mutex_lock(&p->audio_lock);
  if(!p->event_count){pthread_mutex_unlock(&p->audio_lock);return SE_OK;}
  e=p->events[p->event_head];p->event_head=(p->event_head+1)%XAUDIO_EVENT_STORAGE;p->event_count--;
  pthread_mutex_unlock(&p->audio_lock);
  if(e.voice==UINT32_MAX){
   if(e.which<0x80||e.which>0x82)return c->error=SE_TARGET;
   int live=0;pthread_mutex_lock(&p->audio_lock);for(uint32_t i=0;i<p->engine_callback_count;i++)if(p->engine_callbacks[i].registration==e.registration){live=1;break;}pthread_mutex_unlock(&p->audio_lock);
   if(!live)continue;SeXAudioCallbackScope64 scope;pthread_mutex_lock(&p->audio_lock);callback_begin64(p,&scope);pthread_mutex_unlock(&p->audio_lock);int rc=callback_call64(c,e.object,e.value,e.error);pthread_mutex_lock(&p->audio_lock);callback_end64(p,&scope);pthread_mutex_unlock(&p->audio_lock);if(rc)return rc;continue;
  }
  if(e.voice>=p->voice_count)continue;
  SeXAudioVoice*v=&p->voices[e.voice];
  if(!v->alive)continue;
  SeXAudioCallbackScope64 scope;pthread_mutex_lock(&p->audio_lock);callback_begin64(p,&scope);pthread_mutex_unlock(&p->audio_lock);int rc=voice_callback(c,v,e.which,e.value);pthread_mutex_lock(&p->audio_lock);callback_end64(p,&scope);pthread_mutex_unlock(&p->audio_lock);if(rc)return rc;}
 return SE_OK;
}
/* Wait until every live source voice has drained its queue (and no flush is
 * pending) or the timeout expires. Pumps nothing: the caller keeps pumping
 * guest callbacks meanwhile. 0 idle, SE_AUDIO_BUSY timeout. */
int se_xaudio27_mixer_wait_idle64(SeXAudio27*p,uint32_t timeout_ms){
 if(!p)return SE_AUDIO_ARGUMENT;
 struct timespec start;clock_gettime(CLOCK_MONOTONIC,&start);
 for(;;){
  int idle=1;
  pthread_mutex_lock(&p->audio_lock);
  if(p->mixer_run){for(unsigned i=0;i<p->voice_count;i++){SeXAudioVoice*v=&p->voices[i];if(v->alive&&v->kind==1&&(v->queued||v->flush_count)){idle=0;break;}}}
  else idle=0;
  pthread_mutex_unlock(&p->audio_lock);
  if(idle)return SE_AUDIO_OK;
  struct timespec now;clock_gettime(CLOCK_MONOTONIC,&now);
  if((uint64_t)(now.tv_sec-start.tv_sec)*1000ull+(uint64_t)(now.tv_nsec-start.tv_nsec)/1000000ull>=timeout_ms)return SE_AUDIO_BUSY;
  struct timespec nap={0,2000000};nanosleep(&nap,NULL);
 }
}
int se_xaudio27_mixer_stats64(SeXAudio27*p,uint32_t*skips,uint32_t*errors,uint64_t*delivered_frames,uint64_t*captured_frames){
 if(!p)return SE_AUDIO_ARGUMENT;
 pthread_mutex_lock(&p->audio_lock);
 if(skips)*skips=p->mix_skips;
 if(errors)*errors=p->mix_errors;
 if(delivered_frames)*delivered_frames=p->delivered_frames;
 if(captured_frames)*captured_frames=p->capture_frames;
 pthread_mutex_unlock(&p->audio_lock);
 return SE_AUDIO_OK;}
