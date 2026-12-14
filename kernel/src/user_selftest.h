#ifndef PROC_USER_SELFTEST_H
#define PROC_USER_SELFTEST_H

// NexOS - Isla de procesos y multitarea
// Fase 6: prueba real de Ring 3 y system calls dentro del kernel.
// Hay que llamarla DESPUES de pmm_init, vmm_init y uvm_selftest_run.

#include <stdbool.h>

bool user_selftest_run(void);

// Numero de la primera comprobacion que fallo (0 si no fallo ninguna).
unsigned user_selftest_failed_step(void);

#endif
