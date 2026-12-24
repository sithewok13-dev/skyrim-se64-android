/* Read-only MSVC x64 throw metadata helpers. Dispatch/funclets are intentionally
 * left to the owner because entering them must use the active lifted dispatcher. */
#ifndef SE64_CXX_EH64_H
#define SE64_CXX_EH64_H
#include "runtime.h"
#include "abi.h"
typedef struct { uint64_t type_descriptor, object; uint32_t properties,size; int32_t mdisp,pdisp,vdisp,copy_rva; } SeCatchable64;
enum { SE_CXX_EXCEPTION_CODE=0xe06d7363, SE_CXX_EXCEPTION_MAGIC=0x19930520,
       SE_CXX_EXCEPTION_RECORD64_SIZE=0x98 };

/* EXCEPTION_RECORD64 layout. This helper writes only the four MSVC C++
 * parameters needed by the guest dispatcher; all remaining information slots
 * are zeroed. record must name writable guest storage. */
static inline int se_cxx_build_exception_record64(SeCpu*c,uint64_t record,
        uint64_t object,uint64_t throw_info,uint64_t image_base,uint64_t throw_pc){
    if(!record||!object||!throw_info||!image_base)return c->error=SE_TARGET;
    uint8_t*p=se_ptr(c,record,SE_CXX_EXCEPTION_RECORD64_SIZE,1);if(!p)return c->error;
    memset(p,0,SE_CXX_EXCEPTION_RECORD64_SIZE);
    se_store(c,record,SE_CXX_EXCEPTION_CODE,4);
    se_store(c,record+16,throw_pc,8);
    se_store(c,record+24,4,4);
    se_store(c,record+32,SE_CXX_EXCEPTION_MAGIC,8);
    se_store(c,record+40,object,8);
    se_store(c,record+48,throw_info,8);
    se_store(c,record+56,image_base,8);
    return c->error;
}

/* Run an original guest unwind/catch funclet through the active lifted-code
 * dispatcher. The requested profile uses RCX for its first value and RDX for
 * the establisher frame. A funclet may mutate guest memory, but its temporary
 * CPU state is not allowed to leak into the caller. */
static inline int se_cxx_call_funclet64(SeCpu*c,uint64_t target,uint64_t first,
                                        uint64_t establisher){
    if(!target||!c->dispatch||c->call_depth>=c->call_limit)
        return c->error=SE_TARGET;
    uint64_t regs[16],rip=c->rip,flags=c->flags,defined=c->defined_flags;
    uint8_t xmm[16][16];uint32_t mxcsr=c->mxcsr;
    memcpy(regs,c->r,sizeof regs);memcpy(xmm,c->xmm,sizeof xmm);
    c->r[1]=first;c->r[2]=establisher;
    int rc=se_host_call64(c,target,UINT64_C(0xfffffffffffffff1));
    /* A real return pops the sentinel and leaves RSP where the call started. */
    if(!rc&&c->r[4]!=regs[4])rc=SE_TARGET;
    memcpy(c->r,regs,sizeof regs);memcpy(c->xmm,xmm,sizeof xmm);
    c->rip=rip;c->flags=flags;c->defined_flags=defined;c->mxcsr=mxcsr;
    if(rc)return c->error=rc;
    return SE_OK;
}
static inline int se_cxx_name64(SeCpu*c,uint64_t image_base,uint64_t td,char*out,size_t cap){
    (void)image_base;
    if(!td||!out||cap<2)return SE_TARGET;
    for(size_t k=0;k+1<cap;k++){out[k]=(char)se_load(c,td+16+k,1);if(c->error)return c->error;if(!out[k])return SE_OK;}
    out[cap-1]=0;return SE_TARGET;
}
static inline uint64_t se_cxx_rva64(uint64_t base,int32_t rva){
    if(rva>=0)return base+(uint32_t)rva;
    return base-(uint32_t)(-(int64_t)rva);
}
static inline int se_cxx_catchable64(SeCpu*c,uint64_t base,uint64_t throw_info,unsigned index,SeCatchable64*out){
    if(!throw_info||index>=64)return SE_TARGET;
    int32_t cta=(int32_t)se_load(c,throw_info+12,4);if(c->error||cta<=0)return SE_TARGET;
    uint64_t a=se_cxx_rva64(base,cta);uint32_t n=(uint32_t)se_load(c,a,4);if(c->error||!n||n>64||index>=n)return SE_TARGET;
    int32_t cr=(int32_t)se_load(c,a+4+4*(uint64_t)index,4);if(c->error||cr<=0)return SE_TARGET;
    uint64_t q=se_cxx_rva64(base,cr);uint32_t props=(uint32_t)se_load(c,q,4);int32_t tr=(int32_t)se_load(c,q+4,4);
    out->mdisp=(int32_t)se_load(c,q+8,4);out->pdisp=(int32_t)se_load(c,q+12,4);out->vdisp=(int32_t)se_load(c,q+16,4);
    out->size=(uint32_t)se_load(c,q+20,4);out->copy_rva=(int32_t)se_load(c,q+24,4);out->properties=props;
    if(c->error||tr<=0||!out->size)return SE_TARGET;out->type_descriptor=se_cxx_rva64(base,tr);return SE_OK;
}
/* Catch matching follows the thrown object's CatchableTypeArray: an exact
 * descriptor match includes its listed public bases. The caller performs the
 * HandlerType visibility/adjective checks before asking for this match. */
static inline int se_cxx_find_catch64(SeCpu*c,uint64_t base,uint64_t throw_info,uint64_t wanted_type,unsigned*index,SeCatchable64*found){
    if(!wanted_type)return 1; /* catch(...) */
    int32_t cta=(int32_t)se_load(c,throw_info+12,4);if(c->error||cta<=0)return -1;
    uint64_t a=se_cxx_rva64(base,cta);uint32_t n=(uint32_t)se_load(c,a,4);if(c->error||!n||n>64)return -1;
    char wanted[256],actual[256];if(se_cxx_name64(c,base,wanted_type,wanted,sizeof wanted))return -1;
    for(uint32_t k=0;k<n;k++){SeCatchable64 ct;if(se_cxx_catchable64(c,base,throw_info,k,&ct))return -1;
        if(se_cxx_name64(c,base,ct.type_descriptor,actual,sizeof actual))return -1;
        if(!strcmp(wanted,actual)){*index=k;*found=ct;return 1;}}
    return 0;
}
static inline int se_cxx_adjust_object64(SeCpu*c,uint64_t object,const SeCatchable64*ct,uint64_t*out){
    if(!ct||!out||ct->mdisp<0)return SE_TARGET;uint64_t p=object+(uint32_t)ct->mdisp;
    if(ct->pdisp>=0){uint64_t vb=se_load(c,object+(uint32_t)ct->pdisp,8);if(c->error)return c->error;
        int32_t d=(int32_t)se_load(c,vb+(uint32_t)ct->vdisp,4);if(c->error)return c->error;
        if(d<0&&p<(uint32_t)(-d))return SE_TARGET;p=(uint64_t)((int64_t)p+d);}
    *out=p;return SE_OK;
}
#endif
