#include "syscall.h"
#include "sched.h"

// Mas de esto (unas 3 horas a 100 Hz) se considera un error del llamador.
#define SYS_SLEEP_MAX_TICKS  1000000ULL

static int64_t sys_exit(const uint64_t args[6]) {
    sched_exit((int)args[0]);     // no vuelve
}

static int64_t sys_yield(const uint64_t args[6]) {
    (void)args;
    sched_yield();
    return 0;
}

static int64_t sys_sleep(const uint64_t args[6]) {
    if (args[0] > SYS_SLEEP_MAX_TICKS) {
        return SYSCALL_EINVAL;
    }

    sched_sleep(args[0]);
    return 0;
}

static int64_t sys_gettid(const uint64_t args[6]) {
    (void)args;

    struct task* t = sched_current();

    if (t == NULL) {
        return SYSCALL_ENOSYS;
    }

    return (int64_t)t->id;
}

void syscall_init(void) {
    syscall_table_init();

    syscall_register(SYS_EXIT,   sys_exit);
    syscall_register(SYS_YIELD,  sys_yield);
    syscall_register(SYS_SLEEP,  sys_sleep);
    syscall_register(SYS_GETTID, sys_gettid);
}
