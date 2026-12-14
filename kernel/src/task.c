#include "task.h"

static struct task task_pool[TASK_MAX];
static task_id_t   task_next_id = 1;
static size_t      task_used = 0;

// Se limpia campo por campo a proposito: asi no se genera ninguna llamada
// oculta a memset (que podria no existir en el kernel).
static void task_reset(struct task* t) {
    t->id = 0;
    t->state = TASK_UNUSED;
    t->kernel_rsp = 0;
    t->kstack_base = NULL;
    t->kstack_size = 0;
    t->wake_tick = 0;
    t->cpu_ticks = 0;
    t->exit_code = 0;
    t->cr3 = 0;

    for (size_t i = 0; i < TASK_NAME_MAX; i++) {
        t->name[i] = '\0';
    }

    t->next = NULL;
    t->prev = NULL;
    t->queue = NULL;
}

static bool task_in_pool(const struct task* t) {
    uintptr_t base = (uintptr_t)task_pool;
    uintptr_t addr = (uintptr_t)t;

    if (addr < base || addr >= base + sizeof(task_pool)) {
        return false;
    }

    return ((addr - base) % sizeof(struct task)) == 0;
}

void task_table_init(void) {
    for (size_t i = 0; i < TASK_MAX; i++) {
        task_reset(&task_pool[i]);
    }

    task_next_id = 1;
    task_used = 0;
}

struct task* task_alloc(const char* name) {
    for (size_t i = 0; i < TASK_MAX; i++) {
        struct task* t = &task_pool[i];

        if (t->state != TASK_UNUSED) {
            continue;
        }

        task_reset(t);

        t->id = task_next_id++;
        if (task_next_id == 0) {
            task_next_id = 1;      // nunca usamos el id 0
        }

        t->state = TASK_NEW;

        if (name != NULL) {
            for (size_t j = 0; j < TASK_NAME_MAX - 1 && name[j] != '\0'; j++) {
                t->name[j] = name[j];
            }
        }

        task_used++;
        return t;
    }

    return NULL;
}

bool task_release(struct task* t) {
    if (t == NULL || !task_in_pool(t)) {
        return false;
    }

    if (t->state != TASK_NEW && t->state != TASK_ZOMBIE) {
        return false;
    }

    if (t->queue != NULL) {
        return false;
    }

    task_reset(t);
    task_used--;
    return true;
}

struct task* task_find(task_id_t id) {
    if (id == 0) {
        return NULL;
    }

    for (size_t i = 0; i < TASK_MAX; i++) {
        if (task_pool[i].state != TASK_UNUSED && task_pool[i].id == id) {
            return &task_pool[i];
        }
    }

    return NULL;
}

size_t task_count(void) {
    return task_used;
}

const char* task_state_name(enum task_state state) {
    switch (state) {
    case TASK_UNUSED:   return "UNUSED";
    case TASK_NEW:      return "NEW";
    case TASK_READY:    return "READY";
    case TASK_RUNNING:  return "RUNNING";
    case TASK_BLOCKED:  return "BLOCKED";
    case TASK_SLEEPING: return "SLEEPING";
    case TASK_ZOMBIE:   return "ZOMBIE";
    }

    return "?";
}
