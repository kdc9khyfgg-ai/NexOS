#ifndef PROC_TASK_H
#define PROC_TASK_H

// NexOS - Isla de procesos y multitarea
// Fase 1: tabla de tareas y colas. Sin dependencias del resto del kernel
// (no usa memoria dinamica, ni libc, ni hardware).

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define TASK_MAX       64
#define TASK_NAME_MAX  16

// Se llama task_id_t (y no pid_t) para no chocar con <sys/types.h>.
// El id 0 nunca es valido.
typedef uint32_t task_id_t;

enum task_state {
    TASK_UNUSED = 0,   // casilla libre
    TASK_NEW,          // creada, todavia no entro al planificador
    TASK_READY,        // lista para ejecutarse
    TASK_RUNNING,      // ejecutandose ahora
    TASK_BLOCKED,      // esperando un evento
    TASK_SLEEPING,     // esperando que pase un tiempo
    TASK_ZOMBIE        // termino, espera ser liberada
};

struct task_queue;

struct task {
    task_id_t        id;
    enum task_state  state;

    uint64_t         kernel_rsp;   // RSP guardado al hacer cambio de contexto (Fase 2)
    void* kstack_base;  // base de la pila de kernel (Fase 2)
    size_t           kstack_size;

    uint64_t         wake_tick;    // tick en el que despierta (Fase 3)
    uint64_t         cpu_ticks;    // ticks consumidos
    int32_t          exit_code;
    uint64_t         cr3;          // espacio de direcciones del proceso (0 = el del kernel)

        char             name[TASK_NAME_MAX];

    struct task* next;       // enlaces de la cola donde este
    struct task* prev;
    struct task_queue* queue;      // cola actual, NULL si no esta en ninguna
};

struct task_queue {
    struct task* head;
    struct task* tail;
    size_t       count;
};

// ---- Tabla de tareas (task.c) ----
void         task_table_init(void);
struct task* task_alloc(const char* name);    // NULL si la tabla esta llena
bool         task_release(struct task* t);    // solo NEW o ZOMBIE y fuera de colas
struct task* task_find(task_id_t id);         // NULL si no existe
size_t       task_count(void);
const char* task_state_name(enum task_state state);

// ---- Colas (taskq.c) ----
// IMPORTANTE: no tienen bloqueo. Cuando se usen desde el kernel real,
// el que llama debe tener las interrupciones desactivadas.
void         tq_init(struct task_queue* q);
bool         tq_push(struct task_queue* q, struct task* t);    // al final
struct task* tq_pop(struct task_queue* q);                     // saca el primero
bool         tq_remove(struct task_queue* q, struct task* t);  // saca cualquiera
size_t       tq_count(const struct task_queue* q);

#endif
