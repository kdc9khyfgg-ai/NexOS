#ifndef PROC_CONTEXT_H
#define PROC_CONTEXT_H

// NexOS - Isla de procesos y multitarea
// Fase 2: cambio de contexto entre hilos de kernel (System V AMD64).
// No depende de PMM, VMM, IDT ni del timer: la pila la entrega quien llama.

#include <stdint.h>
#include <stddef.h>

// Tamano minimo de pila aceptado (el marco inicial ocupa solo 64 bytes,
// el resto es para que la funcion de entrada pueda trabajar).
#define CONTEXT_MIN_STACK 1024

typedef void (*context_entry_fn)(void* arg);
typedef void (*context_exit_fn)(void);

// Prepara una pila nueva para que, al cambiar a ella con context_switch,
// arranque ejecutando entry(arg). Si entry retorna se llama a on_exit(),
// que NO debe volver.
// Devuelve el RSP inicial (el valor para context_switch) o 0 si hay error.
uint64_t context_prepare(
    void* stack_base,
    size_t stack_size,
    context_entry_fn entry,
    void* arg,
    context_exit_fn on_exit
);

// Guarda el contexto actual en la pila actual, escribe el RSP en *save_rsp
// y continua en el contexto cuyo RSP es new_rsp.
// Se guardan solo los registros que la ABI exige conservar
// (rbx, rbp, r12-r15); el resto ya lo da por perdido el compilador.
// No toca RFLAGS: las interrupciones quedan como estaban.
void context_switch(uint64_t* save_rsp, uint64_t new_rsp);

// Codigo con el que arranca todo contexto nuevo (definido en switch.S).
extern void context_trampoline(void);

#endif
