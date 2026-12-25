#define SE64_BRIDGE_NO_THREAD_SHADOW64 1 /* R21 se64-opus-cpumain: this TU never writes static __thread se_shadow_active64; c->platform_context still checked */
#include "bridge_ptr64.h" /* R21 se64-opus-bridgeptr2: must precede runtime.h */
#include "guest_bridge_api.h"
#include "guest_bridge.hpp"
#include <new>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
/* Added (iOS): the background pause. iOS refuses GPU work from an app in the background (Metal fails the
 * command buffers, MoltenVK reports VK_ERROR_DEVICE_LOST and DXVK cannot go on), so while the app is away
 * no guest D3D11 call may run: every entry below that does D3D11 work passes this gate first. The app's
 * main thread (ios/driver/ios_driver_main.c, an SDL event watch on SDL_APP_WILLENTERBACKGROUND) calls
 * se_d3d11_ios_background64(1): it closes the gate, waits until no call is inside the bridge, then waits
 * for the GPU to go idle (an event query on the immediate context, flushed: everything the game sent
 * before it has finished on the GPU, its Presents included). Calls arriving meanwhile wait at the gate,
 * the render thread at its next Present, so the game stops drawing. se_d3d11_ios_background64(0) on
 * SDL_APP_DIDENTERFOREGROUND opens it again. The gate is one atomic add and load per call (seq_cst on
 * both sides, so a call either sees it closed or is counted). Bounded waits: if a call does not come
 * back in time (it could be waiting for the main queue, e.g. surface creation), the GPU wait is skipped
 * and that is logged; the calls still stop at the gate. What the game sees: its calls take longer. */
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
static std::atomic<int> se_ios_bg_on64{0},se_ios_bg_inflight64{0};
static std::mutex se_ios_bg_mu64;
static std::condition_variable se_ios_bg_cv64;
static std::atomic<SeD3D11GuestProvider*> se_ios_provider64{nullptr};
struct SeIosGate64{
 SeIosGate64(){
  for(;;){
   se_ios_bg_inflight64.fetch_add(1,std::memory_order_seq_cst);
   if(__builtin_expect(!se_ios_bg_on64.load(std::memory_order_seq_cst),1))return;
   se_ios_bg_inflight64.fetch_sub(1,std::memory_order_seq_cst);
   std::unique_lock<std::mutex> l(se_ios_bg_mu64);
   se_ios_bg_cv64.wait(l,[]{return !se_ios_bg_on64.load(std::memory_order_seq_cst);});
  }
 }
 ~SeIosGate64(){se_ios_bg_inflight64.fetch_sub(1,std::memory_order_seq_cst);}
 SeIosGate64(const SeIosGate64&)=delete;
};
#define SE_IOS_GATE64 SeIosGate64 se_ios_gate64_
#else
#define SE_IOS_GATE64 do{}while(0)
#endif
struct SeD3D11GuestProvider {SeD3D11GuestBridge bridge;explicit SeD3D11GuestProvider(uint64_t base):bridge(base){}};
/* R21 se64-glm-d3dcost1 census (SE64_D3D11_PROF=1): every embedding creates one provider; when
 * its census is armed, remember it and dump the table once at process exit so a device run
 * captures the per-method counts+ns in its driver log with NO driver rebuild. */
static SeD3D11GuestProvider*se_d3d11_prof_provider64;
static void se_d3d11_prof_atexit64(void){if(se_d3d11_prof_provider64)se_d3d11_prof_provider64->bridge.prof_report(stderr);}
/* R21 se64-opus-ptrfast: install the driver's region-gate reader ops (bridge_ptr64.h). 0 = installed,
 * -1 = refused (NULL op or the bridge already used a gate: pairing must never mix implementations). */
extern "C" __attribute__((visibility("default"))) int se64_d3d11_bridge_set_gate_ops64(SeBridgeGateOp64 rd,SeBridgeGateOp64 un){
 if(!rd||!un||__atomic_load_n(&se_bridge_gate_ops_frozen64,__ATOMIC_RELAXED))return -1;
 __atomic_store_n(&se_bridge_gate_rd_op64,rd,__ATOMIC_RELAXED);__atomic_store_n(&se_bridge_gate_un_op64,un,__ATOMIC_RELAXED);return 0;}
static int se_d3d11_cpumain_resolved64;
static inline void se_d3d11_cpumain_init64(void){
 if(__builtin_expect(__atomic_load_n(&se_d3d11_cpumain_resolved64,__ATOMIC_RELAXED),1))return;
 const char*e=std::getenv("SE64_BRIDGE_CPUMAIN_OFF");
 const int off=((e&&e[0]=='1'&&!e[1])||se_d3d11_run_switch64("se64.cpumainoff"))?1:0;
 __atomic_store_n(&se_bridge_cpumain_off64,off,__ATOMIC_RELAXED);
 if(!__atomic_exchange_n(&se_d3d11_cpumain_resolved64,1,__ATOMIC_RELAXED))
  std::fprintf(stderr,"d3d11 control cpumain=%d (1 fast 0 off)\n",off?0:1);
}
extern "C" SeD3D11GuestProvider*se_d3d11_provider_new(uint64_t base){se_d3d11_cpumain_init64();SeD3D11GuestProvider*p=new(std::nothrow)SeD3D11GuestProvider(base);
#if defined(__APPLE__) && TARGET_OS_IPHONE
 if(p)se_ios_provider64.store(p,std::memory_order_release); /* Added (iOS): the background pause's device */
#endif
 if(p&&p->bridge.prof_armed()){se_d3d11_prof_provider64=p;std::atexit(se_d3d11_prof_atexit64);}return p;}
extern "C" void se_d3d11_provider_destroy(SeD3D11GuestProvider*p){
#if defined(__APPLE__) && TARGET_OS_IPHONE
 {SeD3D11GuestProvider*e=p;se_ios_provider64.compare_exchange_strong(e,nullptr);}
#endif
 if(p&&se_d3d11_prof_provider64==p)se_d3d11_prof_provider64=nullptr;delete p;}
extern "C" int se_d3d11_provider_set_mapping(SeD3D11GuestProvider*p,const SeD3D11GuestMapping*m){return p&&m?p->bridge.set_mapping(*m):SE_TARGET;}
extern "C" int se_d3d11_provider_initialize(SeCpu*c,SeD3D11GuestProvider*p){SE_IOS_GATE64;if(!c)return SE_TARGET;return p?p->bridge.initialize(c):(c->error=SE_TARGET);}
extern "C" int se_d3d11_provider_live(const SeD3D11GuestProvider*p){return p&&p->bridge.live();}
extern "C" int se_d3d11_create_device_import(SeCpu*c,SeD3D11GuestProvider*p){SE_IOS_GATE64;if(!c)return SE_TARGET;return p?p->bridge.create_device(c):(c->error=SE_TARGET);}
extern "C" int se_d3d11_create_swapchain_import(SeCpu*c,SeD3D11GuestProvider*p,void*adapter,uint64_t guest_adapter,void*window,uint64_t guest_window){SE_IOS_GATE64;if(!c)return SE_TARGET;return p?p->bridge.create_swapchain(c,adapter,guest_adapter,window,guest_window):(c->error=SE_TARGET);}
extern "C" int se_d3d11_guest_dispatch(SeCpu*c,SeD3D11GuestProvider*p,uint64_t thunk){SE_IOS_GATE64;if(!c)return SE_TARGET;return p?p->bridge.dispatch(c,thunk):(c->error=SE_TARGET);}
/* R21 se64-opus-libcdiet: the turn-free route's cls-1 dispatch (called under bridge_lock, after it - the
 * existing bridge_lock -> region_gate order). Armed by SE64_D3D11_GATE_SCOPE=1 or the run-dir switch file
 * se64.gatescope (resolved once): one rdlock pair per call instead of one per guest access. Off: exactly
 * se_d3d11_guest_dispatch. Only for calls that write no registry state (the route's cls 1 law: registry
 * writers hold the turn and the region_gate write lock, which this thread never requests inside). */
static int se_d3d11_gate_scope_armed64=-1;
/* R21 se64-bridgefast (bf): lean fast lane switch - run-dir file se64.bfl or SE64_BRIDGE_BFL=1; absent =
 * the unchanged scoped dispatch. Re-polled every 2^18 scoped calls (the callers hold the driver's
 * bridge_lock, like the fast2 poll), published relaxed (a stale value only delays the toggle). Only
 * effective inside a gate scope this call entered (g != NULL): the lane's se_ptr calls then run the
 * identical in-scope lookups dispatch_body would run. */
static int se_d3d11_bfl_state64=-1;
static unsigned se_d3d11_bfl_poll64;
static int se_d3d11_bfl_probe64(void){const char*e=std::getenv("SE64_BRIDGE_BFL");return ((e&&e[0]=='1'&&!e[1])||se_d3d11_run_switch64("se64.bfl"))?1:0;}
__attribute__((noinline,cold)) static int se_d3d11_bfl_repoll64(int v){
 const int n=se_d3d11_bfl_probe64();
 if(n!=v){__atomic_store_n(&se_d3d11_bfl_state64,n,__ATOMIC_RELAXED);std::fprintf(stderr,"d3d11 control bridge_bfl=%d (1 lean fast lane, 0 dispatch_body)\n",n);}
 return n;
}
static inline int se_d3d11_bfl_on64(void){
 const int v=__atomic_load_n(&se_d3d11_bfl_state64,__ATOMIC_RELAXED);
 if(__builtin_expect(v<0||!(++se_d3d11_bfl_poll64&((1u<<18)-1u)),0))return se_d3d11_bfl_repoll64(v);
 return v;
}
extern "C" int se_d3d11_bfl_enabled64(void){return __atomic_load_n(&se_d3d11_bfl_state64,__ATOMIC_RELAXED)>0;} /* diagnostics/contracts */
extern "C" int se_d3d11_guest_dispatch_scoped64(SeCpu*c,SeD3D11GuestProvider*p,uint64_t thunk){SE_IOS_GATE64;
 if(!c)return SE_TARGET;
 if(!p)return c->error=SE_TARGET;
 int a=__atomic_load_n(&se_d3d11_gate_scope_armed64,__ATOMIC_RELAXED);
 if(__builtin_expect(a<0,0)){const char*v=std::getenv("SE64_D3D11_GATE_SCOPE");a=(v&&v[0]=='1'&&!v[1])||se_d3d11_run_switch64("se64.gatescope");__atomic_store_n(&se_d3d11_gate_scope_armed64,a,__ATOMIC_RELAXED);}
 if(!a)return p->bridge.dispatch(c,thunk);
 pthread_rwlock_t*g=se_bridge_gate_scope_enter64(c);
 int rc;
 if(g&&se_d3d11_bfl_on64()>0){rc=p->bridge.bfl_serve(c,thunk);if(rc==SE64_BFL_DECLINE)rc=p->bridge.dispatch(c,thunk);} /*BF:LANE*/
 else rc=p->bridge.dispatch(c,thunk);
 se_bridge_gate_scope_exit64(g);
 return rc;
}
/* R21 se64-d3ddirect (dd) + se64-ddcls3 (dd3): the direct-path bridge lane. Called ONLY by the driver lane
 * (dd_driver64.h) under the driver's bridge_lock, outside any gate scope, with the identity windows it validated.
 * se_d3d11_dd_serve2_64 uses the dd3 SeDdWin64 layout (8 windows + rw_mask + carry[10]). The legacy symbol
 * se_d3d11_dd_serve64 is retained as a fail-closed stub so an older driver never misreads the extended struct. */
extern "C" __attribute__((visibility("default"))) int se_d3d11_dd_serve64(SeCpu*c,SeD3D11GuestProvider*p,uint64_t thunk,SeDdWin64*w){
 (void)c;(void)p;(void)thunk;(void)w;return SE64_DD_DECLINE;
}
extern "C" __attribute__((visibility("default"))) int se_d3d11_dd_serve2_64(SeCpu*c,SeD3D11GuestProvider*p,uint64_t thunk,SeDdWin64*w){SE_IOS_GATE64;
 if(__builtin_expect(!c||!p||!w,0))return SE64_DD_DECLINE;
 return p->bridge.dd_serve(c,thunk,w);
}
/* Wave 11: direct pre-decoded slot entry in (this, c, slot, w) order with dd_serve_slot inlined (0 trampoline, 0 target re-decode). */
extern "C" __attribute__((visibility("default"))) int se_d3d11_dd_serve3_64(SeD3D11GuestProvider*p,SeCpu*c,unsigned slot,SeDdWin64*w){SE_IOS_GATE64;
 if(__builtin_expect(!p||!c||!w||slot>=128u,0))return SE64_DD_DECLINE;
 return p->bridge.dd_serve_slot<false>(c,slot,w);
}
/* Wave 20+51: CALL-form direct slot entry (shrink-wrapped zero-spill front dispatching Map/Unmap/Batch via tail calls). */
extern "C" __attribute__((visibility("default"))) int se_d3d11_dd_serve4_64(SeD3D11GuestProvider*p,SeCpu*c,unsigned slot,SeDdWin64*w){SE_IOS_GATE64;
 if(__builtin_expect(!p||!c||!w||slot>=128u,0))return SE64_DD_DECLINE;
 return p->bridge.dd_serve_direct4(c,slot,w);
}
/* Wave 51 (bfdd27): Dedicated zero-wrapper direct batch entry (0 slot switch, 0 jump table, 0 callee-save spills). */
extern "C" __attribute__((visibility("default"))) int se_d3d11_dd_serve_batch_64(SeD3D11GuestProvider*p,SeCpu*c,SeDdWin64*w){SE_IOS_GATE64;
 if(__builtin_expect(!p||!c||!w,0))return SE64_DD_DECLINE;
 return p->bridge.dd_serve_batch_direct(c,w);
}
#ifdef SE64_BRIDGEFAST2_CROSSCHECK64
extern "C" unsigned long long se_d3d11_fast2_crosschecks64(void){std::fprintf(stderr,"fast2 takeover cases=%llu\n",se_bridgefast2_takeover_cases64);return se_bridgefast2_crosschecks64;}
#endif
extern "C" void se_d3d11_prof_report64(SeD3D11GuestProvider*p){if(p)p->bridge.prof_report(stderr);}
extern "C" int se_d3d11_prof_armed64(const SeD3D11GuestProvider*p){return p&&p->bridge.prof_armed();}
extern "C" int se_d3d11_fast_flags64(const SeD3D11GuestProvider*p){return p?p->bridge.fast_flags():0;} /* hotpath3: bit0 fastobj (a)(c)(d), bit1 fastdisp memo */
/* R21 se64-glm-d3dtf2/d3dtf4/d3dtf5: turn-free Map/Unmap fast path wrappers (see guest_bridge_api.h).
 * d3dtf4: tf_probe64 is the LOCK-FREE guest-argument precheck - the driver route calls it before
 * it takes the bridge mutex, so a Map the fast path can never serve costs two register reads.
 * d3dtf5: tf_unmap64 returns 1 = clean DECLINE (the serve-side re-verify raced away; no state
 * touched) - the route falls back to the unchanged turn-bound body instead of stopping. */
/* R21 se64-opus-bridgefast2 (run-dir switch se64.bridgefast2 or SE64_BRIDGE_FAST2=1; absent = the
 * unchanged per-access path): the turn-free Map/Unmap route's lean call holds this CPU's
 * region gate as a READER for the whole call (the libcdiet gate scope, bridge_ptr64.h), so the
 * ~10-15 guest accesses of one Map (Win64 args, out-param probe, out stores, finish's return pop)
 * cost one rdlock/unlock pair instead of one pair each (HOST census: Map 9 -> 1, Unmap 4 -> 1). Law: every descriptor read still happens
 * under the same rdlock, only held across the call - every outcome is one of the interleavings the
 * per-access form allowed (a registry writer between two accesses of one call is ordered after the
 * call). No registry writer can be requested inside: tf_lean runs no mapping
 * callback (and any se_gate_yield64 callback drops the scope exactly as in the scoped dispatch).
 * Lock order: tf_lean is entered under the driver's bridge_lock, then the gate (the scoped
 * dispatch's order). With fast2 on, tf_lean also uses the one-pass window serve (tf_map_lean2).
 * The switch is re-polled every 2^18 tf_lean calls (bridge mutex held) and published relaxed. */
static int se_d3d11_fast2_state64=-1; /* -1 unknown, 0 off, 1 on (relaxed: a stale value only delays the toggle) */
static unsigned se_d3d11_fast2_poll64; /* only touched under the driver's bridge_lock (tf_lean) */
static int se_d3d11_fast2_probe64(void){const char*e=std::getenv("SE64_BRIDGE_FAST2");return ((e&&e[0]=='1'&&!e[1])||se_d3d11_run_switch64("se64.bridgefast2"))?1:0;}
static inline int se_d3d11_fast2_on64(void){
 int v=__atomic_load_n(&se_d3d11_fast2_state64,__ATOMIC_RELAXED);
 if(__builtin_expect(v<0,0)){v=se_d3d11_fast2_probe64();__atomic_store_n(&se_d3d11_fast2_state64,v,__ATOMIC_RELAXED);std::fprintf(stderr,"d3d11 control bridge_fast2=%d\n",v);}
 return v;
}
/* R21 se64-opus-bridgediet3 (run-dir switch se64.mapfuse or SE64_BRIDGE_MAPFUSE=1; absent = unchanged):
 * the bridgefast2 lean Map serve elides the per-access region lookups it has already resolved under the
 * held gate scope (guest_bridge.hpp MapFuse64). Only effective with se64.bridgefast2 on; polled with it. */
static int se_d3d11_mapfuse_state64=-1;
static int se_d3d11_mapfuse_probe64(void){const char*e=std::getenv("SE64_BRIDGE_MAPFUSE");return ((e&&e[0]=='1'&&!e[1])||se_d3d11_run_switch64("se64.mapfuse"))?1:0;}
static inline int se_d3d11_mapfuse_on64(void){
 int v=__atomic_load_n(&se_d3d11_mapfuse_state64,__ATOMIC_RELAXED);
 if(__builtin_expect(v<0,0)){v=se_d3d11_mapfuse_probe64();__atomic_store_n(&se_d3d11_mapfuse_state64,v,__ATOMIC_RELAXED);std::fprintf(stderr,"d3d11 control bridge_mapfuse=%d\n",v);}
 return v;
}
extern "C" int se_d3d11_mapfuse_enabled64(void){return se_d3d11_mapfuse_on64();} /* diagnostics */
static inline void se_d3d11_fast2_poll_locked64(void){
 if(__builtin_expect(!(++se_d3d11_fast2_poll64&((1u<<18)-1u)),0)){const int n=se_d3d11_fast2_probe64();
  if(n!=__atomic_load_n(&se_d3d11_fast2_state64,__ATOMIC_RELAXED)){__atomic_store_n(&se_d3d11_fast2_state64,n,__ATOMIC_RELAXED);std::fprintf(stderr,"d3d11 control bridge_fast2=%d\n",n);}
  const int m=se_d3d11_mapfuse_probe64(); /* bridgediet3 */
  if(m!=__atomic_load_n(&se_d3d11_mapfuse_state64,__ATOMIC_RELAXED)){__atomic_store_n(&se_d3d11_mapfuse_state64,m,__ATOMIC_RELAXED);std::fprintf(stderr,"d3d11 control bridge_mapfuse=%d\n",m);}}
}
extern "C" int se_d3d11_fast2_enabled64(void){return se_d3d11_fast2_on64();} /* diagnostics */
static int se_d3d11_framecopy4_state64=-1;
extern "C" int se_d3d11_framecopy4_enabled64(void){ /* offscreen_swapchain.hpp observation ring rate (Present path) */
 int v=__atomic_load_n(&se_d3d11_framecopy4_state64,__ATOMIC_RELAXED);
 if(__builtin_expect(v<0,0)){const char*e=std::getenv("SE64_FRAME_COPY4");v=((e&&e[0]=='1'&&!e[1])||se_d3d11_run_switch64("se64.framecopy4"))?1:0;
  __atomic_store_n(&se_d3d11_framecopy4_state64,v,__ATOMIC_RELAXED);std::fprintf(stderr,"d3d11 control frame_copy4=%d\n",v);}
 return v;
}
extern "C" int se_d3d11_tf_probe64(SeCpu*c,SeD3D11GuestProvider*p,uint64_t thunk){SE_IOS_GATE64;return c&&p?p->bridge.tf_probe(c,thunk):0;} /* NOT scoped: a Map probe reads 2 stack args (args 2/3 are registers), an Unmap probe none - a scope would be net zero */
extern "C" int se_d3d11_tf_admit64(SeCpu*c,SeD3D11GuestProvider*p,uint64_t thunk){SE_IOS_GATE64;return c&&p?p->bridge.tf_admit(c,thunk):0;}
extern "C" int se_d3d11_tf_unmap64(SeCpu*c,SeD3D11GuestProvider*p,uint64_t thunk){SE_IOS_GATE64;(void)thunk;if(!c)return SE_TARGET;return p?p->bridge.tf_unmap(c):(c->error=SE_TARGET);}
extern "C" int se_d3d11_tf_map64(SeCpu*c,SeD3D11GuestProvider*p,uint64_t thunk,uint64_t carry[10],int*outcome){SE_IOS_GATE64;if(!c||!outcome)return SE_TARGET;return p?p->bridge.tf_map(c,thunk,carry,outcome):(c->error=SE_TARGET);}
extern "C" int se_d3d11_tf_lean64(SeCpu*c,SeD3D11GuestProvider*p,uint64_t thunk,uint64_t carry[10],int*outcome,int*kind){SE_IOS_GATE64;
 if(!c||!outcome||!kind)return SE_TARGET;if(!p){*outcome=2;*kind=0;return c->error=SE_TARGET;}
 se_d3d11_fast2_poll_locked64();
 if(!se_d3d11_fast2_on64())return p->bridge.tf_lean(c,thunk,carry,outcome,kind); /* bridgefast1 */
 pthread_rwlock_t*g=se_bridge_gate_scope_enter64(c); /*BF2:LEAN_ENTER*/ /* bridgefast2: one reader section per call */
 const int r=p->bridge.tf_lean(c,thunk,carry,outcome,kind,true,se_d3d11_mapfuse_on64()!=0); /*BF2:LEAN_CALL*/ /* bridgediet3: + se64.mapfuse */ /* + the one-pass window serve */
 se_bridge_gate_scope_exit64(g); /*BF2:LEAN_EXIT*/
 return r;
}
extern "C" int se_d3d11_tf_map_complete64(SeCpu*c,SeD3D11GuestProvider*p,uint64_t carry[10]){SE_IOS_GATE64;if(!c)return SE_TARGET;return p?p->bridge.tf_map_complete(c,carry):(c->error=SE_TARGET);}

#ifdef SE64_D3D11_PROBE_READBACK
extern "C" int se_d3d11_probe_texture2d_bc1_mip_bytes(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t mip,const uint8_t*expected,uint32_t count){return c&&p&&p->bridge.probe_texture2d_bc1_mip_bytes(c,guest,mip,expected,count);}
extern "C" int se_d3d11_probe_texture_bc_subresource_bytes(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t mip,uint32_t layer,const uint8_t*expected,uint32_t count){return c&&p&&p->bridge.probe_texture_bc_subresource_bytes(c,guest,mip,layer,expected,count);}
extern "C" int se_d3d11_probe_pipeline(SeCpu*c,SeD3D11GuestProvider*p,unsigned which,uint32_t value,uint64_t guest,uint32_t*extra){return c&&p&&p->bridge.probe_pipeline(c,which,value,guest,extra);}
extern "C" int se_d3d11_probe_om_targets(SeCpu*c,SeD3D11GuestProvider*p,const uint64_t*rtv,uint32_t count,uint64_t dsv){return c&&p&&p->bridge.probe_om_targets(c,rtv,count,dsv);}
extern "C" int se_d3d11_probe_dsv_texel(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,float*depth,uint32_t*stencil){return c&&p&&p->bridge.probe_dsv_texel(c,guest,depth,stencil);}
extern "C" int se_d3d11_probe_texture2d_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t desc[11]){return c&&p&&p->bridge.probe_texture2d_description(c,guest,desc);}
extern "C" int se_d3d11_probe_texture1d_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t desc[8]){return c&&p&&p->bridge.probe_texture1d_description(c,guest,desc);}
extern "C" int se_d3d11_probe_texture1d_bytes(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,const uint8_t*expected,uint32_t bytes){return c&&p&&p->bridge.probe_texture1d_bytes(c,guest,expected,bytes);}
extern "C" int se_d3d11_probe_texture_upload_bytes(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t sub,const uint8_t*expected,uint32_t bytes){return c&&p&&p->bridge.probe_texture_upload_bytes(c,guest,sub,expected,bytes);}
extern "C" int se_d3d11_probe_frame_latency(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t*latency){return c&&p&&p->bridge.probe_frame_latency(c,guest,latency);}
extern "C" int se_d3d11_probe_query_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t description[3]){return c&&p&&p->bridge.probe_query_description(c,guest,description);}
extern "C" int se_d3d11_probe_buffer_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t description[6]){return c&&p&&p->bridge.probe_buffer_description(c,guest,description);}
extern "C" int se_d3d11_probe_rasterizer_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t description[10]){return c&&p&&p->bridge.probe_rasterizer_description(c,guest,description);}
extern "C" int se_d3d11_probe_depth_state_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t description[13]){return c&&p&&p->bridge.probe_depth_state_description(c,guest,description);}
extern "C" int se_d3d11_probe_blend_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t description[66]){return c&&p&&p->bridge.probe_blend_description(c,guest,description);}
extern "C" int se_d3d11_probe_sampler_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t description[13]){return c&&p&&p->bridge.probe_sampler_description(c,guest,description);}
extern "C" int se_d3d11_probe_rtv_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t desc[5]){return c&&p&&p->bridge.probe_rtv_description(c,guest,desc);}
extern "C" int se_d3d11_probe_uav_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t desc[5]){return c&&p&&p->bridge.probe_uav_description(c,guest,desc);}
extern "C" int se_d3d11_probe_dsv_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t description[6]){return c&&p&&p->bridge.probe_dsv_description(c,guest,description);}
extern "C" int se_d3d11_probe_srv_description(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t description[6]){return c&&p&&p->bridge.probe_srv_description(c,guest,description);}
extern "C" int se_d3d11_probe_swapchain_present(SeD3D11GuestProvider*p,void*window,uint32_t width,uint32_t height){return p&&p->bridge.probe_swapchain_present(window,width,height);}
extern "C" int se_d3d11_probe_backbuffer_color(SeD3D11GuestProvider*p,const uint8_t color[4]){return p&&p->bridge.probe_backbuffer_color(color);}
extern "C" int se_d3d11_probe_texture_pixels(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,const uint8_t*rgba,uint32_t bytes){return c&&p&&p->bridge.probe_texture_pixels(c,guest,rgba,bytes);}
extern "C" int se_d3d11_probe_texture_subresource_pixels(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t mip,uint32_t layer,const uint8_t*pixels,uint32_t bytes){return c&&p&&p->bridge.probe_texture_subresource_pixels(c,guest,mip,layer,pixels,bytes);}
extern "C" int se_d3d11_probe_texture_color(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,const uint8_t color[4]){return c&&p&&p->bridge.probe_texture_color(c,guest,color);}
extern "C" int se_d3d11_probe_texture_subresource_color(SeCpu*c,SeD3D11GuestProvider*p,uint64_t guest,uint32_t mip,uint32_t layer,const uint8_t color[4]){return c&&p&&p->bridge.probe_texture_color(c,guest,color,mip,layer);}
extern "C" int se_d3d11_probe_buffer_bytes(SeCpu*c,SeD3D11GuestProvider*p,uint64_t buffer,const uint8_t*expected,uint32_t bytes){return c&&p&&p->bridge.probe_buffer_bytes(c,buffer,expected,bytes);}
#endif
#ifdef SE64_D3D11_REGION_COUNT64 /* R21 se64-opus-hotpath3: contract-only census export */
extern "C" void se_d3d11_region_count64(unsigned long long out[4]){out[0]=se_d3d11_rc_covers_calls64;out[1]=se_d3d11_rc_covers_steps64;out[2]=se_d3d11_rc_exact_calls64;out[3]=se_d3d11_rc_exact_steps64;}
#endif

#if defined(__APPLE__) && TARGET_OS_IPHONE
/* Added (iOS): the background pause (see SE_IOS_GATE64). on=1: close the gate, wait for the calls inside to
 * come back (up to wait_ms), then for the GPU to go idle (up to wait_ms). on=0: open it. Returns 0 when
 * everything finished in time, 1 when there was no device yet (nothing to wait for), negative when a wait ran
 * out or the query could not be made (the gate stays closed all the same). One line to stderr each time. */
extern "C" __attribute__((visibility("default"))) int se_d3d11_ios_background64(int on,unsigned wait_ms){
 using clock=std::chrono::steady_clock;
 if(!on){
  {std::lock_guard<std::mutex> l(se_ios_bg_mu64);se_ios_bg_on64.store(0,std::memory_order_seq_cst);}
  se_ios_bg_cv64.notify_all();
  std::fprintf(stderr,"ios_background gate open\n");
  return 0;
 }
 {std::lock_guard<std::mutex> l(se_ios_bg_mu64);se_ios_bg_on64.store(1,std::memory_order_seq_cst);}
 const auto t0=clock::now(),until=t0+std::chrono::milliseconds(wait_ms);
 while(se_ios_bg_inflight64.load(std::memory_order_seq_cst)>0&&clock::now()<until)std::this_thread::sleep_for(std::chrono::microseconds(500));
 const int left=se_ios_bg_inflight64.load(std::memory_order_seq_cst);
 const long long quiet_ms=(long long)std::chrono::duration_cast<std::chrono::milliseconds>(clock::now()-t0).count();
 if(left>0){std::fprintf(stderr,"ios_background gate closed; %d call(s) still inside after %lld ms: GPU wait skipped\n",left,quiet_ms);return -1;}
 SeD3D11GuestProvider*p=se_ios_provider64.load(std::memory_order_acquire);
 ID3D11Device*d=p?p->bridge.ios_device():nullptr;
 if(!d){std::fprintf(stderr,"ios_background gate closed after %lld ms; no device yet\n",quiet_ms);return 1;}
 ID3D11DeviceContext*ctx=nullptr;d->GetImmediateContext(&ctx);
 if(!ctx){std::fprintf(stderr,"ios_background gate closed; no immediate context: GPU wait skipped\n");return -2;}
 D3D11_QUERY_DESC qd{};qd.Query=D3D11_QUERY_EVENT;ID3D11Query*q=nullptr;
 if(FAILED(d->CreateQuery(&qd,&q))||!q){ctx->Flush();ctx->Release();std::fprintf(stderr,"ios_background gate closed; no event query: flushed only\n");return -3;}
 ctx->End(q);ctx->Flush();
 const auto t1=clock::now(),until1=t1+std::chrono::milliseconds(wait_ms);
 BOOL done=FALSE;HRESULT hr;
 while((hr=ctx->GetData(q,&done,sizeof done,0))==S_FALSE&&clock::now()<until1)std::this_thread::sleep_for(std::chrono::milliseconds(1));
 q->Release();ctx->Release();
 const long long gpu_ms=(long long)std::chrono::duration_cast<std::chrono::milliseconds>(clock::now()-t1).count();
 const int idle=hr==S_OK&&done;
 std::fprintf(stderr,"ios_background gate closed after %lld ms; GPU %s after %lld ms\n",quiet_ms,idle?"idle":"NOT idle (wait ran out)",gpu_ms);
 return idle?0:-4;
}
#endif
