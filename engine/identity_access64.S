/* Exact, exported native fault PCs. Recovery resumes at the ordinary RET;
 * no siglongjmp, stack unwinding, lock skipping or native import membrane. */
#if defined(__APPLE__)
/* Added (iOS): the same leaf routines in Mach-O assembly (C names carry a
 * leading underscore; no .type/.size, no ELF note section; no CFI, whose
 * frames may not contain the exported fault labels on Mach-O). No
 * .subsections_via_symbols, so every fault/done label stays inside its
 * routine. Each routine is a frameless leaf ending in RET. */
#if defined(__aarch64__)
.text
.macro IDLOAD width, suffix, reg
.p2align 2
.globl _se_id_load\suffix
_se_id_load\suffix:
.globl _se_id_fault_l\suffix
_se_id_fault_l\suffix:
#if defined(SE64_TSO_RCPC64)
#ifndef __ARM_FEATURE_RCPC
#error "SE64_TSO_RCPC64 requires FEAT_LRCPC"
#endif
 ldapr\width \reg, [x0]
#else
 ldar\width \reg, [x0]
#endif
.globl _se_id_done_l\suffix
_se_id_done_l\suffix:
 ret
.endm
IDLOAD b,1,w0
IDLOAD h,2,w0
IDLOAD ,4,w0
IDLOAD ,8,x0
.macro IDSTORE width, suffix, reg
.p2align 2
.globl _se_id_store\suffix
_se_id_store\suffix:
.globl _se_id_fault_s\suffix
_se_id_fault_s\suffix:
 stlr\width \reg, [x0]
.globl _se_id_done_s\suffix
_se_id_done_s\suffix:
 ret
.endm
IDSTORE b,1,w1
IDSTORE h,2,w1
IDSTORE ,4,w1
IDSTORE ,8,x1
.macro SCALARLOAD width, suffix, reg
.p2align 2
.globl _se_identity_scalar_load\suffix\()_64
_se_identity_scalar_load\suffix\()_64:
 mov x2,x0
.globl _se_scalar_fault_l\suffix
_se_scalar_fault_l\suffix:
 ldar\width \reg,[x1]
.globl _se_scalar_done_l\suffix
_se_scalar_done_l\suffix:
 ret
.endm
.macro SCALARSTORE width, suffix, reg
.p2align 2
.globl _se_identity_scalar_store\suffix\()_64
_se_identity_scalar_store\suffix\()_64:
.globl _se_scalar_fault_s\suffix
_se_scalar_fault_s\suffix:
 stlr\width \reg,[x1]
.globl _se_scalar_done_s\suffix
_se_scalar_done_s\suffix:
 ret
.endm
SCALARLOAD b,1,w0
SCALARLOAD h,2,w0
SCALARLOAD ,4,w0
SCALARLOAD ,8,x0
SCALARSTORE b,1,w2
SCALARSTORE h,2,w2
SCALARSTORE ,4,w2
SCALARSTORE ,8,x2
#else
#error "managed identity on Apple supports arm64 only"
#endif
#else
#if defined(__aarch64__)
.text
.macro IDLOAD width, suffix, reg
.p2align 2
.global se_id_load\suffix
.type se_id_load\suffix,%function
se_id_load\suffix:
.global se_id_fault_l\suffix
se_id_fault_l\suffix:
#if defined(SE64_TSO_RCPC64)
#ifndef __ARM_FEATURE_RCPC
#error "SE64_TSO_RCPC64 requires FEAT_LRCPC"
#endif
 ldapr\width \reg, [x0]
#else
 ldar\width \reg, [x0]
#endif
.global se_id_done_l\suffix
se_id_done_l\suffix:
 ret
.size se_id_load\suffix,.-se_id_load\suffix
.endm
IDLOAD b,1,w0
IDLOAD h,2,w0
IDLOAD ,4,w0
IDLOAD ,8,x0
.macro IDSTORE width, suffix, reg
.p2align 2
.global se_id_store\suffix
.type se_id_store\suffix,%function
se_id_store\suffix:
.global se_id_fault_s\suffix
se_id_fault_s\suffix:
 stlr\width \reg, [x0]
.global se_id_done_s\suffix
se_id_done_s\suffix:
 ret
.size se_id_store\suffix,.-se_id_store\suffix
.endm
IDSTORE b,1,w1
IDSTORE h,2,w1
IDSTORE ,4,w1
IDSTORE ,8,x1
#elif defined(__x86_64__)
.text
.macro IDLOAD inst, suffix, reg
.p2align 4
.global se_id_load\suffix
.type se_id_load\suffix,@function
se_id_load\suffix:
 xor %eax,%eax
.global se_id_fault_l\suffix
se_id_fault_l\suffix:
 \inst (%rdi),\reg
.global se_id_done_l\suffix
se_id_done_l\suffix:
 ret
.size se_id_load\suffix,.-se_id_load\suffix
.endm
IDLOAD movb,1,%al
IDLOAD movw,2,%ax
IDLOAD movl,4,%eax
IDLOAD movq,8,%rax
.macro IDSTORE inst, suffix, reg
.p2align 4
.global se_id_store\suffix
.type se_id_store\suffix,@function
se_id_store\suffix:
.global se_id_fault_s\suffix
se_id_fault_s\suffix:
 \inst \reg,(%rdi)
.global se_id_done_s\suffix
se_id_done_s\suffix:
 ret
.size se_id_store\suffix,.-se_id_store\suffix
.endm
IDSTORE movb,1,%sil
IDSTORE movw,2,%si
IDSTORE movl,4,%esi
IDSTORE movq,8,%rsi
#else
#error "managed identity supports x86_64 and aarch64 only"
#endif
/* CPU/address are live native registers at every scalar PC. ARM loads
 * preserve CPU in x2, separate from the load destination, before that PC. The
 * handler validates them against the current native-thread owner binding.
 * Leaf calls have no fault-record writes, TLS references or native frames. */
#if defined(__aarch64__)
.text
.macro SCALARLOAD width, suffix, reg
.p2align 2
.global se_identity_scalar_load\suffix\()_64
.type se_identity_scalar_load\suffix\()_64,%function
se_identity_scalar_load\suffix\()_64:
 .cfi_startproc
 mov x2,x0
.global se_scalar_fault_l\suffix
se_scalar_fault_l\suffix:
 ldar\width \reg,[x1]
.global se_scalar_done_l\suffix
se_scalar_done_l\suffix:
 ret
 .cfi_endproc
.size se_identity_scalar_load\suffix\()_64,.-se_identity_scalar_load\suffix\()_64
.endm
.macro SCALARSTORE width, suffix, reg
.p2align 2
.global se_identity_scalar_store\suffix\()_64
.type se_identity_scalar_store\suffix\()_64,%function
se_identity_scalar_store\suffix\()_64:
 .cfi_startproc
.global se_scalar_fault_s\suffix
se_scalar_fault_s\suffix:
 stlr\width \reg,[x1]
.global se_scalar_done_s\suffix
se_scalar_done_s\suffix:
 ret
 .cfi_endproc
.size se_identity_scalar_store\suffix\()_64,.-se_identity_scalar_store\suffix\()_64
.endm
SCALARLOAD b,1,w0
SCALARLOAD h,2,w0
SCALARLOAD ,4,w0
SCALARLOAD ,8,x0
SCALARSTORE b,1,w2
SCALARSTORE h,2,w2
SCALARSTORE ,4,w2
SCALARSTORE ,8,x2
#elif defined(__x86_64__)
.text
.macro SCALARLOAD inst, suffix, reg
.p2align 4
.global se_identity_scalar_load\suffix\()_64
.type se_identity_scalar_load\suffix\()_64,@function
se_identity_scalar_load\suffix\()_64:
 .cfi_startproc
 xor %eax,%eax
.global se_scalar_fault_l\suffix
se_scalar_fault_l\suffix:
 \inst (%rsi),\reg
.global se_scalar_done_l\suffix
se_scalar_done_l\suffix:
 ret
 .cfi_endproc
.size se_identity_scalar_load\suffix\()_64,.-se_identity_scalar_load\suffix\()_64
.endm
.macro SCALARSTORE inst, suffix, reg
.p2align 4
.global se_identity_scalar_store\suffix\()_64
.type se_identity_scalar_store\suffix\()_64,@function
se_identity_scalar_store\suffix\()_64:
 .cfi_startproc
.global se_scalar_fault_s\suffix
se_scalar_fault_s\suffix:
 \inst \reg,(%rsi)
.global se_scalar_done_s\suffix
se_scalar_done_s\suffix:
 ret
 .cfi_endproc
.size se_identity_scalar_store\suffix\()_64,.-se_identity_scalar_store\suffix\()_64
.endm
SCALARLOAD movb,1,%al
SCALARLOAD movw,2,%ax
SCALARLOAD movl,4,%eax
SCALARLOAD movq,8,%rax
SCALARSTORE movb,1,%dl
SCALARSTORE movw,2,%dx
SCALARSTORE movl,4,%edx
SCALARSTORE movq,8,%rdx
#endif
.section .note.GNU-stack,"",%progbits
#endif /* __APPLE__ */
