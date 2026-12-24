/* VCRUNTIME140 __intrinsic_setjmp/longjmp for the x64 _JUMP_BUFFER of
 * setjmp.h: Frame,Rbx,Rsp,Rbp,Rsi,Rdi,R12..R15,Rip qwords at 0x00..0x50,
 * MxCsr@0x58 (dword), FpCsr@0x5C and Spare@0x5E (words), Xmm6..Xmm15
 * SETJMP_FLOAT128 from 0x60: 0x100 bytes = jmp_buf (_JBLEN 16 x 16 bytes).
 * __intrinsic_setjmp(env, frame) stores the caller's frame argument (the
 * original callers pass RSP) as Frame like vcruntime, the resume point is the
 * import return address, Rsp is the caller RSP after that return is popped,
 * MXCSR/Xmm6..15 come from the guest CPU. The x87 control word is not modelled:
 * FpCsr/Spare are neither written nor read (x64 longjmp loads no x87 state).
 * longjmp with Frame==0 transfers directly: it restores the callee-saved
 * state, loads MXCSR, sets RAX to the 32-bit Value or 1 when that is 0 and
 * continues at the saved Rip/Rsp. Volatile registers, flags and LastError
 * are left as the caller left them. A nonzero Frame selects the unwinding
 * longjmp (RtlUnwindEx STATUS_LONGJUMP through termination handlers and C++
 * frames): not implemented, explicit SE_TARGET stop with no state committed.
 * guest round21:se64-glm-imports2, layout/frame corrected by root. */
#ifndef SE64_SETJMP64_H
#define SE64_SETJMP64_H
#include "crt.h"
enum{SE_JMPBUF64_SIZE=0x100,SE_JMPBUF64_GPRS=9}; /* Rbx,Rsp,Rbp,Rsi,Rdi,R12..R15 */
enum{SE_JMPBUF64_FRAME=0,SE_JMPBUF64_RBX=8,SE_JMPBUF64_RSP=0x10,SE_JMPBUF64_RBP=0x18,
     SE_JMPBUF64_RSI=0x20,SE_JMPBUF64_RDI=0x28,SE_JMPBUF64_R12=0x30,SE_JMPBUF64_R13=0x38,
     SE_JMPBUF64_R14=0x40,SE_JMPBUF64_R15=0x48,SE_JMPBUF64_RIP=0x50,SE_JMPBUF64_MXCSR=0x58,
     SE_JMPBUF64_FPCSR=0x5c,SE_JMPBUF64_SPARE=0x5e,SE_JMPBUF64_XMM=0x60};
/* _JUMP_BUFFER slot -> SeCpu register index (r[3]=rbx .. r[15]=r15). */
static const unsigned se_jmpbuf64_gpr[SE_JMPBUF64_GPRS]={3,4,5,6,7,12,13,14,15};
static const unsigned se_jmpbuf64_gpr_offset[SE_JMPBUF64_GPRS]=
 {SE_JMPBUF64_RBX,SE_JMPBUF64_RSP,SE_JMPBUF64_RBP,SE_JMPBUF64_RSI,SE_JMPBUF64_RDI,
  SE_JMPBUF64_R12,SE_JMPBUF64_R13,SE_JMPBUF64_R14,SE_JMPBUF64_R15};
/* int __intrinsic_setjmp(jmp_buf env, void *frame): returns 0 after saving
 * the callee-saved state of the calling guest frame and the frame argument. */
static inline int se_intrinsic_setjmp_import64(SeCpu*c){
 if(c->error)return c->error;
 uint64_t env=se_winarg(c,0),context=se_winarg(c,1);if(c->error)return c->error;
 uint64_t resume=se_load(c,c->r[4],8);if(c->error)return c->error; /* the call's return address */
 if(!se_ptr(c,env,SE_JMPBUF64_SIZE,1))return c->error; /* whole image writable before any store */
 se_store(c,env+SE_JMPBUF64_FRAME,context,8); /* unwind target frame, as vcruntime */
 for(unsigned i=0;i<SE_JMPBUF64_GPRS;++i){
  uint64_t value=c->r[se_jmpbuf64_gpr[i]];
  if(se_jmpbuf64_gpr_offset[i]==SE_JMPBUF64_RSP)value+=8; /* RSP after the return pops */
  se_store(c,env+(unsigned)se_jmpbuf64_gpr_offset[i],value,8);
 }
 se_store(c,env+SE_JMPBUF64_RIP,resume,8);
 se_store(c,env+SE_JMPBUF64_MXCSR,c->mxcsr,4);
 for(unsigned i=0;i<10;++i)se_vstore(c,env+SE_JMPBUF64_XMM+16*i,c->xmm[6+i],16);
 if(c->error)return c->error;
 return se_crt_return(c,0);
}
/* void longjmp(jmp_buf env, int value): never returns to its caller. All
 * buffer reads and checks happen before the first committed guest write. */
static inline int se_longjmp_import64(SeCpu*c){
 if(c->error)return c->error;
 uint64_t env=se_winarg(c,0),value=se_winarg(c,1);if(c->error)return c->error;
 if(!se_ptr(c,env,SE_JMPBUF64_SIZE,0))return c->error;
 if(se_load(c,env+SE_JMPBUF64_FRAME,8))return c->error=SE_TARGET; /* unwinding form */
 uint32_t mxcsr=(uint32_t)se_load(c,env+SE_JMPBUF64_MXCSR,4);if(c->error)return c->error;
 if(mxcsr&~UINT32_C(0xffff))return c->error=SE_TARGET; /* ldmxcsr reserved bits: no fault model */
 uint64_t gprs[SE_JMPBUF64_GPRS];
 for(unsigned i=0;i<SE_JMPBUF64_GPRS;++i){gprs[i]=se_load(c,env+se_jmpbuf64_gpr_offset[i],8);if(c->error)return c->error;}
 uint64_t rip=se_load(c,env+SE_JMPBUF64_RIP,8);if(c->error)return c->error;
 uint8_t xmma[10][16];
 for(unsigned i=0;i<10;++i)se_vload(c,env+SE_JMPBUF64_XMM+16*i,xmma[i],16);
 if(c->error)return c->error;
 /* A non-local transfer invalidates host hints. Count it as a miss, so the
  * se_call around this import hands rip on to its dispatcher (runtime.h). */
 se_return_prediction_clear64(c);++c->return_prediction_misses;
 for(unsigned i=0;i<SE_JMPBUF64_GPRS;++i)c->r[se_jmpbuf64_gpr[i]]=gprs[i];
 for(unsigned i=0;i<10;++i)memcpy(c->xmm[6+i],xmma[i],16);
 c->mxcsr=mxcsr;c->rip=rip;
 c->r[0]=(uint32_t)value?(uint32_t)value:1; /* int value: 0 becomes 1, zero-extended */
 return SE_OK;
}
#endif
