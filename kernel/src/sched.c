#include <stdint.h>
#include <stddef.h>

#include "sched.h"
#include "context.h"

// Ganchos de arquitectura: al cambiar de tarea (RSP0 del TSS, CR3) y al
// liberar una tarea terminada (destruir su espacio de direcciones).
#ifdef NEXOS_HOST_TEST
static inline void proc_arch_on_switch(struct task* next) { (void)next; }
static inline void proc_arch_on_reap(struct task* z) { (void)z; }
#else
#include "proc_arch.h"
#endif

// ---- Control de interrupciones -------------------------------------------
// Las colas no tienen bloqueo, asi que toda operacion del planificador se
// hace con las interrupciones desactivadas. NEXOS_HOST_TEST solo se define
// al probar en el PC; el kernel nunca lo define.

#ifdef NEXOS_HOST_TEST

static inline uint64_t irq_save(void) { return 0; }
static inline void irq_restore(uint64_t flags) { (void)flags; }
static inline void irq_enable(void) {}
#define cpu_halt() __builtin_trap()

#else

static inline uint64_t irq_save(void) {
    uint64_t flags;
    __asm__ volatile (
        "pushfq\n\t"
        "popq %0\n\t"
        "cli"
        : "=r"(flags)
        :
        : "memory"
        );
    return flags;
}

// Solo reactiva las interrupciones si estaban activadas antes.
static inline void irq_restore(uint64_t flags) {
    if (flags & (1ULL << 9)) {
        __asm__ volatile ("sti" : : : "memory");
    }
}

static inline void irq_enable(void) {
    __asm__ volatile ("sti" : : : "memory");
}

#define cpu_halt() __asm__ volatile ("hlt")

#endif

// ---- Estado del planificador ---------------------------------------------

struct start_info {
    sched_entry_fn entry;
    void* arg;
};

static uint8_t sched_stacks[SCHED_MAX_STACKS][SCHED_STACK_SIZE]
__attribute__((aligned(16)));
static bool              stack_used[SCHED_MAX_STACKS];
static struct start_info start_infos[SCHED_MAX_STACKS];

static struct task_queue ready_queue;
static struct task_queue zombie_queue;
static struct task_queue sleep_queue;
static struct task* current_task = NULL;
static struct task* idle_task = NULL;
static bool              initialized = false;

static volatile uint64_t tick_count = 0;
static uint32_t          quantum_left = SCHED_QUANTUM_TICKS;

// ---- Piezas internas (siempre con interrupciones desactivadas) ------------

// Cambia de la tarea cur a next. El que entra empieza con turno completo.
static void switch_to(struct task* cur, struct task* next) {
    next->state = TASK_RUNNING;
    current_task = next;
    quantum_left = SCHED_QUANTUM_TICKS;
    proc_arch_on_switch(next);
    context_switch(&cur->kernel_rsp, next->kernel_rsp);
}

static bool stack_index_of(const struct task* t, size_t* index) {
    uintptr_t base = (uintptr_t)sched_stacks;
    uintptr_t addr = (uintptr_t)t->kstack_base;

    if (addr < base || addr >= base + sizeof(sched_stacks)) {
        return false;
    }

    *index = (addr - base) / SCHED_STACK_SIZE;
    return true;
}

// Libera las tareas terminadas. Nunca se llama sobre la tarea actual:
// una tarea que termino ya no esta corriendo, asi que su pila es libre.
static void reap_zombies(void) {
    struct task* z;

    while ((z = tq_pop(&zombie_queue)) != NULL) {
        size_t index;

        if (stack_index_of(z, &index)) {
            stack_used[index] = false;
        }

        proc_arch_on_reap(z);

        z->kstack_base = NULL;
        z->kstack_size = 0;
        task_release(z);
    }
}

// Pasa a READY las tareas dormidas cuyo momento ya llego.
static void wake_sleepers(void) {
    struct task* t = sleep_queue.head;

    while (t != NULL) {
        struct task* next = t->next;     // t sale de la cola: guardamos el siguiente

        if (t->wake_tick <= tick_count) {
            tq_remove(&sleep_queue, t);
            t->state = TASK_READY;
            tq_push(&ready_queue, t);
        }

        t = next;
    }
}

// Primera funcion de todo hilo nuevo.
static void thread_start(void* p) {
    struct start_info* info = (struct start_info*)p;

    // Se llega aqui desde dentro del planificador, con interrupciones
    // desactivadas. Un hilo empieza con ellas activadas.
    irq_enable();

    info->entry(info->arg);
}

// Se llama cuando la funcion de entrada retorna.
static void thread_finished(void) {
    sched_exit(0);
}

// ---- API publica -----------------------------------------------------------

void sched_init(void) {
    if (initialized) {
        return;
    }

    uint64_t flags = irq_save();

    task_table_init();
    tq_init(&ready_queue);
    tq_init(&zombie_queue);
    tq_init(&sleep_queue);

    for (size_t i = 0; i < SCHED_MAX_STACKS; i++) {
        stack_used[i] = false;
    }

    tick_count = 0;
    quantum_left = SCHED_QUANTUM_TICKS;

    idle_task = task_alloc("kmain");

    if (idle_task != NULL) {
        idle_task->state = TASK_RUNNING;
        current_task = idle_task;
        initialized = true;
    }

    irq_restore(flags);
}

struct task* sched_current(void) {
    return current_task;
}

struct task* sched_create(const char* name, sched_entry_fn entry, void* arg) {
    if (!initialized || entry == NULL) {
        return NULL;
    }

    uint64_t flags = irq_save();
    struct task* result = NULL;

    reap_zombies();

    size_t slot = SCHED_MAX_STACKS;

    for (size_t i = 0; i < SCHED_MAX_STACKS; i++) {
        if (!stack_used[i]) {
            slot = i;
            break;
        }
    }

    if (slot != SCHED_MAX_STACKS) {
        struct task* t = task_alloc(name);

        if (t != NULL) {
            start_infos[slot].entry = entry;
            start_infos[slot].arg = arg;

            uint64_t rsp = context_prepare(
                sched_stacks[slot],
                SCHED_STACK_SIZE,
                thread_start,
                &start_infos[slot],
                thread_finished
            );

            if (rsp == 0) {
                task_release(t);
            }
            else {
                stack_used[slot] = true;
                t->kstack_base = sched_stacks[slot];
                t->kstack_size = SCHED_STACK_SIZE;
                t->kernel_rsp = rsp;
                t->state = TASK_READY;
                tq_push(&ready_queue, t);
                result = t;
            }
        }
    }

    irq_restore(flags);
    return result;
}

void sched_yield(void) {
    if (!initialized) {
        return;
    }

    uint64_t flags = irq_save();

    reap_zombies();

    if (ready_queue.count > 0) {
        struct task* cur = current_task;

        cur->state = TASK_READY;
        tq_push(&ready_queue, cur);

        struct task* next = tq_pop(&ready_queue);
        switch_to(cur, next);
    }

    irq_restore(flags);
}

void sched_exit(int code) {
    irq_save();      // no se restaura: esta tarea no vuelve

    struct task* cur = current_task;

    // La tarea kmain no puede terminar: el kernel se quedaria sin nadie.
    if (cur == NULL || cur == idle_task) {
        for (;;) {
            cpu_halt();
        }
    }

    cur->exit_code = code;
    cur->state = TASK_ZOMBIE;
    tq_push(&zombie_queue, cur);

    // Siempre hay alguien: kmain esta en la cola de listos mientras
    // otra tarea corre.
    struct task* next = tq_pop(&ready_queue);

    if (next != NULL) {
        switch_to(cur, next);
    }

    for (;;) {
        cpu_halt();
    }
}

void sched_block(void) {
    if (!initialized) {
        return;
    }

    uint64_t flags = irq_save();

    reap_zombies();

    struct task* cur = current_task;

    if (cur != idle_task) {
        struct task* next = tq_pop(&ready_queue);

        if (next != NULL) {
            cur->state = TASK_BLOCKED;
            switch_to(cur, next);
        }
    }

    irq_restore(flags);
}

bool sched_unblock(struct task* t) {
    if (!initialized || t == NULL) {
        return false;
    }

    uint64_t flags = irq_save();
    bool woke = false;

    if (t->state == TASK_BLOCKED && t->queue == NULL) {
        t->state = TASK_READY;
        woke = tq_push(&ready_queue, t);
    }

    irq_restore(flags);
    return woke;
}

// ---- Fase 3b: tiempo y preemption --------------------------------------------

void sched_sleep(uint64_t ticks) {
    if (!initialized) {
        return;
    }

    if (ticks == 0) {
        sched_yield();
        return;
    }

    uint64_t flags = irq_save();

    reap_zombies();

    struct task* cur = current_task;

    if (cur == idle_task) {
        // kmain no puede dormirse (siempre tiene que haber alguien listo).
        uint64_t target = tick_count + ticks;

        irq_restore(flags);

        while (tick_count < target) {
            sched_yield();
        }

        return;
    }

    struct task* next = tq_pop(&ready_queue);

    if (next != NULL) {
        cur->wake_tick = tick_count + ticks;
        cur->state = TASK_SLEEPING;
        tq_push(&sleep_queue, cur);
        switch_to(cur, next);
    }

    irq_restore(flags);
}

uint64_t sched_ticks(void) {
    return tick_count;
}

void sched_tick(void) {
    if (!initialized) {
        return;
    }

    uint64_t flags = irq_save();

    tick_count++;

    struct task* cur = current_task;
    cur->cpu_ticks++;

    reap_zombies();
    wake_sleepers();

    if (ready_queue.count == 0) {
        // Nadie mas quiere la CPU: la tarea actual sigue con turno nuevo.
        quantum_left = SCHED_QUANTUM_TICKS;
    }
    else {
        if (quantum_left > 0) {
            quantum_left--;
        }

        if (quantum_left == 0) {
            cur->state = TASK_READY;
            tq_push(&ready_queue, cur);

            struct task* next = tq_pop(&ready_queue);
            switch_to(cur, next);
        }
    }

    irq_restore(flags);
}

size_t sched_ready_count(void) {
    return ready_queue.count;
}

size_t sched_zombie_count(void) {
    return zombie_queue.count;
}

size_t sched_sleeping_count(void) {
    return sleep_queue.count;
}