/* Original reverb in its own bounded Win64 guest address space. This file is
 * a platform adapter, not a reverb implementation. All XAPO methods and DSP
 * execute the original instructions in privately generated lifted.c. No
 * original image/code bytes are committed. Unresolved imports fail closed.
 * Profile: serialized instance, RN SSE, masked exceptions, float32 mono/stereo
 * input and same-channel/5.1 output, 20..48kHz; no original XAudio engine. */
#include "original_reverb64.h"
#include "crt.h"
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#define VM_IMAGE UINT64_C(0x180000000)
#define VM_STACK UINT64_C(0x10000000)
#define VM_DATA UINT64_C(0x20000000)
#define VM_HEAP UINT64_C(0x40000000)
#define VM_RET UINT64_C(0x30000000)
#define VM_IMAGE_SIZE 0x8b000u
#define VM_HEAP_SIZE 0x800000u
#define VM_MAX_FRAMES 4096u
typedef struct {uint64_t address;char name[32];}SeOriginalImport64;
extern const uint8_t se_original_reverb_image64[VM_IMAGE_SIZE];
extern const SeOriginalImport64 se_original_reverb_imports64[];
extern const size_t se_original_reverb_import_count64;
int xapo_redist_dispatch64(SeCpu*,uint64_t);
struct SeOriginalReverb64{
 SeCpu cpu;SeRegion regions[4];uint8_t*image,*stack,*data,*heap;
 uint64_t object,parameters,bump;uint32_t channels,output_channels,max_frames,locked;
 pthread_mutex_t gate;
};
static uint64_t vm_alloc(SeCpu*c,SeOriginalReverb64*v,uint64_t n,uint64_t align,int zero){
 if(!align||(align&(align-1))||align>VM_HEAP_SIZE)return c->error=SE_TARGET,0;
 uint64_t next=(v->bump+align-1)&~(align-1);if(n>VM_HEAP_SIZE||next>VM_HEAP_SIZE-n)return 0;
 uint64_t out=VM_HEAP+next;v->bump=next+(n?n:1);uint8_t*p=se_ptr(c,out,n,1);if(p)memset(p,zero?0:0xcc,n);return out;
}
static int vm_dispatch(SeCpu*c,uint64_t target){
 SeOriginalReverb64*v=c->platform_context;const char*name=NULL;
 for(size_t i=0;i<se_original_reverb_import_count64;i++)if(se_original_reverb_imports64[i].address==target){name=se_original_reverb_imports64[i].name;break;}
 if(!name)return xapo_redist_dispatch64(c,target);
 uint64_t a=se_winarg(c,0),b=se_winarg(c,1),d=se_winarg(c,2),result=0;if(c->error)return c->error;
 if(!strcmp(name,"malloc")||!strcmp(name,"CoTaskMemAlloc"))result=vm_alloc(c,v,a,16,0);
 else if(!strcmp(name,"_aligned_malloc"))result=vm_alloc(c,v,a,b,0);
 else if(!strcmp(name,"HeapAlloc")){if(a!=0x12340000||(b&~UINT64_C(9)))return c->error=SE_TARGET;result=vm_alloc(c,v,d,16,(b&8)!=0);}
 else if(!strcmp(name,"GetProcessHeap"))result=0x12340000;
 else if(!strcmp(name,"HeapCreate")){if(a!=1||b||d)return c->error=SE_TARGET;result=0x12340000;}
 else if(!strcmp(name,"HeapDestroy")){if(a!=0x12340000)return c->error=SE_TARGET;result=1;}
 else if(!strcmp(name,"HeapFree")){if(a!=0x12340000||(b&~UINT64_C(1))||(d&&(d<VM_HEAP||d>=VM_HEAP+v->bump)))return c->error=SE_TARGET;result=1;}
 else if(!strcmp(name,"free")||!strcmp(name,"_aligned_free")||!strcmp(name,"CoTaskMemFree")){if(a&&(a<VM_HEAP||a>=VM_HEAP+v->bump))return c->error=SE_TARGET;}
 else if(!strcmp(name,"InitializeCriticalSection")){uint8_t*p=se_ptr(c,a,40,1);if(!p)return c->error;memset(p,0,40);se_store(c,a+8,UINT32_MAX,4);}
 else if(!strcmp(name,"EnterCriticalSection")||!strcmp(name,"LeaveCriticalSection")||!strcmp(name,"DeleteCriticalSection")){if(!se_ptr(c,a,40,1))return c->error;/* one serialized VM invocation, no competing guest thread */}
 else if(!strcmp(name,"TryEnterCriticalSection")){if(!se_ptr(c,a,40,1))return c->error;result=1;}
 else if(!strcmp(name,"memcpy")||!strcmp(name,"memmove")){uint8_t*to=se_ptr(c,a,d,1),*from=se_ptr(c,b,d,0);if(!to||!from)return c->error;memmove(to,from,d);result=a;}
 else if(!strcmp(name,"memset")){uint8_t*to=se_ptr(c,a,d,1);if(!to)return c->error;memset(to,(uint8_t)b,d);result=a;}
 else if(!strcmp(name,"memcmp")){uint8_t*one=se_ptr(c,a,d,0),*two=se_ptr(c,b,d,0);if(!one||!two)return c->error;int n=memcmp(one,two,d);result=(uint64_t)(int64_t)((n>0)-(n<0));}
 else{
  float x,y,f;double dx,dy,z;memcpy(&x,c->xmm[0],4);memcpy(&y,c->xmm[1],4);memcpy(&dx,c->xmm[0],8);memcpy(&dy,c->xmm[1],8);int single=1;
  if(!strcmp(name,"powf"))f=powf(x,y);else if(!strcmp(name,"sqrtf"))f=sqrtf(x);else if(!strcmp(name,"atanf"))f=atanf(x);else if(!strcmp(name,"cosf"))f=cosf(x);else if(!strcmp(name,"sinf"))f=sinf(x);else if(!strcmp(name,"floorf"))f=floorf(x);
  else{single=0;if(!strcmp(name,"pow"))z=pow(dx,dy);else if(!strcmp(name,"log"))z=log(dx);else if(!strcmp(name,"cos"))z=cos(dx);else if(!strcmp(name,"sin"))z=sin(dx);else if(!strcmp(name,"exp"))z=exp(dx);else return c->error=SE_TARGET;}
  if(single)memcpy(c->xmm[0],&f,4);else memcpy(c->xmm[0],&z,8);
 }
 return c->error?c->error:se_crt_return(c,result);
}
static int vm_call(SeOriginalReverb64*v,uint64_t target,const uint64_t*a,unsigned n,uint64_t*result){
 SeCpu*c=&v->cpu;if(c->error)return c->error;c->steps=0;c->step_limit=UINT64_C(100000000);c->call_depth=0;c->call_limit=256;c->r[4]=VM_STACK+0x7ff8;se_store(c,c->r[4],VM_RET,8);c->rip=target;c->flags=2;c->mxcsr=0x1f80;c->defined_flags=ARITH;
 static const unsigned registers[]={1,2,8,9};for(unsigned i=0;i<n;i++)if(i<4)c->r[registers[i]]=a[i];else se_store(c,c->r[4]+0x28+(i-4)*8,a[i],8);
 int rc=c->error?c->error:vm_dispatch(c,target);
 /* run until the guest returns to VM_RET: after a return-prediction miss a body can also come back with SE_OK and rip on a guest return address */
 while(!c->error&&c->rip!=VM_RET&&(rc==SE_TAIL_PENDING||rc==SE_OK))rc=vm_dispatch(c,c->rip);
 if(rc==SE_TAIL_PENDING&&!c->error)rc=SE_OK; /* the RET to VM_RET itself missed */
 if(rc){fprintf(stderr,"original_reverb_stop target=0x%llx rip=0x%llx status=%d\n",(unsigned long long)target,(unsigned long long)c->rip,rc);return rc;}if(c->rip!=VM_RET||c->r[4]!=VM_STACK+0x8000)return c->error=SE_TARGET;if(result)*result=c->r[0];return SE_OK;
}
static int vm_method(SeOriginalReverb64*v,uint64_t object,unsigned method,const uint64_t*args,unsigned n,uint64_t*result){
 if(n>5)return SE_TARGET;uint64_t a[6]={object};if(n)memcpy(a+1,args,n*8);uint64_t table=se_load(&v->cpu,object,8),target=se_load(&v->cpu,table+method*8,8);return v->cpu.error?v->cpu.error:vm_call(v,target,a,n+1,result);
}
static void vm_free(SeOriginalReverb64*v){if(!v)return;free(v->heap);free(v->data);free(v->stack);free(v->image);pthread_mutex_destroy(&v->gate);free(v);}
static int original_create(SeOriginalReverb64**out,uint32_t*hr){
 if(!out||!hr)return SE_TARGET;*out=NULL;SeOriginalReverb64*v=calloc(1,sizeof *v);if(!v){*hr=0x8007000e;return SE_OK;}
 if(pthread_mutex_init(&v->gate,NULL)){free(v);return SE_TARGET;}
 v->image=malloc(VM_IMAGE_SIZE);v->stack=calloc(1,0x10000);v->data=calloc(1,0x100000);v->heap=calloc(1,VM_HEAP_SIZE);if(!v->image||!v->stack||!v->data||!v->heap){vm_free(v);*hr=0x8007000e;return SE_OK;}memcpy(v->image,se_original_reverb_image64,VM_IMAGE_SIZE);
 v->regions[0]=(SeRegion){VM_IMAGE,VM_IMAGE_SIZE,v->image,1};v->regions[1]=(SeRegion){VM_STACK,0x10000,v->stack,1};v->regions[2]=(SeRegion){VM_DATA,0x100000,v->data,1};v->regions[3]=(SeRegion){VM_HEAP,VM_HEAP_SIZE,v->heap,1};v->cpu.regions=v->regions;v->cpu.region_count=4;v->cpu.dispatch=vm_dispatch;v->cpu.platform_context=v;
 const uint8_t clsid[16]={14,19,147,106,83,29,209,65,169,207,231,88,128,11,177,121},factory_iid[16]={1,0,0,0,0,0,0,0,192,0,0,0,0,0,0,70},unknown[16]={0,0,0,0,0,0,0,0,192,0,0,0,0,0,0,70},params[16]={1,192,11,169,151,232,151,232,85,228,158,71,0,0,0,1};
 memcpy(v->data,clsid,16);memcpy(v->data+32,factory_iid,16);memcpy(v->data+64,unknown,16);memcpy(v->data+96,params,16);
 uint64_t r=0,a[]={VM_DATA,VM_DATA+32,VM_DATA+128};int rc=vm_call(v,UINT64_C(0x18002e1b4),a,3,&r);if(rc||r){*hr=(uint32_t)r;vm_free(v);return rc;}
 uint64_t factory=se_load(&v->cpu,VM_DATA+128,8),create[]={0,VM_DATA+64,VM_DATA+136};rc=vm_method(v,factory,3,create,3,&r);if(rc||r){*hr=(uint32_t)r;vm_free(v);return rc;}v->object=se_load(&v->cpu,VM_DATA+136,8);
 rc=vm_method(v,factory,2,NULL,0,NULL);if(!rc){uint64_t qi[]={VM_DATA+96,VM_DATA+144};rc=vm_method(v,v->object,0,qi,2,&r);if(!rc&&r)rc=SE_TARGET;if(!rc)v->parameters=se_load(&v->cpu,VM_DATA+144,8);}
 if(rc){vm_free(v);return rc;}*hr=0;*out=v;return SE_OK;
}
static int original_destroy(SeOriginalReverb64*v){if(!v)return SE_TARGET;pthread_mutex_lock(&v->gate);int rc=vm_method(v,v->parameters,2,NULL,0,NULL);if(!rc)rc=vm_method(v,v->object,2,NULL,0,NULL);pthread_mutex_unlock(&v->gate);vm_free(v);return rc;}
static int original_registration(SeOriginalReverb64*v,uint8_t out[1068],uint32_t*hr){if(!v||!out||!hr)return SE_TARGET;pthread_mutex_lock(&v->gate);uint64_t a=VM_DATA+0x200,r=0;int rc=vm_method(v,v->object,3,&a,1,&r);if(!rc&&!r){uint64_t p=se_load(&v->cpu,a,8);uint8_t*s=se_ptr(&v->cpu,p,1068,0);if(s)memcpy(out,s,1068);rc=v->cpu.error;}*hr=(uint32_t)r;pthread_mutex_unlock(&v->gate);return rc;}
static int original_initialize(SeOriginalReverb64*v,uint32_t*hr){if(!v||!hr)return SE_TARGET;pthread_mutex_lock(&v->gate);uint64_t a[2]={0,0},r=0;int rc=vm_method(v,v->object,6,a,2,&r);*hr=(uint32_t)r;pthread_mutex_unlock(&v->gate);return rc;}
static int original_parameters(SeOriginalReverb64*v,void*parameters,uint32_t bytes,int set){if(!v||!parameters||bytes!=52||!v->locked)return SE_TARGET;pthread_mutex_lock(&v->gate);if(set)memcpy(v->data+0x400,parameters,52);uint64_t a[]={VM_DATA+0x400,52};int rc=vm_method(v,v->parameters,set?3:4,a,2,NULL);if(!rc&&!set)memcpy(parameters,v->data+0x400,52);pthread_mutex_unlock(&v->gate);return rc;}
static void wave(uint8_t*p,uint32_t channels,uint32_t rate){uint16_t tag=3,bits=32,align=(uint16_t)(channels*4),extra=0,ch=(uint16_t)channels;uint32_t average=rate*channels*4;memcpy(p,&tag,2);memcpy(p+2,&ch,2);memcpy(p+4,&rate,4);memcpy(p+8,&average,4);memcpy(p+12,&align,2);memcpy(p+14,&bits,2);memcpy(p+16,&extra,2);}
static int original_lock(SeOriginalReverb64*v,uint32_t rate,uint32_t in,uint32_t out,uint32_t frames,uint32_t*hr){if(!v||!hr||v->locked||!frames||frames>VM_MAX_FRAMES||in<1||in>2||(out!=in&&out!=6)||rate<20000||rate>48000)return SE_TARGET;pthread_mutex_lock(&v->gate);wave(v->data+0x100, in,rate);wave(v->data+0x140,out,rate);se_store(&v->cpu,VM_DATA+0x200,VM_DATA+0x100,8);se_store(&v->cpu,VM_DATA+0x208,frames,4);se_store(&v->cpu,VM_DATA+0x220,VM_DATA+0x140,8);se_store(&v->cpu,VM_DATA+0x228,frames,4);uint64_t a[]={1,VM_DATA+0x200,1,VM_DATA+0x220},r=0;int rc=vm_method(v,v->object,8,a,4,&r);if(!rc&&!r){v->locked=1;v->channels=in;v->output_channels=out;v->max_frames=frames;}*hr=(uint32_t)r;pthread_mutex_unlock(&v->gate);return rc;}
static int original_unlock(SeOriginalReverb64*v){if(!v||!v->locked)return SE_TARGET;pthread_mutex_lock(&v->gate);int rc=vm_method(v,v->object,9,NULL,0,NULL);if(!rc)v->locked=0;pthread_mutex_unlock(&v->gate);return rc;}
static int original_reset(SeOriginalReverb64*v){if(!v)return SE_TARGET;pthread_mutex_lock(&v->gate);int rc=vm_method(v,v->object,7,NULL,0,NULL);pthread_mutex_unlock(&v->gate);return rc;}
static int original_process(SeOriginalReverb64*v,const float*in,float*out,uint32_t frames,uint32_t flags,uint32_t enabled,uint32_t*out_flags,uint32_t*out_frames){if(!v||!in||!out||!out_flags||!out_frames||!v->locked||frames>v->max_frames||flags>1)return SE_TARGET;pthread_mutex_lock(&v->gate);memcpy(v->data+0x1000,in,(size_t)frames*v->channels*4);memcpy(v->data+0x20000,out,(size_t)frames*v->output_channels*4);se_store(&v->cpu,VM_DATA+0x300,VM_DATA+0x1000,8);se_store(&v->cpu,VM_DATA+0x308,flags,4);se_store(&v->cpu,VM_DATA+0x30c,frames,4);se_store(&v->cpu,VM_DATA+0x320,VM_DATA+0x20000,8);se_store(&v->cpu,VM_DATA+0x328,*out_flags,4);se_store(&v->cpu,VM_DATA+0x32c,*out_frames,4);uint64_t a[]={1,VM_DATA+0x300,1,VM_DATA+0x320,enabled};int rc=vm_method(v,v->object,10,a,5,NULL);if(!rc){memcpy(out,v->data+0x20000,(size_t)frames*v->output_channels*4);*out_flags=(uint32_t)se_load(&v->cpu,VM_DATA+0x328,4);*out_frames=(uint32_t)se_load(&v->cpu,VM_DATA+0x32c,4);}pthread_mutex_unlock(&v->gate);return rc;}
static int original_frames(SeOriginalReverb64*v,uint32_t method,uint32_t frames,uint32_t*out){if(!v||!out||(method!=11&&method!=12))return SE_TARGET;pthread_mutex_lock(&v->gate);uint64_t a=frames,r=0;int rc=vm_method(v,v->object,method,&a,1,&r);*out=(uint32_t)r;pthread_mutex_unlock(&v->gate);return rc;}
const SeOriginalReverbOps64*se_original_reverb_ops64(void){static const SeOriginalReverbOps64 ops={SE_ORIGINAL_REVERB_ABI64,sizeof(SeOriginalReverbOps64),original_create,original_destroy,original_registration,original_initialize,original_parameters,original_lock,original_unlock,original_reset,original_process,original_frames};return &ops;}
