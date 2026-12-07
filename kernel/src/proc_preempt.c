#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "sched.h"
#include "proc_preempt.h"

#define PREEMPT_SPINNERS       3
#define PREEMPT_SLEEP_TICKS    20
#define PREEMPT_SLEEP_MAX      120
#define PREEMPT_VERDICT_TICKS  200     // 2 segundos a 100 Hz

static volatile uint64_t counters[PREEMPT_SPINNERS];
static volatile int      stop_flag;
static volatile int      sleeper_done;
static volatile uint64_t sleeper_delta;

static bool started;
static bool create_failed;
static int  verdict;

// Gira sin ceder nunca el turno: solo el timer puede sacarlo de la CPU.
static void spinner(void* p) {
    uint32_t index = (uint32_t)(uintptr_t)p;

    while (!stop_flag) {
        counters[index]++;
    }
}

// Se duerme un rato y mide cuanto tardo realmente.
static void sleeper(void* p) {
    (void)p;

    uint64_t t0 = sched_ticks();
    sched_sleep(PREEMPT_SLEEP_TICKS);
    sleeper_delta = sched_ticks() - t0;
    sleeper_done = 1;
}

void proc_preempt_test_start(void) {
    stop_flag = 0;
    sleeper_done = 0;
    sleeper_delta = 0;
    verdict = PROC_PREEMPT_RUNNING;
    create_failed = false;

    for (size_t i = 0; i < PREEMPT_SPINNERS; i++) {
        counters[i] = 0;
    }

    sched_init();

    for (size_t i = 0; i < PREEMPT_SPINNERS; i++) {
        if (sched_create("giro", spinner, (void*)(uintptr_t)i) == NULL) {
            create_failed = true;
        }
    }

    if (sched_create("duerme", sleeper, NULL) == NULL) {
        create_failed = true;
    }

    sched_start_preemption();
    started = true;
}

int proc_preempt_test_poll(void) {
    if (!started) {
        return PROC_PREEMPT_RUNNING;
    }

    if (verdict != PROC_PREEMPT_RUNNING) {
        return verdict;
    }

    if (create_failed) {
        stop_flag = 1;
        verdict = PROC_PREEMPT_FAIL;
        return verdict;
    }

    if (sched_ticks() < PREEMPT_VERDICT_TICKS) {
        return PROC_PREEMPT_RUNNING;
    }

    bool ok = true;

    // Los tres hilos tienen que haber corrido aunque nunca cedieron.
    for (size_t i = 0; i < PREEMPT_SPINNERS; i++) {
        if (counters[i] == 0) {
            ok = false;
        }
    }

    // El hilo dormido tiene que haber despertado, ni antes ni muy tarde.
    if (!sleeper_done ||
        sleeper_delta < PREEMPT_SLEEP_TICKS ||
        sleeper_delta > PREEMPT_SLEEP_MAX) {
        ok = false;
    }

    // Los hilos terminan solos y el timer libera sus pilas.
    stop_flag = 1;

    verdict = ok ? PROC_PREEMPT_OK : PROC_PREEMPT_FAIL;
    return verdict;
}

uint64_t proc_preempt_value(unsigned index) {
    switch (index) {
    case 0: return counters[0];
    case 1: return counters[1];
    case 2: return counters[2];
    case 3: return sleeper_delta;
    case 4: return (uint64_t)sleeper_done;
    case 5: return sched_ticks();
    default: return 0;
    }
}