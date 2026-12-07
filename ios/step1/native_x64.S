/* Linux x86-64 only: runs one original Windows-x64 function natively for
 * the oracle. void step1_native_call(NState *s, uint64_t fn)
 * NState: uint64_t r[16] (rax rcx rdx rbx rsp rbp rsi rdi r8..r15) at 0,
 * uint8_t xmm[16][16] at 128, uint64_t host_rsp at 384. s->r[4] is the
 * guest rsp; the return address is written there. */
    .intel_syntax noprefix
    .text
    .globl step1_native_call
step1_native_call:
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15
    mov [rdi+384], rsp
    mov [rip+g_state], rdi
    mov [rip+g_fn], rsi
    mov rax, [rdi+32]
    lea rcx, [rip+1f]
    mov [rax], rcx
    movdqu xmm0, [rdi+128+0*16]
    movdqu xmm1, [rdi+128+1*16]
    movdqu xmm2, [rdi+128+2*16]
    movdqu xmm3, [rdi+128+3*16]
    movdqu xmm4, [rdi+128+4*16]
    movdqu xmm5, [rdi+128+5*16]
    movdqu xmm6, [rdi+128+6*16]
    movdqu xmm7, [rdi+128+7*16]
    movdqu xmm8, [rdi+128+8*16]
    movdqu xmm9, [rdi+128+9*16]
    movdqu xmm10, [rdi+128+10*16]
    movdqu xmm11, [rdi+128+11*16]
    movdqu xmm12, [rdi+128+12*16]
    movdqu xmm13, [rdi+128+13*16]
    movdqu xmm14, [rdi+128+14*16]
    movdqu xmm15, [rdi+128+15*16]
    ldmxcsr [rip+g_mxcsr]
    cld
    mov rax, [rdi+0]
    mov rcx, [rdi+8]
    mov rdx, [rdi+16]
    mov rbx, [rdi+24]
    mov rbp, [rdi+40]
    mov rsi, [rdi+48]
    mov r8,  [rdi+64]
    mov r9,  [rdi+72]
    mov r10, [rdi+80]
    mov r11, [rdi+88]
    mov r12, [rdi+96]
    mov r13, [rdi+104]
    mov r14, [rdi+112]
    mov r15, [rdi+120]
    mov rsp, [rdi+32]
    mov rdi, [rdi+56]
    jmp qword ptr [rip+g_fn]
1:
    mov [rip+g_tmp], rax
    mov rax, [rip+g_state]
    mov [rax+8], rcx
    mov [rax+16], rdx
    mov [rax+24], rbx
    mov [rax+32], rsp
    mov [rax+40], rbp
    mov [rax+48], rsi
    mov [rax+56], rdi
    mov [rax+64], r8
    mov [rax+72], r9
    mov [rax+80], r10
    mov [rax+88], r11
    mov [rax+96], r12
    mov [rax+104], r13
    mov [rax+112], r14
    mov [rax+120], r15
    mov rcx, [rip+g_tmp]
    mov [rax+0], rcx
    movdqu [rax+128+0*16], xmm0
    movdqu [rax+128+1*16], xmm1
    movdqu [rax+128+2*16], xmm2
    movdqu [rax+128+3*16], xmm3
    movdqu [rax+128+4*16], xmm4
    movdqu [rax+128+5*16], xmm5
    movdqu [rax+128+6*16], xmm6
    movdqu [rax+128+7*16], xmm7
    movdqu [rax+128+8*16], xmm8
    movdqu [rax+128+9*16], xmm9
    movdqu [rax+128+10*16], xmm10
    movdqu [rax+128+11*16], xmm11
    movdqu [rax+128+12*16], xmm12
    movdqu [rax+128+13*16], xmm13
    movdqu [rax+128+14*16], xmm14
    movdqu [rax+128+15*16], xmm15
    cld
    mov rsp, [rax+384]
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    ret

    .data
    .balign 8
g_state: .quad 0
g_fn:    .quad 0
g_tmp:   .quad 0
g_mxcsr: .long 0x1f80
    .section .note.GNU-stack,"",@progbits
