#ifndef PROC_SCHED_H
#define PROC_SCHED_H

// NexOS - Isla de procesos y multitarea
// Planificador round-robin para hilos de kernel.
//   Fase 3a: cooperativo (sched_yield).
//   Fase 3b: con preemption por timer (sched_tick) y sched_sleep.
//
// No depende de PMM ni VMM: las pilas salen de un pool estatico.
// Solo sched_timer.c conoce a la IDT.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "task.h"

#define SCHED_MAX_STACKS     8        // maximo de hilos creados con sched_create
#define SCHED_STACK_SIZE     16384    // pila de kernel por hilo, en bytes
#define SCHED_QUANTUM_TICKS  5        // ticks por turno (50 ms a 100 Hz)

typedef void (*sched_entry_fn)(void* arg);

// Convierte el contexto actual (kmain) en la tarea "kmain" (la tarea idle).
// Si se llama mas de una vez, las siguientes llamadas no hacen nada.
void sched_init(void);

// Tarea que se esta ejecutando (NULL si sched_init no se llamo).
struct task* sched_current(void);

// Crea un hilo de kernel que ejecuta entry(arg) y lo deja listo (READY).
// Devuelve NULL si no hay tareas o pilas libres.
// Cuando entry retorna, el hilo termina solo.
struct task* sched_create(const char* name, sched_entry_fn entry, void* arg);

// Cede el control al siguiente hilo listo. Si no hay otro, retorna enseguida.
void sched_yield(void);

// Termina la tarea actual. No vuelve. La tarea kmain (idle) no puede terminar.
void sched_exit(int code) __attribute__((noreturn));

// Bloquea la tarea actual hasta que alguien llame a sched_unblock sobre ella.
// La tarea kmain (idle) nunca se bloquea: la llamada no hace nada.
void sched_block(void);

// Despierta una tarea bloqueada. Devuelve false si no estaba bloqueada.
bool sched_unblock(struct task* t);

// ---- Fase 3b ----

// Duerme la tarea actual durante "ticks" ticks del timer.
// kmain (idle) no se duerme de verdad: espera cediendo el turno, asi que
// necesita que las interrupciones esten activadas para que pase el tiempo.
void sched_sleep(uint64_t ticks);

// Ticks transcurridos desde que se activo la preemption.
uint64_t sched_ticks(void);

// Debe llamarse en cada tick del timer, con las interrupciones desactivadas
// y DESPUES de mandar el EOI al PIC. Cuenta el tiempo, despierta a los que
// duermen y le quita la CPU a quien agoto su turno.
void sched_tick(void);

// Engancha sched_tick al IRQ 0 (definido en sched_timer.c).
void sched_start_preemption(void);

size_t sched_ready_count(void);    // tareas esperando turno
size_t sched_zombie_count(void);   // tareas terminadas que aun no se liberaron
size_t sched_sleeping_count(void); // tareas dormidas

#endif