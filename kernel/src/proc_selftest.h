#ifndef PROC_SELFTEST_H
#define PROC_SELFTEST_H

// NexOS - Isla de procesos y multitarea
// Pruebas reales dentro del kernel:
//   Fase 2b: cambio de contexto entre dos hilos.
//   Fase 3a: planificador cooperativo (crear, ceder, terminar, bloquear).

#include <stdbool.h>

// Devuelve true si todas las pruebas pasaron.
// No usa PMM, VMM, IDT ni el timer. Se puede llamar con interrupciones
// activadas o desactivadas.
bool proc_selftest_run(void);

// Numero de la primera comprobacion que fallo (0 si no fallo ninguna).
unsigned proc_selftest_failed_step(void);

#endif
