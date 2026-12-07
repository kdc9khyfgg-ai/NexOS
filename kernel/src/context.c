#include "context.h"

uint64_t context_prepare(
    void* stack_base,
    size_t stack_size,
    context_entry_fn entry,
    void* arg,
    context_exit_fn on_exit
) {
    if (stack_base == NULL || entry == NULL || on_exit == NULL ||
        stack_size < CONTEXT_MIN_STACK) {
        return 0;
    }

    // Tope de la pila, alineado a 16 bytes hacia abajo.
    uintptr_t top = ((uintptr_t)stack_base + stack_size) & ~(uintptr_t)15;

    uint64_t* sp = (uint64_t*)top;

    // De arriba hacia abajo. context_switch hace 6 pop y un ret,
    // asi que el orden tiene que ser exactamente este.
    *--sp = 0;                                      // direccion de retorno falsa
    *--sp = (uint64_t)(uintptr_t)context_trampoline; // la usa el ret
    *--sp = 0;                                      // rbp
    *--sp = 0;                                      // rbx
    *--sp = (uint64_t)(uintptr_t)arg;               // r12
    *--sp = (uint64_t)(uintptr_t)entry;             // r13
    *--sp = (uint64_t)(uintptr_t)on_exit;           // r14
    *--sp = 0;                                      // r15

    return (uint64_t)(uintptr_t)sp;
}
