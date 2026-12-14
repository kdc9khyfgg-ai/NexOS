#include <stdint.h>
#include <stddef.h>

#include "context.h"
#include "sched.h"
#include "proc_selftest.h"
#include "uvm_selftest.h"

static unsigned failed_step = 0;

#define FAIL(n) do { failed_step = (n); return false; } while (0)

unsigned proc_selftest_failed_step(void) {
    return failed_step;
}

// ===========================================================================
// Fase 2b: cambio de contexto directo
// ===========================================================================

#define CTX_ROUNDS      3
#define CTX_STACK_SIZE  8192
#define CTX_MAX_EVENTS  16

static uint8_t stack_a[CTX_STACK_SIZE] __attribute__((aligned(16)));
static uint8_t stack_b[CTX_STACK_SIZE] __attribute__((aligned(16)));

static uint64_t main_rsp;
static uint64_t rsp_a;
static uint64_t rsp_b;

static volatile uint32_t events[CTX_MAX_EVENTS];
static volatile size_t   event_count;

static volatile int a_finished;
static volatile int b_finished;

struct thread_arg {
    uint32_t  tag;       // 1 = hilo A, 2 = hilo B
    uint64_t* my_rsp;    // donde guardar el RSP al ceder el control
};

static struct thread_arg arg_a = { 1, &rsp_a };
static struct thread_arg arg_b = { 2, &rsp_b };

static void record(uint32_t value) {
    if (event_count < CTX_MAX_EVENTS) {
        events[event_count] = value;
        event_count++;
    }
}

static void thread_body(void* p) {
    struct thread_arg* arg = (struct thread_arg*)p;

    for (uint32_t i = 0; i < CTX_ROUNDS; i++) {
        record(arg->tag * 10 + i);
        context_switch(arg->my_rsp, main_rsp);
    }
}

static void thread_a_exit(void) {
    a_finished = 1;
    context_switch(&rsp_a, main_rsp);

    for (;;) {
        __asm__ volatile ("hlt");
    }
}

static void thread_b_exit(void) {
    b_finished = 1;
    context_switch(&rsp_b, main_rsp);

    for (;;) {
        __asm__ volatile ("hlt");
    }
}

static bool selftest_context(void) {
    event_count = 0;
    a_finished = 0;
    b_finished = 0;

    for (size_t i = 0; i < CTX_MAX_EVENTS; i++) {
        events[i] = 0;
    }

    rsp_a = context_prepare(stack_a, sizeof(stack_a),
                            thread_body, &arg_a, thread_a_exit);
    rsp_b = context_prepare(stack_b, sizeof(stack_b),
                            thread_body, &arg_b, thread_b_exit);

    if (rsp_a == 0 || rsp_b == 0) {
        FAIL(1);
    }

    for (uint32_t round = 0; round < CTX_ROUNDS; round++) {
        context_switch(&main_rsp, rsp_a);
        context_switch(&main_rsp, rsp_b);
    }

    context_switch(&main_rsp, rsp_a);
    context_switch(&main_rsp, rsp_b);

    // Orden esperado: A0 B0 A1 B1 A2 B2  ->  10 20 11 21 12 22
    static const uint32_t expected[6] = { 10, 20, 11, 21, 12, 22 };

    if (event_count != 6) {
        FAIL(2);
    }

    for (size_t i = 0; i < 6; i++) {
        if (events[i] != expected[i]) {
            FAIL(3);
        }
    }

    if (a_finished != 1 || b_finished != 1) {
        FAIL(4);
    }

    return true;
}

// ===========================================================================
// Fase 3a: planificador cooperativo
// ===========================================================================

#define S_THREADS  3
#define S_ROUNDS   3

static volatile uint32_t s_events[32];
static volatile size_t   s_count;
static volatile int      s_done[S_THREADS];
static volatile int      s_counter;
static volatile int      s_block_flag;

struct s_arg {
    uint32_t tag;        // 1..3
};

static struct s_arg s_args[S_THREADS] = { { 1 }, { 2 }, { 3 } };

static void s_record(uint32_t value) {
    if (s_count < 32) {
        s_events[s_count] = value;
        s_count++;
    }
}

// Cada hilo anota un evento y cede, S_ROUNDS veces.
static void s_thread(void* p) {
    struct s_arg* arg = (struct s_arg*)p;

    for (uint32_t i = 0; i < S_ROUNDS; i++) {
        s_record(arg->tag * 10 + i);
        sched_yield();
    }

    s_done[arg->tag - 1] = 1;
}

// Hilo corto: solo cuenta.
static void s_counter_thread(void* p) {
    (void)p;
    s_counter++;
}

// Hilo que se bloquea hasta que lo despierten.
static void s_blocker_thread(void* p) {
    (void)p;
    s_block_flag = 1;
    sched_block();
    s_block_flag = 2;
}

static bool selftest_sched(void) {
    s_count = 0;
    s_counter = 0;
    s_block_flag = 0;

    for (int i = 0; i < S_THREADS; i++) {
        s_done[i] = 0;
    }

    sched_init();

    struct task* me = sched_current();

    if (me == NULL || me->state != TASK_RUNNING) {
        FAIL(21);
    }

    // sched_block en kmain no debe bloquear (si bloqueara, se colgaria aca).
    sched_block();

    // ---- Tres hilos turnandose con kmain --------------------------------
    for (int i = 0; i < S_THREADS; i++) {
        if (sched_create("hilo", s_thread, &s_args[i]) == NULL) {
            FAIL(22);
        }
    }

    if (sched_ready_count() != S_THREADS) {
        FAIL(23);
    }

    for (int r = 0; r < S_ROUNDS; r++) {
        sched_yield();
    }

    // Cada vuelta, los tres hilos avanzan una vez y en orden.
    static const uint32_t expected[9] = { 10, 20, 30, 11, 21, 31, 12, 22, 32 };

    if (s_count != 9) {
        FAIL(24);
    }

    for (size_t i = 0; i < 9; i++) {
        if (s_events[i] != expected[i]) {
            FAIL(25);
        }
    }

    if (s_done[0] || s_done[1] || s_done[2]) {
        FAIL(26);
    }

    // Un turno mas: todos terminan.
    sched_yield();

    if (!s_done[0] || !s_done[1] || !s_done[2]) {
        FAIL(27);
    }

    if (sched_zombie_count() != S_THREADS || sched_ready_count() != 0) {
        FAIL(28);
    }

    // El siguiente sched_yield libera a los terminados.
    sched_yield();

    if (sched_zombie_count() != 0 || task_count() != 1) {
        FAIL(29);
    }

    // ---- Se agotan las pilas y se reutilizan ------------------------------
    for (int i = 0; i < SCHED_MAX_STACKS; i++) {
        if (sched_create("corto", s_counter_thread, NULL) == NULL) {
            FAIL(31);
        }
    }

    if (sched_create("de mas", s_counter_thread, NULL) != NULL) {
        FAIL(32);
    }

    sched_yield();    // todos corren y terminan
    sched_yield();    // se liberan

    if (s_counter != SCHED_MAX_STACKS || task_count() != 1) {
        FAIL(33);
    }

    if (sched_create("otra vez", s_counter_thread, NULL) == NULL) {
        FAIL(34);
    }

    sched_yield();
    sched_yield();

    if (s_counter != SCHED_MAX_STACKS + 1 || task_count() != 1) {
        FAIL(35);
    }

    // ---- Bloquear y despertar -----------------------------------------------
    struct task* blocker = sched_create("bloqueado", s_blocker_thread, NULL);

    if (blocker == NULL) {
        FAIL(41);
    }

    sched_yield();    // corre, se bloquea y vuelve aca

    if (s_block_flag != 1 || blocker->state != TASK_BLOCKED) {
        FAIL(42);
    }

    sched_yield();    // nadie listo: no pasa nada

    if (s_block_flag != 1) {
        FAIL(43);
    }

    if (!sched_unblock(blocker)) {
        FAIL(44);
    }

    if (sched_unblock(blocker)) {      // ya no esta bloqueado
        FAIL(45);
    }

    sched_yield();    // continua y termina

    if (s_block_flag != 2) {
        FAIL(46);
    }

    sched_yield();    // se libera

    if (task_count() != 1 || sched_zombie_count() != 0) {
        FAIL(47);
    }

    return true;
}

bool proc_selftest_run(void) {
    failed_step = 0;

    if (!selftest_context()) {
        return false;
    }

    if (!selftest_sched()) {
        return false;
    }

    if (!uvm_selftest_run()) {
        failed_step = 50 + uvm_selftest_failed_step();
        return false;
    }

    return true;
}
