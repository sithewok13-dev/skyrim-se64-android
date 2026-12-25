// Bounded Win64 guest ABI -> native D3D11 device/context bootstrap.
// Guest pointers and vtables are explicit 64-bit virtual addresses. Native
// interface pointers never enter guest memory. Unimplemented COM slots stop.
#pragma once
#include <d3d11.h>
#ifdef SE64_BRIDGEFAST2_CROSSCHECK64
static unsigned long long se_bridgefast2_crosschecks64,se_bridgefast2_takeover_cases64; /* contract-only census */
#endif
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <new>
#include <memory>
#include <time.h>
#include <vector>
#include "../abi.h"
#include "guest_slots.h"
#include "guest_mapping.h"
#include "upload_storage64.hpp"
#include "map_chunks64.h"
/* se64-opus-handfix: run-dir switch file CONTENT (same path rule as se_d3d11_run_switch64); returns 1 and a NUL-terminated
 * prefix of the file when it exists. Read once at the first first-person EQUAL draw. */
static inline int se_d3d11_run_switch_text64(const char*leaf,char*buf,size_t cap){
 static const char*const names[2]={"SE64_LIVECTL_FILE","SE64_LIVECTL_FILE_ALT"};const size_t ln=std::strlen(leaf);if(ln>31||cap<2)return 0;
 for(unsigned i=0;i<2;++i){const char*p=std::getenv(names[i]);const size_t n=p?std::strlen(p):0;if(n<8||n>480||std::strcmp(p+n-8,"se64.ctl"))continue;
  char path[512];std::memcpy(path,p,n-8);std::memcpy(path+n-8,leaf,ln+1);FILE*f=std::fopen(path,"r");if(!f)continue;
  const size_t r=std::fread(buf,1,cap-1,f);std::fclose(f);buf[r]=0;return 1;}
 return 0;}
static_assert(SE_D3D11_MAP_CHUNK_PIECE==SE_D3D11_GUEST_IDENTITY_MAP_MAX_BYTES,"a map chunk must fit the driver identity-window cap");
#include "tileopt64.hpp"
#include "shadowopt64.hpp"
#include "fastdisp64.hpp"
#include "frame_capture.hpp"
#include "offscreen_swapchain.hpp"
#include "gputime64.hpp"
#include "dd64.h" /* R21 se64-d3ddirect */
#ifndef SE64_D3D11_GUEST_BRIDGE_API_H
/* Real ANativeWindow WSI registration lives in platform_se64.cpp inside the
 * native D3D11 library. The weak reference keeps the fake-provider HOST adapter
 * test linkable: without the native library the symbol stays null and the
 * android profile is an explicit stop, never an invented window. When the API
 * header was included, its strong declaration applies. */
extern "C" void* se_d3d11_android_window_begin(uint32_t width, uint32_t height) __attribute__((weak));
#endif
extern "C" int se64_dxvk_ib_vb0_draw_indexed64(
 ID3D11DeviceContext*pContext,uint32_t Flags,
 ID3D11Buffer*pIb,DXGI_FORMAT IbFormat,UINT IbOffset,
 ID3D11Buffer*pVb0,UINT Vb0Stride,UINT Vb0Offset,
 UINT IndexCount,UINT StartIndexLocation,INT BaseVertexLocation) __attribute__((weak));
extern "C" int se64_dxvk_upload_cb64(
 ID3D11DeviceContext*pContext,ID3D11Buffer*pBuffer,
 const void*pSrc,uint32_t Bytes) __attribute__((weak));
extern "C" int se64_dxvk_exec_batch64(
 ID3D11DeviceContext*pContext,const Se64DxvkCmd64*pCmds,uint32_t Count) __attribute__((weak));
class __attribute__((visibility("hidden"))) SeD3D11GuestBridge {
 struct Object {IUnknown*native=nullptr;uint32_t references=0;uint32_t bytes=0;IUnknown*parent=nullptr;unsigned role=UINT32_MAX,parent_slot=9;float min_lod=0.0f;unsigned char tf_flags=0; /* R21 d3dtf4: bit0 = a window of this buffer passed the tf eligibility (immutable D3D11_BUFFER_DESC), bit1 = WRITE_NO_OVERWRITE-legal (VB/IB geometry) */ unsigned char window_hint=0; /* R21 d3dcost1 FASTDISP: this resource's live window k+1, 0 = none (zero-init of Object{} stays "none") */ unsigned char stale_hint=0; unsigned char map_count=0; /* R21 cpumain: exact count of maps[] slots for this resource + last stale window k+1 */};
 static_assert(sizeof(Object)==40,"Object stride 40 invariant (shared with se64_present_ahb_driver64.h)");
 static_assert(offsetof(Object,native)==0,"Object::native offset 0 invariant");
 static constexpr unsigned kinds=SE_D3D11_GUEST_CAPACITY;
 static_assert(kinds>SE_D3D11_GUEST_COMPACT_START&&kinds<=65536,"fixed compact-table extent");
 static constexpr unsigned buffers=4; /* object kinds 4..7 hold concurrent ID3D11Buffer proxies */
 static constexpr uint32_t max_buffer_bytes=UINT32_C(1)<<20;
 // Bounded host copies for texture payloads and readback staging (fits 4096^2 RGBA8 + mips = 85.3 MiB and 8192^2 BC7 + mips).
 static constexpr uint64_t max_texture_transfer_bytes=UINT64_C(256)<<20;
 Object objects[kinds];
 /* Wave 10: single-cacheline hot dd_serve / dd_serve_map14 gate right after objects[kinds] (preserves offset 0 ABI). */
 uint64_t dd_ctx_guest=0;
 uint8_t dd_cfg_static=0,dd_cfg_ok=0,dd_map_ready=0,dd_chunk_win_hint=1u,dd_dedup_on=1u,dd_batch_on=1u;
 typedef int (*DdDxvkIbVb0DrawFn)(ID3D11DeviceContext*,uint32_t,ID3D11Buffer*,DXGI_FORMAT,UINT,ID3D11Buffer*,UINT,UINT,UINT,UINT,INT);
 typedef int (*DdDxvkUploadCbFn)(ID3D11DeviceContext*,ID3D11Buffer*,const void*,uint32_t);
 typedef int (*DdDxvkExecBatchFn)(ID3D11DeviceContext*,const Se64DxvkCmd64*,uint32_t);
 DdDxvkIbVb0DrawFn dd_dxvk_fused_draw=nullptr;
 DdDxvkUploadCbFn dd_dxvk_upload_cb=nullptr;
 DdDxvkExecBatchFn dd_dxvk_exec_batch=nullptr;
 /* Wave 38+49 (bfdd20+bfdd26): L1-hot direct-lane pipeline state cache (CB/Shader/Sampler/IA/RS/OM + safe PS SRV[0..15]).
  * Invalidated on prepare_slot, Release-to-zero, dispatch_body(kind==1), ClearState, live toggle;
  * ps_srv_valid is additionally cleared on OMSetRenderTargets (case 33), ClearRTV/ClearDSV (50/53), and tileopt hazard flush. */
 struct DdStateCache {
  uint32_t vs_cb_valid=0,ps_cb_valid=0,ps_smp_valid=0,vs_smp_valid=0,scalar_valid=0,ps_srv_valid=0;
  uint32_t topo=0,ib_fmt=0,ib_off=0,vb0_stride=0,vb0_off=0,blend_mask=0,ds_ref=0;
  uint32_t blend_factor_bits[4]{};
  int32_t sc_rect[4]{};
  uint32_t cb_gen=1u;
  uint64_t vs_cb[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT]{};
  uint64_t ps_cb[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT]{};
  uint64_t ps_smp[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT]{};
  uint64_t vs_smp[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT]{};
  uint64_t ps_srv[16]{};
  uint64_t vs_sh=0,ps_sh=0,il=0,rs=0,ib=0,vb0=0,blend=0,ds=0;
  struct CbEntry {
   uint32_t gen=0,resource=0,bytes=0,is_zero=0;
   uint8_t data[640]{};
  };
  CbEntry cb_cache[64]{};
  inline __attribute__((always_inline)) void invalidate_cb(unsigned resource){
   CbEntry&e=cb_cache[resource&63u];
   if(e.resource==(uint32_t)resource)e.gen=0u;
  }
  inline __attribute__((always_inline)) void invalidate(){
   vs_cb_valid=0;ps_cb_valid=0;ps_smp_valid=0;vs_smp_valid=0;scalar_valid=0;ps_srv_valid=0;
   if(++cb_gen==0u){cb_gen=1u;for(unsigned i=0u;i<64u;++i)cb_cache[i].gen=0u;}
  }
 } dd_cache{};
 /* R21 bootload: opt-in O(1) COM identity index, O(1) pin counts, O(1) free-slot cursor and O(1)
  * quarantine marks (SE64_D3D11_FAST_ADOPT=1 or run-dir switch se64.fastadopt; default OFF = 100%
  * unchanged legacy linear scan). Backward-shift open addressing guarantees zero tombstones over
  * multi-hour sessions; slot selection order and COM identity semantics match legacy bit-for-bit.
  * Sidecar AdoptMeta[] keeps Object at its ABI-frozen 40-byte stride (zero RAM when fastadopt=0). */
 static constexpr unsigned adopt_cap=131072u;
 static_assert((adopt_cap&(adopt_cap-1u))==0&&adopt_cap>=kinds*2u,"power-of-two <=50% load factor");
 struct AdoptBucket {IUnknown*canon=nullptr;uint32_t slot=0;};
 struct AdoptMeta {IUnknown*canon=nullptr;uint32_t child_pins=0;unsigned char indexed=0,parent_pinned=0;};
 bool fastadopt=false;
 std::unique_ptr<AdoptBucket[]> adopt_buckets;
 std::unique_ptr<uint8_t[]> recent_marks;
 std::unique_ptr<AdoptMeta[]> adopt_meta;
 unsigned free_hint=12u,last_reserved=UINT32_MAX;
 static constexpr const char*fastadopt_option64(){return "SE64_D3D11_FAST_ADOPT";}
 static uint32_t adopt_hash(IUnknown*p){
  uint64_t x=(uint64_t)(uintptr_t)p;
  x^=x>>33;x*=UINT64_C(0xff51afd7ed558ccd);
  x^=x>>33;x*=UINT64_C(0xc4ceb9fe1a85ec53);
  x^=x>>33;return (uint32_t)(x&(adopt_cap-1u));
 }
 static IUnknown*canonical_unknown(IUnknown*p){
  if(!p)return nullptr;
  IUnknown*iu=nullptr;
  HRESULT hr=p->QueryInterface(__uuidof(IUnknown),reinterpret_cast<void**>(&iu));
  if(FAILED(hr)||!iu){if(iu)iu->Release();return nullptr;}
  iu->Release();return iu;
 }
 void adopt_index_remove(unsigned slot){
  if(!fastadopt||!adopt_buckets||!adopt_meta||slot>=kinds||!adopt_meta[slot].indexed)return;
  IUnknown*key=adopt_meta[slot].canon;
  unsigned h=adopt_hash(key);
  for(unsigned probe=0;probe<adopt_cap;++probe){
   if(!adopt_buckets[h].canon)break;
   if(adopt_buckets[h].canon==key&&adopt_buckets[h].slot==slot){
    unsigned hole=h,cur=(hole+1u)&(adopt_cap-1u);
    while(adopt_buckets[cur].canon){
     unsigned ideal=adopt_hash(adopt_buckets[cur].canon);
     if(((cur-ideal)&(adopt_cap-1u))>=((cur-hole)&(adopt_cap-1u))){
      adopt_buckets[hole]=adopt_buckets[cur];hole=cur;
     }
     cur=(cur+1u)&(adopt_cap-1u);
    }
    adopt_buckets[hole]=AdoptBucket{};
    adopt_meta[slot].canon=nullptr;adopt_meta[slot].indexed=0;return;
   }
   h=(h+1u)&(adopt_cap-1u);
  }
  adopt_meta[slot].canon=nullptr;adopt_meta[slot].indexed=0;
 }
 void adopt_index_insert(unsigned slot,IUnknown*canon){
  if(!fastadopt||!adopt_buckets||!adopt_meta||slot<4u||slot>=kinds||!canon)return;
  if(adopt_meta[slot].indexed)adopt_index_remove(slot);
  unsigned h=adopt_hash(canon);
  while(adopt_buckets[h].canon)h=(h+1u)&(adopt_cap-1u);
  adopt_buckets[h]={canon,slot};adopt_meta[slot].canon=canon;adopt_meta[slot].indexed=1;
 }
 void register_slot_identity(unsigned slot){
  if(!fastadopt||slot<4u||slot>=kinds||!objects[slot].native)return;
  IUnknown*c=canonical_unknown(objects[slot].native);
  if(c)adopt_index_insert(slot,c);
 }
 void detach_parent(unsigned slot){
  if(!fastadopt||!adopt_meta||slot>=kinds||!adopt_meta[slot].parent_pinned)return;
  unsigned ps=objects[slot].parent_slot;adopt_meta[slot].parent_pinned=0;
  objects[slot].parent=nullptr;objects[slot].parent_slot=0;
  if(ps<kinds&&adopt_meta[ps].child_pins>0){
   --adopt_meta[ps].child_pins;
   if(!objects[ps].references&&!is_pinned_slot(ps)){
    adopt_index_remove(ps);
    objects[ps].native=nullptr;
    if(ps>=12u&&ps<free_hint)free_hint=ps;
   }
  }
 }
 void set_parent(unsigned slot,IUnknown*parent,unsigned parent_slot){
  if(slot>=kinds)return;
  if(fastadopt)detach_parent(slot);
  objects[slot].parent=parent;objects[slot].parent_slot=parent_slot;
  if(fastadopt&&adopt_meta&&parent&&objects[slot].references&&parent_slot<kinds&&objects[parent_slot].native==parent){
   ++adopt_meta[parent_slot].child_pins;adopt_meta[slot].parent_pinned=1;
  }
 }
 /* Recently dead proxies: not reused while another free slot exists, so an
  * original over-release reaches the dead proxy rather than a new object. */
 unsigned recent[64]={};unsigned recent_count=0,recent_head=0;
 bool recently_dead(unsigned index)const{if(fastadopt&&recent_marks)return index<kinds&&recent_marks[index]!=0;for(unsigned i=0;i<recent_count;++i)if(recent[i]==index)return true;return false;}
 SeD3D11GuestMapping mapping{};
 uint64_t draws=0,dispatches=0,swap_guest_window=0;void*swap_native_window=nullptr;
 se64_tileopt::State tileopt{};
 se64_shadowopt::State shadowopt{};
 se64_frame_capture::State frame_capture{};
 se64_gputime::State gputime{};
 /* Documented single-viewport runtime profile (see README.md): enabled by
  * SE64_D3D11_SINGLE_VIEWPORT=1 for Android GPUs that lack Vulkan
  * multiViewport (Adreno 730). The bridge then refuses RSSetViewports with
  * more than one viewport; multiple simultaneous viewports in one draw are
  * the documented loss of this profile. */
 bool single_viewport_profile=false,so_targets_bound=false,upload_mmap_profile=false;
 struct Mapped {ID3D11DeviceContext*context=nullptr;ID3D11Resource*resource=nullptr;uint8_t*data=nullptr;uint64_t bytes=0;unsigned resource_slot=0,subresource=0;bool stale=false;uint64_t unmapped_at=0;bool no_overwrite=false; /* R21 d3dtf4: WRITE_NO_OVERWRITE is legal for this entry's buffer (immutable-desc geometry) */bool chunked=false; /* d3dmap2: served from a permanent chunk region, never published/revoked per-slice */};
 /* One native Map view per guest window; D3D11 allows several resources mapped at once.
  * A Windows driver keeps the CPU address of an unmapped DYNAMIC buffer valid (the original
  * renderer writes cbuffer fields after Unmap, e.g. 0x1414dd2d5): an unmapped buffer window
  * stays published on the same native memory ("stale", resource refs held) until the window
  * is reclaimed least-recently-unmapped first for a new Map, or at teardown. */
 Mapped maps[SE_D3D11_GUEST_MAP_WINDOWS];uint64_t unmap_clock=0;
 static_assert(SE_D3D11_GUEST_MAP_WINDOWS==64,"maps_used_mask bit width");
 uint64_t maps_used_mask=0; /* R21 cpumain: bit k == (maps[k].resource != nullptr) */
 bool cpumain_disabled=false;
 static bool cpumain_env_off64(){const char*e=std::getenv("SE64_BRIDGE_CPUMAIN_OFF");return (e&&e[0]=='1'&&!e[1])||se_d3d11_run_switch64("se64.cpumainoff");}
 inline __attribute__((always_inline)) bool cpumain_off()const{
#ifdef SE64_BRIDGE_PTR64_H
  return cpumain_disabled||__atomic_load_n(&se_bridge_cpumain_off64,__ATOMIC_RELAXED)!=0;
#else
  return cpumain_disabled;
#endif
 }
 inline __attribute__((always_inline)) void map_slot_set(unsigned k,const Mapped&entry){
  if(maps[k].resource){const unsigned prev=maps[k].resource_slot;if(prev<kinds){if(objects[prev].map_count)--objects[prev].map_count;if(objects[prev].stale_hint==k+1)objects[prev].stale_hint=0;}}
  maps[k]=entry;
  maps_used_mask|=(UINT64_C(1)<<k);
  if(entry.resource_slot<kinds){++objects[entry.resource_slot].map_count;if(entry.stale)objects[entry.resource_slot].stale_hint=(unsigned char)(k+1);else if(objects[entry.resource_slot].stale_hint==k+1)objects[entry.resource_slot].stale_hint=0;}
 }
 inline __attribute__((always_inline)) void map_slot_mark_stale(unsigned k){
  maps[k].stale=true;maps[k].unmapped_at=++unmap_clock;
  if(maps[k].resource_slot<kinds)objects[maps[k].resource_slot].stale_hint=(unsigned char)(k+1);
 }
 inline __attribute__((always_inline)) void map_slot_revive(unsigned k){
  maps[k].stale=false;maps[k].unmapped_at=0;
  if(maps[k].resource_slot<kinds&&objects[maps[k].resource_slot].stale_hint==k+1)objects[maps[k].resource_slot].stale_hint=0;
 }
 /* R21 se64-glm-d3dmap1: opt-in permanent identity chunk regions over the host mappings that
  * contain Map slices (SE64_D3D11_MAP_CHUNKS=1, map_chunks64.h; default OFF = byte-identical).
  * Bridge-private state under the embedding's bridge mutex; the chunk's memory stays pinned by
  * one native anchor reference per chunk (released at teardown), so a published chunk region
  * never covers freed/unmapped memory and the turn-free serve never needs a registry write. */
 SeD3D11MapChunks map_chunks{}; /* d3dmap2: value-initialized - the bridge has a user ctor, so a bare member was INDETERMINATE (garbage count/armed on reused heap memory) */
 static uint64_t window(unsigned k){return SE_D3D11_GUEST_MAP_BASE+(uint64_t)k*SE_D3D11_GUEST_MAP_MAX_BYTES;}
 /* Native tier identity windows (SE64_NT_IDENTITY_WINDOWS=1, set by the NT-armed driver before the first
  * Map): the guest receives the native mapped pointer itself, published as an identity region, so guest
  * code can store through it directly. Off (default) = the fixed guest window band, unchanged. */
 __attribute__((noinline,cold)) static int identity_windows_resolve64(){
  const char*e=std::getenv("SE64_NT_IDENTITY_WINDOWS");return (e&&e[0]=='1'&&!e[1])?1:0;
 }
 static inline __attribute__((always_inline)) bool identity_windows(){
  static int v=-1;
  int cur=__atomic_load_n(&v,__ATOMIC_RELAXED);
  if(__builtin_expect(cur<0,0)){cur=identity_windows_resolve64();__atomic_store_n(&v,cur,__ATOMIC_RELAXED);}
  return cur==1;
 }
 uint64_t guest_of(unsigned k)const{return identity_windows()?(uint64_t)(uintptr_t)maps[k].data:window(k);}
 bool any_mapped()const{for(const auto&m:maps)if(m.resource&&!m.stale)return true;return false;}
 bool any_window()const{for(const auto&m:maps)if(m.resource)return true;return false;}
 int free_window()const{if(!cpumain_off()){const uint64_t f=~maps_used_mask;return f?__builtin_ctzll(f):-1;}for(unsigned k=0;k<SE_D3D11_GUEST_MAP_WINDOWS;++k)if(!maps[k].resource)return (int)k;return -1;}
 bool window_available()const{for(const auto&m:maps)if(!m.resource||m.stale)return true;return false;}
 inline __attribute__((always_inline)) int window_of(unsigned slot)const{
  if(__builtin_expect(fastobj,1)){const unsigned char hint=objects[slot].window_hint; /* d3dcost1: 0 = none */
   if(__builtin_expect(hint&&hint<=SE_D3D11_GUEST_MAP_WINDOWS,1)){const unsigned k=hint-1;
    if(__builtin_expect(maps[k].resource&&!maps[k].stale&&maps[k].resource_slot==slot,1))return (int)k;}}
  for(unsigned k=0;k<SE_D3D11_GUEST_MAP_WINDOWS;++k)if(maps[k].resource&&!maps[k].stale&&maps[k].resource_slot==slot)return (int)k;return -1;}
 /* A free window, else the least recently unmapped stale one after revoking it. */
 int reclaim_window(SeCpu*c){
  int k=free_window();if(k>=0)return k;
  for(unsigned i=0;i<SE_D3D11_GUEST_MAP_WINDOWS;++i)if(maps[i].stale&&(k<0||maps[i].unmapped_at<maps[(unsigned)k].unmapped_at))k=(int)i;
  if(k<0)return -1;
  int rc=revoke_for(c,(unsigned)k);if(rc||c->error){hook_error(c,c->error?c->error:rc);return -1;}
  release_mapping_refs((unsigned)k);return k;
 }
 int hook_error(SeCpu*c,int rc){return c->error=rc?rc:SE_TARGET;}
 /* R21 se64-glm-d3dmap1: the chunk-aware publish/revoke pair. OFF (map_chunks not armed) is the
  * unchanged direct hook call. ON: a Map whose slice lies in a REGISTERED chunk publishes nothing
  * (the permanent chunk region already covers it, driver-side supersede already removed the stale
  * per-slice windows inside it); otherwise the containing 64 MiB-aligned VMA piece is published
  * ONCE (the slow path holds the process turn, exactly like every per-slice publish) and the
  * anchor reference pins its memory for the process lifetime. A piece the driver declines or the
  * table cannot hold is remembered and every later Map of it keeps the exact per-slice law. */
 /* R21 se64-opus-d3dmap2: chunk law v2 (Odin O14). *chunked reports whether the slice is served
  * by a permanent chunk region (the window entry must then never revoke per-slice). Invariants:
  *  (1) no per-slice window is ever published over (part of) a registered chunk - the driver's
  *      supersede would delete the chunk (it looks like a stale identity window);
  *  (2) a chunk is a whole VMA gap <= the publish cap that contains the founding slice; a gap that
  *      is too big, does not contain the slice, or is partially covered by a live per-slice window
  *      is DECLINED for good (per-slice law there, never mixed);
  *  (3) a slice that intersects a chunk without lying inside it cannot be covered by one region:
  *      fail closed with a diagnostic (SE_MEMORY) instead of corrupting the registry. */
 int publish_slice(SeCpu*c,uint64_t guest,uint8_t*native,uint64_t bytes){
  if(se_d3d11_chunk_straddles64(&map_chunks,guest,bytes)){
   ++map_chunks.straddles;
   static unsigned logs;if(logs++<16)std::fprintf(stderr,"d3d11_map_chunk_straddle guest=0x%llx bytes=%llu\n",(unsigned long long)guest,(unsigned long long)bytes);
   return hook_error(c,SE_MEMORY);
  }
  return se_gate_yield64(mapping.publish,c,mapping.context,guest,native,bytes);
 }
 bool window_crosses(uint64_t lo,uint64_t hi)const{ /* a live per-slice window partially inside [lo,hi) */
  for(const auto&m:maps){if(!m.resource||m.chunked)continue;const uint64_t b=(uint64_t)(uintptr_t)m.data,e=b+m.bytes;
   if(b<hi&&lo<e&&!(b>=lo&&e<=hi))return true;}
  return false;
 }
 int publish_for(SeCpu*c,uint64_t guest,uint8_t*native,uint64_t bytes,IUnknown*anchor,bool*chunked){
  *chunked=false;
  if(!chunks_armed())return se_gate_yield64(mapping.publish,c,mapping.context,guest,native,bytes);
  if(guest>UINT64_MAX-bytes)return publish_slice(c,guest,native,bytes);
  if(se_d3d11_chunk_registered64(&map_chunks,guest,bytes)){*chunked=true;return SE_OK;} /* covered by the chunk region */
  if(se_d3d11_chunk_straddles64(&map_chunks,guest,bytes))return publish_slice(c,guest,native,bytes); /* fails closed */
  if(se_d3d11_chunk_declined_covers64(&map_chunks,guest))return publish_slice(c,guest,native,bytes);
  uint64_t cbase=0,cend=0;
  if(!se_d3d11_chunk_compute64(&map_chunks,guest,&cbase,&cend))return publish_slice(c,guest,native,bytes);
  if(cend-cbase>SE_D3D11_MAP_CHUNK_PIECE||guest<cbase||guest+bytes>cend||window_crosses(cbase,cend)){
   if(cend-cbase>SE_D3D11_MAP_CHUNK_PIECE)++map_chunks.oversize_declines;
   static unsigned logs;if(logs++<32)std::fprintf(stderr,"d3d11_map_chunk_decline base=0x%llx end=0x%llx size=%llu slice=0x%llx bytes=%llu\n",
    (unsigned long long)cbase,(unsigned long long)cend,(unsigned long long)(cend-cbase),(unsigned long long)guest,(unsigned long long)bytes);
   se_d3d11_chunk_decline64(&map_chunks,cbase,cend);
   return publish_slice(c,guest,native,bytes);
  }
  const int before=(int)c->error;
  int rc=se_gate_yield64(mapping.publish,c,mapping.context,cbase,(uint8_t*)(uintptr_t)cbase,cend-cbase);
  if(!rc&&!c->error){
   if(se_d3d11_chunk_register64(&map_chunks,cbase,cend,anchor)){anchor->AddRef();*chunked=true;return SE_OK;}
   /* table full: the published region stays (harmless, covers the whole gap) but the gap is
    * declined; the slice is inside it, so the published region already covers it - serve it as
    * a per-slice entry WITHOUT a second publish would leak the region on revoke. Keep it simple:
    * revoke the unregistered piece and fall back to the exact slice law. */
   rc=se_gate_yield64(mapping.revoke,c,mapping.context,cbase,(uint8_t*)(uintptr_t)cbase,cend-cbase);
   se_d3d11_chunk_decline64(&map_chunks,cbase,cend);
   if(rc||c->error)return hook_error(c,c->error?c->error:rc);
   return publish_slice(c,guest,native,bytes);
  }
  /* The failed chunk attempt published no region; a pre-existing error keeps its failure, a
   * decline the hook raised is retried on the exact slice (sticky error clears like O2b). */
  se_d3d11_chunk_decline64(&map_chunks,cbase,cend);
  if(before)return rc?rc:before;
  c->error=SE_OK;
  return publish_slice(c,guest,native,bytes);
 }
 int revoke_for(SeCpu*c,unsigned k){
  if(maps[k].chunked)return SE_OK; /* never published individually: its chunk region covers it */
  return se_gate_yield64(mapping.revoke,c,mapping.context,guest_of(k),maps[k].data,maps[k].bytes);
 }
 void release_mapping_refs(unsigned k){
  auto old=maps[k];maps[k]=Mapped{};
  if(old.resource){maps_used_mask&=~(UINT64_C(1)<<k);if(old.resource_slot<kinds){if(objects[old.resource_slot].map_count)--objects[old.resource_slot].map_count;if(objects[old.resource_slot].stale_hint==k+1)objects[old.resource_slot].stale_hint=0;}}
  old.context->Release();old.resource->Release();
  if(old.resource_slot<kinds&&objects[old.resource_slot].window_hint==k+1)objects[old.resource_slot].window_hint=0; /* d3dcost1 hint */
  if(!objects[1].references&&!is_pinned_slot(1))objects[1].native=nullptr;
  if(!objects[old.resource_slot].references&&!is_pinned_slot(old.resource_slot)){
   if(fastadopt)adopt_index_remove(old.resource_slot);
   objects[old.resource_slot].native=nullptr;
   if(fastadopt&&old.resource_slot>=12u&&old.resource_slot<free_hint&&!recently_dead(old.resource_slot))free_hint=old.resource_slot;
  }
 }

 uint64_t base;
 /* ---- R21 se64-glm-d3dcost1: opt-in per-method dispatch census (SE64_D3D11_PROF=1) ----
  * Default OFF is behaviour-identical: dispatch() checks one bool (resolved once in the
  * constructor) and runs the unchanged body. When armed, every guest COM call through the
  * bridge (dispatch + the turn-free tf serve paths) counts into (role,slot) and accumulates
  * its wall ns; tf declines are not visible here (the driver falls back to dispatch, which
  * counts the served body). Counters are plain memory: every caller holds the embedding's
  * bridge mutex (the same serialization objects[] relies on). The report is pulled by
  * se_d3d11_prof_report64 (driver status poll / process-exit dump); timing is wall clock
  * (CLOCK_MONOTONIC), i.e. the same number the driver's d3d11_timing wrapper measures. */
 struct Prof {static constexpr unsigned roles=30,slots=128;uint64_t calls[roles][slots]{};uint64_t ns[roles][slots]{};uint64_t other_calls=0,other_ns=0,stops=0;bool armed=false;};
 Prof prof;
 static uint64_t prof_now64(){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*UINT64_C(1000000000)+(uint64_t)t.tv_nsec;}
 void prof_note(unsigned role,unsigned slot,uint64_t delta,int rc){
  if(role<Prof::roles&&slot<Prof::slots){++prof.calls[role][slot];prof.ns[role][slot]+=delta;}else{++prof.other_calls;prof.other_ns+=delta;}
  if(rc)++prof.stops;
 }
 static constexpr const char*prof_option64(){return "SE64_D3D11_PROF";}
 static bool prof_env64(){const char*v=std::getenv(prof_option64());return v&&v[0]=='1'&&!v[1];}
 /* ---- R21 se64-glm-d3dcost1 step 2: opt-in SE64_D3D11_FASTDISP=1 (default OFF = byte-identical) ----
  * Removes the measured avoidable per-call bridge work on the render thread's hot path:
  *  (a) object() skips the guest vtable-word se_load (one region-gate rdlock pair per lookup):
  *      routing never depended on that word (address arithmetic + live references/native decide
  *      the index); the load only rejected calls whose proxy word the guest itself corrupted.
  *      With the profile armed such a corrupted proxy is served instead of stopped - the one
  *      documented divergence, never produced by any recorded original sequence.
  *  (b) redundant state-set memo: the game's per-draw rebind loops pass the same guest array
  *      words repeatedly. When the words, start and count equal the last APPLIED call of the
  *      same setter slot and every entry is still the same live native object, the native call
  *      is skipped: D3D11 setters with identical objects are no-ops (DXVK's own first compare
  *      early-outs the same way), so guest-visible behaviour and native state are unchanged.
  *      A generation counter invalidates every memo when any object's guest references reach
  *      zero, at prepare_slot, at ClearState and at bootstrap replacement - the only paths
  *      that can change what a proxy address or a bound native identity means.
  *      d3dcost2 device-safety: an APPLIED output binding can implicitly unbind SRVs.
  *      D3D11/DXVK nulls every SRV slot whose resource becomes bound as an output (DXVK
  *      ResolveOmSrvHazards on a changed RTV/DSV/PS-UAV, ResolveCsSrvHazards on a changed
  *      CS-UAV) and binds NULL for an SRV set while its resource is still an output
  *      (TestSrvHazards) - render-to-texture ping-pong hits this every frame. A second,
  *      SRV-family-only generation (fastdisp_srv_gen) is bumped after every APPLIED
  *      OMSetRenderTargets (33), CSSetUnorderedAccessViews (68) and SOSetTargets (37,
  *      conservative: DXVK's SO path resolves no SRV hazards, but an SO target is an output
  *      binding in D3D11); OMSetRenderTargetsAndUnorderedAccessViews (34) keeps the whole-
  *      generation bump. An SRV memo can therefore never skip a re-bind the native layer
  *      would perform. All other memo families stay valid across an applied output binding:
  *      DXVK's OM/CS-UAV setters touch only om.*, ps/cs UAV state and SRV slots - never
  *      CB/sampler/shader/IA/RS/OM-state bindings - and the bridge has no UAV memo to go
  *      stale (a memo-hit OM set is exactly DXVK's own no-op case: identical RTV/DSV words
  *      and no PS UAVs can be bound at that point, because every applied OM set unbinds
  *      them and the only binder, slot 34, bumps the whole generation).
  *  (c) Map/Unmap window hint (objects[].window_hint) removes the 64-entry maps[] scans; the
  *      turn-bound buffer Map skips the native GetDesc when the d3dtf4 eligibility record
  *      (tf_flags bit0/bit1 + objects[].bytes) already established the immutable-desc law.
  * Everything stays under the embedding's bridge mutex like the rest of the bridge state. */
 /* R21 se64-opus-fastdisp2: per-slot D3D11 pipeline state shadow & exact resource-aware
  * SRV/RTV/DSV/UAV hazard invalidation (d3d11/fastdisp64.hpp). Allocated ONLY when
  * fastdisp is armed (SE64_D3D11_FASTDISP=1 / se64.fastdisp; default OFF = zero allocation). */
 bool fastdisp=false;
 std::unique_ptr<se64_fastdisp::State> fastdisp_state;
 /* R21 se64-opus-hotpath3: FASTDISP split. The SAFE parts (a) object() fast validation,
  * (c) Map/Unmap window hint, (d) turn-bound buffer Map GetDesc skip run under `fastobj`, armed by
  * SE64_D3D11_FASTOBJ=1 or the run-dir switch file se64.fastobj - OR by FASTDISP (which keeps its
  * old meaning = everything). The redundant state-set shadow (b) stays behind FASTDISP / se64.fastdisp only. */
 bool fastobj=false; int lean_state=-1;unsigned lean_poll=0; /* R21 bridgefast1: SE64_BRIDGE_LEAN=1 or run-dir se64.bridgelean, re-polled every 2^18 calls (callers hold the bridge mutex) */
 /* R21 se64-root-dsdiag (DIAGNOSTIC; run-dir switches, all absent = unchanged binding): V1 flat first-person silhouette /
  * view-dependent pale surfaces. Skyrim draws a depth prepass (LESS_EQUAL, write on) and then the colour pass with
  * DepthFunc EQUAL + write off. se64.dseqall / se64.dseqle / se64.dseqge (priority in that order) rebind every such
  * EQUAL/write-off state as the same state with ALWAYS / LESS_EQUAL / GREATER_EQUAL: ALWAYS tells whether the depth test
  * rejects the colour pass at all, LE/GE give the sign of a systematic prepass-vs-colour depth offset. Re-polled every
  * 2^12 OMSetDepthStencilState calls (live A/B); variants are created once per (state, mode) and kept for the device
  * lifetime (DXVK state objects live as long as the device, so native pointers are stable keys). */
 int dsdiag_mode=-1;unsigned dsdiag_poll=0;unsigned long long dsdiag_rebinds=0;unsigned dsdiag_logged=0;
 struct DsDiagEntry{ID3D11DepthStencilState*orig;bool eq;bool zpre;bool depth_read;ID3D11DepthStencilState*v[4];};std::vector<DsDiagEntry> dsdiag_cache;
 DsDiagEntry*dsdiag_entry(ID3D11DepthStencilState*s){
  for(auto&x:dsdiag_cache)if(x.orig==s)return &x;
  D3D11_DEPTH_STENCIL_DESC d{};s->GetDesc(&d);
  const bool eq=d.DepthEnable&&d.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ZERO&&d.DepthFunc==D3D11_COMPARISON_EQUAL;
  const bool zpre=d.DepthEnable&&d.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO&&!d.StencilEnable;
  const bool depth_read=d.DepthEnable&&d.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ZERO&&!d.StencilEnable;
  dsdiag_cache.push_back(DsDiagEntry{s,eq,zpre,depth_read,{nullptr,nullptr,nullptr,nullptr}});return &dsdiag_cache.back();
 }
 ID3D11DepthStencilState*dsdiag_map(ID3D11DeviceContext*ctx,ID3D11DepthStencilState*s){
  if(__builtin_expect(dsdiag_mode<0||!(++dsdiag_poll&((1u<<19)-1u)),0)){
   const int m=se_d3d11_run_switch64("se64.dseqall")?1:se_d3d11_run_switch64("se64.dseqle")?2:se_d3d11_run_switch64("se64.dseqge")?3:0;
   if(m!=dsdiag_mode){std::fprintf(stderr,"d3d11 control dsdiag=%d (0 off 1 always 2 less_equal 3 greater_equal) rebinds=%llu states=%zu\n",m,dsdiag_rebinds,dsdiag_cache.size());dsdiag_mode=m;}}
  if(__builtin_expect(dsdiag_mode<=0||!s,1))return s;
  DsDiagEntry*e=dsdiag_entry(s);
  if(!e->eq)return s;
  ID3D11DepthStencilState*&v=e->v[dsdiag_mode-1];
  if(!v){D3D11_DEPTH_STENCIL_DESC d{};s->GetDesc(&d);d.DepthFunc=dsdiag_mode==1?D3D11_COMPARISON_ALWAYS:dsdiag_mode==2?D3D11_COMPARISON_LESS_EQUAL:D3D11_COMPARISON_GREATER_EQUAL;
   ID3D11Device*dev=nullptr;ctx->GetDevice(&dev);HRESULT hr=dev?dev->CreateDepthStencilState(&d,&v):E_FAIL;if(dev)dev->Release();
   if(dsdiag_logged<32){++dsdiag_logged;std::fprintf(stderr,"d3d11 dsdiag variant mode=%d orig=%p -> %p hr=0x%08x stencil=%d\n",dsdiag_mode,(void*)s,(void*)v,(unsigned)hr,(int)d.StencilEnable);}
   if(FAILED(hr)||!v){v=nullptr;return s;}}
  ++dsdiag_rebinds;return v;
 }
 /* R21 se64-root-dsdiag 2 (DIAGNOSTIC; run-dir switches, absent = unchanged): nt49 showed that the first-person colour pass
  * (viewport depth 0..0.1, EQUAL) lands systematically FARTHER than its prepass on Adreno (GE passes, LE fails), while the
  * ~300 world prepass/colour pairs (depth 0..1) match. The failing prepasses are depth-only draws with a NULL pixel shader.
  * se64.dsnullps binds an EMPTY ps_5_0 (no inputs/outputs, just ret) for exactly the draws that have a NULL PS and a
  * viewport depth range other than [0,1], and unbinds it right after the draw (the guest-visible/memo state stays NULL);
  * se64.dsnullpsall does the same for every NULL-PS draw. Tests whether Adreno's depth-only (no fragment shader) path
  * applies the viewport depth range differently from the fragment-shader path. Polled every 2^12 draws. */
 int nullps_mode=-1;unsigned nullps_poll=0;unsigned long long nullps_hits=0;ID3D11PixelShader*nullps_ps=nullptr;bool nullps_failed=false;
 bool nullps_pre(ID3D11DeviceContext*ctx){
  if(__builtin_expect(nullps_mode<0||!(++nullps_poll&((1u<<19)-1u)),0)){
   const int m=se_d3d11_run_switch64("se64.dsnullpsall")?2:se_d3d11_run_switch64("se64.dsnullps")?1:0;
   if(m!=nullps_mode){std::fprintf(stderr,"d3d11 control dsnullps=%d (0 off 1 reduced-depth-range 2 all) hits=%llu\n",m,nullps_hits);nullps_mode=m;}}
  if(__builtin_expect(nullps_mode<=0||nullps_failed,1))return false;
  ID3D11PixelShader*cur=nullptr;ctx->PSGetShader(&cur,nullptr,nullptr);if(cur){cur->Release();return false;}
  if(nullps_mode==1){UINT n=1;D3D11_VIEWPORT vp{};ctx->RSGetViewports(&n,&vp);if(!n||(vp.MinDepth==0.0f&&vp.MaxDepth==1.0f))return false;}
  if(!nullps_ps){
   /* DXBC: header (checksum unchecked by DXVK) + empty ISGN + empty OSGN + SHEX {ps_5_0, length 3, ret} */
   static const uint32_t blob[24]={0x43425844u,0,0,0,0,1u,96u,3u,44u,60u,76u,
    0x4E475349u,8u,0u,8u, 0x4E47534Fu,8u,0u,8u, 0x58454853u,12u,0x00000050u,3u,0x0100003Eu};
   ID3D11Device*dev=nullptr;ctx->GetDevice(&dev);HRESULT hr=dev?dev->CreatePixelShader(blob,sizeof(blob),nullptr,&nullps_ps):E_FAIL;if(dev)dev->Release();
   std::fprintf(stderr,"d3d11 dsnullps empty PS create hr=0x%08x ps=%p\n",(unsigned)hr,(void*)nullps_ps);
   if(FAILED(hr)||!nullps_ps){nullps_ps=nullptr;nullps_failed=true;return false;}}
  ctx->PSSetShader(nullps_ps,nullptr,0);++nullps_hits;return true;
 }
 /* R21 se64-root-dsdiag 3 + se64-opus-handfix + se64-opus-zfill + se64-opus-zfillpatch + se64-opus-1phands-fix:
  * first-person depth prepass + EQUAL colour passes.
  * Skyrim draws first person (viewport depth 0..0.1) as depth-only prepasses (NULL PS hands/axe + alpha-test PS with 0 RTVs,
  * DepthWriteMask ALL, no stencil) into depth[0] (kMAIN, cleared with LOAD_OP_CLEAR), calls CopyResource(depth[7], depth[0])
  * (kPOST_ZPREPASS_COPY, never cleared, populated only via split-aspect vkCmdCopyImage and loaded with LOAD_OP_LOAD), then
  * draws colour passes (DepthFunc EQUAL, DepthWriteMask ZERO) and blended effects (LESS_EQUAL, write off) against depth[7].
  * On Adreno 830 the colour pass VS can land far behind its prepass VS (causing flat/black flicker with EQUAL/dseqbias),
  * while GREATER_EQUAL (dseqge1p) lets hidden back-faces overdraw front fingers (white blotches), and depthWriteEnable=TRUE
  * on transfer-copied depth[7] can reject 100% of fragments due to stale Adreno LRZ/UBWC metadata.
  *  mode 2 "dseqge1p" (DEFAULT, ship-safe; explicit off via se64.dseqge1p="0" or se64.dseqzfilloff): GREATER_EQUAL fallback.
  *  mode 4 "dseqd0" (opt-in run-dir file se64.dseqd0 — PURE BRIDGE Option C1):
  *    (a) Skips 1P depth-only prepasses (D2194..D2198) so depth[0] retains clean world depth.
  *    (b) Tracks CopyResource(dst=depth[7], src=depth[0]) and writable DSVs from OMSetRenderTargets (zero extra COM refs;
  *        evicted on Release/ClearState/shutdown).
  *    (c) Redirects 1P EQUAL colour passes (D2293..D2297) from depth[7] to cleared, valid-LRZ/UBWC depth[0] with
  *        LESS_EQUAL + DepthWriteMask ALL (full self-occlusion, zero blotches, zero depth writes to depth[7]!), and
  *        redirects 1P blended depth-read draws (D2298..D2300 Flames, vp MaxDepth<=0.5, DepthEnable, write=0, !StencilEnable)
  *        to depth[0] so VFX depth-test cleanly against both world and 1P hands; restores guest RTVs+DSV immediately after.
  *  mode 3 "dseqzfill" (opt-in run-dir file se64.dseqzfill):
  *    (a) Skips 1P depth-only prepasses; (b) rebinds 1P EQUAL -> LESS_EQUAL + write ALL on depth[7];
  *    (c) LRZ-kill pre-draw (se64.dseqzfill_lrz: default "1" once per pass before the 1st 1P EQUAL draw while depth[7]
  *        still holds only world depth >= 0.5; "0" off; never replayed on subsequent draws so earlier 1P depth is never overwritten).
  *  mode 1 "dseqbias" (opt-in run-dir file se64.dseqbias ["<C> [<S>]"], default 16 1.0): LESS_EQUAL + write=0 + negative-bias RS.
  *  mode 0 off (se64.dseqge1p="0" or se64.dseqzfilloff): raw guest state, 0 variants created.
  * All switches are read ONCE at the first draw (no per-frame polling); variants live for the device lifetime. */
 int ge1p_mode=-1;unsigned long long ge1p_hits=0,zfill_skips=0,zfill_lrz_kills=0,dseqd0_swaps=0;int eqb_const=16;float eqb_slope=1.0f;
 bool vp_narrow_known=false,vp_narrow=false; /* R21 cpumain: tracks RSSetViewports/ClearState so world draws skip RSGetViewports */
 bool zfill_lrz_enabled=false,zfill_lrz_armed=true,zfill_lrz_failed=false;
 ID3D11DepthStencilState*zfill_lrz_ds=nullptr;ID3D11BlendState*zfill_lrz_bs=nullptr;
 struct DseqD0Dsv{ID3D11DepthStencilView*dsv;ID3D11Resource*res;UINT flags;};
 std::vector<DseqD0Dsv> dseqd0_dsvs;
 ID3D11Resource*dseqd0_dst_res=nullptr;ID3D11Resource*dseqd0_src_res=nullptr;
 struct EqbRs{ID3D11RasterizerState*orig;ID3D11RasterizerState*v;bool keep;};std::vector<EqbRs> eqb_rs_cache;
 struct Ge1pSaved{
  ID3D11DepthStencilState*ds=nullptr;ID3D11DepthStencilState*v_ds=nullptr;UINT ref=0;
  bool rs_set=false;ID3D11RasterizerState*rs=nullptr;
  bool skip=false;bool lrz_kill=false;
  bool d0_want=false;bool d0_swapped=false;UINT d0_rtv_count=0;
  ID3D11RenderTargetView*d0_rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
  ID3D11DepthStencilView*d0_orig_dsv=nullptr;
 };
 static int ge1p_switch_val(const char*leaf){
  char t[32]{};
  if(se_d3d11_run_switch_text64(leaf,t,sizeof t)){
   const char*p=t;while(*p==' '||*p=='\t'||*p=='\r'||*p=='\n')++p;
   if(*p>='0'&&*p<='9'){int v=0;while(*p>='0'&&*p<='9'&&v<100000){v=v*10+(*p-'0');++p;}return v;}
   return 1;
  }
  return se_d3d11_run_switch64(leaf)?1:-1; /* -1 absent, 0 explicit "0", >=1 enabled */
 }
 void zfill_lrz_reset(){zfill_lrz_armed=true;}
 void dseqd0_track_dsv(ID3D11DepthStencilView*dsv){
  if(__builtin_expect(!dsv||(ge1p_mode>=0&&ge1p_mode!=4),1))return;
  for(const auto&e:dseqd0_dsvs)if(e.dsv==dsv)return;
  if(dseqd0_dsvs.size()>=64)return;
  ID3D11Resource*res=nullptr;dsv->GetResource(&res);
  if(!res)return;
  D3D11_DEPTH_STENCIL_VIEW_DESC desc{};dsv->GetDesc(&desc);
  res->Release(); /* identity pointer only; zero extra COM refs (evicted on Release) */
  dseqd0_dsvs.push_back(DseqD0Dsv{dsv,res,desc.Flags});
 }
 void dseqd0_on_copy_resource(ID3D11Resource*dst,ID3D11Resource*src){
  if(__builtin_expect(!dst||!src||(ge1p_mode>=0&&ge1p_mode!=4),1))return;
  D3D11_RESOURCE_DIMENSION dt=D3D11_RESOURCE_DIMENSION_UNKNOWN,st=D3D11_RESOURCE_DIMENSION_UNKNOWN;
  dst->GetType(&dt);src->GetType(&st);
  if(dt!=D3D11_RESOURCE_DIMENSION_TEXTURE2D||st!=D3D11_RESOURCE_DIMENSION_TEXTURE2D)return;
  D3D11_TEXTURE2D_DESC dd{},sd{};
  static_cast<ID3D11Texture2D*>(dst)->GetDesc(&dd);
  static_cast<ID3D11Texture2D*>(src)->GetDesc(&sd);
  if((dd.BindFlags&D3D11_BIND_DEPTH_STENCIL)&&(sd.BindFlags&D3D11_BIND_DEPTH_STENCIL)){
   dseqd0_dst_res=dst;dseqd0_src_res=src;
  }
 }
 ID3D11DepthStencilView*dseqd0_find_src_dsv(ID3D11DepthStencilView*cur_dsv)const{
  if(!cur_dsv||!dseqd0_dst_res||!dseqd0_src_res||dseqd0_dst_res==dseqd0_src_res)return nullptr;
  ID3D11Resource*cur_res=nullptr;
  for(const auto&e:dseqd0_dsvs)if(e.dsv==cur_dsv){cur_res=e.res;break;}
  if(!cur_res){cur_dsv->GetResource(&cur_res);if(cur_res)cur_res->Release();}
  if(cur_res!=dseqd0_dst_res)return nullptr;
  for(const auto&e:dseqd0_dsvs)if(e.res==dseqd0_src_res&&e.flags==0&&e.dsv!=cur_dsv)return e.dsv;
  return nullptr;
 }
 void ge1p_resolve(){
  char t[64]{};
  const int ge1p_sw=ge1p_switch_val("se64.dseqge1p");
  const int d0_sw=ge1p_switch_val("se64.dseqd0");
  const bool has_bias_text=se_d3d11_run_switch_text64("se64.dseqbias",t,sizeof t)!=0;
  const bool has_bias=has_bias_text||se_d3d11_run_switch64("se64.dseqbias");
  const int zfill_sw=ge1p_switch_val("se64.dseqzfill");
  const int m=(ge1p_sw==0)?0:(ge1p_sw>0)?2:(d0_sw>0)?4:has_bias?1:se_d3d11_run_switch64("se64.dseqzfilloff")?0:(zfill_sw>0)?3:2;
  if(m==1&&has_bias_text){int cst=0;float sl=0.0f;const int n=std::sscanf(t,"%d %f",&cst,&sl);
   if(n>=1&&cst>=0&&cst<=65536){eqb_const=cst;if(n>=2&&sl>=0.0f&&sl<=16.0f)eqb_slope=sl;else if(n<2)eqb_slope=0.0f;}}
  const int lrz_sw=ge1p_switch_val("se64.dseqzfill_lrz");
  zfill_lrz_enabled=(m==3)&&(lrz_sw!=0);
  if(m!=4){dseqd0_dsvs.clear();dseqd0_dst_res=nullptr;dseqd0_src_res=nullptr;}
  std::fprintf(stderr,"d3d11 control dseq first-person mode=%d (0 off 1 bias 2 ge1p 3 zfill 4 dseqd0) bias=-%d slope=-%g zfill_lrz=%d\n",m,eqb_const,(double)eqb_slope,zfill_lrz_enabled?1:0);ge1p_mode=m;}
 static bool zfill_is_depth_only_prepass(ID3D11DeviceContext*ctx,bool*null_ps_out){
  ID3D11RenderTargetView*rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
  ID3D11DepthStencilView*dsv=nullptr;
  ID3D11UnorderedAccessView*uavs[D3D11_PS_CS_UAV_REGISTER_COUNT]{};
  ctx->OMGetRenderTargetsAndUnorderedAccessViews(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,rtvs,&dsv,0,D3D11_PS_CS_UAV_REGISTER_COUNT,uavs);
  unsigned rtv_mask=0;for(unsigned i=0;i<D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;++i)if(rtvs[i]){rtv_mask|=(1u<<i);rtvs[i]->Release();}
  bool any_uav=false;for(unsigned i=0;i<D3D11_PS_CS_UAV_REGISTER_COUNT;++i)if(uavs[i]){any_uav=true;uavs[i]->Release();}
  const bool has_dsv=dsv!=nullptr;if(dsv)dsv->Release();
  if(!has_dsv||any_uav)return false;
  ID3D11Buffer*so[D3D11_SO_BUFFER_SLOT_COUNT]{};ctx->SOGetTargets(D3D11_SO_BUFFER_SLOT_COUNT,so);
  bool any_so=false;for(unsigned i=0;i<D3D11_SO_BUFFER_SLOT_COUNT;++i)if(so[i]){any_so=true;so[i]->Release();}
  if(any_so)return false;
  ID3D11PixelShader*ps=nullptr;ctx->PSGetShader(&ps,nullptr,nullptr);
  const bool null_ps=ps==nullptr;if(ps)ps->Release();
  if(null_ps_out)*null_ps_out=null_ps;
  if(null_ps||rtv_mask==0)return true;
  ID3D11BlendState*bs=nullptr;float bf[4]{};UINT sm=0;ctx->OMGetBlendState(&bs,bf,&sm);
  if(!bs)return false;
  D3D11_BLEND_DESC bd{};bs->GetDesc(&bd);bs->Release();
  for(unsigned i=0;i<D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;++i){
   if(!(rtv_mask&(1u<<i)))continue;
   const unsigned slot=bd.IndependentBlendEnable?i:0;
   if(bd.RenderTarget[slot].RenderTargetWriteMask!=0)return false;}
  return true;}
 ID3D11RasterizerState*eqb_rs(ID3D11DeviceContext*ctx,ID3D11RasterizerState*cur,bool*keep){
  for(auto&x:eqb_rs_cache)if(x.orig==cur){*keep=x.keep;return x.v;}
  D3D11_RASTERIZER_DESC d{};if(cur)cur->GetDesc(&d);else{d.FillMode=D3D11_FILL_SOLID;d.CullMode=D3D11_CULL_BACK;d.DepthClipEnable=TRUE;}
  ID3D11RasterizerState*v=nullptr;bool k=d.DepthBias!=0||d.SlopeScaledDepthBias!=0.0f; /* guest bias present: keep it as is */
  if(!k){d.DepthBias=-eqb_const;d.SlopeScaledDepthBias=-eqb_slope;d.DepthBiasClamp=0.0f;ID3D11Device*dev=nullptr;ctx->GetDevice(&dev);HRESULT hr=dev?dev->CreateRasterizerState(&d,&v):E_FAIL;if(dev)dev->Release();
   std::fprintf(stderr,"d3d11 dseqbias rs variant orig=%p -> %p hr=0x%08x\n",(void*)cur,(void*)v,(unsigned)hr);if(FAILED(hr))v=nullptr;}
  eqb_rs_cache.push_back(EqbRs{cur,v,k});*keep=k;return v;}
 Ge1pSaved ge1p_pre(ID3D11DeviceContext*ctx){
  Ge1pSaved sv;
  if(__builtin_expect(ge1p_mode<0,0))ge1p_resolve();
  if(__builtin_expect(ge1p_mode<=0,0))return sv;
  if(__builtin_expect(vp_narrow_known&&!vp_narrow,1))return sv;
  UINT n=1;D3D11_VIEWPORT vp{};ctx->RSGetViewports(&n,&vp);if(!n||!(vp.MaxDepth<=0.5f))return sv; /* first person only: exterior world (0..0.999998) untouched */
  ID3D11DepthStencilState*cur=nullptr;UINT ref=0;ctx->OMGetDepthStencilState(&cur,&ref);
  if(!cur){
   if(ge1p_mode==3||ge1p_mode==4){bool null_ps=false;if(zfill_is_depth_only_prepass(ctx,&null_ps)){
     if(!zfill_skips)std::fprintf(stderr,"d3d11 dseq%s prepass skip (first hit) ds=NULL null_ps=%d\n",ge1p_mode==4?"d0":"zfill",(int)null_ps);
     ++zfill_skips;sv.skip=true;}}
   return sv;}
  DsDiagEntry*e=dsdiag_entry(cur);
  if((ge1p_mode==3||ge1p_mode==4)&&e->zpre){
   bool null_ps=false;
   if(zfill_is_depth_only_prepass(ctx,&null_ps)){
    if(!zfill_skips)std::fprintf(stderr,"d3d11 dseq%s prepass skip (first hit) ds=%p null_ps=%d\n",ge1p_mode==4?"d0":"zfill",(void*)cur,(int)null_ps);
    ++zfill_skips;sv.skip=true;}
   cur->Release();return sv;}
  if(!e->eq){
   if(ge1p_mode==4&&e->depth_read&&dseqd0_dst_res&&dseqd0_src_res)sv.d0_want=true; /* e.g. D2298..D2300 Flames: test against depth[0] */
   cur->Release();return sv;}
  const unsigned vslot=(ge1p_mode==3||ge1p_mode==4)?3u:ge1p_mode==2?2u:1u; /* slot 1=LE(w0), 2=GE(w0), 3=LE(wALL) */
  ID3D11DepthStencilState*&v=e->v[vslot];
  if(!v){D3D11_DEPTH_STENCIL_DESC d{};cur->GetDesc(&d);
   d.DepthFunc=ge1p_mode==2?D3D11_COMPARISON_GREATER_EQUAL:D3D11_COMPARISON_LESS_EQUAL;
   if(ge1p_mode==3||ge1p_mode==4)d.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
   ID3D11Device*dev=nullptr;ctx->GetDevice(&dev);HRESULT hr=dev?dev->CreateDepthStencilState(&d,&v):E_FAIL;if(dev)dev->Release();
   std::fprintf(stderr,"d3d11 dseq%s variant orig=%p -> %p hr=0x%08x\n",ge1p_mode==4?"d0":ge1p_mode==3?"zfill":ge1p_mode==2?"ge1p":"bias",(void*)cur,(void*)v,(unsigned)hr);
   if(FAILED(hr)||!v){v=nullptr;cur->Release();return sv;}}
  if(ge1p_mode==1){ID3D11RasterizerState*rs=nullptr;ctx->RSGetState(&rs);bool keep=false;ID3D11RasterizerState*rv=eqb_rs(ctx,rs,&keep);
   if(!keep&&!rv){if(rs)rs->Release();cur->Release();return sv;} /* no biased variant: leave the draw exactly as the guest bound it */
   if(!keep){ctx->RSSetState(rv);sv.rs_set=true;sv.rs=rs;rs=nullptr;} /* transfer ref to sv.rs; ge1p_post releases after restore */
   if(rs)rs->Release();}
  ctx->OMSetDepthStencilState(v,ref);++ge1p_hits;sv.ds=cur;sv.v_ds=v;sv.ref=ref;
  if(ge1p_mode==4&&dseqd0_dst_res&&dseqd0_src_res)sv.d0_want=true;
  if(ge1p_mode==3&&zfill_lrz_enabled&&zfill_lrz_armed){sv.lrz_kill=true;zfill_lrz_armed=false;}
  return sv; /* transfer ref to sv.ds; ge1p_post releases after restore */
 }
 void dseqd0_enter(ID3D11DeviceContext*ctx,Ge1pSaved&sv){
  if(__builtin_expect(!sv.d0_want||!dseqd0_dst_res||!dseqd0_src_res,1))return;
  ID3D11RenderTargetView*rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
  ID3D11DepthStencilView*cur_dsv=nullptr;
  ID3D11UnorderedAccessView*uavs[D3D11_PS_CS_UAV_REGISTER_COUNT]{};
  ctx->OMGetRenderTargetsAndUnorderedAccessViews(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,rtvs,&cur_dsv,0,D3D11_PS_CS_UAV_REGISTER_COUNT,uavs);
  bool any_uav=false;for(unsigned i=0;i<D3D11_PS_CS_UAV_REGISTER_COUNT;++i)if(uavs[i]){any_uav=true;uavs[i]->Release();}
  ID3D11DepthStencilView*src_dsv=(!any_uav&&cur_dsv)?dseqd0_find_src_dsv(cur_dsv):nullptr;
  if(!src_dsv){
   for(unsigned i=0;i<D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;++i)if(rtvs[i])rtvs[i]->Release();
   if(cur_dsv)cur_dsv->Release();
   return;
  }
  UINT n_rtv=0;for(unsigned i=0;i<D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;++i)if(rtvs[i])n_rtv=i+1;
  sv.d0_rtv_count=n_rtv;
  for(unsigned i=0;i<D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;++i)sv.d0_rtvs[i]=rtvs[i];
  sv.d0_orig_dsv=cur_dsv;sv.d0_swapped=true;
  ctx->OMSetRenderTargets(n_rtv,n_rtv?sv.d0_rtvs:nullptr,src_dsv);
  if(!dseqd0_swaps)std::fprintf(stderr,"d3d11 dseqd0 redirect (first hit) dsv=%p -> %p (res %p -> %p) eq=%d\n",(void*)cur_dsv,(void*)src_dsv,(void*)dseqd0_dst_res,(void*)dseqd0_src_res,sv.ds!=nullptr?1:0);
  ++dseqd0_swaps;
 }
 template<class F> void zfill_lrz_kill_draw(ID3D11DeviceContext*ctx,const Ge1pSaved&sv,F draw){
  if(__builtin_expect(!sv.lrz_kill||!sv.v_ds,1))return;
  if(!zfill_lrz_ds||!zfill_lrz_bs){
   if(zfill_lrz_failed)return;
   ID3D11Device*dev=nullptr;ctx->GetDevice(&dev);
   HRESULT hr_ds=S_OK,hr_bs=S_OK;
   if(!zfill_lrz_ds){
    D3D11_DEPTH_STENCIL_DESC dd{};dd.DepthEnable=TRUE;dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;dd.DepthFunc=D3D11_COMPARISON_GREATER;dd.StencilEnable=FALSE;
    hr_ds=dev?dev->CreateDepthStencilState(&dd,&zfill_lrz_ds):E_FAIL;
   }
   if(!zfill_lrz_bs){
    D3D11_BLEND_DESC bd{};bd.AlphaToCoverageEnable=FALSE;bd.IndependentBlendEnable=FALSE;
    for(auto&rt:bd.RenderTarget){rt.BlendEnable=FALSE;rt.SrcBlend=D3D11_BLEND_ONE;rt.DestBlend=D3D11_BLEND_ZERO;rt.BlendOp=D3D11_BLEND_OP_ADD;rt.SrcBlendAlpha=D3D11_BLEND_ONE;rt.DestBlendAlpha=D3D11_BLEND_ZERO;rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;rt.RenderTargetWriteMask=0;}
    hr_bs=dev?dev->CreateBlendState(&bd,&zfill_lrz_bs):E_FAIL;
   }
   if(dev)dev->Release();
   std::fprintf(stderr,"d3d11 dseqzfill lrz-kill states ds=%p(hr=0x%08x) bs=%p(hr=0x%08x)\n",(void*)zfill_lrz_ds,(unsigned)hr_ds,(void*)zfill_lrz_bs,(unsigned)hr_bs);
   if(FAILED(hr_ds)||!zfill_lrz_ds||FAILED(hr_bs)||!zfill_lrz_bs){
    if(zfill_lrz_ds){zfill_lrz_ds->Release();zfill_lrz_ds=nullptr;}
    if(zfill_lrz_bs){zfill_lrz_bs->Release();zfill_lrz_bs=nullptr;}
    zfill_lrz_failed=true;return;
   }
  }
  ID3D11BlendState*orig_bs=nullptr;float bf[4]{};UINT sm=0xffffffffu;
  ctx->OMGetBlendState(&orig_bs,bf,&sm);
  ctx->OMSetBlendState(zfill_lrz_bs,bf,sm);
  ctx->OMSetDepthStencilState(zfill_lrz_ds,sv.ref);
  draw();
  ++zfill_lrz_kills;
  ctx->OMSetBlendState(orig_bs,bf,sm);
  ctx->OMSetDepthStencilState(sv.v_ds,sv.ref);
  if(orig_bs)orig_bs->Release();
 }
 void ge1p_post(ID3D11DeviceContext*ctx,const Ge1pSaved&sv){
  if(sv.d0_swapped){
   ctx->OMSetRenderTargets(sv.d0_rtv_count,sv.d0_rtv_count?sv.d0_rtvs:nullptr,sv.d0_orig_dsv);
   for(unsigned i=0;i<D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;++i)if(sv.d0_rtvs[i])sv.d0_rtvs[i]->Release();
   if(sv.d0_orig_dsv)sv.d0_orig_dsv->Release();
  }
  if(sv.rs_set){ctx->RSSetState(sv.rs);if(sv.rs)sv.rs->Release();}
  if(sv.ds){ctx->OMSetDepthStencilState(sv.ds,sv.ref);sv.ds->Release();}
 }
 /* R21 se64-root-dsdiag 4 (candidate FIX, run-dir switch se64.vpdepth16, absent = unchanged): hypothesis for the first-person
  * EQUAL failure on Adreno - one of the two paths (likely the depth-only prepass) holds the viewport depth scale at reduced
  * precision (fp16(0.1)=0.0999756 < 0.1 -> prepass slightly NEARER, colour pass farther: exactly the nt49 LE-fails/GE-passes
  * signature; range 0..1 is exact so the world is unaffected). Rounding MinDepth/MaxDepth (when not 0 or 1) to the nearest
  * fp16-representable value makes every reduced-precision representation (fp16, fp24, >=15-bit fixed point) exact, so both
  * paths compute the same window z. Only viewports with MaxDepth <= 0.5 (first person 0..0.1) are touched; their range
  * changes by <= 0.03 % (still in front of the world).
  * Polled every 2^10 RSSetViewports calls. */
 int vp16_mode=-1;unsigned vp16_poll=0;unsigned long long vp16_hits=0;
 static float se_round_fp16_exact64(float f){if(!(f>0.0f&&f<1.0f))return f;int e=0;(void)std::frexp(f,&e);
  if(e<-13)return std::nearbyint(f*16777216.0f)/16777216.0f; /* fp16 subnormal quantum 2^-24 */
  const float q=std::ldexp(1.0f,e-11);return std::nearbyint(f/q)*q;}
 void vp16_apply(D3D11_VIEWPORT*v,uint32_t count){
  if(__builtin_expect(vp16_mode<0||!(++vp16_poll&((1u<<17)-1u)),0)){const int m=(se_d3d11_run_switch64("se64.vpdepth16")?1:0)|(se_d3d11_run_switch64("se64.vpdepth1")?2:0);
   if(m!=vp16_mode){std::fprintf(stderr,"d3d11 control vpdepth16=%d vpdepth1=%d hits=%llu\n",m&1,(m>>1)&1,vp16_hits);vp16_mode=m;}}
  if(__builtin_expect(vp16_mode<=0,1))return;
  /* dsdiag 5 (se64.vpdepth1): exterior world passes use viewport depth 0..0.999998 (frame 31954: 947 EQUAL colour draws incl. the
   * pale beams 992->2391) while interiors use exactly 0..1 and work; snap MinDepth 0 / MaxDepth in [0.99999,1) to exactly 1 so the
   * viewport depth scale is 1. Shifts far depths by <= 1e-5; LOD (0.999972) / sky (0.999985) / world ordering is kept. */
  if(vp16_mode&2)for(uint32_t i=0;i<count;++i)if(v[i].MinDepth==0.0f&&v[i].MaxDepth>=0.99999f&&v[i].MaxDepth<1.0f){if(vp16_hits<8)std::fprintf(stderr,"d3d11 vpdepth1 [0,%.9g] -> [0,1]\n",v[i].MaxDepth);++vp16_hits;v[i].MaxDepth=1.0f;}
  if(!(vp16_mode&1))return;
  for(uint32_t i=0;i<count;++i){if(!(v[i].MaxDepth<=0.5f))continue; /* only narrow (first-person style) ranges: fp16 near 1 would turn 0.999985 (sky) into 1.0 */
   const float a=se_round_fp16_exact64(v[i].MinDepth),b=se_round_fp16_exact64(v[i].MaxDepth);
   if(a!=v[i].MinDepth||b!=v[i].MaxDepth){if(vp16_hits<4)std::fprintf(stderr,"d3d11 vpdepth16 [%.9g,%.9g] -> [%.9g,%.9g]\n",v[i].MinDepth,v[i].MaxDepth,a,b);++vp16_hits;v[i].MinDepth=a;v[i].MaxDepth=b;}}
 }
 /* R21 se64-root-dsdiag 6 (DIAGNOSTIC/candidate, run-dir switch se64.lrzflip, absent = unchanged): Adreno LRZ (low-resolution Z,
  * coarse per-block depth built by the prepass and used to reject blocks early) is disabled for the rest of a render pass
  * when the depth-test direction flips. If LRZ is what rejects the EQUAL colour passes (nt49: GE passes, LE fails; block-shaped
  * dark squares), one invisible flip draw at the prepass->colour transition fixes them with EXACT EQUAL semantics. With the
  * switch on, the first EQUAL/write-off draw after a depth-writing draw is preceded by the same draw with GREATER_EQUAL, depth
  * write off and colour write mask 0 (no visible effect), then the real state is restored. Polled every 2^12 draws. */
 int lrz_mode=-1;unsigned lrz_poll=0;unsigned long long lrz_flips=0;bool lrz_armed=false;
 struct LrzBlend{ID3D11BlendState*orig;ID3D11BlendState*masked;};std::vector<LrzBlend> lrz_blends;
 bool lrz_flip_needed(ID3D11DeviceContext*ctx,ID3D11DepthStencilState**ge_out,UINT*ref_out){
  if(__builtin_expect(lrz_mode<0||!(++lrz_poll&((1u<<19)-1u)),0)){const int m=se_d3d11_run_switch64("se64.lrzflip")?1:0;
   if(m!=lrz_mode){std::fprintf(stderr,"d3d11 control lrzflip=%d flips=%llu\n",m,lrz_flips);lrz_mode=m;}}
  if(__builtin_expect(lrz_mode<=0,1))return false;
  ID3D11DepthStencilState*cur=nullptr;UINT ref=0;ctx->OMGetDepthStencilState(&cur,&ref);if(!cur){lrz_armed=true;return false;} /* NULL = default LESS + write */
  D3D11_DEPTH_STENCIL_DESC d{};cur->GetDesc(&d);
  if(d.DepthEnable&&d.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO){lrz_armed=true;cur->Release();return false;}
  if(!(lrz_armed&&d.DepthEnable&&d.DepthFunc==D3D11_COMPARISON_EQUAL)){cur->Release();return false;}
  lrz_armed=false;d.DepthFunc=D3D11_COMPARISON_GREATER_EQUAL;d.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
  ID3D11Device*dev=nullptr;ctx->GetDevice(&dev);ID3D11DepthStencilState*ge=nullptr;HRESULT hr=dev?dev->CreateDepthStencilState(&d,&ge):E_FAIL;if(dev)dev->Release();
  cur->Release();if(FAILED(hr)||!ge)return false;*ge_out=ge;*ref_out=ref;return true; /* ge: DXVK dedups identical descs; caller releases */
 }
 ID3D11BlendState*lrz_masked_blend(ID3D11DeviceContext*ctx,ID3D11BlendState*b){
  for(auto&x:lrz_blends)if(x.orig==b)return x.masked;
  D3D11_BLEND_DESC d{};if(b)b->GetDesc(&d);else{d.RenderTarget[0].SrcBlend=D3D11_BLEND_ONE;d.RenderTarget[0].DestBlend=D3D11_BLEND_ZERO;d.RenderTarget[0].BlendOp=D3D11_BLEND_OP_ADD;d.RenderTarget[0].SrcBlendAlpha=D3D11_BLEND_ONE;d.RenderTarget[0].DestBlendAlpha=D3D11_BLEND_ZERO;d.RenderTarget[0].BlendOpAlpha=D3D11_BLEND_OP_ADD;}
  d.AlphaToCoverageEnable=FALSE;for(auto&rt:d.RenderTarget)rt.RenderTargetWriteMask=0;
  ID3D11Device*dev=nullptr;ctx->GetDevice(&dev);ID3D11BlendState*m=nullptr;HRESULT hr=dev?dev->CreateBlendState(&d,&m):E_FAIL;if(dev)dev->Release();
  if(FAILED(hr))m=nullptr;lrz_blends.push_back(LrzBlend{b,m});if(lrz_blends.size()<=4)std::fprintf(stderr,"d3d11 lrzflip masked blend %p -> %p hr=0x%08x\n",(void*)b,(void*)m,(unsigned)hr);return m;
 }
 template<class F> void lrz_flip_draw(ID3D11DeviceContext*ctx,F draw){
  ID3D11DepthStencilState*ge=nullptr;UINT ref=0;if(!lrz_flip_needed(ctx,&ge,&ref))return;
  ID3D11DepthStencilState*orig_ds=nullptr;UINT orig_ref=0;ctx->OMGetDepthStencilState(&orig_ds,&orig_ref);
  ID3D11BlendState*orig_bs=nullptr;float bf[4]{};UINT sm=0;ctx->OMGetBlendState(&orig_bs,bf,&sm);
  ID3D11BlendState*masked=lrz_masked_blend(ctx,orig_bs);
  if(masked){ctx->OMSetBlendState(masked,bf,sm);ctx->OMSetDepthStencilState(ge,ref);draw();++lrz_flips;
   ctx->OMSetBlendState(orig_bs,bf,sm);ctx->OMSetDepthStencilState(orig_ds,orig_ref);}
  ge->Release();if(orig_ds)orig_ds->Release();if(orig_bs)orig_bs->Release();
 }
 /* R21 se64-root-dsdiag 7 (DIAGNOSTIC, run-dir switches, absent = unchanged): Skyrim's sun shadow-mask pass (PS fa84c75e, a
  * 6-index fullscreen quad) writes NOTHING on Adreno (rt0 stays 0, even where the shader writes a constant 1; CPU replay of
  * the same inputs gives lit pixels). It is the only fullscreen pass with cull BACK, depth bias -3/-0.4 and colour write mask
  * R-only. For 6-index draws: se64.fsnocull binds a cull-NONE copy of the rasterizer state, se64.fsnobias a copy without
  * depth bias, se64.fswmask a copy of the blend state with RT0 write mask RGBA - each only for that draw, restored after.
  * Polled every 2^12 draws. */
 int fsx_mode=-1;unsigned fsx_poll=0;unsigned long long fsx_hits=0;
 struct FsxRs{ID3D11RasterizerState*orig;int mode;ID3D11RasterizerState*v;};std::vector<FsxRs> fsx_rs;
 struct FsxBs{ID3D11BlendState*orig;ID3D11BlendState*v;};std::vector<FsxBs> fsx_bs;
 struct FsxSaved{ID3D11RasterizerState*rs=nullptr;bool rs_set=false;ID3D11BlendState*bs=nullptr;float bf[4]{};UINT sm=0;bool bs_set=false;};
 FsxSaved fsx_pre(ID3D11DeviceContext*ctx,uint32_t count){
  FsxSaved sv;
  if(__builtin_expect(fsx_mode<0||!(++fsx_poll&((1u<<19)-1u)),0)){const int m=(se_d3d11_run_switch64("se64.fsnocull")?1:0)|(se_d3d11_run_switch64("se64.fsnobias")?2:0)|(se_d3d11_run_switch64("se64.fswmask")?4:0);
   if(m!=fsx_mode){std::fprintf(stderr,"d3d11 control fsx nocull=%d nobias=%d wmask=%d hits=%llu\n",m&1,(m>>1)&1,(m>>2)&1,fsx_hits);fsx_mode=m;}}
  if(__builtin_expect(fsx_mode<=0||count!=6,1))return sv;
  ID3D11Device*dev=nullptr;
  if(fsx_mode&3){ID3D11RasterizerState*cur=nullptr;ctx->RSGetState(&cur);D3D11_RASTERIZER_DESC d{};if(cur)cur->GetDesc(&d);else{d.FillMode=D3D11_FILL_SOLID;d.CullMode=D3D11_CULL_BACK;d.DepthClipEnable=TRUE;}
   const bool need=((fsx_mode&1)&&d.CullMode!=D3D11_CULL_NONE)||((fsx_mode&2)&&(d.DepthBias!=0||d.SlopeScaledDepthBias!=0.0f));
   if(need){ID3D11RasterizerState*v=nullptr;for(auto&x:fsx_rs)if(x.orig==cur&&x.mode==(fsx_mode&3)){v=x.v;break;}
    if(!v){if(fsx_mode&1)d.CullMode=D3D11_CULL_NONE;if(fsx_mode&2){d.DepthBias=0;d.SlopeScaledDepthBias=0.0f;d.DepthBiasClamp=0.0f;}if(!dev)ctx->GetDevice(&dev);HRESULT hr=dev?dev->CreateRasterizerState(&d,&v):E_FAIL;
     std::fprintf(stderr,"d3d11 fsx rs variant mode=%d orig=%p -> %p hr=0x%08x\n",fsx_mode&3,(void*)cur,(void*)v,(unsigned)hr);if(FAILED(hr))v=nullptr;fsx_rs.push_back(FsxRs{cur,fsx_mode&3,v});}
    if(v){sv.rs=cur;sv.rs_set=true;ctx->RSSetState(v);++fsx_hits;cur=nullptr;}}
   if(cur)cur->Release();}
  if(fsx_mode&4){ID3D11BlendState*cur=nullptr;ctx->OMGetBlendState(&cur,sv.bf,&sv.sm);D3D11_BLEND_DESC d{};if(cur)cur->GetDesc(&d);
   if(cur&&d.RenderTarget[0].RenderTargetWriteMask!=D3D11_COLOR_WRITE_ENABLE_ALL){ID3D11BlendState*v=nullptr;for(auto&x:fsx_bs)if(x.orig==cur){v=x.v;break;}
    if(!v){d.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;if(!dev)ctx->GetDevice(&dev);HRESULT hr=dev?dev->CreateBlendState(&d,&v):E_FAIL;
     std::fprintf(stderr,"d3d11 fsx bs variant orig=%p -> %p hr=0x%08x\n",(void*)cur,(void*)v,(unsigned)hr);if(FAILED(hr))v=nullptr;fsx_bs.push_back(FsxBs{cur,v});}
    if(v){sv.bs=cur;sv.bs_set=true;ctx->OMSetBlendState(v,sv.bf,sv.sm);++fsx_hits;cur=nullptr;}}
   if(cur)cur->Release();}
  if(dev)dev->Release();
  return sv;
 }
 void fsx_post(ID3D11DeviceContext*ctx,FsxSaved&sv){
  if(sv.rs_set){ctx->RSSetState(sv.rs);if(sv.rs)sv.rs->Release();}
  if(sv.bs_set){ctx->OMSetBlendState(sv.bs,sv.bf,sv.sm);if(sv.bs)sv.bs->Release();}
 }
 /* Wave 7: unified diagnostic draw-hook poll (replaces 3 separate RMW poll counters per draw in dd_serve). */
 int draw_diag_active=-1;unsigned draw_diag_poll=0;
 __attribute__((noinline,cold)) bool draw_diag_refresh_slow(){
  const int nm=se_d3d11_run_switch64("se64.dsnullpsall")?2:se_d3d11_run_switch64("se64.dsnullps")?1:0;
  if(nm!=nullps_mode){std::fprintf(stderr,"d3d11 control dsnullps=%d (0 off 1 reduced-depth-range 2 all) hits=%llu\n",nm,nullps_hits);nullps_mode=nm;}
  const int lm=se_d3d11_run_switch64("se64.lrzflip")?1:0;
  if(lm!=lrz_mode){std::fprintf(stderr,"d3d11 control lrzflip=%d flips=%llu\n",lm,lrz_flips);lrz_mode=lm;}
  const int fm=(se_d3d11_run_switch64("se64.fsnocull")?1:0)|(se_d3d11_run_switch64("se64.fsnobias")?2:0)|(se_d3d11_run_switch64("se64.fswmask")?4:0);
  if(fm!=fsx_mode){std::fprintf(stderr,"d3d11 control fsx nocull=%d nobias=%d wmask=%d hits=%llu\n",fm&1,(fm>>1)&1,(fm>>2)&1,fsx_hits);fsx_mode=fm;}
  draw_diag_active=(nm>0||lm>0||fm>0)?1:0;
  return draw_diag_active!=0;
 }
 inline __attribute__((always_inline)) bool draw_diag_needed(){
  if(__builtin_expect(draw_diag_active<0,0))return draw_diag_refresh_slow();
  return draw_diag_active!=0;
 }
 void release_diag_caches(){
  for(auto&e:dsdiag_cache)for(unsigned i=0;i<4;++i)if(e.v[i]){e.v[i]->Release();e.v[i]=nullptr;}
  dsdiag_cache.clear();
  for(auto&e:eqb_rs_cache)if(e.v){e.v->Release();e.v=nullptr;}
  eqb_rs_cache.clear();
  for(auto&e:lrz_blends)if(e.masked){e.masked->Release();e.masked=nullptr;}
  lrz_blends.clear();
  for(auto&e:fsx_rs)if(e.v){e.v->Release();e.v=nullptr;}
  fsx_rs.clear();
  for(auto&e:fsx_bs)if(e.v){e.v->Release();e.v=nullptr;}
  fsx_bs.clear();
  if(nullps_ps){nullps_ps->Release();nullps_ps=nullptr;}
  if(zfill_lrz_ds){zfill_lrz_ds->Release();zfill_lrz_ds=nullptr;}
  if(zfill_lrz_bs){zfill_lrz_bs->Release();zfill_lrz_bs=nullptr;}
  zfill_lrz_failed=false;zfill_lrz_armed=true;
  dseqd0_dsvs.clear();dseqd0_dst_res=nullptr;dseqd0_src_res=nullptr;
 }
 void evict_diag_state(unsigned r,IUnknown*orig){
  if(!orig)return;
  if(r==9){
   if((IUnknown*)dseqd0_dst_res==orig||(IUnknown*)dseqd0_src_res==orig){dseqd0_dst_res=nullptr;dseqd0_src_res=nullptr;}
   for(size_t i=0;i<dseqd0_dsvs.size();){
    if((IUnknown*)dseqd0_dsvs[i].res==orig){dseqd0_dsvs[i]=dseqd0_dsvs.back();dseqd0_dsvs.pop_back();}
    else ++i;
   }
  }else if(r==13){
   for(size_t i=0;i<dseqd0_dsvs.size();){
    if((IUnknown*)dseqd0_dsvs[i].dsv==orig){dseqd0_dsvs[i]=dseqd0_dsvs.back();dseqd0_dsvs.pop_back();}
    else ++i;
   }
  }else if(r==16&&!dsdiag_cache.empty()){
   for(size_t i=0;i<dsdiag_cache.size();++i){
    if((IUnknown*)dsdiag_cache[i].orig==orig){
     for(unsigned j=0;j<4;++j)if(dsdiag_cache[i].v[j])dsdiag_cache[i].v[j]->Release();
     dsdiag_cache[i]=dsdiag_cache.back();dsdiag_cache.pop_back();break;
    }
   }
  }else if(r==17){
   for(size_t i=0;i<eqb_rs_cache.size();++i){
    if((IUnknown*)eqb_rs_cache[i].orig==orig){
     if(eqb_rs_cache[i].v)eqb_rs_cache[i].v->Release();
     eqb_rs_cache[i]=eqb_rs_cache.back();eqb_rs_cache.pop_back();break;
    }
   }
   for(size_t i=0;i<fsx_rs.size();){
    if((IUnknown*)fsx_rs[i].orig==orig){
     if(fsx_rs[i].v)fsx_rs[i].v->Release();
     fsx_rs[i]=fsx_rs.back();fsx_rs.pop_back();
    }else ++i;
   }
  }else if(r==15){
   for(size_t i=0;i<lrz_blends.size();++i){
    if((IUnknown*)lrz_blends[i].orig==orig){
     if(lrz_blends[i].masked)lrz_blends[i].masked->Release();
     lrz_blends[i]=lrz_blends.back();lrz_blends.pop_back();break;
    }
   }
   for(size_t i=0;i<fsx_bs.size();++i){
    if((IUnknown*)fsx_bs[i].orig==orig){
     if(fsx_bs[i].v)fsx_bs[i].v->Release();
     fsx_bs[i]=fsx_bs.back();fsx_bs.pop_back();break;
    }
   }
  }
 }
 __attribute__((noinline,cold)) int lean_now_repoll64(){
  const char*e=std::getenv("SE64_BRIDGE_LEAN");
  lean_state=((e&&e[0]=='1'&&!e[1])||se_d3d11_run_switch64("se64.bridgelean"))?1:0;
  dd_cfg_ok=(dd_cfg_static&&lean_state==1)?1u:0u;
  const char*vdd=std::getenv("SE64_DD_DEDUP");
  const uint8_t want_dd=((vdd&&vdd[0]=='0'&&!vdd[1])||se_d3d11_run_switch64("se64.dddedupoff"))?0u:1u;
  if(want_dd!=dd_dedup_on){dd_cache.invalidate();dd_dedup_on=want_dd;std::fprintf(stderr,"d3d11 control dd_dedup=%u\n",(unsigned)dd_dedup_on);}
  const char*vdb=std::getenv("SE64_DD_BATCH");
  const uint8_t want_db=((vdb&&vdb[0]=='0'&&!vdb[1])||se_d3d11_run_switch64("se64.ddbatchoff"))?0u:1u;
  if(want_db!=dd_batch_on){dd_batch_on=want_db;std::fprintf(stderr,"d3d11 control dd_batch=%u\n",(unsigned)dd_batch_on);}
  return lean_state;
 }
 inline __attribute__((always_inline)) bool lean_now(){
  if(__builtin_expect(lean_state<0,0))return lean_now_repoll64()==1;
  return lean_state==1;
 }
 static constexpr const char*fastobj_option64(){return "SE64_D3D11_FASTOBJ";}
 static constexpr const char*fastdisp_option64(){return "SE64_D3D11_FASTDISP";}
 /* O(1) view->resource identity for fastdisp2 hazard tracking: objects[idx].parent is populated
  * for every bridge-created RTV/SRV/UAV/DSV; falls back to GetResource() only if unparented. */
 inline IUnknown*fastdisp_view_res(int idx)const{
  if(idx<0||(unsigned)idx>=kinds)return nullptr;
  const Object&o=objects[idx];
  if(o.parent)return o.parent;
  if(!o.native)return nullptr;
  ID3D11Resource*r=nullptr;
  static_cast<ID3D11View*>(o.native)->GetResource(&r);
  if(r)r->Release();
  return static_cast<IUnknown*>(r);
 }
 static constexpr uint64_t thunks=SE_D3D11_GUEST_THUNKS;
 static uint64_t thunk(unsigned kind,unsigned slot){
  if(kind<SE_D3D11_GUEST_LEGACY_CAPACITY)return thunks+(kind*256+slot)*UINT64_C(16);
  if(kind<SE_D3D11_GUEST_OVERFLOW1_LIMIT)return SE_D3D11_GUEST_OVERFLOW_THUNKS+((kind-SE_D3D11_GUEST_LEGACY_CAPACITY)*256+slot)*UINT64_C(16);
  return SE_D3D11_GUEST_OVERFLOW2_THUNKS+((kind-SE_D3D11_GUEST_OVERFLOW1_LIMIT)*256+slot)*UINT64_C(16);
 }
 static int stop(SeCpu*c){return c->error=SE_TARGET;}
 static int finish(SeCpu*c,uint32_t value){c->r[0]=value;c->rip=se_load(c,c->r[4],8);if(!c->error)c->r[4]+=8;return c->error;}
 /* R21 cpumain: reuse the return-slot host pointer already resolved by dispatch_body under the held reader gate. */
 inline __attribute__((always_inline)) int finish_fast(SeCpu*c,uint32_t value,const uint8_t*ret_ptr)const{
#ifdef SE64_BRIDGE_PTR64_H
  if(__builtin_expect(ret_ptr&&!cpumain_off()&&c->region_gate&&c->region_gate==se_bridge_tls_ptr64()->held&&!se_bridge_has_shadow64(c),1)){
   c->r[0]=value;c->rip=mapfuse_ld64(ret_ptr,c->r[4],8);if(!c->error)c->r[4]+=8;return c->error;
  }
#else
  (void)ret_ptr;
#endif
  return finish(c,value);
 }
 __attribute__((noinline,cold)) static unsigned guest_map_threshold_resolve64(){
  const char*v=std::getenv("SE64_D3D11_MAP_TIMING_US");
  if(!v||!*v)return UINT32_MAX;
  char*end=nullptr;unsigned long n=std::strtoul(v,&end,10);
  return end&&!*end?(unsigned)std::min<unsigned long>(n,UINT32_MAX):UINT32_MAX;
 }
 __attribute__((noinline,cold)) static HRESULT guest_map_timed64(SeCpu*c,ID3D11DeviceContext*context,ID3D11Resource*resource,UINT subresource,UINT type,UINT flags,const char*kind,UINT usage,UINT cpu_access,UINT bind,UINT width,UINT height,DXGI_FORMAT format,D3D11_MAPPED_SUBRESOURCE*out,unsigned threshold_us){
  const auto begin=std::chrono::steady_clock::now();HRESULT hr=context->Map(resource,subresource,(D3D11_MAP)type,flags,out);const auto elapsed=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-begin).count();
  if((uint64_t)elapsed>=threshold_us)std::fprintf(stderr,"d3d11_guest_map pc=0x%llx type=%s usage=%u map=%u flags=%u cpu=0x%x bind=0x%x extent=%ux%u format=%u sub=%u wait_us=%lld hr=0x%08x\n",(unsigned long long)se_load(c,c->r[4],8),kind,usage,type,flags,cpu_access,bind,width,height,(unsigned)format,subresource,(long long)elapsed,(unsigned)hr);
  return hr;
 }
 static inline __attribute__((always_inline)) HRESULT guest_map(SeCpu*c,ID3D11DeviceContext*context,ID3D11Resource*resource,UINT subresource,UINT type,UINT flags,const char*kind,UINT usage,UINT cpu_access,UINT bind,UINT width,UINT height,DXGI_FORMAT format,D3D11_MAPPED_SUBRESOURCE*out){
  static int resolved=0;
  static unsigned threshold_us=UINT32_MAX;
  if(__builtin_expect(!__atomic_load_n(&resolved,__ATOMIC_RELAXED),0)){
   __atomic_store_n(&threshold_us,guest_map_threshold_resolve64(),__ATOMIC_RELAXED);
   __atomic_store_n(&resolved,1,__ATOMIC_RELAXED);
  }
  const unsigned thr=__atomic_load_n(&threshold_us,__ATOMIC_RELAXED);
  if(__builtin_expect(thr==UINT32_MAX,1))return context->Map(resource,subresource,(D3D11_MAP)type,flags,out);
  return guest_map_timed64(c,context,resource,subresource,type,flags,kind,usage,cpu_access,bind,width,height,format,out,thr);
 }
 static unsigned slots(unsigned kind){return (kind==24||kind==25)?11:(kind==21||kind==22||kind==23||kind==26||kind==27||kind==28||kind==29)?7:kind==20?14:(kind==19?9:(kind==18?11:(kind>=14?8:(kind>=10?9:(kind==8?18:(kind>3?11:(kind>1?3:(kind?115:43))))))));}
 /* The first16384 addresses are frozen. New tables fit16 entries and are
  * contiguous; the allocation guard below rejects larger role tables. */
 uint64_t proxy(unsigned kind)const{
  if(kind>=SE_D3D11_GUEST_COMPACT_START)return base+SE_D3D11_GUEST_COMPACT_PROXY_OFFSET+(kind-SE_D3D11_GUEST_COMPACT_START)*16;
  if(kind>=4096)return base+(kind/4096)*UINT64_C(0x2000000)+0x1000000+(kind%4096)*16;
  return kind<256?base+0x8000+kind*16:(kind<512?base+0x208000+(kind-256)*16:(kind<1024?base+0x408000+(kind-512)*16:base+0x1008000+(kind-1024)*16));
 }
 uint64_t table(unsigned kind)const{
  if(kind>=SE_D3D11_GUEST_COMPACT_START)return base+SE_D3D11_GUEST_COMPACT_TABLE_OFFSET+(kind-SE_D3D11_GUEST_COMPACT_START)*SE_D3D11_GUEST_COMPACT_TABLE_STRIDE;
  if(kind>=4096)return base+(kind/4096)*UINT64_C(0x2000000)+(kind%4096)*UINT64_C(0x1000);
  uint64_t offset=(kind>=8?(kind+1):kind)*UINT64_C(0x1000);if(offset>=0x208000)offset+=0x1000;if(offset>=0x408000)offset+=0x2000;return base+offset;
 }
 int object(SeCpu*c,uint64_t p)const{
  if(p<base)return -1;uint64_t offset=p-base,index;
  if(offset>=0x8000&&offset<0x9000)index=(offset-0x8000)/16;
  else if(offset>=0x208000&&offset<0x209000)index=256+(offset-0x208000)/16;
  else if(offset>=0x408000&&offset<0x40a000)index=512+(offset-0x408000)/16;
  else if(offset>=0x1008000&&offset<0x1014000)index=1024+(offset-0x1008000)/16;
  else if(offset>=SE_D3D11_GUEST_COMPACT_PROXY_OFFSET&&offset-SE_D3D11_GUEST_COMPACT_PROXY_OFFSET<(kinds-SE_D3D11_GUEST_COMPACT_START)*UINT64_C(16))index=SE_D3D11_GUEST_COMPACT_START+(offset-SE_D3D11_GUEST_COMPACT_PROXY_OFFSET)/16;
  else{
   uint64_t bank=offset/0x2000000,local=offset%0x2000000;
   if(bank<1||bank>3||local<0x1000000||local>=0x1010000)return -1;
   index=bank*4096+(local-0x1000000)/16;
  }
  if((offset&15)||index>=kinds)return -1;const auto&o=objects[index];
  if(!o.references||!o.native)return -1;
  if(fastobj)return (int)index; /* d3dcost1: the word never routed the call (see FASTDISP block) */
  return se_load(c,p,8)==table((unsigned)index)?(int)index:-1;
 }
 unsigned parent_role(const Object&o)const{return o.parent&&o.parent_slot<kinds&&objects[o.parent_slot].native==o.parent?objects[o.parent_slot].role:UINT32_MAX;}
 bool mapped_native(IUnknown*native)const{if(!native)return false;for(const auto&m:maps)if(native==m.resource||native==m.context)return true;return false;}
 bool pinned(IUnknown*native)const{if(!native)return false;for(const auto&m:maps)if(native==m.resource||native==m.context)return true;for(const auto&o:objects)if(o.references&&o.parent==native)return true;return false;}
 bool is_pinned_slot(unsigned index)const{
  if(!fastadopt||!adopt_meta)return index<kinds&&pinned(objects[index].native);
  if(index>=kinds||!objects[index].native)return false;
  return adopt_meta[index].child_pins>0||mapped_native(objects[index].native);
 }
 static bool same_identity(IUnknown*a,IUnknown*b){
  if(a==b)return true;if(!a||!b)return false;IUnknown*ia=nullptr,*ib=nullptr;
  HRESULT ha=a->QueryInterface(__uuidof(IUnknown),reinterpret_cast<void**>(&ia));
  HRESULT hb=b->QueryInterface(__uuidof(IUnknown),reinterpret_cast<void**>(&ib));
  bool equal=SUCCEEDED(ha)&&SUCCEEDED(hb)&&ia&&ib&&ia==ib;if(ia)ia->Release();if(ib)ib->Release();return equal;
 }
 bool available(unsigned index)const{return !objects[index].references&&!is_pinned_slot(index);}
 int prepare_slot(SeCpu*c,unsigned index,unsigned role){
  if(index>=kinds||role>29||(index>=SE_D3D11_GUEST_COMPACT_START&&slots(role)>SE_D3D11_GUEST_COMPACT_TABLE_STRIDE/8)||!se_ptr(c,table(index),slots(role)*8,1)||!se_ptr(c,proxy(index),8,1))return c->error?c->error:stop(c);
  if(fastadopt){adopt_index_remove(index);if(adopt_meta)adopt_meta[index]=AdoptMeta{};}
  objects[index]=Object{};objects[index].role=role;dd_cache.invalidate();if(fastdisp_state)fastdisp_state->on_slot_changed(index); /* fastdisp2: slot identity changed */
  for(unsigned slot=0;slot<slots(role);++slot)se_store(c,table(index)+slot*8,thunk(index,slot),8);
  se_store(c,proxy(index),table(index),8);return c->error;
 }
 int reserve_slot(SeCpu*c,unsigned role,unsigned preferred){
  if(fastadopt&&last_reserved>=12u&&last_reserved<kinds&&available(last_reserved)&&!recently_dead(last_reserved)&&last_reserved<free_hint)free_hint=last_reserved;
  unsigned index=preferred;
  if(index>=kinds||!available(index)||recently_dead(index)){
   if(fastadopt){
    for(index=free_hint;index<kinds&&(!available(index)||recently_dead(index));++index){}
    if(index<kinds)free_hint=index+1u;
   }else{
    for(index=12;index<kinds&&(!available(index)||recently_dead(index));++index){}
   }
  }
  if(index==kinds){for(index=12;index<kinds&&!available(index);++index){}} /* quarantine is only a preference */
  if(index==kinds){
   unsigned referenced=0,pinned_only=0,roles[30]={};
   for(unsigned i=0;i<kinds;++i){const auto&o=objects[i];if(o.references){++referenced;if(o.role<30)++roles[o.role];}else if(is_pinned_slot(i))++pinned_only;}
   std::fprintf(stderr,"d3d11_registry_full capacity=%u requested_role=%u referenced=%u pinned_only=%u",kinds,role,referenced,pinned_only);
   for(unsigned r=0;r<30;++r)if(roles[r])std::fprintf(stderr," role%u=%u",r,roles[r]);std::fputc('\n',stderr);
   stop(c);return -1;
  }
  if(prepare_slot(c,index,role))return -1;
  if(fastadopt)last_reserved=index;
  return (int)index;
 }
 /* Caller supplies one owned native reference. A live view pins its parent
  * identity even after all guest references to that texture are released.
  * Context bindings/getters are not implemented or claimed by this profile. */
 int adopt(SeCpu*c,IUnknown*native,unsigned role,unsigned preferred){
  if(fastadopt&&adopt_buckets&&adopt_meta){
   IUnknown*canon=canonical_unknown(native);
   if(canon){
    unsigned best=kinds,h=adopt_hash(canon);
    for(unsigned probe=0;probe<adopt_cap;++probe){
     const AdoptBucket&b=adopt_buckets[h];
     if(!b.canon)break;
     if(b.canon==canon){
      const unsigned i=b.slot;
      const bool default_buffer=role==18&&i>=4u&&i<8u&&objects[i].role==i;
      if((objects[i].role==role||default_buffer)&&(objects[i].references||is_pinned_slot(i))){
       if(i<best)best=i;
      }
     }
     h=(h+1u)&(adopt_cap-1u);
    }
    if(best<kinds){
     if(objects[best].references==UINT32_MAX){stop(c);return -1;}
     const uint32_t prev=objects[best].references;
     ++objects[best].references;
     if(!prev&&objects[best].parent&&!adopt_meta[best].parent_pinned&&objects[best].parent_slot<kinds&&objects[objects[best].parent_slot].native==objects[best].parent){
      ++adopt_meta[objects[best].parent_slot].child_pins;adopt_meta[best].parent_pinned=1;
     }
     return (int)best;
    }
    int index=reserve_slot(c,role,preferred);if(index<0)return -1;
    objects[index].native=native;objects[index].references=1;
    adopt_index_insert((unsigned)index,canon);
    return index;
   }
  }
  /* DEFAULT buffers occupy the first resource identities (slots 4..7). Get*
   * returns AddRef'd pointers to those same COM objects, so include them in
   * the identity search or getters manufacture duplicate guest interfaces. */
  for(unsigned i=4;i<kinds;++i){
   const bool default_buffer=role==18&&i>=4&&i<8&&objects[i].role==i;
   if((objects[i].role==role||default_buffer)&&(objects[i].references||pinned(objects[i].native))&&same_identity(objects[i].native,native)){
   if(objects[i].references==UINT32_MAX){stop(c);return -1;}++objects[i].references;return (int)i;
   }
  }
  int index=reserve_slot(c,role,preferred);if(index<0)return -1;
  objects[index].native=native;objects[index].references=1;
  if(fastadopt)register_slot_identity((unsigned)index);
  return index;
 }
public:
 explicit SeD3D11GuestBridge(uint64_t guest_base):base(guest_base){cpumain_disabled=cpumain_env_off64();prof.armed=prof_env64()||se_d3d11_run_switch64("se64.d3d11prof");const char*v=std::getenv(fastdisp_option64());bool want_fd=(v&&v[0]=='1'&&!v[1])||se_d3d11_run_switch64("se64.fastdisp");if(want_fd){fastdisp_state.reset(new(std::nothrow)se64_fastdisp::State());if(fastdisp_state&&fastdisp_state->init(kinds))fastdisp=true;else fastdisp_state.reset();}const char*vo=std::getenv(fastobj_option64());fastobj=fastdisp||(vo&&vo[0]=='1'&&!vo[1])||se_d3d11_run_switch64("se64.fastobj");const char*va=std::getenv(fastadopt_option64());bool want_fa=(va&&va[0]=='1'&&!va[1])||se_d3d11_run_switch64("se64.fastadopt");if(want_fa){adopt_buckets.reset(new(std::nothrow)AdoptBucket[adopt_cap]);recent_marks.reset(new(std::nothrow)uint8_t[kinds]{});adopt_meta.reset(new(std::nothrow)AdoptMeta[kinds]{});if(adopt_buckets&&recent_marks&&adopt_meta)fastadopt=true;else{adopt_buckets.reset();recent_marks.reset();adopt_meta.reset();}}dd_ctx_guest=base+0x8010;dd_cfg_static=(!prof.armed&&fastobj&&!fastdisp&&!cpumain_disabled)?1u:0u;dd_cfg_ok=0;dd_map_ready=0;const char*vdd=std::getenv("SE64_DD_DEDUP");dd_dedup_on=((vdd&&vdd[0]=='0'&&!vdd[1])||se_d3d11_run_switch64("se64.dddedupoff"))?0u:1u;const char*vdb=std::getenv("SE64_DD_BATCH");dd_batch_on=((vdb&&vdb[0]=='0'&&!vdb[1])||se_d3d11_run_switch64("se64.ddbatchoff"))?0u:1u;const char*vdf=std::getenv("SE64_DD_DXVK_FUSED");const bool want_df=!((vdf&&vdf[0]=='0'&&!vdf[1])||se_d3d11_run_switch64("se64.dddxvkfusedoff"));dd_dxvk_fused_draw=want_df?se64_dxvk_ib_vb0_draw_indexed64:nullptr;dd_dxvk_upload_cb=want_df?se64_dxvk_upload_cb64:nullptr;dd_dxvk_exec_batch=want_df?se64_dxvk_exec_batch64:nullptr;dd_cache.invalidate();std::fprintf(stderr,"d3d11 control fastadopt=%d fastdisp=%d fastobj=%d dd_dedup=%u dd_batch=%u dd_dxvk_fused=%d dd_dxvk_exec_batch=%d\n",fastadopt?1:0,fastdisp?1:0,fastobj?1:0,(unsigned)dd_dedup_on,(unsigned)dd_batch_on,(dd_dxvk_fused_draw&&dd_dxvk_upload_cb)?1:0,dd_dxvk_exec_batch?1:0); /* root: run-dir switch files, libmain drops non-allow-listed env keys */}
 bool fastadopt_armed()const{return fastadopt;}
 /* d3dmap1: the chunk arm resolves at FIRST USE (chunks_armed), not here - the driver arms the
  * identity-window env before the first Map, which can be after provider creation. */
 inline __attribute__((always_inline)) int chunks_armed(){
  if(__builtin_expect(map_chunks.arm_resolved,1))return map_chunks.armed;
  return se_d3d11_chunks_arm64(&map_chunks,(int)identity_windows());
 }
#include "bfl64.hpp" /* R21 se64-bridgefast: lean fast lane (members; used only by se_d3d11_guest_dispatch_scoped64 with se64.bfl on) */
#include "dd64.hpp" /* R21 se64-d3ddirect: direct-path bridge lane (members; used only by se_d3d11_dd_serve64) */
 /* d3dcost1 census entry: one branch on the resolved arm flag, then the unchanged body. */
 int dispatch(SeCpu*c,uint64_t target){
  if(!prof.armed)return dispatch_body(c,target);
  const uint64_t begin=prof_now64();
  const int rc=dispatch_body(c,target);
  uint64_t number;unsigned bank=0;
  if(target>=thunks&&target-thunks<SE_D3D11_GUEST_THUNK_BANK_BYTES)number=target-thunks;
  else if(target>=SE_D3D11_GUEST_OVERFLOW_THUNKS&&target-SE_D3D11_GUEST_OVERFLOW_THUNKS<SE_D3D11_GUEST_OVERFLOW_THUNK_BYTES){number=target-SE_D3D11_GUEST_OVERFLOW_THUNKS;bank=SE_D3D11_GUEST_LEGACY_CAPACITY;}
  else if(target>=SE_D3D11_GUEST_OVERFLOW2_THUNKS&&target-SE_D3D11_GUEST_OVERFLOW2_THUNKS<SE_D3D11_GUEST_OVERFLOW2_THUNK_BYTES){number=target-SE_D3D11_GUEST_OVERFLOW2_THUNKS;bank=SE_D3D11_GUEST_OVERFLOW1_LIMIT;}
  else number=1; /* out-of-bank target: odd -> the other bucket, the body's stop keeps rc */
  unsigned role=UINT32_MAX,slot=0;
  if(!(number%16)){number/=16;const unsigned kind=bank+(unsigned)(number/256);slot=(unsigned)(number%256);role=kind<kinds?objects[kind].role:UINT32_MAX;}
  prof_note(role,slot,prof_now64()-begin,rc);
  return rc;
 }
 bool prof_armed()const{return prof.armed;}
 int fast_flags()const{return (fastobj?1:0)|(fastdisp?2:0);} /* hotpath3: bit0 fastobj, bit1 fastdisp memo */
 void prof_report(std::FILE*out){
  if(!out)return;
  std::fprintf(out,"d3d11prof_begin armed=%d option=%s\n",prof.armed?1:0,prof_option64());
  uint64_t total_calls=0,total_ns=0;
  for(unsigned role=0;role<Prof::roles;++role)for(unsigned slot=0;slot<Prof::slots;++slot)if(prof.calls[role][slot]){
   total_calls+=prof.calls[role][slot];total_ns+=prof.ns[role][slot];
   std::fprintf(out,"d3d11prof role=%u slot=%u calls=%llu ns=%llu avg_ns=%llu\n",role,slot,
    (unsigned long long)prof.calls[role][slot],(unsigned long long)prof.ns[role][slot],
    (unsigned long long)(prof.calls[role][slot]?prof.ns[role][slot]/prof.calls[role][slot]:0));}
  std::fprintf(out,"d3d11prof_end total_calls=%llu total_ns=%llu other_calls=%llu other_ns=%llu stops=%llu\n",
   (unsigned long long)total_calls,(unsigned long long)total_ns,
   (unsigned long long)prof.other_calls,(unsigned long long)prof.other_ns,(unsigned long long)prof.stops);
 }
 SeD3D11GuestBridge(const SeD3D11GuestBridge&)=delete;
 ~SeD3D11GuestBridge(){
  if(fastdisp_state)fastdisp_state->log_stats("shutdown");
  tileopt.release();
  shadowopt.release();
  for(unsigned k=0;k<SE_D3D11_GUEST_MAP_WINDOWS;++k)if(maps[k].resource){
   // A broken embedding revoke contract must never leave a guest UAF.
   if(!maps[k].chunked&&
      se_gate_yield64(mapping.revoke,nullptr,mapping.context,guest_of(k),maps[k].data,maps[k].bytes))std::abort();
   if(!maps[k].stale)maps[k].context->Unmap(maps[k].resource,maps[k].subresource);release_mapping_refs(k);
  }
  for(unsigned k=0;k<map_chunks.count;++k)if(map_chunks.chunks[k].anchor){ /* d3dmap1: the chunk pins */
   ((IUnknown*)map_chunks.chunks[k].anchor)->Release();map_chunks.chunks[k].anchor=nullptr;}
  gputime.release();
  release_diag_caches();
  for(int k=(int)kinds-1;k>=0;--k)while(objects[k].references){--objects[k].references;objects[k].native->Release();}}
 int set_mapping(const SeD3D11GuestMapping&m){if(any_mapped()||!m.check||!m.publish||!m.revoke)return SE_TARGET;mapping=m;dd_map_ready=0;return SE_OK;}
 bool live()const{if(any_window())return true;for(const auto&o:objects)if(o.references)return true;return false;}
 /* Added (iOS): the native device (slot 0) for the app's background pause (guest_bridge_api.cpp). */
 ID3D11Device*ios_device()const{return static_cast<ID3D11Device*>(objects[0].native);}
 /* SE64_D3D11_SINGLE_VIEWPORT: unset/empty = strict default. "1" = documented
  * single-viewport profile for the game driver on GPUs without Vulkan
  * multiViewport: the native backend's multiViewport device requirement is
  * relaxed by forwarding its test-profile variable (the relaxation itself
  * lives in the private native build), and the bridge refuses more than one
  * viewport per RSSetViewports so the loss stays explicit. Any other value is
  * a configuration error and stops. */
 int apply_single_viewport_option(SeCpu*c){
  const char*value=std::getenv("SE64_D3D11_SINGLE_VIEWPORT");
  if(!value||!value[0]){single_viewport_profile=false;return 0;}
  if(std::strcmp(value,"1"))return stop(c);
  single_viewport_profile=true;
  const char*probe=std::getenv("SE64_D3D11_SINGLE_VIEWPORT_PROBE");
  if(probe&&probe[0]&&std::strcmp(probe,"1"))return stop(c); /* conflicting backend profile */
  if(!probe||!probe[0]){if(::setenv("SE64_D3D11_SINGLE_VIEWPORT_PROBE","1",1))return stop(c);
   std::fprintf(stderr,"se64_d3d11_single_viewport_profile=1 (SE64_D3D11_SINGLE_VIEWPORT): multi-viewport draws refused\n");}
  return 0;
 }
 int initialize(SeCpu*c){
  if(live()||!base||(base&0xffff)||base>UINT64_MAX-SE_D3D11_GUEST_MEMORY_BYTES)return stop(c);
  bool requested_upload_mmap=false;
  if(!se_upload_mapping_option64(std::getenv("SE64_D3D11_MMAP_UPLOADS"),requested_upload_mmap))return stop(c);
  uint8_t*p=se_ptr(c,base,0x10000,1);if(!p)return c->error;std::memset(p,0,0x10000);
  for(auto&o:objects)o=Object{};maps_used_mask=0;so_targets_bound=false;vp_narrow_known=false;vp_narrow=false;release_diag_caches();tileopt.reset();shadowopt.reset();gputime.on_clear_state();if(fastdisp_state)fastdisp_state->reset();
  recent_count=0;recent_head=0;free_hint=12u;last_reserved=UINT32_MAX;
  if(fastadopt){if(adopt_buckets)std::fill_n(adopt_buckets.get(),adopt_cap,AdoptBucket{});if(recent_marks)std::memset(recent_marks.get(),0,kinds);if(adopt_meta)std::fill_n(adopt_meta.get(),kinds,AdoptMeta{});}
  upload_mmap_profile=requested_upload_mmap;
  if(int rc=apply_single_viewport_option(c))return rc;
  /* Existing64KiB callers retain the original bootstrap slots. Larger
   * embeddings map SE_D3D11_GUEST_MEMORY_BYTES for the bounded registry; tables/proxies are lazy. */
  for(unsigned k=0;k<13;++k)if(prepare_slot(c,k,k==12?9:k))return c->error;
  return c->error;
 }
// Block-compressed formats with initial data: bytes per 4x4 block, 0 = not admitted
// (typeless/other formats stop). Payload rows are copied byte-exactly.
// Bytes per texel of the uncompressed formats the bridge copies verbatim (0 = not admitted).
static inline unsigned plain_texel_bytes(DXGI_FORMAT f){
 switch(f){case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:case DXGI_FORMAT_R8G8B8A8_TYPELESS:case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:case DXGI_FORMAT_B8G8R8X8_UNORM:case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:case DXGI_FORMAT_R32_FLOAT:case DXGI_FORMAT_R32_UINT:case DXGI_FORMAT_R16G16_FLOAT:case DXGI_FORMAT_R10G10B10A2_UNORM:case DXGI_FORMAT_R11G11B10_FLOAT:case DXGI_FORMAT_R16G16_UNORM:case DXGI_FORMAT_R16G16_SNORM:case DXGI_FORMAT_R16G16_UINT:case DXGI_FORMAT_R8G8B8A8_SNORM:case DXGI_FORMAT_R8G8B8A8_UINT:case DXGI_FORMAT_R9G9B9E5_SHAREDEXP:case DXGI_FORMAT_R32_SINT:return 4;
  case DXGI_FORMAT_R16G16B16A16_FLOAT:case DXGI_FORMAT_R32G32_FLOAT:case DXGI_FORMAT_R16G16B16A16_UNORM:case DXGI_FORMAT_R16G16B16A16_SNORM:case DXGI_FORMAT_R16G16B16A16_UINT:return 8;case DXGI_FORMAT_R32G32B32A32_FLOAT:return 16;
  case DXGI_FORMAT_R8_UNORM:case DXGI_FORMAT_A8_UNORM:case DXGI_FORMAT_R8_SNORM:case DXGI_FORMAT_R8_UINT:case DXGI_FORMAT_R8_SINT:return 1;
  case DXGI_FORMAT_R16_FLOAT:case DXGI_FORMAT_R8G8_UNORM:case DXGI_FORMAT_R16_UNORM:case DXGI_FORMAT_R8G8_SNORM:case DXGI_FORMAT_R16_SNORM:case DXGI_FORMAT_R16_UINT:case DXGI_FORMAT_R16_SINT:
  case DXGI_FORMAT_B5G6R5_UNORM:case DXGI_FORMAT_B5G5R5A1_UNORM:case DXGI_FORMAT_B4G4R4A4_UNORM:return 2;default:return 0;}
}
/* Formats admitted for identity GPU copies.  This intentionally differs from
 * plain_texel_bytes: depth/typeless depth resources may be copied and staged,
 * but the guest UpdateSubresource path does not pretend they are ordinary CPU
 * upload formats. */
/* Typed resolves may name the typed view format of a typeless resource. Keep
 * the admitted families explicit; no depth resolve or format substitution. */
static inline bool resolve_color_format(DXGI_FORMAT resource,DXGI_FORMAT typed){
 if(resource==typed)return true;
 switch(resource){
  case DXGI_FORMAT_R8G8B8A8_TYPELESS:return typed==DXGI_FORMAT_R8G8B8A8_UNORM||typed==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
  case DXGI_FORMAT_R16G16B16A16_TYPELESS:return typed==DXGI_FORMAT_R16G16B16A16_FLOAT;
  case DXGI_FORMAT_R32G32_TYPELESS:return typed==DXGI_FORMAT_R32G32_FLOAT;
  case DXGI_FORMAT_R16G16_TYPELESS:return typed==DXGI_FORMAT_R16G16_FLOAT;
  case DXGI_FORMAT_R16_TYPELESS:return typed==DXGI_FORMAT_R16_FLOAT;
  case DXGI_FORMAT_R32_TYPELESS:return typed==DXGI_FORMAT_R32_FLOAT;
  case DXGI_FORMAT_R10G10B10A2_TYPELESS:return typed==DXGI_FORMAT_R10G10B10A2_UNORM;
  default:return false;
 }
}
static inline unsigned copy_texel_bytes(DXGI_FORMAT f){
 switch(f){
  case DXGI_FORMAT_R32_TYPELESS:case DXGI_FORMAT_D32_FLOAT:case DXGI_FORMAT_R32_FLOAT:
  case DXGI_FORMAT_R32_UINT:case DXGI_FORMAT_R24G8_TYPELESS:case DXGI_FORMAT_D24_UNORM_S8_UINT:
  case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:case DXGI_FORMAT_X24_TYPELESS_G8_UINT:return 4;
  case DXGI_FORMAT_R16_TYPELESS:case DXGI_FORMAT_D16_UNORM:return 2;
  case DXGI_FORMAT_R32G8X24_TYPELESS:case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
  case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:case DXGI_FORMAT_X32_TYPELESS_G8X24_UINT:return 8;
  default:return plain_texel_bytes(f);
 }
}
static inline unsigned bc_block_bytes(DXGI_FORMAT f){
 switch(f){case DXGI_FORMAT_BC1_UNORM:case DXGI_FORMAT_BC1_UNORM_SRGB:case DXGI_FORMAT_BC4_UNORM:case DXGI_FORMAT_BC4_SNORM:return 8;
 case DXGI_FORMAT_BC2_UNORM:case DXGI_FORMAT_BC2_UNORM_SRGB:case DXGI_FORMAT_BC3_UNORM:case DXGI_FORMAT_BC3_UNORM_SRGB:case DXGI_FORMAT_BC5_UNORM:case DXGI_FORMAT_BC5_SNORM:
 case DXGI_FORMAT_BC6H_UF16:case DXGI_FORMAT_BC6H_SF16:case DXGI_FORMAT_BC7_UNORM:case DXGI_FORMAT_BC7_UNORM_SRGB:return 16;default:return 0;}
}
#ifdef SE64_D3D11_PROBE_READBACK
 bool probe_texture_bc_subresource_bytes(SeCpu*c,uint64_t guest,uint32_t mip,uint32_t layer,const uint8_t*expected,uint32_t count){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=9||!expected||!objects[0].references||!objects[1].references)return false;
  auto*source=static_cast<ID3D11Texture2D*>(objects[index].native);D3D11_TEXTURE2D_DESC d{};source->GetDesc(&d);
  const unsigned block=bc_block_bytes(d.Format);if(!block||!d.Width||!d.Height||!d.MipLevels||d.MipLevels>15||mip>=d.MipLevels||layer>=d.ArraySize||d.SampleDesc.Count!=1||d.SampleDesc.Quality)return false;
  uint64_t width=std::max(1u,d.Width>>mip),height=std::max(1u,d.Height>>mip),row_bytes=((width+3)/4)*block,rows=(height+3)/4;if(row_bytes*rows!=count||count>max_texture_transfer_bytes)return false;
  d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.MiscFlags=0;
  ID3D11Texture2D*staging=nullptr;HRESULT hr=static_cast<ID3D11Device*>(objects[0].native)->CreateTexture2D(&d,nullptr,&staging);if(FAILED(hr)||!staging){if(staging)staging->Release();return false;}
  auto*context=static_cast<ID3D11DeviceContext*>(objects[1].native);context->CopyResource(staging,source);D3D11_MAPPED_SUBRESOURCE mapped{};const UINT subresource=D3D11CalcSubresource(mip,layer,d.MipLevels);hr=context->Map(staging,subresource,D3D11_MAP_READ,0,&mapped);
  bool equal=SUCCEEDED(hr)&&mapped.pData&&mapped.RowPitch>=row_bytes;
  if(SUCCEEDED(hr)){if(equal)for(uint64_t row=0;row<rows;++row)if(std::memcmp(static_cast<const uint8_t*>(mapped.pData)+row*mapped.RowPitch,expected+row*row_bytes,(size_t)row_bytes)){equal=false;break;}context->Unmap(staging,subresource);}staging->Release();return equal;
 }
 bool probe_texture2d_bc1_mip_bytes(SeCpu*c,uint64_t guest,uint32_t mip,const uint8_t*expected,uint32_t count){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=9)return false;
  D3D11_TEXTURE2D_DESC d{};static_cast<ID3D11Texture2D*>(objects[index].native)->GetDesc(&d);
  return d.ArraySize==1&&probe_texture_bc_subresource_bytes(c,guest,mip,0,expected,count);
 }
 bool probe_texture1d_description(SeCpu*c,uint64_t guest,uint32_t output[8]){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=25||!output)return false;
  D3D11_TEXTURE1D_DESC d{};static_cast<ID3D11Texture1D*>(objects[index].native)->GetDesc(&d);static_assert(sizeof(d)==32,"Texture1D descriptor");std::memcpy(output,&d,32);return true;
 }
 // Native pipeline readback for setter contracts: which=0 VS,1 PS,2 IL,3 RS,4 blend,5 depth,
 // 6 PS SRV slot, 7 PS sampler slot, 8 VS CB slot, 9 PS CB slot, 10 VB slot, 11 IB; value=slot.
 // d3dcost2: 25 VS SRV slot (the output-binding hazard contract reads VS back too).
 // Returns 1 if the bound native object equals the guest object (0 = NULL), plus *extra.
 int probe_pipeline(SeCpu*c,unsigned which,uint32_t value,uint64_t guest,uint32_t*extra){
  if(!c||!objects[1].references)return 0;auto*x=static_cast<ID3D11DeviceContext*>(objects[1].native);IUnknown*got=nullptr;uint32_t e=0;
  switch(which){
  case 0:{ID3D11VertexShader*v=nullptr;x->VSGetShader(&v,nullptr,nullptr);got=v;break;}
  case 1:{ID3D11PixelShader*v=nullptr;x->PSGetShader(&v,nullptr,nullptr);got=v;break;}
  case 2:{ID3D11InputLayout*v=nullptr;x->IAGetInputLayout(&v);got=v;break;}
  case 3:{ID3D11RasterizerState*v=nullptr;x->RSGetState(&v);got=v;break;}
  case 4:{ID3D11BlendState*v=nullptr;float f[4];UINT m=0;x->OMGetBlendState(&v,f,&m);got=v;e=m;break;}
  case 5:{ID3D11DepthStencilState*v=nullptr;UINT r=0;x->OMGetDepthStencilState(&v,&r);got=v;e=r;break;}
  case 6:{ID3D11ShaderResourceView*v=nullptr;x->PSGetShaderResources(value,1,&v);got=v;break;}
  case 7:{ID3D11SamplerState*v=nullptr;x->PSGetSamplers(value,1,&v);got=v;break;}
  case 8:{ID3D11Buffer*v=nullptr;x->VSGetConstantBuffers(value,1,&v);got=v;break;}
  case 9:{ID3D11Buffer*v=nullptr;x->PSGetConstantBuffers(value,1,&v);got=v;break;}
  case 10:{ID3D11Buffer*v=nullptr;UINT st=0,of=0;x->IAGetVertexBuffers(value,1,&v,&st,&of);got=v;e=st|(of<<16);break;}
  case 11:{ID3D11Buffer*v=nullptr;DXGI_FORMAT fm{};UINT of=0;x->IAGetIndexBuffer(&v,&fm,&of);got=v;e=(uint32_t)fm|(of<<16);break;}
  case 12:{ID3D11ShaderResourceView*v=nullptr;x->CSGetShaderResources(value,1,&v);got=v;break;}
  case 13:{ID3D11UnorderedAccessView*v=nullptr;x->CSGetUnorderedAccessViews(value,1,&v);got=v;break;}
  case 14:{ID3D11SamplerState*v=nullptr;x->CSGetSamplers(value,1,&v);got=v;break;}
  case 15:{ID3D11Buffer*v=nullptr;x->GSGetConstantBuffers(value,1,&v);got=v;break;}
  case 16:{ID3D11ComputeShader*v=nullptr;x->CSGetShader(&v,nullptr,nullptr);got=v;break;}
  case 17:{ID3D11GeometryShader*v=nullptr;x->GSGetShader(&v,nullptr,nullptr);got=v;break;}
  case 18:{ID3D11HullShader*v=nullptr;x->HSGetShader(&v,nullptr,nullptr);got=v;break;}
  case 19:{ID3D11DomainShader*v=nullptr;x->DSGetShader(&v,nullptr,nullptr);got=v;break;}
  case 20:{ID3D11ShaderResourceView*v=nullptr;x->GSGetShaderResources(value,1,&v);got=v;break;}
  case 21:{ID3D11ShaderResourceView*v=nullptr;x->HSGetShaderResources(value,1,&v);got=v;break;}
  case 22:{ID3D11ShaderResourceView*v=nullptr;x->DSGetShaderResources(value,1,&v);got=v;break;}
  case 23:{ID3D11SamplerState*v=nullptr;if(value==0)x->GSGetSamplers(0,1,&v);else if(value==1)x->HSGetSamplers(0,1,&v);else if(value==2)x->DSGetSamplers(0,1,&v);else return 0;got=v;break;}
  case 24:{ID3D11Buffer*v=nullptr;if(value==0)x->GSGetConstantBuffers(0,1,&v);else if(value==1)x->HSGetConstantBuffers(0,1,&v);else if(value==2)x->DSGetConstantBuffers(0,1,&v);else return 0;got=v;break;}
  case 25:{ID3D11ShaderResourceView*v=nullptr;x->VSGetShaderResources(value,1,&v);got=v;break;} /* d3dcost2 hazard contract */
  default:return 0;}
  void*want=nullptr;if(guest){int index=object(c,guest);c->error=0;want=index<0?(void*)1:objects[index].native;}
  int ok=(void*)got==want;if(got)got->Release();if(extra)*extra=e;return ok;
 }
 // Native OMGetRenderTargets compared with expected guest views (NULL guest = NULL native).
 bool probe_om_targets(SeCpu*c,const uint64_t*rtv_guests,uint32_t count,uint64_t dsv_guest){
  if(!c||count>D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT||!objects[1].references)return false;
  ID3D11RenderTargetView*views[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};ID3D11DepthStencilView*depth=nullptr;
  tileopt.before_om_get(static_cast<ID3D11DeviceContext*>(objects[1].native));
  static_cast<ID3D11DeviceContext*>(objects[1].native)->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,views,&depth);
  bool ok=true;
  for(uint32_t i=0;i<D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;++i){void*want=nullptr;if(i<count&&rtv_guests[i]){int index=object(c,rtv_guests[i]);want=index<0?(void*)1:objects[index].native;}if((void*)views[i]!=want)ok=false;if(views[i])views[i]->Release();}
  void*want=nullptr;if(dsv_guest){int index=object(c,dsv_guest);want=index<0?(void*)1:objects[index].native;}if((void*)depth!=want)ok=false;if(depth)depth->Release();
  c->error=0;return ok;
 }
 // Independent staging readback of the first texel of a DSV's subresource (D32F, D24S8, D16).
 bool probe_dsv_texel(SeCpu*c,uint64_t guest,float*depth,uint32_t*stencil){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=13||!depth||!stencil||any_mapped()||!objects[0].references||!objects[1].references)return false;
  auto*view=static_cast<ID3D11DepthStencilView*>(objects[index].native);D3D11_DEPTH_STENCIL_VIEW_DESC vd{};view->GetDesc(&vd);
  ID3D11Resource*resource=nullptr;view->GetResource(&resource);if(!resource)return false;
  auto*texture=static_cast<ID3D11Texture2D*>(resource);D3D11_TEXTURE2D_DESC d{};texture->GetDesc(&d);
  unsigned mip=0,slice=0;if(vd.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2D)mip=vd.Texture2D.MipSlice;else if(vd.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2DARRAY){mip=vd.Texture2DArray.MipSlice;slice=vd.Texture2DArray.FirstArraySlice;}else{resource->Release();return false;}
  D3D11_TEXTURE2D_DESC sd=d;sd.Width=std::max(1u,d.Width>>mip);sd.Height=std::max(1u,d.Height>>mip);sd.MipLevels=1;sd.ArraySize=1;sd.Usage=D3D11_USAGE_STAGING;sd.BindFlags=0;sd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;sd.MiscFlags=0;
  auto*device=static_cast<ID3D11Device*>(objects[0].native);ID3D11Texture2D*staging=nullptr;if(FAILED(device->CreateTexture2D(&sd,nullptr,&staging))||!staging){resource->Release();return false;}
  auto*context=static_cast<ID3D11DeviceContext*>(objects[1].native);context->CopySubresourceRegion(staging,0,0,0,0,resource,D3D11CalcSubresource(mip,slice,d.MipLevels),nullptr);resource->Release();
  D3D11_MAPPED_SUBRESOURCE m{};bool ok=SUCCEEDED(context->Map(staging,0,D3D11_MAP_READ,0,&m))&&m.pData;
  if(ok){uint32_t raw=0;
   if(vd.Format==DXGI_FORMAT_D32_FLOAT){std::memcpy(depth,m.pData,4);*stencil=0;}
   else if(vd.Format==DXGI_FORMAT_D24_UNORM_S8_UINT){std::memcpy(&raw,m.pData,4);*depth=(float)(raw&0xffffff)/16777215.0f;*stencil=raw>>24;}
   else if(vd.Format==DXGI_FORMAT_D16_UNORM){uint16_t v;std::memcpy(&v,m.pData,2);*depth=(float)v/65535.0f;*stencil=0;}
   else ok=false;
   context->Unmap(staging,0);}
  staging->Release();return ok;
 }
 bool probe_texture2d_description(SeCpu*c,uint64_t guest,uint32_t output[11]){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=9||!output)return false;
  D3D11_TEXTURE2D_DESC d{};static_cast<ID3D11Texture2D*>(objects[index].native)->GetDesc(&d);static_assert(sizeof(d)==44,"Texture2D descriptor");std::memcpy(output,&d,44);return true;
 }
 bool probe_texture1d_bytes(SeCpu*c,uint64_t guest,const uint8_t*expected,uint32_t count){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=25||!expected||any_mapped()||!objects[0].references||!objects[1].references)return false;
  auto*source=static_cast<ID3D11Texture1D*>(objects[index].native);D3D11_TEXTURE1D_DESC d{};source->GetDesc(&d);
  if(d.Format!=DXGI_FORMAT_R32_FLOAT||d.MipLevels!=1||d.ArraySize!=1||!d.Width||(uint64_t)d.Width*4!=count||count>SE_D3D11_GUEST_MAP_MAX_BYTES)return false;
  d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.MiscFlags=0;
  ID3D11Texture1D*staging=nullptr;HRESULT hr=static_cast<ID3D11Device*>(objects[0].native)->CreateTexture1D(&d,nullptr,&staging);if(FAILED(hr)||!staging){if(staging)staging->Release();return false;}
  auto*context=static_cast<ID3D11DeviceContext*>(objects[1].native);context->CopyResource(staging,source);D3D11_MAPPED_SUBRESOURCE m{};hr=context->Map(staging,0,D3D11_MAP_READ,0,&m);
  bool equal=SUCCEEDED(hr)&&m.pData&&m.RowPitch>=count&&!std::memcmp(m.pData,expected,count);if(SUCCEEDED(hr))context->Unmap(staging,0);staging->Release();return equal;
 }
 bool probe_frame_latency(SeCpu*c,uint64_t guest,uint32_t*output){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=20||!output)return false;
  UINT value=0;HRESULT hr=static_cast<IDXGIDevice1*>(objects[index].native)->GetMaximumFrameLatency(&value);if(FAILED(hr))return false;*output=value;return true;
 }
 /* Test-only staging oracle: compare tightly packed expected texels against
  * native Map pitches, independently of the guest upload's source layout. */
 bool probe_texture_upload_bytes(SeCpu*c,uint64_t guest,uint32_t sub,const uint8_t*expected,uint32_t count){
  int index=object(c,guest);if(c->error||index<0||!expected||any_mapped()||!objects[0].references||!objects[1].references)return false;
  ID3D11Resource*source=nullptr,*staging=nullptr;uint64_t width=0,height=1,depth=1;unsigned bpp=0;HRESULT hr=E_FAIL;
  auto*device=static_cast<ID3D11Device*>(objects[0].native);auto*context=static_cast<ID3D11DeviceContext*>(objects[1].native);
  if(objects[index].role==25){
   auto*t=static_cast<ID3D11Texture1D*>(objects[index].native);D3D11_TEXTURE1D_DESC d{};t->GetDesc(&d);
   if(!d.MipLevels||d.MipLevels>15||sub>=(uint64_t)d.MipLevels*d.ArraySize)return false;
   width=std::max(1u,d.Width>>(sub%d.MipLevels));bpp=plain_texel_bytes(d.Format);source=t;
   d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.MiscFlags=0;
   ID3D11Texture1D*s=nullptr;hr=device->CreateTexture1D(&d,nullptr,&s);staging=s;
  }else if(objects[index].role==24){
   auto*t=static_cast<ID3D11Texture3D*>(objects[index].native);D3D11_TEXTURE3D_DESC d{};t->GetDesc(&d);
   if(!d.MipLevels||d.MipLevels>12||sub>=d.MipLevels)return false;
   width=std::max(1u,d.Width>>sub);height=std::max(1u,d.Height>>sub);depth=std::max(1u,d.Depth>>sub);bpp=plain_texel_bytes(d.Format);source=t;
   d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.MiscFlags=0;
   ID3D11Texture3D*s=nullptr;hr=device->CreateTexture3D(&d,nullptr,&s);staging=s;
  }else return false;
  if(FAILED(hr)||!staging||!bpp||width*height*depth*bpp!=count||count>max_texture_transfer_bytes){if(staging)staging->Release();return false;}
  context->CopyResource(staging,source);D3D11_MAPPED_SUBRESOURCE m{};hr=context->Map(staging,sub,D3D11_MAP_READ,0,&m);
  bool equal=SUCCEEDED(hr)&&m.pData&&m.RowPitch>=width*bpp&&(depth==1||m.DepthPitch>=(height-1)*m.RowPitch+width*bpp);
  for(uint64_t z=0;equal&&z<depth;++z)for(uint64_t y=0;equal&&y<height;++y)
   equal=!std::memcmp(static_cast<const uint8_t*>(m.pData)+z*m.DepthPitch+y*m.RowPitch,expected+(z*height+y)*width*bpp,(size_t)(width*bpp));
  if(SUCCEEDED(hr))context->Unmap(staging,sub);staging->Release();return equal;
 }
 bool probe_query_description(SeCpu*c,uint64_t guest,uint32_t output[3]){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=19||!output)return false;
  D3D11_QUERY_DESC desc{};static_assert(sizeof(desc)==8,"native query layout");auto*query=static_cast<ID3D11Query*>(objects[index].native);query->GetDesc(&desc);output[0]=(uint32_t)desc.Query;output[1]=desc.MiscFlags;output[2]=query->GetDataSize();return true;
 }
 bool probe_buffer_description(SeCpu*c,uint64_t guest,uint32_t output[6]){
  int index=object(c,guest);if(c->error||index<0||!output||!((index>=4&&index<8)||objects[index].role==18))return false;
  D3D11_BUFFER_DESC desc{};static_assert(sizeof(desc)==24,"native buffer layout");static_cast<ID3D11Buffer*>(objects[index].native)->GetDesc(&desc);std::memcpy(output,&desc,24);return true;
 }
 bool probe_rasterizer_description(SeCpu*c,uint64_t guest,uint32_t output[10]){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=17||!output)return false;
  D3D11_RASTERIZER_DESC desc{};static_assert(sizeof(desc)==40,"native rasterizer layout");static_cast<ID3D11RasterizerState*>(objects[index].native)->GetDesc(&desc);std::memcpy(output,&desc,40);return true;
 }
 bool probe_depth_state_description(SeCpu*c,uint64_t guest,uint32_t output[13]){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=16||!output)return false;
  D3D11_DEPTH_STENCIL_DESC desc{};static_assert(sizeof(desc)==52,"native depth state layout");static_cast<ID3D11DepthStencilState*>(objects[index].native)->GetDesc(&desc);std::memcpy(output,&desc,52);return true;
 }
 bool probe_blend_description(SeCpu*c,uint64_t guest,uint32_t output[66]){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=15||!output)return false;
  D3D11_BLEND_DESC desc{};static_assert(sizeof(desc)==264,"native blend layout");static_cast<ID3D11BlendState*>(objects[index].native)->GetDesc(&desc);std::memcpy(output,&desc,264);return true;
 }
 bool probe_sampler_description(SeCpu*c,uint64_t guest,uint32_t output[13]){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=14||!output)return false;
  D3D11_SAMPLER_DESC desc{};static_assert(sizeof(desc)==52,"native sampler layout");static_cast<ID3D11SamplerState*>(objects[index].native)->GetDesc(&desc);std::memcpy(output,&desc,52);return true;
 }
 bool probe_backbuffer_color(const uint8_t expected[4]){
  if(!expected||!objects[8].references||!objects[0].references||!objects[1].references)return false;
  ID3D11Texture2D*buffer=nullptr;HRESULT hr=static_cast<IDXGISwapChain*>(objects[8].native)->GetBuffer(0,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&buffer));if(FAILED(hr)||!buffer)return false;
  return probe_owned_texture_color(buffer,expected);
 }
 bool probe_texture_color(SeCpu*c,uint64_t guest,const uint8_t expected[4],uint32_t mip=0,uint32_t layer=0){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=9||!expected||!objects[0].references||!objects[1].references)return false;
  auto*texture=static_cast<ID3D11Texture2D*>(objects[index].native);texture->AddRef();return probe_owned_texture_color(texture,expected,mip,layer);
 }
 bool probe_texture_pixels(SeCpu*c,uint64_t guest,const uint8_t*pixels,uint32_t bytes){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=9||!pixels||!objects[0].references||!objects[1].references)return false;
  auto*texture=static_cast<ID3D11Texture2D*>(objects[index].native);D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);if(!copy_texel_bytes(desc.Format)||(uint64_t)desc.Width*desc.Height*copy_texel_bytes(desc.Format)!=bytes)return false;
  texture->AddRef();return probe_owned_texture_color(texture,nullptr,0,0,pixels);
 }
 bool probe_texture_subresource_pixels(SeCpu*c,uint64_t guest,uint32_t mip,uint32_t layer,const uint8_t*pixels,uint32_t bytes){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=9||!pixels||!objects[0].references||!objects[1].references)return false;
  auto*texture=static_cast<ID3D11Texture2D*>(objects[index].native);D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);if(mip>=desc.MipLevels||!copy_texel_bytes(desc.Format))return false;
  if((uint64_t)std::max(1u,desc.Width>>mip)*std::max(1u,desc.Height>>mip)*copy_texel_bytes(desc.Format)!=bytes)return false;
  texture->AddRef();return probe_owned_texture_color(texture,nullptr,mip,layer,pixels);
 }
 bool probe_srv_description(SeCpu*c,uint64_t guest,uint32_t output[6]){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=11||!output)return false;
  D3D11_SHADER_RESOURCE_VIEW_DESC desc{};static_cast<ID3D11ShaderResourceView*>(objects[index].native)->GetDesc(&desc);
  output[0]=(uint32_t)desc.Format;output[1]=(uint32_t)desc.ViewDimension;output[2]=0;output[3]=0;output[4]=0;output[5]=0;
  if(desc.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D){output[2]=desc.Texture2D.MostDetailedMip;output[3]=desc.Texture2D.MipLevels;}
  else if(desc.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2DMS){/* Empty union. */}
  else if(desc.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2DMSARRAY){output[2]=desc.Texture2DMSArray.FirstArraySlice;output[3]=desc.Texture2DMSArray.ArraySize;}
  else if(desc.ViewDimension==D3D11_SRV_DIMENSION_BUFFEREX){output[2]=desc.BufferEx.FirstElement;output[3]=desc.BufferEx.NumElements;output[4]=desc.BufferEx.Flags;}
  else if(desc.ViewDimension==D3D11_SRV_DIMENSION_BUFFER){output[2]=desc.Buffer.FirstElement;output[3]=desc.Buffer.NumElements;}
  else if(desc.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2DARRAY){output[2]=desc.Texture2DArray.MostDetailedMip;output[3]=desc.Texture2DArray.MipLevels;output[4]=desc.Texture2DArray.FirstArraySlice;output[5]=desc.Texture2DArray.ArraySize;}
  else if(desc.ViewDimension==D3D11_SRV_DIMENSION_TEXTURECUBE){output[2]=desc.TextureCube.MostDetailedMip;output[3]=desc.TextureCube.MipLevels;}
  else if(desc.ViewDimension==D3D11_SRV_DIMENSION_TEXTURECUBEARRAY){output[2]=desc.TextureCubeArray.MostDetailedMip;output[3]=desc.TextureCubeArray.MipLevels;output[4]=desc.TextureCubeArray.First2DArrayFace;output[5]=desc.TextureCubeArray.NumCubes;}
  else if(desc.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE1D){output[2]=desc.Texture1D.MostDetailedMip;output[3]=desc.Texture1D.MipLevels;}
  else if(desc.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE3D){output[2]=desc.Texture3D.MostDetailedMip;output[3]=desc.Texture3D.MipLevels;}
  else return false;return true;
 }
 /* Test-only native view descriptors; no guest COM-slot admission change. */
 bool probe_rtv_description(SeCpu*c,uint64_t guest,uint32_t output[5]){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=10||!output)return false;
  D3D11_RENDER_TARGET_VIEW_DESC d{};static_assert(sizeof(d)==20,"Win64 RTV description");static_cast<ID3D11RenderTargetView*>(objects[index].native)->GetDesc(&d);std::memcpy(output,&d,20);return true;
 }
 bool probe_uav_description(SeCpu*c,uint64_t guest,uint32_t output[5]){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=12||!output)return false;
  D3D11_UNORDERED_ACCESS_VIEW_DESC d{};static_assert(sizeof(d)==20,"Win64 UAV description");static_cast<ID3D11UnorderedAccessView*>(objects[index].native)->GetDesc(&d);std::memcpy(output,&d,20);return true;
 }
 bool probe_dsv_description(SeCpu*c,uint64_t guest,uint32_t output[6]){
  int index=object(c,guest);if(c->error||index<0||objects[index].role!=13||!output)return false;
  D3D11_DEPTH_STENCIL_VIEW_DESC desc{};static_cast<ID3D11DepthStencilView*>(objects[index].native)->GetDesc(&desc);
  output[0]=(uint32_t)desc.Format;output[1]=(uint32_t)desc.ViewDimension;output[2]=desc.Flags;output[3]=0;output[4]=0;output[5]=0;
  if(desc.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2D)output[3]=desc.Texture2D.MipSlice;
  else if(desc.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2DMS){/* Empty union. */}
  else if(desc.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2DMSARRAY){output[3]=desc.Texture2DMSArray.FirstArraySlice;output[4]=desc.Texture2DMSArray.ArraySize;}
  else if(desc.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2DARRAY){output[3]=desc.Texture2DArray.MipSlice;output[4]=desc.Texture2DArray.FirstArraySlice;output[5]=desc.Texture2DArray.ArraySize;}
  else return false;return true;
 }
 /* Consumes exactly one native reference, without changing the texture. */
 bool probe_owned_texture_color(ID3D11Texture2D*buffer,const uint8_t expected[4],uint32_t mip=0,uint32_t layer=0,const uint8_t*pixels=nullptr){
  HRESULT hr;
  D3D11_TEXTURE2D_DESC desc{};buffer->GetDesc(&desc);const unsigned texel=copy_texel_bytes(desc.Format);
  if(!texel||(!pixels&&texel!=4)||desc.SampleDesc.Count!=1||mip>=desc.MipLevels||layer>=desc.ArraySize){buffer->Release();return false;}
  uint32_t subresource=mip+layer*desc.MipLevels;desc.Width=std::max(1u,desc.Width>>mip);desc.Height=std::max(1u,desc.Height>>mip);desc.ArraySize=1;desc.MipLevels=1;
  desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=0;desc.MiscFlags=0;
  ID3D11Texture2D*staging=nullptr;hr=static_cast<ID3D11Device*>(objects[0].native)->CreateTexture2D(&desc,nullptr,&staging);if(FAILED(hr)||!staging){buffer->Release();return false;}
  auto*context=static_cast<ID3D11DeviceContext*>(objects[1].native);context->CopySubresourceRegion(staging,0,0,0,0,buffer,subresource,nullptr);buffer->Release();D3D11_MAPPED_SUBRESOURCE mapped{};
  hr=context->Map(staging,0,D3D11_MAP_READ,0,&mapped);bool equal=SUCCEEDED(hr)&&mapped.pData&&mapped.RowPitch>=(uint64_t)desc.Width*texel;
  if(SUCCEEDED(hr)){if(equal)for(uint32_t y=0;y<desc.Height;++y)for(uint32_t x=0;x<desc.Width;++x)if(std::memcmp(static_cast<const uint8_t*>(mapped.pData)+(size_t)y*mapped.RowPitch+texel*x,pixels?pixels+((size_t)y*desc.Width+x)*texel:expected,texel))equal=false;context->Unmap(staging,0);}
  staging->Release();return equal;
 }
 bool probe_swapchain_present(void*window,uint32_t width,uint32_t height){
  if(!objects[8].references||!objects[0].references||!objects[1].references)return false;
  auto*swap=static_cast<IDXGISwapChain*>(objects[8].native);DXGI_SWAP_CHAIN_DESC desc{};
  if(FAILED(swap->GetDesc(&desc))||desc.OutputWindow!=window||desc.BufferDesc.Width!=width||desc.BufferDesc.Height!=height||desc.BufferDesc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM)return false;
  ID3D11Texture2D*buffer=nullptr;HRESULT hr=swap->GetBuffer(0,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&buffer));if(FAILED(hr)||!buffer)return false;
  ID3D11RenderTargetView*view=nullptr;hr=static_cast<ID3D11Device*>(objects[0].native)->CreateRenderTargetView(buffer,nullptr,&view);buffer->Release();if(FAILED(hr)||!view)return false;
  const float color[4]={1,0,0,1};static_cast<ID3D11DeviceContext*>(objects[1].native)->ClearRenderTargetView(view,color);view->Release();return swap->Present(0,0)==S_OK;
 }
 /* Native probe only: no guest COM slot or native pointer is exposed. */
 bool probe_buffer_bytes(SeCpu*c,uint64_t guest_buffer,const uint8_t*expected,uint32_t count){
  int kind=object(c,guest_buffer);if(c->error||kind<0||!((kind>=4&&kind<8)||objects[kind].role==18)||!expected||count!=objects[kind].bytes||!objects[0].native||!objects[1].native)return false;
  ID3D11Device*d=static_cast<ID3D11Device*>(objects[0].native);ID3D11DeviceContext*context=static_cast<ID3D11DeviceContext*>(objects[1].native);
  D3D11_BUFFER_DESC desc{};desc.ByteWidth=count;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
  ID3D11Buffer*staging=nullptr;HRESULT hr=d->CreateBuffer(&desc,nullptr,&staging);if(FAILED(hr)||!staging){if(staging)staging->Release();return false;}
  context->CopyResource(staging,static_cast<ID3D11Resource*>(objects[kind].native));D3D11_MAPPED_SUBRESOURCE mapped{};
  hr=context->Map(staging,0,D3D11_MAP_READ,0,&mapped);bool equal=false;
  if(SUCCEEDED(hr)){equal=mapped.pData&&!std::memcmp(mapped.pData,expected,count);
   if(!equal&&mapped.pData){unsigned printed=0;for(unsigned i=0;i+4<=count&&printed<8;i+=4){uint32_t a,b;std::memcpy(&a,(uint8_t*)mapped.pData+i,4);std::memcpy(&b,expected+i,4);if(a!=b){std::fprintf(stderr,"probe_buffer_mismatch offset=%u actual=%08x expected=%08x\n",i,a,b);++printed;}}}
   context->Unmap(staging,0);}
  staging->Release();return equal;
 }
#endif
 int create_device(SeCpu*c){
  uint64_t arg[10];for(unsigned n=0;n<10;++n)arg[n]=se_winarg(c,n);if(c->error)return c->error;
  // Only the explicitly exercised bootstrap signature. Other driver modules,
  // adapter proxies, flags/default feature arrays remain untranslated paths.
  if(live()||arg[0]||(uint32_t)arg[1]!=D3D_DRIVER_TYPE_HARDWARE||arg[2]||(uint32_t)arg[3]||(uint32_t)arg[5]!=1||(uint32_t)arg[6]!=D3D11_SDK_VERSION)return stop(c);
  uint32_t level=(uint32_t)se_load(c,arg[4],4);if(c->error)return c->error;if(level!=D3D_FEATURE_LEVEL_11_0)return stop(c);
  if(!arg[7]||!arg[8]||!arg[9])return stop(c);
  if(!se_ptr(c,arg[7],8,1)||!se_ptr(c,arg[8],4,1)||!se_ptr(c,arg[9],8,1)||!se_ptr(c,c->r[4],8,0))return c->error;
  D3D_FEATURE_LEVEL request=(D3D_FEATURE_LEVEL)level,actual{};ID3D11Device*d=nullptr;ID3D11DeviceContext*context=nullptr;
  HRESULT hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,&request,1,D3D11_SDK_VERSION,&d,&actual,&context);
  if(FAILED(hr)){if(context)context->Release();if(d)d->Release();se_store(c,arg[7],0,8);se_store(c,arg[9],0,8);return finish(c,(uint32_t)hr);}
  if(!d||!context){if(context)context->Release();if(d)d->Release();return stop(c);}
  objects[0]={d,1,0,nullptr,0};objects[1]={context,1,0,nullptr,1};if(fastdisp_state)fastdisp_state->reset();se_store(c,arg[7],proxy(0),8);se_store(c,arg[8],(uint32_t)actual,4);se_store(c,arg[9],proxy(1),8);return finish(c,(uint32_t)hr);
 }
 /* Actual startup shape: supplied adapter/UNKNOWN driver, default feature
  * levels, all four outputs. Native adapter/window are borrowed solely from
  * the embedding registries, never cast from guest addresses. */
 int create_swapchain(SeCpu*c,void*native_adapter,uint64_t guest_adapter,void*native_window,uint64_t guest_window){
  uint64_t a[12];for(unsigned i=0;i<12;++i)a[i]=se_winarg(c,i);if(c->error)return c->error;
  if(live()||!native_adapter||!native_window||a[0]!=guest_adapter||(uint32_t)a[1]!=D3D_DRIVER_TYPE_UNKNOWN||a[2]||(uint32_t)a[3]||a[4]||(uint32_t)a[5]||(uint32_t)a[6]!=D3D11_SDK_VERSION)return stop(c);
  if(!a[7]||!a[8]||!a[9]||!a[10]||!a[11])return stop(c);
  if(!se_ptr(c,a[7],72,0)||!se_ptr(c,a[8],8,1)||!se_ptr(c,a[9],8,1)||!se_ptr(c,a[10],4,1)||!se_ptr(c,a[11],8,1)||!se_ptr(c,c->r[4],8,0))return c->error;
  if(se_load(c,a[7]+48,8)!=guest_window)return stop(c);
  DXGI_SWAP_CHAIN_DESC desc{};
  desc.BufferDesc.Width=(uint32_t)se_load(c,a[7],4);desc.BufferDesc.Height=(uint32_t)se_load(c,a[7]+4,4);
  desc.BufferDesc.RefreshRate.Numerator=(uint32_t)se_load(c,a[7]+8,4);desc.BufferDesc.RefreshRate.Denominator=(uint32_t)se_load(c,a[7]+12,4);
  desc.BufferDesc.Format=(DXGI_FORMAT)(uint32_t)se_load(c,a[7]+16,4);desc.BufferDesc.ScanlineOrdering=(DXGI_MODE_SCANLINE_ORDER)(uint32_t)se_load(c,a[7]+20,4);desc.BufferDesc.Scaling=(DXGI_MODE_SCALING)(uint32_t)se_load(c,a[7]+24,4);
  desc.SampleDesc.Count=(uint32_t)se_load(c,a[7]+28,4);desc.SampleDesc.Quality=(uint32_t)se_load(c,a[7]+32,4);
  desc.BufferUsage=(uint32_t)se_load(c,a[7]+36,4);desc.BufferCount=(uint32_t)se_load(c,a[7]+40,4);
  desc.OutputWindow=static_cast<HWND>(native_window);desc.Windowed=(int32_t)se_load(c,a[7]+56,4);desc.SwapEffect=(DXGI_SWAP_EFFECT)(uint32_t)se_load(c,a[7]+60,4);desc.Flags=(uint32_t)se_load(c,a[7]+64,4);
  if(c->error)return c->error;
  IDXGISwapChain*swap=nullptr;ID3D11Device*device=nullptr;ID3D11DeviceContext*context=nullptr;D3D_FEATURE_LEVEL level{};
  const char*headless=std::getenv("SE64_HEADLESS_WINDOW");
  const char*android=std::getenv("SE64_ANDROID_WINDOW");
  const bool headless_on=headless&&headless[0]=='1'&&!headless[1];
  const bool android_on=android&&android[0]=='1'&&!android[1];
  if(headless_on&&android_on)return stop(c);
  HRESULT hr;
  if(android_on){
   /* Real ANativeWindow WSI: the embedder registered an ANativeWindow with the
    * native library. The returned made-up HWND carries the registration into
    * the donor WSI, so DXVK's presenter creates a real VK_KHR_android_surface
    * swapchain. Without a registered window this is an explicit stop. */
#if defined(__ANDROID__)
   void*android_hwnd=se_d3d11_android_window_begin?se_d3d11_android_window_begin((uint32_t)desc.BufferDesc.Width,(uint32_t)desc.BufferDesc.Height):nullptr;
#else
   void*android_hwnd=nullptr; /* HOST builds do not link platform_se64.cpp */
#endif
   if(!android_hwnd)return stop(c);
   desc.OutputWindow=static_cast<HWND>(android_hwnd);
  }
  if(headless_on){
   hr=D3D11CreateDevice(static_cast<IDXGIAdapter*>(native_adapter),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,&level,&context);
   if(SUCCEEDED(hr)&&device&&context){try{auto*offscreen=new Se64OffscreenSwapChain(device,context,desc);if(FAILED(offscreen->status())){hr=offscreen->status();offscreen->Release();}else swap=offscreen;}catch(...){hr=E_OUTOFMEMORY;}}
  }else{
   hr=D3D11CreateDeviceAndSwapChain(static_cast<IDXGIAdapter*>(native_adapter),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&desc,&swap,&device,&level,&context);
  }
  if(FAILED(hr)){if(context)context->Release();if(device)device->Release();if(swap)swap->Release();se_store(c,a[8],0,8);se_store(c,a[9],0,8);se_store(c,a[11],0,8);return finish(c,(uint32_t)hr);}
  if(!swap||!device||!context){if(context)context->Release();if(device)device->Release();if(swap)swap->Release();return stop(c);}
  objects[0]={device,1,0,nullptr,0};objects[1]={context,1,0,nullptr,1};if(fastadopt){adopt_index_remove(8);if(adopt_meta)adopt_meta[8]=AdoptMeta{};}objects[8]={swap,1,0,nullptr,8};if(fastadopt)register_slot_identity(8);if(fastdisp_state)fastdisp_state->reset();swap_guest_window=guest_window;swap_native_window=native_window;
  se_store(c,a[8],proxy(8),8);se_store(c,a[9],proxy(0),8);se_store(c,a[10],(uint32_t)level,4);se_store(c,a[11],proxy(1),8);return finish(c,(uint32_t)hr);
 }
/*__D3DTF2_BRIDGE_BEGIN__*/
 /* ---- R21 se64-glm-d3dtf2/d3dtf4: turn-free Map/Unmap fast path (driver tf route, se64.nt '2b') ------------------
	 * The driver calls tf_probe WITHOUT the bridge mutex (pure guest-argument predicates: the cheap
	 * static per-target class knowledge - which arg positions hold type/flags/subresource/output -
	 * plus the values), so a Map the fast path can never serve (textures/staging READ|WRITE maps,
	 * subresources, flags, a null out pointer) declines before ANY bridge work, ANY native call and
	 * ANY lock. tf_admit runs with the bridge mutex held and the process turn still lazily held (the
	 * same lock order as the turn-bound child_d3d11_call bracket); tf_unmap/tf_map after the turn was
	 * dropped (bridge mutex only). The served shapes touch NO process-global state (no mapping hook,
	 * no region-registry mutation, no refresh):
	 *  - buffer Unmap (DYNAMIC buffer, identity windows): the turn-bound body is already pure bridge
	 *    state - native Unmap + maps[] bookkeeping; the window STAYS published ("stale") by design (a
	 *    Windows driver keeps the CPU address of an unmapped DYNAMIC buffer valid), so no revoke runs.
	 *  - buffer Map (WRITE_DISCARD / WRITE_NO_OVERWRITE, identity windows) - d3dtf4 REVIVE: the
	 *    resource's own stale window is still published and the native Map returns the SAME slice, so
	 *    the window entry just becomes live again. No free window slot is needed (the d3dtf2 law that
	 *    kept map_fast=0 on the device: the 64-slot table is permanently saturated, and the d3dtf2
	 *    serve consumed a NEW slot per Map, leaking both slots and native refs until it died), no
	 *    GetDesc runs (the immutable D3D11_BUFFER_DESC eligibility was verified when this buffer's
	 *    window was created and is cached on the object slot - objects[].bytes is the creation
	 *    ByteWidth), no AddRef runs (the revived entry keeps the refs it already holds) and NO
	 *    registry mutation runs (the region [data,bytes) is already published with this exact owner).
	 *  - buffer Map - d3dtf4 TAKEOVER (the DXVK slice-reuse law behind nt64_map_supersede old==new):
	 *    the native Map returns a slice that is published as ANOTHER buffer's STALE window with equal
	 *    bytes. The turn-bound tail would revoke the LRU stale window and supersede that region by an
	 *    IDENTICAL one (same base, size and data); the fast path just re-owns the stale entry
	 *    (release its refs, AddRef the new owner, rewrite the entry) with the registry content-set
	 *    unchanged. No region scan runs here: a live maps[s] entry implies its region is still
	 *    published (publish/revoke and entry create/clear are paired under the bridge mutex), and a
	 *    turn-free burst only ever runs native code (every Tier-0 / import re-entry re-takes the turn
	 *    first), so no guest access consults this CPU's snapshot before the next refresh.
	 * A slice that is NOT published parks the completed native Map in a carry; the driver ends the
	 * burst, re-takes the turn and completes the EXACT turn-bound tail (reclaim_window -> mapping
	 * .publish = supersede+check+se_heap_map+refresh -> maps[]/AddRef -> out params), so every
	 * registry mutation stays turn-coordinated. A FAILED(hr)/null-pData native Map finishes
	 * turn-free exactly like the turn-bound body when a window is free (its pre-Map reclaim was a
	 * no-op) and parks for the reclaim tail otherwise.
	 * Every other shape (textures/staging, non-identity windows, sub!=0, flags, a live window of
	 * this resource = a double Map, a buffer with no eligibility record yet, NO_OVERWRITE on a
	 * non-VB/IB buffer) is declined - tf_probe 0 / tf_admit 0 - and served by the unchanged
	 * turn-bound path.
	 * R21 d3dtf5 (the Odin arm O2 boot law: the route must DECLINE, never FAIL): (a) a Map with NO
	 * revivable own stale window over a SATURATED table (free_window()<0) declines BEFORE any native
	 * call - the serve could only park for the whole turn-bound tail it just made impossible to
	 * skip, and the boot allocation cadence (hundreds of fresh DYNAMIC buffers) is exactly that
	 * shape; the unchanged turn-bound body reclaims under the turn first, byte-identical to 'b' off.
	 * (b) the serve-side re-verify loss (the admit and the serve run in DIFFERENT bridge-mutex
	 * sections; another CPU can re-own or reclaim the window in between) returns 1 = CLEAN DECLINE,
	 * never stop(c): the driver falls back to the unchanged turn-bound body, which applies the same
	 * law it always had - including its own explicit stop for a true double Unmap, exactly the 'b'
	 * off behaviour. Everything the route cannot serve exactly declines to the turn-bound path.
	 * Guest-visible state touched by each path: fast/slow both write the Win64 out params (C-class
	 * identity memory), set RAX/rip (per-CPU), and mutate bridge-private maps[]/unmap_clock/refcounts
	 * under the bridge mutex; ONLY the slow completion additionally mutates the shared region registry
	 * and refreshes views, under the process turn exactly like child_d3d11_map_publish. */
 static bool tf_region_present64(SeCpu*c,const uint8_t*data,uint64_t bytes){
  return se_d3d11_region_exact64(c,data,bytes)!=0; /* hotpath2: validated cached index, scan fallback (map_chunks64.h) */
 }
 /* 0 = declined by the pure guest-argument predicates (NO bridge state, NO lock, NO native call):
  * the route calls this before it takes the bridge mutex. 1 = candidate: tf_admit decides. */
 int tf_probe(SeCpu*c,uint64_t target){
  uint64_t number;unsigned bank;
  if(target>=thunks&&target-thunks<SE_D3D11_GUEST_THUNK_BANK_BYTES){number=target-thunks;bank=0;}
  else if(target>=SE_D3D11_GUEST_OVERFLOW_THUNKS&&target-SE_D3D11_GUEST_OVERFLOW_THUNKS<SE_D3D11_GUEST_OVERFLOW_THUNK_BYTES){number=target-SE_D3D11_GUEST_OVERFLOW_THUNKS;bank=SE_D3D11_GUEST_LEGACY_CAPACITY;}
  else if(target>=SE_D3D11_GUEST_OVERFLOW2_THUNKS&&target-SE_D3D11_GUEST_OVERFLOW2_THUNKS<SE_D3D11_GUEST_OVERFLOW2_THUNK_BYTES){number=target-SE_D3D11_GUEST_OVERFLOW2_THUNKS;bank=SE_D3D11_GUEST_OVERFLOW1_LIMIT;}
  else return 0;
  if(number%16)return 0;number/=16;unsigned kind=bank+(unsigned)(number/256),slot=(unsigned)(number%256);
  if(kind!=1||(slot!=SE_D3D11_CONTEXT_MAP&&slot!=SE_D3D11_CONTEXT_UNMAP))return 0;
  if(slot==SE_D3D11_CONTEXT_UNMAP)return 1; /* the resource role/window state decides under the mutex */
  const uint32_t type=(uint32_t)se_winarg(c,3),flags=(uint32_t)se_winarg(c,4),sub=(uint32_t)se_winarg(c,2);
  const uint64_t output=se_winarg(c,5);
  if(c->error)return 0;
  if(type!=D3D11_MAP_WRITE_DISCARD&&type!=D3D11_MAP_WRITE_NO_OVERWRITE)return 0;
  if(flags||sub||!output)return 0;
  return 1;
 }
 /* 0 = not this fast path (declined; c->error only from a guest-pointer probe the turn-bound body
  * would fail on identically), 1 = buffer Unmap admitted, 2 = buffer Map candidate (the resource's
  * eligibility record + bytes are established; the serve revives its own stale window, takes over an
  * equal-bytes stale window at the returned slice, or parks). */
 int tf_admit(SeCpu*c,uint64_t target){
  if(!identity_windows())return 0;
  if(!mapping.check||!mapping.publish||!mapping.revoke)return 0;
  if(object(c,se_winarg(c,0))!=1||c->error)return 0;
  const int resource=object(c,se_winarg(c,1));
  if(c->error||resource<0||objects[resource].role!=18)return 0;
  if(target==thunk(1,SE_D3D11_CONTEXT_UNMAP)){
   uint32_t sub=(uint32_t)se_winarg(c,2);if(c->error)return 0;
   const int k=window_of((unsigned)resource);
   if(k<0||sub!=maps[k].subresource||objects[resource].native!=maps[k].resource||objects[1].native!=maps[k].context)return 0;
   return 1;
  }
  uint32_t sub=(uint32_t)se_winarg(c,2),type=(uint32_t)se_winarg(c,3);const uint64_t output=se_winarg(c,5);
  if(c->error||sub)return 0;
  if(!se_ptr(c,output,16,1)){c->error=SE_OK;return 0; /* d3dtf5 (the O2b law): a decline touches no
   state - the sticky validation error must NOT leak into the wrapper's next if(c->error) return.
   The turn-bound body re-derives the verdict itself: its own se_ptr stops a genuinely bad pointer
   (the unchanged law), and its O2b law can RECOVER a stale-view miss the admit could not see. */}
  if(c->error)return 0;
  int stale=-1;
  for(unsigned s=0;s<SE_D3D11_GUEST_MAP_WINDOWS;++s){ /* one pass: live window = double Map, stale = revive candidate */
   if(!maps[s].resource||maps[s].resource_slot!=(unsigned)resource||maps[s].subresource)continue;
   if(!maps[s].stale)return 0;
   if(stale<0)stale=(int)s;
  }
  if(!(objects[resource].tf_flags&1))return 0; /* no window of this buffer was ever created: the turn-bound body establishes the record */
  if(type==D3D11_MAP_WRITE_NO_OVERWRITE&&!(objects[resource].tf_flags&2))return 0;
  const uint64_t bytes=objects[resource].bytes; /* the creation ByteWidth (immutable desc) */
  if(!bytes||bytes>SE_D3D11_GUEST_MAP_MAX_BYTES)return 0;
  if(stale>=0){
   if(maps[stale].resource!=objects[resource].native||maps[stale].bytes!=bytes)return 0;
   /* the revive's region must be in THIS cpu's snapshot; with chunks armed, ANY covering region
    * (the buffer's own chunk) admits - the serve re-verifies containment before re-owning */
   /* R21 se64-opus-hotpath3: a CHUNKED stale window has no exact per-slice region (the chunk covers
    * it), so the exact predicate always MISSED = a full snapshot scan, twice per Map (route admit +
    * serve admit). Both predicates are pure snapshot reads (hint caches only), so evaluating the
    * cheap-hit covers test first for chunked windows is the same boolean (A||B == B||A). */
   const bool chunk_first=maps[stale].chunked&&chunks_armed();
   if(chunk_first){if(!(se_d3d11_region_covers64(c,(uint64_t)(uintptr_t)maps[stale].data,bytes)||tf_region_present64(c,maps[stale].data,bytes)))return 0;}
   else if(!(tf_region_present64(c,maps[stale].data,bytes)||(chunks_armed()&&se_d3d11_region_covers64(c,(uint64_t)(uintptr_t)maps[stale].data,bytes))))return 0;
  }else if(free_window()<0)return 0; /* R21 d3dtf5: no own window to revive/take over from and no slot for the park's exact tail - decline BEFORE the native Map */
  return 2;
 }
 /* Serves the admitted buffer Unmap turn-free: the EXACT turn-bound body (native Unmap + stale
  * bookkeeping, window stays published); re-verifies because admit ran in an earlier mutex section.
  * R21 d3dtf5: a re-verify loss (the window raced away between the two mutex sections) returns 1 =
  * CLEAN DECLINE (no state touched) - the caller falls back to the unchanged turn-bound body instead
  * of stopping; the body then applies its own law byte-identically (its double-Unmap stop included). */
 int tf_unmap(SeCpu*c){
  const uint64_t prof_begin=prof.armed?prof_now64():0; /* d3dcost1 census (caller holds the bridge mutex) */
  int resource=object(c,se_winarg(c,1));uint32_t sub=(uint32_t)se_winarg(c,2);if(c->error)return c->error;
  const int k=resource<0?-1:window_of((unsigned)resource);
  if(k<0||sub!=maps[k].subresource||objects[resource].native!=maps[k].resource||objects[1].native!=maps[k].context)return 1;
  if(objects[resource].role!=18)return 1;
  if(__builtin_expect(shadowopt.enabled(),0))shadowopt.on_cb_unmap(maps[k].data,maps[k].bytes);
  maps[k].context->Unmap(maps[k].resource,maps[k].subresource);map_slot_mark_stale((unsigned)k);
  if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_UNMAP,prof_now64()-prof_begin,0);
  return finish(c,0);
 }
 /* Attempts the admitted buffer Map turn-free. *outcome: 0 = served (FAILED(hr) with a free window
  * finishes exactly like the turn-bound body - its pre-Map reclaim was a no-op), 1 = parked in carry
  * (complete under the re-taken turn with tf_map_complete), 2 = declined cleanly (no state, no serve). */
 int tf_map(SeCpu*c,uint64_t target,uint64_t carry[10],int*outcome){
  *outcome=2;
  const uint64_t prof_begin=prof.armed?prof_now64():0; /* d3dcost1 census (caller holds the bridge mutex) */
  if(tf_admit(c,target)!=2)return 0;
  const int resource=object(c,se_winarg(c,1));uint32_t type=(uint32_t)se_winarg(c,3);const uint64_t output=se_winarg(c,5);if(c->error)return c->error;
  const uint64_t bytes=objects[resource].bytes;
  auto*native=static_cast<ID3D11Buffer*>(objects[resource].native);
  auto*context=static_cast<ID3D11DeviceContext*>(objects[1].native);
  D3D11_MAPPED_SUBRESOURCE result{};HRESULT hr=guest_map(c,context,native,0,type,0,"buffer",D3D11_USAGE_DYNAMIC,D3D11_CPU_ACCESS_WRITE,0,(UINT)bytes,1,DXGI_FORMAT_UNKNOWN,&result);
  if(FAILED(hr)||!result.pData){ /* the eligibility record makes usage/cpu known; bind is log-only */
   if(free_window()>=0){ /* the pre-Map reclaim would have been a no-op: finish exactly turn-bound */
    if(!result.pData&&!FAILED(hr))context->Unmap(native,0); /* a SUCCEEDED Map with null pData is unmapped; a FAILED one has nothing to unmap */
    if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,FAILED(hr)?(int)(uint32_t)hr:0);
    *outcome=0;return FAILED(hr)?finish(c,(uint32_t)hr):stop(c);}
   carry[0]=UINT64_C(0x74666d6170326432);carry[1]=(uint64_t)(uint32_t)hr;carry[2]=0;   /* reclaim-only tail */
   carry[3]=0;carry[4]=(uint64_t)(uintptr_t)context;carry[5]=(uint64_t)(uintptr_t)native;
   carry[6]=bytes;carry[7]=(uint64_t)(unsigned)resource;carry[8]=output;carry[9]=FAILED(hr)?1u:2u;
   *outcome=1;return 0;
  }
  const uint64_t got=(uint64_t)(uintptr_t)result.pData;
  for(unsigned s=0;s<SE_D3D11_GUEST_MAP_WINDOWS;++s){ /* REVIVE: this resource's unchanged window */
   if(!maps[s].resource||!maps[s].stale||maps[s].resource_slot!=(unsigned)resource||maps[s].subresource||maps[s].resource!=(void*)native||maps[s].bytes!=bytes)continue;
   if(got!=(uint64_t)(uintptr_t)maps[s].data)continue;
   map_slot_revive(s); /* no new slot, no AddRef, no supersede/check/se_heap_map/refresh */
   if(fastobj)objects[resource].window_hint=(unsigned char)(s+1); /* d3dcost1 hint */
   se_store(c,output,got,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);
   if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,0);
   *outcome=0;return finish(c,(uint32_t)hr);
  }
  if(chunks_armed()&&se_d3d11_chunk_registered64(&map_chunks,got,bytes)&&se_d3d11_region_covers64(c,got,bytes)){
   /* R21 d3dmap1 CHUNK serve: the slice lies in a published permanent chunk region (the bridge
    * table says the region exists process-wide, this cpu's snapshot resolves it). Re-own the
    * resource's own stale window (keeping its refs) or take a free slot; NO registry mutation,
    * no /proc read, no GetDesc. Runs turn-free under the bridge mutex only. */
   int s=-1;
   for(unsigned t=0;t<SE_D3D11_GUEST_MAP_WINDOWS;++t)
    if(maps[t].resource&&maps[t].stale&&maps[t].chunked&&maps[t].resource_slot==(unsigned)resource&&maps[t].resource==(void*)native){s=(int)t;break;} /* d3dmap2: a per-slice published stale window must be revoked by the exact tail, never overwritten */ /* same identity law as the revive pass */
   if(s<0)s=free_window();
   if(s>=0){
    if(!maps[s].resource){context->AddRef();native->AddRef();}
    {Mapped nm={context,native,static_cast<uint8_t*>(result.pData),bytes,(unsigned)resource};nm.chunked=true;nm.no_overwrite=(objects[resource].tf_flags&2)!=0;map_slot_set((unsigned)s,nm);}
    if(fastobj)objects[resource].window_hint=(unsigned char)(s+1);
    se_d3d11_chunk_served64(&map_chunks);
    se_store(c,output,got,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);
    if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,0);
    *outcome=0;return finish(c,(uint32_t)hr);
   }
   /* no window slot for the Unmap bookkeeping: park for the exact turn-bound tail (as before) */
  }
  for(unsigned s=0;s<SE_D3D11_GUEST_MAP_WINDOWS;++s){ /* TAKEOVER: an equal-bytes stale window at the returned slice */
   if(!maps[s].resource||!maps[s].stale||maps[s].bytes!=bytes)continue;
   if(got!=(uint64_t)(uintptr_t)maps[s].data)continue;
   if(maps[s].resource_slot==(unsigned)resource)continue; /* (the revive pass above already rejected it) */
   const bool was_chunked=maps[s].chunked; /* d3dmap2: the takeover inherits the window's publication state */
   release_mapping_refs(s); /* the previous owner's refs; its stale window is natively unmapped and stays published */
   context->AddRef();native->AddRef();
   {Mapped nm={context,native,static_cast<uint8_t*>(result.pData),bytes,(unsigned)resource};nm.chunked=was_chunked;nm.no_overwrite=(objects[resource].tf_flags&2)!=0;map_slot_set((unsigned)s,nm);}
   if(fastobj)objects[resource].window_hint=(unsigned char)(s+1); /* d3dcost1 hint (release_mapping_refs cleared the old owner's) */
   se_store(c,output,got,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);
   if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,0);
   *outcome=0;return finish(c,(uint32_t)hr);
  }
  /* the slice is not published (or the prediction raced away): park the completed native Map, never redo it */
  carry[0]=UINT64_C(0x74666d6170326432);carry[1]=(uint64_t)(uint32_t)hr;carry[2]=got;
  carry[3]=(uint64_t)result.RowPitch|((uint64_t)result.DepthPitch<<32);carry[4]=(uint64_t)(uintptr_t)context;carry[5]=(uint64_t)(uintptr_t)native;
  carry[6]=bytes;carry[7]=(uint64_t)(unsigned)resource;carry[8]=output;carry[9]=0;
  *outcome=1;return 0;
 }
 /* R21 se64-opus-bridgefast1 (opt-in lean route, driver switch se64.bridgelean): ONE bridge-mutex
  * section for admit + serve when the route will NOT drop the turn between them (the burst is
  * already turn-free, or the call stays lazily turn-held). The sequential route runs tf_admit and
  * the serve in two mutex sections and the Map serve re-runs the whole admit; merging the sections
  * is a strict subset of the old interleavings (nothing can run between admit and serve), and the
  * decision functions are the unchanged tf_admit / tf_unmap / tf_map. *kind: 1 = Unmap, 2 = Map.
  * *outcome as tf_map (0 served, 1 parked, 2 declined - no state touched, no native call). */
 int tf_lean(SeCpu*c,uint64_t target,uint64_t carry[10],int*outcome,int*kind,bool fast2=false,bool mapfuse=false){
  *outcome=2;*kind=0;
  if(target==thunk(1,SE_D3D11_CONTEXT_UNMAP)){
   if(tf_admit(c,target)!=1)return 0;
   *kind=1;
   const int r=tf_unmap(c);
   if(r==1)return 0; /* cannot race inside one section; kept as the same clean decline */
   *outcome=0;return r;
  }
  *kind=2;
  return fast2?tf_map_lean2(c,carry,outcome,mapfuse):tf_map_lean(c,target,carry,outcome);
 }
 /* R21 bridgefast1 lever 1: tf_admit + tf_map with FUSED window passes. The sequential pair runs
  * up to 7 passes over maps[] per Map (route admit pass + free_window, serve admit pass + free_window,
  * REVIVE pass, chunk own-stale pass + free_window, TAKEOVER pass). Here: ONE pre-Map pass computes
  * the admit verdict (live own window -> decline, first own stale, first free) and ONE post-Map pass
  * records the FIRST entry of each serve predicate (revive, chunk own-stale, free, takeover) - the
  * same predicates on the live descriptors, applied afterwards in the unchanged priority order, so
  * the chosen slot is exactly the one the sequential first-match scans choose. The non-window parts
  * (object/role/args/se_ptr(output)/eligibility/region predicates/native Map/stores) are the
  * tf_admit/tf_map statements verbatim. Only reachable through tf_lean (switch se64.bridgelean). */
 int tf_admit_fused(SeCpu*c){
  if(!identity_windows())return -1;
  if(!mapping.check||!mapping.publish||!mapping.revoke)return -1;
  if(object(c,se_winarg(c,0))!=1||c->error)return -1;
  const int resource=object(c,se_winarg(c,1));
  if(c->error||resource<0||objects[resource].role!=18)return -1;
  uint32_t sub=(uint32_t)se_winarg(c,2),type=(uint32_t)se_winarg(c,3);const uint64_t output=se_winarg(c,5);
  if(c->error||sub)return -1;
  if(!se_ptr(c,output,16,1)){c->error=SE_OK;return -1;} /* d3dtf5 O2b law, as tf_admit */
  if(c->error)return -1;
  int stale=-1,free_k=-1;
  for(unsigned s=0;s<SE_D3D11_GUEST_MAP_WINDOWS;++s){
   if(!maps[s].resource){if(free_k<0)free_k=(int)s;continue;}
   if(maps[s].resource_slot!=(unsigned)resource||maps[s].subresource)continue;
   if(!maps[s].stale)return -1;
   if(stale<0)stale=(int)s;
  }
  if(!(objects[resource].tf_flags&1))return -1;
  if(type==D3D11_MAP_WRITE_NO_OVERWRITE&&!(objects[resource].tf_flags&2))return -1;
  const uint64_t bytes=objects[resource].bytes;
  if(!bytes||bytes>SE_D3D11_GUEST_MAP_MAX_BYTES)return -1;
  if(stale>=0){
   if(maps[stale].resource!=objects[resource].native||maps[stale].bytes!=bytes)return -1;
   const bool chunk_first=maps[stale].chunked&&chunks_armed();
   if(chunk_first){if(!(se_d3d11_region_covers64(c,(uint64_t)(uintptr_t)maps[stale].data,bytes)||tf_region_present64(c,maps[stale].data,bytes)))return -1;}
   else if(!(tf_region_present64(c,maps[stale].data,bytes)||(chunks_armed()&&se_d3d11_region_covers64(c,(uint64_t)(uintptr_t)maps[stale].data,bytes))))return -1;
  }else if(free_k<0)return -1;
  return resource;
 }
 int tf_map_lean(SeCpu*c,uint64_t target,uint64_t carry[10],int*outcome){
  (void)target;*outcome=2;
  const uint64_t prof_begin=prof.armed?prof_now64():0;
  const int resource=tf_admit_fused(c);if(resource<0)return 0;
  uint32_t type=(uint32_t)se_winarg(c,3);const uint64_t output=se_winarg(c,5);if(c->error)return c->error;
  const uint64_t bytes=objects[resource].bytes;
  auto*native=static_cast<ID3D11Buffer*>(objects[resource].native);
  auto*context=static_cast<ID3D11DeviceContext*>(objects[1].native);
  D3D11_MAPPED_SUBRESOURCE result{};HRESULT hr=guest_map(c,context,native,0,type,0,"buffer",D3D11_USAGE_DYNAMIC,D3D11_CPU_ACCESS_WRITE,0,(UINT)bytes,1,DXGI_FORMAT_UNKNOWN,&result);
  if(FAILED(hr)||!result.pData){ /* rare: the unchanged tf_map tail (its free_window scan included) */
   if(free_window()>=0){
    if(!result.pData&&!FAILED(hr))context->Unmap(native,0);
    if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,FAILED(hr)?(int)(uint32_t)hr:0);
    *outcome=0;return FAILED(hr)?finish(c,(uint32_t)hr):stop(c);}
   carry[0]=UINT64_C(0x74666d6170326432);carry[1]=(uint64_t)(uint32_t)hr;carry[2]=0;
   carry[3]=0;carry[4]=(uint64_t)(uintptr_t)context;carry[5]=(uint64_t)(uintptr_t)native;
   carry[6]=bytes;carry[7]=(uint64_t)(unsigned)resource;carry[8]=output;carry[9]=FAILED(hr)?1u:2u;
   *outcome=1;return 0;
  }
  const uint64_t got=(uint64_t)(uintptr_t)result.pData;
  int revive=-1,own_chunk=-1,free_k=-1,takeover=-1;
  for(unsigned s=0;s<SE_D3D11_GUEST_MAP_WINDOWS;++s){ /* ONE pass: the first match of each serve predicate */
   const Mapped&m=maps[s];
   if(!m.resource){if(free_k<0)free_k=(int)s;continue;}
   if(!m.stale)continue;
   const bool own=m.resource_slot==(unsigned)resource;
   if(revive<0&&own&&!m.subresource&&m.resource==(void*)native&&m.bytes==bytes&&got==(uint64_t)(uintptr_t)m.data)revive=(int)s;
   if(own_chunk<0&&m.chunked&&own&&m.resource==(void*)native)own_chunk=(int)s;
   if(takeover<0&&!own&&m.bytes==bytes&&got==(uint64_t)(uintptr_t)m.data)takeover=(int)s;
  }
  if(revive>=0){const unsigned s=(unsigned)revive;
   map_slot_revive(s);
   if(fastobj)objects[resource].window_hint=(unsigned char)(s+1);
   se_store(c,output,got,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);
   if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,0);
   *outcome=0;return finish(c,(uint32_t)hr);
  }
  if(chunks_armed()&&se_d3d11_chunk_registered64(&map_chunks,got,bytes)&&se_d3d11_region_covers64(c,got,bytes)){
   const int s=own_chunk>=0?own_chunk:free_k;
   if(s>=0){
    if(!maps[s].resource){context->AddRef();native->AddRef();}
    {Mapped nm={context,native,static_cast<uint8_t*>(result.pData),bytes,(unsigned)resource};nm.chunked=true;nm.no_overwrite=(objects[resource].tf_flags&2)!=0;map_slot_set((unsigned)s,nm);}
    if(fastobj)objects[resource].window_hint=(unsigned char)(s+1);
    se_d3d11_chunk_served64(&map_chunks);
    se_store(c,output,got,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);
    if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,0);
    *outcome=0;return finish(c,(uint32_t)hr);
   }
  }
  if(takeover>=0){const unsigned s=(unsigned)takeover;
   const bool was_chunked=maps[s].chunked;
   release_mapping_refs(s);
   context->AddRef();native->AddRef();
   {Mapped nm={context,native,static_cast<uint8_t*>(result.pData),bytes,(unsigned)resource};nm.chunked=was_chunked;nm.no_overwrite=(objects[resource].tf_flags&2)!=0;map_slot_set((unsigned)s,nm);}
   if(fastobj)objects[resource].window_hint=(unsigned char)(s+1);
   se_store(c,output,got,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);
   if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,0);
   *outcome=0;return finish(c,(uint32_t)hr);
  }
  carry[0]=UINT64_C(0x74666d6170326432);carry[1]=(uint64_t)(uint32_t)hr;carry[2]=got;
  carry[3]=(uint64_t)result.RowPitch|((uint64_t)result.DepthPitch<<32);carry[4]=(uint64_t)(uintptr_t)context;carry[5]=(uint64_t)(uintptr_t)native;
  carry[6]=bytes;carry[7]=(uint64_t)(unsigned)resource;carry[8]=output;carry[9]=0;
  *outcome=1;return 0;
 }
 /* R21 se64-opus-bridgefast2 (switch se64.bridgefast2, via tf_lean only): tf_admit_fused + tf_map_lean
  * with ONE full window pass in the common case. The lean serve walks all 64 windows twice (pre-Map
  * admit pass, post-Map serve pass, ~64 B per entry). Nothing writes maps[] between the two passes
  * (bridge mutex held; the native Map touches no bridge state), so the admit pass records, in index
  * order, the resource's OWN stale windows (the only candidates of the revive and own-chunk
  * predicates) and the first free slot. The post-Map pass evaluates the unchanged revive/own-chunk
  * predicates on exactly those entries in the same order -> the same first matches. The TAKEOVER
  * predicate (foreign window, got-dependent) is consulted only when neither revive nor the chunk
  * serve took the Map, and then by the unchanged full first-match pass. Statements outside the
  * window passes are tf_admit_fused / tf_map_lean verbatim. */
 /* R21 se64-opus-bridgediet3 (run-dir switch se64.mapfuse or SE64_BRIDGE_MAPFUSE=1; effective only on the
  * bridgefast2 lean Map serve): the ~7 per-access se_ptr lookups of one turn-free Map (winarg 5 twice,
  * the out-param probe, three out-param stores, finish's return-address pop) become 2: ONE stack span
  * [rsp,rsp+0x38) (return slot .. arg 5) and the admit's out-param probe pointer, reused for the stores.
  * Law: armed only while THIS thread holds c->region_gate as a reader for the whole call (the bridgefast2
  * gate scope) and no shadow observer/trace is attached - every registry writer takes the gate's wrlock,
  * so the descriptors a pointer was resolved from cannot change before its last use, regions never overlap
  * (each sub-range of a span resolves to the same region and the same host byte), and with no observer
  * se_ptr has no side effect besides its pure hint caches. The guest accesses themselves are unchanged:
  * same addresses, widths, program order, alignment rule (aligned -> one atomic access with the bridge's
  * ordering, else bytewise) - only the lookups are elided. A span that does not resolve (stack near a
  * region end, invalid stack) restores c->error and falls back to the unchanged per-access statements. */
 struct MapFuse64{uint8_t*ps=nullptr;uint8_t*po=nullptr;uint64_t rsp=0,output=0;};
 static MapFuse64*mapfuse_begin64(SeCpu*c,MapFuse64*f){
#ifdef SE64_BRIDGE_PTR64_H
  if(!c->region_gate||se_bridge_gate_held64!=c->region_gate||se_bridge_has_shadow64(c))return nullptr;
#else
  if(!c->region_gate||se_bridge_gate_held64!=c->region_gate||se_shadow_platform64(c))return nullptr;
#endif
  const int e=c->error;uint8_t*p=se_ptr(c,c->r[4],0x38,0);
  if(!p){c->error=e;return nullptr;}
  f->ps=p;f->rsp=c->r[4];return f;
 }
 static uint64_t mapfuse_ld64(const uint8_t*p,uint64_t a,unsigned n){uint64_t v=0;
  if((n==2||n==4||n==8)&&!(a&(n-1))&&!((uintptr_t)p&(n-1))){
   if(n==2)v=__atomic_load_n((const uint16_t*)(const void*)p,SE_BRIDGE_LOAD_ORDER64);
   else if(n==4)v=__atomic_load_n((const uint32_t*)(const void*)p,SE_BRIDGE_LOAD_ORDER64);
   else v=__atomic_load_n((const uint64_t*)(const void*)p,SE_BRIDGE_LOAD_ORDER64);
  }else for(unsigned i=0;i<n;++i)v|=(uint64_t)__atomic_load_n(p+i,SE_BRIDGE_LOAD_ORDER64)<<(i*8);
  return v;}
 static void mapfuse_st64(uint8_t*p,uint64_t a,uint64_t v,unsigned n){
  if((n==2||n==4||n==8)&&!(a&(n-1))&&!((uintptr_t)p&(n-1))){
   if(n==2)__atomic_store_n((uint16_t*)(void*)p,(uint16_t)v,SE_BRIDGE_STORE_ORDER64);
   else if(n==4)__atomic_store_n((uint32_t*)(void*)p,(uint32_t)v,SE_BRIDGE_STORE_ORDER64);
   else __atomic_store_n((uint64_t*)(void*)p,v,SE_BRIDGE_STORE_ORDER64);
  }else for(unsigned i=0;i<n;++i)__atomic_store_n(p+i,(uint8_t)(v>>(i*8)),SE_BRIDGE_STORE_ORDER64);}
 /* the three out-param stores + finish, fused (f) or the unchanged statements (!f) */
 static int mapfuse_out_finish64(SeCpu*c,MapFuse64*f,uint64_t output,uint64_t got,UINT row,UINT depth,uint32_t hr){
  if(!f){se_store(c,output,got,8);se_store(c,output+8,row,4);se_store(c,output+12,depth,4);return finish(c,hr);}
  mapfuse_st64(f->po,output,got,8);mapfuse_st64(f->po+8,output+8,row,4);mapfuse_st64(f->po+12,output+12,depth,4);
  c->r[0]=hr;c->rip=mapfuse_ld64(f->ps,f->rsp,8);if(!c->error)c->r[4]+=8;return c->error;
 }
 int tf_admit_fused2(SeCpu*c,int*free_out,uint8_t*cand,unsigned*ncand,MapFuse64*f=nullptr){
  if(!identity_windows())return -1;
  if(!mapping.check||!mapping.publish||!mapping.revoke)return -1;
  if(object(c,se_winarg(c,0))!=1||c->error)return -1;
  const int resource=object(c,se_winarg(c,1));
  if(c->error||resource<0||objects[resource].role!=18)return -1;
  uint32_t sub=(uint32_t)se_winarg(c,2),type=(uint32_t)se_winarg(c,3);const uint64_t output=f?mapfuse_ld64(f->ps+0x30,f->rsp+0x30,8):se_winarg(c,5); /* bridgediet3: winarg 5 = [rsp+0x30] */
  if(c->error||sub)return -1;
  uint8_t*const po=se_ptr(c,output,16,1);
  if(!po){c->error=SE_OK;return -1;} /* d3dtf5 O2b law, as tf_admit */
  if(f){f->po=po;f->output=output;}
  if(c->error)return -1;
  int stale=-1,free_k=-1;unsigned n=0;
  const unsigned mc=objects[resource].map_count;
  if(__builtin_expect(!cpumain_off()&&mc<=1u,1)){
   const uint64_t fb=~maps_used_mask;
   free_k=fb?__builtin_ctzll(fb):-1;
   if(mc==1u){
    const unsigned char sh=objects[resource].stale_hint,wh=objects[resource].window_hint;
    int found=-1;
    if(sh&&sh<=SE_D3D11_GUEST_MAP_WINDOWS&&maps[sh-1].resource&&maps[sh-1].resource_slot==(unsigned)resource)found=(int)(sh-1);
    else if(wh&&wh<=SE_D3D11_GUEST_MAP_WINDOWS&&maps[wh-1].resource&&maps[wh-1].resource_slot==(unsigned)resource)found=(int)(wh-1);
    if(__builtin_expect(found>=0,1)){
     const Mapped&m=maps[found];
     if(!m.subresource){if(!m.stale)return -1;stale=found;}
     if(m.stale)cand[n++]=(uint8_t)found;
    }else{free_k=-1;goto tf_admit_full_scan;}
   }
  }else{
  tf_admit_full_scan:
   for(unsigned s=0;s<SE_D3D11_GUEST_MAP_WINDOWS;++s){
    const Mapped&m=maps[s];
    if(!m.resource){if(free_k<0)free_k=(int)s;continue;}
    const bool own=m.resource_slot==(unsigned)resource;
    if(own&&!m.subresource){if(!m.stale)return -1;if(stale<0)stale=(int)s;}
    if(own&&m.stale)cand[n++]=(uint8_t)s; /* revive / own-chunk candidates (got decides later) */
   }
  }
#ifdef SE64_BRIDGEFAST2_CROSSCHECK64
  {int xs=-1,xf=-1;unsigned xn=0;uint8_t xc[SE_D3D11_GUEST_MAP_WINDOWS];
   for(unsigned s=0;s<SE_D3D11_GUEST_MAP_WINDOWS;++s){const Mapped&m=maps[s];
    if(!m.resource){if(xf<0)xf=(int)s;continue;}
    const bool own=m.resource_slot==(unsigned)resource;
    if(own&&!m.subresource){if(!m.stale){std::fprintf(stderr,"cpumain admit crosscheck LIVE MISMATCH\n");std::abort();}if(xs<0)xs=(int)s;}
    if(own&&m.stale)xc[xn++]=(uint8_t)s;}
   if(xs!=stale||xf!=free_k||xn!=n||(xn&&std::memcmp(xc,cand,xn))){std::fprintf(stderr,"cpumain admit crosscheck MISMATCH\n");std::abort();}}
#endif
  if(!(objects[resource].tf_flags&1))return -1;
  if(type==D3D11_MAP_WRITE_NO_OVERWRITE&&!(objects[resource].tf_flags&2))return -1;
  const uint64_t bytes=objects[resource].bytes;
  if(!bytes||bytes>SE_D3D11_GUEST_MAP_MAX_BYTES)return -1;
  if(stale>=0){
   if(maps[stale].resource!=objects[resource].native||maps[stale].bytes!=bytes)return -1;
   const bool chunk_first=maps[stale].chunked&&chunks_armed();
   if(chunk_first){if(!(se_d3d11_region_covers64(c,(uint64_t)(uintptr_t)maps[stale].data,bytes)||tf_region_present64(c,maps[stale].data,bytes)))return -1;}
   else if(!(tf_region_present64(c,maps[stale].data,bytes)||(chunks_armed()&&se_d3d11_region_covers64(c,(uint64_t)(uintptr_t)maps[stale].data,bytes))))return -1;
  }else if(free_k<0)return -1;
  *free_out=free_k;*ncand=n;
  return resource;
 }
 int tf_map_lean2(SeCpu*c,uint64_t carry[10],int*outcome,bool mapfuse=false){
  *outcome=2;
  const uint64_t prof_begin=prof.armed?prof_now64():0;
  uint8_t cand[SE_D3D11_GUEST_MAP_WINDOWS];unsigned ncand=0;int free_k=-1;
  MapFuse64 fz;MapFuse64*const f=mapfuse?mapfuse_begin64(c,&fz):nullptr; /* bridgediet3 */
  const int resource=tf_admit_fused2(c,&free_k,cand,&ncand,f);if(resource<0)return 0;
  uint32_t type=(uint32_t)se_winarg(c,3);const uint64_t output=f?f->output:se_winarg(c,5);if(c->error)return c->error;
  const uint64_t bytes=objects[resource].bytes;
  auto*native=static_cast<ID3D11Buffer*>(objects[resource].native);
  auto*context=static_cast<ID3D11DeviceContext*>(objects[1].native);
  D3D11_MAPPED_SUBRESOURCE result{};HRESULT hr=guest_map(c,context,native,0,type,0,"buffer",D3D11_USAGE_DYNAMIC,D3D11_CPU_ACCESS_WRITE,0,(UINT)bytes,1,DXGI_FORMAT_UNKNOWN,&result);
  if(FAILED(hr)||!result.pData){ /* rare: the unchanged tf_map tail (its free_window scan included) */
   if(free_window()>=0){
    if(!result.pData&&!FAILED(hr))context->Unmap(native,0);
    if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,FAILED(hr)?(int)(uint32_t)hr:0);
    *outcome=0;return FAILED(hr)?finish(c,(uint32_t)hr):stop(c);}
   carry[0]=UINT64_C(0x74666d6170326432);carry[1]=(uint64_t)(uint32_t)hr;carry[2]=0;
   carry[3]=0;carry[4]=(uint64_t)(uintptr_t)context;carry[5]=(uint64_t)(uintptr_t)native;
   carry[6]=bytes;carry[7]=(uint64_t)(unsigned)resource;carry[8]=output;carry[9]=FAILED(hr)?1u:2u;
   *outcome=1;return 0;
  }
  const uint64_t got=(uint64_t)(uintptr_t)result.pData;
  int revive=-1,own_chunk=-1,takeover=-1;
  for(unsigned i=0;i<ncand;++i){ /* the tf_map_lean own-window predicates, verbatim, on the admit pass's own stale windows */
   const unsigned s=cand[i];const Mapped&m=maps[s];
   if(!m.resource)continue;
   if(!m.stale)continue;
   const bool own=m.resource_slot==(unsigned)resource;
   if(revive<0&&own&&!m.subresource&&m.resource==(void*)native&&m.bytes==bytes&&got==(uint64_t)(uintptr_t)m.data)revive=(int)s;
   if(own_chunk<0&&m.chunked&&own&&m.resource==(void*)native)own_chunk=(int)s;
  }
  auto takeover_pass=[&]()->int{ /* tf_map_lean's takeover predicate, full first-match pass (only when consulted) */
   for(unsigned s=0;s<SE_D3D11_GUEST_MAP_WINDOWS;++s){const Mapped&m=maps[s];
    if(!m.resource||!m.stale)continue;
    if(m.resource_slot!=(unsigned)resource&&m.bytes==bytes&&got==(uint64_t)(uintptr_t)m.data)return (int)s;}
   return -1;};
#ifdef SE64_BRIDGEFAST2_CROSSCHECK64 /* contract only: the full pass must choose the same slots */
  int xt2=-2;{int r2=-1,o2=-1,f2=-1,t2=-1;
   for(unsigned s=0;s<SE_D3D11_GUEST_MAP_WINDOWS;++s){const Mapped&m=maps[s];
    if(!m.resource){if(f2<0)f2=(int)s;continue;}
    if(!m.stale)continue;const bool own=m.resource_slot==(unsigned)resource;
    if(r2<0&&own&&!m.subresource&&m.resource==(void*)native&&m.bytes==bytes&&got==(uint64_t)(uintptr_t)m.data)r2=(int)s;
    if(o2<0&&m.chunked&&own&&m.resource==(void*)native)o2=(int)s;
    if(t2<0&&!own&&m.bytes==bytes&&got==(uint64_t)(uintptr_t)m.data)t2=(int)s;}
   if(r2!=revive||o2!=own_chunk||f2!=free_k||t2!=takeover_pass()){std::fprintf(stderr,"bridgefast2 crosscheck MISMATCH\n");std::abort();}
   ++se_bridgefast2_crosschecks64;if(t2>=0&&r2<0)++se_bridgefast2_takeover_cases64;xt2=t2;}
#endif
  if(revive>=0){const unsigned s=(unsigned)revive;
   map_slot_revive(s);
   if(fastobj)objects[resource].window_hint=(unsigned char)(s+1);
   const int fin=mapfuse_out_finish64(c,f,output,got,result.RowPitch,result.DepthPitch,(uint32_t)hr);
   if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,0);
   *outcome=0;return fin;
  }
  if(chunks_armed()&&se_d3d11_chunk_registered64(&map_chunks,got,bytes)&&se_d3d11_region_covers64(c,got,bytes)){
   const int s=own_chunk>=0?own_chunk:free_k;
   if(s>=0){
    if(!maps[s].resource){context->AddRef();native->AddRef();}
    {Mapped nm={context,native,static_cast<uint8_t*>(result.pData),bytes,(unsigned)resource};nm.chunked=true;nm.no_overwrite=(objects[resource].tf_flags&2)!=0;map_slot_set((unsigned)s,nm);}
    if(fastobj)objects[resource].window_hint=(unsigned char)(s+1);
    se_d3d11_chunk_served64(&map_chunks);
    const int fin=mapfuse_out_finish64(c,f,output,got,result.RowPitch,result.DepthPitch,(uint32_t)hr);
    if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,0);
    *outcome=0;return fin;
   }
  }
  takeover=takeover_pass();
#ifdef SE64_BRIDGEFAST2_CROSSCHECK64
  if(xt2!=-2&&takeover!=xt2){std::fprintf(stderr,"bridgefast2 crosscheck MISMATCH takeover\n");std::abort();}
#endif
  if(takeover>=0){const unsigned s=(unsigned)takeover;
   const bool was_chunked=maps[s].chunked;
   release_mapping_refs(s);
   context->AddRef();native->AddRef();
   {Mapped nm={context,native,static_cast<uint8_t*>(result.pData),bytes,(unsigned)resource};nm.chunked=was_chunked;nm.no_overwrite=(objects[resource].tf_flags&2)!=0;map_slot_set((unsigned)s,nm);}
   if(fastobj)objects[resource].window_hint=(unsigned char)(s+1);
   const int fin=mapfuse_out_finish64(c,f,output,got,result.RowPitch,result.DepthPitch,(uint32_t)hr);
   if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,0);
   *outcome=0;return fin;
  }
  carry[0]=UINT64_C(0x74666d6170326432);carry[1]=(uint64_t)(uint32_t)hr;carry[2]=got;
  carry[3]=(uint64_t)result.RowPitch|((uint64_t)result.DepthPitch<<32);carry[4]=(uint64_t)(uintptr_t)context;carry[5]=(uint64_t)(uintptr_t)native;
  carry[6]=bytes;carry[7]=(uint64_t)(unsigned)resource;carry[8]=output;carry[9]=0;
  *outcome=1;return 0;
 }
 /* Completes the parked Map UNDER THE PROCESS TURN (driver re-took it; bridge mutex held): the exact
	 * turn-bound tail. reclaim may revoke a stale window (registry mutation, turn-held); the publish
	 * hook runs supersede+check+se_heap_map+se_execution_refresh like child_d3d11_map_publish.
	 * carry[9]: 0 = the native Map succeeded (publish + out params), 1 = FAILED(hr) (the tail is the
	 * pre-Map reclaim + finish), 2 = null pData (reclaim + Unmap + stop). */
 int tf_map_complete(SeCpu*c,uint64_t carry[10]){
  const uint64_t prof_begin=prof.armed?prof_now64():0; /* d3dcost1 census: the parked-Map completion tail */
  if(carry[0]!=UINT64_C(0x74666d6170326432))return stop(c);
  const uint32_t hr=(uint32_t)carry[1];auto*data=(uint8_t*)(uintptr_t)carry[2];
  const UINT row=(UINT)(carry[3]&0xffffffffu),depth=(UINT)(carry[3]>>32);
  auto*context=(ID3D11DeviceContext*)(uintptr_t)carry[4];auto*native=(ID3D11Buffer*)(uintptr_t)carry[5];
  const uint64_t bytes=carry[6];const unsigned resource=(unsigned)carry[7];const uint64_t output=carry[8];
  const unsigned status=(unsigned)carry[9];
  if(status==0&&!se_ptr(c,output,16,1)){
   /* d3dtf5 (the O2b law) at the completion too: the retaking CPU's snapshot can be stale
    * against turn-free registry publishers exactly like the body's (the parked Map's output
    * is the producer thread's buffer). One live re-validate + refresh serves it; a range
    * invalid live too undoes the native Map transactionally (no guest byte written) and the
    * unchanged stop stands. */
   if(!(mapping.view&&se_gate_yield64(mapping.view,c,mapping.context,output,16,1)&&se_ptr(c,output,16,1))){context->Unmap(native,0);return c->error;}
   c->error=SE_OK;
  }
  const int k=reclaim_window(c);
  if(k<0){if(status==0)context->Unmap(native,0);return c->error?c->error:stop(c);} /* windows exhausted meanwhile: undo (no guest byte written) */
  if(status==1)return finish(c,hr);
  if(status==2){context->Unmap(native,0);return stop(c);}
  bool chunked=false;int rc=publish_for(c,(uint64_t)(uintptr_t)data,data,bytes,native,&chunked); /* d3dmap1: chunk first, exact slice law otherwise */
  if(rc||c->error){context->Unmap(native,0);return hook_error(c,c->error?c->error:rc);}
  context->AddRef();native->AddRef();{Mapped nm={context,native,data,bytes,resource};nm.chunked=chunked;nm.no_overwrite=(objects[resource].tf_flags&2)!=0;map_slot_set((unsigned)k,nm);}
  if(fastobj)objects[resource].window_hint=(unsigned char)(k+1); /* d3dcost1 hint */
  se_store(c,output,(uint64_t)(uintptr_t)data,8);se_store(c,output+8,row,4);se_store(c,output+12,depth,4);
  if(prof.armed)prof_note(1,SE_D3D11_CONTEXT_MAP,prof_now64()-prof_begin,0);
  return finish(c,hr);
 }
/*__D3DTF2_BRIDGE_END__*/
 int dispatch_body(SeCpu*c,uint64_t target){
  uint64_t number;unsigned bank;
  if(target>=thunks&&target-thunks<SE_D3D11_GUEST_THUNK_BANK_BYTES){number=target-thunks;bank=0;}
  else if(target>=SE_D3D11_GUEST_OVERFLOW_THUNKS&&target-SE_D3D11_GUEST_OVERFLOW_THUNKS<SE_D3D11_GUEST_OVERFLOW_THUNK_BYTES){number=target-SE_D3D11_GUEST_OVERFLOW_THUNKS;bank=SE_D3D11_GUEST_LEGACY_CAPACITY;}
  else if(target>=SE_D3D11_GUEST_OVERFLOW2_THUNKS&&target-SE_D3D11_GUEST_OVERFLOW2_THUNKS<SE_D3D11_GUEST_OVERFLOW2_THUNK_BYTES){number=target-SE_D3D11_GUEST_OVERFLOW2_THUNKS;bank=SE_D3D11_GUEST_OVERFLOW1_LIMIT;}
  else return stop(c);
  if(number%16)return stop(c);number/=16;unsigned kind=bank+number/256,slot=number%256;
  if(kind>=kinds||objects[kind].role==UINT32_MAX||slot>=slots(objects[kind].role))return stop(c);
  if(kind==1&&frame_capture.active()&&(slot==7||slot==8||slot==9||slot==10||slot==11||slot==16||slot==17||slot==18||slot==19||slot==22||slot==23||slot==24||slot==25||slot==26||slot==31||slot==32||slot==33||slot==34||slot==35||slot==36||slot==41||slot==43||slot==44||slot==45||slot==59||slot==60||slot==61||slot==62||slot==63||slot==64||slot==65||slot==66||slot==67||slot==68||slot==69||slot==70||slot==71||slot==110)){
   /* Only read the register arguments: a diagnostic must not probe guest
    * stack slots that the original import would not touch. Full bound state
    * is reconstructed from native getters at the following draw. */
   uint64_t a[3]{};unsigned n=(slot==17||slot==24||slot==43)?1u:(slot==36||slot==19||slot==44||slot==45)?2u:3u;for(unsigned i=0;i<n;++i)a[i]=se_winarg(c,i+1);if(!c->error)frame_capture.note(slot,a,n);
  }
  if(slot==2&&!objects[kind].references&&se_winarg(c,0)==proxy(kind)&&!c->error&&se_load(c,proxy(kind),8)==table(kind)&&!c->error&&se_ptr(c,c->r[4],8,0)){
   /* Over-release of a dead proxy (public count already 0): clamp to 0 without touching
    * the native object, as DXVK ComObjectClamp does; the original ignores this result. */
   static unsigned clamp_logs;if(clamp_logs++<16)std::fprintf(stderr,"d3d11_over_release_clamped kind=%u role=%u result=0\n",kind,objects[kind].role);
   return finish(c,0);
  }
  if(__builtin_expect(fastobj&&kind==1&&!cpumain_off(),1)){
   if(se_winarg(c,0)!=base+0x8010||!objects[1].references||!objects[1].native)return c->error?c->error:stop(c);
  }else if(object(c,se_winarg(c,0))!=(int)kind)return c->error?c->error:stop(c);
  Object&o=objects[kind];unsigned role=o.role;uint8_t*const ret_ptr=se_ptr(c,c->r[4],8,0);if(!ret_ptr)return c->error;
  if(__builtin_expect(kind==1,0))dd_cache.invalidate();
  if(kind==1&&role==1&&lean_now()){switch(slot){case 7:case 16:case 22:case 62:case 66:case 71:case 8:case 25:case 31:case 59:case 63:case 67:case 10:case 26:case 32:case 61:case 65:case 70:goto lean_setters;case 9:case 11:case 69:case 23:case 60:case 64:goto lean_shaders;case 17:case 43:goto lean_ia17;case 24:goto lean_ia24;case 18:goto lean_ia18;case 19:goto lean_ia19;case 35:goto lean_om35;case 36:goto lean_om36;case 44:case 45:goto lean_om44;case 20:case 21:goto lean_draw20;case 12:case 13:goto lean_draw12;case 33:goto lean_om33;default:break;}} /* R21 bridgefast1 lever 3 (se64.bridgelean): hot context methods skip the block chain; tools/se64/bridgefast1/lean_jumps.py proves every skipped block is false for the slot */
  if(kind==1&&slot==SE_D3D11_CONTEXT_MAP){
   int resource=object(c,se_winarg(c,1));uint32_t sub=(uint32_t)se_winarg(c,2),type=(uint32_t)se_winarg(c,3),flags=(uint32_t)se_winarg(c,4);uint64_t output=se_winarg(c,5);if(c->error)return c->error;
   const bool buffer=resource>=0&&objects[resource].role==18;
   if(resource<0||(objects[resource].role!=24&&objects[resource].role!=25&&objects[resource].role!=9&&!buffer)||flags||!output||window_of((unsigned)(resource<0?0:resource))>=0||!window_available()||!mapping.check||!mapping.publish||!mapping.revoke)return stop(c);
   if(!se_ptr(c,output,16,1)){
    /* R21 d3dtf5 (the Odin arm O2b law, '2awq12', 'b' OFF): this CPU's cached region view can
     * be stale against turn-free registry publishers (the N3z premise break on the WRITE side:
     * a vm commit/decommit import mutates the shared registry without the process turn and
     * refreshes only its own view). Re-validate through the embedding once - a range that is
     * valid process-wide is served after exactly one refresh (serialize, NEVER fail; the O2b
     * device stop was rc=1 SE_MEMORY here with rip left at the callsite and the frontier view
     * one entry off the registry). Only a range invalid in the live registry too keeps the
     * unchanged stop. se_ptr never clears a sticky error, so the recovered path clears it. */
    if(!(mapping.view&&se_gate_yield64(mapping.view,c,mapping.context,output,16,1)&&se_ptr(c,output,16,1)))return c->error;
    c->error=SE_OK;
   }
   const int reclaimed=reclaim_window(c);if(reclaimed<0)return c->error?c->error:stop(c);
   const unsigned k=(unsigned)reclaimed;uint64_t guest_window=window(k);
   if(buffer){
    if(sub)return stop(c);
    // Observed dynamic CPU-write buffers: DISCARD for all, NO_OVERWRITE for VB/IB only.
    auto*native=static_cast<ID3D11Buffer*>(objects[resource].native);D3D11_BUFFER_DESC d{};
    bool geometry;uint64_t byte_width;
    if(fastobj&&(objects[resource].tf_flags&1u)&&objects[resource].bytes){
     /* d3dcost1 FASTDISP: the immutable-desc eligibility (d3dtf4 record) was verified when this
      * buffer's first window was created; objects[].bytes is the creation ByteWidth. */
     geometry=(objects[resource].tf_flags&2u)!=0;byte_width=objects[resource].bytes;
     if(type==D3D11_MAP_WRITE_NO_OVERWRITE&&!geometry)return stop(c);
    }else{
     native->GetDesc(&d);
     geometry=d.BindFlags&&!(d.BindFlags&~(D3D11_BIND_VERTEX_BUFFER|D3D11_BIND_INDEX_BUFFER));
     if(d.Usage!=D3D11_USAGE_DYNAMIC||d.CPUAccessFlags!=D3D11_CPU_ACCESS_WRITE||d.MiscFlags||!d.ByteWidth||d.ByteWidth>SE_D3D11_GUEST_MAP_MAX_BYTES||(type==D3D11_MAP_WRITE_NO_OVERWRITE&&!geometry))return stop(c);
     objects[resource].tf_flags=(unsigned char)(1u|(geometry?2u:0u)); /* R21 d3dtf4: the immutable-desc fast-Map eligibility record */
     byte_width=d.ByteWidth;}
    int rc=se_gate_yield64(mapping.check,c,mapping.context,guest_window,byte_width);if(rc||c->error)return hook_error(c,c->error?c->error:rc);
    auto*context=static_cast<ID3D11DeviceContext*>(o.native);D3D11_MAPPED_SUBRESOURCE result{};HRESULT hr=guest_map(c,context,native,0,type,0,"buffer",D3D11_USAGE_DYNAMIC,D3D11_CPU_ACCESS_WRITE,0,(UINT)byte_width,1,DXGI_FORMAT_UNKNOWN,&result);
    if(FAILED(hr))return finish(c,(uint32_t)hr);
    if(!result.pData){context->Unmap(native,0);return stop(c);}
    if(identity_windows())guest_window=(uint64_t)(uintptr_t)result.pData;bool chunked=false;rc=publish_for(c,guest_window,static_cast<uint8_t*>(result.pData),byte_width,native,&chunked);
    if(rc||c->error){context->Unmap(native,0);return hook_error(c,c->error?c->error:rc);}
    context->AddRef();native->AddRef();{Mapped nm={context,native,static_cast<uint8_t*>(result.pData),byte_width,(unsigned)resource};nm.chunked=chunked;nm.no_overwrite=geometry;map_slot_set(k,nm);} /* R21 d3dtf4: the entry carries its buffer's geometry law */
    objects[resource].window_hint=(unsigned char)(k+1); /* d3dcost1 hint */
    se_store(c,output,guest_window,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);return finish(c,(uint32_t)hr);
   }
   if(objects[resource].role==9){
    // Observed movie tiles: DYNAMIC CPU-write RGBA8 shader-resource Texture2D,
    // one mip/layer. The whole DepthPitch (RowPitch*Height) is published.
    auto*texture=static_cast<ID3D11Texture2D*>(objects[resource].native);D3D11_TEXTURE2D_DESC d{};texture->GetDesc(&d);
    if(type==D3D11_MAP_READ){
     // The original save screenshot helper creates STAGING with READ|WRITE
     // (0x140e4a0f0), then requests READ (0x140e4a6c9). Keep the native
     // descriptor intact; the extra permission does not change this map mode.
     const bool readable=d.CPUAccessFlags==D3D11_CPU_ACCESS_READ||d.CPUAccessFlags==(D3D11_CPU_ACCESS_READ|D3D11_CPU_ACCESS_WRITE);
     if(d.Usage!=D3D11_USAGE_STAGING||!readable||d.BindFlags||d.MiscFlags||sub>=d.MipLevels*d.ArraySize||d.SampleDesc.Count!=1)return stop(c);
     unsigned mip=sub%d.MipLevels;uint64_t w=std::max(1u,d.Width>>mip),h=std::max(1u,d.Height>>mip);const unsigned read_texel=plain_texel_bytes(d.Format);
     if(!read_texel)return stop(c);uint64_t bytes=w*h*read_texel;
     if(bytes>SE_D3D11_GUEST_MAP_MAX_BYTES)return stop(c);
     int map_slot=(int)k;uint64_t guest_window=window((unsigned)map_slot);int rc=se_gate_yield64(mapping.check,c,mapping.context,guest_window,bytes);if(rc||c->error)return hook_error(c,c->error?c->error:rc);
     auto*context=static_cast<ID3D11DeviceContext*>(o.native);D3D11_MAPPED_SUBRESOURCE result{};HRESULT hr=guest_map(c,context,texture,sub,D3D11_MAP_READ,0,"texture2d",d.Usage,d.CPUAccessFlags,d.BindFlags,d.Width,d.Height,d.Format,&result);if(FAILED(hr))return finish(c,(uint32_t)hr);
     if(!result.pData||result.RowPitch<w*read_texel||result.DepthPitch<(uint64_t)result.RowPitch*h||result.DepthPitch>SE_D3D11_GUEST_MAP_MAX_BYTES){context->Unmap(texture,sub);return stop(c);}
     if(identity_windows())guest_window=(uint64_t)(uintptr_t)result.pData;bool chunked=false;rc=publish_for(c,guest_window,static_cast<uint8_t*>(result.pData),result.DepthPitch,texture,&chunked);if(rc||c->error){context->Unmap(texture,sub);return hook_error(c,c->error?c->error:rc);}
     context->AddRef();texture->AddRef();{Mapped nm={context,texture,static_cast<uint8_t*>(result.pData),result.DepthPitch,(unsigned)resource,sub};nm.chunked=chunked;map_slot_set((unsigned)map_slot,nm);}
     if(fastobj)objects[resource].window_hint=(unsigned char)(map_slot+1); /* d3dcost1 hint */
     se_store(c,output,guest_window,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);return finish(c,(uint32_t)hr);
    }
    if(type!=D3D11_MAP_WRITE_DISCARD||sub)return stop(c);
    /* DYNAMIC CPU-write SRV textures: any plain format the bridge copies verbatim
     * (movie tiles RGBA8, and e.g. R8G8/R16 shadow lookup tables). */
    const unsigned map_texel=plain_texel_bytes(d.Format);
    if(!d.Width||!d.Height||d.MipLevels!=1||d.ArraySize!=1||!map_texel||d.SampleDesc.Count!=1||d.SampleDesc.Quality||d.Usage!=D3D11_USAGE_DYNAMIC||d.BindFlags!=D3D11_BIND_SHADER_RESOURCE||d.CPUAccessFlags!=D3D11_CPU_ACCESS_WRITE||d.MiscFlags)return stop(c);
    uint64_t row=(uint64_t)d.Width*map_texel,least=row*d.Height;if(least>SE_D3D11_GUEST_MAP_MAX_BYTES)return stop(c);
    int rc=se_gate_yield64(mapping.check,c,mapping.context,guest_window,least);if(rc||c->error)return hook_error(c,c->error?c->error:rc);
    auto*context=static_cast<ID3D11DeviceContext*>(o.native);D3D11_MAPPED_SUBRESOURCE result{};HRESULT hr=guest_map(c,context,texture,0,D3D11_MAP_WRITE_DISCARD,0,"texture2d",d.Usage,d.CPUAccessFlags,d.BindFlags,d.Width,d.Height,d.Format,&result);
    if(FAILED(hr))return finish(c,(uint32_t)hr);
    uint64_t bytes=(uint64_t)result.RowPitch*d.Height;
    if(!result.pData||result.RowPitch<row||result.DepthPitch<bytes||bytes>SE_D3D11_GUEST_MAP_MAX_BYTES){context->Unmap(texture,0);return stop(c);}
    if(identity_windows())guest_window=(uint64_t)(uintptr_t)result.pData;bool chunked=false;rc=publish_for(c,guest_window,static_cast<uint8_t*>(result.pData),bytes,texture,&chunked);
    if(rc||c->error){context->Unmap(texture,0);return hook_error(c,c->error?c->error:rc);}
    context->AddRef();texture->AddRef();{Mapped nm={context,texture,static_cast<uint8_t*>(result.pData),bytes,(unsigned)resource};nm.chunked=chunked;map_slot_set(k,nm);}
    if(fastobj)objects[resource].window_hint=(unsigned char)(k+1); /* d3dcost1 hint */
    se_store(c,output,guest_window,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);return finish(c,(uint32_t)hr);
   }
   if(objects[resource].role==24){
    auto*texture=static_cast<ID3D11Texture3D*>(objects[resource].native);D3D11_TEXTURE3D_DESC d{};texture->GetDesc(&d);
    if(type!=D3D11_MAP_READ||d.Usage!=D3D11_USAGE_STAGING||d.CPUAccessFlags!=D3D11_CPU_ACCESS_READ||d.BindFlags||d.MiscFlags||!d.MipLevels||d.MipLevels>12||sub>=d.MipLevels)return stop(c);
    const unsigned bpp=plain_texel_bytes(d.Format);if(!bpp)return stop(c);uint64_t w=std::max(1u,d.Width>>sub),h=std::max(1u,d.Height>>sub),depth=std::max(1u,d.Depth>>sub),least=w*h*depth*bpp;
    if(least>SE_D3D11_GUEST_MAP_MAX_BYTES)return stop(c);int rc=se_gate_yield64(mapping.check,c,mapping.context,guest_window,least);if(rc||c->error)return hook_error(c,c->error?c->error:rc);
    auto*context=static_cast<ID3D11DeviceContext*>(o.native);D3D11_MAPPED_SUBRESOURCE result{};HRESULT hr=guest_map(c,context,texture,sub,D3D11_MAP_READ,0,"texture3d",d.Usage,d.CPUAccessFlags,d.BindFlags,d.Width,d.Height,d.Format,&result);if(FAILED(hr))return finish(c,(uint32_t)hr);
    uint64_t bytes=(depth-1)*(uint64_t)result.DepthPitch+(h-1)*(uint64_t)result.RowPitch+w*bpp;
    if(!result.pData||result.RowPitch<w*bpp||(depth>1&&result.DepthPitch<(h-1)*(uint64_t)result.RowPitch+w*bpp)||bytes>SE_D3D11_GUEST_MAP_MAX_BYTES){context->Unmap(texture,sub);return stop(c);}
    if(identity_windows())guest_window=(uint64_t)(uintptr_t)result.pData;bool chunked=false;rc=publish_for(c,guest_window,static_cast<uint8_t*>(result.pData),bytes,texture,&chunked);if(rc||c->error){context->Unmap(texture,sub);return hook_error(c,c->error?c->error:rc);}
    context->AddRef();texture->AddRef();{Mapped nm={context,texture,static_cast<uint8_t*>(result.pData),bytes,(unsigned)resource,sub};nm.chunked=chunked;map_slot_set(k,nm);}
    if(fastobj)objects[resource].window_hint=(unsigned char)(k+1); /* d3dcost1 hint */
    se_store(c,output,guest_window,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);return finish(c,(uint32_t)hr);
   }
   auto*texture=static_cast<ID3D11Texture1D*>(objects[resource].native);D3D11_TEXTURE1D_DESC d{};texture->GetDesc(&d);
   if(type==D3D11_MAP_READ){
    if(d.Usage!=D3D11_USAGE_STAGING||d.CPUAccessFlags!=D3D11_CPU_ACCESS_READ||d.BindFlags||d.MiscFlags||!d.MipLevels||d.MipLevels>15||sub>=(uint64_t)d.MipLevels*d.ArraySize)return stop(c);
    const unsigned bpp=plain_texel_bytes(d.Format);if(!bpp)return stop(c);uint64_t width=std::max(1u,d.Width>>(sub%d.MipLevels)),bytes=width*bpp;
    if(bytes>SE_D3D11_GUEST_MAP_MAX_BYTES)return stop(c);int rc=se_gate_yield64(mapping.check,c,mapping.context,guest_window,bytes);if(rc||c->error)return hook_error(c,c->error?c->error:rc);
    auto*context=static_cast<ID3D11DeviceContext*>(o.native);D3D11_MAPPED_SUBRESOURCE result{};HRESULT hr=guest_map(c,context,texture,sub,D3D11_MAP_READ,0,"texture1d",d.Usage,d.CPUAccessFlags,d.BindFlags,d.Width,1,d.Format,&result);if(FAILED(hr))return finish(c,(uint32_t)hr);
    if(!result.pData||result.RowPitch<bytes){context->Unmap(texture,sub);return stop(c);}
    if(identity_windows())guest_window=(uint64_t)(uintptr_t)result.pData;bool chunked=false;rc=publish_for(c,guest_window,static_cast<uint8_t*>(result.pData),bytes,texture,&chunked);if(rc||c->error){context->Unmap(texture,sub);return hook_error(c,c->error?c->error:rc);}
    context->AddRef();texture->AddRef();{Mapped nm={context,texture,static_cast<uint8_t*>(result.pData),bytes,(unsigned)resource,sub};nm.chunked=chunked;map_slot_set(k,nm);}
    if(fastobj)objects[resource].window_hint=(unsigned char)(k+1); /* d3dcost1 hint */
    se_store(c,output,guest_window,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);return finish(c,(uint32_t)hr);
   }
   if(type!=D3D11_MAP_WRITE_DISCARD||sub)return stop(c);uint64_t bytes=(uint64_t)d.Width*4;
   if(!d.Width||bytes>SE_D3D11_GUEST_MAP_MAX_BYTES||d.MipLevels!=1||d.ArraySize!=1||d.Format!=DXGI_FORMAT_R32_FLOAT||d.Usage!=D3D11_USAGE_DYNAMIC||d.BindFlags!=D3D11_BIND_SHADER_RESOURCE||d.CPUAccessFlags!=D3D11_CPU_ACCESS_WRITE||d.MiscFlags)return stop(c);
   int rc=se_gate_yield64(mapping.check,c,mapping.context,guest_window,bytes);if(rc||c->error)return hook_error(c,c->error?c->error:rc);
   auto*context=static_cast<ID3D11DeviceContext*>(o.native);D3D11_MAPPED_SUBRESOURCE result{};HRESULT hr=guest_map(c,context,texture,0,D3D11_MAP_WRITE_DISCARD,0,"texture1d",d.Usage,d.CPUAccessFlags,d.BindFlags,d.Width,1,d.Format,&result);
   if(FAILED(hr))return finish(c,(uint32_t)hr);
   if(!result.pData||result.RowPitch<bytes){context->Unmap(texture,0);return stop(c);}
   if(identity_windows())guest_window=(uint64_t)(uintptr_t)result.pData;bool chunked=false;rc=publish_for(c,guest_window,static_cast<uint8_t*>(result.pData),bytes,texture,&chunked);
   if(rc||c->error){context->Unmap(texture,0);return hook_error(c,c->error?c->error:rc);}
   context->AddRef();texture->AddRef();{Mapped nm={context,texture,static_cast<uint8_t*>(result.pData),bytes,(unsigned)resource};nm.chunked=chunked;map_slot_set(k,nm);}
   if(fastobj)objects[resource].window_hint=(unsigned char)(k+1); /* d3dcost1 hint */
   se_store(c,output,guest_window,8);se_store(c,output+8,result.RowPitch,4);se_store(c,output+12,result.DepthPitch,4);return finish(c,(uint32_t)hr);
  }
  if(kind==1&&slot==SE_D3D11_CONTEXT_UNMAP){
   int resource=object(c,se_winarg(c,1));uint32_t sub=(uint32_t)se_winarg(c,2);if(c->error)return c->error;
   const int k=resource<0?-1:window_of((unsigned)resource);
   if(k<0||sub!=maps[k].subresource||objects[resource].native!=maps[k].resource||o.native!=maps[k].context)return stop(c);
   if(__builtin_expect(frame_capture.active(),0))frame_capture.note_unmap(maps[k].resource,objects[resource].role,maps[k].data,maps[k].bytes); /* R21 render1: bytes the guest left in the native slice */
   if(objects[resource].role==18){if(__builtin_expect(shadowopt.enabled(),0))shadowopt.on_cb_unmap(maps[k].data,maps[k].bytes);maps[k].context->Unmap(maps[k].resource,maps[k].subresource);map_slot_mark_stale((unsigned)k);if(fastobj&&objects[resource].window_hint==k+1)objects[resource].window_hint=0;return finish(c,0);}
   int rc=revoke_for(c,(unsigned)k);if(rc||c->error)return hook_error(c,c->error?c->error:rc);
   maps[k].context->Unmap(maps[k].resource,maps[k].subresource);release_mapping_refs((unsigned)k);return finish(c,0);
  }
  if(kind==0&&slot==SE_D3D11_DEVICE_CREATE_INPUT_LAYOUT){
   uint64_t source=se_winarg(c,1);uint32_t count=(uint32_t)se_winarg(c,2);uint64_t signature=se_winarg(c,3),length=se_winarg(c,4),output=se_winarg(c,5);if(c->error)return c->error;
   if(count>32||!signature||!length||length>max_buffer_bytes||(count&&!source))return stop(c);
   if(output&&!se_ptr(c,output,8,1))return c->error;
   if(count&&(source>UINT64_MAX-((uint64_t)count*32-1)||!se_ptr(c,source,(size_t)count*32,0)))return c->error?c->error:stop(c);
   D3D11_INPUT_ELEMENT_DESC elements[32]{};char names[32][256]{};
   for(uint32_t i=0;i<count;++i){
    uint64_t at=source+(uint64_t)i*32,name=se_load(c,at,8);if(c->error)return c->error;if(!name)return stop(c);
    unsigned j=0;for(;j<256;++j){if(name>UINT64_MAX-j)return stop(c);names[i][j]=(char)se_load(c,name+j,1);if(c->error)return c->error;if(!names[i][j])break;}if(j==256)return stop(c);
    auto&e=elements[i];e.SemanticName=names[i];e.SemanticIndex=(uint32_t)se_load(c,at+8,4);e.Format=(DXGI_FORMAT)(uint32_t)se_load(c,at+12,4);e.InputSlot=(uint32_t)se_load(c,at+16,4);e.AlignedByteOffset=(uint32_t)se_load(c,at+20,4);e.InputSlotClass=(D3D11_INPUT_CLASSIFICATION)(uint32_t)se_load(c,at+24,4);e.InstanceDataStepRate=(uint32_t)se_load(c,at+28,4);if(c->error)return c->error;
   }
   uint8_t*from=se_ptr(c,signature,(size_t)length,0);if(!from)return c->error;
   std::unique_ptr<uint8_t[]>owned(new(std::nothrow)uint8_t[(size_t)length]);if(!owned)return stop(c);std::memcpy(owned.get(),from,(size_t)length);
   ID3D11InputLayout*layout=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateInputLayout(count?elements:nullptr,count,owned.get(),(size_t)length,output?&layout:nullptr);
   if(!output)return finish(c,(uint32_t)hr);
   if(FAILED(hr)){if(layout)layout->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!layout)return stop(c);
   if((frame_capture.requested&&frame_capture.geometry)||frame_capture.retain)se64_frame_capture::remember_layout(layout,elements,count);
   if(__builtin_expect(frame_capture.retain,0))se64_frame_capture::rendiag_layout_note(frame_capture,static_cast<ID3D11Device*>(o.native),layout); /* firecolor3: format support + distinct layouts */
   int destination=adopt(c,layout,26,26);if(destination<0){layout->Release();return c->error;}
   set_parent((unsigned)destination,o.native,0);se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if(role==26&&slot==0){
   uint8_t*bytes=se_ptr(c,se_winarg(c,1),16,0);uint64_t output=se_winarg(c,2);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;
   GUID iid;std::memcpy(&iid,bytes,16);const GUID unknown=__uuidof(IUnknown),child=__uuidof(ID3D11DeviceChild),specific=__uuidof(ID3D11InputLayout);
   bool u=!std::memcmp(&iid,&unknown,16),d=!std::memcmp(&iid,&child,16),v=!std::memcmp(&iid,&specific,16);if(!u&&!d&&!v)return stop(c);if(o.references==UINT32_MAX)return stop(c);
   void*returned=nullptr;HRESULT hr=o.native->QueryInterface(iid,&returned);
   IUnknown*identity=!returned?nullptr:(u?static_cast<IUnknown*>(returned):(d?static_cast<IUnknown*>(static_cast<ID3D11DeviceChild*>(returned)):static_cast<IUnknown*>(static_cast<ID3D11InputLayout*>(returned))));
   if(FAILED(hr)){if(identity)identity->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!identity)return stop(c);
   if(identity!=o.native){identity->Release();return stop(c);}++o.references;se_store(c,output,proxy(kind),8);return finish(c,(uint32_t)hr);
  }
  if(role==26&&slot==3){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;if(objects[0].references==UINT32_MAX)return stop(c);
   ID3D11Device*device=nullptr;static_cast<ID3D11InputLayout*>(o.native)->GetDevice(&device);if(!device)return stop(c);
   if(device!=o.parent||(objects[0].native&&objects[0].native!=device)){device->Release();return stop(c);}
   objects[0].native=device;++objects[0].references;se_store(c,output,proxy(0),8);return finish(c,0);
  }
  if(kind==0&&(slot==SE_D3D11_DEVICE_CREATE_VERTEX_SHADER||slot==SE_D3D11_DEVICE_CREATE_PIXEL_SHADER||slot==SE_D3D11_DEVICE_CREATE_COMPUTE_SHADER||slot==SE_D3D11_DEVICE_CREATE_GEOMETRY_SHADER||slot==SE_D3D11_DEVICE_CREATE_HULL_SHADER||slot==SE_D3D11_DEVICE_CREATE_DOMAIN_SHADER||slot==SE_D3D11_DEVICE_CREATE_GEOMETRY_SHADER_WITH_SO)){
   const bool with_so=slot==SE_D3D11_DEVICE_CREATE_GEOMETRY_SHADER_WITH_SO;
   uint64_t source=se_winarg(c,1),length=se_winarg(c,2),output=0,linkage=0;D3D11_SO_DECLARATION_ENTRY declarations[64]{};char names[64][256]{};UINT strides[D3D11_SO_BUFFER_SLOT_COUNT]{};UINT entry_count=0,stride_count=0,rasterized=0;
   if(with_so){uint64_t guest_decl=se_winarg(c,3),guest_strides=se_winarg(c,5);entry_count=(uint32_t)se_winarg(c,4);stride_count=(uint32_t)se_winarg(c,6);rasterized=(uint32_t)se_winarg(c,7);linkage=se_winarg(c,8);output=se_winarg(c,9);
    if(entry_count>64||stride_count>D3D11_SO_BUFFER_SLOT_COUNT||(rasterized!=D3D11_SO_NO_RASTERIZED_STREAM&&rasterized>=D3D11_SO_STREAM_COUNT)||(entry_count&&!guest_decl)||(stride_count&&!guest_strides))return stop(c);
    static_assert(sizeof(D3D11_SO_DECLARATION_ENTRY)==24&&offsetof(D3D11_SO_DECLARATION_ENTRY,SemanticName)==8&&offsetof(D3D11_SO_DECLARATION_ENTRY,StartComponent)==20&&offsetof(D3D11_SO_DECLARATION_ENTRY,ComponentCount)==21&&offsetof(D3D11_SO_DECLARATION_ENTRY,OutputSlot)==22,"Win64 SO declaration ABI");
    if(entry_count){const uint8_t*entries=se_ptr(c,guest_decl,(size_t)entry_count*24,0);if(!entries)return c->error;
     for(UINT i=0;i<entry_count;++i){uint64_t at=(uint64_t)i*24;declarations[i].Stream=(UINT)se_load(c,guest_decl+at,4);uint64_t semantic=se_load(c,guest_decl+at+8,8);declarations[i].SemanticIndex=(UINT)se_load(c,guest_decl+at+16,4);uint32_t start=(uint32_t)se_load(c,guest_decl+at+20,1),components=(uint32_t)se_load(c,guest_decl+at+21,1),output_slot=(uint32_t)se_load(c,guest_decl+at+22,1);if(c->error)return c->error;
      if(declarations[i].Stream>=D3D11_SO_STREAM_COUNT||start>3||!components||components>4-start||output_slot>=D3D11_SO_BUFFER_SLOT_COUNT)return stop(c);declarations[i].StartComponent=(BYTE)start;declarations[i].ComponentCount=(BYTE)components;declarations[i].OutputSlot=(BYTE)output_slot;
      if(!semantic){declarations[i].SemanticName=nullptr;continue;}unsigned j=0;for(;j<sizeof(names[i]);++j){if(semantic>UINT64_MAX-j)return stop(c);names[i][j]=(char)se_load(c,semantic+j,1);if(c->error)return c->error;if(!names[i][j])break;}if(j==sizeof(names[i]))return stop(c);declarations[i].SemanticName=names[i];
     }
    }
    if(stride_count){const uint8_t*values=se_ptr(c,guest_strides,(size_t)stride_count*4,0);if(!values)return c->error;std::memcpy(strides,values,(size_t)stride_count*4);}
   }else{linkage=se_winarg(c,3);output=se_winarg(c,4);}
   if(c->error)return c->error;if(!source||!length||length>max_buffer_bytes||linkage)return stop(c);if(output&&!se_ptr(c,output,8,1))return c->error;
   uint8_t*from=se_ptr(c,source,(size_t)length,0);if(!from)return c->error;uint8_t*owned=new(std::nothrow)uint8_t[(size_t)length];if(!owned)return stop(c);std::memcpy(owned,from,(size_t)length);
   const bool vs=slot==SE_D3D11_DEVICE_CREATE_VERTEX_SHADER,ps=slot==SE_D3D11_DEVICE_CREATE_PIXEL_SHADER,cs=slot==SE_D3D11_DEVICE_CREATE_COMPUTE_SHADER,gs=slot==SE_D3D11_DEVICE_CREATE_GEOMETRY_SHADER||with_so,hs=slot==SE_D3D11_DEVICE_CREATE_HULL_SHADER;IUnknown*shader=nullptr;HRESULT hr;
   if(vs){ID3D11VertexShader*x=nullptr;hr=static_cast<ID3D11Device*>(o.native)->CreateVertexShader(owned,(SIZE_T)length,nullptr,output?&x:nullptr);shader=x;}
   else if(ps){ID3D11PixelShader*x=nullptr;hr=static_cast<ID3D11Device*>(o.native)->CreatePixelShader(owned,(SIZE_T)length,nullptr,output?&x:nullptr);shader=x;}
   else if(cs){ID3D11ComputeShader*x=nullptr;hr=static_cast<ID3D11Device*>(o.native)->CreateComputeShader(owned,(SIZE_T)length,nullptr,output?&x:nullptr);shader=x;}
   else if(gs){ID3D11GeometryShader*x=nullptr;hr=with_so?static_cast<ID3D11Device*>(o.native)->CreateGeometryShaderWithStreamOutput(owned,(SIZE_T)length,entry_count?declarations:nullptr,entry_count,stride_count?strides:nullptr,stride_count,rasterized,nullptr,output?&x:nullptr):static_cast<ID3D11Device*>(o.native)->CreateGeometryShader(owned,(SIZE_T)length,nullptr,output?&x:nullptr);shader=x;}
   else if(hs){ID3D11HullShader*x=nullptr;hr=static_cast<ID3D11Device*>(o.native)->CreateHullShader(owned,(SIZE_T)length,nullptr,output?&x:nullptr);shader=x;}
   else{ID3D11DomainShader*x=nullptr;hr=static_cast<ID3D11Device*>(o.native)->CreateDomainShader(owned,(SIZE_T)length,nullptr,output?&x:nullptr);shader=x;}
   // Native creation consumes the owned snapshot synchronously. A second,
   // shader-lifetime DXBC copy is needed only by the requested frame capture
   // (including shaders created before that frame). It has no guest API use.
   if(shader&&frame_capture.retain){ID3D11DeviceChild*child=nullptr;if(SUCCEEDED(shader->QueryInterface(__uuidof(ID3D11DeviceChild),(void**)&child))&&child){std::string h=se64_frame_capture::sha256(owned,(size_t)length);child->SetPrivateData(se64_frame_capture::shader_hash_guid,64,h.data());child->Release();}} /* R21 render1 se64.rendiag: hash only */
   if(shader&&frame_capture.requested&&!frame_capture.retain){ID3D11DeviceChild*child=nullptr;if(SUCCEEDED(shader->QueryInterface(__uuidof(ID3D11DeviceChild),(void**)&child))&&child){child->SetPrivateData(se64_frame_capture::shader_blob_guid,(UINT)length,owned);child->Release();}}delete[]owned;
   if(!output)return finish(c,(uint32_t)hr);if(FAILED(hr)){if(shader)shader->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!shader)return stop(c);
   unsigned shader_role=vs?21:ps?22:cs?23:gs?27:hs?28:29;int destination=adopt(c,shader,shader_role,shader_role);if(destination<0){shader->Release();return c->error;}set_parent((unsigned)destination,o.native,0);se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if((role==21||role==22||role==23||role==27||role==28||role==29)&&slot==0){
   uint8_t*bytes=se_ptr(c,se_winarg(c,1),16,0);uint64_t output=se_winarg(c,2);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;
   GUID iid;std::memcpy(&iid,bytes,16);const GUID unknown=__uuidof(IUnknown),child=__uuidof(ID3D11DeviceChild),specific=role==21?__uuidof(ID3D11VertexShader):role==22?__uuidof(ID3D11PixelShader):role==23?__uuidof(ID3D11ComputeShader):role==27?__uuidof(ID3D11GeometryShader):role==28?__uuidof(ID3D11HullShader):__uuidof(ID3D11DomainShader);
   bool u=!std::memcmp(&iid,&unknown,16),d=!std::memcmp(&iid,&child,16),v=!std::memcmp(&iid,&specific,16);if(!u&&!d&&!v)return stop(c);if(o.references==UINT32_MAX)return stop(c);
   void*returned=nullptr;HRESULT hr=o.native->QueryInterface(iid,&returned);if(FAILED(hr)){se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!returned)return stop(c);
   IUnknown*identity=u?static_cast<IUnknown*>(returned):(d?static_cast<IUnknown*>(static_cast<ID3D11DeviceChild*>(returned)):role==21?static_cast<IUnknown*>(static_cast<ID3D11VertexShader*>(returned)):role==22?static_cast<IUnknown*>(static_cast<ID3D11PixelShader*>(returned)):role==23?static_cast<IUnknown*>(static_cast<ID3D11ComputeShader*>(returned)):role==27?static_cast<IUnknown*>(static_cast<ID3D11GeometryShader*>(returned)):role==28?static_cast<IUnknown*>(static_cast<ID3D11HullShader*>(returned)):static_cast<IUnknown*>(static_cast<ID3D11DomainShader*>(returned)));
   if(identity!=o.native){identity->Release();return stop(c);}++o.references;se_store(c,output,proxy(kind),8);return finish(c,(uint32_t)hr);
  }
  if((role==21||role==22||role==23||role==27||role==28||role==29)&&slot==3){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;if(objects[0].references==UINT32_MAX)return stop(c);
   ID3D11Device*device=nullptr;static_cast<ID3D11DeviceChild*>(o.native)->GetDevice(&device);if(!device)return stop(c);
   if(device!=o.parent||(objects[0].native&&objects[0].native!=device)){device->Release();return stop(c);}
   objects[0].native=device;++objects[0].references;se_store(c,output,proxy(0),8);return finish(c,0);
  }
  if(kind==0&&slot==SE_D3D11_DEVICE_CREATE_RASTERIZER_STATE){
   uint64_t source=se_winarg(c,1),output=se_winarg(c,2);if(c->error)return c->error;if(!source||!output)return stop(c);
   if(!se_ptr(c,source,40,0)||!se_ptr(c,output,8,1))return c->error;uint32_t raw[10];for(unsigned i=0;i<10;++i)raw[i]=(uint32_t)se_load(c,source+4*i,4);if(c->error)return c->error;
   D3D11_RASTERIZER_DESC desc{};desc.FillMode=(D3D11_FILL_MODE)raw[0];desc.CullMode=(D3D11_CULL_MODE)raw[1];desc.FrontCounterClockwise=(int32_t)raw[2];desc.DepthBias=(int32_t)raw[3];std::memcpy(&desc.DepthBiasClamp,raw+4,4);std::memcpy(&desc.SlopeScaledDepthBias,raw+5,4);desc.DepthClipEnable=(int32_t)raw[6];desc.ScissorEnable=(int32_t)raw[7];desc.MultisampleEnable=(int32_t)raw[8];desc.AntialiasedLineEnable=(int32_t)raw[9];
   ID3D11RasterizerState*state=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateRasterizerState(&desc,&state);
   if(FAILED(hr)){if(state)state->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!state)return stop(c);
   int destination=adopt(c,state,17,17);if(destination<0){state->Release();return c->error;}se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if(kind==0&&slot==SE_D3D11_DEVICE_CREATE_DEPTH_STENCIL_STATE){
   uint64_t source=se_winarg(c,1),output=se_winarg(c,2);if(c->error)return c->error;if(!source||!output)return stop(c);
   if(!se_ptr(c,source,52,0)||!se_ptr(c,output,8,1))return c->error;
   D3D11_DEPTH_STENCIL_DESC desc{};desc.DepthEnable=(int32_t)se_load(c,source,4);desc.DepthWriteMask=(D3D11_DEPTH_WRITE_MASK)(uint32_t)se_load(c,source+4,4);desc.DepthFunc=(D3D11_COMPARISON_FUNC)(uint32_t)se_load(c,source+8,4);desc.StencilEnable=(int32_t)se_load(c,source+12,4);desc.StencilReadMask=(uint8_t)se_load(c,source+16,1);desc.StencilWriteMask=(uint8_t)se_load(c,source+17,1);
   for(unsigned face=0;face<2;++face){uint64_t p=source+20+16*face;auto&op=face?desc.BackFace:desc.FrontFace;op.StencilFailOp=(D3D11_STENCIL_OP)(uint32_t)se_load(c,p,4);op.StencilDepthFailOp=(D3D11_STENCIL_OP)(uint32_t)se_load(c,p+4,4);op.StencilPassOp=(D3D11_STENCIL_OP)(uint32_t)se_load(c,p+8,4);op.StencilFunc=(D3D11_COMPARISON_FUNC)(uint32_t)se_load(c,p+12,4);}if(c->error)return c->error;
   ID3D11DepthStencilState*state=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateDepthStencilState(&desc,&state);
   if(FAILED(hr)){if(state)state->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!state)return stop(c);
   int destination=adopt(c,state,16,16);if(destination<0){state->Release();return c->error;}se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if(kind==0&&slot==SE_D3D11_DEVICE_CREATE_BLEND_STATE){
   uint64_t source=se_winarg(c,1),output=se_winarg(c,2);if(c->error)return c->error;if(!source||!output)return stop(c);
   if(!se_ptr(c,source,264,0)||!se_ptr(c,output,8,1))return c->error;
   D3D11_BLEND_DESC desc{};desc.AlphaToCoverageEnable=(int32_t)se_load(c,source,4);desc.IndependentBlendEnable=(int32_t)se_load(c,source+4,4);
   for(unsigned i=0;i<8;++i){uint64_t p=source+8+32*i;auto&rt=desc.RenderTarget[i];rt.BlendEnable=(int32_t)se_load(c,p,4);rt.SrcBlend=(D3D11_BLEND)(uint32_t)se_load(c,p+4,4);rt.DestBlend=(D3D11_BLEND)(uint32_t)se_load(c,p+8,4);rt.BlendOp=(D3D11_BLEND_OP)(uint32_t)se_load(c,p+12,4);rt.SrcBlendAlpha=(D3D11_BLEND)(uint32_t)se_load(c,p+16,4);rt.DestBlendAlpha=(D3D11_BLEND)(uint32_t)se_load(c,p+20,4);rt.BlendOpAlpha=(D3D11_BLEND_OP)(uint32_t)se_load(c,p+24,4);rt.RenderTargetWriteMask=(uint8_t)se_load(c,p+28,1);}if(c->error)return c->error;
   ID3D11BlendState*state=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateBlendState(&desc,&state);
   if(FAILED(hr)){if(state)state->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!state)return stop(c);
   int destination=adopt(c,state,15,15);if(destination<0){state->Release();return c->error;}se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if(kind==0&&slot==SE_D3D11_DEVICE_CREATE_QUERY){
   uint64_t source=se_winarg(c,1),output=se_winarg(c,2);if(c->error)return c->error;if(!source||!output)return stop(c);
   if(!se_ptr(c,source,8,0)||!se_ptr(c,output,8,1))return c->error;
   uint32_t query_type=(uint32_t)se_load(c,source,4),misc=(uint32_t)se_load(c,source+4,4);if(c->error)return c->error;
   // Bounded event, occlusion, timestamp and timestamp-disjoint queries.
   if(query_type>(uint32_t)D3D11_QUERY_TIMESTAMP_DISJOINT||misc)return stop(c);
   D3D11_QUERY_DESC desc{};desc.Query=(D3D11_QUERY)query_type;
   int destination=reserve_slot(c,19,19);if(destination<0)return c->error;
   ID3D11Query*query=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateQuery(&desc,&query);
   if(FAILED(hr)){if(query)query->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!query)return stop(c);
   objects[destination]={query,1,0,nullptr,19};if(fastadopt)register_slot_identity((unsigned)destination);se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if(kind==0&&slot==25){
   uint64_t source=se_winarg(c,1),output=se_winarg(c,2);if(c->error)return c->error;if(!source||!output)return stop(c);
   if(!se_ptr(c,source,8,0)||!se_ptr(c,output,8,1))return c->error;
   D3D11_QUERY_DESC d{};d.Query=(D3D11_QUERY)(uint32_t)se_load(c,source,4);d.MiscFlags=(uint32_t)se_load(c,source+4,4);if(c->error)return c->error;
   if((d.Query!=D3D11_QUERY_OCCLUSION_PREDICATE&&d.Query!=D3D11_QUERY_SO_OVERFLOW_PREDICATE)||d.MiscFlags)return stop(c);
   int destination=reserve_slot(c,19,19);if(destination<0)return c->error;ID3D11Predicate*p=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreatePredicate(&d,&p);
   if(FAILED(hr)){if(p)p->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!p)return stop(c);objects[destination]={p,1,0,nullptr,19};if(fastadopt)register_slot_identity((unsigned)destination);se_store(c,output,proxy((unsigned)destination),8);return finish(c,(uint32_t)hr);
  }
  if(kind==0&&slot==SE_D3D11_DEVICE_CREATE_SAMPLER_STATE){
   uint64_t source=se_winarg(c,1),output=se_winarg(c,2);if(c->error)return c->error;if(!source||!output)return stop(c);
   if(!se_ptr(c,source,52,0)||!se_ptr(c,output,8,1))return c->error;uint32_t raw[13];for(unsigned i=0;i<13;++i)raw[i]=(uint32_t)se_load(c,source+4*i,4);if(c->error)return c->error;
   D3D11_SAMPLER_DESC desc{};desc.Filter=(D3D11_FILTER)raw[0];desc.AddressU=(D3D11_TEXTURE_ADDRESS_MODE)raw[1];desc.AddressV=(D3D11_TEXTURE_ADDRESS_MODE)raw[2];desc.AddressW=(D3D11_TEXTURE_ADDRESS_MODE)raw[3];
   std::memcpy(&desc.MipLODBias,raw+4,4);desc.MaxAnisotropy=raw[5];desc.ComparisonFunc=(D3D11_COMPARISON_FUNC)raw[6];std::memcpy(desc.BorderColor,raw+7,16);std::memcpy(&desc.MinLOD,raw+11,4);std::memcpy(&desc.MaxLOD,raw+12,4);
   ID3D11SamplerState*state=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateSamplerState(&desc,&state);
   if(FAILED(hr)){if(state)state->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!state)return stop(c);
   int destination=adopt(c,state,14,14);if(destination<0){state->Release();return c->error;}
   se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if(kind==0&&slot==SE_D3D11_DEVICE_CREATE_TEXTURE1D){
   uint64_t description=se_winarg(c,1),initial=se_winarg(c,2),output=se_winarg(c,3);if(c->error)return c->error;
   if(!description||initial)return stop(c);if(output&&!se_ptr(c,output,8,1))return c->error;
   const uint8_t*bytes=se_ptr(c,description,32,0);if(!bytes)return c->error;
   D3D11_TEXTURE1D_DESC desc{};static_assert(sizeof(desc)==32&&offsetof(D3D11_TEXTURE1D_DESC,MiscFlags)==28,"Win64 texture1D descriptor");std::memcpy(&desc,bytes,32);
   ID3D11Texture1D*texture=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateTexture1D(&desc,nullptr,output?&texture:nullptr);
   if(!output)return finish(c,(uint32_t)hr);
   if(FAILED(hr)){if(texture)texture->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!texture)return stop(c);
   int destination=adopt(c,texture,25,25);if(destination<0){texture->Release();return c->error;}
   set_parent((unsigned)destination,o.native,0);se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if(kind==0&&slot==SE_D3D11_DEVICE_CREATE_TEXTURE3D){
   uint64_t description=se_winarg(c,1),initial=se_winarg(c,2),output=se_winarg(c,3);if(c->error)return c->error;
   // The reached profile supplies no initial subresources. All descriptor
   // validation and texture allocation remain the real native backend's job.
   if(!description||initial)return stop(c);if(output&&!se_ptr(c,output,8,1))return c->error;
   const uint8_t*bytes=se_ptr(c,description,36,0);if(!bytes)return c->error;
   D3D11_TEXTURE3D_DESC desc{};static_assert(sizeof(desc)==36&&offsetof(D3D11_TEXTURE3D_DESC,MiscFlags)==32,"Win64 texture3D descriptor");std::memcpy(&desc,bytes,36);
   ID3D11Texture3D*texture=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateTexture3D(&desc,nullptr,output?&texture:nullptr);
   if(!output)return finish(c,(uint32_t)hr);
   if(FAILED(hr)){if(texture)texture->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!texture)return stop(c);
   int destination=adopt(c,texture,24,24);if(destination<0){texture->Release();return c->error;}
   set_parent((unsigned)destination,o.native,0);se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if((role==9||role==24||role==25)&&slot==0){
   const uint8_t*bytes=se_ptr(c,se_winarg(c,1),16,0);uint64_t output=se_winarg(c,2);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;
   GUID iid;std::memcpy(&iid,bytes,16);const GUID unknown=__uuidof(IUnknown),child=__uuidof(ID3D11DeviceChild),resource=__uuidof(ID3D11Resource),tex1=__uuidof(ID3D11Texture1D),tex2=__uuidof(ID3D11Texture2D),tex3=__uuidof(ID3D11Texture3D);
   bool u=!std::memcmp(&iid,&unknown,16),d=!std::memcmp(&iid,&child,16),r=!std::memcmp(&iid,&resource,16),t1=!std::memcmp(&iid,&tex1,16),t2=!std::memcmp(&iid,&tex2,16),t3=!std::memcmp(&iid,&tex3,16);
   /* The original staging helper asks a resource for each texture dimension.
    * A known mismatching texture IID is a real native E_NOINTERFACE/NULL,
    * not an unsupported-call stop or an invented successful downcast. */
   if(!u&&!d&&!r&&!t1&&!t2&&!t3)return stop(c);if(o.references==UINT32_MAX)return stop(c);
   void*returned=nullptr;HRESULT hr=o.native->QueryInterface(iid,&returned);if(FAILED(hr)){se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!returned)return stop(c);
   IUnknown*identity;
   if(u)identity=static_cast<IUnknown*>(returned);else if(d)identity=static_cast<IUnknown*>(static_cast<ID3D11DeviceChild*>(returned));
   else if(r)identity=static_cast<IUnknown*>(static_cast<ID3D11Resource*>(returned));else if(t3)identity=static_cast<IUnknown*>(static_cast<ID3D11Texture3D*>(returned));else if(t2)identity=static_cast<IUnknown*>(static_cast<ID3D11Texture2D*>(returned));else identity=static_cast<IUnknown*>(static_cast<ID3D11Texture1D*>(returned));
   if(identity!=o.native){identity->Release();return stop(c);}++o.references;se_store(c,output,proxy(kind),8);return finish(c,(uint32_t)hr);
  }
  if((role==9||role==24||role==25)&&slot==3){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;if(objects[0].references==UINT32_MAX)return stop(c);
   ID3D11Device*device=nullptr;static_cast<ID3D11Resource*>(o.native)->GetDevice(&device);if(!device)return stop(c);
   /* Older Texture2D proxies (including the swapchain backbuffer and adopted
    * views) have no bridge parent field. The native texture owns its device
    * lifetime; GetDevice supplies the new reference even after guest Release. */
   if((o.parent&&device!=o.parent)||(objects[0].native&&objects[0].native!=device)){device->Release();return stop(c);}
   objects[0].native=device;++objects[0].references;se_store(c,output,proxy(0),8);return finish(c,0);
  }
  if((role==9||role==24||role==25)&&slot==SE_D3D11_RESOURCE_GET_TYPE){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,4,1))return c->error;
   D3D11_RESOURCE_DIMENSION dimension{};static_cast<ID3D11Resource*>(o.native)->GetType(&dimension);se_store(c,output,(uint32_t)dimension,4);return finish(c,0);
  }
  if(role==25&&slot==SE_D3D11_TEXTURE1D_GET_DESC){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);uint8_t*bytes=se_ptr(c,output,32,1);if(!bytes)return c->error;
   D3D11_TEXTURE1D_DESC desc{};static_cast<ID3D11Texture1D*>(o.native)->GetDesc(&desc);std::memcpy(bytes,&desc,32);return finish(c,0);
  }
  if(role==24&&slot==SE_D3D11_TEXTURE3D_GET_DESC){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);uint8_t*bytes=se_ptr(c,output,36,1);if(!bytes)return c->error;
   D3D11_TEXTURE3D_DESC desc{};static_cast<ID3D11Texture3D*>(o.native)->GetDesc(&desc);std::memcpy(bytes,&desc,36);return finish(c,0);
  }
  if(kind==0&&slot==5){
   uint64_t description=se_winarg(c,1),initial=se_winarg(c,2),output=se_winarg(c,3);if(c->error)return c->error;
   if(!description||!output)return stop(c);if(!se_ptr(c,description,44,0)||!se_ptr(c,output,8,1))return c->error;
   int destination=reserve_slot(c,9,12);if(destination<0)return c->error;
   D3D11_TEXTURE2D_DESC desc{};desc.Width=(uint32_t)se_load(c,description,4);desc.Height=(uint32_t)se_load(c,description+4,4);
   desc.MipLevels=(uint32_t)se_load(c,description+8,4);desc.ArraySize=(uint32_t)se_load(c,description+12,4);desc.Format=(DXGI_FORMAT)(uint32_t)se_load(c,description+16,4);
   desc.SampleDesc.Count=(uint32_t)se_load(c,description+20,4);desc.SampleDesc.Quality=(uint32_t)se_load(c,description+24,4);desc.Usage=(D3D11_USAGE)(uint32_t)se_load(c,description+28,4);
   desc.BindFlags=(uint32_t)se_load(c,description+32,4);desc.CPUAccessFlags=(uint32_t)se_load(c,description+36,4);desc.MiscFlags=(uint32_t)se_load(c,description+40,4);if(c->error)return c->error;
   const unsigned bc_block=bc_block_bytes(desc.Format),plain_texel=plain_texel_bytes(desc.Format);
   const bool cube=desc.MiscFlags==D3D11_RESOURCE_MISC_TEXTURECUBE;
   if(initial&&(bc_block||(plain_texel&&(desc.MipLevels>1||desc.ArraySize>1||cube)))){
    // Initialized BC or multi-subresource plain textures (mips, arrays, cube maps): the Win64
    // table holds MipLevels*ArraySize records, subresource = mip + slice*MipLevels.
    const unsigned block=bc_block?bc_block:plain_texel,edge=bc_block?4u:1u;
    if(!desc.Width||!desc.Height||(desc.Usage!=D3D11_USAGE_DEFAULT&&desc.Usage!=D3D11_USAGE_IMMUTABLE)||desc.BindFlags!=D3D11_BIND_SHADER_RESOURCE||!desc.MipLevels||desc.MipLevels>15||!desc.ArraySize||desc.ArraySize>2048||desc.SampleDesc.Count!=1||desc.SampleDesc.Quality||desc.CPUAccessFlags||(desc.MiscFlags&&!cube)||(cube&&desc.ArraySize%6))return stop(c);
    unsigned maximum_mips=1;for(uint32_t dimension=std::max(desc.Width,desc.Height);dimension>1;dimension>>=1)++maximum_mips;if(desc.MipLevels>maximum_mips)return stop(c);
    const size_t count=(size_t)desc.MipLevels*desc.ArraySize;if(count>4096)return stop(c);
    const uint8_t*table=se_ptr(c,initial,count*16,0);if(!table)return c->error;
    std::vector<D3D11_SUBRESOURCE_DATA> native(count);std::vector<SeUploadStorage64> owned_mips(count);uint64_t total=0;
    // Snapshot the whole Win64 table before reading any guest payload.
    std::vector<uint8_t> records(table,table+count*16);
    static_assert(sizeof(D3D11_SUBRESOURCE_DATA)==16&&offsetof(D3D11_SUBRESOURCE_DATA,SysMemPitch)==8&&offsetof(D3D11_SUBRESOURCE_DATA,SysMemSlicePitch)==12,"Win64 subresource table");
    for(size_t sub=0;sub<count;++sub){const unsigned mip=(unsigned)(sub%desc.MipLevels);
     uint64_t source=0;std::memcpy(&source,records.data()+16*sub,8);std::memcpy(&native[sub].SysMemPitch,records.data()+16*sub+8,4);std::memcpy(&native[sub].SysMemSlicePitch,records.data()+16*sub+12,4);
     uint64_t width=std::max(1u,desc.Width>>mip),height=std::max(1u,desc.Height>>mip),row_bytes=((width+edge-1)/edge)*block,rows=(height+edge-1)/edge;
     uint64_t span=(rows-1)*native[sub].SysMemPitch+row_bytes;
     if(!source||native[sub].SysMemPitch<row_bytes||span>max_texture_transfer_bytes||total>max_texture_transfer_bytes-span||source>UINT64_MAX-span)return stop(c);total+=span;
     if(!owned_mips[sub].allocate((size_t)span,upload_mmap_profile))return stop(c);
     for(uint64_t row=0;row<rows;++row){const uint8_t*from=se_ptr(c,source+row*native[sub].SysMemPitch,(size_t)row_bytes,0);if(!from)return c->error;std::memcpy(owned_mips[sub].get()+row*native[sub].SysMemPitch,from,(size_t)row_bytes);}
     native[sub].pSysMem=owned_mips[sub].get();
    }
    ID3D11Texture2D*texture=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateTexture2D(&desc,native.data(),&texture);
    if(FAILED(hr)){if(texture)texture->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!texture)return stop(c);
    objects[destination].native=texture;objects[destination].references=1;if(fastadopt)register_slot_identity((unsigned)destination);se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
   }
   D3D11_SUBRESOURCE_DATA data{};SeUploadStorage64 owned;
   if(initial){
    // Original first initialized texture:8x8 RGBA8 DEFAULT, one mip/layer; the movie
    // thread's 256x256 RGBA8 is DYNAMIC+CPU_ACCESS_WRITE shader-resource with initial data.
    const bool initial_default=desc.Usage==D3D11_USAGE_DEFAULT&&!desc.CPUAccessFlags;
    const bool initial_dynamic=desc.Usage==D3D11_USAGE_DYNAMIC&&desc.CPUAccessFlags==D3D11_CPU_ACCESS_WRITE&&desc.BindFlags==D3D11_BIND_SHADER_RESOURCE;
    // Observed later: 2048x2048 A8_UNORM DEFAULT SRV (one mip). Uncompressed formats copy verbatim.
    const unsigned texel=plain_texel_bytes(desc.Format);
    if(!texel||(initial_dynamic&&desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM)||!(initial_default||initial_dynamic)||desc.MipLevels!=1||desc.ArraySize!=1||desc.SampleDesc.Count!=1||desc.SampleDesc.Quality||desc.MiscFlags)return stop(c);
    uint64_t row_bytes=(uint64_t)desc.Width*texel;if(!row_bytes||row_bytes>max_texture_transfer_bytes||!desc.Height||desc.Height>max_texture_transfer_bytes)return stop(c);
    uint64_t source=se_load(c,initial,8);data.SysMemPitch=(uint32_t)se_load(c,initial+8,4);data.SysMemSlicePitch=(uint32_t)se_load(c,initial+12,4);if(c->error)return c->error;
    uint64_t span=(uint64_t)(desc.Height-1)*data.SysMemPitch+row_bytes;
    if(!source||data.SysMemPitch<row_bytes||span>max_texture_transfer_bytes||source>UINT64_MAX-span)return stop(c);
    if(!owned.allocate((size_t)span,upload_mmap_profile))return stop(c);
    for(uint32_t row=0;row<desc.Height;++row){uint8_t*from=se_ptr(c,source+(uint64_t)row*data.SysMemPitch,row_bytes,0);if(!from)return c->error;std::memcpy(owned.get()+(size_t)row*data.SysMemPitch,from,(size_t)row_bytes);}
    data.pSysMem=owned.get(); // No guest backing pointer escapes into the native API.
   }
   ID3D11Texture2D*texture=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateTexture2D(&desc,initial?&data:nullptr,&texture);
   if(FAILED(hr)){if(texture)texture->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!texture)return stop(c);
   objects[destination].native=texture;objects[destination].references=1;if(fastadopt)register_slot_identity((unsigned)destination);se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if(kind==0&&slot==10){
   int resource=object(c,se_winarg(c,1));uint64_t source=se_winarg(c,2),output=se_winarg(c,3);if(c->error)return c->error;
   if(resource<0||objects[resource].role!=9||!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;
   D3D11_DEPTH_STENCIL_VIEW_DESC desc{};
   if(source){
    if(!se_ptr(c,source,24,0))return c->error;desc.Format=(DXGI_FORMAT)(uint32_t)se_load(c,source,4);desc.ViewDimension=(D3D11_DSV_DIMENSION)(uint32_t)se_load(c,source+4,4);desc.Flags=(uint32_t)se_load(c,source+8,4);
    if(desc.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2D)desc.Texture2D.MipSlice=(uint32_t)se_load(c,source+12,4);
    else if(desc.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2DMS){/* No active union members. */}
    else if(desc.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2DMSARRAY){desc.Texture2DMSArray.FirstArraySlice=(uint32_t)se_load(c,source+12,4);desc.Texture2DMSArray.ArraySize=(uint32_t)se_load(c,source+16,4);}
    else if(desc.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2DARRAY){desc.Texture2DArray.MipSlice=(uint32_t)se_load(c,source+12,4);desc.Texture2DArray.FirstArraySlice=(uint32_t)se_load(c,source+16,4);desc.Texture2DArray.ArraySize=(uint32_t)se_load(c,source+20,4);}
    else return stop(c);if(c->error)return c->error;
   }
   int destination=reserve_slot(c,13,13);if(destination<0)return c->error;
   ID3D11DepthStencilView*view=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateDepthStencilView(static_cast<ID3D11Texture2D*>(objects[resource].native),source?&desc:nullptr,&view);
   if(FAILED(hr)){if(view)view->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!view)return stop(c);
   objects[destination]={view,1,0,nullptr,13,9};if(fastadopt)register_slot_identity((unsigned)destination);set_parent((unsigned)destination,objects[resource].native,(unsigned)resource);se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if(kind==0&&(slot==7||slot==8||slot==9)){
   int resource=object(c,se_winarg(c,1));uint64_t desc=se_winarg(c,2),output=se_winarg(c,3);if(c->error)return c->error;
   if(resource>=0&&(objects[resource].role==24||objects[resource].role==25)&&slot==SE_D3D11_DEVICE_CREATE_SHADER_RESOURCE_VIEW){
    const bool texture1d=objects[resource].role==25;
    if(output&&!se_ptr(c,output,8,1))return c->error;
    D3D11_SHADER_RESOURCE_VIEW_DESC srv{};static_assert(sizeof(srv)==24&&offsetof(D3D11_SHADER_RESOURCE_VIEW_DESC,Texture3D)==8,"Win64 SRV descriptor");
    if(desc){const uint8_t*bytes=se_ptr(c,desc,24,0);if(!bytes)return c->error;std::memcpy(&srv,bytes,24);if(srv.ViewDimension!=(texture1d?D3D11_SRV_DIMENSION_TEXTURE1D:D3D11_SRV_DIMENSION_TEXTURE3D))return stop(c);}
    ID3D11Resource*native_resource=texture1d?static_cast<ID3D11Resource*>(static_cast<ID3D11Texture1D*>(objects[resource].native)):static_cast<ID3D11Resource*>(static_cast<ID3D11Texture3D*>(objects[resource].native));ID3D11ShaderResourceView*view=nullptr;
    HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateShaderResourceView(native_resource,desc?&srv:nullptr,output?&view:nullptr);
    if(!output)return finish(c,(uint32_t)hr);
    if(FAILED(hr)){if(view)view->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!view)return stop(c);
    int destination=adopt(c,view,11,11);if(destination<0){view->Release();return c->error;}
    set_parent((unsigned)destination,objects[resource].native,(unsigned)resource);se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
   }
   if(resource>=0&&objects[resource].role==24&&slot==SE_D3D11_DEVICE_CREATE_UNORDERED_ACCESS_VIEW){
    if(output&&!se_ptr(c,output,8,1))return c->error;
    D3D11_UNORDERED_ACCESS_VIEW_DESC uav{};static_assert(sizeof(uav)==20&&offsetof(D3D11_UNORDERED_ACCESS_VIEW_DESC,Texture3D)==8,"Win64 UAV descriptor");
    if(desc){const uint8_t*bytes=se_ptr(c,desc,20,0);if(!bytes)return c->error;std::memcpy(&uav,bytes,20);if(uav.ViewDimension!=D3D11_UAV_DIMENSION_TEXTURE3D)return stop(c);}
    ID3D11Resource*native_resource=static_cast<ID3D11Texture3D*>(objects[resource].native);ID3D11UnorderedAccessView*view=nullptr;
    HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateUnorderedAccessView(native_resource,desc?&uav:nullptr,output?&view:nullptr);
    if(!output)return finish(c,(uint32_t)hr);
    if(FAILED(hr)){if(view)view->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!view)return stop(c);
    int destination=adopt(c,view,12,12);if(destination<0){view->Release();return c->error;}
    set_parent((unsigned)destination,objects[resource].native,(unsigned)resource);se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
   }
   if(resource>=0&&objects[resource].role==18&&slot==SE_D3D11_DEVICE_CREATE_UNORDERED_ACCESS_VIEW){
    if(output&&!se_ptr(c,output,8,1))return c->error;auto*buffer=static_cast<ID3D11Buffer*>(objects[resource].native);D3D11_BUFFER_DESC bd{};buffer->GetDesc(&bd);
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};if(desc){const uint8_t*bytes=se_ptr(c,desc,20,0);if(!bytes)return c->error;std::memcpy(&ud,bytes,20);if(ud.ViewDimension!=D3D11_UAV_DIMENSION_BUFFER)return stop(c);}
    const bool structured=bd.MiscFlags==D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    const bool raw=bd.MiscFlags==D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    if(!structured&&!raw)return stop(c);
    if(!desc){if(raw){if(output)se_store(c,output,0,8);return finish(c,(uint32_t)E_INVALIDARG);}ud.Format=DXGI_FORMAT_UNKNOWN;ud.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;ud.Buffer.FirstElement=0;ud.Buffer.NumElements=bd.ByteWidth/bd.StructureByteStride;}
    uint32_t end=ud.Buffer.FirstElement+ud.Buffer.NumElements;if(!ud.Buffer.NumElements||end<ud.Buffer.FirstElement)return stop(c);
    if(structured){if(ud.Format!=DXGI_FORMAT_UNKNOWN||end>bd.ByteWidth/bd.StructureByteStride||ud.Buffer.Flags&~(D3D11_BUFFER_UAV_FLAG_APPEND|D3D11_BUFFER_UAV_FLAG_COUNTER)||ud.Buffer.Flags==(D3D11_BUFFER_UAV_FLAG_APPEND|D3D11_BUFFER_UAV_FLAG_COUNTER))return stop(c);}
    else if(ud.Format!=DXGI_FORMAT_R32_TYPELESS||ud.Buffer.Flags!=D3D11_BUFFER_UAV_FLAG_RAW||end>bd.ByteWidth/4)return stop(c);
    ID3D11UnorderedAccessView*view=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateUnorderedAccessView(buffer,desc?&ud:nullptr,output?&view:nullptr);
    if(!output)return finish(c,(uint32_t)hr);if(FAILED(hr)){if(view)view->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!view)return stop(c);
    int destination=adopt(c,view,12,12);if(destination<0){view->Release();return c->error;}set_parent((unsigned)destination,objects[resource].native,(unsigned)resource);se_store(c,output,proxy((unsigned)destination),8);return finish(c,(uint32_t)hr);
   }
   if(resource>=0&&objects[resource].role==18&&slot==SE_D3D11_DEVICE_CREATE_SHADER_RESOURCE_VIEW){
    if(output&&!se_ptr(c,output,8,1))return c->error;
    auto*buffer=static_cast<ID3D11Buffer*>(objects[resource].native);D3D11_BUFFER_DESC bd{};buffer->GetDesc(&bd);
    const bool structured=bd.MiscFlags==D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    const bool raw=bd.MiscFlags==D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    if(!structured&&!raw)return stop(c);
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    if(desc){const uint8_t*bytes=se_ptr(c,desc,24,0);if(!bytes)return c->error;std::memcpy(&sd,bytes,24);}
    else{if(raw){if(output)se_store(c,output,0,8);return finish(c,(uint32_t)E_INVALIDARG);}sd.Format=DXGI_FORMAT_UNKNOWN;sd.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;sd.Buffer.FirstElement=0;sd.Buffer.NumElements=bd.ByteWidth/bd.StructureByteStride;}
    // Raw SRV indexing is in DWORDs, independent of byte-address shader operands.
    // BUFFEREX's Flags lives at +16; the final inactive union word is ignored.
    uint32_t end=sd.Buffer.FirstElement+sd.Buffer.NumElements;
    if(!sd.Buffer.NumElements||end<sd.Buffer.FirstElement)return stop(c);
    if(structured){if(sd.ViewDimension!=D3D11_SRV_DIMENSION_BUFFER||sd.Format!=DXGI_FORMAT_UNKNOWN||!bd.StructureByteStride||end>bd.ByteWidth/bd.StructureByteStride)return stop(c);}
    else if(sd.ViewDimension!=D3D11_SRV_DIMENSION_BUFFEREX||sd.Format!=DXGI_FORMAT_R32_TYPELESS||sd.BufferEx.Flags!=D3D11_BUFFEREX_SRV_FLAG_RAW||end>bd.ByteWidth/4)return stop(c);
    ID3D11ShaderResourceView*view=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateShaderResourceView(buffer,desc?&sd:nullptr,output?&view:nullptr);
    if(!output)return finish(c,(uint32_t)hr);if(FAILED(hr)){if(view)view->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!view)return stop(c);
    int destination=adopt(c,view,11,11);if(destination<0){view->Release();return c->error;}set_parent((unsigned)destination,objects[resource].native,(unsigned)resource);se_store(c,output,proxy((unsigned)destination),8);return finish(c,(uint32_t)hr);
   }
   if(resource<0||objects[resource].role!=9||!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;
   if(slot==8){D3D11_TEXTURE2D_DESC td{};static_cast<ID3D11Texture2D*>(objects[resource].native)->GetDesc(&td);if(td.SampleDesc.Count!=1)return stop(c);} // D3D11 has no multisampled UAV view.
   D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
   if(slot==7&&desc){
    if(!se_ptr(c,desc,24,0))return c->error;srv.Format=(DXGI_FORMAT)(uint32_t)se_load(c,desc,4);srv.ViewDimension=(D3D11_SRV_DIMENSION)(uint32_t)se_load(c,desc+4,4);
    if(srv.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D){srv.Texture2D.MostDetailedMip=(uint32_t)se_load(c,desc+8,4);srv.Texture2D.MipLevels=(uint32_t)se_load(c,desc+12,4);}
    else if(srv.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2DMS){/* No active union members. */}
    else if(srv.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2DMSARRAY){srv.Texture2DMSArray.FirstArraySlice=(uint32_t)se_load(c,desc+8,4);srv.Texture2DMSArray.ArraySize=(uint32_t)se_load(c,desc+12,4);}
    else if(srv.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2DARRAY){srv.Texture2DArray.MostDetailedMip=(uint32_t)se_load(c,desc+8,4);srv.Texture2DArray.MipLevels=(uint32_t)se_load(c,desc+12,4);srv.Texture2DArray.FirstArraySlice=(uint32_t)se_load(c,desc+16,4);srv.Texture2DArray.ArraySize=(uint32_t)se_load(c,desc+20,4);}
    else if(srv.ViewDimension==D3D11_SRV_DIMENSION_TEXTURECUBE){srv.TextureCube.MostDetailedMip=(uint32_t)se_load(c,desc+8,4);srv.TextureCube.MipLevels=(uint32_t)se_load(c,desc+12,4);}
    else if(srv.ViewDimension==D3D11_SRV_DIMENSION_TEXTURECUBEARRAY){srv.TextureCubeArray.MostDetailedMip=(uint32_t)se_load(c,desc+8,4);srv.TextureCubeArray.MipLevels=(uint32_t)se_load(c,desc+12,4);srv.TextureCubeArray.First2DArrayFace=(uint32_t)se_load(c,desc+16,4);srv.TextureCubeArray.NumCubes=(uint32_t)se_load(c,desc+20,4);}
    else return stop(c);if(c->error)return c->error;
   }
   D3D11_RENDER_TARGET_VIEW_DESC rtv{};
   if(slot==9&&desc){
    if(!se_ptr(c,desc,20,0))return c->error;rtv.Format=(DXGI_FORMAT)(uint32_t)se_load(c,desc,4);rtv.ViewDimension=(D3D11_RTV_DIMENSION)(uint32_t)se_load(c,desc+4,4);
    if(rtv.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D)rtv.Texture2D.MipSlice=(uint32_t)se_load(c,desc+8,4);
    else if(rtv.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2DMS){/* No active union members. */}
    else if(rtv.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY){rtv.Texture2DMSArray.FirstArraySlice=(uint32_t)se_load(c,desc+8,4);rtv.Texture2DMSArray.ArraySize=(uint32_t)se_load(c,desc+12,4);}
    else if(rtv.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2DARRAY){rtv.Texture2DArray.MipSlice=(uint32_t)se_load(c,desc+8,4);rtv.Texture2DArray.FirstArraySlice=(uint32_t)se_load(c,desc+12,4);rtv.Texture2DArray.ArraySize=(uint32_t)se_load(c,desc+16,4);}
    else return stop(c);if(c->error)return c->error;
   }
   D3D11_UNORDERED_ACCESS_VIEW_DESC uav{};
   if(slot==8&&desc){
    if(!se_ptr(c,desc,20,0))return c->error;uav.Format=(DXGI_FORMAT)(uint32_t)se_load(c,desc,4);uav.ViewDimension=(D3D11_UAV_DIMENSION)(uint32_t)se_load(c,desc+4,4);
    if(uav.ViewDimension==D3D11_UAV_DIMENSION_TEXTURE2D)uav.Texture2D.MipSlice=(uint32_t)se_load(c,desc+8,4);
    else if(uav.ViewDimension==D3D11_UAV_DIMENSION_TEXTURE2DARRAY){uav.Texture2DArray.MipSlice=(uint32_t)se_load(c,desc+8,4);uav.Texture2DArray.FirstArraySlice=(uint32_t)se_load(c,desc+12,4);uav.Texture2DArray.ArraySize=(uint32_t)se_load(c,desc+16,4);}
    else return stop(c);if(c->error)return c->error;
   }
   unsigned view_role=slot==9?10:(slot==7?11:12);int destination=reserve_slot(c,view_role,view_role);if(destination<0)return c->error;
   IUnknown*view=nullptr;HRESULT hr;
   if(slot==9){ID3D11RenderTargetView*v=nullptr;hr=static_cast<ID3D11Device*>(o.native)->CreateRenderTargetView(static_cast<ID3D11Texture2D*>(objects[resource].native),desc?&rtv:nullptr,&v);view=v;}
   else if(slot==7){ID3D11ShaderResourceView*v=nullptr;hr=static_cast<ID3D11Device*>(o.native)->CreateShaderResourceView(static_cast<ID3D11Texture2D*>(objects[resource].native),desc?&srv:nullptr,&v);view=v;}
   else{ID3D11UnorderedAccessView*v=nullptr;hr=static_cast<ID3D11Device*>(o.native)->CreateUnorderedAccessView(static_cast<ID3D11Texture2D*>(objects[resource].native),desc?&uav:nullptr,&v);view=v;}
   if(FAILED(hr)){if(view)view->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!view)return stop(c);
   objects[destination]={view,1,0,nullptr,view_role,9};if(fastadopt)register_slot_identity((unsigned)destination);set_parent((unsigned)destination,objects[resource].native,(unsigned)resource);se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if(((role==11&&(parent_role(o)==24||parent_role(o)==25||parent_role(o)==18))||(role==12&&(parent_role(o)==24||parent_role(o)==18)))&&slot==0){
   const uint8_t*bytes=se_ptr(c,se_winarg(c,1),16,0);uint64_t output=se_winarg(c,2);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;
   GUID iid;std::memcpy(&iid,bytes,16);const GUID unknown=__uuidof(IUnknown),child=__uuidof(ID3D11DeviceChild),view=__uuidof(ID3D11View),specific=role==11?__uuidof(ID3D11ShaderResourceView):__uuidof(ID3D11UnorderedAccessView);
   bool u=!std::memcmp(&iid,&unknown,16),d=!std::memcmp(&iid,&child,16),v=!std::memcmp(&iid,&view,16),t=!std::memcmp(&iid,&specific,16);if(!u&&!d&&!v&&!t)return stop(c);if(o.references==UINT32_MAX)return stop(c);
   void*returned=nullptr;HRESULT hr=o.native->QueryInterface(iid,&returned);if(FAILED(hr)){se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!returned)return stop(c);
   IUnknown*identity;if(u)identity=static_cast<IUnknown*>(returned);else if(d)identity=static_cast<IUnknown*>(static_cast<ID3D11DeviceChild*>(returned));else if(v)identity=static_cast<IUnknown*>(static_cast<ID3D11View*>(returned));else if(role==11)identity=static_cast<IUnknown*>(static_cast<ID3D11ShaderResourceView*>(returned));else identity=static_cast<IUnknown*>(static_cast<ID3D11UnorderedAccessView*>(returned));
   if(identity!=o.native){identity->Release();return stop(c);}++o.references;se_store(c,output,proxy(kind),8);return finish(c,(uint32_t)hr);
  }
  if(((role==11&&(parent_role(o)==24||parent_role(o)==25||parent_role(o)==18))||(role==12&&(parent_role(o)==24||parent_role(o)==18)))&&slot==3){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;if(objects[0].references==UINT32_MAX)return stop(c);
   ID3D11Device*device=nullptr;static_cast<ID3D11View*>(o.native)->GetDevice(&device);if(!device)return stop(c);
   if((parent_role(o)!=18&&(!objects[o.parent_slot].parent||device!=objects[o.parent_slot].parent))||(objects[0].native&&objects[0].native!=device)){device->Release();return stop(c);}
   objects[0].native=device;++objects[0].references;se_store(c,output,proxy(0),8);return finish(c,0);
  }
  if(role==11&&parent_role(o)==18&&slot==SE_D3D11_SHADER_RESOURCE_VIEW_GET_DESC){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,24,1))return c->error;
   D3D11_SHADER_RESOURCE_VIEW_DESC desc{};static_cast<ID3D11ShaderResourceView*>(o.native)->GetDesc(&desc);
   if(desc.ViewDimension!=D3D11_SRV_DIMENSION_BUFFER&&desc.ViewDimension!=D3D11_SRV_DIMENSION_BUFFEREX)return stop(c);
   // Write active fields only; inactive union bytes retain their guest values.
   se_store(c,output,(uint32_t)desc.Format,4);se_store(c,output+4,(uint32_t)desc.ViewDimension,4);
   se_store(c,output+8,desc.Buffer.FirstElement,4);se_store(c,output+12,desc.Buffer.NumElements,4);
   if(desc.ViewDimension==D3D11_SRV_DIMENSION_BUFFEREX)se_store(c,output+16,desc.BufferEx.Flags,4);
   return finish(c,0);
  }
  if(role==11&&(parent_role(o)==24||parent_role(o)==25)&&slot==SE_D3D11_SHADER_RESOURCE_VIEW_GET_DESC){
   const bool texture1d=parent_role(o)==25;
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,24,1))return c->error;
   D3D11_SHADER_RESOURCE_VIEW_DESC desc{};static_cast<ID3D11ShaderResourceView*>(o.native)->GetDesc(&desc);if(desc.ViewDimension!=(texture1d?D3D11_SRV_DIMENSION_TEXTURE1D:D3D11_SRV_DIMENSION_TEXTURE3D))return stop(c);
   // Only these four DWORDs are active for Texture1D/Texture3D. Leave the guest's
   // inactive union tail untouched; no Windows padding-byte parity claim.
   const uint32_t fields[]={(uint32_t)desc.Format,(uint32_t)desc.ViewDimension,texture1d?desc.Texture1D.MostDetailedMip:desc.Texture3D.MostDetailedMip,texture1d?desc.Texture1D.MipLevels:desc.Texture3D.MipLevels};for(unsigned i=0;i<4;++i)se_store(c,output+4*i,fields[i],4);return finish(c,0);
  }
  if(role==12&&parent_role(o)==18&&slot==SE_D3D11_UNORDERED_ACCESS_VIEW_GET_DESC){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,20,1))return c->error;
   D3D11_UNORDERED_ACCESS_VIEW_DESC desc{};static_assert(sizeof(desc)==20,"Win64 buffer UAV descriptor");static_cast<ID3D11UnorderedAccessView*>(o.native)->GetDesc(&desc);if(desc.ViewDimension!=D3D11_UAV_DIMENSION_BUFFER)return stop(c);
   std::memcpy(se_ptr(c,output,20,1),&desc,20);return finish(c,0);
  }
  if(role==12&&parent_role(o)==24&&slot==SE_D3D11_UNORDERED_ACCESS_VIEW_GET_DESC){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,20,1))return c->error;
   D3D11_UNORDERED_ACCESS_VIEW_DESC desc{};static_cast<ID3D11UnorderedAccessView*>(o.native)->GetDesc(&desc);if(desc.ViewDimension!=D3D11_UAV_DIMENSION_TEXTURE3D)return stop(c);
   const uint32_t fields[]={(uint32_t)desc.Format,(uint32_t)desc.ViewDimension,desc.Texture3D.MipSlice,desc.Texture3D.FirstWSlice,desc.Texture3D.WSize};for(unsigned i=0;i<5;++i)se_store(c,output+4*i,fields[i],4);return finish(c,0);
  }
  if((role==10||role==11||role==12||role==13)&&slot==7){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;
   ID3D11Resource*resource=nullptr;static_cast<ID3D11View*>(o.native)->GetResource(&resource);if(!resource)return stop(c);
   /* The live native view owns its parent even when the guest texture's
    * reference count reached zero. Its borrowed identity is valid exactly
    * while this view lives; the returned native reference reactivates the same typed resource proxy. */
   unsigned resource_role=parent_role(o);ID3D11Resource*expected=nullptr;
   if(resource_role==9)expected=static_cast<ID3D11Texture2D*>(o.parent);else if(resource_role==18)expected=static_cast<ID3D11Buffer*>(o.parent);else if(resource_role==24)expected=static_cast<ID3D11Texture3D*>(o.parent);else if(resource_role==25)expected=static_cast<ID3D11Texture1D*>(o.parent);
   if(!expected||resource!=expected){resource->Release();return stop(c);}
   int destination=adopt(c,o.parent,resource_role,o.parent_slot);if(destination<0){resource->Release();return c->error;}
   se_store(c,output,proxy(destination),8);return finish(c,0);
  }
  if(kind==1&&slot==50){
   int view=object(c,se_winarg(c,1));uint64_t source=se_winarg(c,2);if(c->error)return c->error;
   if(view<0||objects[view].role!=10||!source)return stop(c);uint8_t*data=se_ptr(c,source,16,0);if(!data)return c->error;float color[4];std::memcpy(color,data,16);
   static_cast<ID3D11DeviceContext*>(o.native)->ClearRenderTargetView(static_cast<ID3D11RenderTargetView*>(objects[view].native),color);return finish(c,0);
  }
  // Pipeline-state setters observed on the movie/render path. Each array entry
  // may be NULL; every non-NULL guest object must have the expected role.
  // Constant buffers: VS7 PS16 GS22 HS62 DS66 CS71; SRVs: PS8 VS25 GS31 HS59 DS63 CS67;
  // samplers: PS10 VS26 GS32 HS61 DS65 CS70.
lean_setters:
  if(kind==1&&(slot==7||slot==16||slot==22||slot==62||slot==66||slot==71||slot==8||slot==25||slot==31||slot==59||slot==63||slot==67||slot==10||slot==26||slot==32||slot==61||slot==65||slot==70)){
   uint32_t start=(uint32_t)se_winarg(c,1),count=(uint32_t)se_winarg(c,2);uint64_t array=se_winarg(c,3);if(c->error)return c->error;
   const bool buffers=slot==7||slot==16||slot==22||slot==62||slot==66||slot==71,views=slot==8||slot==25||slot==31||slot==59||slot==63||slot==67;
   const uint32_t limit=buffers?D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT:views?D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT:D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT;
   if(start>=limit||count>limit-start||(count&&!array))return stop(c);
   if(!count){
    if(__builtin_expect(fastdisp,0)){++fastdisp_state->hits;if(buffers)++fastdisp_state->cb_hits;else if(views)++fastdisp_state->srv_hits;else ++fastdisp_state->smp_hits;return finish_fast(c,0,ret_ptr);}
    auto*context=static_cast<ID3D11DeviceContext*>(o.native);
    switch(slot){
    case 7:context->VSSetConstantBuffers(start,0,nullptr);break;case 16:context->PSSetConstantBuffers(start,0,nullptr);break;case 22:context->GSSetConstantBuffers(start,0,nullptr);break;
    case 62:context->HSSetConstantBuffers(start,0,nullptr);break;case 66:context->DSSetConstantBuffers(start,0,nullptr);break;case 71:context->CSSetConstantBuffers(start,0,nullptr);break;
    case 8:context->PSSetShaderResources(start,0,nullptr);break;case 25:context->VSSetShaderResources(start,0,nullptr);break;case 31:context->GSSetShaderResources(start,0,nullptr);break;
    case 59:context->HSSetShaderResources(start,0,nullptr);break;case 63:context->DSSetShaderResources(start,0,nullptr);break;case 67:context->CSSetShaderResources(start,0,nullptr);break;
    case 10:context->PSSetSamplers(start,0,nullptr);break;case 26:context->VSSetSamplers(start,0,nullptr);break;case 32:context->GSSetSamplers(start,0,nullptr);break;
    case 61:context->HSSetSamplers(start,0,nullptr);break;case 65:context->DSSetSamplers(start,0,nullptr);break;default:context->CSSetSamplers(start,0,nullptr);break;}
    return finish_fast(c,0,ret_ptr);
   }
   void*natives[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];
   int memo_index[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];
   uint64_t guests[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];
   const bool tileopt_srv=views&&tileopt.enabled()&&slot!=67;
   const bool need_idx=fastdisp||tileopt_srv;
   const uint8_t*entries=se_ptr(c,array,(size_t)count*8,0);if(!entries)return c->error;
   /* R21 cpumain: avoid 2.5 KiB per-call zero-init + 128-entry loop; populate only [0..count). */
   std::memcpy(guests,entries,(size_t)count*8);
   const unsigned fd_stage=buffers?se64_fastdisp::cb_slot_to_stage(slot):views?se64_fastdisp::srv_slot_to_stage(slot):se64_fastdisp::smp_slot_to_stage(slot);
   if(__builtin_expect(fastdisp,0)){
    const bool hit=buffers?fastdisp_state->cb_match(fd_stage,start,count,guests,objects):views?fastdisp_state->srv_match(fd_stage,start,count,guests,objects):fastdisp_state->smp_match(fd_stage,start,count,guests,objects);
    if(hit)return finish_fast(c,0,ret_ptr);
   }
   for(uint32_t i=0;i<count;++i){const uint64_t g=guests[i];if(!g){natives[i]=nullptr;if(__builtin_expect(need_idx,0))memo_index[i]=-1;continue;}
    int index=object(c,g);if(c->error)return c->error;if(index<0)return stop(c);unsigned r=objects[index].role;
    if(buffers?!((index>=4&&index<8)||r==18):views?r!=11:r!=14)return stop(c);if(__builtin_expect(need_idx,0))memo_index[i]=index;natives[i]=objects[index].native;}
   auto*context=static_cast<ID3D11DeviceContext*>(o.native);
   auto*b=reinterpret_cast<ID3D11Buffer*const*>(natives);auto*v=reinterpret_cast<ID3D11ShaderResourceView*const*>(natives);auto*m=reinterpret_cast<ID3D11SamplerState*const*>(natives);
   IUnknown*srv_res_ids[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];
   if(__builtin_expect(views&&(fastdisp||tileopt_srv),0)){
    for(uint32_t i=0;i<count;++i)srv_res_ids[i]=memo_index[i]>=0?fastdisp_view_res(memo_index[i]):nullptr;
   }
   if(__builtin_expect(tileopt_srv,0)){
    ID3D11Resource*res[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];
    for(uint32_t i=0;i<count;++i)res[i]=memo_index[i]>=0?static_cast<ID3D11Resource*>(objects[memo_index[i]].parent):nullptr;
    tileopt.on_set_gfx_srvs(context,fd_stage,start,count,v,res);
   }
   switch(slot){
   case 7:context->VSSetConstantBuffers(start,count,b);break;case 16:context->PSSetConstantBuffers(start,count,b);break;case 22:context->GSSetConstantBuffers(start,count,b);break;
   case 62:context->HSSetConstantBuffers(start,count,b);break;case 66:context->DSSetConstantBuffers(start,count,b);break;case 71:context->CSSetConstantBuffers(start,count,b);break;
   case 8:context->PSSetShaderResources(start,count,v);break;case 25:context->VSSetShaderResources(start,count,v);break;case 31:context->GSSetShaderResources(start,count,v);break;
   case 59:context->HSSetShaderResources(start,count,v);break;case 63:context->DSSetShaderResources(start,count,v);break;case 67:context->CSSetShaderResources(start,count,v);break;
   case 10:context->PSSetSamplers(start,count,m);break;case 26:context->VSSetSamplers(start,count,m);break;case 32:context->GSSetSamplers(start,count,m);break;
   case 61:context->HSSetSamplers(start,count,m);break;case 65:context->DSSetSamplers(start,count,m);break;default:context->CSSetSamplers(start,count,m);break;}
   if(__builtin_expect(fastdisp,0)){
    if(buffers)fastdisp_state->cb_store(fd_stage,start,count,guests,memo_index,natives);
    else if(views)fastdisp_state->srv_store(fd_stage,start,count,guests,memo_index,natives,srv_res_ids);
    else fastdisp_state->smp_store(fd_stage,start,count,guests,memo_index,natives);
   }
   return finish_fast(c,0,ret_ptr);
  }
  // Typed programmable stages; class linkage instances remain outside this profile.
lean_shaders:
  if(kind==1&&(slot==9||slot==11||slot==69||slot==23||slot==60||slot==64)){
   uint64_t shader=se_winarg(c,1),instances=se_winarg(c,2);uint32_t instance_count=(uint32_t)se_winarg(c,3);if(c->error)return c->error;
   if(instances||instance_count)return stop(c);/* class linkage instances unsupported */
   const unsigned fd_stage=se64_fastdisp::shader_slot_to_stage(slot);
   if(__builtin_expect(fastdisp,0)&&fastdisp_state->shader_match(fd_stage,shader,objects))return finish_fast(c,0,ret_ptr);
   const unsigned want=slot==11?21u:slot==9?22u:slot==69?23u:slot==23?27u:slot==60?28u:29u;
   void*native=nullptr;int memo_index=-1;
   if(shader){if(!want)return stop(c);int index=object(c,shader);if(c->error)return c->error;if(index<0||objects[index].role!=want)return stop(c);native=objects[index].native;memo_index=index;}
   auto*context=static_cast<ID3D11DeviceContext*>(o.native);
   switch(slot){case 11:context->VSSetShader(static_cast<ID3D11VertexShader*>(native),nullptr,0);break;case 9:context->PSSetShader(static_cast<ID3D11PixelShader*>(native),nullptr,0);break;
   case 69:context->CSSetShader(static_cast<ID3D11ComputeShader*>(native),nullptr,0);break;case 23:context->GSSetShader(static_cast<ID3D11GeometryShader*>(native),nullptr,0);break;case 60:context->HSSetShader(static_cast<ID3D11HullShader*>(native),nullptr,0);break;default:context->DSSetShader(static_cast<ID3D11DomainShader*>(native),nullptr,0);break;}
   if(__builtin_expect(fastdisp,0))fastdisp_state->shader_store(fd_stage,shader,memo_index,native);
   return finish_fast(c,0,ret_ptr);
  }
  if(kind==1&&slot==SE_D3D11_CONTEXT_SO_SET_TARGETS){
   uint32_t count=(uint32_t)se_winarg(c,1);uint64_t array=se_winarg(c,2),offsets=se_winarg(c,3);if(c->error)return c->error;
   if(count>D3D11_SO_BUFFER_SLOT_COUNT||(count&&!array))return stop(c);ID3D11Buffer*buffers[D3D11_SO_BUFFER_SLOT_COUNT]{};UINT starts[D3D11_SO_BUFFER_SLOT_COUNT]{};
   if(count){const uint8_t*e=se_ptr(c,array,(size_t)count*8,0);if(!e)return c->error;uint64_t guests[D3D11_SO_BUFFER_SLOT_COUNT]{};std::memcpy(guests,e,(size_t)count*8);if(offsets){const uint8_t*p=se_ptr(c,offsets,(size_t)count*4,0);if(!p)return c->error;std::memcpy(starts,p,(size_t)count*4);}
    for(uint32_t i=0;i<count;++i){if(!guests[i])continue;int index=object(c,guests[i]);if(c->error)return c->error;if(index<0||objects[index].role!=18)return stop(c);auto*buffer=static_cast<ID3D11Buffer*>(objects[index].native);D3D11_BUFFER_DESC desc{};buffer->GetDesc(&desc);if(!(desc.BindFlags&D3D11_BIND_STREAM_OUTPUT)||(offsets&&starts[i]!=D3D11_APPEND_ALIGNED_ELEMENT&&(starts[i]>=desc.ByteWidth||(starts[i]&3))))return stop(c);buffers[i]=buffer;}}
   // The pinned native DXVK saves XFB counters when its render pass ends, using
   // the current bindings. Submit that pass before replacing the bindings so
   // unbind/rebind with UINT_MAX really resumes the previous write position.
   // Flush preserves native command order and does not wait for GPU completion.
   auto*context=static_cast<ID3D11DeviceContext*>(o.native);if(so_targets_bound)context->Flush();
   context->SOSetTargets(count,count?buffers:nullptr,count&&offsets?starts:nullptr);
   if(fastdisp_state)fastdisp_state->on_so_set_targets(count,count?buffers:nullptr);
   so_targets_bound=false;for(uint32_t i=0;i<count;++i)so_targets_bound|=buffers[i]!=nullptr;return finish(c,0);
  }
  if(kind==1&&slot==SE_D3D11_CONTEXT_DRAW_AUTO){if(__builtin_expect(shadowopt.should_skip_draw(),0))return finish_fast(c,0,ret_ptr);++draws;auto*context=static_cast<ID3D11DeviceContext*>(o.native);tileopt.before_draw(context,false);if(__builtin_expect(gputime.recording(),0))gputime.on_draw(context,0,1);context->DrawAuto();return finish_fast(c,0,ret_ptr);}
  if(kind==1&&slot==68){
   // CSSetUnorderedAccessViews(start,count,UAV array,initial counts or NULL); entries may be NULL.
   uint32_t start=(uint32_t)se_winarg(c,1),count=(uint32_t)se_winarg(c,2);uint64_t array=se_winarg(c,3),counts=se_winarg(c,4);if(c->error)return c->error;
   if(start>=D3D11_PS_CS_UAV_REGISTER_COUNT||count>D3D11_PS_CS_UAV_REGISTER_COUNT-start||(count&&!array))return stop(c);
   ID3D11UnorderedAccessView*views[D3D11_PS_CS_UAV_REGISTER_COUNT]{};IUnknown*uav_res[D3D11_PS_CS_UAV_REGISTER_COUNT]{};UINT initial[D3D11_PS_CS_UAV_REGISTER_COUNT];for(auto&x:initial)x=UINT32_MAX;
   if(count){const uint8_t*e=se_ptr(c,array,(size_t)count*8,0);if(!e)return c->error;uint64_t guests[D3D11_PS_CS_UAV_REGISTER_COUNT];std::memcpy(guests,e,(size_t)count*8);
    if(counts){const uint8_t*n=se_ptr(c,counts,(size_t)count*4,0);if(!n)return c->error;std::memcpy(initial,n,(size_t)count*4);}
    for(uint32_t i=0;i<count;++i){if(!guests[i])continue;int index=object(c,guests[i]);if(c->error)return c->error;if(index<0||objects[index].role!=12)return stop(c);views[i]=static_cast<ID3D11UnorderedAccessView*>(objects[index].native);if(fastdisp_state)uav_res[i]=fastdisp_view_res(index);}}
   static_cast<ID3D11DeviceContext*>(o.native)->CSSetUnorderedAccessViews(start,count,count?views:nullptr,count&&counts?initial:nullptr);
   if(fastdisp_state)fastdisp_state->on_cs_set_uavs(start,count,count?uav_res:nullptr);
   return finish(c,0);
  }
  if(kind==1&&slot==41){
   uint32_t x=(uint32_t)se_winarg(c,1),y=(uint32_t)se_winarg(c,2),z=(uint32_t)se_winarg(c,3);if(c->error)return c->error;
   if(x>D3D11_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION||y>D3D11_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION||z>D3D11_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION)return stop(c);
   if(__builtin_expect(gputime.recording(),0))gputime.on_dispatch(static_cast<ID3D11DeviceContext*>(o.native));
   ++dispatches;static_cast<ID3D11DeviceContext*>(o.native)->Dispatch(x,y,z);return finish(c,0);
  }
lean_draw20:
  if(kind==1&&(slot==20||slot==21)){
   uint32_t vertices=(uint32_t)se_winarg(c,1),instances=(uint32_t)se_winarg(c,2),start=(uint32_t)se_winarg(c,3);
   if(c->error)return c->error;if(vertices>UINT32_C(0x1000000)||instances>UINT32_C(0x1000000))return stop(c);
   auto*context=static_cast<ID3D11DeviceContext*>(o.native);
   /* The capture note is built only while a frame capture is active: snprintf
    * here ran on every draw of the normal path before and was discarded. */
   if(slot==20){int32_t base_vertex=(int32_t)(uint32_t)se_winarg(c,4);uint32_t start_instance=(uint32_t)se_winarg(c,5);if(c->error)return c->error;if(__builtin_expect(shadowopt.should_skip_draw(),0))return finish_fast(c,0,ret_ptr);++draws;Ge1pSaved ge1p_saved=ge1p_pre(context);if(!ge1p_saved.skip){tileopt.before_draw(context,ge1p_saved.ds!=nullptr||ge1p_saved.d0_want);dseqd0_enter(context,ge1p_saved);if(__builtin_expect(gputime.recording(),0))gputime.on_draw(context,vertices,instances);const bool nullps=nullps_pre(context);zfill_lrz_kill_draw(context,ge1p_saved,[&]{context->DrawIndexedInstanced(vertices,instances,start,base_vertex,start_instance);});context->DrawIndexedInstanced(vertices,instances,start,base_vertex,start_instance);if(nullps)context->PSSetShader(nullptr,nullptr,0);}ge1p_post(context,ge1p_saved);
    if(frame_capture.active()){char da[192];std::snprintf(da,sizeof(da),"{\"indexed_instanced\":true,\"index_count\":%u,\"instance_count\":%u,\"start_index\":%u,\"base_vertex\":%d,\"start_instance\":%u}",vertices,instances,start,base_vertex,start_instance);se64_frame_capture::capture(frame_capture,context,da);}}
   else{uint32_t start_instance=(uint32_t)se_winarg(c,4);if(c->error)return c->error;if(__builtin_expect(shadowopt.should_skip_draw(),0))return finish_fast(c,0,ret_ptr);++draws;Ge1pSaved ge1p_saved=ge1p_pre(context);if(!ge1p_saved.skip){tileopt.before_draw(context,ge1p_saved.ds!=nullptr||ge1p_saved.d0_want);dseqd0_enter(context,ge1p_saved);if(__builtin_expect(gputime.recording(),0))gputime.on_draw(context,vertices,instances);const bool nullps=nullps_pre(context);zfill_lrz_kill_draw(context,ge1p_saved,[&]{context->DrawInstanced(vertices,instances,start,start_instance);});context->DrawInstanced(vertices,instances,start,start_instance);if(nullps)context->PSSetShader(nullptr,nullptr,0);}ge1p_post(context,ge1p_saved);
    if(frame_capture.active()){char da[192];std::snprintf(da,sizeof(da),"{\"indexed_instanced\":false,\"vertex_count\":%u,\"instance_count\":%u,\"start_vertex\":%u,\"start_instance\":%u}",vertices,instances,start,start_instance);se64_frame_capture::capture(frame_capture,context,da);}}
   return finish_fast(c,0,ret_ptr);
  }
  if(kind==1&&(slot==39||slot==40)){
   uint64_t guest=se_winarg(c,1);uint32_t offset=(uint32_t)se_winarg(c,2);if(c->error)return c->error;
   if(!guest||offset%4)return stop(c);int index=object(c,guest);if(c->error)return c->error;if(index<0||objects[index].role!=18)return stop(c);
   D3D11_BUFFER_DESC d{};auto*buffer=static_cast<ID3D11Buffer*>(objects[index].native);buffer->GetDesc(&d);const uint32_t bytes=slot==39?20:16;
   if(d.Usage!=D3D11_USAGE_DEFAULT||!(d.MiscFlags&D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS)||offset>d.ByteWidth||d.ByteWidth-offset<bytes)return stop(c);
   if(__builtin_expect(shadowopt.should_skip_draw(),0))return finish_fast(c,0,ret_ptr);
   auto*context=static_cast<ID3D11DeviceContext*>(o.native);tileopt.before_draw(context,false);if(__builtin_expect(gputime.recording(),0))gputime.on_draw(context,0,1);if(slot==39)context->DrawIndexedInstancedIndirect(buffer,offset);else context->DrawInstancedIndirect(buffer,offset);++draws;return finish_fast(c,0,ret_ptr);
  }
  if(kind==1&&slot==42){
   uint64_t guest=se_winarg(c,1);if(c->error)return c->error;
   if(!guest)return stop(c);int index=object(c,guest);if(c->error)return c->error;if(index<0||objects[index].role!=18)return stop(c);
   D3D11_BUFFER_DESC d{};static_cast<ID3D11Buffer*>(objects[index].native)->GetDesc(&d);uint32_t offset=(uint32_t)se_winarg(c,2);if(offset>d.ByteWidth-std::min<uint32_t>(d.ByteWidth,4))return stop(c);
   if(offset%4||offset>d.ByteWidth||d.ByteWidth-offset<12)return stop(c);
   if(__builtin_expect(gputime.recording(),0))gputime.on_dispatch(static_cast<ID3D11DeviceContext*>(o.native));
   static_cast<ID3D11DeviceContext*>(o.native)->DispatchIndirect(static_cast<ID3D11Buffer*>(objects[index].native),offset);return finish(c,0);
  }
  if(kind==1&&slot==49){
   int destination=object(c,se_winarg(c,1)),source=object(c,se_winarg(c,2));uint32_t offset=(uint32_t)se_winarg(c,3);if(c->error)return c->error;
   if(destination<0||source<0||objects[destination].role!=18||objects[source].role!=12||offset%4)return stop(c);
   D3D11_BUFFER_DESC dd{},sd{};auto*dst=static_cast<ID3D11Buffer*>(objects[destination].native);auto*src=static_cast<ID3D11UnorderedAccessView*>(objects[source].native);dst->GetDesc(&dd);D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};src->GetDesc(&ud);
   if(dd.Usage!=D3D11_USAGE_DEFAULT||dd.CPUAccessFlags||dd.MiscFlags&~D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS||offset>dd.ByteWidth||dd.ByteWidth-offset<4||ud.ViewDimension!=D3D11_UAV_DIMENSION_BUFFER||!(ud.Buffer.Flags&(D3D11_BUFFER_UAV_FLAG_APPEND|D3D11_BUFFER_UAV_FLAG_COUNTER)))return stop(c);
   static_cast<ID3D11DeviceContext*>(o.native)->CopyStructureCount(dst,offset,src);return finish(c,0);
  }
  if(kind==1&&(slot==55||slot==56)){
   uint64_t guest=se_winarg(c,1);if(c->error)return c->error;if(!guest)return stop(c);int index=object(c,guest);if(c->error)return c->error;if(index<0)return stop(c);
   ID3D11Resource*resource=nullptr;UINT mips=0;switch(objects[index].role){case 9:{auto*t=static_cast<ID3D11Texture2D*>(objects[index].native);D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);resource=t;mips=d.MipLevels;break;}case 24:{auto*t=static_cast<ID3D11Texture3D*>(objects[index].native);D3D11_TEXTURE3D_DESC d{};t->GetDesc(&d);resource=t;mips=d.MipLevels;break;}case 25:{auto*t=static_cast<ID3D11Texture1D*>(objects[index].native);D3D11_TEXTURE1D_DESC d{};t->GetDesc(&d);resource=t;mips=d.MipLevels;break;}default:return stop(c);}
   auto*context=static_cast<ID3D11DeviceContext*>(o.native);if(slot==55){uint32_t bits=(uint32_t)se_winfloatbits(c,1,4);float value;std::memcpy(&value,&bits,4);if(c->error)return c->error;if(!(value>=0.0f)||value>(float)mips)return stop(c);context->SetResourceMinLOD(resource,value);objects[index].min_lod=value;return finish(c,0);}
   uint32_t bits;std::memcpy(&bits,&objects[index].min_lod,4);se_winfloatreturn(c,bits,4);if(c->error)return c->error;return finish(c,0);
  }
lean_ia17:
  if(kind==1&&(slot==17||slot==43)){
   uint64_t guest=se_winarg(c,1);if(c->error)return c->error;
   if(__builtin_expect(fastdisp,0)){
    const bool hit=slot==17?fastdisp_state->il_match(guest,objects):fastdisp_state->rs_match(guest,objects);
    if(hit)return finish_fast(c,0,ret_ptr);
   }
   void*native=nullptr;int memo_index=-1;
   if(guest){int index=object(c,guest);if(c->error)return c->error;if(index<0||objects[index].role!=(slot==17?26u:17u))return stop(c);native=objects[index].native;memo_index=index;}
   auto*context=static_cast<ID3D11DeviceContext*>(o.native);
   if(slot==17)context->IASetInputLayout(static_cast<ID3D11InputLayout*>(native));else context->RSSetState(static_cast<ID3D11RasterizerState*>(native));
   if(__builtin_expect(fastdisp,0)){if(slot==17)fastdisp_state->il_store(guest,memo_index,native);else fastdisp_state->rs_store(guest,memo_index,native);}
   return finish_fast(c,0,ret_ptr);
  }
lean_ia24:
  if(kind==1&&slot==24){
   uint32_t topology=(uint32_t)se_winarg(c,1);if(c->error)return c->error;
   if(!topology||topology>D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP_ADJ)return stop(c);/* basic list/strip topologies only */
   if(__builtin_expect(fastdisp,0)&&fastdisp_state->topo_match(topology))return finish_fast(c,0,ret_ptr);
   static_cast<ID3D11DeviceContext*>(o.native)->IASetPrimitiveTopology((D3D11_PRIMITIVE_TOPOLOGY)topology);
   if(__builtin_expect(fastdisp,0))fastdisp_state->topo_store(topology);
   return finish_fast(c,0,ret_ptr);
  }
lean_ia18:
  if(kind==1&&slot==18){
   uint32_t start=(uint32_t)se_winarg(c,1),count=(uint32_t)se_winarg(c,2);uint64_t array=se_winarg(c,3),strides=se_winarg(c,4),offsets=se_winarg(c,5);if(c->error)return c->error;
   if(start>=D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT||count>D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT-start||(count&&(!array||!strides||!offsets)))return stop(c);
   if(!count){
    if(__builtin_expect(fastdisp,0)){++fastdisp_state->hits;++fastdisp_state->ia_hits;return finish_fast(c,0,ret_ptr);}
    static_cast<ID3D11DeviceContext*>(o.native)->IASetVertexBuffers(start,0,nullptr,nullptr,nullptr);
    return finish_fast(c,0,ret_ptr);
   }
   ID3D11Buffer*natives[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT];UINT s[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT],f[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT];
   int memo_index[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT];
   uint64_t guests[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT];
   const uint8_t*e=se_ptr(c,array,(size_t)count*8,0);if(!e)return c->error;const uint8_t*se=se_ptr(c,strides,(size_t)count*4,0);if(!se)return c->error;const uint8_t*of=se_ptr(c,offsets,(size_t)count*4,0);if(!of)return c->error;
   std::memcpy(guests,e,(size_t)count*8);std::memcpy(s,se,(size_t)count*4);std::memcpy(f,of,(size_t)count*4);
   if(__builtin_expect(fastdisp,0)&&fastdisp_state->vb_match(start,count,guests,s,f,objects))return finish_fast(c,0,ret_ptr);
   for(uint32_t i=0;i<count;++i){const uint64_t g=guests[i];if(!g){natives[i]=nullptr;if(__builtin_expect(fastdisp,0))memo_index[i]=-1;continue;}int index=object(c,g);if(c->error)return c->error;if(index<0||!((index>=4&&index<8)||objects[index].role==18))return stop(c);if(__builtin_expect(fastdisp,0))memo_index[i]=index;natives[i]=static_cast<ID3D11Buffer*>(objects[index].native);}
   static_cast<ID3D11DeviceContext*>(o.native)->IASetVertexBuffers(start,count,natives,s,f);
   if(__builtin_expect(fastdisp,0))fastdisp_state->vb_store(start,count,guests,s,f,memo_index,natives);
   return finish_fast(c,0,ret_ptr);
  }
lean_ia19:
  if(kind==1&&slot==19){
   uint64_t guest=se_winarg(c,1);uint32_t format=(uint32_t)se_winarg(c,2),offset=(uint32_t)se_winarg(c,3);if(c->error)return c->error;
   if(__builtin_expect(fastdisp,0)&&fastdisp_state->ib_match(guest,format,offset,objects))return finish_fast(c,0,ret_ptr);
   ID3D11Buffer*native=nullptr;int memo_index=-1;
   if(guest){int index=object(c,guest);if(c->error)return c->error;if(index<0||!((index>=4&&index<8)||objects[index].role==18))return stop(c);native=static_cast<ID3D11Buffer*>(objects[index].native);memo_index=index;
    if(format!=DXGI_FORMAT_R16_UINT&&format!=DXGI_FORMAT_R32_UINT)return stop(c);}
   static_cast<ID3D11DeviceContext*>(o.native)->IASetIndexBuffer(native,(DXGI_FORMAT)format,offset);
   if(__builtin_expect(fastdisp,0))fastdisp_state->ib_store(guest,format,offset,memo_index,native);
   return finish_fast(c,0,ret_ptr);
  }
lean_om44:
  if(kind==1&&(slot==44||slot==45)){
   uint32_t count=(uint32_t)se_winarg(c,1);uint64_t array=se_winarg(c,2);if(c->error)return c->error;
   const size_t size=slot==44?sizeof(D3D11_VIEWPORT):sizeof(D3D11_RECT);static_assert(sizeof(D3D11_VIEWPORT)==24&&sizeof(D3D11_RECT)==16,"Win64 viewport/rect");
   if(count>D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE||(count&&!array))return stop(c);
   uint8_t bytes[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE*24]{};if(count){const uint8_t*from=se_ptr(c,array,count*size,0);if(!from)return c->error;std::memcpy(bytes,from,count*size);}
   auto*context=static_cast<ID3D11DeviceContext*>(o.native);
   if(__builtin_expect(fastdisp,0)){
    const bool hit=slot==44?fastdisp_state->vp_match(count,bytes,vp16_mode):fastdisp_state->sc_match(count,bytes);
    if(hit){
     if(slot==44&&__builtin_expect(shadowopt.enabled(),0)){D3D11_VIEWPORT v[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];if(count)std::memcpy(v,bytes,count*size);shadowopt.on_set_viewports(count,count?v:nullptr);}
     return finish_fast(c,0,ret_ptr);
    }
   }
   if(slot==44){D3D11_VIEWPORT v[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];std::memcpy(v,bytes,count*size);
    for(uint32_t i=0;i<count;++i)if(!(v[i].Width>=0&&v[i].Height>=0&&v[i].MinDepth>=0&&v[i].MinDepth<=1&&v[i].MaxDepth>=0&&v[i].MaxDepth<=1))return stop(c);
    /* Explicit loss of the documented single-viewport profile: one viewport per draw. */
    if(single_viewport_profile&&count>1)return stop(c);
    vp16_apply(v,count); /* dsdiag 4 */
    context->RSSetViewports(count,count?v:nullptr);vp_narrow_known=!cpumain_off();vp_narrow=(count>0&&v[0].MaxDepth<=0.5f);
    if(__builtin_expect(shadowopt.enabled(),0))shadowopt.on_set_viewports(count,count?v:nullptr);
    if(__builtin_expect(fastdisp,0))fastdisp_state->vp_store(count,bytes,vp16_mode);}
   else{D3D11_RECT r[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];std::memcpy(r,bytes,count*size);context->RSSetScissorRects(count,count?r:nullptr);
    if(__builtin_expect(fastdisp,0))fastdisp_state->sc_store(count,bytes);}
   return finish_fast(c,0,ret_ptr);
  }
lean_om35:
  if(kind==1&&slot==35){
   uint64_t guest=se_winarg(c,1),factor=se_winarg(c,2);uint32_t mask=(uint32_t)se_winarg(c,3);if(c->error)return c->error;
   float f[4]={1,1,1,1};if(factor){const uint8_t*from=se_ptr(c,factor,16,0);if(!from)return c->error;std::memcpy(f,from,16);}
   if(__builtin_expect(fastdisp,0)&&fastdisp_state->blend_match(guest,f,mask,objects))return finish_fast(c,0,ret_ptr);
   ID3D11BlendState*native=nullptr;int memo_index=-1;
   if(guest){int index=object(c,guest);if(c->error)return c->error;if(index<0||objects[index].role!=15)return stop(c);native=static_cast<ID3D11BlendState*>(objects[index].native);memo_index=index;}
   static_cast<ID3D11DeviceContext*>(o.native)->OMSetBlendState(native,factor?f:nullptr,mask);
   if(__builtin_expect(fastdisp,0))fastdisp_state->blend_store(guest,f,mask,memo_index,native);
   return finish_fast(c,0,ret_ptr);
  }
lean_om36:
  if(kind==1&&slot==36){
   uint64_t guest=se_winarg(c,1);uint32_t reference=(uint32_t)se_winarg(c,2);if(c->error)return c->error;
   if(__builtin_expect(fastdisp&&!(tileopt.enabled()&&!tileopt.ds_valid),0)&&fastdisp_state->ds_match(guest,reference,dsdiag_mode,objects))return finish_fast(c,0,ret_ptr);
   ID3D11DepthStencilState*native=nullptr;int memo_index=-1;
   if(guest){int index=object(c,guest);if(c->error)return c->error;if(index<0||objects[index].role!=16)return stop(c);native=static_cast<ID3D11DepthStencilState*>(objects[index].native);memo_index=index;}
   ID3D11DepthStencilState*eff=dsdiag_map(static_cast<ID3D11DeviceContext*>(o.native),native);
   tileopt.on_om_set_ds_state(eff);
   static_cast<ID3D11DeviceContext*>(o.native)->OMSetDepthStencilState(eff,reference); /* dsdiag */
   if(__builtin_expect(fastdisp,0))fastdisp_state->ds_store(guest,reference,dsdiag_mode,memo_index,native);
   return finish_fast(c,0,ret_ptr);
  }
  if(kind==1&&slot==110){auto*context=static_cast<ID3D11DeviceContext*>(o.native);if(so_targets_bound)context->Flush();context->ClearState();tileopt.on_clear_state();shadowopt.on_clear_state();gputime.on_clear_state();so_targets_bound=false;vp_narrow_known=!cpumain_off();vp_narrow=false;zfill_lrz_reset();if(fastdisp_state)fastdisp_state->on_clear_state();return finish(c,0);}
lean_draw12:
  if(kind==1&&(slot==12||slot==13)){
   // Draw(count,start) / DrawIndexed(count,start index,INT base vertex): native submission;
   // output correctness is established separately by Present/readback evidence.
   uint32_t count=(uint32_t)se_winarg(c,1),start=(uint32_t)se_winarg(c,2);int32_t base=slot==12?(int32_t)(uint32_t)se_winarg(c,3):0;if(c->error)return c->error;
   if(count>UINT32_C(0x1000000))return stop(c);
   if(__builtin_expect(shadowopt.should_skip_draw(),0))return finish_fast(c,0,ret_ptr);
   auto*context=static_cast<ID3D11DeviceContext*>(o.native);++draws;
   Ge1pSaved ge1p_saved=ge1p_pre(context); /* dsdiag 3 / handfix / zfill / dseqd0 */
   if(!ge1p_saved.skip){
    tileopt.before_draw(context,ge1p_saved.ds!=nullptr||ge1p_saved.d0_want);
    dseqd0_enter(context,ge1p_saved);
    if(__builtin_expect(gputime.recording(),0))gputime.on_draw(context,count,1);
    const bool nullps=nullps_pre(context); /* dsdiag 2 */
    zfill_lrz_kill_draw(context,ge1p_saved,[&]{if(slot==13)context->Draw(count,start);else context->DrawIndexed(count,start,base);});
    lrz_flip_draw(context,[&]{if(slot==13)context->Draw(count,start);else context->DrawIndexed(count,start,base);}); /* dsdiag 6 */
    FsxSaved fsx_saved=fsx_pre(context,count); /* dsdiag 7 */
    if(slot==13)context->Draw(count,start);else context->DrawIndexed(count,start,base);
    fsx_post(context,fsx_saved);
    if(nullps)context->PSSetShader(nullptr,nullptr,0);
   }
   ge1p_post(context,ge1p_saved);
   if(frame_capture.active()){char da[128];std::snprintf(da,sizeof(da),slot==13?"{\"indexed\":false,\"count\":%u,\"start\":%u}":"{\"indexed\":true,\"count\":%u,\"start_index\":%u,\"base_vertex\":%d}",count,start,base);se64_frame_capture::capture(frame_capture,context,da);}return finish_fast(c,0,ret_ptr);
  }
  if(kind==1&&slot==46){
   int dst=object(c,se_winarg(c,1));uint32_t dst_sub=(uint32_t)se_winarg(c,2),x=(uint32_t)se_winarg(c,3),y=(uint32_t)se_winarg(c,4),z=(uint32_t)se_winarg(c,5);int src=object(c,se_winarg(c,6));uint32_t src_sub=(uint32_t)se_winarg(c,7);uint64_t box_guest=se_winarg(c,8);if(c->error)return c->error;
   if(dst<0||src<0||(dst==src&&dst_sub==src_sub)||window_of((unsigned)dst)>=0||window_of((unsigned)src)>=0)return stop(c);
   /* Preflight typed resources before any native command. Same-resource copies
    * are admitted only between distinct subresources, as D3D11 specifies. */
   auto resource_role=[](unsigned role){return (role>=4&&role<=7)||role==18||role==9||role==24||role==25;};
   if(!resource_role(objects[dst].role)||!resource_role(objects[src].role))return stop(c);
   D3D11_BOX copied_box{},*copied_use=nullptr;
   if(box_guest){const uint8_t*p=se_ptr(c,box_guest,sizeof(copied_box),0);if(!p)return c->error;std::memcpy(&copied_box,p,sizeof(copied_box));copied_use=&copied_box;}
   auto*dr=static_cast<ID3D11Resource*>(objects[dst].native);auto*sr=static_cast<ID3D11Resource*>(objects[src].native);
   D3D11_RESOURCE_DIMENSION dd{},sd{};dr->GetType(&dd);sr->GetType(&sd);if(dd!=sd)return stop(c);
   if(dd!=D3D11_RESOURCE_DIMENSION_TEXTURE2D){
    uint64_t dw=0,dh=1,dz=1,sw=0,sh=1,sz=1;
    if(dd==D3D11_RESOURCE_DIMENSION_BUFFER){
     D3D11_BUFFER_DESC a{},b{};static_cast<ID3D11Buffer*>(dr)->GetDesc(&a);static_cast<ID3D11Buffer*>(sr)->GetDesc(&b);
     if(dst_sub||src_sub||a.Usage==D3D11_USAGE_IMMUTABLE)return stop(c);dw=a.ByteWidth;sw=b.ByteWidth;
    }else if(dd==D3D11_RESOURCE_DIMENSION_TEXTURE1D){
     D3D11_TEXTURE1D_DESC a{},b{};static_cast<ID3D11Texture1D*>(dr)->GetDesc(&a);static_cast<ID3D11Texture1D*>(sr)->GetDesc(&b);
     if(!a.MipLevels||!b.MipLevels||a.MipLevels>15||b.MipLevels>15||dst_sub>=(uint64_t)a.MipLevels*a.ArraySize||src_sub>=(uint64_t)b.MipLevels*b.ArraySize||a.Format!=b.Format||!plain_texel_bytes(a.Format)||a.Usage==D3D11_USAGE_IMMUTABLE)return stop(c);
     dw=std::max(1u,a.Width>>(dst_sub%a.MipLevels));sw=std::max(1u,b.Width>>(src_sub%b.MipLevels));
    }else if(dd==D3D11_RESOURCE_DIMENSION_TEXTURE3D){
     D3D11_TEXTURE3D_DESC a{},b{};static_cast<ID3D11Texture3D*>(dr)->GetDesc(&a);static_cast<ID3D11Texture3D*>(sr)->GetDesc(&b);
     if(!a.MipLevels||!b.MipLevels||a.MipLevels>12||b.MipLevels>12||dst_sub>=a.MipLevels||src_sub>=b.MipLevels||a.Format!=b.Format||!plain_texel_bytes(a.Format)||a.Usage==D3D11_USAGE_IMMUTABLE)return stop(c);
     dw=std::max(1u,a.Width>>dst_sub);dh=std::max(1u,a.Height>>dst_sub);dz=std::max(1u,a.Depth>>dst_sub);
     sw=std::max(1u,b.Width>>src_sub);sh=std::max(1u,b.Height>>src_sub);sz=std::max(1u,b.Depth>>src_sub);
    }else return stop(c);
    if(copied_use&&(copied_box.left>=copied_box.right||copied_box.top>=copied_box.bottom||copied_box.front>=copied_box.back))return finish(c,0);
    const uint64_t rw=copied_use?copied_box.right-copied_box.left:sw,rh=copied_use?copied_box.bottom-copied_box.top:sh,rz=copied_use?copied_box.back-copied_box.front:sz;
    if(copied_use&&(copied_box.right>sw||copied_box.bottom>sh||copied_box.back>sz))return stop(c);
    if((uint64_t)x+rw>dw||(uint64_t)y+rh>dh||(uint64_t)z+rz>dz)return stop(c);
    tileopt.before_transfer(static_cast<ID3D11DeviceContext*>(o.native),dr,sr);
    static_cast<ID3D11DeviceContext*>(o.native)->CopySubresourceRegion(dr,dst_sub,x,y,z,sr,src_sub,copied_use);return finish(c,0);
   }
   D3D11_TEXTURE2D_DESC a{},b{};auto*d=static_cast<ID3D11Texture2D*>(objects[dst].native);auto*s=static_cast<ID3D11Texture2D*>(objects[src].native);d->GetDesc(&a);s->GetDesc(&b);
   /* Any one admitted copyable format (plain or block-compressed) with identical
    * formats on both sides; the original shadow/atlas copies stay inside it. */
   const unsigned copy_block=bc_block_bytes(a.Format),copy_texel=copy_texel_bytes(a.Format);
   if(!copy_block&&!copy_texel)return stop(c);
   /* Depth-stencil subresource copies forward to the native context: the
    * D16/D24S8/D32 profiles are GPU-contract verified byte-preserving on
    * llvmpipe (check_clear_dsv_guest.c), same as full-resource CopyResource. */
   if(b.Format!=a.Format||a.SampleDesc.Count!=1||b.SampleDesc.Count!=1||dst_sub>=a.MipLevels*a.ArraySize||src_sub>=b.MipLevels*b.ArraySize||a.Usage==D3D11_USAGE_IMMUTABLE)return stop(c);
   uint64_t sw=std::max(1u,b.Width>>(src_sub%b.MipLevels)),sh=std::max(1u,b.Height>>(src_sub%b.MipLevels)),dw=std::max(1u,a.Width>>(dst_sub%a.MipLevels)),dh=std::max(1u,a.Height>>(dst_sub%a.MipLevels));D3D11_BOX box=copied_box,*use=copied_use;uint64_t rw=sw,rh=sh;const unsigned edge=copy_block?4u:1u;
   if(use){if(box.left>=box.right||box.top>=box.bottom||box.front>=box.back)return finish(c,0);if(box.front||box.back!=1||box.right>sw||box.bottom>sh)return stop(c);rw=box.right-box.left;rh=box.bottom-box.top;use=&box;}
   /* A partial BC box must stay block aligned in both dimensions. */
   if(copy_block&&use&&((box.left|box.top|rw|rh)&(edge-1)))return stop(c);
   if((uint64_t)x+rw>dw||(uint64_t)y+rh>dh||z||(copy_block&&((x|y)&(edge-1))))return stop(c);
   tileopt.before_transfer(static_cast<ID3D11DeviceContext*>(o.native),d,s);
   static_cast<ID3D11DeviceContext*>(o.native)->CopySubresourceRegion(d,dst_sub,x,y,z,s,src_sub,use);zfill_lrz_reset();return finish(c,0);
  }
  if(kind==1&&slot==54){
   int view=object(c,se_winarg(c,1));if(c->error)return c->error;if(view<0||objects[view].role!=11||parent_role(objects[view])!=9)return stop(c);
   auto*texture=static_cast<ID3D11Texture2D*>(objects[view].parent);D3D11_TEXTURE2D_DESC d{};texture->GetDesc(&d);UINT support=0;HRESULT supported=static_cast<ID3D11Device*>(objects[0].native)->CheckFormatSupport(d.Format,&support);
   const UINT mip_flags=D3D11_FORMAT_SUPPORT_MIP_AUTOGEN|D3D11_FORMAT_SUPPORT_RENDER_TARGET|D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
   if(d.MipLevels<2||d.SampleDesc.Count!=1||d.Usage!=D3D11_USAGE_DEFAULT||!(d.BindFlags&D3D11_BIND_RENDER_TARGET)||!(d.BindFlags&D3D11_BIND_SHADER_RESOURCE)||!(d.MiscFlags&D3D11_RESOURCE_MISC_GENERATE_MIPS)||(d.MiscFlags&~(D3D11_RESOURCE_MISC_GENERATE_MIPS|D3D11_RESOURCE_MISC_TEXTURECUBE))||FAILED(supported)||(support&mip_flags)!=mip_flags)return stop(c);
   static_cast<ID3D11DeviceContext*>(o.native)->GenerateMips(static_cast<ID3D11ShaderResourceView*>(objects[view].native));return finish(c,0);
  }
  if(kind==1&&slot==57){
   int dst=object(c,se_winarg(c,1));uint32_t ds=(uint32_t)se_winarg(c,2);int src=object(c,se_winarg(c,3));uint32_t ss=(uint32_t)se_winarg(c,4),format=(uint32_t)se_winarg(c,5);if(c->error)return c->error;
   if(dst<0||src<0||dst==src||objects[dst].role!=9||objects[src].role!=9||window_of((unsigned)dst)>=0||window_of((unsigned)src)>=0)return stop(c);
   D3D11_TEXTURE2D_DESC a{},b{};auto*d=static_cast<ID3D11Texture2D*>(objects[dst].native);auto*s=static_cast<ID3D11Texture2D*>(objects[src].native);d->GetDesc(&a);s->GetDesc(&b);
   UINT support=0;HRESULT supported=static_cast<ID3D11Device*>(objects[0].native)->CheckFormatSupport((DXGI_FORMAT)format,&support);
   if(!a.MipLevels||!b.MipLevels||ds>=(uint64_t)a.MipLevels*a.ArraySize||ss>=(uint64_t)b.MipLevels*b.ArraySize||
      !resolve_color_format(a.Format,(DXGI_FORMAT)format)||!resolve_color_format(b.Format,(DXGI_FORMAT)format)||
      a.SampleDesc.Count!=1||b.SampleDesc.Count<2||a.Usage!=D3D11_USAGE_DEFAULT||b.Usage!=D3D11_USAGE_DEFAULT||
      ((a.BindFlags|b.BindFlags)&D3D11_BIND_DEPTH_STENCIL)||FAILED(supported)||!(support&D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE))return stop(c);
   unsigned dm=ds%a.MipLevels,sm=ss%b.MipLevels;
   if(dm>=32||sm>=32||std::max(1u,a.Width>>dm)!=std::max(1u,b.Width>>sm)||std::max(1u,a.Height>>dm)!=std::max(1u,b.Height>>sm))return stop(c);
   tileopt.before_transfer(static_cast<ID3D11DeviceContext*>(o.native),d,s);
   static_cast<ID3D11DeviceContext*>(o.native)->ResolveSubresource(d,ds,s,ss,(DXGI_FORMAT)format);return finish(c,0);
  }
  if(kind==1&&slot==30){
   uint64_t predicate=se_winarg(c,1);uint32_t value=(uint32_t)se_winarg(c,2);if(c->error)return c->error;ID3D11Predicate*native=nullptr;
   if(predicate){int q=object(c,predicate);if(c->error)return c->error;if(q<0||objects[q].role!=19)return stop(c);ID3D11Predicate*checked=nullptr;HRESULT qi=objects[q].native->QueryInterface(__uuidof(ID3D11Predicate),reinterpret_cast<void**>(&checked));if(FAILED(qi)||!checked){if(checked)checked->Release();return stop(c);}checked->Release();native=static_cast<ID3D11Predicate*>(objects[q].native);}
   static_cast<ID3D11DeviceContext*>(o.native)->SetPredication(native,value?TRUE:FALSE);return finish(c,0);
  }
  if(kind==1&&(slot==27||slot==28||slot==29)){
   int q=object(c,se_winarg(c,1));if(c->error)return c->error;if(q<0||objects[q].role!=19)return stop(c);auto*context=static_cast<ID3D11DeviceContext*>(o.native);auto*query=static_cast<ID3D11Asynchronous*>(objects[q].native);
   if(slot==27){D3D11_QUERY_DESC d{};static_cast<ID3D11Query*>(objects[q].native)->GetDesc(&d);if(d.Query==D3D11_QUERY_EVENT||d.Query==D3D11_QUERY_TIMESTAMP)return stop(c);context->Begin(query);return finish(c,0);}
   if(slot==28){context->End(query);return finish(c,0);}
   uint64_t output=se_winarg(c,2);uint32_t bytes=(uint32_t)se_winarg(c,3),flags=(uint32_t)se_winarg(c,4);if(c->error)return c->error;if(flags&~D3D11_ASYNC_GETDATA_DONOTFLUSH)return stop(c);
   UINT expected=static_cast<ID3D11Query*>(objects[q].native)->GetDataSize();if((output&&bytes!=expected)||(!output&&bytes))return stop(c);uint8_t temp[256]{};if(bytes>sizeof(temp))return stop(c);if(output&&!se_ptr(c,output,bytes,1))return c->error;
   /* D3D11: GetData without D3D11_ASYNC_GETDATA_DONOTFLUSH flushes the immediate
    * context while the data is not yet available, so the work containing the query
    * is actually submitted. The native backend only flushes implicitly and throttles
    * those flushes; on Adreno 730 the submission never happens and an EVENT query
    * stays S_FALSE forever. Flush here and ask again; the guest still sees plain
    * S_FALSE until the query completes and only S_OK writes guest data. */
   HRESULT hr=context->GetData(query,bytes?temp:nullptr,bytes,flags);
   if(hr==S_FALSE&&!(flags&D3D11_ASYNC_GETDATA_DONOTFLUSH)){context->Flush();hr=context->GetData(query,bytes?temp:nullptr,bytes,flags);}
   if(hr==S_OK&&bytes)for(uint32_t i=0;i<bytes;++i)se_store(c,output+i,temp[i],1);return finish(c,(uint32_t)hr);
  }
lean_om33:
  if(kind==1&&slot==33){
   // Observed OMSetRenderTargets(count, RTV array, DSV): entries may be NULL; count is a UINT.
   uint32_t count=(uint32_t)se_winarg(c,1);uint64_t array=se_winarg(c,2),depth_guest=se_winarg(c,3);if(c->error)return c->error;
   if(count>D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT||(count&&!array))return stop(c);
   ID3D11RenderTargetView*views[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
   IUnknown*rtv_res[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
   int memo_index[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT+1];
   uint64_t guests[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
   if(count){const uint8_t*entries=se_ptr(c,array,(size_t)count*8,0);if(!entries)return c->error;std::memcpy(guests,entries,(size_t)count*8);}
   if(__builtin_expect(fastdisp&&!tileopt.enabled()&&!shadowopt.enabled()&&!gputime.recording(),0)){
    if(fastdisp_state->om_match(count,guests,depth_guest,objects))return finish_fast(c,0,ret_ptr);
   }
   for(uint32_t i=0;i<count;++i){const uint64_t g=guests[i];if(!g){views[i]=nullptr;if(__builtin_expect(fastdisp,0))memo_index[i]=-1;continue;}int index=object(c,g);if(c->error)return c->error;if(index<0||objects[index].role!=10)return stop(c);if(__builtin_expect(fastdisp,0)){memo_index[i]=index;rtv_res[i]=fastdisp_view_res(index);}views[i]=static_cast<ID3D11RenderTargetView*>(objects[index].native);}
   ID3D11DepthStencilView*depth=nullptr;IUnknown*dsv_res=nullptr;int dsv_idx=-1;
   if(depth_guest){int index=object(c,depth_guest);if(c->error)return c->error;if(index<0||objects[index].role!=13)return stop(c);depth=static_cast<ID3D11DepthStencilView*>(objects[index].native);if(__builtin_expect(fastdisp,0)){dsv_idx=index;dsv_res=fastdisp_view_res(index);}}
   auto*context=static_cast<ID3D11DeviceContext*>(o.native);
   dseqd0_track_dsv(depth);
   shadowopt.on_om_set_render_targets(count,count?views:nullptr,depth);
   bool tileopt_srv_ub=false;
   if(__builtin_expect(tileopt.on_om_set_render_targets(context,count,count?views:nullptr,depth,&tileopt_srv_ub),0)){
    if(tileopt.is_deferred())zfill_lrz_reset();
    if(__builtin_expect(gputime.recording()&&!gputime.bound_valid,0))gputime.on_om(context,tileopt.hw_rt_count,tileopt.hw_rt_count?tileopt.hw_rtvs:nullptr,tileopt.hw_dsv);
    if(__builtin_expect(fastdisp,0)){
     fastdisp_state->on_om_set_render_targets(count,guests,memo_index,views,rtv_res,depth_guest,dsv_idx,depth,dsv_res,tileopt_srv_ub||tileopt.is_deferred());
    }
    return finish_fast(c,0,ret_ptr);
   }
   context->OMSetRenderTargets(count,count?views:nullptr,depth);
   zfill_lrz_reset();
   if(__builtin_expect(gputime.recording(),0))gputime.on_om(context,count,count?views:nullptr,depth);
   if(__builtin_expect(fastdisp,0)){
    fastdisp_state->on_om_set_render_targets(count,guests,memo_index,views,rtv_res,depth_guest,dsv_idx,depth,dsv_res,true);
   }
   return finish_fast(c,0,ret_ptr);
  }
  if(kind==1&&slot==34){
   uint32_t nr=(uint32_t)se_winarg(c,1);uint64_t ra=se_winarg(c,2),dg=se_winarg(c,3);uint32_t us=(uint32_t)se_winarg(c,4),nu=(uint32_t)se_winarg(c,5);uint64_t ua=se_winarg(c,6),ca=se_winarg(c,7);if(c->error)return c->error;
   if(nr>D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT||nu>D3D11_PS_CS_UAV_REGISTER_COUNT||us>D3D11_PS_CS_UAV_REGISTER_COUNT-nu||(nu&&us<nr)||nr+nu>D3D11_PS_CS_UAV_REGISTER_COUNT||(nr&&!ra)||(nu&&!ua))return stop(c);
   ID3D11RenderTargetView*rt[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};IUnknown*rt_res[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};ID3D11UnorderedAccessView*uv[D3D11_PS_CS_UAV_REGISTER_COUNT]{};UINT counts[D3D11_PS_CS_UAV_REGISTER_COUNT];for(auto&v:counts)v=UINT32_MAX;
   if(nr){const uint8_t*p=se_ptr(c,ra,(size_t)nr*8,0);if(!p)return c->error;uint64_t gs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];std::memcpy(gs,p,(size_t)nr*8);for(uint32_t i=0;i<nr;++i)if(gs[i]){int x=object(c,gs[i]);if(c->error)return c->error;if(x<0||objects[x].role!=10)return stop(c);rt[i]=static_cast<ID3D11RenderTargetView*>(objects[x].native);if(fastdisp_state)rt_res[i]=fastdisp_view_res(x);}}
   ID3D11DepthStencilView*ds=nullptr;IUnknown*ds_res=nullptr;if(dg){int x=object(c,dg);if(c->error)return c->error;if(x<0||objects[x].role!=13)return stop(c);ds=static_cast<ID3D11DepthStencilView*>(objects[x].native);if(fastdisp_state)ds_res=fastdisp_view_res(x);}
   if(nu){const uint8_t*p=se_ptr(c,ua,(size_t)nu*8,0);if(!p)return c->error;uint64_t gs[D3D11_PS_CS_UAV_REGISTER_COUNT];std::memcpy(gs,p,(size_t)nu*8);if(ca){const uint8_t*q=se_ptr(c,ca,(size_t)nu*4,0);if(!q)return c->error;std::memcpy(counts,q,(size_t)nu*4);}for(uint32_t i=0;i<nu;++i)if(gs[i]){int x=object(c,gs[i]);if(c->error)return c->error;if(x<0||objects[x].role!=12)return stop(c);uv[i]=static_cast<ID3D11UnorderedAccessView*>(objects[x].native);}}
   dseqd0_track_dsv(ds);
   tileopt.on_om_uav();
   shadowopt.on_om_uav();
   static_cast<ID3D11DeviceContext*>(o.native)->OMSetRenderTargetsAndUnorderedAccessViews(nr,nr?rt:nullptr,ds,us,nu,nu?uv:nullptr,nu&&ca?counts:nullptr);
   zfill_lrz_reset();
   if(__builtin_expect(gputime.recording(),0))gputime.on_om(static_cast<ID3D11DeviceContext*>(o.native),nr,nr?rt:nullptr,ds);
   if(fastdisp_state)fastdisp_state->on_om_set_rt_uavs(nr,nr?rt_res:nullptr,ds_res,nu);
   return finish(c,0);
  }
  if(kind==1&&slot==48){
   // UpdateSubresource(resource, subresource, box or NULL, src, row pitch, depth pitch):
   // the guest bytes the runtime reads are copied into an owned host span first.
   int resource=object(c,se_winarg(c,1));uint32_t sub=(uint32_t)se_winarg(c,2);uint64_t box_guest=se_winarg(c,3),src=se_winarg(c,4);
   uint32_t row_pitch=(uint32_t)se_winarg(c,5),depth_pitch=(uint32_t)se_winarg(c,6);if(c->error)return c->error;
   if(resource<0||!src)return stop(c);
   /* Only actual resources may cross here: never cast a non-resource native
    * object (device/context/view) to ID3D11Resource*. */
   if(!((resource>=4&&resource<8)||objects[resource].role==18||objects[resource].role==9||objects[resource].role==24||objects[resource].role==25))return stop(c);
   D3D11_BOX box{};const D3D11_BOX*use_box=nullptr;if(box_guest){const uint8_t*b=se_ptr(c,box_guest,sizeof(box),0);if(!b)return c->error;std::memcpy(&box,b,sizeof(box));use_box=&box;
    if(box.left>=box.right||box.top>=box.bottom||box.front>=box.back)return finish(c,0);} /* empty box: no-op as documented */
   auto*native_resource=static_cast<ID3D11Resource*>(objects[resource].native);D3D11_RESOURCE_DIMENSION dimension=D3D11_RESOURCE_DIMENSION_UNKNOWN;native_resource->GetType(&dimension);
   uint64_t row_bytes=0,rows=1,slices=1;
   if(dimension==D3D11_RESOURCE_DIMENSION_BUFFER){
    D3D11_BUFFER_DESC d{};static_cast<ID3D11Buffer*>(native_resource)->GetDesc(&d);if(sub||d.Usage==D3D11_USAGE_DYNAMIC||d.Usage==D3D11_USAGE_IMMUTABLE)return stop(c);
    if(use_box&&(box.right>d.ByteWidth||box.top||box.bottom!=1||box.front||box.back!=1))return stop(c);row_bytes=use_box?box.right-box.left:d.ByteWidth;
   }else if(dimension==D3D11_RESOURCE_DIMENSION_TEXTURE2D){
    D3D11_TEXTURE2D_DESC d{};static_cast<ID3D11Texture2D*>(native_resource)->GetDesc(&d);if(d.Usage==D3D11_USAGE_DYNAMIC||d.Usage==D3D11_USAGE_IMMUTABLE||d.SampleDesc.Count!=1||!d.MipLevels||sub>=d.MipLevels*d.ArraySize)return stop(c);
    unsigned mip=sub%d.MipLevels;uint64_t width=std::max(1u,d.Width>>mip),height=std::max(1u,d.Height>>mip);
    unsigned block=bc_block_bytes(d.Format),bpp=0;
    bpp=plain_texel_bytes(d.Format);
    if(!block&&!bpp)return stop(c);
    uint64_t w=use_box?box.right-box.left:width,h=use_box?box.bottom-box.top:height;
    if(use_box&&(box.right>width||box.bottom>height||box.front||box.back!=1))return stop(c);
    if(block){if(use_box&&((box.left|box.top)&3))return stop(c);row_bytes=((w+3)/4)*block;rows=(h+3)/4;}else{row_bytes=w*bpp;rows=h;}
    if(rows>1&&row_pitch<row_bytes)return stop(c);
   }else if(dimension==D3D11_RESOURCE_DIMENSION_TEXTURE1D){
    D3D11_TEXTURE1D_DESC d{};static_cast<ID3D11Texture1D*>(native_resource)->GetDesc(&d);
    if(d.Usage!=D3D11_USAGE_DEFAULT||!d.MipLevels||d.MipLevels>15||sub>=(uint64_t)d.MipLevels*d.ArraySize||window_of((unsigned)resource)>=0)return stop(c);
    const unsigned bpp=plain_texel_bytes(d.Format);if(!bpp)return stop(c);
    uint64_t width=std::max(1u,d.Width>>(sub%d.MipLevels));
    if(use_box&&(box.right>width||box.top||box.bottom!=1||box.front||box.back!=1))return stop(c);
    row_bytes=(use_box?box.right-box.left:width)*bpp;
   }else if(dimension==D3D11_RESOURCE_DIMENSION_TEXTURE3D){
    D3D11_TEXTURE3D_DESC d{};static_cast<ID3D11Texture3D*>(native_resource)->GetDesc(&d);
    if(d.Usage!=D3D11_USAGE_DEFAULT||!d.MipLevels||d.MipLevels>12||sub>=d.MipLevels||window_of((unsigned)resource)>=0)return stop(c);
    const unsigned bpp=plain_texel_bytes(d.Format);if(!bpp)return stop(c);
    uint64_t width=std::max(1u,d.Width>>sub),height=std::max(1u,d.Height>>sub),depth=std::max(1u,d.Depth>>sub);
    if(use_box&&(box.right>width||box.bottom>height||box.back>depth))return stop(c);
    row_bytes=(use_box?box.right-box.left:width)*bpp;rows=use_box?box.bottom-box.top:height;slices=use_box?box.back-box.front:depth;
    /* Require disjoint source rows/slices in this bounded upload profile.
     * Pitches are UINTs, but span arithmetic must remain full width. */
    if((rows>1&&row_pitch<row_bytes)||(slices>1&&(uint64_t)depth_pitch<(rows-1)*(uint64_t)row_pitch+row_bytes))return stop(c);
   }else return stop(c);
   uint64_t span=(slices-1)*(uint64_t)depth_pitch+(rows-1)*(uint64_t)row_pitch+row_bytes;
   if(!row_bytes||span>max_texture_transfer_bytes||src>UINT64_MAX-span)return stop(c);
   SeUploadStorage64 owned;if(!owned.allocate((size_t)span,upload_mmap_profile,false))return stop(c);
   for(uint64_t slice=0;slice<slices;++slice)for(uint64_t row=0;row<rows;++row){uint64_t offset=slice*depth_pitch+row*row_pitch;const uint8_t*from=se_ptr(c,src+offset,(size_t)row_bytes,0);if(!from)return c->error;std::memcpy(owned.get()+offset,from,(size_t)row_bytes);}
   static_cast<ID3D11DeviceContext*>(o.native)->UpdateSubresource(native_resource,sub,use_box,owned.get(),row_pitch,depth_pitch);return finish(c,0);
  }
  if(kind==1&&slot==47){
   // CopyResource(dst, src): distinct, unmapped resources of one dimension with identical
   // size/format/samples (the documented requirement); other cases are unmodeled and stop.
   int dst=object(c,se_winarg(c,1)),src=object(c,se_winarg(c,2));if(c->error)return c->error;
   if(dst<0||src<0||dst==src||window_of((unsigned)dst)>=0||window_of((unsigned)src)>=0||!objects[dst].native||!objects[src].native)return stop(c);
   ID3D11Resource*d=nullptr,*s=nullptr;
   if(FAILED(objects[dst].native->QueryInterface(__uuidof(ID3D11Resource),reinterpret_cast<void**>(&d)))||!d)return stop(c);
   if(FAILED(objects[src].native->QueryInterface(__uuidof(ID3D11Resource),reinterpret_cast<void**>(&s)))||!s){d->Release();return stop(c);}
   D3D11_RESOURCE_DIMENSION td=D3D11_RESOURCE_DIMENSION_UNKNOWN,ts=D3D11_RESOURCE_DIMENSION_UNKNOWN;d->GetType(&td);s->GetType(&ts);bool ok=td==ts;
   if(ok&&td==D3D11_RESOURCE_DIMENSION_BUFFER){D3D11_BUFFER_DESC a{},b{};static_cast<ID3D11Buffer*>(d)->GetDesc(&a);static_cast<ID3D11Buffer*>(s)->GetDesc(&b);ok=a.ByteWidth==b.ByteWidth&&a.Usage!=D3D11_USAGE_IMMUTABLE;}
   else if(ok&&td==D3D11_RESOURCE_DIMENSION_TEXTURE1D){D3D11_TEXTURE1D_DESC a{},b{};static_cast<ID3D11Texture1D*>(d)->GetDesc(&a);static_cast<ID3D11Texture1D*>(s)->GetDesc(&b);ok=a.Width==b.Width&&a.MipLevels==b.MipLevels&&a.ArraySize==b.ArraySize&&a.Format==b.Format&&a.Usage!=D3D11_USAGE_IMMUTABLE;}
   else if(ok&&td==D3D11_RESOURCE_DIMENSION_TEXTURE2D){D3D11_TEXTURE2D_DESC a{},b{};static_cast<ID3D11Texture2D*>(d)->GetDesc(&a);static_cast<ID3D11Texture2D*>(s)->GetDesc(&b);ok=a.Width==b.Width&&a.Height==b.Height&&a.MipLevels==b.MipLevels&&a.ArraySize==b.ArraySize&&a.Format==b.Format&&a.SampleDesc.Count==b.SampleDesc.Count&&a.SampleDesc.Quality==b.SampleDesc.Quality&&(copy_texel_bytes(a.Format)!=0||bc_block_bytes(a.Format)!=0)&&a.Usage!=D3D11_USAGE_IMMUTABLE;}
   else if(ok&&td==D3D11_RESOURCE_DIMENSION_TEXTURE3D){D3D11_TEXTURE3D_DESC a{},b{};static_cast<ID3D11Texture3D*>(d)->GetDesc(&a);static_cast<ID3D11Texture3D*>(s)->GetDesc(&b);ok=a.Width==b.Width&&a.Height==b.Height&&a.Depth==b.Depth&&a.MipLevels==b.MipLevels&&a.Format==b.Format&&a.Usage!=D3D11_USAGE_IMMUTABLE;}
   else ok=false;
   if(ok){tileopt.before_transfer(static_cast<ID3D11DeviceContext*>(o.native),d,s);static_cast<ID3D11DeviceContext*>(o.native)->CopyResource(d,s);dseqd0_on_copy_resource(d,s);zfill_lrz_reset();}
   d->Release();s->Release();return ok?finish(c,0):stop(c);
  }
  if(kind==1&&slot==89){
   // OMGetRenderTargets(count, RTV array or NULL, DSV slot or NULL): native returns AddRef'd views;
   // each maps to its existing guest proxy (one more guest reference) or a newly adopted one.
   uint32_t count=(uint32_t)se_winarg(c,1);uint64_t array=se_winarg(c,2),depth_out=se_winarg(c,3);if(c->error)return c->error;
   if(count>D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT)return stop(c);
   if(array&&count&&!se_ptr(c,array,(size_t)count*8,1))return c->error;if(depth_out&&!se_ptr(c,depth_out,8,1))return c->error;
   ID3D11RenderTargetView*views[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};ID3D11DepthStencilView*depth=nullptr;
   tileopt.before_om_get(static_cast<ID3D11DeviceContext*>(o.native));
   static_cast<ID3D11DeviceContext*>(o.native)->OMGetRenderTargets(array?count:0,array&&count?views:nullptr,depth_out?&depth:nullptr);
   uint64_t guests[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};uint64_t depth_guest=0;int failed=0;
   for(uint32_t i=0;i<(array?count:0);++i)if(views[i]){int d=failed?-1:adopt(c,views[i],10,10);if(d<0){failed=1;views[i]->Release();}else guests[i]=proxy((unsigned)d);}
   if(depth){int d=failed?-1:adopt(c,depth,13,13);if(d<0){failed=1;depth->Release();}else depth_guest=proxy((unsigned)d);}
   if(failed)return c->error?c->error:stop(c);
   for(uint32_t i=0;i<(array?count:0);++i)se_store(c,array+8*i,guests[i],8);if(depth_out)se_store(c,depth_out,depth_guest,8);
   return finish(c,0);
  }
  if(kind==1&&slot==111){static_cast<ID3D11DeviceContext*>(o.native)->Flush();return finish(c,0);}
  /* Context 112/113: read-only immediate-context identity queries. The bridge
   * only ever exposes the immediate context proxy (FinishCommandList on 114
   * still stops), so 112 reports D3D11_DEVICE_CONTEXT_IMMEDIATE and 113 the
   * native context flags, both as plain HRESULT-free UINT returns. */
  if(kind==1&&slot==112)return finish(c,(uint32_t)static_cast<ID3D11DeviceContext*>(o.native)->GetType());
  if(kind==1&&slot==113)return finish(c,static_cast<ID3D11DeviceContext*>(o.native)->GetContextFlags());
  if(kind==1&&(slot==72||slot==73||slot==75||slot==77||slot==81||slot==84||slot==85||slot==87||slot==88||slot==97||slot==99||slot==100||slot==101||slot==103||slot==104||slot==105||slot==106||slot==108||slot==109)){
   uint32_t start=(uint32_t)se_winarg(c,1),count=(uint32_t)se_winarg(c,2);uint64_t output=se_winarg(c,3);if(c->error)return c->error;
   bool is_sampler=slot==75||slot==85||slot==88||slot==99||slot==103||slot==108;
   bool is_cb=slot==72||slot==77||slot==81||slot==100||slot==104||slot==109;
   bool is_uav=slot==106;
   uint32_t limit=is_uav?D3D11_PS_CS_UAV_REGISTER_COUNT:is_sampler?D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT:is_cb?D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT:D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;
   if(start>limit||count>limit-start||(count&&!output))return stop(c);if(count&&!se_ptr(c,output,(size_t)count*8,1))return c->error;
   void*values[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT]{};auto*ctx=static_cast<ID3D11DeviceContext*>(o.native);
   switch(slot){
    case 72:ctx->VSGetConstantBuffers(start,count,reinterpret_cast<ID3D11Buffer**>(values));break;
    case 73:ctx->PSGetShaderResources(start,count,reinterpret_cast<ID3D11ShaderResourceView**>(values));break;
    case 75:ctx->PSGetSamplers(start,count,reinterpret_cast<ID3D11SamplerState**>(values));break;
    case 77:ctx->PSGetConstantBuffers(start,count,reinterpret_cast<ID3D11Buffer**>(values));break;
    case 81:ctx->GSGetConstantBuffers(start,count,reinterpret_cast<ID3D11Buffer**>(values));break;
    case 84:ctx->VSGetShaderResources(start,count,reinterpret_cast<ID3D11ShaderResourceView**>(values));break;
    case 85:ctx->VSGetSamplers(start,count,reinterpret_cast<ID3D11SamplerState**>(values));break;
    case 87:ctx->GSGetShaderResources(start,count,reinterpret_cast<ID3D11ShaderResourceView**>(values));break;
    case 88:ctx->GSGetSamplers(start,count,reinterpret_cast<ID3D11SamplerState**>(values));break;
    case 97:ctx->HSGetShaderResources(start,count,reinterpret_cast<ID3D11ShaderResourceView**>(values));break;
    case 99:ctx->HSGetSamplers(start,count,reinterpret_cast<ID3D11SamplerState**>(values));break;
    case 100:ctx->HSGetConstantBuffers(start,count,reinterpret_cast<ID3D11Buffer**>(values));break;
    case 101:ctx->DSGetShaderResources(start,count,reinterpret_cast<ID3D11ShaderResourceView**>(values));break;
    case 103:ctx->DSGetSamplers(start,count,reinterpret_cast<ID3D11SamplerState**>(values));break;
    case 104:ctx->DSGetConstantBuffers(start,count,reinterpret_cast<ID3D11Buffer**>(values));break;
    case 105:ctx->CSGetShaderResources(start,count,reinterpret_cast<ID3D11ShaderResourceView**>(values));break;
    case 106:ctx->CSGetUnorderedAccessViews(start,count,reinterpret_cast<ID3D11UnorderedAccessView**>(values));break;
    case 108:ctx->CSGetSamplers(start,count,reinterpret_cast<ID3D11SamplerState**>(values));break;
    case 109:ctx->CSGetConstantBuffers(start,count,reinterpret_cast<ID3D11Buffer**>(values));break;
   }
   uint64_t guests[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT]{};unsigned want=is_uav?12u:is_sampler?14u:is_cb?18u:11u;
   for(uint32_t i=0;i<count;++i)if(values[i]){int x=adopt(c,static_cast<IUnknown*>(values[i]),want,want);if(x<0){for(uint32_t j=i+1;j<count;++j)if(values[j])static_cast<IUnknown*>(values[j])->Release();return c->error;}guests[i]=proxy((unsigned)x);}
   for(uint32_t i=0;i<count;++i)se_store(c,output+i*8,guests[i],8);return finish(c,0);
  }
  if(kind==1&&(slot==74||slot==76||slot==82||slot==98||slot==102||slot==107)){
   uint64_t shader_out=se_winarg(c,1),instances=se_winarg(c,2),instance_count=se_winarg(c,3);if(c->error)return c->error;
   /* Class linkage was not part of the created shader profile. Refuse either
    * optional class-instance output before invoking the native getter. */
   if(instances||instance_count)return stop(c);if(shader_out&&!se_ptr(c,shader_out,8,1))return c->error;
   IUnknown*shader=nullptr;auto*ctx=static_cast<ID3D11DeviceContext*>(o.native);
   switch(slot){case 74:{ID3D11PixelShader*v=nullptr;ctx->PSGetShader(&v,nullptr,nullptr);shader=v;break;}
    case 76:{ID3D11VertexShader*v=nullptr;ctx->VSGetShader(&v,nullptr,nullptr);shader=v;break;}
    case 82:{ID3D11GeometryShader*v=nullptr;ctx->GSGetShader(&v,nullptr,nullptr);shader=v;break;}
    case 98:{ID3D11HullShader*v=nullptr;ctx->HSGetShader(&v,nullptr,nullptr);shader=v;break;}
    case 102:{ID3D11DomainShader*v=nullptr;ctx->DSGetShader(&v,nullptr,nullptr);shader=v;break;}
    case 107:{ID3D11ComputeShader*v=nullptr;ctx->CSGetShader(&v,nullptr,nullptr);shader=v;break;}}
   uint64_t guest=0;unsigned role=slot==76?21u:slot==74?22u:slot==107?23u:UINT32_MAX;
   if(shader){if(role==UINT32_MAX){shader->Release();return stop(c);}int x=adopt(c,shader,role,role);if(x<0){shader->Release();return c->error;}guest=proxy((unsigned)x);}
   if(shader_out)se_store(c,shader_out,guest,8);return finish(c,0);
  }
  if(kind==1&&slot==78){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(output&&!se_ptr(c,output,8,1))return c->error;ID3D11InputLayout*layout=nullptr;static_cast<ID3D11DeviceContext*>(o.native)->IAGetInputLayout(output?&layout:nullptr);uint64_t guest=0;
   if(layout){int x=adopt(c,layout,26,26);if(x<0){layout->Release();return c->error;}guest=proxy((unsigned)x);}if(output)se_store(c,output,guest,8);return finish(c,0);
  }
  if(kind==1&&slot==79){
   uint32_t start=(uint32_t)se_winarg(c,1),count=(uint32_t)se_winarg(c,2);uint64_t output=se_winarg(c,3),strides=se_winarg(c,4),offsets=se_winarg(c,5);if(c->error)return c->error;
   if(start>=D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT||count>D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT-start||(count&&(!output||!strides||!offsets)))return stop(c);
   if(count&&(!se_ptr(c,output,(size_t)count*8,1)||!se_ptr(c,strides,(size_t)count*4,1)||!se_ptr(c,offsets,(size_t)count*4,1)))return c->error;
   ID3D11Buffer*buffers[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT]{};UINT s[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT]{},f[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT]{};static_cast<ID3D11DeviceContext*>(o.native)->IAGetVertexBuffers(start,count,count?buffers:nullptr,count?s:nullptr,count?f:nullptr);
   uint64_t guests[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT]{};for(uint32_t i=0;i<count;++i)if(buffers[i]){int x=adopt(c,buffers[i],18,18);if(x<0){buffers[i]->Release();for(uint32_t j=i+1;j<count;++j)if(buffers[j])buffers[j]->Release();return c->error;}guests[i]=proxy((unsigned)x);}
   for(uint32_t i=0;i<count;++i){se_store(c,output+i*8,guests[i],8);se_store(c,strides+i*4,s[i],4);se_store(c,offsets+i*4,f[i],4);}return finish(c,0);
  }
  if(kind==1&&slot==80){
   uint64_t buffer_out=se_winarg(c,1),format_out=se_winarg(c,2),offset_out=se_winarg(c,3);if(c->error)return c->error;
   if(buffer_out&&!se_ptr(c,buffer_out,8,1))return c->error;if(format_out&&!se_ptr(c,format_out,4,1))return c->error;if(offset_out&&!se_ptr(c,offset_out,4,1))return c->error;
   ID3D11Buffer*buffer=nullptr;DXGI_FORMAT format{};UINT offset=0;static_cast<ID3D11DeviceContext*>(o.native)->IAGetIndexBuffer(buffer_out?&buffer:nullptr,format_out?&format:nullptr,offset_out?&offset:nullptr);uint64_t guest=0;
   if(buffer){int x=adopt(c,buffer,18,18);if(x<0){buffer->Release();return c->error;}guest=proxy((unsigned)x);}if(buffer_out)se_store(c,buffer_out,guest,8);if(format_out)se_store(c,format_out,(uint32_t)format,4);if(offset_out)se_store(c,offset_out,offset,4);return finish(c,0);
  }
  if(kind==1&&slot==83){uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output||!se_ptr(c,output,4,1))return c->error?c->error:stop(c);D3D11_PRIMITIVE_TOPOLOGY topology{};static_cast<ID3D11DeviceContext*>(o.native)->IAGetPrimitiveTopology(&topology);se_store(c,output,(uint32_t)topology,4);return finish(c,0);}
  if(kind==1&&slot==90){
   uint32_t nr=(uint32_t)se_winarg(c,1),us=(uint32_t)se_winarg(c,4),nu=(uint32_t)se_winarg(c,5);uint64_t ro=se_winarg(c,2),depth_out=se_winarg(c,3),uo=se_winarg(c,6);if(c->error)return c->error;
   if(nr>D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT||nu>D3D11_PS_CS_UAV_REGISTER_COUNT||us>D3D11_PS_CS_UAV_REGISTER_COUNT-nu||(nr&&!ro)||(nu&&!uo))return stop(c);
   if((ro&&nr&&!se_ptr(c,ro,(size_t)nr*8,1))||(depth_out&&!se_ptr(c,depth_out,8,1))||(uo&&nu&&!se_ptr(c,uo,(size_t)nu*8,1)))return c->error;
   ID3D11RenderTargetView*rt[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};ID3D11DepthStencilView*ds=nullptr;ID3D11UnorderedAccessView*uv[D3D11_PS_CS_UAV_REGISTER_COUNT]{};auto*ctx=static_cast<ID3D11DeviceContext*>(o.native);
   tileopt.before_om_get(ctx);
   ctx->OMGetRenderTargetsAndUnorderedAccessViews(ro?nr:0,ro&&nr?rt:nullptr,depth_out?&ds:nullptr,uo?us:0,uo?nu:0,uo&&nu?uv:nullptr);
   uint64_t rg[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{},ug[D3D11_PS_CS_UAV_REGISTER_COUNT]{},dg=0;int failed=0;
   for(uint32_t i=0;i<(ro?nr:0);++i)if(rt[i]){int x=adopt(c,rt[i],10,10);if(x<0){failed=1;rt[i]->Release();}else rg[i]=proxy((unsigned)x);}
   if(ds){int x=adopt(c,ds,13,13);if(x<0){failed=1;ds->Release();}else dg=proxy((unsigned)x);}
   for(uint32_t i=0;i<(uo?nu:0);++i)if(uv[i]){int x=adopt(c,uv[i],12,12);if(x<0){failed=1;uv[i]->Release();}else ug[i]=proxy((unsigned)x);}
   if(failed)return c->error?c->error:stop(c);for(uint32_t i=0;i<(ro?nr:0);++i)se_store(c,ro+8*i,rg[i],8);if(depth_out)se_store(c,depth_out,dg,8);for(uint32_t i=0;i<(uo?nu:0);++i)se_store(c,uo+8*i,ug[i],8);return finish(c,0);
  }
  if(kind==1&&(slot==91||slot==92||slot==94)){
   uint64_t out=se_winarg(c,1),other=se_winarg(c,2),third=se_winarg(c,3);if(c->error)return c->error;
   if(slot==91){if(out&&!se_ptr(c,out,8,1))return c->error;if(other&&!se_ptr(c,other,16,1))return c->error;if(third&&!se_ptr(c,third,4,1))return c->error;ID3D11BlendState*b=nullptr;float factor[4]{};UINT mask=0;static_cast<ID3D11DeviceContext*>(o.native)->OMGetBlendState(out?&b:nullptr,other?factor:nullptr,third?&mask:nullptr);uint64_t guest=0;if(b){int x=adopt(c,b,15,15);if(x<0){b->Release();return c->error;}guest=proxy((unsigned)x);}if(out)se_store(c,out,guest,8);if(other)for(unsigned i=0;i<4;++i){uint32_t bits;std::memcpy(&bits,&factor[i],4);se_store(c,other+i*4,bits,4);}if(third)se_store(c,third,mask,4);return finish(c,0);}
   if(slot==92){if(out&&!se_ptr(c,out,8,1))return c->error;if(other&&!se_ptr(c,other,4,1))return c->error;ID3D11DepthStencilState*d=nullptr;UINT ref=0;static_cast<ID3D11DeviceContext*>(o.native)->OMGetDepthStencilState(out?&d:nullptr,other?&ref:nullptr);uint64_t guest=0;if(d){int x=adopt(c,d,16,16);if(x<0){d->Release();return c->error;}guest=proxy((unsigned)x);}if(out)se_store(c,out,guest,8);if(other)se_store(c,other,ref,4);return finish(c,0);}
   if(out&&!se_ptr(c,out,8,1))return c->error;ID3D11RasterizerState*r=nullptr;static_cast<ID3D11DeviceContext*>(o.native)->RSGetState(out?&r:nullptr);uint64_t guest=0;if(r){int x=adopt(c,r,17,17);if(x<0){r->Release();return c->error;}guest=proxy((unsigned)x);}if(out)se_store(c,out,guest,8);return finish(c,0);
  }
  if(kind==1&&slot==95){
   uint64_t count_out=se_winarg(c,1),view_out=se_winarg(c,2);if(c->error)return c->error;if(!count_out||!se_ptr(c,count_out,4,1))return c->error?c->error:stop(c);uint32_t count=(uint32_t)se_load(c,count_out,4);if(c->error)return c->error;if(count>D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE||(count&&(!view_out||!se_ptr(c,view_out,(size_t)count*sizeof(D3D11_VIEWPORT),1))))return stop(c);
   D3D11_VIEWPORT views[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};static_cast<ID3D11DeviceContext*>(o.native)->RSGetViewports(&count,count?views:nullptr);for(uint32_t i=0;i<count;++i)std::memcpy(se_ptr(c,view_out+(uint64_t)i*sizeof(D3D11_VIEWPORT),sizeof(D3D11_VIEWPORT),1),&views[i],sizeof(D3D11_VIEWPORT));se_store(c,count_out,count,4);return finish(c,0);
  }
  if(kind==1&&slot==96){
   uint64_t count_out=se_winarg(c,1),rect_out=se_winarg(c,2);if(c->error)return c->error;
   if(!count_out||!se_ptr(c,count_out,4,1))return c->error?c->error:stop(c);uint32_t count=(uint32_t)se_load(c,count_out,4);if(c->error)return c->error;
   if(count>D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE||(count&&(!rect_out||!se_ptr(c,rect_out,(size_t)count*sizeof(D3D11_RECT),1))))return stop(c);
   D3D11_RECT rects[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};static_cast<ID3D11DeviceContext*>(o.native)->RSGetScissorRects(&count,count?rects:nullptr);
   for(uint32_t i=0;i<count;++i)std::memcpy(se_ptr(c,rect_out+(uint64_t)i*sizeof(D3D11_RECT),sizeof(D3D11_RECT),1),&rects[i],sizeof(D3D11_RECT));se_store(c,count_out,count,4);return finish(c,0);
  }
  if(kind==1&&slot==53){
   // Observed movie-thread ClearDepthStencilView(dsv, DEPTH|STENCIL, depth(XMM3 float), stencil UINT8).
   int view=object(c,se_winarg(c,1));uint32_t flags=(uint32_t)se_winarg(c,2);uint64_t depth_bits=se_winfloatbits(c,3,4);uint8_t stencil=(uint8_t)se_winarg(c,4);if(c->error)return c->error;
   if(view<0||objects[view].role!=13||!flags||(flags&~UINT32_C(3)))return stop(c);
   float depth;uint32_t bits=(uint32_t)depth_bits;std::memcpy(&depth,&bits,4);if(!(depth>=0.0f&&depth<=1.0f))return stop(c);
   auto*dsv_clear=static_cast<ID3D11DepthStencilView*>(objects[view].native);
   if(shadowopt.on_clear_dsv(dsv_clear))return finish(c,0);
   tileopt.before_clear_dsv(static_cast<ID3D11DeviceContext*>(o.native),dsv_clear);
   static_cast<ID3D11DeviceContext*>(o.native)->ClearDepthStencilView(dsv_clear,flags,depth,stencil);zfill_lrz_reset();return finish(c,0);
  }
  if(kind==1&&slot==52){
   int view=object(c,se_winarg(c,1));uint64_t source=se_winarg(c,2);if(c->error)return c->error;
   if(view<0||objects[view].role!=12||!source)return stop(c);uint8_t*data=se_ptr(c,source,16,0);if(!data)return c->error;float color[4];std::memcpy(color,data,16);
   static_cast<ID3D11DeviceContext*>(o.native)->ClearUnorderedAccessViewFloat(static_cast<ID3D11UnorderedAccessView*>(objects[view].native),color);return finish(c,0);
  }
  if(kind==1&&slot==51){
   int view=object(c,se_winarg(c,1));uint64_t source=se_winarg(c,2);if(c->error)return c->error;
   if(view<0||objects[view].role!=12||!source)return stop(c);uint8_t*data=se_ptr(c,source,16,0);if(!data)return c->error;UINT values[4];std::memcpy(values,data,16);
   static_cast<ID3D11DeviceContext*>(o.native)->ClearUnorderedAccessViewUint(static_cast<ID3D11UnorderedAccessView*>(objects[view].native),values);return finish(c,0);
  }
  if(kind==8&&slot==8){
   uint32_t interval=(uint32_t)se_winarg(c,1),flags=(uint32_t)se_winarg(c,2);if(c->error)return c->error;if(interval>4||flags)return stop(c);
   tileopt.on_present(static_cast<ID3D11DeviceContext*>(objects[1].native));
   shadowopt.on_present();
   se64_frame_capture::capture_present(frame_capture,static_cast<IDXGISwapChain*>(o.native),static_cast<ID3D11DeviceContext*>(objects[1].native),interval,flags);
   HRESULT hr=static_cast<IDXGISwapChain*>(o.native)->Present(interval,flags);++frame_capture.frame;frame_capture.poll_request();zfill_lrz_reset();
   lean_now_repoll64();(void)draw_diag_refresh_slow();
   gputime.on_present(static_cast<ID3D11Device*>(objects[0].native),static_cast<ID3D11DeviceContext*>(objects[1].native),frame_capture.frame-1);
   if(fastdisp_state)fastdisp_state->on_present();
   return finish(c,(uint32_t)hr);
  }
  if(kind==8&&slot==14){
   // ResizeTarget consumes a Win64 DXGI_MODE_DESC (seven DWORDs). Keep the
   // native pointer owned by this call and forward the actual native HRESULT;
   // the offscreen backend currently reports E_NOTIMPL, not a resize success.
   uint64_t description=se_winarg(c,1);if(c->error)return c->error;if(!description)return stop(c);
   const uint8_t*bytes=se_ptr(c,description,28,0);if(!bytes)return c->error;
   DXGI_MODE_DESC desc{};static_assert(sizeof(desc)==28,"Win64 DXGI_MODE_DESC");std::memcpy(&desc,bytes,sizeof(desc));
   HRESULT hr=static_cast<IDXGISwapChain*>(o.native)->ResizeTarget(&desc);return finish(c,(uint32_t)hr);
  }
  if(kind==8&&slot==12){
   // GetDesc: the native OutputWindow must be the bound platform window and is
   // reported as the guest HWND; the other fields are the native descriptor.
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,72,1))return c->error;
   DXGI_SWAP_CHAIN_DESC d{};HRESULT hr=static_cast<IDXGISwapChain*>(o.native)->GetDesc(&d);if(FAILED(hr))return finish(c,(uint32_t)hr);
   if(static_cast<void*>(d.OutputWindow)!=swap_native_window||!swap_guest_window)return stop(c);
   const uint32_t fields[]={d.BufferDesc.Width,d.BufferDesc.Height,d.BufferDesc.RefreshRate.Numerator,d.BufferDesc.RefreshRate.Denominator,(uint32_t)d.BufferDesc.Format,(uint32_t)d.BufferDesc.ScanlineOrdering,(uint32_t)d.BufferDesc.Scaling,d.SampleDesc.Count,d.SampleDesc.Quality,d.BufferUsage,d.BufferCount};
   for(unsigned i=0;i<11;++i)se_store(c,output+4*i,fields[i],4);se_store(c,output+44,0,4);se_store(c,output+48,swap_guest_window,8);
   se_store(c,output+56,(uint32_t)d.Windowed,4);se_store(c,output+60,(uint32_t)d.SwapEffect,4);se_store(c,output+64,d.Flags,4);se_store(c,output+68,0,4);return finish(c,(uint32_t)hr);
  }
  if(kind==8&&slot==10){
   // Original renderer shutdown: SetFullscreenState(FALSE, NULL). Forward
   // the native result; exclusive fullscreen/guest output targets stay open.
   uint32_t fullscreen=(uint32_t)se_winarg(c,1);uint64_t target=se_winarg(c,2);if(c->error)return c->error;
   if(fullscreen||target)return stop(c);
   HRESULT hr=static_cast<IDXGISwapChain*>(o.native)->SetFullscreenState(FALSE,nullptr);return finish(c,(uint32_t)hr);
  }
  if(kind==8&&slot==11){
   // Observed GetFullscreenState(&fullscreen, NULL): BOOL output only; an output target stops.
   uint64_t state=se_winarg(c,1),target=se_winarg(c,2);if(c->error)return c->error;if(target)return stop(c);
   if(state&&!se_ptr(c,state,4,1))return c->error;
   BOOL fullscreen=FALSE;HRESULT hr=static_cast<IDXGISwapChain*>(o.native)->GetFullscreenState(state?&fullscreen:nullptr,nullptr);
   if(SUCCEEDED(hr)&&state)se_store(c,state,(uint32_t)fullscreen,4);return finish(c,(uint32_t)hr);
  }
  if(kind==8&&slot==9){
   uint32_t index=(uint32_t)se_winarg(c,1);uint8_t*raw=se_ptr(c,se_winarg(c,2),16,0);uint64_t output=se_winarg(c,3);if(c->error)return c->error;
   GUID iid;std::memcpy(&iid,raw,16);const GUID texture_iid=__uuidof(ID3D11Texture2D);
   if(index||std::memcmp(&iid,&texture_iid,16)||!output)return stop(c);if(!se_ptr(c,output,8,1))return c->error;
   ID3D11Texture2D*texture=nullptr;HRESULT hr=static_cast<IDXGISwapChain*>(o.native)->GetBuffer(index,iid,reinterpret_cast<void**>(&texture));
   if(FAILED(hr)){if(texture)texture->Release();se_store(c,output,0,8);return finish(c,(uint32_t)hr);}if(!texture)return stop(c);
   int destination=adopt(c,texture,9,9);if(destination<0){texture->Release();return c->error;}
   se_store(c,output,proxy(destination),8);return finish(c,(uint32_t)hr);
  }
  if(role==9&&slot==10){
   uint64_t output=se_winarg(c,1);if(c->error)return c->error;if(!output)return stop(c);if(!se_ptr(c,output,44,1))return c->error;
   D3D11_TEXTURE2D_DESC desc{};static_cast<ID3D11Texture2D*>(o.native)->GetDesc(&desc);
   const uint32_t fields[]={desc.Width,desc.Height,desc.MipLevels,desc.ArraySize,(uint32_t)desc.Format,desc.SampleDesc.Count,desc.SampleDesc.Quality,(uint32_t)desc.Usage,desc.BindFlags,desc.CPUAccessFlags,desc.MiscFlags};
   for(unsigned i=0;i<11;++i)se_store(c,output+4*i,fields[i],4);return finish(c,0);
  }
  if(role==20&&slot==SE_DXGI_DEVICE1_SET_MAXIMUM_FRAME_LATENCY){
   uint32_t latency=(uint32_t)se_winarg(c,1);if(c->error)return c->error;
   HRESULT hr=static_cast<IDXGIDevice1*>(o.native)->SetMaximumFrameLatency(latency);return finish(c,(uint32_t)hr);
  }
  if(slot==0){
   if(kind>3)return stop(c); // buffer QueryInterface stays an explicit stop
   uint8_t*iid=se_ptr(c,se_winarg(c,1),16,0);uint64_t out=se_winarg(c,2);if(c->error)return c->error;if(!out)return stop(c);if(!se_ptr(c,out,8,1))return c->error;
   const GUID device_iid=__uuidof(ID3D11Device),context_iid=__uuidof(ID3D11DeviceContext),unknown=__uuidof(IUnknown),dxgi_device1=__uuidof(IDXGIDevice1);
   bool is_unknown=!std::memcmp(iid,&unknown,16),is_device=!std::memcmp(iid,&device_iid,16),is_context=!std::memcmp(iid,&context_iid,16);
   bool is_dxgi_device1=!std::memcmp(iid,&dxgi_device1,16);
   if(is_dxgi_device1&&kind!=0&&kind!=2)return stop(c);
   if(!is_unknown&&!is_device&&!is_context&&!is_dxgi_device1)return stop(c);
   void*returned=nullptr;GUID guid;std::memcpy(&guid,iid,16);HRESULT hr=o.native->QueryInterface(guid,&returned);
   if(FAILED(hr)){se_store(c,out,0,8);return finish(c,(uint32_t)hr);}if(!returned)return stop(c);
   if(is_dxgi_device1){
    auto*pointer=static_cast<IDXGIDevice1*>(returned);int destination=adopt(c,pointer,20,20);if(destination<0){pointer->Release();return c->error;}se_store(c,out,proxy(destination),8);return finish(c,(uint32_t)hr);
   }
   // Aggregated COM may have a distinct canonical IUnknown. Preserve its
   // identity instead of assuming every returned interface pointer is equal.
   IUnknown*pointer=static_cast<IUnknown*>(returned);unsigned dest=is_device?0:1;
   if(is_unknown){
    dest=4;for(unsigned j: {2u,3u,0u,1u})if(objects[j].native==pointer&&objects[j].references){dest=j;break;}
    if(dest==4)dest=(kind==1||kind==3)?3:2;
   }
   if(objects[dest].references&&(objects[dest].native!=pointer||objects[dest].references==UINT32_MAX)){pointer->Release();return stop(c);}
   objects[dest].native=pointer;++objects[dest].references;se_store(c,out,proxy(dest),8);return finish(c,(uint32_t)hr);
  }
  if(slot==1){if(o.references==UINT32_MAX)return stop(c);uint32_t n=o.native->AddRef();++o.references;return finish(c,n);}
  if(slot==2){IUnknown*identity=o.native;auto*dsv_rel=(role==13&&o.references==1)?static_cast<ID3D11DepthStencilView*>(identity):nullptr;auto*ds_rel=(role==16&&o.references==1)?static_cast<ID3D11DepthStencilState*>(identity):nullptr;uint32_t n=o.native->Release();--o.references;if(!o.references){dd_cache.invalidate();if(role==10||role==13)gputime.on_view_released(identity);if(dsv_rel){tileopt.on_dsv_released(dsv_rel);shadowopt.on_dsv_released(dsv_rel);}else if(ds_rel)tileopt.on_ds_state_released(ds_rel);if(role==9||role==13||role==15||role==16||role==17)evict_diag_state(role,identity);if(fastadopt){detach_parent(kind);if(recent_marks){if(recent_count==64){unsigned ev=recent[recent_head];if(ev<kinds&&recent_marks[ev]>0)--recent_marks[ev];if(ev>=12u&&ev<kinds&&!recent_marks[ev]&&ev<free_hint&&available(ev))free_hint=ev;}if(kind<kinds)++recent_marks[kind];}recent[recent_head]=kind;recent_head=(recent_head+1)%64;if(recent_count<64)++recent_count;if(!is_pinned_slot(kind)){adopt_index_remove(kind);o.native=nullptr;}if(fastdisp_state)fastdisp_state->on_slot_changed(kind);}else{IUnknown*old_parent=o.parent;unsigned old_ps=o.parent_slot;o.parent=nullptr;o.parent_slot=0;if(old_parent&&old_ps<kinds&&!objects[old_ps].references&&objects[old_ps].native==old_parent&&!pinned(old_parent))objects[old_ps].native=nullptr;recent[recent_head]=kind;recent_head=(recent_head+1)%64;if(recent_count<64)++recent_count;if(!pinned(identity))o.native=nullptr;if(fastdisp_state)fastdisp_state->on_slot_changed(kind); /* fastdisp2: bump per-slot obj_gen */}}return finish(c,n);}
  if(!kind&&slot==29){
   uint32_t format=(uint32_t)se_winarg(c,1);uint64_t output=se_winarg(c,2);if(c->error)return c->error;
   if(!output||!se_ptr(c,output,4,1))return c->error?c->error:stop(c);UINT support=0;
   HRESULT hr=static_cast<ID3D11Device*>(o.native)->CheckFormatSupport((DXGI_FORMAT)format,&support);
   if(SUCCEEDED(hr))se_store(c,output,support,4);return finish(c,(uint32_t)hr);
  }
  if(!kind&&slot==30){
   uint32_t format=(uint32_t)se_winarg(c,1),samples=(uint32_t)se_winarg(c,2);uint64_t output=se_winarg(c,3);if(c->error)return c->error;
   if(!output||!se_ptr(c,output,4,1))return c->error?c->error:stop(c);UINT levels=0;
   HRESULT hr=static_cast<ID3D11Device*>(o.native)->CheckMultisampleQualityLevels((DXGI_FORMAT)format,samples,&levels);
   if(SUCCEEDED(hr))se_store(c,output,levels,4);return finish(c,(uint32_t)hr);
  }
  if(!kind&&slot==33){
   uint32_t feature=(uint32_t)se_winarg(c,1),bytes=(uint32_t)se_winarg(c,3);uint64_t guest=se_winarg(c,2);if(c->error)return c->error;
   /* CheckFeatureSupport consumes a feature-specific structure.  Snapshot the
    * caller's bounded structure, let the native FL11_0 device validate its
    * feature enum/size and fill it, then copy back only a successful result. */
   if(!guest||!bytes||bytes>4096)return stop(c);uint8_t*source=se_ptr(c,guest,bytes,0);if(!source)return c->error;
   uint8_t data[4096];std::memcpy(data,source,bytes);
   HRESULT hr=static_cast<ID3D11Device*>(o.native)->CheckFeatureSupport((D3D11_FEATURE)feature,data,bytes);
   if(SUCCEEDED(hr)){uint8_t*destination=se_ptr(c,guest,bytes,1);if(!destination)return c->error;std::memcpy(destination,data,bytes);}
   return finish(c,(uint32_t)hr);
  }
  if(!kind&&slot==37)return finish(c,static_cast<ID3D11Device*>(o.native)->GetFeatureLevel());
  /* Device 38/39/41/42: read-only creation/exception queries documented for
   * ID3D11Device. 39 returns the native removal reason HRESULT unchanged; 41
   * mirrors the native exception mode and reports an invalid raise-flag mask
   * exactly as the native device does. */
  if(!kind&&slot==38)return finish(c,static_cast<ID3D11Device*>(o.native)->GetCreationFlags());
  if(!kind&&slot==39)return finish(c,(uint32_t)static_cast<ID3D11Device*>(o.native)->GetDeviceRemovedReason());
  if(!kind&&slot==41)return finish(c,(uint32_t)static_cast<ID3D11Device*>(o.native)->SetExceptionMode((UINT)se_winarg(c,1)));
  if(!kind&&slot==42)return finish(c,static_cast<ID3D11Device*>(o.native)->GetExceptionMode());
  if(!kind&&slot==40){
   uint64_t out=se_winarg(c,1);if(!out||!se_ptr(c,out,8,1))return c->error?c->error:stop(c);
   ID3D11DeviceContext*context=nullptr;static_cast<ID3D11Device*>(o.native)->GetImmediateContext(&context);if(!context)return stop(c);
   if(objects[1].native&&objects[1].native!=context){context->Release();return stop(c);}objects[1].native=context;++objects[1].references;se_store(c,out,proxy(1),8);return finish(c,0);
  }
  if(kind==1&&slot==3){
   uint64_t out=se_winarg(c,1);if(!out||!se_ptr(c,out,8,1))return c->error?c->error:stop(c);
   ID3D11Device*d=nullptr;static_cast<ID3D11DeviceContext*>(o.native)->GetDevice(&d);if(!d)return stop(c);
   if(objects[0].native&&objects[0].native!=d){d->Release();return stop(c);}objects[0].native=d;++objects[0].references;se_store(c,out,proxy(0),8);return finish(c,0);
  }
  if(!kind&&slot==SE_D3D11_DEVICE_CREATE_BUFFER){
   // First bounded buffer/resource path. Only explicitly exercised shapes:
   // DEFAULT usage, no CPU/misc/structured fields, bounded byte width, and
   // the bind set the runtime accepts without extra validation here.
   uint64_t descaddr=se_winarg(c,1),initaddr=se_winarg(c,2),out=se_winarg(c,3);if(c->error)return c->error;
   uint8_t*descbytes=descaddr?se_ptr(c,descaddr,sizeof(D3D11_BUFFER_DESC),0):nullptr;if(c->error)return c->error;if(!descbytes||!out)return stop(c);
   if(!se_ptr(c,out,8,1))return c->error;
   D3D11_BUFFER_DESC desc{};std::memcpy(&desc,descbytes,sizeof desc);
   if(desc.Usage==D3D11_USAGE_DYNAMIC){
    /* Bounded dynamic constant-buffer and nonempty VB/IB geometry classes. */
    bool constant=desc.BindFlags==D3D11_BIND_CONSTANT_BUFFER&&desc.ByteWidth<=max_buffer_bytes&&!(desc.ByteWidth%16);
    bool geometry=desc.BindFlags&&!(desc.BindFlags&~(D3D11_BIND_VERTEX_BUFFER|D3D11_BIND_INDEX_BUFFER))&&desc.ByteWidth<=SE_D3D11_GUEST_MAP_MAX_BYTES;
    if(!desc.ByteWidth||(!constant&&!geometry)||desc.CPUAccessFlags!=D3D11_CPU_ACCESS_WRITE||desc.MiscFlags||desc.StructureByteStride||initaddr)return stop(c);
    int destination=reserve_slot(c,18,18);if(destination<0)return c->error;
    ID3D11Buffer*buffer=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateBuffer(&desc,nullptr,&buffer);
    if(FAILED(hr)){if(buffer)buffer->Release();se_store(c,out,0,8);return finish(c,(uint32_t)hr);}if(!buffer)return stop(c);
    objects[destination]={buffer,1,desc.ByteWidth,nullptr,18};if(fastadopt)register_slot_identity((unsigned)destination);se_store(c,out,proxy(destination),8);return finish(c,(uint32_t)hr);
   }
   const uint32_t default_max_bytes=(desc.BindFlags&&!(desc.BindFlags&~(D3D11_BIND_VERTEX_BUFFER|D3D11_BIND_INDEX_BUFFER|D3D11_BIND_STREAM_OUTPUT)))?(UINT32_C(16)<<20):max_buffer_bytes;
   if(!desc.ByteWidth||desc.ByteWidth>default_max_bytes||desc.Usage!=D3D11_USAGE_DEFAULT)return stop(c);
   if(desc.MiscFlags==D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS){
    if(desc.CPUAccessFlags||(desc.BindFlags&~D3D11_BIND_UNORDERED_ACCESS)||desc.StructureByteStride||desc.ByteWidth%4)return stop(c);
    D3D11_SUBRESOURCE_DATA initial{};uint8_t*data=nullptr;if(initaddr){uint64_t source=se_load(c,initaddr,8);if(c->error)return c->error;uint8_t*from=source?se_ptr(c,source,desc.ByteWidth,0):nullptr;if(c->error)return c->error;if(!from)return stop(c);data=new(std::nothrow)uint8_t[desc.ByteWidth];if(!data)return stop(c);std::memcpy(data,from,desc.ByteWidth);initial.pSysMem=data;initial.SysMemPitch=(UINT)se_load(c,initaddr+8,4);initial.SysMemSlicePitch=(UINT)se_load(c,initaddr+12,4);if(c->error){delete[]data;return c->error;}}
    int destination=reserve_slot(c,18,18);if(destination<0){delete[]data;return c->error;}ID3D11Buffer*buffer=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateBuffer(&desc,initaddr?&initial:nullptr,&buffer);delete[]data;
    if(FAILED(hr)){if(buffer)buffer->Release();se_store(c,out,0,8);return finish(c,(uint32_t)hr);}if(!buffer)return stop(c);objects[destination]={buffer,1,desc.ByteWidth,nullptr,18};if(fastadopt)register_slot_identity((unsigned)destination);se_store(c,out,proxy((unsigned)destination),8);return finish(c,(uint32_t)hr);
   }
   const bool structured=desc.MiscFlags==D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
   const bool raw=desc.MiscFlags==D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
   if(structured||raw){
    const UINT allowed_bind=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
    if(desc.CPUAccessFlags||!desc.BindFlags||(desc.BindFlags&~allowed_bind))return stop(c);
    if(structured){if(!desc.StructureByteStride||desc.StructureByteStride>2048||desc.ByteWidth%desc.StructureByteStride)return stop(c);}
    else if(desc.StructureByteStride||desc.ByteWidth%4)return stop(c);
    D3D11_SUBRESOURCE_DATA initial{};uint8_t*data=nullptr;
    if(initaddr){uint64_t source=se_load(c,initaddr,8);initial.SysMemPitch=(uint32_t)se_load(c,initaddr+8,4);initial.SysMemSlicePitch=(uint32_t)se_load(c,initaddr+12,4);if(c->error)return c->error;
     uint8_t*from=source?se_ptr(c,source,desc.ByteWidth,0):nullptr;if(c->error)return c->error;if(!from)return stop(c);
     data=new(std::nothrow)uint8_t[desc.ByteWidth];if(!data)return stop(c);std::memcpy(data,from,desc.ByteWidth);initial.pSysMem=data;}
    int destination=reserve_slot(c,18,18);if(destination<0){delete[]data;return c->error;}
    ID3D11Buffer*buffer=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateBuffer(&desc,initaddr?&initial:nullptr,&buffer);delete[]data;
    if(FAILED(hr)){if(buffer)buffer->Release();se_store(c,out,0,8);return finish(c,(uint32_t)hr);}if(!buffer)return stop(c);
    objects[destination]={buffer,1,desc.ByteWidth,nullptr,18};if(fastadopt)register_slot_identity((unsigned)destination);se_store(c,out,proxy((unsigned)destination),8);return finish(c,(uint32_t)hr);
   }
   const bool stream_output=(desc.BindFlags&D3D11_BIND_STREAM_OUTPUT)!=0;
   if(stream_output&&(desc.BindFlags&~(D3D11_BIND_STREAM_OUTPUT|D3D11_BIND_VERTEX_BUFFER)))return stop(c);
   if(!desc.BindFlags||desc.BindFlags&~(D3D11_BIND_VERTEX_BUFFER|D3D11_BIND_INDEX_BUFFER|D3D11_BIND_CONSTANT_BUFFER|D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_STREAM_OUTPUT))return stop(c);
   if((desc.BindFlags&D3D11_BIND_CONSTANT_BUFFER)&&desc.ByteWidth%16)return stop(c);
   if(desc.CPUAccessFlags||desc.MiscFlags||desc.StructureByteStride)return stop(c);
   unsigned taken=0;while(taken<buffers&&objects[taken+4].references)++taken;
   /* Keep the first four DEFAULT identities and geometry bound. Observed
    * DEFAULT constant buffers and initialized VB/IB (movie quad) may use the
    * existing registry; mixed/shader-resource binds still stop. */
   // SO buffers always use typed role 18; the four legacy bootstrap roles are
   // intentionally unchanged and cannot be passed to SOSetTargets.
   bool overflow=stream_output||taken==buffers;if(overflow&&desc.BindFlags!=D3D11_BIND_CONSTANT_BUFFER&&(desc.BindFlags&~(D3D11_BIND_VERTEX_BUFFER|D3D11_BIND_INDEX_BUFFER|D3D11_BIND_STREAM_OUTPUT)))return stop(c);
   // Initial data is copied out of guest memory into bridge-owned native
   // memory; guest backing pointers never reach the native provider.
   D3D11_SUBRESOURCE_DATA initial{};uint8_t*data=nullptr;
   if(initaddr){
    uint64_t source=se_load(c,initaddr,8);initial.SysMemPitch=(uint32_t)se_load(c,initaddr+8,4);initial.SysMemSlicePitch=(uint32_t)se_load(c,initaddr+12,4);if(c->error)return c->error;
    uint8_t*from=source?se_ptr(c,source,desc.ByteWidth,0):nullptr;if(c->error)return c->error;if(!from)return stop(c);
    data=new(std::nothrow)uint8_t[desc.ByteWidth];if(!data)return stop(c);std::memcpy(data,from,desc.ByteWidth);initial.pSysMem=data;
   }
   ID3D11Buffer*buffer=nullptr;HRESULT hr=static_cast<ID3D11Device*>(o.native)->CreateBuffer(&desc,initaddr?&initial:nullptr,&buffer);
   delete[]data;
   if(FAILED(hr)){if(buffer)buffer->Release();se_store(c,out,0,8);return finish(c,(uint32_t)hr);}
   if(!buffer)return stop(c);
   if(overflow){int destination=adopt(c,buffer,18,18);if(destination<0){buffer->Release();return c->error;}objects[destination].bytes=desc.ByteWidth;se_store(c,out,proxy(destination),8);}
   else{if(fastadopt){adopt_index_remove(taken+4);if(adopt_meta)adopt_meta[taken+4]=AdoptMeta{};}objects[taken+4]={buffer,1,desc.ByteWidth,nullptr,taken+4};if(fastadopt)register_slot_identity(taken+4);se_store(c,out,proxy(taken+4),8);}return finish(c,(uint32_t)hr);
  }
  if(kind==1&&slot==48){
   // UpdateSubresource consumes its source bytes before it returns, so a
   // bridge-owned native copy carries the guest bytes through the call.
   int resource=object(c,se_winarg(c,1));if(c->error)return c->error;if(resource<4||resource>=8)return stop(c);
   if((uint32_t)se_winarg(c,2))return stop(c); // buffers expose exactly subresource zero
   uint64_t boxaddr=se_winarg(c,3),source=se_winarg(c,4);uint32_t row_pitch=(uint32_t)se_winarg(c,5),depth_pitch=(uint32_t)se_winarg(c,6);if(c->error)return c->error;
   D3D11_BOX box{};bool boxed=false;uint32_t width=objects[resource].bytes;
   if(boxaddr){
    uint32_t left=(uint32_t)se_load(c,boxaddr,4),top=(uint32_t)se_load(c,boxaddr+4,4),front=(uint32_t)se_load(c,boxaddr+8,4),right=(uint32_t)se_load(c,boxaddr+12,4),bottom=(uint32_t)se_load(c,boxaddr+16,4),back=(uint32_t)se_load(c,boxaddr+20,4);if(c->error)return c->error;
    if(left>=right||right>width||top||bottom!=1||front||back!=1)return stop(c);
    box={left,top,front,right,bottom,back};boxed=true;width=right-left;
   }
   uint8_t*from=source?se_ptr(c,source,width,0):nullptr;if(c->error)return c->error;if(!from)return stop(c);
   uint8_t*data=new(std::nothrow)uint8_t[width];if(!data)return stop(c);std::memcpy(data,from,width);
   static_cast<ID3D11DeviceContext*>(o.native)->UpdateSubresource(static_cast<ID3D11Resource*>(objects[resource].native),0,boxed?&box:nullptr,data,row_pitch,depth_pitch);
   delete[]data;
   // The native method returns void; this contract defines rax as zero.
   return finish(c,0);
  }
  return stop(c);
 }
};
