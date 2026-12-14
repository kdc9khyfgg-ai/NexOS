/* NexOS - Fase 6: entrada a Ring 3 y entrada de system calls.
 *
 * Convencion de syscall (como Linux x86-64):
 *   rax = numero, rdi rsi rdx r10 r8 r9 = argumentos, rax = resultado.
 *   SYSCALL destruye rcx (rip de usuario) y r11 (rflags de usuario).
 *
 * Maquina de un solo nucleo: sin SWAPGS, la pila de kernel de la tarea
 * actual esta en la variable syscall_kernel_rsp (la actualiza el
 * planificador en cada cambio de tarea).
 */

.section .text

/* void usermode_enter(uint64_t rip, uint64_t rsp);  rdi = rip, rsi = rsp */
.global usermode_enter
#ifdef __ELF__
.type usermode_enter, @function
#endif
usermode_enter:
    pushq $0x2B              /* SS  usuario */
    pushq %rsi               /* RSP usuario */
    pushq $0x202             /* RFLAGS: IF = 1, bit 1 reservado = 1 */
    pushq $0x33              /* CS  usuario */
    pushq %rdi               /* RIP usuario */
    iretq
#ifdef __ELF__
.size usermode_enter, .-usermode_enter
#endif


.global syscall_entry
#ifdef __ELF__
.type syscall_entry, @function
#endif
syscall_entry:
    /* Interrupciones desactivadas (SFMASK): nadie toca el cuaderno de abajo. */
    movq %rsp, syscall_user_rsp_scratch(%rip)
    movq syscall_kernel_rsp(%rip), %rsp

    pushq syscall_user_rsp_scratch(%rip)    /* rsp de usuario */
    pushq %r11                              /* rflags de usuario */
    pushq %rcx                              /* rip de usuario */

    /* SYSRET con una direccion no canonica (o de kernel) falla en Ring 0
     * con la pila de usuario puesta. rcx y r11 ya estan guardados: sirven
     * de cuaderno. */
    movq %rcx, %r11
    shrq $47, %r11
    jnz .Lbad_context

    pushq %r9
    pushq %r8
    pushq %r10
    pushq %rdx
    pushq %rsi
    pushq %rdi                              /* rsp -> args[0..5] */

    movq %rax, %rdi                         /* numero */
    movq %rsp, %rsi                         /* puntero a los argumentos */
    subq $8, %rsp                           /* pila alineada a 16 para el call */
    cld
    call syscall_c_entry                    /* rax = resultado */
    addq $8, %rsp

    popq %rdi
    popq %rsi
    popq %rdx
    popq %r10
    popq %r8
    popq %r9

    popq %rcx                               /* rip de usuario */
    popq %r11                               /* rflags de usuario */
    popq %rsp                               /* rsp de usuario */
    sysretq

.Lbad_context:
    subq $8, %rsp                           /* 3 pushes: falta 8 para alinear */
    call syscall_bad_context                /* no vuelve */
    ud2
#ifdef __ELF__
.size syscall_entry, .-syscall_entry
#endif

.section .bss
.align 8
syscall_user_rsp_scratch:
    .quad 0

#ifdef __ELF__
.section .note.GNU-stack,"",@progbits
#endif
