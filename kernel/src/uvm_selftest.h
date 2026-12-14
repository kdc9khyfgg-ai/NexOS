#ifndef PROC_UVM_SELFTEST_H
#define PROC_UVM_SELFTEST_H

// NexOS - Isla de procesos y multitarea
// Fase 5: prueba real de espacios de direcciones dentro del kernel.
// Hay que llamarla DESPUES de pmm_init y vmm_init.

#include <stdbool.h>

bool uvm_selftest_run(void);

// Numero de la primera comprobacion que fallo (0 si no fallo ninguna).
unsigned uvm_selftest_failed_step(void);

#endif
