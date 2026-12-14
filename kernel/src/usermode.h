#ifndef PROC_USERMODE_H
#define PROC_USERMODE_H

// NexOS - Isla de procesos y multitarea
// Fase 6: modo usuario (Ring 3) y entrada de system calls con SYSCALL/SYSRET.
//
// Selectores de la GDT (gdt.c): 0x08 codigo kernel, 0x10 datos kernel,
// 0x2B datos usuario, 0x33 codigo usuario.

#include <stdbool.h>
#include <stdint.h>

#define USER_CS  0x33
#define USER_SS  0x2B

// Activa SYSCALL/SYSRET (EFER.SCE, STAR, LSTAR, SFMASK).
// Devuelve false si la CPU no lo soporta.
bool usermode_init(void);

// Salta a Ring 3 en rip con la pila rsp. No vuelve. Las interrupciones se
// activan al llegar a usuario (RFLAGS.IF = 1).
// Antes: el CR3 del proceso tiene que estar cargado, y la tarea actual tiene
// que tener pila propia (su RSP0 lo pone proc_arch_on_switch).
void usermode_enter(uint64_t rip, uint64_t rsp) __attribute__((noreturn));

#endif
