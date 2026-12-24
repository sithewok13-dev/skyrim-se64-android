#!/usr/bin/env python3
"""R21 se64-glm-ntbridge1: derive the NT bridge-direct driver from a PRIVATE d3dtf-patched NT driver text
(the nt/v1 pipeline output AFTER tools/se64/d3dtf_driver_patch64.py; derive both like
.work/agents/se64-nt/tmp/mkdriver-c5.py or the ntbridge mkdriver-b1.py). Exact anchors, fail closed.

Opt-in generator flag --bridge-direct: generated NT icall/itail sites whose runtime target lies in a
D3D11/DXGI bridge thunk bank call ONE driver entry instead of nt_se_call64/nt_tail_dispatch64 +
C->dispatch. Default (no --bridge-direct library): the entry is never called - every inserted
statement is either the dormant entry pair, the arming-time handoff (one dlopen of the ALREADY loaded
library + dlsym + a pointer store, exactly the import-table handoff pattern), or value-identical;
with an older library (no se64_nt_set_bridge_call64 symbol) the handoff installs nothing and logs
nothing. Behaviour byte-identical.

  1. The entry pair right before the FIRST dispatcher (after the d3dtf route, which it calls
     verbatim through se64_bridge_tf_gate64/se64_bridge_tf_route64):
       se64_ntbridge_serve64     - gate+route; SE_NTBRIDGE_FALLBACK64 = "not served".
       se64_ntbridge_se_call64   - runtime.h se_call VERBATIM with the first dispatch replaced by
                                   the serve (same #ifdef SE64_TAIL_TRAMPOLINE tail loop).
       se64_ntbridge_tail64      - native_tier_rt64.c nt_tail_dispatch64 VERBATIM with the first
                                   dispatch replaced by the serve.
       se64_nt_bridge_entry64    - the exported shape (c,target,resume,rsp0): resume!=0 -> call
                                   protocol, resume==0 -> static-tail protocol (rsp0).
     The entry calls the driver's own se64_nt_callout_enter64/_leave64 directly (the same functions
     the library's turn hooks resolve to: nest bookkeeping, '2b' burst skip/re-take, turn acquire,
     ntdiag callout stamps, cosite census - identical accounting), then the exact stack/prediction
     protocol, then the dispatcher's bridge route semantics. Not served -> C->dispatch from the same
     bracket point: the unchanged generic chain (front, lanes, provider bracket, eh-inner prelude
     with its census stamps, child_d3d11_call) - byte-identical, including for every declined
     class-B Map/Unmap and for 'b' off.
  2. The arming-time handoff beside se64_import_handoff64: dlopen the native library (the same
     handle se64_nt_arm64 holds), dlsym se64_nt_set_bridge_call64, install the entry. Env opt-out
     SE64_NT_BRIDGE_CALL=0 keeps every site on the generic chain (run A/B without rebuild).

  ntbridge_driver_patch64.py DRIVER_IN.c --output DRIVER_OUT.c
"""
import argparse, hashlib

def once(text, old, new):
    n = text.count(old)
    if n != 1:
        raise ValueError(f'anchor count {n} != 1: {old[:90]!r}')
    return text.replace(old, new, 1)

# the "not served" marker: native_tier64.h SE_NTBRIDGE_FALLBACK64 (never a guest-visible status)
FALLBACK = '#define SE_NTBRIDGE_FALLBACK64 (-2147483647-1)'

ENTRY = r'''
/* ---- R21 se64-glm-ntbridge1: NT bridge-bank direct entry (generator --bridge-direct) ----
 * Generated NT icall/itail sites whose runtime target lies in a D3D11/DXGI bridge thunk bank call
 * this ONE driver entry (handed to the native library at arming, exactly like the import table)
 * instead of nt_se_call64/nt_tail_dispatch64 + C->dispatch. Protocol: the EXACT call-out bracket
 * (se64_nt_callout_enter64/_leave64 - the same functions the library's turn hooks resolve to,
 * called directly: nest bookkeeping, the '2b' burst skip/re-take, turn acquire, the ntdiag callout
 * stamps and the cosite census all account identically), the EXACT se_call / static-tail
 * stack+prediction protocol (call form: enter then push, exactly nt_se_call64; tail form: push then
 * enter, exactly nt_tail_dispatch64), and then the dispatcher's BRIDGE route semantics: the d3dtf
 * '2b' gate + route VERBATIM (turn-free serve with the burst rules, class-B Map/Unmap turn rules,
 * the tf timing counters). A target the route does not serve ('b' off, a cls-3 decline, a
 * misaligned or unclassified address) keeps the byte-identical generic chain: C->dispatch runs from
 * the same bracket point the library path uses, so the front/lane/provider brackets, the eh-inner
 * prelude with its ntdiag census stamps and child_d3d11_call's own diagnostics all run unchanged
 * (a declined cls-3 route re-runs gate+route once inside the dispatcher: the admit probe is a pure
 * read under bridge_lock, only the declines counter is double-bumped - diagnostics-only, guest
 * state exact). ntdiag/nttarget census: an ENGAGED route return happens at the top of the
 * dispatcher, BEFORE se64_nt_try64, so served bridge calls were never counted by the census; this
 * entry keeps exactly that (fallback calls count through the unchanged chain). */
#define SE_NTBRIDGE_FALLBACK64 (-2147483647-1)
static int se64_ntbridge_serve64(SeCpu*c,uint64_t target){
 if(!__builtin_expect(se64_bridge_tf_gate64(c,target),0))return SE_NTBRIDGE_FALLBACK64;
 int handled=0;
 const int rc=se64_bridge_tf_route64(c,target,&handled);
 if(!handled)return SE_NTBRIDGE_FALLBACK64;
 return rc;
}
/* native_tier_rt64.c nt_se_call64 VERBATIM, se_call's dispatch replaced by the bridge serve (the
 * se_call body is runtime.h's, incl. the #ifdef SE64_TAIL_TRAMPOLINE tail-loop guard: builds
 * without the macro never see SE_TAIL_PENDING here, exactly like the library path). */
static int se64_ntbridge_call64(SeCpu*c,uint64_t target,uint64_t resume){
 uint64_t rsp_before=c->r[4];unsigned depth=c->return_prediction_depth;uint64_t misses=c->return_prediction_misses;
 int entered=se64_nt_callout_enter64(c);
 if(__builtin_expect(entered<0,0))return c->error?c->error:(c->error=SE_TARGET);
 int rc;
 if(!c->dispatch){c->error=SE_TARGET;c->rip=target;rc=c->error;}
 else if(c->call_depth>=c->call_limit){c->error=SE_STEPS;rc=c->error;}
 else{
  se_store(c,c->r[4]-8,resume,8);
  if(c->error)rc=c->error;
  else{
   c->r[4]-=8;unsigned prediction_mark=c->return_prediction_depth;
   se_return_prediction_push64(c,resume);++c->call_depth;
   uint64_t misses2=c->return_prediction_misses;
   rc=se64_ntbridge_serve64(c,target);
   if(rc==SE_NTBRIDGE_FALLBACK64)rc=c->dispatch(c,target);
#ifdef SE64_TAIL_TRAMPOLINE
   while(rc==SE_TAIL_PENDING&&c->return_prediction_misses==misses2)rc=c->dispatch(c,c->rip);
#endif
   --c->call_depth;
   se_return_prediction_finish64(c,resume,prediction_mark);
   if(rc==SE_TAIL_PENDING&&c->return_prediction_misses!=misses2)rc=rc;   /* bubble: keep, checked after leave */
   else{
    if(rc)c->error=rc;
    else if(c->rip!=resume){   /* as runtime.h se_call: after a counted miss, hand rip on */
     if(c->return_prediction_misses!=misses2)rc=SE_TAIL_PENDING;
     else{c->error=SE_TARGET;rc=c->error;}
    }
   }
  }
 }
 se64_nt_callout_leave64(c,entered>0);
 if(__builtin_expect((rc&&rc!=SE_TAIL_PENDING)||(rc==SE_TAIL_PENDING&&c->return_prediction_misses!=misses),0)){
  static unsigned logs;
  if(__atomic_fetch_add(&logs,1,__ATOMIC_RELAXED)<64)
   fprintf(stderr,"ntbridge_call target=0x%llx resume=0x%llx rc=%d error=%d rip=0x%llx rsp_before=0x%llx rsp=0x%llx "
           "misses=%llu->%llu depth=%u->%u\n",(unsigned long long)target,(unsigned long long)resume,rc,c->error,
           (unsigned long long)c->rip,(unsigned long long)rsp_before,(unsigned long long)c->r[4],
           (unsigned long long)misses,(unsigned long long)c->return_prediction_misses,depth,
           (unsigned)c->return_prediction_depth);
 }
 (void)rsp_before;(void)depth;
 return rc;
}
/* native_tier_rt64.c nt_tail_dispatch64 VERBATIM, the dispatch replaced by the bridge serve. */
static int se64_ntbridge_tail64(SeCpu*c,uint64_t target,uint64_t rsp0){
 if(!c->dispatch){c->error=SE_TARGET;c->rip=target;return c->error;}
 uint64_t ra=*(const uint64_t*)(uintptr_t)rsp0;
 unsigned mark=c->return_prediction_depth;
 if(c->return_prediction_overflow)++c->return_prediction_overflow;
 else if(c->return_prediction_depth>=SE_RETURN_PREDICTION_CAP64){se_return_prediction_clear64(c);c->return_prediction_overflow=1;}
 else{SeReturnPrediction64*p=&c->return_predictions[c->return_prediction_depth++];p->guest_return=ra;p->guest_rsp_after=rsp0+8;p->host_continuation=se_return_host_continuation64;}
 uint64_t misses=c->return_prediction_misses;
 int entered=se64_nt_callout_enter64(c);
 if(__builtin_expect(entered<0,0))return c->error?c->error:(c->error=SE_TARGET);
 int rc=se64_ntbridge_serve64(c,target);
 if(rc==SE_NTBRIDGE_FALLBACK64)rc=c->dispatch(c,target);
 while(rc==SE_TAIL_PENDING&&c->return_prediction_misses==misses)rc=c->dispatch(c,c->rip);
 se64_nt_callout_leave64(c,entered>0);
 if(c->return_prediction_depth>mark){SeReturnPrediction64*p=&c->return_predictions[c->return_prediction_depth-1];
  if(p->guest_return==ra&&p->guest_rsp_after==c->r[4])--c->return_prediction_depth;else{se_return_prediction_clear64(c);++c->return_prediction_misses;}}
 if(__builtin_expect(rc&&(rc!=SE_TAIL_PENDING||c->return_prediction_misses!=misses),0)){
  static unsigned logs;
  if(__atomic_fetch_add(&logs,1,__ATOMIC_RELAXED)<64)
   fprintf(stderr,"ntbridge_tail target=0x%llx ra=0x%llx rsp0=0x%llx rc=%d error=%d rip=0x%llx rsp=0x%llx misses=%llu->%llu\n",
           (unsigned long long)target,(unsigned long long)ra,(unsigned long long)rsp0,rc,c->error,
           (unsigned long long)c->rip,(unsigned long long)c->r[4],(unsigned long long)misses,
           (unsigned long long)c->return_prediction_misses);
 }
 if(rc==SE_TAIL_PENDING&&c->return_prediction_misses!=misses)return rc;
 if(rc){c->error=rc;return rc;}
 return SE_OK;
}
/* the exported shape: (c,target,resume,rsp0); resume != 0 -> CALL protocol (the return address to
 * push, exactly nt_se_call64), resume == 0 -> static-tail protocol (rsp0 = the activation's entry
 * RSP, exactly nt_tail_dispatch64). */
static int se64_nt_bridge_entry64(SeCpu*c,uint64_t target,uint64_t resume,uint64_t rsp0){
 (void)rsp0;
 return resume?se64_ntbridge_call64(c,target,resume):se64_ntbridge_tail64(c,target,rsp0);
}
'''

HANDOFF = r'''/* R21 ntbridge1: install the bridge-bank direct entry (se64_nt_bridge_entry64) into the native
 * library beside the import table, same pattern (dlopen of the already-loaded library, dlsym the
 * setter, one pointer store). A library built without --bridge-direct never calls it; an older
 * library without se64_nt_set_bridge_call64 installs nothing (every site keeps se_call). Env
 * opt-out SE64_NT_BRIDGE_CALL=0 keeps the generic chain for run A/B without a rebuild. */
static int se64_nt_bridge_entry64(SeCpu*, uint64_t, uint64_t, uint64_t); /* defined above the dispatchers */
static void se64_ntbridge_handoff64(void) {
    if (!__atomic_load_n(&se64_nt_ready64, __ATOMIC_ACQUIRE)) return;
    { const char *e = getenv("SE64_NT_BRIDGE_CALL");
      if (e && e[0] == '0' && !e[1]) { fprintf(stderr, "nt64 bridge_call=off reason=env\n"); return; } }
    const char *name = getenv("SE64_NT_LIB");
    void *lib = dlopen(name && *name ? name : "libse64native.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib && (!name || !*name)) lib = dlopen("libse64jit.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { fprintf(stderr, "nt64 bridge_call=off reason=dlopen\n"); return; }
    int (*set_bridge_call64)(int (*)(SeCpu *, uint64_t, uint64_t, uint64_t)) =
        (int (*)(int (*)(SeCpu *, uint64_t, uint64_t, uint64_t)))dlsym(lib, "se64_nt_set_bridge_call64");
    if (!set_bridge_call64) { fprintf(stderr, "nt64 bridge_call=off reason=symbols\n"); dlclose(lib); return; }
    int n = set_bridge_call64(se64_nt_bridge_entry64);
    fprintf(stderr, "nt64 bridge_call=%d entry=%p\n", n, (void *)se64_nt_bridge_entry64);
    dlclose(lib); /* se64_nt_arm64 still holds its own reference: no unload */
}
'''

def patch(text):
    if 'se64_ntbridge_serve64' in text or 'se64_nt_bridge_entry64' in text:
        raise ValueError('already patched')
    if 'se64_bridge_tf_route64' not in text:
        raise ValueError('input is not a d3dtf-patched driver (route missing)')
    # 1. the entry pair right before the FIRST dispatcher (the d3dtf ROUTE sits directly above it;
    #    the hook line below it is d3dtf's, at BOTH dispatchers - the anchor must match only the first)
    text = once(text, 'static int dispatch(SeCpu*c,uint64_t target){\n {if(__builtin_expect(se64_bridge_tf_gate64(c,target),0))',
                ENTRY + '\nstatic int dispatch(SeCpu*c,uint64_t target){\n {if(__builtin_expect(se64_bridge_tf_gate64(c,target),0))')
    # 2. the handoff definition right after the import-table handoff
    text = once(text, '    dlclose(lib); /* se64_nt_arm64 still holds its own reference: no unload */\n}',
                '    dlclose(lib); /* se64_nt_arm64 still holds its own reference: no unload */\n}\n' + HANDOFF)
    # 3. ... and its call at the arming site, directly after the import handoff call
    text = once(text, 'se64_import_handoff64();main_continuation_active=1;',
                'se64_import_handoff64();se64_ntbridge_handoff64();main_continuation_active=1;')
    if text.count('{') != text.count('}') or text.count('(') != text.count(')'):
        raise ValueError('derived driver not balanced')
    return text

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('driver_in')
    ap.add_argument('--output', required=True)
    args = ap.parse_args()
    text = open(args.driver_in).read()
    out = patch(text)
    open(args.output, 'w').write(out)
    print('ntbridge entry=%d handoff=%d sha=%s bytes=%d' % (
        out.count('se64_nt_bridge_entry64'), out.count('se64_ntbridge_handoff64();'),
        hashlib.sha256(out.encode()).hexdigest()[:16], len(out)))

if __name__ == '__main__':
    main()
