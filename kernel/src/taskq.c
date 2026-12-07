#include "task.h"

void tq_init(struct task_queue* q) {
    if (q == NULL) {
        return;
    }

    q->head = NULL;
    q->tail = NULL;
    q->count = 0;
}

static void tq_unlink(struct task_queue* q, struct task* t) {
    if (t->prev != NULL) {
        t->prev->next = t->next;
    }
    else {
        q->head = t->next;
    }

    if (t->next != NULL) {
        t->next->prev = t->prev;
    }
    else {
        q->tail = t->prev;
    }

    t->next = NULL;
    t->prev = NULL;
    t->queue = NULL;
    q->count--;
}

bool tq_push(struct task_queue* q, struct task* t) {
    // Una tarea solo puede estar en una cola a la vez.
    if (q == NULL || t == NULL || t->queue != NULL) {
        return false;
    }

    t->next = NULL;
    t->prev = q->tail;

    if (q->tail != NULL) {
        q->tail->next = t;
    }
    else {
        q->head = t;
    }

    q->tail = t;
    t->queue = q;
    q->count++;
    return true;
}

struct task* tq_pop(struct task_queue* q) {
    if (q == NULL || q->head == NULL) {
        return NULL;
    }

    struct task* t = q->head;
    tq_unlink(q, t);
    return t;
}

bool tq_remove(struct task_queue* q, struct task* t) {
    if (q == NULL || t == NULL || t->queue != q) {
        return false;
    }

    tq_unlink(q, t);
    return true;
}

size_t tq_count(const struct task_queue* q) {
    return q != NULL ? q->count : 0;
}
