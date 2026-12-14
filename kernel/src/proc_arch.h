#ifndef PROC_ARCH_H
#define PROC_ARCH_H

// NexOS - Isla de procesos y multitarea
// Fase 6: partes de arquitectura que el planificador necesita (solo kernel).

#include <stdint.h>

#include "task.h"

// Pila de kernel que usa la entrada de syscall (la de la tarea actual).
extern uint64_t syscall_kernel_rsp;

// El planificador la llama justo antes de cambiar a la tarea next:
// actualiza RSP0 del TSS, la pila de syscall y el CR3.
void proc_arch_on_switch(struct task* next);

// El planificador la llama al liberar una tarea terminada:
// destruye su espacio de direcciones si tenia uno.
void proc_arch_on_reap(struct task* z);

#endif
