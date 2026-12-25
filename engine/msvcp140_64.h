/* Typed guest MSVCP140 slice 1 (x64): locale core (global/classic _Locimp, id
 * counter, _Lockit), ios_base/basic_ios<char>, basic_streambuf<char> base class,
 * basic_istream<char> ctor/dtor (non-virtual-base-constructing form) and the
 * codecvt<char,char,mbstate_t> facet (lazy _Getcat), per the Microsoft STL
 * sources in notes/msstl (cited as file:line in result.json). The import
 * thunks 0x7001001xxx of the image are dispatched here; vftables in a guest
 * data region point at internal VTHUNK entries (16 bytes each).
 * Explicit STL throws may bind to msvcp_throw64.h through throw_export;
 * unbound throws and stream error-mask throws stop. Not claimed: standard streams (_Stdstr>0), iosarray/callback lists, nested guest
 * virtual calls (xsgetn/xsputn/uflow with data to move), locale names, other
 * facets, wide/ushort variants, RTTI of these classes, vbase-constructing
 * istream ctor (hidden flag != 0), std::locale::global/atexit cleanup.
 *
 * Slice 3 (round21:se64-glm-msvcp3): the basic_ostream<char>/ostringstream
 * write path the ContentCatalog/JsonCpp/new-game formatting needs: sputc/sputn/
 * _Pninc, base xsputn, _Osfx/flush, basic_ostream ctor/dtor, basic_iostream
 * ctor/dtor, operator<< for ios_base manipulators / int / streambuf*, setw
 * (its _Smanip function pointer is a VTHUNK entry), codecvt::unshift,
 * uncaught_exception, _Lock/_Unlock_shared_ptr_spin_lock and the STL throw
 * helpers (_Xlength_error/_Xbad_alloc/_Xout_of_range/_Xinvalid_argument/
 * _Xbad_function_call = [[noreturn]] C++ throws through an optional typed
 * EH hook; unbound embeddings retain explicit stops). Formatting follows the num_put C-locale pattern table
 * (C++11 [facet.num.put.fmtflags]/[facet.num.put.virtuals]); width/flags/fill
 * live in the ios_base virtual base found via the object vbptr (vbtable[1]).
 *
 * Slice 4 (se64-glm-msvcprest): exported codecvt<char>::in / codecvt<char>::out
 * thunks (0x70010013a0/0x70010013b0) forward to the virtual do_in/do_out at
 * facet-vtable +48/+56; the only statically reachable unrouted imports (the
 * game vtable at 0x141935be8 dispatches into 0x140a5c9b0/0x140a5ce90 which call
 * them). The remaining seven exports now have bounded C-locale/native-entropy
 * handlers below (se64-sol-importcensus); locale-rest64.md states their limits.
 * Static references do not establish game execution or main-path coverage. */
#ifndef SE64_MSVCP140_64_H
#define SE64_MSVCP140_64_H
#include "heap64.h"
#include "abi.h"
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#define SE_MSVCP64_DATA UINT64_C(0x7f40000000)
#define SE_MSVCP64_VTHUNK UINT64_C(0x7f41000000)
#define SE_MSVCP64_IDCELL UINT64_C(0x70010014a0)
enum{SE_MSVCP64_SIZE=0x1000,SE_MSVCP64_VTHUNKS=28,
 /* data-region offsets */
 MP_GLOBAL=0x00,MP_CLOC=0x08,MP_CLASSIC=0x10,MP_IDCNT=0x20,MP_VFT_IOS=0x48,MP_VFT_LOCIMP=0x58,MP_VFT_CC=0x78,MP_VFT_SB=0xd8,MP_VBT_IS=0x160,MP_SCRATCH=0x200,
 /* slice 3: guest-visible scratch field buffer for one formatted insertion */
 MP_SCRATCH_CAP=0x200,
 /* _Locimp (facet 16B + vec,count,catmask,xparent,_Yarn<char>) */
 LI_REFS=8,LI_VEC=16,LI_COUNT=24,LI_CATMASK=32,LI_XPARENT=36,LI_NAME=40,LI_NUL=48,LI_SIZE=56,
 LOC_ALL=0x3f,X_CTYPE=2,
 /* vthunk indexes */
 VT_IOS_DTOR=0,VT_LI_DTOR,VT_INCREF,VT_DECREF,VT_CC_DTOR,VT_CC_NOCONV,VT_CC_MAXLEN,VT_CC_ENC,VT_CC_IN,VT_CC_OUT,VT_CC_UNSHIFT,VT_CC_LENGTH,
 VT_SB_DTOR,VT_SB_LOCK,VT_SB_UNLOCK,VT_SB_OVERFLOW,VT_SB_PBACKFAIL,VT_SB_SHOWMANYC,VT_SB_UNDERFLOW,VT_SB_UFLOW,VT_SB_XSGETN,VT_SB_XSPUTN,VT_SB_SEEKOFF,VT_SB_SEEKPOS,VT_SB_SETBUF,VT_SB_SYNC,VT_SB_IMBUE,VT_SETW};
_Static_assert(SE_HOST_RETURN_MARKER_EXACT64(SE_MSVCP64_VTHUNK+16u*SE_MSVCP64_VTHUNKS),"the msvcp140 return marker must be listed in runtime.h");
typedef struct SeMsvcp64{
 uint8_t data[SE_MSVCP64_SIZE];uint8_t idcell[8];SeHeap*heap;SeCrt*crt;
 unsigned lock_depth[4]; /* _Lockit: guest threads are turn-serialized; depth counter only, no blocking */
 int (*throw_export)(SeCpu*,void*,unsigned);void*throw_context;
 unsigned spin_depth; /* _Lock/_Unlock_shared_ptr_spin_lock: same model (void(void) exports, turn-serialized guest) */
 /* Explicit current-locale profile. The embedder must clear this before a
  * non-C setlocale; the existing locale bridge only admits C. */
 unsigned c_locale_profile;
 int (*entropy)(void*,size_t); /* NULL selects native getentropy, never a PRNG */
}SeMsvcp64;
static inline uint64_t mp_vt(unsigned i){return SE_MSVCP64_VTHUNK+16u*i;}
static inline void mp_put(SeMsvcp64*s,unsigned off,uint64_t v){memcpy(s->data+off,&v,8);}
static inline int se_msvcp64_setup(SeCpu*c,SeMsvcp64*s,SeHeap*space,SeCrt*crt){
 if(c->error)return c->error;
 memset(s->data,0,sizeof s->data);memset(s->idcell,0,8);s->heap=space;s->crt=crt;memset(s->lock_depth,0,sizeof s->lock_depth);s->spin_depth=0;s->throw_export=NULL;s->throw_context=NULL;s->c_locale_profile=1;s->entropy=NULL;
 mp_put(s,MP_VFT_IOS,mp_vt(VT_IOS_DTOR));
 mp_put(s,MP_VFT_LOCIMP,mp_vt(VT_LI_DTOR));mp_put(s,MP_VFT_LOCIMP+8,mp_vt(VT_INCREF));mp_put(s,MP_VFT_LOCIMP+16,mp_vt(VT_DECREF));
 static const unsigned cc[10]={VT_CC_DTOR,VT_INCREF,VT_DECREF,VT_CC_NOCONV,VT_CC_MAXLEN,VT_CC_ENC,VT_CC_IN,VT_CC_OUT,VT_CC_UNSHIFT,VT_CC_LENGTH};
 for(unsigned i=0;i<10;++i)mp_put(s,MP_VFT_CC+8*i,mp_vt(cc[i]));
 for(unsigned i=0;i<15;++i)mp_put(s,MP_VFT_SB+8*i,mp_vt(VT_SB_DTOR+i));
 uint32_t vbt[2]={0,16};memcpy(s->data+MP_VBT_IS,vbt,8); /* istream: ios at +16 */
 if(se_heap_map(c,space,SE_MSVCP64_DATA,SE_MSVCP64_SIZE,s->data,0))return c->error;
 return se_heap_map(c,space,SE_MSVCP64_IDCELL,8,s->idcell,0);
}
#define MP_FAIL do{return c->error=SE_TARGET;}while(0)
static inline uint64_t mp_d(unsigned off){return SE_MSVCP64_DATA+off;}
static inline uint64_t mp_new(SeCpu*c,SeMsvcp64*s,uint64_t n){uint64_t p=se_heap_malloc(c,s->crt,s->heap,n);if(!p){c->error=SE_TARGET;}return p;}
static inline void mp_pop(SeCpu*c,uint64_t ra,uint64_t v){c->r[0]=v;c->rip=ra;c->r[4]+=8;}
static inline int mp_is_locimp(SeCpu*c,uint64_t p){return se_load(c,p,8)==mp_d(MP_VFT_LOCIMP);}
/* locale::_Init(bool incref) (src_locale0.cpp:_Init). Creates the classic _Locimp lazily:
 * global ref + classic_locale ref (+1 if incref). Allocation failure rolls back. */
static inline int mp_locale_init(SeCpu*c,SeMsvcp64*s,int incref,uint64_t*out){
 uint64_t g=se_load(c,mp_d(MP_GLOBAL),8);if(c->error)return c->error;
 if(!g){
  uint64_t p=mp_new(c,s,LI_SIZE);if(!p)return c->error;
  uint64_t n=mp_new(c,s,2);if(!n){se_heap_free(c,s->heap,p);c->error=SE_TARGET;return c->error;}
  se_store(c,p,mp_d(MP_VFT_LOCIMP),8);se_store(c,p+LI_REFS,2+(incref!=0),4); /* global + classic (+ caller) */
  se_store(c,p+LI_CATMASK,LOC_ALL,4);se_store(c,p+LI_NAME,n,8);se_store(c,n,'C',1);se_store(c,n+1,0,1); /* name "*" then assigned "C": net "C" */
  /* _Locimp(false): facet(1), name "*"; then _Setgloballocale (ref 1); catmask/name "C"; _Incref (classic) */
  se_store(c,mp_d(MP_GLOBAL),p,8);se_store(c,mp_d(MP_CLOC),p,8);se_store(c,mp_d(MP_CLASSIC)+8,p,8);
  g=p;
 }else if(incref){uint32_t r=(uint32_t)se_load(c,g+LI_REFS,4);se_store(c,g+LI_REFS,r+1,4);}
 *out=g;return c->error;
}
/* new locale (16B, _Ptr@8) */
static inline int mp_locale_new(SeCpu*c,SeMsvcp64*s,uint64_t*out){
 uint64_t l=mp_new(c,s,16);if(!l)return c->error;uint64_t p;
 if(mp_locale_init(c,s,1,&p)){se_heap_free(c,s->heap,l);return c->error;}
 se_store(c,l+8,p,8);*out=l;return c->error;
}
/* Destroy-locimp check (facet vector must be empty; only lazy facets exist) */
static inline int mp_locimp_free_ok(SeCpu*c,uint64_t p){
 if(se_load(c,p+LI_COUNT,8)||se_load(c,p+LI_VEC,8))return 0;return !c->error;
}
static inline int mp_locimp_free(SeCpu*c,SeMsvcp64*s,uint64_t p){
 uint64_t name=se_load(c,p+LI_NAME,8);if(name&&se_heap_free(c,s->heap,name))return c->error;
 return se_heap_free(c,s->heap,p);
}
/* ~locale + operator delete: validates, then mutates */
static inline int mp_locale_delete(SeCpu*c,SeMsvcp64*s,uint64_t l){
 uint64_t p=se_load(c,l+8,8);if(c->error)return c->error;
 if(!mp_is_locimp(c,p)||c->error)MP_FAIL;
 uint32_t r=(uint32_t)se_load(c,p+LI_REFS,4);if(!r)MP_FAIL;
 if(r==1&&!mp_locimp_free_ok(c,p))MP_FAIL;
 se_store(c,p+LI_REFS,r-1,4);if(r==1&&mp_locimp_free(c,s,p))return c->error;
 return se_heap_free(c,s->heap,l);
}
static inline uint32_t mp_u32(SeCpu*c,uint64_t a){return (uint32_t)se_load(c,a,4);}
/* streambuf: _Init() (inc_streambuf:264) */
static inline void mp_sb_init(SeCpu*c,uint64_t sb){
 se_store(c,sb+24,sb+8,8);se_store(c,sb+32,sb+16,8);se_store(c,sb+56,sb+40,8);se_store(c,sb+64,sb+48,8);se_store(c,sb+80,sb+72,8);se_store(c,sb+88,sb+76,8);
 for(unsigned o=8;o<=16;o+=8)se_store(c,sb+o,0,8);se_store(c,sb+40,0,8);se_store(c,sb+48,0,8);se_store(c,sb+72,0,4);se_store(c,sb+76,0,4);
}
static inline uint64_t mp_pp(SeCpu*c,uint64_t sb,unsigned indirect){uint64_t p=se_load(c,sb+indirect,8);return p;}
/* ===== slice 2: streambuf read path, istream sentry/_Ipfx, operator>>(float&) =====
 * Vtable slots of the real MSVC x64 basic_streambuf<char> (single dtor entry;
 * declaration order in notes/msstl/inc_streambuf): dtor+0 _Lock+8 _Unlock+16
 * overflow+24 pbackfail+32 showmanyc+40 underflow+48 uflow+56 xsgetn+64 xsputn+72
 * seekoff+80 seekpos+88 setbuf+96 sync+104 imbue+112. Slice 1's internal vftable
 * (MP_VFT_SB) uses exactly this order, so [vftable+48/56/64] is the underflow/
 * uflow/xsgetn slot for guest-EXE objects (basic_filebuf is single-inherited,
 * no vbase before the streambuf part) and for our own objects alike.
 * A nested virtual call first looks at the target: our own VTHUNK addresses are
 * executed directly (mp_virtual, dummy marker frame); anything else (recompiled
 * guest code of the image, e.g. basic_filebuf<char>::underflow) runs through
 * se_call so the guest dispatcher executes it. No real FILE buffer is modeled:
 * the filebuf's underflow/uflow that refills the get area is guest code. */
static inline int mp_virtual(SeCpu*c,SeMsvcp64*s,unsigned idx);
static inline int mp_vcall(SeCpu*c,SeMsvcp64*s,uint64_t vt,unsigned slot,uint64_t a1,uint64_t a2,uint64_t*ret){
 uint64_t f=se_load(c,vt+slot,8);if(c->error)return c->error;
 if(f>=SE_MSVCP64_VTHUNK&&f<SE_MSVCP64_VTHUNK+16u*SE_MSVCP64_VTHUNKS&&!((f-SE_MSVCP64_VTHUNK)&15)){
  uint64_t s1=c->r[1],s2=c->r[2],s4=c->r[4],sr=c->rip; /* round21:se64-glm-msvcp2 */
  se_store(c,s4-8,sr,8);if(c->error)return c->error; /* marker frame popped by mp_pop */
  c->r[4]-=8;c->r[1]=a1;c->r[2]=a2;
  int rc=mp_virtual(c,s,(unsigned)((f-SE_MSVCP64_VTHUNK)>>4));
  c->r[1]=s1;c->r[2]=s2;c->r[4]=s4;c->rip=sr;
  if(rc||c->error){c->error=c->error?c->error:SE_TARGET;return c->error;}
  *ret=c->r[0];return 0;
 }
 if(!c->dispatch)return c->error=SE_TARGET; /* guest code needs the interpreter */
 uint64_t s1=c->r[1],s2=c->r[2];c->r[1]=a1;c->r[2]=a2;
 uint64_t resume=SE_MSVCP64_VTHUNK+16u*SE_MSVCP64_VTHUNKS; /* never a thunk; return marker */
 int rc=se_host_call64(c,f,resume);
 c->r[1]=s1;c->r[2]=s2;
 if(rc||c->error){c->error=c->error?c->error:SE_TARGET;return c->error;}
 *ret=c->r[0];return 0;
}
static inline uint64_t mp_gptr(SeCpu*c,uint64_t sb){uint64_t gn=se_load(c,sb+56,8);if(c->error)return 0;return se_load(c,gn,8);}
static inline int32_t mp_gnavail(SeCpu*c,uint64_t sb){ /* _Gnavail (inc_streambuf:231) */
 uint64_t gn=se_load(c,sb+56,8),gc=se_load(c,sb+80,8);if(c->error)return 0;
 uint64_t p=se_load(c,gn,8);if(c->error||!p)return 0;
 return (int32_t)se_load(c,gc,4);
}
static inline int mp_gninc(SeCpu*c,uint64_t sb,uint64_t*old){ /* _Gninc (inc_streambuf:221) */
 uint64_t gn=se_load(c,sb+56,8),gc=se_load(c,sb+80,8);if(c->error)return c->error;
 uint64_t p=se_load(c,gn,8);uint32_t n=(uint32_t)se_load(c,gc,4);if(c->error)return c->error;
 se_store(c,gc,n-1u,4);se_store(c,gn,p+1,8);*old=p;return c->error;
}
static inline int mp_gnpreinc(SeCpu*c,uint64_t sb,uint64_t*nw){ /* _Gnpreinc (inc_streambuf:218) */
 uint64_t gn=se_load(c,sb+56,8),gc=se_load(c,sb+80,8);if(c->error)return c->error;
 uint64_t p=se_load(c,gn,8);uint32_t n=(uint32_t)se_load(c,gc,4);if(c->error)return c->error;
 se_store(c,gc,n-1u,4);se_store(c,gn,p+1,8);*nw=p+1;return c->error;
}
static inline int mp_sb_underflow(SeCpu*c,SeMsvcp64*s,uint64_t sb,uint64_t*ret){
 uint64_t vt=se_load(c,sb,8);if(c->error)return c->error;
 return mp_vcall(c,s,vt,48,sb,0,ret);
}
static inline int mp_sb_uflow(SeCpu*c,SeMsvcp64*s,uint64_t sb,uint64_t*ret){ /* uflow (inc_streambuf:302) */
 uint64_t u=UINT64_C(0xffffffff);if(mp_sb_underflow(c,s,sb,&u))return c->error;
 if(u==UINT64_C(0xffffffff)){*ret=u;return 0;}
 uint64_t old;if(mp_gninc(c,sb,&old))return c->error;
 *ret=(uint8_t)se_load(c,old,1);return c->error;
}
static inline int mp_sb_sgetc(SeCpu*c,SeMsvcp64*s,uint64_t sb,uint64_t*ret){ /* inc_streambuf:128 */
 int32_t n=mp_gnavail(c,sb);if(c->error)return c->error;
 if(n>0){uint64_t g=mp_gptr(c,sb);if(c->error)return c->error;*ret=(uint8_t)se_load(c,g,1);return c->error;}
 return mp_sb_underflow(c,s,sb,ret);
}
static inline int mp_sb_sbumpc(SeCpu*c,SeMsvcp64*s,uint64_t sb,uint64_t*ret){ /* inc_streambuf:124 */
 int32_t n=mp_gnavail(c,sb);if(c->error)return c->error;
 if(n>0){uint64_t old;if(mp_gninc(c,sb,&old))return c->error;*ret=(uint8_t)se_load(c,old,1);return c->error;}
 uint64_t vt=se_load(c,sb,8);if(c->error)return c->error;
 return mp_vcall(c,s,vt,56,sb,0,ret);
}
static inline int mp_sb_snextc(SeCpu*c,SeMsvcp64*s,uint64_t sb,uint64_t*ret){ /* inc_streambuf:137 */
 int32_t n=mp_gnavail(c,sb);if(c->error)return c->error;
 if(n>1){uint64_t nw;if(mp_gnpreinc(c,sb,&nw))return c->error;*ret=(uint8_t)se_load(c,nw,1);return c->error;}
 uint64_t b;if(mp_sb_sbumpc(c,s,sb,&b))return c->error;
 if(b==UINT64_C(0xffffffff)){*ret=b;return 0;}
 return mp_sb_sgetc(c,s,sb,ret);
}
/* basic_streambuf::xsgetn base loop (inc_streambuf:306): buffered copy plus
 * per-char uflow refill (virtual). Returns chars obtained. */
static inline int mp_sb_xsgetn(SeCpu*c,SeMsvcp64*s,uint64_t sb,uint64_t ptr,uint64_t count,uint64_t*got){
 if((int64_t)count<0)MP_FAIL;
 uint64_t start=ptr;
 while((int64_t)count>0){
  int32_t nav=mp_gnavail(c,sb);if(c->error)return c->error;
  if(nav>0){
   uint64_t n=(uint64_t)(int64_t)count<(uint64_t)(int64_t)nav?(uint64_t)(int64_t)count:(uint64_t)(int64_t)nav;
   uint64_t g=mp_gptr(c,sb);if(c->error)return c->error;
   uint8_t*src=se_ptr(c,g,n,0);uint8_t*dst=se_ptr(c,ptr,n,1);if(c->error)return c->error;
   memcpy(dst,src,n);
   uint64_t pn=se_load(c,sb+56,8),pc=se_load(c,sb+80,8);uint64_t v=se_load(c,pn,8);uint32_t cnt=mp_u32(c,pc);
   if(c->error)return c->error;
   se_store(c,pn,v+n,8);se_store(c,pc,cnt-(uint32_t)n,4);if(c->error)return c->error;
   ptr+=n;count-=n;
  }else{
   uint64_t meta;if(mp_sb_uflow(c,s,sb,&meta))return c->error;
   if(meta==UINT64_C(0xffffffff))break;
   se_store(c,ptr,meta,1);if(c->error)return c->error;++ptr;--count;
  }
 }
 *got=ptr-start;return 0;
}
/* ctype<char> classic "C" table, space class only (used by _Ipfx); identical to
 * the classic table bits for every 8-bit value: 0x09..0x0d and 0x20. */
static inline int mp_c_space(uint64_t ch){return ch==0x20||(ch>=0x09&&ch<=0x0d);}
static inline int mp_ios_setstate(SeCpu*c,SeMsvcp64*s,uint64_t ios,uint32_t st){ /* basic_ios::setstate via clear */
 uint32_t cur=mp_u32(c,ios+16),ex=mp_u32(c,ios+20);uint64_t sb=se_load(c,ios+72,8);if(c->error)return c->error;
 uint32_t ns=((cur|st)|(sb?0u:4u))&0x17u;if(ns&ex){c->error=SE_TARGET;return c->error;} /* would throw */
 se_store(c,ios+16,ns,4);return c->error;(void)s;
}
/* _Ipfx (inc_istream:121): !good -> setstate(failbit),false; tie must be NULL
 * (no ostream modeled); skipws via sgetc/snextc + classic ctype space class. */
static inline int mp_ipfx(SeCpu*c,SeMsvcp64*s,uint64_t is,int noskip,int*okout){
 uint64_t vbp=se_load(c,is,8);if(c->error)return c->error;
 int32_t d=(int32_t)se_load(c,vbp+4,4);if(c->error)return c->error;
 uint64_t ios=is+(uint64_t)(int64_t)d;
 uint32_t rs=mp_u32(c,ios+16),fl=mp_u32(c,ios+24);uint64_t tie=se_load(c,ios+80,8),sb=se_load(c,ios+72,8);if(c->error)return c->error;
 if(rs){if(mp_ios_setstate(c,s,ios,2))return c->error;*okout=0;return 0;}
 if(tie)MP_FAIL; /* tied ostream flush is outside the read profile */
 if(!noskip&&(fl&1u)&&sb){
  uint64_t meta;if(mp_sb_sgetc(c,s,sb,&meta))return c->error;
  for(;;){
   if(meta==UINT64_C(0xffffffff)){if(mp_ios_setstate(c,s,ios,3))return c->error;break;} /* eofbit|failbit */
   if(!mp_c_space(meta))break;
   if(mp_sb_snextc(c,s,sb,&meta))return c->error;
  }
 }
 *okout=(mp_u32(c,ios+16)==0);if(c->error)return c->error;return 0;
}
/* num_get C-locale float field scan over the streambuf: accepts the grammar
 * [+-]?(digits[.digits] | .digits)([eE][+-]?digits)? via peek (sgetc) and
 * advance (snextc), exactly like the istreambuf_iterator in MS xlocnum. The
 * terminating non-field char stays unconsumed. An exponent marker not followed
 * by (sign)digit cannot be put back without the pback path -> explicit stop. */
static inline int mp_scan_float(SeCpu*c,SeMsvcp64*s,uint64_t sb,char*buf,unsigned cap,unsigned*len,int*ateof){
 unsigned n=0;*ateof=0;int have_digit=0,have_dot=0,have_exp=0;
 uint64_t meta;if(mp_sb_sgetc(c,s,sb,&meta))return c->error;
 for(;;){
  if(meta==UINT64_C(0xffffffff)){*ateof=1;break;}
  uint64_t u=(uint8_t)meta;int take=0;
  if((u=='+'||u=='-')&&n==0)take=1;
  else if(u>='0'&&u<='9'){take=1;have_digit=1;}
  else if(u=='.'&&!have_dot&&!have_exp)take=1,have_dot=1;
  else if((u=='e'||u=='E')&&(have_digit||have_dot)&&!have_exp){
   uint64_t nxt;if(mp_sb_snextc(c,s,sb,&nxt))return c->error; /* consume marker, peek on */
   if(nxt==UINT64_C(0xffffffff))MP_FAIL; /* marker at eof: putback path unmodeled */
   uint64_t v=(uint8_t)nxt;
   if(v=='+'||v=='-'||(v>='0'&&v<='9')){
    if(n+2>=cap)MP_FAIL;buf[n++]=(char)u;have_exp=1;
    if(v=='+'||v=='-'){buf[n++]=(char)v;
     uint64_t d3;if(mp_sb_snextc(c,s,sb,&d3))return c->error;meta=d3;continue;}
    meta=nxt;continue;
   }
   MP_FAIL; /* marker followed by junk: needs sputbackc, unmodeled */
  }
  if(!take)break;
  if(n+1>=cap)MP_FAIL;buf[n++]=(char)u;
  if(mp_sb_snextc(c,s,sb,&meta))return c->error;
 }
 buf[n]=0;*len=n;return 0;
}
/* Slice 4: forward a facet virtual with stack arguments (do_in/do_out). The
 * public non-virtual codecvt::in()/out() place the 5th..8th parameters of the
 * nested virtual call in their own frame exactly like compiled MSVC code does;
 * both dispatch paths (our VTHUNK with a marker frame, guest code via se_call)
 * push a return address first, so the caller's stack slots at [rsp+0x28..0x40]
 * are copied down one slot to [rsp+0x20..0x38] (the Win64 home/shadow store of
 * the wrapper's own frame, caller-owned scratch) before the nested entry. */
static inline int mp_cc_forward(SeCpu*c,SeMsvcp64*s,uint64_t vt,unsigned slot,uint64_t*ret){
 uint64_t f=se_load(c,vt+slot,8);if(c->error)return c->error;
 uint64_t s4=c->r[4],s1=c->r[1],s2=c->r[2],sr=c->rip;
 for(unsigned i=0;i<4;++i){uint64_t v=se_load(c,s4+40+8u*i,8);if(c->error)return c->error;
  se_store(c,s4+32+8u*i,v,8);if(c->error)return c->error;}
 if(f>=SE_MSVCP64_VTHUNK&&f<SE_MSVCP64_VTHUNK+16u*SE_MSVCP64_VTHUNKS&&!((f-SE_MSVCP64_VTHUNK)&15)){
  se_store(c,s4-8,sr,8);if(c->error)return c->error; /* marker frame popped by mp_pop */
  c->r[4]-=8;
  int rc=mp_virtual(c,s,(unsigned)((f-SE_MSVCP64_VTHUNK)>>4));
  c->r[1]=s1;c->r[2]=s2;c->r[4]=s4;c->rip=sr;
  if(rc||c->error){c->error=c->error?c->error:SE_TARGET;return c->error;}
  *ret=c->r[0];return 0;
 }
 if(!c->dispatch)return c->error=SE_TARGET; /* guest code needs the interpreter */
 uint64_t resume=SE_MSVCP64_VTHUNK+16u*SE_MSVCP64_VTHUNKS; /* never a thunk; return marker */
 int rc=se_host_call64(c,f,resume);
 c->r[1]=s1;c->r[2]=s2;
 if(rc||c->error){c->error=c->error?c->error:SE_TARGET;return c->error;}
 *ret=c->r[0];return 0;
}
/* ---- exported functions ---- */
/* ===== slice 3: basic_ostream<char> / basic_ostringstream write path =====
 * ios_base flags (MSVC xiosbase): skipws 1 unitbuf 2 uppercase 4 showbase 8
 * showpoint 0x10 showpos 0x20 left 0x40 right 0x80 internal 0x100 dec 0x200
 * oct 0x400 hex 0x800 scientific 0x1000 fixed 0x2000 boolalpha 0x4000;
 * basefield 0xe00, adjustfield 0x1c0, floatfield 0x3000. */
enum{MP_F_SKIPWS=1,MP_F_UPPER=4,MP_F_SHOWBASE=8,MP_F_SHOWPOS=0x20,MP_F_LEFT=0x40,MP_F_RIGHT=0x80,
 MP_F_INTERNAL=0x100,MP_F_DEC=0x200,MP_F_OCT=0x400,MP_F_HEX=0x800,MP_F_BASE=0xe00,MP_F_ADJ=0x1c0};
/* ios_base virtual base of a basic_[io]stream-derived object: vbptr -> vbtable[1] */
static inline int mp_ios_of(SeCpu*c,uint64_t so,uint64_t*ios){
 uint64_t vbp=se_load(c,so,8);if(c->error)return c->error;
 int32_t d=(int32_t)se_load(c,vbp+4,4);if(c->error)return c->error;
 if(d<0||d>0x10000)MP_FAIL;*ios=so+(uint64_t)(int64_t)d;return 0;
}
/* basic_ios::init(sb) (MSVC <xiosbase>/basic_ios::init) as used by the exported
 * basic_istream/basic_ostream/basic_iostream ctors (hidden vbase flag == 0). */
static inline int mp_ios_init(SeCpu*c,SeMsvcp64*s,uint64_t ios,uint64_t sb){
 uint64_t l;if(mp_locale_new(c,s,&l))return c->error;
 se_store(c,ios+64,l,8);
 se_store(c,ios+8,0,8);se_store(c,ios+20,0,4);se_store(c,ios+24,0x201,4);
 se_store(c,ios+32,6,8);se_store(c,ios+40,0,8);se_store(c,ios+48,0,8);se_store(c,ios+56,0,8);
 se_store(c,ios+16,0,4);se_store(c,ios+72,sb,8);se_store(c,ios+80,0,8);se_store(c,ios+88,0x20,1);
 if(!sb){uint32_t st=mp_u32(c,ios+16),ex=mp_u32(c,ios+20);if(((st|4)&ex)){c->error=SE_TARGET;return c->error;}se_store(c,ios+16,st|4,4);}
 return c->error;
}
static inline uint64_t mp_sb_pptr(SeCpu*c,uint64_t sb){uint64_t pn=se_load(c,sb+64,8);if(c->error)return 0;return se_load(c,pn,8);}
static inline int32_t mp_sb_pnavail(SeCpu*c,uint64_t sb){ /* _Pnavail (inc_streambuf:239) */
 uint64_t pn=se_load(c,sb+64,8),pc=se_load(c,sb+88,8);if(c->error)return 0;
 uint64_t p=se_load(c,pn,8);if(c->error||!p)return 0;
 return (int32_t)se_load(c,pc,4);
}
static inline int mp_sb_pbump(SeCpu*c,uint64_t sb,int32_t n){ /* pbump (inc_streambuf:250) */
 uint64_t pn=se_load(c,sb+64,8),pc=se_load(c,sb+88,8);if(c->error)return c->error;
 uint64_t v=se_load(c,pn,8);uint32_t k=mp_u32(c,pc);if(c->error)return c->error;
 se_store(c,pn,v+(uint64_t)(int64_t)n,8);se_store(c,pc,k-(uint32_t)n,4);return c->error;
}
/* sputc (inc_streambuf:143): put area, else virtual overflow(ch) */
static inline int mp_sb_sputc(SeCpu*c,SeMsvcp64*s,uint64_t sb,uint64_t ch,uint64_t*ret){
 int32_t n=mp_sb_pnavail(c,sb);if(c->error)return c->error;
 if(n>0){
  uint64_t pn=se_load(c,sb+64,8),pc=se_load(c,sb+88,8);if(c->error)return c->error;
  uint64_t p=se_load(c,pn,8);uint32_t k=mp_u32(c,pc);if(c->error)return c->error;
  se_store(c,p,(uint8_t)ch,1);se_store(c,pn,p+1,8);se_store(c,pc,k-1u,4);if(c->error)return c->error;
  *ret=(uint8_t)ch;return 0;
 }
 uint64_t vt=se_load(c,sb,8);if(c->error)return c->error;
 return mp_vcall(c,s,vt,24,sb,ch,ret);
}
/* basic_streambuf::xsputn base loop (inc_streambuf:328): copy into the put area,
 * then one virtual overflow() per remaining char. Returns chars written. */
static inline int mp_sb_xsputn(SeCpu*c,SeMsvcp64*s,uint64_t sb,uint64_t ptr,uint64_t count,uint64_t*put){
 if((int64_t)count<0)MP_FAIL;
 uint64_t rem=count;
 while(rem){
  int32_t nav=mp_sb_pnavail(c,sb);if(c->error)return c->error;
  if(nav>0){
   uint64_t n=rem<(uint64_t)(int64_t)nav?rem:(uint64_t)(int64_t)nav;
   uint64_t pp=mp_sb_pptr(c,sb);if(c->error)return c->error;
   uint8_t*src=se_ptr(c,ptr,n,0);uint8_t*dst=se_ptr(c,pp,n,1);if(c->error)return c->error;
   memcpy(dst,src,n);
   uint64_t pn=se_load(c,sb+64,8),pc=se_load(c,sb+88,8);uint64_t v=se_load(c,pn,8);uint32_t k=mp_u32(c,pc);
   if(c->error)return c->error;
   se_store(c,pn,v+n,8);se_store(c,pc,k-(uint32_t)n,4);if(c->error)return c->error;
   ptr+=n;rem-=n;
  }else{
   uint64_t ch=(uint8_t)se_load(c,ptr,1);if(c->error)return c->error;
   uint64_t w;if(mp_sb_sputc(c,s,sb,ch,&w))return c->error; /* == overflow(ch) */
   if(w==UINT64_C(0xffffffff))break;
   ++ptr;--rem;
  }
 }
 *put=count-rem;return 0;
}
/* sputn (inc_streambuf:147): forwards to the virtual xsputn (slot 9, +72) */
static inline int mp_sb_sputn(SeCpu*c,SeMsvcp64*s,uint64_t sb,uint64_t ptr,uint64_t count,uint64_t*put){
 uint64_t vt=se_load(c,sb,8),s8=c->r[8];if(c->error)return c->error;
 c->r[8]=count;int rc=mp_vcall(c,s,vt,72,sb,ptr,put);c->r[8]=s8;return rc;
}
/* ostream sentry (MSVC <ostream> basic_ostream::sentry): _Ok(good()); a tied
 * ostream must be flushed -> outside this profile (no ostream modeled for tie). */
static inline int mp_ostream_sentry(SeCpu*c,SeMsvcp64*s,uint64_t ios,int*ok){
 uint32_t st=mp_u32(c,ios+16);if(c->error)return c->error;
 if(st){*ok=0;return 0;}
 if(se_load(c,ios+80,8))MP_FAIL;
 *ok=1;return 0;(void)s;
}
/* num_put<char>::put for a signed int (C++11 [facet.num.put.fmtflags] pattern
 * table, C locale): oct/hex/dec from basefield, showpos (dec only), showbase,
 * uppercase; then width+fill with adjustfield (internal pads after the sign /
 * base prefix), one sputn of the assembled field, width(0) afterwards. */
static inline int mp_put_int(SeCpu*c,SeMsvcp64*s,uint64_t os,uint64_t ios,int32_t v,uint64_t*ret){
 uint32_t fl=mp_u32(c,ios+24);uint64_t sb=se_load(c,ios+72,8);if(c->error)return c->error;
 if(!sb)MP_FAIL;
 uint32_t base=((fl&MP_F_BASE)==MP_F_OCT)?8u:((fl&MP_F_BASE)==MP_F_HEX)?16u:10u;
 const char*dl=(fl&MP_F_UPPER)?"0123456789ABCDEF":"0123456789abcdef";
 uint32_t mag=(uint32_t)v;int was0=(mag==0);unsigned neg=(base==10u&&v<0);
 if(neg)mag=0u-(uint32_t)v;
 char tmp[16];unsigned t=0;
 do{tmp[t++]=dl[mag%base];mag/=base;}while(mag);
 uint8_t out[MP_SCRATCH_CAP];unsigned n=0,p=0;
 if(neg)out[n++]='-';else if(base==10u&&(fl&MP_F_SHOWPOS))out[n++]='+';
 if((fl&MP_F_SHOWBASE)&&base==16u&&!was0){out[n++]='0';out[n++]=dl[16];}
 else if((fl&MP_F_SHOWBASE)&&base==8u&&!(t==1u&&tmp[0]=='0'))out[n++]='0';
 p=n;
 while(t)out[n++]=(uint8_t)tmp[--t];
 if(n>MP_SCRATCH_CAP)MP_FAIL;
 uint8_t fillc=(uint8_t)se_load(c,ios+88,1);if(c->error)return c->error;if(!fillc)fillc=' ';
 uint64_t wide=se_load(c,ios+40,8);if(c->error)return c->error;
 uint64_t pad=wide>n?wide-n:0;
 if(n+pad>MP_SCRATCH_CAP)MP_FAIL;
 uint8_t buf[MP_SCRATCH_CAP];unsigned m=0;
 if((fl&MP_F_LEFT)==MP_F_LEFT){memcpy(buf,out,n);m=n;for(uint64_t i=0;i<pad;++i)buf[m++]=fillc;}
 else if((fl&MP_F_INTERNAL)==MP_F_INTERNAL){memcpy(buf,out,p);m=p;for(uint64_t i=0;i<pad;++i)buf[m++]=fillc;memcpy(buf+m,out+p,n-p);m+=n-p;}
 else{for(uint64_t i=0;i<pad;++i)buf[m++]=fillc;memcpy(buf+m,out,n);m+=n;}
 uint64_t dst=mp_d(MP_SCRATCH);uint8_t*g=se_ptr(c,dst,m,1);if(c->error)return c->error;
 memcpy(g,buf,m);
 uint64_t w;if(mp_sb_sputn(c,s,sb,dst,m,&w))return c->error;
 se_store(c,ios+40,0,8);if(c->error)return c->error;
 if(w!=m&&mp_ios_setstate(c,s,ios,4))return c->error; /* short write -> badbit */
 *ret=os;return 0;
}
/* MSVC x64 _Locinfo: _Lockit is an int, then six pointer-aligned _Yarn
 * objects (pointer + one char/wchar + padding), each 16 bytes. _Cvtvec is
 * 44 bytes (Page, Mbcurmax, Isclocale, 32 lead-byte bits). No host wchar_t or
 * host locale structures cross the guest ABI. Source/limits: locale-rest64.md. */
static inline int mp_mbrtowc_c64(SeCpu*c){
 uint64_t n=se_winarg(c,2);if(c->error)return c->error;
 if(!n)return se_crt_return(c,0); /* no input, output, state or locale access */
 uint64_t src=se_winarg(c,1);uint8_t ch=(uint8_t)se_load(c,src,1);if(c->error)return c->error;
 if(ch){uint64_t loc=se_winarg(c,4);if(c->error)return c->error;
  if(!se_ptr(c,loc,44,0))return c->error;
  if(se_load(c,loc+8,4)!=1)return c->error=SE_TARGET;
 }
 uint64_t out=se_winarg(c,0);if(!se_ptr(c,out,2,1))return c->error;
 se_store(c,out,ch,2);return c->error?c->error:se_crt_return(c,ch?1:0);
}
static inline int mp_getcvt_c64(SeCpu*c,SeMsvcp64*s){
 if(!s->c_locale_profile)return c->error=SE_TARGET;
 uint64_t out=se_winarg(c,1);uint8_t*dest=se_ptr(c,out,44,1);if(!dest)return c->error;
 uint8_t cvt[44]={0};cvt[4]=1;cvt[8]=1;
 memcpy(dest,cvt,sizeof cvt);return se_crt_return(c,out); /* method: hidden result in RDX */
}
static inline int mp_locinfo_names_c64(SeCpu*c,SeMsvcp64*s,unsigned wide,unsigned months){
 if(!s->c_locale_profile||!s->heap)return c->error=SE_TARGET;
 static const char*const names[2]={
  ":Sun:Sunday:Mon:Monday:Tue:Tuesday:Wed:Wednesday:Thu:Thursday:Fri:Friday:Sat:Saturday",
  ":Jan:January:Feb:February:Mar:March:Apr:April:May:May:Jun:June:Jul:July:Aug:August:Sep:September:Oct:October:Nov:November:Dec:December"};
 uint64_t obj=se_winarg(c,0);unsigned offset=8+16*(months+2*wide);
 if(obj>UINT64_MAX-104||!se_ptr(c,obj,104,1))return c->error?c->error:(c->error=SE_MEMORY);
 uint64_t old=se_load(c,obj+offset,8);if(c->error)return c->error;
 /* A _Yarn pointer belongs to this heap, never a foreign/interior pointer. */
 if(old){int live=0;uint64_t old_bytes=0;SeHeap*h=s->heap;
  if(h->arena_data&&old>=h->arena_base&&old-h->arena_base<h->arena_size){SeArenaSlot64*b=se_arena_find64(h,old,0);if(b){live=1;old_bytes=b->request;}}
  else for(size_t i=h->base_count;i<h->count;++i)if(h->owned[i]&&h->regions[i].base==old){live=1;old_bytes=h->regions[i].size;break;}
  if(!live)return c->error=SE_TARGET;
  if(old<=obj+103&&(old>=obj||obj-old<old_bytes))return c->error=SE_TARGET; /* receiver cannot be its own owned string */
 }
 size_t n=strlen(names[months])+1,bytes=n*(wide?2u:1u);
 /* OOM/new-handler and allocation-failure fallback are outside this profile.
  * NULL CRT avoids changing guest errno on this explicit unsupported stop. */
 uint64_t fresh=se_heap_malloc(c,NULL,s->heap,bytes);if(!fresh)return c->error?c->error:(c->error=SE_TARGET);
 for(size_t i=0;i<n;++i)se_store(c,fresh+i*(wide?2u:1u),(unsigned char)names[months][i],wide?2u:1u);
 if(c->error)return c->error; /* fresh is an owned writable block */
 if(old&&se_heap_free(c,s->heap,old))return c->error;
 se_store(c,obj+offset,fresh,8);return c->error?c->error:se_crt_return(c,fresh);
}
static inline int mp_random_device64(SeCpu*c,SeMsvcp64*s){
#if defined(__APPLE__)
 /* Added (iOS): getentropy is in <sys/random.h>, which the iOS SDK lacks;
  * arc4random_buf reads the same kernel CSPRNG and cannot fail. */
 uint32_t value=0;int rc=s->entropy?s->entropy(&value,sizeof value):(arc4random_buf(&value,sizeof value),0);
#else
 uint32_t value=0;int rc=s->entropy?s->entropy(&value,sizeof value):getentropy(&value,sizeof value);
#endif
 /* rand_s failure would throw out_of_range. No fabricated value or fallback
  * generator: this unbound throw remains an explicit unchanged-state stop. */
 return rc?(c->error=SE_TARGET):se_crt_return(c,value);
}
static inline int mp_export(SeCpu*c,SeMsvcp64*s,unsigned n,int*handled){
 uint64_t ra=se_load(c,c->r[4],8);if(c->error)return c->error;
 uint64_t a0=c->r[1],a1=c->r[2],a2=c->r[8];(void)a2;
 switch(n){
 case 0x30:return mp_mbrtowc_c64(c);
 case 0x31:return mp_getcvt_c64(c,s);
 case 0x32:return mp_locinfo_names_c64(c,s,1,0);
 case 0x33:return mp_locinfo_names_c64(c,s,1,1);
 case 0x59:return mp_random_device64(c,s);
 case 0x5a:return mp_locinfo_names_c64(c,s,0,1);
 case 0x5b:return mp_locinfo_names_c64(c,s,0,0);
 case 0x09:{uint64_t w=se_load(c,a0+40,8);if(c->error)return c->error;mp_pop(c,ra,w);return 0;}
 case 0x0a:{uint64_t w=se_load(c,a0+40,8);if(c->error)return c->error;se_store(c,a0+40,a1,8);if(c->error)return c->error;mp_pop(c,ra,w);return 0;}
 case 0x0b:{ /* basic_streambuf() */
  uint64_t l;if(mp_locale_new(c,s,&l))return c->error;
  se_store(c,a0,mp_d(MP_VFT_SB),8);se_store(c,a0+96,l,8);mp_sb_init(c,a0);if(c->error)return c->error;mp_pop(c,ra,a0);return 0;}
 case 0x0c:{ /* ~basic_streambuf: vfptr=sb vftable; delete _Plocale */
  uint64_t l=se_load(c,a0+96,8);if(c->error)return c->error;
  se_store(c,a0,mp_d(MP_VFT_SB),8);if(l&&mp_locale_delete(c,s,l))return c->error;mp_pop(c,ra,a0);return 0;}
 case 0x1a:{ /* ~basic_ios -> ~ios_base: _Stdstr, _Calls, _Arr must be empty; delete _Ploc */
  if(se_load(c,a0+8,8)||se_load(c,a0+48,8)||se_load(c,a0+56,8)||c->error)MP_FAIL;
  uint64_t l=se_load(c,a0+64,8);if(c->error)return c->error;
  se_store(c,a0,mp_d(MP_VFT_IOS),8);if(l&&mp_locale_delete(c,s,l))return c->error;mp_pop(c,ra,a0);return 0;}
 case 0x1e:{ /* basic_ios() : ios_base() default member init; vfptr */
  uint8_t z[72];memset(z,0,sizeof z);for(unsigned i=0;i<72;++i){se_store(c,a0+i,0,1);}
  se_store(c,a0,mp_d(MP_VFT_IOS),8);se_store(c,a0+72,0,8);se_store(c,a0+80,0,8);se_store(c,a0+88,0,1);if(c->error)return c->error;mp_pop(c,ra,a0);return 0;}
 case 0x1b:{ /* setstate(int,bool): basic_ios::clear(rdstate|st | (rdbuf?0:bad), reraise) */
  uint32_t st=mp_u32(c,a0+16),ex=mp_u32(c,a0+20);uint64_t sb=se_load(c,a0+72,8);if(c->error)return c->error;
  uint32_t ns=((st|(uint32_t)a1)|(sb?0u:4u))&7u;if(ns&ex)MP_FAIL; /* would throw ios_base::failure */
  se_store(c,a0+16,ns,4);mp_pop(c,ra,a0);c->r[0]=0;return 0;}
 case 0x1c:{uint64_t v=se_load(c,a0+80,8);if(c->error)return c->error;mp_pop(c,ra,v);return 0;}
 case 0x1d:{uint64_t v=se_load(c,a0+72,8);if(c->error)return c->error;mp_pop(c,ra,v);return 0;}
 case 0x2b:{uint32_t v=mp_u32(c,a0+16);if(c->error)return c->error;mp_pop(c,ra,(v&1)!=0);return 0;}
 case 0x5c:{uint32_t v=mp_u32(c,a0+16);if(c->error)return c->error;mp_pop(c,ra,(v&6)!=0);return 0;}
 case 0x5d:{uint32_t v=mp_u32(c,a0+16);if(c->error)return c->error;mp_pop(c,ra,v);return 0;}
 case 0x5e:{uint32_t v=mp_u32(c,a0+16);if(c->error)return c->error;mp_pop(c,ra,(v&6)==0);return 0;}
 case 0x5f:{uint32_t v=mp_u32(c,a0+24);if(c->error)return c->error;mp_pop(c,ra,v);return 0;}
 case 0x61:{uint32_t v=mp_u32(c,a0+16);if(c->error)return c->error;mp_pop(c,ra,v==0);return 0;}
 case 0x47:{ /* basic_istream(sb,bool,[hidden vbase flag r9]) */
  if((uint32_t)c->r[9])MP_FAIL; /* flag!=0 needs the istream vbtable/vbase construction */
  uint64_t vbp=se_load(c,a0,8);if(c->error)return c->error;int32_t d=(int32_t)se_load(c,vbp+4,4);if(c->error)return c->error;
  uint64_t ios=a0+(uint64_t)(int64_t)d;
  if((uint8_t)c->r[8]>1)MP_FAIL; /* bool */
  if((uint8_t)c->r[8])MP_FAIL; /* _Isstd -> _Addstd standard-stream registry: open */
  uint64_t l;if(mp_locale_new(c,s,&l))return c->error;
  se_store(c,a0+8,0,8);
  /* ios_base::_Init */
  se_store(c,ios+64,0,8);se_store(c,ios+8,0,8);se_store(c,ios+20,0,4);se_store(c,ios+24,0x201,4); /* ios_base::_Init: _Fmtfl = skipws|dec (MS STL xiosbase) */se_store(c,ios+32,6,8);se_store(c,ios+40,0,8);se_store(c,ios+48,0,8);se_store(c,ios+56,0,8);
  se_store(c,ios+16,0,4);se_store(c,ios+64,l,8);
  se_store(c,ios+72,a1,8);se_store(c,ios+80,0,8);se_store(c,ios+88,0x20,1);
  if(!a1){uint32_t st=mp_u32(c,ios+16);uint32_t ex=mp_u32(c,ios+20);if(((st|4)&ex)){c->error=SE_TARGET;return c->error;}se_store(c,ios+16,st|4,4);}
  if(c->error)return c->error;mp_pop(c,ra,a0);return 0;}
 case 0x48:{mp_pop(c,ra,0);c->r[0]=a0;return 0;} /* ~basic_istream: empty body */
 case 0x44:{ /* _Init() */
  mp_sb_init(c,a0);if(c->error)return c->error;mp_pop(c,ra,0);c->r[0]=c->r[0];return 0;}
 case 0x3e:{ /* getloc(): hidden ret rdx */
  uint64_t pl=se_load(c,a0+96,8);uint64_t p=se_load(c,pl+8,8);if(c->error)return c->error;
  if(!mp_is_locimp(c,p)||c->error)MP_FAIL;uint32_t r=mp_u32(c,p+LI_REFS);se_store(c,p+LI_REFS,r+1,4);se_store(c,a1+8,p,8);if(c->error)return c->error;mp_pop(c,ra,a1);return 0;}
 case 0x34:{ /* _Lockit(int) */
  int k=(int)(uint32_t)a1;if(k<0||k>=4)MP_FAIL;se_store(c,a0,(uint32_t)k,4);if(c->error)return c->error;++s->lock_depth[k];mp_pop(c,ra,a0);return 0;}
 case 0x35:{int k=(int)mp_u32(c,a0);if(c->error)return c->error;if(k<0||k>=4||!s->lock_depth[k])MP_FAIL;--s->lock_depth[k];mp_pop(c,ra,0);c->r[0]=a0;return 0;}
 case 0x37:{ /* locale::id::operator size_t */
  uint64_t id=se_load(c,a0,8);if(c->error)return c->error;
  if(!id){uint32_t cnt=mp_u32(c,mp_d(MP_IDCNT));id=++cnt;se_store(c,mp_d(MP_IDCNT),cnt,4);se_store(c,a0,id,8);}
  if(c->error)return c->error;mp_pop(c,ra,id);return 0;}
 case 0x38:{uint64_t g=se_load(c,mp_d(MP_GLOBAL),8);mp_pop(c,ra,g);return 0;}
 case 0x39:{ /* codecvt_base::always_noconv -> virtual do_always_noconv (slot 3) */
  uint64_t vt=se_load(c,a0,8);uint64_t f=se_load(c,vt+24,8);if(c->error)return c->error;
  if(vt!=mp_d(MP_VFT_CC)||f!=mp_vt(VT_CC_NOCONV))MP_FAIL;mp_pop(c,ra,1);return 0;}
 case 0x3d:{ /* codecvt<char>::_Getcat(facet**,const locale*) */
  uint64_t pp=a0,pl=a1;uint64_t cur=0;if(pp){cur=se_load(c,pp,8);if(c->error)return c->error;}
  if(pp&&!cur){
   if(!pl)MP_FAIL;uint64_t lp=se_load(c,pl+8,8);if(c->error)return c->error;if(!mp_is_locimp(c,lp)||c->error)MP_FAIL;
   uint64_t f=mp_new(c,s,16);if(!f)return c->error;se_store(c,f,mp_d(MP_VFT_CC),8);se_store(c,f+8,0,4);se_store(c,pp,f,8);
   if(c->error)return c->error;}
  mp_pop(c,ra,X_CTYPE);return 0;}
 /* streambuf accessors (inc_streambuf) */
 case 0x10:{uint64_t p=se_load(c,a0+24,8);uint64_t v=se_load(c,p,8);if(c->error)return c->error;mp_pop(c,ra,v);return 0;} /* eback */
 case 0x11:{uint64_t p=se_load(c,a0+56,8);uint64_t v=se_load(c,p,8);if(c->error)return c->error;mp_pop(c,ra,v);return 0;} /* gptr */
 case 0x12:{uint64_t p=se_load(c,a0+64,8);uint64_t v=se_load(c,p,8);if(c->error)return c->error;mp_pop(c,ra,v);return 0;} /* pptr */
 case 0x13:{uint64_t pn=se_load(c,a0+56,8);uint64_t v=se_load(c,pn,8);uint64_t pc=se_load(c,a0+80,8);uint32_t n=mp_u32(c,pc);if(c->error)return c->error;mp_pop(c,ra,v+(uint64_t)(int64_t)(int32_t)n);return 0;} /* egptr */
 case 0x16:{uint64_t pn=se_load(c,a0+64,8);uint64_t v=se_load(c,pn,8);uint64_t pc=se_load(c,a0+88,8);uint32_t n=mp_u32(c,pc);if(c->error)return c->error;mp_pop(c,ra,v+(uint64_t)(int64_t)(int32_t)n);return 0;} /* epptr */
 case 0x3f:{uint64_t p=se_load(c,a0+32,8);uint64_t v=se_load(c,p,8);if(c->error)return c->error;mp_pop(c,ra,v);return 0;} /* pbase */
 case 0x14:{uint64_t pn=se_load(c,a0+56,8),pc=se_load(c,a0+80,8);uint64_t v=se_load(c,pn,8);uint32_t n=mp_u32(c,pc);if(c->error)return c->error;
  se_store(c,pn,v+(uint64_t)(int64_t)(int32_t)a1,8);se_store(c,pc,n-(uint32_t)a1,4);if(c->error)return c->error;mp_pop(c,ra,0);return 0;} /* gbump */
 case 0x42:{uint64_t pn=se_load(c,a0+64,8),pc=se_load(c,a0+88,8);uint64_t v=se_load(c,pn,8);uint32_t n=mp_u32(c,pc);if(c->error)return c->error;
  se_store(c,pn,v+(uint64_t)(int64_t)(int32_t)a1,8);se_store(c,pc,n-(uint32_t)a1,4);if(c->error)return c->error;mp_pop(c,ra,0);return 0;} /* pbump */
 case 0x15:{ /* setg(first,next,last) */
  uint64_t f=se_load(c,a0+24,8),nx=se_load(c,a0+56,8),cn=se_load(c,a0+80,8);if(c->error)return c->error;
  se_store(c,f,a1,8);se_store(c,nx,a2,8);se_store(c,cn,(uint32_t)(c->r[9]-a2),4);if(c->error)return c->error;mp_pop(c,ra,0);return 0;}
 case 0x17:case 0x18:{ /* setp(first,last) / setp(first,next,last) */
  uint64_t f=se_load(c,a0+32,8),nx=se_load(c,a0+64,8),cn=se_load(c,a0+88,8);if(c->error)return c->error;
  uint64_t next=(n==0x17)?a1:a2,last=(n==0x17)?a2:c->r[9];
  se_store(c,f,a1,8);se_store(c,nx,next,8);se_store(c,cn,(uint32_t)(last-next),4);if(c->error)return c->error;mp_pop(c,ra,0);return 0;}
 case 0x41:{uint64_t pn=se_load(c,a0+56,8),gc=se_load(c,a0+80,8);uint64_t v=se_load(c,pn,8);uint32_t n2=mp_u32(c,gc);if(c->error)return c->error;mp_pop(c,ra,v?(uint64_t)(int64_t)(int32_t)n2:0);return 0;} /* _Gnavail */
 case 0x43:{uint64_t pn=se_load(c,a0+64,8),pc=se_load(c,a0+88,8);uint64_t v=se_load(c,pn,8);uint32_t n2=mp_u32(c,pc);if(c->error)return c->error;mp_pop(c,ra,v?(uint64_t)(int64_t)(int32_t)n2:0);return 0;} /* _Pnavail */
 /* ===== slice 2: read path ===== */
 case 0x40:{uint64_t old;if(mp_gninc(c,a0,&old))return c->error;mp_pop(c,ra,old);return 0;} /* _Gninc */
 case 0x4c:{uint64_t v;if(mp_sb_sgetc(c,s,a0,&v))return c->error;mp_pop(c,ra,v);return 0;} /* sgetc */
 case 0x0d:{uint64_t v;if(mp_sb_sbumpc(c,s,a0,&v))return c->error;mp_pop(c,ra,v);return 0;} /* sbumpc */
 case 0x4d:{uint64_t v;if(mp_sb_snextc(c,s,a0,&v))return c->error;mp_pop(c,ra,v);return 0;} /* snextc */
 case 0x62:{uint64_t v;if(mp_sb_uflow(c,s,a0,&v))return c->error;mp_pop(c,ra,v);return 0;} /* uflow base */
 case 0x25:case 0x26:case 0x27:{mp_pop(c,ra,0);return 0;} /* _Lock/_Unlock/imbue: void, base no-op */
 case 0x28:{mp_pop(c,ra,a0);return 0;} /* setbuf: base returns this */
 case 0x29:{mp_pop(c,ra,0);return 0;} /* showmanyc: base 0 */
 case 0x2a:{mp_pop(c,ra,0);return 0;} /* sync: base 0 */
 case 0x2c:{uint64_t got;if(mp_sb_xsgetn(c,s,a0,a1,a2,&got))return c->error;mp_pop(c,ra,got);return 0;}
 case 0x21:{int okv;if(mp_ipfx(c,s,a0,(int)(uint32_t)a1,&okv))return c->error;mp_pop(c,ra,(uint64_t)okv);return 0;} /* _Ipfx */
 case 0x22:{ /* operator>>(basic_istream&,float&): sentry(_Ipfx) + num_get C locale */
  int okv;if(mp_ipfx(c,s,a0,0,&okv))return c->error;
  if(okv){
   uint64_t vbp=se_load(c,a0,8);if(c->error)return c->error;
   int32_t d=(int32_t)se_load(c,vbp+4,4);if(c->error)return c->error;
   uint64_t ios=a0+(uint64_t)(int64_t)d,sb=se_load(c,ios+72,8);if(c->error)return c->error;
   if(!sb)MP_FAIL;
   char buf[64];unsigned len;int ateof;
   if(mp_scan_float(c,s,sb,buf,sizeof buf,&len,&ateof))return c->error;
   errno=0;char*end;float val=strtof(buf,&end);
   uint32_t ns=0;
   if(end==buf||len==0){ns=2;val=0.0f;}
   else if(errno==ERANGE)ns=2;
   if(ateof)ns|=1;
   uint32_t bits;memcpy(&bits,&val,4);se_store(c,a1,bits,4);if(c->error)return c->error;
   if(ns&&mp_ios_setstate(c,s,ios,ns))return c->error;
  }
  if(c->error)return c->error;mp_pop(c,ra,a0);return 0;}
 /* ===== slice 3: ostream write path ===== */
 case 0x0e:{uint64_t v;if(mp_sb_sputc(c,s,a0,a1,&v))return c->error;mp_pop(c,ra,v);return 0;} /* sputc */
 case 0x0f:{uint64_t v;if(mp_sb_sputn(c,s,a0,a1,a2,&v))return c->error;mp_pop(c,ra,v);return 0;} /* sputn */
 case 0x19:{if(mp_sb_pbump(c,a0,1))return c->error;uint64_t v=mp_sb_pptr(c,a0);if(c->error)return c->error;mp_pop(c,ra,v);return 0;} /* _Pninc */
 case 0x1f:{ /* _Osfx (inc_ostream:127): flush the tied ostream, if any */
  uint64_t ios;if(mp_ios_of(c,a0,&ios))return c->error;
  if(!mp_u32(c,ios+16)&&se_load(c,ios+80,8))MP_FAIL; /* tie flush unmodeled */
  if(c->error)return c->error;mp_pop(c,ra,0);return 0;}
 case 0x20:{ /* flush (inc_ostream:137): pubsync(); -1 -> badbit */
  uint64_t ios;if(mp_ios_of(c,a0,&ios))return c->error;
  if(!mp_u32(c,ios+16)){
   uint64_t sb=se_load(c,ios+72,8);if(c->error)return c->error;
   if(sb){uint64_t vt=se_load(c,sb,8),r=0;if(c->error)return c->error;
    if(mp_vcall(c,s,vt,104,sb,0,&r))return c->error;
    if(r==(uint64_t)(int64_t)-1&&mp_ios_setstate(c,s,ios,4))return c->error;}
  }
  if(c->error)return c->error;mp_pop(c,ra,a0);return 0;}
 case 0x23:{ /* basic_iostream(sb,_Isstd,[vbase flag]): istream subobject at this,
    _Count at +8, ostream subobject at +0x10; init only (vbase already built) */
  if((uint32_t)c->r[9])MP_FAIL;
  if((uint8_t)c->r[8]>1)MP_FAIL;if((uint8_t)c->r[8])MP_FAIL; /* _Isstd -> _Addstd */
  uint64_t ios;if(mp_ios_of(c,a0,&ios))return c->error;
  if(mp_ios_init(c,s,ios,a1))return c->error;se_store(c,a0+8,0,8);
  if(c->error)return c->error;mp_pop(c,ra,a0);return 0;}
 case 0x24:{mp_pop(c,ra,0);c->r[0]=a0;return 0;} /* ~basic_iostream: empty body */
 case 0x2d:{uint64_t v;if(mp_sb_xsputn(c,s,a0,a1,a2,&v))return c->error;mp_pop(c,ra,v);return 0;} /* xsputn base */
 case 0x2e:case 0x2f:case 0x36:case 0x52:case 0x60:
  if(s->throw_export)return s->throw_export(c,s->throw_context,n);
  MP_FAIL; /* embeddings without an active EH dispatcher keep the strict stop */
 case 0x3a:{ /* codecvt<char>::in -> virtual do_in (facet vtable slot 6, +48): non-virtual
    public wrapper forwards (this,state,from,from_end,from_next&,to,to_end,to_next&) and
    returns do_in's result. Our own facet returns noconv(3) with from_next=from,to_next=to;
    a guest facet (own vtable) runs its recompiled do_in via se_call. */
  uint64_t vt=se_load(c,a0,8);if(c->error)return c->error;
  uint64_t r=0;if(mp_cc_forward(c,s,vt,48,&r))return c->error;
  mp_pop(c,ra,r);return 0;}
 case 0x3b:{ /* codecvt<char>::out -> virtual do_out (facet vtable slot 7, +56): same forwarding */
  uint64_t vt=se_load(c,a0,8);if(c->error)return c->error;
  uint64_t r=0;if(mp_cc_forward(c,s,vt,56,&r))return c->error;
  mp_pop(c,ra,r);return 0;}
 case 0x3c:{ /* codecvt<char>::unshift -> do_unshift: our facet is a noconv conversion */
  uint64_t vt=se_load(c,a0,8);if(c->error)return c->error;
  if(vt!=mp_d(MP_VFT_CC))MP_FAIL;
  uint64_t mid2=se_winarg(c,4);if(c->error)return c->error;
  se_store(c,mid2,c->r[8],8);if(c->error)return c->error;mp_pop(c,ra,3);return 0;} /* noconv, *next=first */
 case 0x45:{ /* basic_ostream(sb,_Isstd,[vbase flag]): basic_ios::init(sb) */
  if((uint32_t)c->r[9])MP_FAIL;
  if((uint8_t)c->r[8]>1)MP_FAIL;if((uint8_t)c->r[8])MP_FAIL; /* _Isstd -> _Addstd */
  uint64_t ios;if(mp_ios_of(c,a0,&ios))return c->error;
  if(mp_ios_init(c,s,ios,a1))return c->error;
  if(c->error)return c->error;mp_pop(c,ra,a0);return 0;}
 case 0x46:{mp_pop(c,ra,0);c->r[0]=a0;return 0;} /* ~basic_ostream: empty body */
 case 0x4b:{mp_pop(c,ra,0);return 0;} /* uncaught_exception: no guest C++ exception is ever active here */
 case 0x4e:{ /* operator<<(ios_base&(*)(ios_base&)): call the guest manipulator on the ios_base */
  uint64_t ios;if(mp_ios_of(c,a0,&ios))return c->error;
  if(!c->dispatch)MP_FAIL;
  uint64_t s1=c->r[1],s2=c->r[2];c->r[1]=ios;c->r[2]=0;
  uint64_t resume=SE_MSVCP64_VTHUNK+16u*SE_MSVCP64_VTHUNKS; /* never a thunk */
  int rc=se_host_call64(c,a1,resume);c->r[1]=s1;c->r[2]=s2;
  if(rc||c->error){c->error=c->error?c->error:SE_TARGET;return c->error;}
  mp_pop(c,ra,a0);return 0;}
 case 0x4f:{ /* operator<<(int): sentry + num_put */
  uint64_t ios;if(mp_ios_of(c,a0,&ios))return c->error;
  int okv;if(mp_ostream_sentry(c,s,ios,&okv))return c->error;
  uint64_t rv=a0;
  if(okv&&mp_put_int(c,s,a0,ios,(int32_t)a1,&rv))return c->error;
  if(c->error)return c->error;mp_pop(c,ra,rv);return 0;}
 case 0x50:{ /* operator<<(streambuf*): copy via sgetc/sputc/sbumpc; nothing -> failbit */
  if(a1){
   uint64_t ios;if(mp_ios_of(c,a0,&ios))return c->error;
   int okv;if(mp_ostream_sentry(c,s,ios,&okv))return c->error;
   if(okv){
    uint64_t dst=se_load(c,ios+72,8);if(c->error)return c->error;
    if(!dst)MP_FAIL;
    uint64_t got=0,ch;
    for(;;){
     if(got>UINT64_C(1)<<24)MP_FAIL; /* guard: guest streambuf that never advances */
     if(mp_sb_sgetc(c,s,a1,&ch))return c->error;
     if(ch==UINT64_C(0xffffffff))break;
     uint64_t w;if(mp_sb_sputc(c,s,dst,ch,&w))return c->error;
     if(w==UINT64_C(0xffffffff))break;
     uint64_t b;if(mp_sb_sbumpc(c,s,a1,&b))return c->error;
     if(b==UINT64_C(0xffffffff))break;
     ++got;
    }
    if(!got&&mp_ios_setstate(c,s,ios,2))return c->error;
   }
  }
  if(c->error)return c->error;mp_pop(c,ra,a0);return 0;}
 case 0x51:{ /* setw(streamsize) -> _Smanip{fp,arg} by hidden return buffer (RCX) */
  se_store(c,a0,mp_vt(VT_SETW),8);se_store(c,a0+8,a1,8);if(c->error)return c->error;
  mp_pop(c,ra,a0);return 0;}
 case 0x57:{if(s->spin_depth>=4096)MP_FAIL;++s->spin_depth;mp_pop(c,ra,0);return 0;} /* _Lock_shared_ptr_spin_lock (void) */
 case 0x58:{if(!s->spin_depth)MP_FAIL;--s->spin_depth;mp_pop(c,ra,0);return 0;} /* _Unlock_shared_ptr_spin_lock (void) */
 default:*handled=0;return 0;
 }
}
static inline int mp_virtual(SeCpu*c,SeMsvcp64*s,unsigned idx){
 uint64_t ra=se_load(c,c->r[4],8);if(c->error)return c->error;uint64_t a0=c->r[1],a1=c->r[2],a2=c->r[8];uint32_t fl=(uint32_t)c->r[2];
 uint64_t vt=se_load(c,a0,8);if(c->error)return c->error;
 switch(idx){
 case VT_IOS_DTOR:{if(fl)MP_FAIL;int h=1;return mp_export(c,s,0x1a,&h);}
 case VT_LI_DTOR:{ if(vt!=mp_d(MP_VFT_LOCIMP)||fl>1||!mp_locimp_free_ok(c,a0)||c->error)MP_FAIL;
  uint64_t name=se_load(c,a0+LI_NAME,8);if(name&&se_heap_free(c,s->heap,name))return c->error;
  se_store(c,a0+LI_NAME,0,8);if(fl&1&&se_heap_free(c,s->heap,a0))return c->error;mp_pop(c,ra,a0);return 0;}
 case VT_INCREF:{ if(vt!=mp_d(MP_VFT_LOCIMP)&&vt!=mp_d(MP_VFT_CC))MP_FAIL;se_store(c,a0+8,mp_u32(c,a0+8)+1u,4);if(c->error)return c->error;mp_pop(c,ra,0);return 0;}
 case VT_DECREF:{ if(vt!=mp_d(MP_VFT_LOCIMP)&&vt!=mp_d(MP_VFT_CC))MP_FAIL;uint32_t r=mp_u32(c,a0+8)-1u;se_store(c,a0+8,r,4);if(c->error)return c->error;mp_pop(c,ra,r?0:a0);return 0;}
 case VT_CC_DTOR:{ if(vt!=mp_d(MP_VFT_CC)||fl>1)MP_FAIL;if(fl&1&&se_heap_free(c,s->heap,a0))return c->error;mp_pop(c,ra,a0);return 0;}
 case VT_CC_NOCONV:case VT_CC_MAXLEN:case VT_CC_ENC:if(vt!=mp_d(MP_VFT_CC))MP_FAIL;mp_pop(c,ra,1);return 0;
 case VT_CC_IN:case VT_CC_OUT:{ if(vt!=mp_d(MP_VFT_CC))MP_FAIL;uint64_t m1=se_winarg(c,4),f2=se_winarg(c,5),m2=se_winarg(c,7);if(c->error)return c->error;
  se_store(c,m1,c->r[8],8);se_store(c,m2,f2,8);if(c->error)return c->error;mp_pop(c,ra,3);return 0;}
 case VT_CC_UNSHIFT:{ if(vt!=mp_d(MP_VFT_CC))MP_FAIL;uint64_t m2=se_winarg(c,4);if(c->error)return c->error;se_store(c,m2,c->r[8],8);if(c->error)return c->error;mp_pop(c,ra,3);return 0;}
 case VT_CC_LENGTH:{ if(vt!=mp_d(MP_VFT_CC))MP_FAIL;uint64_t cnt=se_winarg(c,4);if(c->error)return c->error;
  int64_t d=(int64_t)(c->r[9]-c->r[8]);if(d>INT32_MAX)d=INT32_MAX;uint64_t dist=(uint64_t)d;uint32_t res=(uint32_t)(cnt<dist?cnt:dist);mp_pop(c,ra,res);return 0;}
 case VT_SB_DTOR:{ if(vt!=mp_d(MP_VFT_SB)||fl>1)MP_FAIL;int h=1;if(mp_export(c,s,0x0c,&h))return c->error;if(fl&1&&se_heap_free(c,s->heap,a0))return c->error;return 0;}
 case VT_SETW:{ /* _Smanip<streamsize> function body: ios_base::width(w) (round21:se64-glm-msvcp3) */
  se_store(c,a0+40,a1,8);if(c->error)return c->error;mp_pop(c,ra,0);return 0;}
 }
 if(idx<VT_SB_DTOR||vt!=mp_d(MP_VFT_SB))MP_FAIL;
 switch(idx){
 case VT_SB_LOCK:case VT_SB_UNLOCK:case VT_SB_IMBUE:mp_pop(c,ra,0);return 0;
 case VT_SB_OVERFLOW:case VT_SB_PBACKFAIL:case VT_SB_UNDERFLOW:mp_pop(c,ra,0xffffffffu);return 0;
 case VT_SB_SHOWMANYC:case VT_SB_SYNC:mp_pop(c,ra,0);return 0;
 case VT_SB_SETBUF:mp_pop(c,ra,a0);return 0;
 case VT_SB_UFLOW:{uint64_t v;if(mp_sb_uflow(c,s,a0,&v))return c->error;mp_pop(c,ra,v);return 0;} /* round21:se64-glm-msvcp2 */
 case VT_SB_XSGETN:{uint64_t got;if(mp_sb_xsgetn(c,s,a0,a1,a2,&got))return c->error;mp_pop(c,ra,got);return 0;}
 case VT_SB_XSPUTN:{uint64_t put;if(mp_sb_xsputn(c,s,a0,a1,a2,&put))return c->error;mp_pop(c,ra,put);return 0;} /* round21:se64-glm-msvcp3 */
 default:MP_FAIL;
 }
}
/* thunk n = (target-0x7001001000)>>4 */
static inline int se_msvcp64_dispatch(SeCpu*c,SeMsvcp64*s,uint64_t target,int*handled){
 *handled=0;if(c->error)return c->error;
 /* A routed noreturn throw may have run guest cleanup: its committed CPU
  * state must not be rolled back by the ordinary import failure guard. */
 if(target>=UINT64_C(0x7001001000)&&target<UINT64_C(0x7001001640)&&!(target&15)&&s->throw_export){
  unsigned n=(unsigned)((target-UINT64_C(0x7001001000))>>4);
  if(n==0x2e||n==0x2f||n==0x36||n==0x52||n==0x60){*handled=1;return s->throw_export(c,s->throw_context,n);}
 }
 SeCpu save=*c;int rc=0;
 if(target>=SE_MSVCP64_VTHUNK&&target<SE_MSVCP64_VTHUNK+16u*SE_MSVCP64_VTHUNKS&&!((target-SE_MSVCP64_VTHUNK)&15)){
  *handled=1;rc=mp_virtual(c,s,(unsigned)((target-SE_MSVCP64_VTHUNK)>>4));
 }else if(target>=UINT64_C(0x7001001000)&&target<UINT64_C(0x7001001640)&&!(target&15)){
  int h=1;rc=mp_export(c,s,(unsigned)((target-UINT64_C(0x7001001000))>>4),&h);if(h)*handled=1;else{*c=save;return 0;}
 }else return 0;
 if(rc||c->error){int e=c->error?c->error:SE_TARGET;memcpy(c->r,save.r,sizeof c->r);c->rip=save.rip;c->error=e;}
 return c->error;
}
#endif
