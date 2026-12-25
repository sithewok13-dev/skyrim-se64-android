#define _GNU_SOURCE
#include "direct_memory64.h"
#include <errno.h>
#include <unistd.h>
#include <stdlib.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define SE_DIRECT_ASAN64 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#define SE_DIRECT_ASAN64 1
#endif
/* Reject mixed builds too: an uninstrumented provider linked into an ASan
 * process must not reserve shadow memory. Never opt out of ASan interception. */
#if defined(__APPLE__)
/* Added (iOS): ld64 refuses a weak reference that no linked image defines, so
 * the ASan runtime is looked up at run time instead. */
#include <dlfcn.h>
#else
extern void __asan_init(void) __attribute__((weak));
#endif
/* 4 KiB is a declared profile. A 16 KiB host cannot independently protect a
 * 4 KiB guest page, so reject it before any mapping instead of rounding. */
static int span(uint64_t base,uint64_t size){
    return sysconf(_SC_PAGESIZE)==4096&&base>=65536&&!(base&4095)&&size&&!(size&4095)&&base<SE_DIRECT_CEILING64&&size<=SE_DIRECT_CEILING64-base&&size<=SIZE_MAX;
}
static int prot(int p){return p==PROT_NONE||p==PROT_READ||p==(PROT_READ|PROT_WRITE);}
int se_direct_map64(SeDirectMapping64*out,uint64_t base,uint64_t size,int p){
#ifdef SE_DIRECT_ASAN64
    (void)out;(void)base;(void)size;(void)p;errno=ENOTSUP;return SE_TARGET;
#else
#if defined(__APPLE__)
    if(dlsym(RTLD_DEFAULT,"__asan_init")){errno=ENOTSUP;return SE_TARGET;}
#else
    if(__asan_init){errno=ENOTSUP;return SE_TARGET;}
#endif
    if(!out||out->data||!span(base,size)||!prot(p)){errno=EINVAL;return SE_TARGET;}
    void*q=mmap((void*)(uintptr_t)base,(size_t)size,p,MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE|MAP_FIXED_NOREPLACE,-1,0);
    if(q==MAP_FAILED)return SE_TARGET;
    if((uintptr_t)q!=base){munmap(q,(size_t)size);errno=ENOTSUP;return SE_TARGET;}
    *out=(SeDirectMapping64){base,size,q};return SE_OK;
#endif
}
static int inside(const SeDirectMapping64*m,uint64_t off,uint64_t size){
    return m&&m->data&&(uintptr_t)m->data==m->base&&span(m->base,m->size)&&!(off&4095)&&size&&!(size&4095)&&off<=m->size&&size<=m->size-off;
}
int se_direct_protect64(const SeDirectMapping64*m,uint64_t off,uint64_t size,int p){
    if(!inside(m,off,size)||!prot(p)){errno=EINVAL;return SE_TARGET;}
    return mprotect((uint8_t*)m->data+off,(size_t)size,p)?SE_TARGET:SE_OK;
}
int se_direct_decommit64(const SeDirectMapping64*m,uint64_t off,uint64_t size){
    if(!inside(m,off,size)){errno=EINVAL;return SE_TARGET;}
    /* Discard first, so failure cannot silently change permissions. A later
     * mprotect failure is a diagnosed stop; no transactional kernel claim. */
    if(madvise((uint8_t*)m->data+off,(size_t)size,MADV_DONTNEED))return SE_TARGET;
    return se_direct_protect64(m,off,size,PROT_NONE);
}
int se_direct_unmap64(SeDirectMapping64*m){
    if(!m||!m->data||!span(m->base,m->size)||(uintptr_t)m->data!=m->base){errno=EINVAL;return SE_TARGET;}
    if(munmap(m->data,(size_t)m->size))return SE_TARGET;
    memset(m,0,sizeof(*m));return SE_OK;
}
int se_direct_regions64(const SeCpu*c,int page_exact){
    if(!c||!c->regions||c->region_gate||c->region_count_shared)return SE_TARGET;
    for(size_t i=0;i<c->region_count;++i){const SeRegion*r=&c->regions[i];
        if(!r->size||r->base<65536||r->base>=SE_DIRECT_CEILING64||r->size>SE_DIRECT_CEILING64-r->base||(uintptr_t)r->data!=r->base)return SE_TARGET;
        if(page_exact&&((r->base|r->size)&4095))return SE_TARGET;
        for(size_t j=0;j<i;++j)if(r->base<c->regions[j].base+c->regions[j].size&&c->regions[j].base<r->base+r->size)return SE_TARGET;
    }
    SeShadowPlatform64*s=se_shadow_platform64((SeCpu*)c);
    return s&&(s->observer||s->trace)?SE_TARGET:SE_OK;
}
/* The process owner serializes installation/restoration with every other
 * signal owner. TLS isolates the jump destination; concurrent ownership and
 * foreign host faults are intentionally NOT a supported execution profile. */
static __thread sigjmp_buf *active;
static __thread SeCpu *cpu;
static __thread SeDirectFault64 *fault;
static void handler(int sig,siginfo_t*info,void*context){
    (void)context;
    if(active&&cpu&&info&&info->si_code>0&&(uintptr_t)info->si_addr<SE_DIRECT_CEILING64){
        if(fault){fault->address=(uint64_t)(uintptr_t)info->si_addr;fault->rip=cpu->rip;fault->signal_number=sig;fault->signal_code=info->si_code;}
        cpu->error=SE_MEMORY;siglongjmp(*active,1);
    }
    _exit(128+sig);
}
int se_direct_run64(SeCpu*c,SeDirectCallback64 callback,void*data,SeDirectFault64*out){
    if(c&&c->error)return c->error;
    if(!c||!callback||active||se_direct_regions64(c,1))return c?c->error=SE_TARGET:SE_TARGET;
    struct sigaction oldseg,oldbus,action;memset(&action,0,sizeof(action));sigemptyset(&action.sa_mask);action.sa_sigaction=handler;action.sa_flags=SA_SIGINFO;
    if(sigaction(SIGSEGV,&action,&oldseg))return c->error=SE_TARGET;
    if(sigaction(SIGBUS,&action,&oldbus)){sigaction(SIGSEGV,&oldseg,NULL);return c->error=SE_TARGET;}
    sigjmp_buf jump;int rc;
    cpu=c;fault=out;if(out)memset(out,0,sizeof(*out));
    if(sigsetjmp(jump,1)){rc=SE_MEMORY;}
    else{active=&jump;rc=callback(c,data);}
    active=NULL;cpu=NULL;fault=NULL;
    int bus_rc=sigaction(SIGBUS,&oldbus,NULL);
    int segv_rc=sigaction(SIGSEGV,&oldseg,NULL);
    if(bus_rc||segv_rc)return c->error=SE_TARGET;
    return rc;
}
