/* Exception-handling routing glue (se64-glm-ehglue, round21).  This header is
 * the driver-facing merge of cxx_dispatch64.h (C++ catch search/action list)
 * and seh_runtime64.h (Rtl* imports, __C_specific_handler scope decisions):
 * it owns the thunk entry points the generator routes (VCRUNTIME140
 * _CxxThrowException/__CxxFrameHandler3/__C_specific_handler and the KERNEL32
 * Rtl plus UnhandledExceptionFilter imports) and enters every guest funclet,
 * filter and copy helper through the active lifted dispatcher (se_call with a
 * sentinel return), never running original code host-side.
 *
 * Declared profile / explicit stops:
 *  - _CxxThrowException(object,throw_info): the throw context is the import's
 *    caller (return address at [RSP], RSP after the CALL popped).  Phase 1+2
 *    come from se_cxx_plan64: frames without a matching catch contribute their
 *    UnwindMap destructor funclets (RCX=RDX=establisher frame, as MSVC x64
 *    emits frame-relative destructor funclets), the matching frame contributes
 *    its catch funclet.  Before the catch funclet the catch object is placed:
 *    a copy funclet (RCX=frame+catchObj,RDX=object) for by-value catches with
 *    a declared copy constructor, otherwise the adjusted object pointer is
 *    stored at frame+catchObj (by-reference catch).  After a successful catch
 *    the exception object destructor (ThrowInfo pmfnUnwind, RCX=object) runs.
 *    Continuation transfer mirrors longjmp in setjmp64.h: callee-saved
 *    GPRs/XMM6-15 and MXCSR are restored from the table walk up to the
 *    live handling frame, RIP = the catch funclet's RAX (an x64 EH funclet returns the
 *    resume RIP; it is never taken from the static tables), RSP = the live handler
 *    frame base (the handling function has not returned), and the import
 *    never returns (no se_crt_return). Active-catch rethrows retain the
 *    exception identity. A complete no-handler search enters the registered
 *    guest top filter and the cooperative process-stop endpoint; see
 *    unhandled-exit64-contracts.md. Bad/unmodeled EH tables, a funclet
 *    that fails or returns without a continuation stop with SE_TARGET and
 *    no invented success; on a stop guest registers/flags/MXCSR/LastError are
 *    what the last committed funclet left (host CPU state is saved/restored
 *    around every guest call).
 *  - __CxxFrameHandler3(rec,frame,ctx,dc): bounded search-phase decision for
 *    one frame (FuncInfo from dc->HandlerData, state from dc->ControlPc):
 *    ExceptionContinueSearch when nothing matches, else the handler is
 *    reported through dc->ScopeIndex = try_index+1 and
 *    ExceptionExecuteHandler is returned. Unwind-phase invocations reuse the
 *    IP-state/UnwindMap emitter and guest destructor callback; TARGET_UNWIND
 *    stops at the state of TargetIp, other frames at state -1. A search-phase
 *    non-C++ record or a FuncInfo magic outside the declared range stops.
 *    Owned cleanup callbacks support local throws and normal object-dtor
 *    propagation; arbitrary internal handler/continuation guards remain open. Catch parents are recovered only from the
 *    bridge-owned saved contexts described below.
 *  - RtlUnwindEx is provided as a typed entry point (rtlunwindex64.h), not a
 *    fabricated thunk: the pinned images do not import it. The existing armed
 *    RtlVirtualUnwind route remains unique. See rtlunwind64-contracts.md.
 *  - __C_specific_handler and UnhandledExceptionFilter enter guest filters
 *    through se_eh_guest_call64 (RCX/RDX arguments, LONG result in EAX).
 *  - The Rtl* imports forward to seh_runtime64.h; the staged PE exception
 *    directories in SeEhState64.modules decide RtlLookupFunctionEntry (main
 *    plus lifted redists); image remains the legacy single-image fallback
 *    and RtlCaptureStackBackTrace profile. C++/Raise dispatch uses
 *    cxx_modules when supplied.
 *    SetUnhandledExceptionFilter registers the
 *    process-wide top-level filter in SeEhState64.unhandled. */
#ifndef SE64_EH_GLUE64_H
#define SE64_EH_GLUE64_H
#include "cxx_dispatch64.h"
#include "seh_runtime64.h"
#include "raise_exception64.h"
#include "rtlunwindex64.h"
#include "unhandled_exit64.h"
#include <setjmp.h>
#include <stdlib.h>

typedef struct {
    SeUnwindImage64 image;       /* staged original PE exception directory */
    SeUnhandledException64 unhandled;
    /* Language-handler guest addresses, also used to classify frames: the
       platform fills these from the original image import thunks
       (frame_handler3/4, gs_handler_eh, gs_handler, c_specific). */
    SeCxxFrameHandlers64 handlers;
    uint64_t object, throw_info; /* active exception (consumed on catch) */
    const SeUnwindModule64 *modules;
    size_t module_count; /* main image and lifted redists; immutable */
    const SeCxxModule64 *cxx_modules;size_t cxx_module_count; /* immutable handler/image pairs */
    SeCrtExit64 *process_exit; /* existing process-wide cooperative stop registry */
    SeUnhandledExit64 last_unhandled;
} SeEhState64;

/* Native control boundaries are outside SeCpu and the immutable body ABI.
 * A caught throw must escape the translated host call chain: returning OK
 * from a noreturn import would make se_call reject the nonlocal RIP. Only
 * the outer dispatch for this CPU establishes a boundary; after transfer it
 * resumes real lifted labels until that original entry's return is reached. */
typedef struct SeEhBoundary64 {
    jmp_buf jump;SeCpu*cpu;unsigned depth;struct SeEhBoundary64*previous;
} SeEhBoundary64;
static __thread SeEhBoundary64*se_eh_boundary64;
/* Keep the setjmp frame off the ordinary nested dispatch path. GCC cannot
 * inline a function containing setjmp; the small entry below can be inlined
 * even in the sanitizer/-O0 diagnostic profile. The outer boundary algorithm
 * and its volatile resume, saved depth and previous-CPU link are unchanged. */
static inline int se_eh_dispatch_boundary64(SeCpu*c,uint64_t target,
                                           int(*inner)(SeCpu*,uint64_t)){
    volatile uint64_t resume=se_load(c,c->r[4],8);if(c->error)return c->error;
    SeEhBoundary64 b={.cpu=c,.depth=c->call_depth,.previous=se_eh_boundary64};
    se_eh_boundary64=&b;
    int rc;
    if(setjmp(b.jump)){
        c->call_depth=b.depth;
        do{rc=inner(c,c->rip);}while(!rc&&!c->error&&c->rip!=resume);
    }else rc=inner(c,target);
    se_eh_boundary64=b.previous;
    return rc;
}
static inline __attribute__((always_inline)) int se_eh_dispatch_enter64(
        SeCpu*c,uint64_t target,int(*inner)(SeCpu*,uint64_t)){
    if(se_eh_boundary64&&se_eh_boundary64->cpu==c)return inner(c,target);
    return se_eh_dispatch_boundary64(c,target,inner);
}
typedef struct SeEhCatch64 {
    jmp_buf jump;SeCpu*cpu;SeEhState64*eh;struct SeEhCatch64*previous;
    uint64_t object,info,base;unsigned depth;SeContext64 rethrow_at;
    SeCxxCatchFrame64 link;
    SeEhBoundary64*boundary_at_entry;
    SeCpu saved; /* only architectural registers are restored, not memory views */
    int retired;
} SeEhCatch64;
static __thread SeEhCatch64*se_eh_catch64;
typedef struct SeEhCleanup64 {
    jmp_buf jump;SeCpu*cpu;struct SeEhCleanup64*previous;
    SeEhCatch64*catch_at_entry;
    SeCxxCleanupFrame64 link;
    SeEhBoundary64*boundary_at_entry;
    SeCpu saved;
} SeEhCleanup64;
static __thread SeEhCleanup64*se_eh_cleanup64;
static __thread SeCxxCatchFrame64 se_eh_destination64;
/* Stack grows down. A nested handler in this catch's parent must additionally
 * belong to a try entirely contained in the active catch-state interval. */
static inline int se_eh_inside_catch64(const SeEhCatch64*a,const SeCxxCatchFrame64*d){
    if(d->frame<a->link.frame)return 1;
    return d->frame==a->link.frame&&d->funcinfo==a->link.funcinfo&&
           d->try_low>a->link.try_high&&d->catch_high<=a->link.catch_high;
}
static inline int se_eh_transfer64(SeCpu*c){
    se_return_prediction_clear64(c); /* nonlocal transfer discards host return hints */
    /* A newer cleanup boundary owns local continuation/escape before its
     * pre-existing catch. A catch entered inside that cleanup stays first. */
    if(se_eh_cleanup64&&se_eh_cleanup64->cpu==c&&
       se_eh_cleanup64->catch_at_entry==se_eh_catch64)
        longjmp(se_eh_cleanup64->jump,
            se_eh_destination64.frame<se_eh_cleanup64->link.return_rsp?2:3);

    if(se_eh_catch64&&se_eh_catch64->cpu==c)
        longjmp(se_eh_catch64->jump,se_eh_inside_catch64(se_eh_catch64,&se_eh_destination64)?2:3);
    if(se_eh_boundary64&&se_eh_boundary64->cpu==c)longjmp(se_eh_boundary64->jump,1);
    /* Counted as a miss (as se_longjmp_import64 does), so an se_call around
     * this transfer hands rip on to its dispatcher (runtime.h). */
    ++c->return_prediction_misses;
    return SE_OK; /* direct contract callers inspect the transferred context */
}
static __thread unsigned se_eh_filter_depth64;
static __thread unsigned se_eh_unwind_depth64;
static __thread unsigned se_eh_cleanup_depth64;
static __thread unsigned se_eh_last_plan_status64;
enum { SE_EH_TERMINATE_NONE=0, SE_EH_TERMINATE_UNHANDLED=1,
       SE_EH_TERMINATE_UNWIND_THROW=2, SE_EH_TERMINATE_NO_ACTIVE=3,
       SE_EH_STOP_CLEANUP_THROW=4 };
static __thread unsigned se_eh_terminate_reason64;
static inline int se_eh_uncaught_exception_import64(SeCpu*c){
    if(c->error)return c->error;
    return se_crt_return(c,se_eh_unwind_depth64!=0);
}
static inline int se_eh_throw_context64(SeCpu*c,SeContext64*at){
    if(!se_ptr(c,c->r[4],8,0)||c->r[4]>UINT64_MAX-8)return c->error?c->error:SE_TARGET;
    memset(at,0,sizeof *at);at->rip=se_load(c,c->r[4],8);at->rsp=c->r[4]+8;
    memcpy(at->r,c->r,sizeof at->r);at->r[4]=at->rsp;
    memcpy(at->xmm,c->xmm,sizeof at->xmm);at->mxcsr=c->mxcsr;at->eflags=(uint32_t)c->flags;
    return c->error;
}
/* One lifted guest call through the active dispatcher: RCX/RDX arguments, the
 * result in RAX.  The caller's CPU state is fully restored around the call so
 * no funclet's temporaries leak (guest memory writes persist, as funclets may
 * legitimately mutate the frame/heap). */
static inline int se_eh_guest_call64(SeCpu *c,uint64_t target,uint64_t first,
                                     uint64_t establisher,uint64_t *rax){
    if(!target||!c->dispatch||c->call_depth>=c->call_limit)return SE_TARGET;
    uint64_t regs[16],rip=c->rip,flags=c->flags,defined=c->defined_flags;
    uint8_t xmm[16][16];uint32_t mxcsr=c->mxcsr,last_error=c->last_error;
    memcpy(regs,c->r,sizeof regs);memcpy(xmm,c->xmm,sizeof xmm);
    if(c->r[4]<0x30)return SE_TARGET;
    uint64_t callsp=(c->r[4]-0x20)&~UINT64_C(15);
    if(!se_ptr(c,callsp-8,0x28,1))return c->error;
    c->r[4]=callsp;c->r[1]=first;c->r[2]=establisher;
    int rc=se_host_call64(c,target,UINT64_C(0xfffffffffffffff1)); /* runs until the sentinel return */
    uint64_t result=c->r[0];
    /* A real return pops the sentinel and leaves RSP where the call started;
     * anything else came back with a broken stack, so its RAX is not used. */
    if(!rc&&c->r[4]!=callsp)rc=c->error=SE_TARGET;
    memcpy(c->r,regs,sizeof regs);memcpy(c->xmm,xmm,sizeof xmm);
    c->rip=rip;c->flags=flags;c->defined_flags=defined;c->mxcsr=mxcsr;
    c->last_error=last_error;
    if(rc)return rc;
    if(rax)*rax=result;
    return SE_OK;
}

/* A termination funclet belongs to the frame being unwound, whose saved
 * nonvolatiles may differ from the innermost import's live CPU registers. */
static inline int se_eh_guest_frame_call64(SeCpu*c,uint64_t target,uint64_t first,
        uint64_t frame,const SeContext64*owner,uint64_t*rax){
    uint64_t regs[16];uint8_t xmm[16][16];uint32_t mxcsr=c->mxcsr;
    memcpy(regs,c->r,sizeof regs);memcpy(xmm,c->xmm,sizeof xmm);
    for(unsigned k=0;k<16;k++)if(se_unwind_nv64(k))c->r[k]=owner->r[k];
    memcpy(c->xmm+6,owner->xmm+6,160);c->mxcsr=owner->mxcsr;
    int rc=se_eh_guest_call64(c,target,first,frame,rax);
    memcpy(c->r,regs,sizeof regs);memcpy(c->xmm,xmm,sizeof xmm);c->mxcsr=mxcsr;
    return rc;
}

/* Guest filter funclet for __C_specific_handler (RCX=EXCEPTION_POINTERS,
 * RDX=EstablisherFrame) returning its LONG verdict. */
static inline int se_eh_filter_call64(SeCpu *c,uint64_t filter,uint64_t pointers,
                                      uint64_t establisher,int32_t *result){
    uint64_t rax=0;
    ++se_eh_filter_depth64;
    int rc=se_eh_guest_call64(c,filter,pointers,establisher,&rax);
    --se_eh_filter_depth64;
    if(rc)return c->error?c->error:rc;
    *result=(int32_t)(uint32_t)rax;
    return SE_OK;
}

static inline int se_eh_top_filter_call64(SeCpu*c,uint64_t filter,uint64_t pointers,uint64_t*result){
    return se_eh_guest_call64(c,filter,pointers,0,result);
}
/* Exhausted searches need a second structural walk through the declared
 * static inventory. Foreign/unloaded PCs are never inferred to be leaves.
 * Multi-image delivery requires matching handler/image and unwind inventories;
 * legacy standalone embedders retain the prior single-image boundary. */
static inline int se_eh_validate_exit_profile64(SeCpu*c,SeEhState64*eh,uint64_t context){
    if(!eh->module_count&&!eh->modules)return 0;
    if(!eh->modules||!eh->module_count||eh->module_count>128)return c->error=SE_TARGET;
    SeContext64 walk;if(se_rtlux_context_read64(c,context,&walk))return c->error;
    for(unsigned frame=0;walk.rip&&frame<SE_CXX_MAX_FRAMES;frame++){
        unsigned matches=0;
        for(size_t k=0;k<eh->module_count;k++){
            const SeUnwindModule64*m=eh->modules+k;
            if(walk.rip>=m->image.image_base&&walk.rip-m->image.image_base<m->size){
                if(eh->cxx_modules||eh->cxx_module_count){
                    const SeCxxModule64*owner;
                    if(se_cxx_module_at64(c,eh->cxx_modules,eh->cxx_module_count,walk.rip,&owner)||
                       owner->module.image.image_base!=m->image.image_base||
                       owner->module.image.exception_rva!=m->image.exception_rva||
                       owner->module.image.exception_size!=m->image.exception_size||
                       owner->module.size!=m->size)return c->error=SE_TARGET;
                }else if(m->image.image_base!=eh->image.image_base)return c->error=SE_TARGET;
                ++matches;
            }
        }
        if(matches!=1)return c->error=SE_TARGET;
        SeRtlUnwindFrame64 f;
        if(se_rtlux_step64(c,eh->modules,eh->module_count,&eh->image,&walk,&f))return c->error;
        walk=f.after;
    }
    return walk.rip?(c->error=SE_TARGET):0;
}
static inline int se_eh_unhandled_raise64(SeCpu*c,void*opaque,uint64_t record,uint64_t context,uint64_t pointers){
    SeEhState64*eh=opaque;
    if(se_eh_validate_exit_profile64(c,eh,context))return c->error;
    return se_unhandled_exit64(c,&eh->unhandled,eh->process_exit,&eh->last_unhandled,
        SE_UNHANDLED_RAISE,record,context,pointers,se_eh_top_filter_call64,1);
}
static inline int se_eh_unhandled_unwind64(SeCpu*c,void*opaque,uint64_t record,uint64_t context,uint64_t pointers){
    SeEhState64*eh=opaque;
    return se_unhandled_exit64(c,&eh->unhandled,eh->process_exit,&eh->last_unhandled,
        SE_UNHANDLED_EXIT_UNWIND,record,context,pointers,se_eh_top_filter_call64,0);
}
/* Canonical MSVC x64 exception record for an exhausted C++ search. The
 * original registered CRT filter decides whether to call terminate. No
 * planned unwind action runs unless an actual handler selected that path. */
static inline int se_eh_unhandled_cxx64(SeCpu*c,SeEhState64*eh,const SeContext64*at,
        uint64_t object,uint64_t info,uint64_t image_base){
    /* Normal native ThrowInfo attributes only. Pure/WinRT records require
       their distinct CRT record construction, not a guessed normal magic. */
    uint32_t attributes=se_u32(c,info);
    if(c->error)return c->error;
    if(attributes&~UINT32_C(7))return c->error=SE_TARGET;
    uint64_t sp=c->r[4];
    if(sp<SE_RAISE_SCRATCH||(sp&15)!=8)return c->error=SE_TARGET;
    uint64_t scratch=(sp-SE_RAISE_SCRATCH)&~UINT64_C(15);
    uint8_t*p=se_ptr(c,scratch,SE_RAISE_SCRATCH_SPAN,1);if(!p)return c->error;
    memset(p,0,SE_RAISE_SCRATCH_SPAN);
    uint64_t record=scratch+SE_RAISE_RECORD_OFF,context=scratch+SE_RAISE_CTX_OFF,
             pointers=scratch+SE_RAISE_PTRS_OFF;
    se_store(c,pointers,record,8);se_store(c,pointers+8,context,8);
    se_store(c,record,SE_CXX_EXCEPTION_CODE,4);se_store(c,record+4,SE_SEH_NONCONTINUABLE,4);
    se_store(c,record+16,at->rip,8);se_store(c,record+24,4,4);
    se_store(c,record+32,UINT32_C(0x19930520),8);se_store(c,record+40,object,8);
    se_store(c,record+48,info,8);se_store(c,record+56,image_base,8);
    se_rtlux_context_write64(c,context,at);
    if(c->error)return c->error;
    if(se_eh_validate_exit_profile64(c,eh,context))return c->error;
    return se_unhandled_exit64(c,&eh->unhandled,eh->process_exit,&eh->last_unhandled,
        SE_UNHANDLED_CXX,record,context,pointers,se_eh_top_filter_call64,0);
}

static inline int se_eh_c_specific_handler_import64(SeCpu *c){
    return se_seh_c_specific_handler_import64(c,se_eh_filter_call64);
}

/* All state that can change across longjmp is in this heap frame. A locally
 * caught nested throw resumes lifted code until this funclet's real sentinel
 * return. An escaping nested throw retires this native catch frame without
 * restoring the already-transferred guest context. */
static inline void se_eh_restore_call64(SeCpu*c,const SeCpu*saved){
    memcpy(c->r,saved->r,sizeof c->r);memcpy(c->xmm,saved->xmm,sizeof c->xmm);
    c->rip=saved->rip;c->flags=saved->flags;c->defined_flags=saved->defined_flags;
    c->mxcsr=saved->mxcsr;c->last_error=saved->last_error;c->call_depth=saved->call_depth;
}
static inline SeCxxCatchFrame64 se_eh_catch_link64(const SeCxxAction64*a){
    return (SeCxxCatchFrame64){.parent=a->context,.target=a->target,.frame=a->frame,
        .funcinfo=a->funcinfo,.try_low=a->try_low,.try_high=a->try_high,.catch_high=a->catch_high};
}
static inline int se_eh_run_catch64(SeCpu*c,SeEhState64*eh,const SeCxxAction64*a,
        uint64_t object,uint64_t info,uint64_t base,uint64_t*rax,
        SeContext64*rethrow_at,int*retry,int*escaped){
    SeEhCatch64*active=calloc(1,sizeof *active);if(!active)return SE_TARGET;
    active->cpu=c;active->eh=eh;active->object=object;active->info=info;active->base=base;
    active->depth=c->call_depth;active->previous=se_eh_catch64;
    active->saved=*c;active->link=se_eh_catch_link64(a);active->boundary_at_entry=se_eh_boundary64;
    se_eh_catch64=active;--se_eh_unwind_depth64;
    int rc;
    int jumping=setjmp(active->jump);
    if(jumping)se_eh_boundary64=active->boundary_at_entry;
    switch(jumping){
    case 1: rc=SE_OK;
        *rethrow_at=active->rethrow_at;*retry=1;
        se_eh_restore_call64(c,&active->saved);
        break;
    case 3: rc=SE_OK;
        c->call_depth=active->depth;*escaped=1;
        break;
    case 2: rc=SE_OK;
        c->call_depth=active->depth+1;
        do{rc=c->dispatch(c,c->rip);}while((!rc||rc==SE_TAIL_PENDING)&&!c->error&&c->rip!=UINT64_C(0xfffffffffffffff1));
        if(rc==SE_TAIL_PENDING&&!c->error)rc=SE_OK; /* a return-prediction miss is not a failure */
        *rax=c->r[0];se_eh_restore_call64(c,&active->saved);
        break;
    default: rc=se_eh_guest_call64(c,a->target,a->object,a->frame,rax);break;
    }
    ++se_eh_unwind_depth64;se_eh_catch64=active->previous;free(active);
    return rc;
}
/* Enter an owned cleanup. A local catch can resume the callback; normal
 * object destruction may escape to its real post-catch parent. An unwind
 * cleanup has no escaping parent and its boundary produces terminate-stop. */
static inline int se_eh_cleanup_call64(SeCpu*c,uint64_t target,uint64_t first,
        uint64_t frame,const SeContext64*parent,uint64_t*rax,int*escaped){
    if(c->r[4]<0x30)return c->error=SE_TARGET;
    unsigned depth=0;for(SeEhCleanup64*p=se_eh_cleanup64;p;p=p->previous)
        if(p->cpu==c&&++depth>=64)return c->error=SE_TARGET;
    SeEhCleanup64*active=calloc(1,sizeof *active);if(!active)return c->error=SE_TARGET;
    active->cpu=c;active->previous=se_eh_cleanup64;active->catch_at_entry=se_eh_catch64;
    active->saved=*c;active->boundary_at_entry=se_eh_boundary64;active->link.return_rsp=(c->r[4]-0x20)&~UINT64_C(15);
    if(parent){active->link.parent=*parent;active->link.can_escape=1;}
    se_eh_cleanup64=active;++se_eh_cleanup_depth64;
    int rc;
    int jumping=setjmp(active->jump);
    if(jumping)se_eh_boundary64=active->boundary_at_entry;
    switch(jumping){
    case 3:
        rc=SE_OK;c->call_depth=active->saved.call_depth;
        if(escaped)*escaped=1;else rc=c->error=SE_TARGET;
        break;
    case 2:
        c->call_depth=active->saved.call_depth+1;
        do{rc=c->dispatch(c,c->rip);}while((!rc||rc==SE_TAIL_PENDING)&&!c->error&&c->rip!=UINT64_C(0xfffffffffffffff1));
        if(rc==SE_TAIL_PENDING&&!c->error)rc=SE_OK; /* a return-prediction miss is not a failure */
        if(rax)*rax=c->r[0];se_eh_restore_call64(c,&active->saved);
        break;
    default:rc=se_eh_guest_call64(c,target,first,frame,rax);break;
    }
    --se_eh_cleanup_depth64;se_eh_cleanup64=active->previous;free(active);return rc;
}
/* The same destructor entry is used at normal catch exit and when a NEW
 * exception abandons a catch. Only normal exit has a propagation context. */
static inline int se_eh_destruct_object_context64(SeCpu*c,uint64_t object,uint64_t info,uint64_t base,
        const SeContext64*parent,int*escaped){
    if(c->error)return c->error;
    int32_t rva=(int32_t)se_load(c,info+4,4);if(c->error)return c->error;
    if(rva<0)return c->error=SE_TARGET;
    if(!rva)return SE_OK;
    uint64_t rax;
    int rc=se_eh_cleanup_call64(c,base+(uint32_t)rva,object,object,parent,&rax,escaped);
    return rc?c->error=c->error?c->error:rc:SE_OK;
}
static inline int se_eh_destruct_object64(SeCpu*c,uint64_t object,uint64_t info,uint64_t base){
    return se_eh_destruct_object_context64(c,object,info,base,NULL,NULL);
}
static inline int se_eh_retire_catches64(SeCpu*c,const SeCxxAction64*a){
    SeCxxCatchFrame64 destination=se_eh_catch_link64(a);
    for(SeEhCatch64*p=se_eh_catch64;p;p=p->previous){
        if(p->cpu!=c||p->retired)continue;
        if(a->frame>p->link.frame||
           (a->kind==SE_CXX_ACT_UNWIND&&a->frame==p->link.frame&&a->cur_state<=p->link.try_high)||
           (a->kind==SE_CXX_ACT_CATCH&&!se_eh_inside_catch64(p,&destination))){
            if(se_eh_destruct_object64(c,p->object,p->info,p->base))return c->error;
            p->retired=1;
        }
    }
    return SE_OK;
}
/* Search C-specific scopes using the SAME scope decoder and lifted callbacks
 * as RaiseException. A C++ throw is a noncontinuable native exception record.
 * Scope actions join the existing ordered C++ plan; no parallel dispatcher. */
typedef struct {
    SeContext64 at;uint64_t object,info,base,record,pointers;
} SeEhCxxScope64;
static inline int se_eh_cxx_scope64(SeCpu*c,void*opaque,const SeUnwindImage64*image,
        const SeContext64*here,const SeUnwindResult64*u,SeCxxPlan64*plan){
    SeEhCxxScope64*s=opaque;
    if(!s->record){
        if(c->r[4]<SE_RAISE_SCRATCH||(c->r[4]&15)!=8)return c->error=SE_TARGET;
        uint64_t scratch=(c->r[4]-SE_RAISE_SCRATCH)&~UINT64_C(15);
        uint8_t*p=se_ptr(c,scratch,SE_RAISE_SCRATCH_SPAN,1);if(!p)return c->error;
        memset(p,0,SE_RAISE_SCRATCH_SPAN);
        s->record=scratch+SE_RAISE_RECORD_OFF;s->pointers=scratch+SE_RAISE_PTRS_OFF;
        uint64_t ctx=scratch+SE_RAISE_CTX_OFF;
        se_store(c,s->pointers,s->record,8);se_store(c,s->pointers+8,ctx,8);
        se_cxx_build_exception_record64(c,s->record,s->object,s->info,s->base,s->at.rip);
        se_store(c,s->record+4,SE_SEH_NONCONTINUABLE,4);
        se_rtlux_context_write64(c,ctx,&s->at);if(c->error)return c->error;
    }
    SeSehDecision64 d;
    int rc=se_seh_scope_decide64(c,SE_SEH_NONCONTINUABLE,here->rip,image->image_base,
        u->handler_data,0,0,s->pointers,u->establisher_frame,se_eh_filter_call64,&d);
    if(rc)return rc;
    if(d.disposition==SE_SEH_CONTINUE_EXECUTION)return c->error=SE_TARGET;
    uint64_t target=d.disposition==SE_SEH_EXECUTE_HANDLER?d.target:0;
    uint32_t flags=SE_SEH_NONCONTINUABLE|SE_SEH_UNWINDING|(target?SE_SEH_TARGET_UNWIND:0);
    uint32_t start=0;
    for(unsigned guard=0;guard<=SE_SEH_MAX_SCOPE;guard++){
        if(se_seh_scope_decide64(c,flags,here->rip,image->image_base,u->handler_data,
            start,target,s->pointers,u->establisher_frame,se_eh_filter_call64,&d))return c->error;
        if(d.disposition!=SE_SEH_RUN_FINALLY)break;
        if(d.scope_index<=start||plan->count>=SE_CXX_MAX_ACTIONS)return c->error=SE_TARGET;
        SeCxxAction64*a=&plan->acts[plan->count++];memset(a,0,sizeof *a);
        a->kind=SE_CXX_ACT_FINALLY;a->target=d.target;a->frame=u->establisher_frame;a->context=*here;
        start=d.scope_index;
    }
    if(target){
        if(d.disposition!=SE_SEH_EXECUTE_HANDLER||d.target!=target||plan->count>=SE_CXX_MAX_ACTIONS)return c->error=SE_TARGET;
        SeCxxAction64*a=&plan->acts[plan->count++];memset(a,0,sizeof *a);
        a->kind=SE_CXX_ACT_SEH_TARGET;a->target=target;a->frame=u->establisher_frame;a->context=*here;
        plan->handler_frame=u->establisher_frame;plan->handler_context=*here;
        plan->resume_rsp=here->rsp;plan->continuation=target;plan->status=SE_CXX_PLAN_HANDLED;
    }
    return SE_OK;
}
/* The embedding already defines the default terminate -> abort/code3 profile.
 * Reuse its cooperative process stop. Standalone callers retain their explicit
 * stop; no guest return, host abort or custom handler is manufactured. */
static inline int se_eh_terminate64(SeCpu*c,SeEhState64*eh,unsigned reason){
    se_eh_terminate_reason64=reason;
    if(eh&&eh->process_exit){c->error=0;return se_process_exit64(c,eh->process_exit,SE_EXIT_TERMINATE,3);}
    return c->error=SE_TARGET;
}
/* Common throw engine for original _CxxThrowException and typed MSVCP
 * helpers. ThrowInfo/CT/TD/copy/dtor RVAs belong to throw_base; FuncInfo and
 * HandlerType RVAs belong to the frame image. Objects remain alive across
 * throw; and are destroyed exactly once after the final catch. Nested catches
 * keep distinct identities; escaping unwind-cleanup throws terminate-stop. */
static inline int se_eh_throw_finish64(void*work,int rc){free(work);return rc;}
static inline int se_eh_throw_object64(SeCpu*c,SeEhState64*eh,
        uint64_t object,uint64_t info,uint64_t throw_base){
    if(c->error)return c->error;
    if(!eh||!eh->image.exception_size||!object||!info||!throw_base||se_eh_filter_depth64)
        return c->error=SE_TARGET; /* throwing filters need a nested search boundary */
    if((se_eh_unwind_depth64||se_eh_cleanup_depth64)&&
       (!se_eh_cleanup64||se_eh_cleanup64->cpu!=c)){
        return se_eh_terminate64(c,eh,se_eh_unwind_depth64?SE_EH_TERMINATE_UNWIND_THROW:SE_EH_STOP_CLEANUP_THROW);
    }
    if(se_eh_catch64&&se_eh_catch64->cpu==c&&
       (se_eh_catch64->eh!=eh||!se_eh_catch64->link.target))return c->error=SE_TARGET;
    SeContext64 at;
    if(se_eh_throw_context64(c,&at))return c->error=c->error?c->error:SE_TARGET;
    /* Keep nested planning off the native Android thread's small stack. */
    struct SeEhThrowWork64 {SeCxxCatchFrame64 parents[64];SeCxxCleanupFrame64 cleanups[64];SeCxxPlan64 plan;};
    struct SeEhThrowWork64*work=calloc(1,sizeof *work);
    if(!work)return c->error=SE_TARGET;
    SeCxxCatchFrame64*parents=work->parents;unsigned nparents=0;
    for(SeEhCatch64*p=se_eh_catch64;p;p=p->previous)if(p->cpu==c){
        if(nparents==64)return se_eh_throw_finish64(work,(c->error=SE_TARGET));parents[nparents++]=p->link;
    }
    unsigned ncleanups=0;
    for(SeEhCleanup64*p=se_eh_cleanup64;p;p=p->previous)if(p->cpu==c){
        if(ncleanups==64)return se_eh_throw_finish64(work,(c->error=SE_TARGET));work->cleanups[ncleanups++]=p->link;
    }
    for(unsigned attempt=0;attempt<64;attempt++){
        SeCxxPlan64*plan=&work->plan;
        SeEhCxxScope64 scope={.at=at,.object=object,.info=info,.base=throw_base};
        int rc=se_cxx_plan_modules_scopes64(c,&eh->image,&eh->handlers,eh->cxx_modules,eh->cxx_module_count,&at,object,info,throw_base,parents,nparents,work->cleanups,ncleanups,se_eh_cxx_scope64,&scope,plan);
        se_eh_last_plan_status64=plan->status;
        if(rc){
            if(plan->status==SE_CXX_PLAN_CLEANUP_ESCAPE){
                free(work);return se_eh_terminate64(c,eh,se_eh_unwind_depth64?SE_EH_TERMINATE_UNWIND_THROW:SE_EH_STOP_CLEANUP_THROW);
            }
            if(plan->status==SE_CXX_PLAN_NO_HANDLER){
                se_eh_terminate_reason64=SE_EH_TERMINATE_UNHANDLED;
                free(work);c->error=0;
                return se_eh_unhandled_cxx64(c,eh,&at,object,info,throw_base);
            }
            return se_eh_throw_finish64(work,(c->error=c->error?c->error:SE_TARGET));
        }
        int retry=0,escaped=0;
        int seh_target=plan->count&&plan->acts[plan->count-1].kind==SE_CXX_ACT_SEH_TARGET;
        /* MSVC C-specific handler destroys a caught C++ object BEFORE calling
         * RtlUnwindEx (riscchandler.cpp), unlike a normal C++ catch exit. */
        if(seh_target&&se_eh_destruct_object64(c,object,info,throw_base)){
            free(work);return c->error?c->error:SE_TARGET;
        }
        ++se_eh_unwind_depth64;
        for(unsigned k=0;k<plan->count;k++){
            SeCxxAction64*a=&plan->acts[k];uint64_t rax=0;
            if(scope.record)se_store(c,scope.record+SE_EXR64_Flags,
                SE_SEH_NONCONTINUABLE|SE_SEH_UNWINDING|
                (a->frame==plan->handler_frame?SE_SEH_TARGET_UNWIND:0),4);
            if(c->error){--se_eh_unwind_depth64;return se_eh_throw_finish64(work,c->error);}
            if(se_eh_retire_catches64(c,a)){--se_eh_unwind_depth64;return se_eh_throw_finish64(work,(c->error));}
            for(unsigned j=0;j<16;j++)if(j==3||j==5||j==6||j==7||j>=12)c->r[j]=a->context.r[j];
            memcpy(c->xmm[6],a->context.xmm[6],10*16);c->mxcsr=a->context.mxcsr;
            if(a->kind==SE_CXX_ACT_UNWIND||a->kind==SE_CXX_ACT_FINALLY){
                rc=se_eh_cleanup_call64(c,a->target,a->kind==SE_CXX_ACT_FINALLY?1:a->frame,a->frame,NULL,&rax,NULL);
            }else if(a->kind==SE_CXX_ACT_SEH_TARGET){
                se_eh_destination64=se_eh_catch_link64(a);
            }else if(a->kind==SE_CXX_ACT_CATCH){
                if(a->catch_obj){
                    uint64_t slot=a->frame+(uint64_t)(int64_t)a->catch_obj;
                    if(a->adjectives&SE_CXX_HT_REFERENCE){
                        if(!se_ptr(c,slot,8,1))rc=c->error;
                        else se_store(c,slot,a->object,8);
                    }else if(a->copy_rva){
                        rc=se_eh_guest_call64(c,throw_base+a->copy_rva,slot,a->object,&rax);
                    }else if(a->catch_size&&a->catch_size<=UINT32_C(0x100000)){
                        uint8_t*src=se_ptr(c,a->object,a->catch_size,0);
                        uint8_t*dst=se_ptr(c,slot,a->catch_size,1);
                        if(!src||!dst)rc=c->error;else memmove(dst,src,a->catch_size);
                    }else rc=SE_TARGET;
                }
                if(!rc){
                    rc=se_eh_run_catch64(c,eh,a,object,info,throw_base,&rax,&at,&retry,&escaped);
                    if(retry){
                        if(nparents==64)rc=SE_TARGET;
                        else{memmove(parents+1,parents,nparents*sizeof *parents);parents[0]=se_eh_catch_link64(a);++nparents;}
                    }
                    if(!retry&&!escaped)se_eh_destination64=se_eh_catch_link64(a);
                }
                if(!rc&&!retry&&!escaped&&(!rax||se_cxx_plan_resume64(plan,rax)))rc=SE_TARGET;
            }else rc=SE_TARGET;
            if(rc||c->error){--se_eh_unwind_depth64;return se_eh_throw_finish64(work,(c->error=c->error?c->error:rc));}
            if(retry||escaped)break;
        }
        --se_eh_unwind_depth64;
        if(escaped)return se_eh_throw_finish64(work,(SE_OK)); /* nested engine already retired this object */
        if(retry)continue;
        if(plan->status!=SE_CXX_PLAN_HANDLED||!plan->continuation)return se_eh_throw_finish64(work,(c->error=SE_TARGET));
        SeContext64 postcatch=plan->handler_context;
        postcatch.rip=plan->continuation;postcatch.rsp=plan->resume_rsp?plan->resume_rsp:plan->handler_frame;
        postcatch.r[4]=postcatch.rsp;
        int cleanup_escaped=0;
        if(!seh_target&&se_eh_destruct_object_context64(c,object,info,throw_base,&postcatch,&cleanup_escaped))return se_eh_throw_finish64(work,(c->error));
        if(cleanup_escaped)return se_eh_throw_finish64(work,SE_OK);
        /* Stay inside the handling frame. Virtual-unwinding THAT frame would
         * load its caller's saved registers and return-slot RSP too early. */
        SeContext64*x=&plan->handler_context;
        for(unsigned k=0;k<16;k++)if(k==3||k==5||k==6||k==7||k>=12)c->r[k]=x->r[k];
        memcpy(c->xmm[6],x->xmm[6],10*16);c->mxcsr=x->mxcsr;
        if(seh_target)c->r[0]=SE_CXX_EXCEPTION_CODE; /* RtlUnwindEx ReturnValue */
        c->rip=plan->continuation;c->r[4]=plan->resume_rsp?plan->resume_rsp:plan->handler_frame;
        return se_eh_throw_finish64(work,(SE_OK));
    }
    return se_eh_throw_finish64(work,(c->error=SE_TARGET)); /* bounded rethrow chain exhausted */
}
/* Internal catch-block rethrow detection: the native MSVC record carries
 * the C++ code/magic and zero ThrowInfo. This is a typed helper, not a guessed
 * __CxxCallCatchBlock entry/ABI (the pinned image has no such import). */
static inline int se_eh_is_rethrow_record64(SeCpu*c,uint64_t record,int*out){
    if(c->error)return c->error;
    if(!out)return c->error=SE_TARGET;
    if(!se_ptr(c,record,SE_CXX_EXCEPTION_RECORD64_SIZE,0))return c->error;
    uint32_t code=(uint32_t)se_load(c,record,4),n=(uint32_t)se_load(c,record+24,4);
    uint64_t magic=se_load(c,record+32,8),info=se_load(c,record+48,8);
    if(c->error)return c->error;
    *out=code==SE_CXX_EXCEPTION_CODE&&n==4&&magic>=0x19930520&&magic<=0x19930522&&!info;
    return SE_OK;
}
static inline int se_eh_cxx_rethrow64(SeCpu*c,SeEhState64*eh){
    if(c->error)return c->error;
    if(se_eh_filter_depth64)return c->error=SE_TARGET;
    SeEhCatch64*a=se_eh_catch64;
    int local_cleanup_catch=se_eh_cleanup64&&se_eh_cleanup64->cpu==c&&a&&
        a!=se_eh_cleanup64->catch_at_entry;
    if(!a||a->cpu!=c||a->eh!=eh||a->retired||
       ((se_eh_unwind_depth64||se_eh_cleanup_depth64)&&!local_cleanup_catch)){
        se_eh_terminate_reason64=SE_EH_TERMINATE_NO_ACTIVE;return c->error=SE_TARGET;
    }
    if(se_eh_throw_context64(c,&a->rethrow_at))return c->error;
    se_return_prediction_clear64(c);
    longjmp(a->jump,1);
}
static inline int se_eh_cxx_rethrow_record64(SeCpu*c,SeEhState64*eh,uint64_t record){
    int is_rethrow=0;if(se_eh_is_rethrow_record64(c,record,&is_rethrow))return c->error;
    if(!is_rethrow)return c->error=SE_TARGET;
    return se_eh_cxx_rethrow64(c,eh);
}
/* _CxxThrowException(nullptr,nullptr) preserves the current exception object. */
static inline int se_eh_cxx_throw_import64(SeCpu*c,SeEhState64*eh){
    if(c->error)return c->error;
    uint64_t object=se_winarg(c,0),info=se_winarg(c,1);
    if(!object&&!info)return se_eh_cxx_rethrow64(c,eh);
    uint64_t throw_base=eh?eh->image.image_base:0;
    if(eh&&(eh->cxx_modules||eh->cxx_module_count)){
        const SeCxxModule64*m;
        if(se_cxx_module_at64(c,eh->cxx_modules,eh->cxx_module_count,info,&m))return c->error;
        if(m->module.size<16||info-m->module.image.image_base>m->module.size-16)return c->error=SE_TARGET;
        throw_base=m->module.image.image_base;
    }
    int rc=se_eh_throw_object64(c,eh,object,info,throw_base);
    return rc?rc:se_eh_transfer64(c);
}

/* VCRUNTIME140 __CxxFrameHandler3(ExceptionRecord,EstablisherFrame,
 * ContextRecord,DispatcherContext): search-phase decision for one frame. */
static inline int se_eh_cxx_frame_handler3_import64(SeCpu *c,SeEhState64 *eh){
    if(c->error)return c->error;
    if(!eh||!eh->image.exception_size)return c->error=SE_TARGET;
    uint64_t record=se_winarg(c,0),establisher=se_winarg(c,1),context=se_winarg(c,2),dc=se_winarg(c,3);
    if(c->error)return c->error;
    if(!se_ptr(c,c->r[4],8,0))return c->error;
    if(!record||!dc||!se_ptr(c,dc,SE_DC64_ScopeIndex+4,0))return c->error?c->error:SE_TARGET;
    if(eh->cxx_modules||eh->cxx_module_count){
        const SeCxxModule64*owner;
        uint64_t control=se_u64(c,dc+SE_DC64_ControlPc),base=se_u64(c,dc+SE_DC64_ImageBase);
        if(c->error||se_cxx_module_at64(c,eh->cxx_modules,eh->cxx_module_count,control,&owner))return c->error;
        if(owner->module.image.image_base!=base)return c->error=SE_TARGET;
    }
    uint32_t unwind_flags=se_u32(c,record+SE_EXR64_Flags);
    if(c->error)return c->error;
    if(unwind_flags&(SE_SEH_UNWINDING|SE_SEH_EXIT_UNWIND)){
        if(unwind_flags&SE_SEH_STACK_INVALID)return c->error=SE_TARGET;
        uint64_t base=se_u64(c,dc+SE_DC64_ImageBase),pc=se_u64(c,dc+SE_DC64_ControlPc);
        uint64_t hd=se_u64(c,dc+SE_DC64_HandlerData),tip=se_u64(c,dc+SE_DC64_TargetIp);
        uint32_t rva=se_u32(c,hd);SeCxxFuncInfo64 fi;
        if(c->error||!rva||se_cxx_read_funcinfo64(c,base,base+rva,&fi))return c->error?c->error:(c->error=SE_TARGET);
        int32_t state=-1,to=-1;
        if(se_cxx_state_for_ip64(c,&fi,pc,base,&state))return c->error;
        if(unwind_flags&SE_SEH_TARGET_UNWIND)
            if(se_cxx_state_for_ip64(c,&fi,tip,base,&to))return c->error;
        if(to>state)return c->error=SE_TARGET;
        SeCxxPlan64 plan;memset(&plan,0,sizeof plan);
        if(se_cxx_emit_unwind64(c,base,&fi,state,to,establisher,&plan))return c->error=SE_TARGET;
        SeContext64 owner;
        if(se_rtlux_context_read64(c,context,&owner))return c->error;
        ++se_eh_unwind_depth64;
        for(unsigned k=0;k<plan.count;k++){
            uint64_t result;
            uint64_t regs[16];uint8_t xmm[16][16];uint32_t mxcsr=c->mxcsr;
            memcpy(regs,c->r,sizeof regs);memcpy(xmm,c->xmm,sizeof xmm);
            for(unsigned n=0;n<16;n++)if(se_unwind_nv64(n))c->r[n]=owner.r[n];
            memcpy(c->xmm+6,owner.xmm+6,160);c->mxcsr=owner.mxcsr;
            int rc=se_eh_cleanup_call64(c,plan.acts[k].target,establisher,establisher,NULL,&result,NULL);
            memcpy(c->r,regs,sizeof regs);memcpy(c->xmm,xmm,sizeof xmm);c->mxcsr=mxcsr;
            if(rc){--se_eh_unwind_depth64;return c->error?c->error:(c->error=SE_TARGET);}
        }
        --se_eh_unwind_depth64;
        return se_crt_return(c,SE_SEH_CONTINUE_SEARCH);
    }
    if((uint32_t)se_load(c,record,4)!=SE_CXX_EXCEPTION_CODE)return c->error=SE_TARGET;
    uint32_t flags=(uint32_t)se_load(c,record+SE_EXR64_Flags,4);
    if(c->error)return c->error;
    if(flags&(SE_SEH_UNWINDING|SE_SEH_EXIT_UNWIND|SE_SEH_TARGET_UNWIND|
              SE_SEH_STACK_INVALID|SE_SEH_FLAG_COLLIDED_UNWIND))
        return c->error=SE_TARGET; /* unwind phase is driven by the throw glue */
    uint64_t control=se_load(c,dc+SE_DC64_ControlPc,8);
    uint64_t handler_data=se_load(c,dc+SE_DC64_HandlerData,8);
    uint64_t object=se_load(c,record+40,8),info=se_load(c,record+48,8);
    if(c->error)return c->error;
    if(!object||!info)return c->error=SE_TARGET;
    uint32_t fi_rva=(uint32_t)se_load(c,handler_data,4);
    if(c->error)return c->error;
    uint64_t frame_base=se_u64(c,dc+SE_DC64_ImageBase);
    if(c->error||!frame_base)return c->error=c->error?c->error:SE_TARGET;
    SeCxxFuncInfo64 fi;
    if(se_cxx_read_funcinfo64(c,frame_base,frame_base+fi_rva,&fi))
        return c->error=SE_TARGET;
    int32_t state=-1;
    if(se_cxx_state_for_ip64(c,&fi,control,frame_base,&state))return c->error;
    SeCxxMatch64 m;
    uint64_t throw_base=se_load(c,record+56,8);
    if(c->error||!throw_base)return c->error=c->error?c->error:SE_TARGET;
    if(se_cxx_search_frame_bases64(c,frame_base,throw_base,&fi,state,info,object,&m))
        return c->error;
    if(!m.catch_rva)return se_crt_return(c,SE_SEH_CONTINUE_SEARCH);
    se_store(c,dc+SE_DC64_ScopeIndex,m.try_index+1,4);
    if(c->error)return c->error;
    return se_crt_return(c,SE_SEH_EXECUTE_HANDLER);
}

/* KERNEL32 RaiseException (non-C++ codes): SEH raise dispatch through the
 * shared filter/funclet callback.  The verified thread-name scope of
 * thread_name_exception64.h stays routed ahead of this when it applies. */
static inline int se_eh_raise_exception_import64(SeCpu *c,SeEhState64 *eh){
    if(!eh||!eh->image.exception_size||se_eh_filter_depth64)return c->error=SE_TARGET;
    SeRaiseTransfer64 transfer;
    int rc=se_raise_exception_result64(c,&eh->image,&eh->handlers,se_eh_filter_call64,
        se_eh_unhandled_raise64,eh,eh->cxx_modules,eh->cxx_module_count,&transfer);
    if(rc||transfer.returned)return rc;
    se_eh_destination64=(SeCxxCatchFrame64){.frame=transfer.frame};
    return se_eh_transfer64(c);
}

/* KERNEL32 Rtl and UnhandledExceptionFilter imports on the staged exception
 * directory. */
static inline int se_eh_capture_context_import64(SeCpu *c,SeEhState64 *eh){
    if(!eh)return SE_TARGET;
    return se_seh_capture_context_import64(c);
}
static inline int se_eh_lookup_function_entry_import64(SeCpu *c,SeEhState64 *eh){
    if(!eh)return c->error=SE_TARGET;
    if(eh->modules||eh->module_count)
        return se_seh_lookup_function_entry_modules_import64(c,eh->modules,eh->module_count);
    if(!eh->image.exception_size)return c->error=SE_TARGET;
    return se_seh_lookup_function_entry_import64(c,&eh->image);
}
static inline int se_eh_virtual_unwind_import64(SeCpu *c,SeEhState64 *eh){
    if(!eh)return SE_TARGET;
    return se_seh_virtual_unwind_import64(c);
}
static inline int se_eh_capture_stack_back_trace_import64(SeCpu *c,SeEhState64 *eh){
    if(!eh||!eh->image.exception_size)return SE_TARGET;
    return se_seh_capture_stack_back_trace_import64(c,&eh->image);
}
static inline int se_eh_set_unhandled_filter_import64(SeCpu *c,SeEhState64 *eh){
    if(!eh)return SE_TARGET;
    return se_seh_set_unhandled_filter_import64(c,&eh->unhandled);
}
static inline int se_eh_unhandled_filter_import64(SeCpu *c,SeEhState64 *eh){
    if(c->error)return c->error;
    if(!eh)return c->error=SE_TARGET;
    uint64_t pointers=se_winarg(c,0),result=SE_SEH_EXECUTE;
    if(c->error||!se_ptr(c,c->r[4],8,0))return c->error;
    if(eh->unhandled.filter){
        int rc=se_eh_top_filter_call64(c,eh->unhandled.filter,pointers,&result);
        if(rc||c->error)return c->error?c->error:rc;
        if((int32_t)result<SE_SEH_RESUME||(int32_t)result>SE_SEH_EXECUTE)return c->error=SE_TARGET;
    }
    /* A top filter's CONTINUE_SEARCH asks UEF to use its default policy.
       In this declared no-debugger/no-WER-UI profile that is EXECUTE_HANDLER. */
    return se_crt_return(c,(int32_t)result==SE_SEH_CONTINUE?SE_SEH_EXECUTE:(uint32_t)result);
}
/* Four-argument language-handler invocation uses the same owned lifted
 * dispatcher as filters/destructors. R8/R9 are restored around the call. */
static inline int se_eh_unwind_handler_call64(SeCpu*c,uint64_t handler,uint64_t record,
        uint64_t frame,uint64_t context,uint64_t dc,int32_t*disposition){
    uint64_t r8=c->r[8],r9=c->r[9],result=0;SeContext64 owner;
    if(se_rtlux_context_read64(c,context,&owner))return c->error;
    c->r[8]=context;c->r[9]=dc;
    int rc=se_eh_guest_frame_call64(c,handler,record,frame,&owner,&result);
    c->r[8]=r8;c->r[9]=r9;
    if(rc)return rc;*disposition=(int32_t)result;return 0;
}
static inline int se_eh_rtl_unwind_ex_import64(SeCpu*c,SeEhState64*eh){
    if(c->error)return c->error;
    /* Raw target unwind inside a live catch needs catch-state persistence;
     * retain the accepted nested-EH worker's explicit guard. */
    if(!eh||(se_eh_catch64&&se_eh_catch64->cpu==c))return c->error=SE_TARGET;
    int rc=se_rtl_unwind_ex_with_exit_import64(c,eh->modules,eh->module_count,
            &eh->image,se_eh_unwind_handler_call64,se_eh_unhandled_unwind64,eh);
    return rc?rc:se_eh_transfer64(c);
}
#endif
