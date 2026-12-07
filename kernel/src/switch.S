/* NexOS - Fase 2: cambio de contexto (System V AMD64).
 *
 * void context_switch(uint64_t* save_rsp, uint64_t new_rsp);
 *     rdi = save_rsp
 *     rsi = new_rsp
 */

.section .text

.global context_switch
#ifdef __ELF__
.type context_switch, @function
#endif
context_switch:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    movq %rsp, (%rdi)
    movq %rsi, %rsp

    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
#ifdef __ELF__
.size context_switch, .-context_switch
#endif


/* Primer codigo que corre un contexto nuevo (llegamos aqui por el ret).
 * r12 = argumento, r13 = funcion de entrada, r14 = funcion de salida. */
.global context_trampoline
#ifdef __ELF__
.type context_trampoline, @function
#endif
context_trampoline:
    xorl %ebp, %ebp          /* corta la cadena de marcos */
    andq $-16, %rsp          /* pila alineada a 16 antes del call */

    movq %r12, %rdi
    call *%r13               /* entry(arg) */

    call *%r14               /* on_exit(): no deberia volver */

    ud2                      /* si volvio, es un error grave */
#ifdef __ELF__
.size context_trampoline, .-context_trampoline

.section .note.GNU-stack,"",@progbits
#endif
