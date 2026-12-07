#ifndef PROC_SYSCALL_H
#define PROC_SYSCALL_H

// NexOS - Isla de procesos y multitarea
// Fase 4a (parte 1): tabla de system calls y despachador.
//
// Convencion (parecida a la de Linux x86-64), para cuando haya Ring 3:
//   rax = numero de la syscall
//   rdi, rsi, rdx, r10, r8, r9 = argumentos 0 a 5
//   rax = valor de retorno (negativo = error)
//
// Este archivo es C puro: no usa Assembly, ni MSR, ni memoria dinamica.
// Otras islas pueden registrar sus propias syscalls con syscall_register()
// sin tener que modificar estos archivos.

#include <stdbool.h>
#include <stdint.h>

#define SYSCALL_MAX         64

// Errores (valores negativos, como en Linux).
#define SYSCALL_EINVAL      (-22)
#define SYSCALL_ENOSYS      (-38)

// Numeros reservados para esta isla.
#define SYS_EXIT            0     // exit(codigo)
#define SYS_YIELD           1     // yield()
#define SYS_SLEEP           2     // sleep(ticks)
#define SYS_GETTID          3     // gettid() -> id de la tarea

#define SYSCALL_FIRST_FREE  16    // desde aqui pueden registrar otras islas

typedef int64_t (*syscall_fn)(const uint64_t args[6]);

// Vacia la tabla.
void syscall_table_init(void);

// Registra el manejador de una syscall. Devuelve false si el numero esta
// fuera de rango, si fn es NULL o si el numero ya estaba ocupado.
bool syscall_register(uint64_t number, syscall_fn fn);

// Libera un numero. Devuelve false si no estaba registrado.
bool syscall_unregister(uint64_t number);

// Ejecuta una syscall. Devuelve SYSCALL_ENOSYS si no existe y
// SYSCALL_EINVAL si args es NULL.
int64_t syscall_dispatch(uint64_t number, const uint64_t args[6]);

// Deja la tabla lista con las syscalls de esta isla (syscall_basic.c).
void syscall_init(void);

#endif
