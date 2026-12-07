#include "syscall.h"

static syscall_fn syscall_table[SYSCALL_MAX];

void syscall_table_init(void) {
    for (uint64_t i = 0; i < SYSCALL_MAX; i++) {
        syscall_table[i] = (syscall_fn)0;
    }
}

bool syscall_register(uint64_t number, syscall_fn fn) {
    if (number >= SYSCALL_MAX || fn == (syscall_fn)0) {
        return false;
    }

    if (syscall_table[number] != (syscall_fn)0) {
        return false;
    }

    syscall_table[number] = fn;
    return true;
}

bool syscall_unregister(uint64_t number) {
    if (number >= SYSCALL_MAX || syscall_table[number] == (syscall_fn)0) {
        return false;
    }

    syscall_table[number] = (syscall_fn)0;
    return true;
}

int64_t syscall_dispatch(uint64_t number, const uint64_t args[6]) {
    if (args == (const uint64_t*)0) {
        return SYSCALL_EINVAL;
    }

    // Un numero enorme viene de usuario: se valida antes de usarlo de indice.
    if (number >= SYSCALL_MAX || syscall_table[number] == (syscall_fn)0) {
        return SYSCALL_ENOSYS;
    }

    return syscall_table[number](args);
}
