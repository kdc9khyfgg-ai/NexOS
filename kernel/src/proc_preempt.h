#ifndef PROC_PREEMPT_H
#define PROC_PREEMPT_H

// NexOS - Isla de procesos y multitarea
// Fase 3b: prueba real de multitarea con preemption dentro del kernel.
//
// Uso desde kmain:
//   - proc_preempt_test_start() una vez, ANTES de activar las interrupciones.
//   - proc_preempt_test_poll() en el bucle principal, hasta que devuelva
//     distinto de PROC_PREEMPT_RUNNING.

#include <stdint.h>

#define PROC_PREEMPT_RUNNING  0
#define PROC_PREEMPT_OK       1
#define PROC_PREEMPT_FAIL     2

void proc_preempt_test_start(void);
int  proc_preempt_test_poll(void);

// Valores internos para depurar un FAIL:
//   0, 1, 2 = contadores de los 3 hilos que giran
//   3 = ticks que tardo en despertar el hilo dormido, 4 = si desperto (0/1)
//   5 = ticks transcurridos
uint64_t proc_preempt_value(unsigned index);

#endif