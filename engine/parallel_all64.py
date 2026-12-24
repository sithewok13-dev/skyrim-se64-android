"""Opt-in all-v2 final driver transformer; no writes or original-byte changes.

Apply after body/EH/legacy/diagnostic transforms. ROOT owns generator integration.
Native dispatcher bookkeeping remains exclusive, including original-target routes.
Only validated body entry hooks may release that temporary native scope.
"""
import re

MARKER = '/* all-v2 complete native-dispatch scopes */'


def once(source, old, new):
    if source.count(old) != 1:
        raise ValueError('unique all-v2 anchor required: ' + old[:90])
    return source.replace(old, new, 1)


PEEK_HELPER = r'''
/* lane_peek64.h: main-thread PeekMessageA fast path (headless profile only) */
static int child_dtls_lane64(SeCpu*c,SeExecutionTurn*t,uint64_t target){
 return se_lane_dtls64(c,t,&dynamic_tls,target==UINT64_C(0x70010007f0)?SE_DTLS_GET:SE_DTLS_SET);
}
/* lane_v3_64.h (SE64_LANE_V3=1): pure math, RTTI, QPC, _Xtime_get_ticks, _Thrd_sleep as epoch readers */
static int child_lane3_64(SeCpu*c,SeExecutionTurn*t,uint64_t target){
 switch((uint64_t)target){ /* not the literal dispatch-switch text: postprefix_swap_driver64 requires a unique anchor */
 case SE_LANE3_SQRTF:case SE_LANE3_COSF:case SE_LANE3_ISNAN:case SE_LANE3_FINITE:case SE_LANE3_FMODF:case SE_LANE3_RTDYNAMICCAST:return se_lane3_pure64(c,t,target,0);
 case SE_LANE3_RAND:
  if(!child_after_strict_prefix)return SE_CS_LANE_FALLBACK;
  return se_lane3_rand64(c,t,&child_rand_seeded64,platform_random.value);
 case SE_LANE3_QPC:case SE_LANE3_MSVCP_QPC:
  if(!child_after_strict_prefix)return SE_CS_LANE_FALLBACK;
  return se_lane3_qpc64(c,t,target,&child_perf_counter,child_time_scale(),fixture_counter(NULL));
 case SE_LANE3_XTIME:return se_lane3_xtime64(c,t,&child_xtime_clock,child_time_scale(),CHILD_DECLARED_UTC_FILETIME);
 case SE_LANE3_THRD_SLEEP:return se_lane3_thrd_sleep64(c,t,&child_xtime_clock,child_time_scale(),CHILD_DECLARED_UTC_FILETIME);
 default:{
  /* SE64_LANE_REDIST=1: original D3DX/X3DAudio redist import = tail jump into the pinned image (first use maps it exclusively) */
  unsigned redist_k=0;uint64_t redist_impl=0;
  if(!se_lane_redist_enabled64()||!child_redist_thunk(target,&redist_k,&redist_impl))return SE_CS_LANE_FALLBACK;
  return se_lane_redist_jump64(c,t,child_dispatch_armed&&child_after_strict_prefix&&t->space==main_guest_turn.space,__atomic_load_n(&child_redist_images[redist_k],__ATOMIC_ACQUIRE)!=NULL,redist_impl);}
 }
}
/* lane_v3_64.h (SE64_LANE_D3D11=1): whitelisted ID3D11DeviceContext setters/draws under the driver's bridge_lock, no exclusive turn */
static int child_d3d11_lane_dispatch64(SeCpu*c,void*bridge,uint64_t target){
 (void)bridge;
 /* Unmap (0x70050010f0): the exclusive wrapper clears the diagnostic child_observed_mappings entry of the resource after a successful Unmap;
  * the arguments are read before the bridge pops the return slot. Map (0x70050010e0) only registers diagnostics there, which a lane skips. */
 uint64_t resource=target==UINT64_C(0x70050010f0)?se_winarg(c,1):0;if(c->error)return c->error;
 int rc=se_d3d11_guest_dispatch(c,child_d3d11,target);
 if(!rc&&!c->error&&resource){int om=child_observed_find(resource);if(om>=0){child_observed_mappings[om].resource=0;child_observed_mappings[om].guest=0;child_observed_mappings[om].bytes=0;}}
 return rc;
}
static int child_d3d11_lane64(SeCpu*c,SeExecutionTurn*t,uint64_t target){
 if(!child_d3d11||t->space!=main_guest_turn.space)return SE_CS_LANE_FALLBACK;
 return se_lane_d3d11_run64(c,t,target,&bridge_lock,child_d3d11_lane_dispatch64,NULL);
}
static int child_peek_pump64(void*input){return se_dinput8_pump((SeDInput8*)input);}
static int child_peek_lane64(SeCpu*c,SeExecutionTurn*t){
 static int headless=-1;if(headless<0)headless=child_headless_profile();
 if(!headless)return SE_CS_LANE_FALLBACK;
 SeLanePeek64 peek={&child_queue,&child_player_delivering,&child_player_active,&child_window_phase,child_input,child_peek_pump64,se_native_sdl_player_focus,child_headless_no_input,child_headless_cursor,se_scaled_tickcount64,&child_guest_ticks,&main_guest_turn};
 return se_lane_peek_message64(c,t,&peek);
}
'''


def patch_parallel_all64(source):
    if MARKER in source:
        raise ValueError('all-v2 already applied; final transformation must run once')
    source = once(source, 'if(se_execution_setup(&guest_execution))abort();',
                  'if(se_execution_setup(&guest_execution))abort();se_execution_parallel_routes64(&guest_execution);')
    source = once(source, '#include "guest_threads.h"', '#include "guest_threads.h"\n#include "body_abi64.h"\n#include "lane_extra64.h"\n#include "lane_peek64.h"\n#include "lane_v3_64.h"')
    source = once(source, 'local.regions=only;local.region_count=2;',
                  'se_execution_private_view64(&local,only,2);')
    # Native dispatcher wrappers below own all-v2 brackets. Keep bil-v1 exact.
    source = once(source, 'int bracket=(turn&&turn->parallel&&target>=',
                  'int bracket=(turn&&turn->parallel&&!se_execution_parallel_all64(turn)&&target>=')
    # Immutable original entries must retain legacy RET-hint clearing. The
    # fresh cached-body refresh branch and loader/bundle hooks are also covered.
    source, legacy_count = re.subn(r'se_legacy_body_call64\(c,(se_f_[0-9a-f]+)\)',
                                  r'child_parallel_legacy64(c,\1)', source)
    if not legacy_count and __import__('os').environ.get('SE64_CLEAN_ROOM_DRIVER') != '1':
        raise ValueError('all-v2 requires final legacy-body transform')
    source, refresh_count = re.subn(r'\b(se_current_f_[0-9a-f]+)\(c\)',
                                   r'se_body_guest_invoke64(c,\1)', source)
    if re.search(r'\bse_f_[0-9a-f]+\(c\)', source):
        raise ValueError('unwrapped immutable guest entry')
    # Place the helper before any use, without replacing a guest function.
    helper = r'''
static int child_parallel_legacy64(SeCpu*c,SeBodyEntry64 entry){
 se_return_prediction_clear64(c);return se_body_guest_invoke64(c,entry);
}
'''
    # Driver-only hoists (absent in the synthetic generator samples of the contract generators; a missing anchor in the
    # real driver leaves the helper's `bridge_lock` / `child_rand_seeded64` undefined and fails the compile, i.e. closed).
    # rand: one per-thread seeding flag for the exclusive route and the lane (otherwise a lane/exclusive mix would reseed mid-sequence)
    rand_old='static _Thread_local int seeded;if(!seeded){seeded=1;se_rand_state64=platform_random.value;}'
    if rand_old in source:
        source = once(source, rand_old, 'if(!child_rand_seeded64){child_rand_seeded64=1;se_rand_state64=platform_random.value;}')
        source = once(source, 'static int child_rand_route(SeCpu*c,int seed){',
                      'static _Thread_local int child_rand_seeded64;\nstatic int child_rand_route(SeCpu*c,int seed){')
    # The native D3D11 bridge lock must be shared with the D3D11 lane (the unlocked Present path leaves the turn while lanes run).
    lock_old=' static pthread_mutex_t bridge_lock=PTHREAD_MUTEX_INITIALIZER;static uint64_t d3d11_ns,'
    if lock_old in source:
        source = once(source, lock_old, ' static uint64_t d3d11_ns,')
        source = once(source, 'static int child_d3d11_call(SeCpu*c,uint64_t target){',
                      'static pthread_mutex_t bridge_lock=PTHREAD_MUTEX_INITIALIZER;\nstatic int child_d3d11_call(SeCpu*c,uint64_t target){')
    source = once(source, 'static int dispatch(SeCpu*,uint64_t);',
                  helper+'static int dispatch(SeCpu*,uint64_t);')
    wrappers = []
    for name, signature in (('dispatch', 'SeCpu *c,uint64_t target'),
                            ('child_diagnostic_dispatch', 'SeCpu*c,uint64_t target')):
        anchor = 'static int '+name+'('+signature+'){' 
        source = once(source, anchor, 'static int '+name+'('+signature+');\nstatic int '+name+'_all_inner64('+signature+'){' )
        wrappers.append(r'''
static int NAME(SeCpu*c,uint64_t target){
 SeExecutionTurn*t=c?c->execution_context:NULL;
 if(!se_execution_parallel_all64(t))return NAME_all_inner64(c,target);
 if(child_after_strict_prefix&&t==&main_guest_turn&&se_execution_parallel_adopt64(c))return c->error=SE_TARGET;
 if(!t->parallel)return NAME_all_inner64(c,target);
 if(child_dispatch_armed&&target>=UINT64_C(0x7001000000)&&target<=UINT64_C(0x7001002fff)&&se_execution_lane_imports_enabled64()){
  int lane=se_execution_lane_dispatch64(c,t,target,&win,&events,&semaphores,child_time_scale());
  if(lane==SE_CS_LANE_FALLBACK)lane=se_lane_extra_dispatch64(c,t,target,&crt,child_time_scale());
  if(lane==SE_CS_LANE_FALLBACK&&target==UINT64_C(0x70010008a0))lane=child_peek_lane64(c,t);
  if(lane==SE_CS_LANE_FALLBACK&&(target==UINT64_C(0x70010007f0)||target==UINT64_C(0x70010007e0)))lane=child_dtls_lane64(c,t,target);
  if(lane==SE_CS_LANE_FALLBACK&&se_lane3_enabled64())lane=child_lane3_64(c,t,target);
  if(lane!=SE_CS_LANE_FALLBACK){if(se_lane_stats_enabled64())se_lane_stats_lane64(target);return lane;}
 }
 if(child_dispatch_armed&&se_execution_lane_imports_enabled64()&&se_execution_lane_pure_ok64(c,t)){
  /* CPU-local services: only the calling CPU's registers / own TEB are read. */
  if(target==UINT64_C(0x7001000390))return se_win_import(c,&win,SE_WIN_GET_ERROR);
  if(target==UINT64_C(0x7001000840))return child_startup_cold64(c,1);
  if(target==UINT64_C(0x7001000860))return child_startup_cold64(c,2);
 }
 if(child_dispatch_armed&&child_after_strict_prefix&&target>=UINT64_C(0x7005000000)&&target<UINT64_C(0x7006000000)&&se_execution_lane_imports_enabled64()&&se_lane_d3d11_enabled64()){
  int lane=child_d3d11_lane64(c,t,target);
  if(lane!=SE_CS_LANE_FALLBACK){if(se_lane_stats_enabled64())se_lane_stats_lane64(target);return lane;}
 }
 int acquired=!t->held;
 uint64_t st0=0,st1=0;int stats=acquired&&se_lane_stats_enabled64();
 if(stats)st0=se_lane_stats_now64();
 if(acquired&&se_execution_enter(t))return c->error=SE_TARGET;
 if(stats)st1=se_lane_stats_now64();
 se_execution_refresh(c,t);
 int provider=target>=UINT64_C(0x7000000000)&&target<UINT64_C(0x8000000000);
 if(provider&&t->import_depth==UINT_MAX){if(acquired){se_execution_leave(t);se_execution_epoch_resume64(t);}return c->error=SE_TARGET;}
 if(provider)++t->import_depth;
 int rc=NAME_all_inner64(c,target);
 if(provider)--t->import_depth;
 if(acquired){if(se_execution_leave(t))return c->error=SE_TARGET;se_execution_epoch_resume64(t);}
 if(stats)se_lane_stats_excl64(target,st0,st1,se_lane_stats_now64());
 return rc;
}
'''.replace('NAME', name))
    # A raw gate claim bypasses FIFO reservation/owner bookkeeping and cannot
    # safely be released by a newly parallel main CPU. Wider mode rejoins the
    # production admission queue; its embedding's external run deadline still
    # owns cancellation. Historical/default timed admission stays unchanged.
    raw='SE64_OS_MUTEX_TIMEDLOCK(&guest_execution.gate,&limit)'
    if raw not in source:
        raise ValueError('all-v2 requires the known native end-of-prefix gate claim')
    source=source.replace(raw,'(guest_execution.parallel_all_routes?se_execution_enter(&main_guest_turn):'+raw+')')
    # The historical end-of-diagnostic gate timedlock alone does not drain
    # guest lanes. Before reading peer snapshots, announce and drain the epoch.
    source = once(source, 'main_guest_turn.held=1;}',
                  'main_guest_turn.held=1;se_execution_epoch_exclusive64(&guest_execution);}')
    return source+'\n'+PEEK_HELPER+'\n'+MARKER+'\n'+''.join(wrappers)
