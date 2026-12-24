"""SE64_DISPATCH_FRONT build option: a driver-side front cache on dispatch().

Measured on the Tab S8 (root arm D1, input78d, in-world, 2026-11-11): 560 k driver
dispatches per second = 454 k per frame; the chain

    dispatch -> dispatch_all_inner64 -> dispatch_impl -> child_eh_dispatch_inner64
      -> [tail loop] dispatch -> dispatch_all_inner64 -> dispatch_impl
      -> child_eh_dispatch_inner64 -> 14 pre-route checks -> swap hook / 14k-case
         switch -> se_body_bundle_call64 -> se_body_guest_invoke64

is walked TWICE per guest transfer (the tail-pending loop of
child_eh_dispatch_inner64 re-enters dispatch()) and costs about 11 % of the whole
process although 71 % of the transfers end in the bundle route and most of the rest
in the post-prefix swap route - i.e. in one immutable `entry(c)` call each.

This option remembers, per guest target, the entry the unchanged routes invoked
(publication from se_body_bundle_call64 and se_postswap_try64, i.e. only what the
dispatcher really did, never a derived route) and serves the next dispatch of the
same target from the top of dispatch() when - and only when - every condition
holds under which the unchanged chain would have reached that same route without
any observable side effect on the way:

  * dispatch armed and strict prefix serialized (publication is also gated on it),
  * target below the provider/import band (0x7000000000): every provider, thunk,
    clock (time-query point) and audio-worker target keeps the unchanged chain,
  * not inside the unchanged tail-pending loop's inner pass (child_tail_inner64),
  * c->error == 0 (the bundle route refuses an errored CPU),
  * serial execution: no parallel-all process and no parallel turn (the unchanged
    dispatch() then calls dispatch_all_inner64 directly),
  * quiet prelude: child_dispatch_quiet64() (stop dump, script-input diag, cart
    pose, contention scopes, perf timing all disarmed) - the unchanged prelude then
    runs dispatch_impl and returns,
  * no process exit pending (the unchanged chain stops every guest thread at its
    next dispatch),
  * the outermost EH control boundary of this CPU exists (the unchanged
    se_eh_dispatch_enter64 then calls the inner dispatcher directly),
  * the per-dispatch XAudio mixer poll is a side-effect-free SE_OK (no proxy, or the
    dedicated mixer thread without a worker status),
  * the target is not one of the script-observer points (parsed from the driver's
    own child_script_observe guard; never published),
  * the run-time switch is on (default on; `se64.front` control file next to the
    live control file, content 0/1, polled by the reporter thread; env
    SE64_DISPATCH_FRONT=0 where the environment reaches the driver).

A hit then performs exactly the remaining steps of the unchanged chain: the
(idempotent) unhandled-filter adoption, c->rip = target, se_body_guest_invoke64(c,
entry), the quiet prelude's return processing of the inner pass, the tail-pending
loop (each continuation is served the same way or handed to the unchanged inner
pass), and the quiet prelude's return processing of the outer pass. What a hit does
NOT do is documented behaviour change of host-side bookkeeping only: the plain perf
counters see no dispatch/body_bundle increment for it (the front counts its own
hits and prints them), and the per-call runtime pin of se_body_bundle_call64 is not
re-evaluated (the module strings and exported records are immutable after load and
were verified when the entry was published).

FAIL CLOSED: the patch refuses to apply unless the dispatch chain text it mirrors is
exactly the audited one (dispatch() head, quiet prelude block, dispatch_impl, the
tail-pending line and every statement in front of the routes, by SHA-256). A new
per-dispatch hook therefore breaks the build until someone audits it and updates
PRE_ROUTE below (`python3 dispatch_front64.py --audit child-locale-driver.c`).

Unset/0 leaves the generated driver byte-identical.
"""
import hashlib
import os
import re
import sys

MARKER = '/* SE64_DISPATCH_FRONT64'
DEFINE = '#define SE64_DISPATCH_FRONT64 1 /* SE64_DISPATCH_FRONT64 build option */\n'

INNER_HEAD = 'static int child_eh_dispatch_inner64(SeCpu *c,uint64_t target){\n'
ROUTE_MARKS = ('\n /* postprefix swap:', 'switch(target){')
TAIL_OLD = ('    {static __thread int tail_inner;if(!tail_inner){int tail_rc;do{tail_inner=1;'
            'tail_rc=dispatch(c,target);tail_inner=0;target=c->rip;}while(tail_rc==SE_TAIL_PENDING&&!SE_HOST_RETURN_MARKER64(target));'
            'return tail_rc;}tail_inner=0;}')
TAIL_NEW = ('    {if(!child_tail_inner64){int tail_rc;do{child_tail_inner64=1;'
            'tail_rc=dispatch(c,target);child_tail_inner64=0;target=c->rip;}while(tail_rc==SE_TAIL_PENDING&&!SE_HOST_RETURN_MARKER64(target));'
            'return tail_rc;}child_tail_inner64=0;}')

# Every statement of child_eh_dispatch_inner64 in front of the routes, audited
# 2026-11-11 against the input78c/78d driver text: (required line prefix, why a
# front hit may skip it for a published target below 0x7000000000).
PRE_ROUTE_WHY = (
    ('if(se_process_exit_pending64(&child_crt_exit))return c->error=SE_PROCESS_EXIT;',
     'front requires no pending process exit'),
    ('{static __thread int tail_inner;',
     'the tail-pending loop: rewritten to the file-scope flag, mirrored by the front loop'),
    ('if(se_time_query_point64(c,child_after_strict_prefix,target))return c->error;',
     'acts on clock import thunks only (se_time_query_target64: all >= 0x7000000000)'),
    ('child_script_observe(c,target);',
     'acts on the script-observer points only; those targets are never published'),
    ('if(child_dispatch_armed&&target==SE_XAUDIO_WORKER64)return se_xaudio_mixer_worker64',
     'worker target 0x7014000000; perf count replaced by the front counter; mixer poll '
     'required to be a side-effect-free SE_OK'),
    ('if(se_xaudio27_is_thunk64(target))return child_audio_call(c,target);', 'thunk band 0x7009...'),
    ('if(target>=UINT64_C(0x7006000000)&&target<UINT64_C(0x7006004000))return child_dxgi_call', 'provider band'),
    ('if(target>=UINT64_C(0x7008000000)&&target<UINT64_C(0x7008001200))return child_input_call', 'provider band'),
    ('if(target==UINT64_C(0x70010014b0))return child_dispatch_armed?se_eh_uncaught_exception_import64', 'import thunk'),
    ('if((target>=UINT64_C(0x7001001000)&&target<UINT64_C(0x7001001640))||(target>=SE_MSVCP64_VTHUNK', 'msvcp bands 0x7001.../0x7f41...'),
    ('if((target>=SE_D3D11_GUEST_THUNKS&&target-SE_D3D11_GUEST_THUNKS<SE_D3D11_GUEST_THUNK_BANK_BYTES)', 'd3d11 bands 0x7005.../0x700a...'),
    ('if(child_after_strict_prefix){if(child_redist_has_thunk_cold64(target))return child_redist_jump(c,target);}',
     'redist import thunks (static switch over 0x70010023.. thunks)'),
    ('if(child_after_strict_prefix&&(target==UINT64_C(0x70010003b0)||target==UINT64_C(0x7001000110)', 'clock import thunks'),
    ('if(se_istream_is_thunk64(target))return child_istream_call(c,target);', 'dispatch-only band 0x7f43...'),
    ('if(se_wic_is_thunk64(target))return child_wic_call64(c,target);', 'dispatch-only band 0x7f45...'),
)
# sha256 (first 32 hex) of the exact audited lines, same order as PRE_ROUTE_WHY.
PRE_ROUTE_SHA = (
    '7dd07dfea5362efe58fd10d93ea30314',  # exit pending
    '3527b6298938078cab6c6284f0811fd4',  # tail-pending loop (stops at a host call's sentinel)
    '102233e09540b26587aeb01365491de2',  # time query point
    'b9b35ce1f66510c09507cf4704540597',  # script observe
    '995edab54eedc48978287015c51622e7',  # audio worker target, perf count, mixer poll
    'f834cd81c33c6b8492bbf419044d21f1',  # xaudio thunks
    '9ec973cdcc469312491ef8f3d8c7938e',  # dxgi band
    'dfcad127af18a318b37aee13c61936c6',  # input band
    '682e0eba0b4de65af4ce037c1305fec9',  # uncaught_exception thunk
    '7ee9f29b42facfd97a0ba3210ca4e806',  # msvcp bands
    'f1f3c90d6d875cc0d4ee5541e302dfdd',  # d3d11 bands
    '1c1323d30632bec755a4cade9fb9a52e',  # redist thunks
    '22b154e2047ec8c816b28a332f9c6ae0',  # clock thunks
    'cf4d4e8bc68a2e6615a54a4d9a0bb1f8',  # istream band
    '4a05dc3d4f1b42dd0ce9552173e20486',  # wic band
)

DISPATCH_HEAD = ('static int dispatch(SeCpu*c,uint64_t target){\n')
DISPATCH_THUNK = (' {int fast_result;if(child_fast_thunk64(c,target,&fast_result))return fast_result;}\n')
DISPATCH_SERIAL = (' SeExecutionTurn*t=c?c->execution_context:NULL;\n'
                   ' if(!se_execution_parallel_all64(t))return dispatch_all_inner64(c,target);\n')
QUIET_BLOCK = (' if(__builtin_expect(!(qturn&&qturn->parallel)&&child_dispatch_quiet64(),1)){\n'
               '  int qrc=dispatch_impl(c,target);\n'
               '  if(__builtin_expect(!qrc&&!c->error,1))return 0;\n'
               '  if(child_dispatch_armed&&qrc==SE_PROCESS_EXIT)return se_process_host_finish64(&child_crt_exit,qrc);\n'
               '  return child_stop_result64(c,target,qrc,NULL);\n'
               ' }\n')
IMPL = ('static int child_eh_dispatch_inner64(SeCpu*,uint64_t);\n'
        'static int dispatch_impl(SeCpu *c,uint64_t target){\n'
        '    if(!child_dispatch_armed)return child_eh_dispatch_inner64(c,target);\n'
        '    child_eh_adopt_filter64();\n'
        '    return se_eh_dispatch_enter64(c,target,child_eh_dispatch_inner64);\n'
        '}\n')
SCRIPT_HEAD = ('static void child_script_observe(SeCpu*c,uint64_t target){\n'
               ' if(!child_after_strict_prefix)return;\n'
               ' /* Fast target guard precedes the snapshot and env initialization. */\n')
SCRIPT_GUARD = re.compile(r' if\((target!=UINT64_C\(0x[0-9a-f]+\)(?:&&target!=UINT64_C\(0x[0-9a-f]+\))*)\)return;\n')
ARMED = 'child_dispatch_armed=getenv("SE64_CHILD_DISPATCH")!=NULL;'
BUNDLE_ROUTE = 'se_body_bundle_call64(&child_parallel_hot_bundles64[0],c,target,'
# Static dispatch cases of driver-resident bodies (third route, device arm E3):
LEGACY_DEF = ('static int child_parallel_legacy64(SeCpu*c,SeBodyEntry64 entry){\n'
              ' se_return_prediction_clear64(c);return se_body_guest_invoke64(c,entry);\n'
              '}\n')
CASE_PLAIN = re.compile(r'^case UINT64_C\((0x[0-9a-f]+)\):return child_dispatch_armed&&child_after_strict_prefix'
                        r'\?se_body_guest_invoke64\(c,se_current_f_([0-9a-f]+)\):'
                        r'child_parallel_legacy64\(c,se_f_([0-9a-f]+)\);$', re.M)
CASE_LEGACY = re.compile(r'^case UINT64_C\((0x[0-9a-f]+)\):return child_parallel_legacy64\(c,se_f_([0-9a-f]+)\);$', re.M)
SWITCH_END = '    default:{\n int bundle_enabled=0;'
MIXER_POLL = ('if(child_dispatch_armed){SeExecutionTurn*audio_turn=c->execution_context;'
              'if(audio_turn&&audio_turn->held&&child_audio_proxy){int audio_rc='
              'se_xaudio_mixer_dispatch64(c,&child_audio_mixer64);if(audio_rc)return audio_rc;}}')

# ---- emitted C ---------------------------------------------------------------
EARLY = r'''/* SE64_DISPATCH_FRONT64 (build option, dispatch_front64.py): publication table of
 * the front cache. Declared in front of the dispatch chain; the routes publish
 * through body_bundle64.h / postprefix_swap64.h (both behind the same define). */
#define SE64_FRONT_BITS64 14
#define SE64_FRONT_SLOTS64 (1u<<SE64_FRONT_BITS64)
#define SE64_FRONT_WAYS64 4u   /* a target lives in one of 4 consecutive slots */
/* What the unchanged route does around the invoke of a published entry: */
enum{SE64_FRONT_K_ROUTE=1,   /* bundle route / post-prefix swap: c->rip=target; invoke */
     SE64_FRONT_K_PLAIN,     /* static case of a refreshed driver-resident body: invoke */
     SE64_FRONT_K_LEGACY,    /* static case through child_parallel_legacy64: clear the
                              * return predictions; invoke */
     SE64_FRONT_K_COUNT};
typedef struct{uint32_t seq;uint32_t kind;uint64_t target;SeBodyEntry64 entry;}SeFrontSlot64;
static SeFrontSlot64 se64_front_table64[SE64_FRONT_SLOTS64];
enum{SE64_FRONT_M_IMPORT,SE64_FRONT_M_DISABLED,SE64_FRONT_M_UNARMED,SE64_FRONT_M_TAIL,
     SE64_FRONT_M_ERROR,SE64_FRONT_M_PARALLEL,SE64_FRONT_M_NOTQUIET,SE64_FRONT_M_EXIT,
     SE64_FRONT_M_NOBOUNDARY,SE64_FRONT_M_AUDIO,SE64_FRONT_M_UNPUBLISHED,SE64_FRONT_M_COUNT};
typedef struct{
 uint64_t hits;                 /* transfers served from the table (first target of a dispatch) */
 uint64_t cont_hits;            /* tail-pending continuations served from the table */
 uint64_t cont_slow;            /* continuations handed to the unchanged inner pass */
 uint64_t nonzero;              /* served transfers that ended with a status/error */
 uint64_t miss[SE64_FRONT_M_COUNT];
 uint64_t served[SE64_FRONT_K_COUNT];   /* invocations by kind (first targets + continuations) */
 uint64_t publish,evict,busy,excluded;
}SeFrontStats64;
static SeFrontStats64 se64_front_stats64;
/* Diagnostic counters: plain load/add/store. Guest threads are serialized by the
 * execution turn whenever the front may hit, so the tally is exact there; a lost
 * update under real concurrency only affects this report. */
#define SE64_FRONT_COUNT64(field) __atomic_store_n(&se64_front_stats64.field,\
 __atomic_load_n(&se64_front_stats64.field,__ATOMIC_RELAXED)+1u,__ATOMIC_RELAXED)
static int se64_front_enabled64=1;
/* The unchanged tail-pending loop's "inner pass" flag, moved to file scope so
 * the front can decline inside that pass (child_eh_dispatch_inner64 below). */
static __thread int child_tail_inner64;
/* started at dispatch arming (far above its definition next to dispatch()) */
static void se64_front_report_start64(void);
static inline unsigned se64_front_index64(uint64_t target){
 return (unsigned)((target*UINT64_C(0x9e3779b97f4a7c15))>>(64-SE64_FRONT_BITS64));
}
/* Script-observer points (child_script_observe's own target guard): the
 * unchanged chain observes these on every dispatch, so they are never served. */
static inline int se64_front_excluded64(uint64_t target){
 return EXCLUDED_EXPR;
}
/* Called by a route immediately before it invokes `entry` for `target`.
 * Writers exclude each other on the slot sequence (a lost race skips the
 * publication: the table is only a cache); readers validate the sequence. */
static void se64_front_publish_kind64(uint64_t target,SeBodyEntry64 entry,uint32_t kind){
 if(!entry||target>=UINT64_C(0x7000000000))return;
 if(!child_dispatch_armed||!child_after_strict_prefix)return;
 if(se64_front_excluded64(target)){SE64_FRONT_COUNT64(excluded);return;}
 unsigned base=se64_front_index64(target);
 SeFrontSlot64*s=NULL;int evict=0;
 for(unsigned w=0;w<SE64_FRONT_WAYS64;++w){
  SeFrontSlot64*q=&se64_front_table64[(base+w)&(SE64_FRONT_SLOTS64-1u)];
  uint64_t seen=__atomic_load_n(&q->target,__ATOMIC_RELAXED);
  if(seen==target){
   if(__atomic_load_n(&q->entry,__ATOMIC_RELAXED)==entry&&
      __atomic_load_n(&q->kind,__ATOMIC_RELAXED)==kind)return;   /* current */
   s=q;break;
  }
  if(!seen&&!s)s=q;
 }
 if(!s){
  /* all ways hold other targets: replace one, rotating so no way starves */
  static unsigned victim;
  unsigned v=__atomic_load_n(&victim,__ATOMIC_RELAXED);
  __atomic_store_n(&victim,v+1u,__ATOMIC_RELAXED);
  s=&se64_front_table64[(base+v%SE64_FRONT_WAYS64)&(SE64_FRONT_SLOTS64-1u)];evict=1;
 }
 uint32_t a=__atomic_load_n(&s->seq,__ATOMIC_ACQUIRE);
 if((a&1u)||!__atomic_compare_exchange_n(&s->seq,&a,a+1u,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED)){
  SE64_FRONT_COUNT64(busy);return;}
 __atomic_store_n(&s->target,target,__ATOMIC_RELAXED);
 __atomic_store_n(&s->entry,entry,__ATOMIC_RELAXED);
 __atomic_store_n(&s->kind,kind,__ATOMIC_RELAXED);
 __atomic_store_n(&s->seq,a+2u,__ATOMIC_RELEASE);
 SE64_FRONT_COUNT64(publish);
 if(evict)SE64_FRONT_COUNT64(evict);
}
/* the bundle route and the post-prefix swap route (body_bundle64.h, postprefix_swap64.h) */
static void se64_front_publish64(uint64_t target,SeBodyEntry64 entry){
 se64_front_publish_kind64(target,entry,SE64_FRONT_K_ROUTE);
}
'''

LATE = r'''/* SE64_DISPATCH_FRONT64 (build option, dispatch_front64.py): the front itself.
 * Every condition and every step is the unchanged chain's own (see the module
 * text); a declined dispatch takes the unchanged chain untouched. */
static inline __attribute__((always_inline)) int se64_front_ready64(SeCpu*c,uint64_t target,
                                              SeBodyEntry64*entry,uint32_t*kind,unsigned*why){
 if(target>=UINT64_C(0x7000000000)){*why=SE64_FRONT_M_IMPORT;return 0;}
 if(!__atomic_load_n(&se64_front_enabled64,__ATOMIC_RELAXED)){*why=SE64_FRONT_M_DISABLED;return 0;}
 if(!child_dispatch_armed||!child_after_strict_prefix){*why=SE64_FRONT_M_UNARMED;return 0;}
 if(child_tail_inner64){*why=SE64_FRONT_M_TAIL;return 0;}
 if(c->error){*why=SE64_FRONT_M_ERROR;return 0;}
 SeExecutionTurn*t=(SeExecutionTurn*)c->execution_context;
 if(!t||se_execution_parallel_all64(t)||t->parallel){*why=SE64_FRONT_M_PARALLEL;return 0;}
 if(!child_dispatch_quiet64()){*why=SE64_FRONT_M_NOTQUIET;return 0;}
 if(se_process_exit_pending64(&child_crt_exit)){*why=SE64_FRONT_M_EXIT;return 0;}
 if(!se_eh_boundary64||se_eh_boundary64->cpu!=c){*why=SE64_FRONT_M_NOBOUNDARY;return 0;}
 /* se_xaudio_mixer_dispatch64 must be the side-effect-free SE_OK it is with the
  * dedicated mixer thread (or without a proxy / without the held turn). */
 if(t->held&&child_audio_proxy&&
    !(child_audio_mixer64.dedicated&&!child_audio_mixer64.worker_status)){*why=SE64_FRONT_M_AUDIO;return 0;}
 unsigned base=se64_front_index64(target);
 for(unsigned w=0;w<SE64_FRONT_WAYS64;++w){
  SeFrontSlot64*s=&se64_front_table64[(base+w)&(SE64_FRONT_SLOTS64-1u)];
  uint32_t a=__atomic_load_n(&s->seq,__ATOMIC_ACQUIRE);
  uint64_t seen=__atomic_load_n(&s->target,__ATOMIC_ACQUIRE);
  if(seen!=target)continue;
  SeBodyEntry64 e=__atomic_load_n(&s->entry,__ATOMIC_ACQUIRE);
  uint32_t k=__atomic_load_n(&s->kind,__ATOMIC_ACQUIRE);
  if((a&1u)||__atomic_load_n(&s->seq,__ATOMIC_ACQUIRE)!=a||!e)break;   /* publish in flight */
  *entry=e;*kind=k;return 1;
 }
 *why=SE64_FRONT_M_UNPUBLISHED;return 0;
}
static int se64_front_serve64(SeCpu*c,uint64_t original,SeBodyEntry64 entry,uint32_t kind){
 uint64_t target=original;int r2;
 for(;;){
  if(entry){
   /* dispatch_impl's adoption, then the route itself, exactly as published */
   child_eh_adopt_filter64();
   SE64_FRONT_COUNT64(served[kind]);
   if(kind==SE64_FRONT_K_ROUTE)c->rip=target;
   else if(kind==SE64_FRONT_K_LEGACY)se_return_prediction_clear64(c);
   int rc=se_body_guest_invoke64(c,entry);
   /* the inner pass' quiet-prelude return processing */
   if(__builtin_expect(!rc&&!c->error,1))r2=0;
   else{
    SE64_FRONT_COUNT64(nonzero);
    if(child_dispatch_armed&&rc==SE_PROCESS_EXIT)r2=se_process_host_finish64(&child_crt_exit,rc);
    else r2=child_stop_result64(c,target,rc,NULL);
   }
  }else{
   /* a continuation the front may not serve: the unchanged inner pass */
   child_tail_inner64=1;r2=dispatch(c,target);child_tail_inner64=0;
  }
  if(r2!=SE_TAIL_PENDING)break;
  target=c->rip;
  if(SE_HOST_RETURN_MARKER64(target))break; /* a host call's sentinel: its owner takes the miss */
  unsigned why;
  if(se64_front_ready64(c,target,&entry,&kind,&why))SE64_FRONT_COUNT64(cont_hits);
  else{entry=NULL;SE64_FRONT_COUNT64(cont_slow);}
 }
 /* the outer pass' quiet-prelude return processing */
 if(__builtin_expect(!r2&&!c->error,1))return 0;
 if(child_dispatch_armed&&r2==SE_PROCESS_EXIT)return se_process_host_finish64(&child_crt_exit,r2);
 return child_stop_result64(c,original,r2,NULL);
}
static inline __attribute__((always_inline)) int se64_front_try64(SeCpu*c,uint64_t target,int*out){
 SeBodyEntry64 entry;uint32_t kind;unsigned why;
 if(!se64_front_ready64(c,target,&entry,&kind,&why)){SE64_FRONT_COUNT64(miss[why]);return 0;}
 SE64_FRONT_COUNT64(hits);
 *out=se64_front_serve64(c,target,entry,kind);
 return 1;
}
static void se64_front_line64(FILE*out){
 SeFrontStats64 s=se64_front_stats64;
 fprintf(out,"se64_front64 line enabled=%d hits=%llu cont_hits=%llu cont_slow=%llu nonzero=%llu "
  "served_route=%llu served_plain=%llu served_legacy=%llu "
  "publish=%llu evict=%llu busy=%llu excluded=%llu miss_import=%llu miss_disabled=%llu "
  "miss_unarmed=%llu miss_tail=%llu miss_error=%llu miss_parallel=%llu miss_notquiet=%llu "
  "miss_exit=%llu miss_noboundary=%llu miss_audio=%llu miss_unpublished=%llu\n",
  __atomic_load_n(&se64_front_enabled64,__ATOMIC_RELAXED),
  (unsigned long long)s.hits,(unsigned long long)s.cont_hits,(unsigned long long)s.cont_slow,
  (unsigned long long)s.nonzero,(unsigned long long)s.served[SE64_FRONT_K_ROUTE],
  (unsigned long long)s.served[SE64_FRONT_K_PLAIN],(unsigned long long)s.served[SE64_FRONT_K_LEGACY],
  (unsigned long long)s.publish,(unsigned long long)s.evict,
  (unsigned long long)s.busy,(unsigned long long)s.excluded,
  (unsigned long long)s.miss[SE64_FRONT_M_IMPORT],(unsigned long long)s.miss[SE64_FRONT_M_DISABLED],
  (unsigned long long)s.miss[SE64_FRONT_M_UNARMED],(unsigned long long)s.miss[SE64_FRONT_M_TAIL],
  (unsigned long long)s.miss[SE64_FRONT_M_ERROR],(unsigned long long)s.miss[SE64_FRONT_M_PARALLEL],
  (unsigned long long)s.miss[SE64_FRONT_M_NOTQUIET],(unsigned long long)s.miss[SE64_FRONT_M_EXIT],
  (unsigned long long)s.miss[SE64_FRONT_M_NOBOUNDARY],(unsigned long long)s.miss[SE64_FRONT_M_AUDIO],
  (unsigned long long)s.miss[SE64_FRONT_M_UNPUBLISHED]);
}
/* Run-time switch for same-session A/B on the device: a file `se64.front` next to
 * the live control file(s), first character 0 or 1. Absent file = keep. */
static void se64_front_control_poll64(void){
 static const char*const names[2]={"SE64_LIVECTL_FILE","SE64_LIVECTL_FILE_ALT"};
 for(unsigned i=0;i<2;++i){
  const char*p=getenv(names[i]);
  size_t n=p?strlen(p):0;
  if(n<8||n>480||strcmp(p+n-8,"se64.ctl"))continue;
  char path[512];memcpy(path,p,n-8);memcpy(path+n-8,"se64.front",11);
  FILE*f=fopen(path,"r");if(!f)continue;
  int ch=fgetc(f);fclose(f);
  if(ch!='0'&&ch!='1')continue;
  int v=ch=='1';
  if(__atomic_exchange_n(&se64_front_enabled64,v,__ATOMIC_RELAXED)!=v)
   fprintf(stderr,"se64_front64 control enabled=%d file=%s\n",v,path);
  return;
 }
}
static void*se64_front_thread64(void*arg){
 (void)arg;
 {const char*e=getenv("SE64_DISPATCH_FRONT");
  if(e&&e[0]=='0'&&!e[1])__atomic_store_n(&se64_front_enabled64,0,__ATOMIC_RELAXED);}
 se64_front_control_poll64();
 se64_front_line64(stderr);
 for(;;){
  struct timespec ts;ts.tv_sec=15;ts.tv_nsec=0;
  while(nanosleep(&ts,&ts)==-1&&errno==EINTR){}
  se64_front_control_poll64();
  se64_front_line64(stderr);
 }
 return 0;
}
static void se64_front_report_start64(void){
 static int started=0;
 if(__atomic_exchange_n(&started,1,__ATOMIC_ACQ_REL))return;
 pthread_t thread;
 if(pthread_create(&thread,0,se64_front_thread64,0)==0)pthread_detach(thread);
}
'''

TRY = ' {int front_rc;if(se64_front_try64(c,target,&front_rc))return front_rc;} /* SE64_DISPATCH_FRONT64 */\n'


def line_sha(line):
    return hashlib.sha256(line.encode()).hexdigest()[:32]


def pre_route_lines(driver):
    """The exact statements of child_eh_dispatch_inner64 in front of the routes."""
    if driver.count(INNER_HEAD) != 1:
        raise ValueError('unique child_eh_dispatch_inner64 definition required')
    start = driver.index(INNER_HEAD) + len(INNER_HEAD)
    ends = [driver.find(mark, start) for mark in ROUTE_MARKS]
    ends = [e for e in ends if e > 0]
    if not ends:
        raise ValueError('dispatch routes not found behind child_eh_dispatch_inner64')
    return [line for line in driver[start:min(ends)].split('\n') if line.strip()]


def audit(driver):
    """Refuse any pre-route statement that was not audited (fail closed)."""
    lines = pre_route_lines(driver)
    if len(lines) != len(PRE_ROUTE_WHY) or len(PRE_ROUTE_SHA) != len(PRE_ROUTE_WHY):
        raise ValueError('dispatch front: %d pre-route statements, %d audited - re-audit '
                         '(python3 dispatch_front64.py --audit <driver.c>)' % (len(lines), len(PRE_ROUTE_WHY)))
    for line, (prefix, _why), sha in zip(lines, PRE_ROUTE_WHY, PRE_ROUTE_SHA):
        if not line.strip().startswith(prefix) or line_sha(line) != sha:
            raise ValueError('dispatch front: unaudited pre-route statement: ' + line.strip()[:120])
    return lines


def excluded_targets(driver):
    if driver.count(SCRIPT_HEAD) != 1:
        raise ValueError('unique child_script_observe guard required')
    at = driver.index(SCRIPT_HEAD) + len(SCRIPT_HEAD)
    match = SCRIPT_GUARD.match(driver, at)
    if not match:
        raise ValueError('child_script_observe target guard changed; re-audit the dispatch front')
    targets = re.findall(r'UINT64_C\((0x[0-9a-f]+)\)', match.group(1))
    if not targets or any(int(t, 16) >= 0x7000000000 for t in targets):
        raise ValueError('script-observer targets unexpected')
    return targets


def blocks(targets):
    expr = '||'.join('target==UINT64_C(%s)' % t for t in targets)
    if EARLY.count('EXCLUDED_EXPR') != 1:
        raise ValueError('front template drift')
    return EARLY.replace('EXCLUDED_EXPR', expr), LATE


def publish_static_cases(driver):
    """Publication in the static cases of driver-resident bodies (same switch only).

    `case T:return armed&&after_prefix?se_body_guest_invoke64(c,se_current_f_T):legacy(c,se_f_T);`
    publishes (T, se_current_f_T, PLAIN): after the prefix that case invokes exactly that
    entry without touching rip. `case T:return child_parallel_legacy64(c,se_f_T);`
    publishes (T, se_f_T, LEGACY): clear the return predictions, invoke. The publisher
    itself is gated on armed + after prefix, so nothing is published for the other arm.
    """
    start = driver.index(INNER_HEAD)
    begin = driver.index('switch(target){', start)
    if driver.count(SWITCH_END) != 1:
        raise ValueError('dispatch front: unique default-route anchor required')
    end = driver.index(SWITCH_END, begin)
    region = driver[begin:end]
    counts = {'plain': 0, 'legacy': 0}

    def plain(match):
        target = int(match.group(1), 16)
        if int(match.group(2), 16) != target or int(match.group(3), 16) != target:
            raise ValueError('static case names another body: ' + match.group(0)[:100])
        counts['plain'] += 1
        text = match.group(0)
        at = text.index(':return ') + 1
        return (text[:at] + 'se64_front_publish_kind64(target,se_current_f_%s,SE64_FRONT_K_PLAIN);'
                % match.group(2) + text[at:])

    def legacy(match):
        target = int(match.group(1), 16)
        if int(match.group(2), 16) != target:
            raise ValueError('static case names another body: ' + match.group(0)[:100])
        counts['legacy'] += 1
        text = match.group(0)
        at = text.index(':return ') + 1
        return (text[:at] + 'se64_front_publish_kind64(target,se_f_%s,SE64_FRONT_K_LEGACY);'
                % match.group(2) + text[at:])

    region = CASE_PLAIN.sub(plain, region)
    region = CASE_LEGACY.sub(legacy, region)
    if counts['plain'] or counts['legacy']:
        if driver.count(LEGACY_DEF) != 1:
            raise ValueError('dispatch front: child_parallel_legacy64 changed; re-audit the static cases')
    return driver[:begin] + region + driver[end:], counts


def _once(text, old, new, what):
    if text.count(old) != 1:
        raise ValueError('dispatch front: unique %s anchor required (found %d)' % (what, text.count(old)))
    return text.replace(old, new, 1)


def patch_dispatch_front64(driver, enabled=None):
    """Insert the front cache. Returns (text, metadata or None)."""
    if enabled is None:
        enabled = os.environ.get('SE64_DISPATCH_FRONT') == '1'
    if not enabled:
        return driver, None
    if MARKER in driver:
        raise ValueError('dispatch front already applied')
    # The chain the front mirrors must be exactly the audited one.
    for text, what in ((QUIET_BLOCK, 'quiet prelude block (needs SE64_QUIET_PRELUDE=1)'),
                       (IMPL, 'dispatch_impl'), (TAIL_OLD, 'tail-pending loop'),
                       (DISPATCH_HEAD, 'dispatch() definition'), (ARMED, 'dispatch-arming'),
                       (BUNDLE_ROUTE, 'bundle route'), (MIXER_POLL, 'mixer poll')):
        if driver.count(text) != 1:
            raise ValueError('dispatch front: unique %s anchor required (found %d)' % (what, driver.count(text)))
    head = driver.index(DISPATCH_HEAD) + len(DISPATCH_HEAD)
    rest = driver[head:]
    if rest.startswith(DISPATCH_THUNK):
        rest = rest[len(DISPATCH_THUNK):]
    if not rest.startswith(DISPATCH_SERIAL):
        raise ValueError('dispatch front: dispatch() serial branch changed; re-audit')
    for symbol in ('child_dispatch_quiet64', 'se_eh_boundary64', 'child_audio_proxy',
                   'child_audio_mixer64', 'child_crt_exit', 'child_stop_result64',
                   'se_process_host_finish64', 'child_after_strict_prefix'):
        if symbol not in driver and symbol != 'se_eh_boundary64':
            raise ValueError('driver lacks ' + symbol)
    lines = audit(driver)
    targets = excluded_targets(driver)
    early, late = blocks(targets)
    # 1. the tail-pending flag moves to file scope (same statement otherwise)
    driver = _once(driver, TAIL_OLD, TAIL_NEW, 'tail-pending loop')
    # 2. table + publisher in front of the dispatch chain
    driver = _once(driver, IMPL, early + IMPL, 'dispatch_impl')
    # 3. the front in front of dispatch(), consulted first
    driver = _once(driver, DISPATCH_HEAD, late + DISPATCH_HEAD + TRY, 'dispatch() definition')
    # 3b. the static cases of driver-resident bodies publish too (third route)
    driver, static_cases = publish_static_cases(driver)
    # 4. the unconditional 15 s report + control poll starts at dispatch arming
    driver = _once(driver, ARMED, ARMED + 'se64_front_report_start64();', 'dispatch-arming')
    # The emitted text uses stdio/pthread/nanosleep/errno/string/getenv: the
    # driver already includes them (feature-test macros stay where they are).
    for header in ('<stdio.h>', '<pthread.h>', '<time.h>', '<errno.h>', '<string.h>', '<stdlib.h>'):
        if '#include ' + header not in driver:
            raise ValueError('dispatch front: driver lacks #include ' + header)
    driver = DEFINE + driver
    return driver, {
        'build_option': 'SE64_DISPATCH_FRONT=1',
        'table_slots': 1 << 14,
        'table_ways': 4,
        'static_cases_published': static_cases,
        'excluded_targets': targets,
        'audited_pre_route_statements': len(lines),
        'publication': 'se_body_bundle_call64, se_postswap_try64 (kind ROUTE: rip=target, invoke) and '
                       'the static cases of driver-resident bodies (kind PLAIN: invoke; kind LEGACY: '
                       'clear return predictions, invoke), immediately before the unchanged invoke, '
                       'armed + after strict prefix only',
        'conditions': 'target < 0x7000000000, run-time switch, armed + after prefix, not in the '
                      'tail-pending inner pass, no CPU error, serial turn, quiet prelude, no process '
                      'exit pending, EH boundary of this CPU, side-effect-free mixer poll, published',
        'runtime_switch': 'se64.front next to the live control file (0/1), env SE64_DISPATCH_FRONT=0; default on',
        'report': 'se64_front64 line every 15 s (first line at dispatch arming)',
        'not_done_on_a_hit': 'perf dispatch/body counters (front counts its own hits), per-call '
                             'bundle runtime pin (verified at publication, immutable module)',
    }


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--audit':
        text = open(sys.argv[2]).read()
        for line in pre_route_lines(text):
            print("    '%s',  # %s" % (line_sha(line), line.strip()[:70]))
        print('excluded', excluded_targets(text))
    else:
        raise SystemExit('usage: dispatch_front64.py --audit <child-locale-driver.c>')
