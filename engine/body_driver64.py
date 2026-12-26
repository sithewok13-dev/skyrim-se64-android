"""Pure generated-driver transformer candidate; never writes active files."""
import re
def once(s,a,b):
    if s.count(a)!=1:raise ValueError('unique body-loader anchor required: '+a[:70])
    return s.replace(a,b,1)
def patch_body_loader64(driver,image_sha,runtime_sha,executable_ranges,alt_images=()):
    """alt_images: (sha256, executable_ranges) of up to 4 pinned redistributable DLL images."""
    alt_images=tuple(alt_images)
    if len(alt_images)>4:raise ValueError('at most 4 alternate images')
    alt_ranges=tuple(r for _,rs in alt_images for r in rs)
    for digest in (image_sha,runtime_sha)+tuple(sha for sha,_ in alt_images):
        if not re.fullmatch('[0-9a-f]{64}',digest):raise ValueError('SHA256 pin')
    ranges=tuple(executable_ranges)+tuple(alt_ranges)
    if not ranges or any(not (0<=lo<hi<=2**64) for lo,hi in ranges):raise ValueError('original executable ranges')
    allowed='||'.join('(target>=UINT64_C('+hex(lo)+')&&target<UINT64_C('+hex(hi)+'))'for lo,hi in ranges)
    helper=r'''
static SeJitHandle64 child_jit_handle64;
static inline int child_try_jit64(SeCpu*c,uint64_t target,int*result){
 if(__atomic_load_n(&child_jit_handle64.probed,__ATOMIC_ACQUIRE)!=1)return 0;
 SeJitCallFn64 fn=main_continuation_active?child_jit_handle64.call:child_jit_handle64.call_prefix;
 if(!fn)return 0;
 c->rip=target;*result=fn(c,target);return 1;
}
/* Optional bounded dispatch evidence. Native TLS only; no guest-state writes. */
typedef struct {uint64_t target,pc,rsp,steps;unsigned depth;int error;} SeBodyDispatchTrace64;
static _Thread_local SeBodyDispatchTrace64 child_body_trace64[128];
static _Thread_local uint64_t child_body_trace_count64;
static _Thread_local int child_body_trace_enabled64=-1;
static void child_body_trace_enter64(const SeCpu*c,uint64_t target){
 if(child_body_trace_enabled64<0){const char*e=getenv("SE64_DISPATCH_TRACE");child_body_trace_enabled64=e&&!strcmp(e,"1");}
 if(!child_body_trace_enabled64)return;
 child_body_trace64[child_body_trace_count64++%128]=(SeBodyDispatchTrace64){target,c->rip,c->r[4],c->steps,c->call_depth,c->error};
}
static void child_body_trace_dump64(void){
 uint64_t n=child_body_trace_count64,first=n>128?n-128:0;
 for(uint64_t i=first;i<n;i++){const SeBodyDispatchTrace64*r=&child_body_trace64[i%128];
  fprintf(stderr,"body_dispatch_trace64 sequence=%llu target=0x%llx caller_pc=0x%llx rsp=0x%llx steps=%llu depth=%u incoming_error=%d\n",
   (unsigned long long)i,(unsigned long long)r->target,(unsigned long long)r->pc,(unsigned long long)r->rsp,(unsigned long long)r->steps,r->depth,r->error);
 }
}
#if !defined(__ANDROID__)
static SeBodyLoader64 child_body_loader;static int child_body_loader_ready;
static int child_body_release64(SeCpu*c){SeExecutionTurn*t=c->execution_context;return t?se_execution_leave(t):-1;}
static int child_body_reacquire64(SeCpu*c){SeExecutionTurn*t=c->execution_context;if(!t||se_execution_enter(t))return -1;se_execution_refresh(c,t);return 0;}
#endif
static int child_try_original_body64(SeCpu*c,uint64_t target,int*result){
#if !defined(__x86_64__) || defined(__ANDROID__)
 (void)c;(void)target;(void)result;return 0;
#else
 const char*root=getenv("SE64_BODY_ROOT");if(!root)return 0;
 SeExecutionTurn*turn=c->execution_context;
 if(!result||!child_dispatch_armed||!turn||turn->process!=&guest_execution||c->error||!(ALLOWED))return 0;
 /* Parallel CPUs execute guest code outside the process turn. Only resolution
  * (including lazy setup/publication) owns it; the resolved guest body must
  * run outside again. A callback already inside an import retains its turn. */
 int entered=turn->parallel&&!turn->held;
 if(!turn->held&&!entered)return 0;
 /* Only immutable, validated entries bypass the process turn. Misses retain
  * the existing serialized setup/compile/publication path. The TLS diagnostic
  * switch permits paired measurements against that original locked path. */
 static _Thread_local int locked=-1;
 if(locked<0){const char*v=getenv("SE64_BODY_LOOKUP_LOCKED");locked=v&&!strcmp(v,"1");}
 if(entered&&!locked&&__atomic_load_n(&child_body_loader_ready,__ATOMIC_ACQUIRE)){
  SeBodyEntry64 cached=se_body_loader_lookup64(&child_body_loader,target);
  if(cached){*result=se_shadow_call64(c,target,cached);return 1;}
 }
 SeContentionScope64 ct=se_ct_begin64(SE_CT_RESOLVE,target);
 if(entered&&se_execution_enter(turn)){se_ct_end64(ct);return 0;}
 int loaded=-1,fresh=0;SeBodyEntry64 entry=NULL;
 if(!__atomic_load_n(&child_body_loader_ready,__ATOMIC_ACQUIRE)){
  unsigned total_ms=240000;const char*total_env=getenv("SE64_BODY_TOTAL_MS");if(total_env){unsigned long v=strtoul(total_env,NULL,10);if(v<30000||v>14400000)goto body_done;total_ms=(unsigned)v;}
  /* Per-body compile wait; the guest turn is released while waiting, so a cold cache may wait long. */
  unsigned wait_ms=120000;const char*wait_env=getenv("SE64_BODY_WAIT_MS");if(wait_env){unsigned long v=strtoul(wait_env,NULL,10);if(v<1000||v>600000)goto body_done;wait_ms=(unsigned)v;}
  if(se_body_loader_setup64(&child_body_loader,root,"IMAGE","RUNTIME",SE_BODY_MODULES64,wait_ms,total_ms))goto body_done;
  if(ALT_SETUP)goto body_done;
  {const char*ix=getenv("SE64_BODY_INDEX");if(ix&&ix[0]=='/'&&strlen(ix)<sizeof(child_body_loader.index_root))strcpy(child_body_loader.index_root,ix);}
  child_body_loader.release=child_body_release64;child_body_loader.reacquire=child_body_reacquire64;
  __atomic_store_n(&child_body_loader_ready,1,__ATOMIC_RELEASE);
 }
 loaded=se_body_loader_resolve64(&child_body_loader,c,target,&entry,&fresh);
body_done:
 if(entered&&se_execution_leave(turn)){se_ct_end64(ct);return 0;}
 if(entered)se_execution_epoch_resume64(turn);
 se_ct_end64(ct);
 if(loaded<0)fprintf(stderr,"body_loader_stop64 target=0x%llx guest_unchanged=1\n",(unsigned long long)target);
 if(loaded!=1)return 0;
 *result=se_shadow_call64(c,target,entry);
 if(fresh)fprintf(stderr,"body_return64 target=0x%llx status=%d rip=0x%llx steps=%llu\n",(unsigned long long)target,*result,(unsigned long long)c->rip,(unsigned long long)c->steps);
 return 1;
#endif
}
    '''.replace('ALT_SETUP','||'.join('se_body_loader_alt_image64(&child_body_loader,"'+sha+'")' for sha,_ in alt_images) or '0').replace('ALLOWED',allowed).replace('IMAGE',image_sha).replace('RUNTIME',runtime_sha)
    driver=once(driver,'#include "guest_threads.h"','#include "guest_threads.h"\n#include "body_bundle64.h"\n#include "se64_jit_abi64.h"\n#if !defined(__ANDROID__)\n#include "body_loader64.h"\n#endif')
    driver=once(driver,'if(!bytes||fread(bytes,1,(size_t)size,image)!=(size_t)size)return 3;fclose(image);',
                'if(!bytes||fread(bytes,1,(size_t)size,image)!=(size_t)size)return 3;fclose(image);\n'
                '    if(se64_jit_load64(&child_jit_handle64)==0){'
                'child_jit_handle64.init(IMAGE_BASE,bytes,(size_t)size,getenv("SE64_JIT_CACHE_DIR"));'
                'child_jit_handle64.set_prefix_stop(UINT64_C(0x140d02bd7));}')
    if 'c.error=0;c.step_limit=c.steps+main_budget;' in driver:
        driver=once(driver,'c.error=0;c.step_limit=c.steps+main_budget;',
                    'if(child_jit_handle64.set_prefix_stop)child_jit_handle64.set_prefix_stop(0);c.error=0;c.step_limit=c.steps+main_budget;')
    redist_anchor='fprintf(stderr,"redist_mapped env=%s base=0x%llx size=0x%llx readonly=1\\n",child_redist_specs[k].env,(unsigned long long)base,(unsigned long long)size);'
    if redist_anchor in driver:
        driver=once(driver,redist_anchor,
                    'if(child_jit_handle64.add_image)child_jit_handle64.add_image(base,image,(size_t)size,0,0);\n  '+redist_anchor)
    # Insert helpers immediately before a declaration, after existing registry
    # globals; avoids moving/shadowing providers or changing dispatch pointers.
    driver=once(driver,'static int dispatch(SeCpu*,uint64_t);',helper+'\nstatic int dispatch(SeCpu*,uint64_t);')
    # No-JIT strict prefix stop. The JIT ends the cold prefix at the CALL
    # [WaitForSingleObject] INFINITE at 0x140d02bd7 (set_prefix_stop); without
    # the JIT the bundle runs that call for real while main still holds the
    # main-first turn. The same stop is made at the import instead: only when
    # the JIT is absent (probed==-1), before the strict prefix ends, and only for
    # the CALL at 0x140d02bd7 (ff 15 rel32, 6 bytes: return address 0x140d02bdd).
    # The CALL's push is undone, so the state is the JIT stop's: rip=0x140d02bd7,
    # rsp as before the CALL, error SE_TARGET. The main continuation dispatches
    # c.rip, which the bundle enters as a label of its owner body (find_label),
    # and so makes the call again. With the JIT loaded the first test fails and
    # nothing else is read or written.
    driver=once(driver,'static int child_wait_object(SeCpu*c){\n',
                'static int child_prefix_stop_nojit64(SeCpu*c);\nstatic int child_wait_object(SeCpu*c){\n'
                ' if(child_prefix_stop_nojit64(c))return c->error;\n')
    driver=once(driver,'/* Optional bounded dispatch evidence. Native TLS only; no guest-state writes. */\n',
                'static int child_prefix_stop_nojit64(SeCpu*c){\n'
                ' if(__atomic_load_n(&child_jit_handle64.probed,__ATOMIC_ACQUIRE)!=-1||child_after_strict_prefix||main_continuation_active)return 0;\n'
                ' int saved=c->error;uint64_t ret=se_load(c,c->r[4],8);if(c->error){c->error=saved;return 0;}\n'
                ' if(ret!=UINT64_C(0x140d02bdd))return 0;\n'
                ' c->r[4]+=8;c->rip=UINT64_C(0x140d02bd7);c->error=SE_TARGET;\n'
                ' fprintf(stderr,"nojit_prefix_stop rip=0x140d02bd7 rsp=0x%llx steps=%llu depth=%u\\n",(unsigned long long)c->r[4],(unsigned long long)c->steps,c->call_depth);\n'
                ' return 1;\n'
                '}\n'
                '/* Optional bounded dispatch evidence. Native TLS only; no guest-state writes. */\n')
    anchor='default:if(child_dispatch_armed)fprintf(stderr,"unresolved_original_dispatch '
    hook='''default:{
 if(!main_continuation_active){int jit_rc=0;if(child_try_jit64(c,target,&jit_rc))return jit_rc;}
 int bundle_enabled=0;
#if defined(__ANDROID__)
 /* Android always resolves the packaged bundle and stops on unknown bodies
  * unless libse64jit.so is active (Lazy APK). */
 bundle_enabled=1;
#else
 /* Startup profile, resolved once: two getenv() per body dispatch were ~20% of guest-held CPU on the HOST rig. */
 static int bundle_env_state=-1;int bundle_state=__atomic_load_n(&bundle_env_state,__ATOMIC_ACQUIRE);
 if(bundle_state<0){const char*strict_bundle=getenv("SE64_BODY_BUNDLE_STRICT");int strict_env=strict_bundle&&!strcmp(strict_bundle,"1");
  bundle_state=strict_env|((getenv("SE64_BODY_BUNDLE")!=NULL||strict_env)<<1);__atomic_store_n(&bundle_env_state,bundle_state,__ATOMIC_RELEASE);}
 int bundle_strict=bundle_state&1;
bundle_enabled=(bundle_state>>1)&1;
#endif
 if(bundle_enabled){static SeBodyBundleHandle64 bundle;int body_status=0;int found=se_body_bundle_call64(&bundle,c,target,"RUNTIME",&body_status);se64_perf_body64(found);if(found==1)return body_status;if(found<=0){
  int jit_rc=0;if(child_try_jit64(c,target,&jit_rc))return jit_rc;
#if defined(__ANDROID__)
return se_body_bundle_unknown_detail64(&bundle,c,target);
#else
if(bundle_strict)return se_body_bundle_unknown_detail64(&bundle,c,target);
static unsigned misses;if(__atomic_fetch_add(&misses,1,__ATOMIC_RELAXED)<64)fprintf(stderr,"body_bundle_miss64 target=0x%llx jit_fallback=1\\n",(unsigned long long)target); /* HOST: new targets JIT */
#endif
}}
 {int jit_rc=0;if(child_try_jit64(c,target,&jit_rc))return jit_rc;}
#if !defined(__ANDROID__)
 {int body_status;if(child_try_original_body64(c,target,&body_status))return body_status;}
#endif
}if(child_dispatch_armed)fprintf(stderr,"unresolved_original_dispatch '''.replace('RUNTIME',runtime_sha)
    driver=once(driver,anchor,hook)
    driver=once(driver,' int rc=dispatch(c,target);',' child_body_trace_enter64(c,target);\n int rc=dispatch(c,target);')
    driver=once(driver,' if(rc&&rc!=SE_GUEST_THREAD_EXIT){',' if(rc&&rc!=SE_GUEST_THREAD_EXIT){\n  child_body_trace_dump64();')
    # Instrument the existing import wrapper without changing its routes.
    driver=once(driver,' if(bracket&&se_execution_import_begin(turn))return c->error=SE_TARGET;',' int ct_import=target>=UINT64_C(0x7000000000)&&target<UINT64_C(0x8000000000);\n SeContentionScope64 ct={SE_CT_GUEST,0};if(ct_import)ct=se_ct_begin64(SE_CT_IMPORT,target);\n if(bracket&&se_execution_import_begin(turn)){if(ct_import)se_ct_end64(ct);return c->error=SE_TARGET;}')
    return once(driver,' if(bracket&&se_execution_import_end(turn))return c->error=SE_TARGET;',' if(bracket&&se_execution_import_end(turn)){if(ct_import)se_ct_end64(ct);return c->error=SE_TARGET;}\n if(ct_import)se_ct_end64(ct);')
