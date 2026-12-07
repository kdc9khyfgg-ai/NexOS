// Pruebas de la Fase 1 (se compilan en el PC, no dentro del kernel).
#include <stdio.h>
#include <string.h>
#include "task.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        printf("FALLO linea %d: %s\n", __LINE__, #cond); \
    } \
} while (0)

static void test_alloc_and_release(void) {
    task_table_init();
    CHECK(task_count() == 0);

    struct task* all[TASK_MAX];
    for (size_t i = 0; i < TASK_MAX; i++) {
        all[i] = task_alloc("t");
        CHECK(all[i] != NULL);
        CHECK(all[i]->id != 0);
        CHECK(all[i]->state == TASK_NEW);
    }

    CHECK(task_count() == TASK_MAX);
    CHECK(task_alloc("extra") == NULL);          // tabla llena

    for (size_t i = 0; i < TASK_MAX; i++) {      // ids unicos
        for (size_t j = i + 1; j < TASK_MAX; j++) {
            CHECK(all[i]->id != all[j]->id);
        }
    }

    task_id_t old_id = all[5]->id;
    CHECK(task_release(all[5]));
    CHECK(task_find(old_id) == NULL);
    CHECK(task_count() == TASK_MAX - 1);

    struct task* again = task_alloc("nueva");
    CHECK(again != NULL);
    CHECK(again->id != old_id);                  // el id no se reutiliza
    CHECK(task_find(again->id) == again);
}

static void test_names_and_find(void) {
    task_table_init();

    struct task* a = task_alloc("0123456789ABCDEFGHIJ");
    CHECK(strlen(a->name) == TASK_NAME_MAX - 1); // se recorta
    CHECK(a->name[TASK_NAME_MAX - 1] == '\0');

    struct task* b = task_alloc(NULL);
    CHECK(b != NULL && b->name[0] == '\0');

    CHECK(task_find(0) == NULL);
    CHECK(task_find(99999) == NULL);
    CHECK(task_find(a->id) == a);
}

static void test_release_rules(void) {
    task_table_init();

    CHECK(!task_release(NULL));

    struct task fake;
    CHECK(!task_release(&fake));                 // no pertenece a la tabla

    struct task* t = task_alloc("x");
    t->state = TASK_READY;
    CHECK(!task_release(t));                     // READY no se libera
    t->state = TASK_ZOMBIE;

    struct task_queue q;
    tq_init(&q);
    CHECK(tq_push(&q, t));
    CHECK(!task_release(t));                     // en una cola no se libera
    CHECK(tq_remove(&q, t));
    CHECK(task_release(t));
    CHECK(!task_release(t));                     // doble liberacion
}

static void test_queue(void) {
    task_table_init();

    struct task_queue q, other;
    tq_init(&q);
    tq_init(&other);

    CHECK(tq_pop(&q) == NULL);                   // vacia

    struct task* a = task_alloc("a");
    struct task* b = task_alloc("b");
    struct task* c = task_alloc("c");
    struct task* d = task_alloc("d");

    CHECK(tq_push(&q, a));
    CHECK(tq_push(&q, b));
    CHECK(tq_push(&q, c));
    CHECK(tq_push(&q, d));
    CHECK(tq_count(&q) == 4);

    CHECK(!tq_push(&q, a));                      // doble insercion
    CHECK(!tq_push(&other, a));                  // en otra cola
    CHECK(!tq_remove(&other, a));                // cola equivocada
    CHECK(!tq_push(NULL, a));
    CHECK(!tq_push(&q, NULL));

    CHECK(tq_remove(&q, b));                     // del medio
    CHECK(tq_remove(&q, d));                     // de la cola
    CHECK(tq_count(&q) == 2);
    CHECK(b->queue == NULL && b->next == NULL && b->prev == NULL);

    CHECK(tq_pop(&q) == a);                      // FIFO
    CHECK(tq_pop(&q) == c);
    CHECK(tq_pop(&q) == NULL);
    CHECK(tq_count(&q) == 0);
    CHECK(q.head == NULL && q.tail == NULL);

    CHECK(tq_push(&q, c));                       // se puede reusar
    CHECK(tq_pop(&q) == c);
}

int main(void) {
    test_alloc_and_release();
    test_names_and_find();
    test_release_rules();
    test_queue();

    printf("%d comprobaciones, %d fallos\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
