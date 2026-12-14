#include <stdint.h>

#include "usermode.h"
#include "syscall.h"
#include "sched.h"

#define MSR_EFER    0xC0000080u
#define MSR_STAR    0xC0000081u
#define MSR_LSTAR   0xC0000082u
#define MSR_SFMASK  0xC0000084u

// Al entrar con SYSCALL se limpian IF, DF, TF y AC.
#define SFMASK_VALUE  0x40700ULL

extern void syscall_entry(void);

static inline uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static inline void wrmsr(uint32_t msr, uint64_t value) {
    __asm__ volatile ("wrmsr"
                      :
                      : "c"(msr), "a"((uint32_t)value), "d"((uint32_t)(value >> 32)));
}

bool usermode_init(void) {
    uint32_t eax, ebx, ecx, edx;

    __asm__ volatile ("cpuid"
                      : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                      : "a"(0x80000001u), "c"(0));

    if (!(edx & (1u << 11))) {
        return false;                      // sin SYSCALL/SYSRET
    }

    wrmsr(MSR_EFER, rdmsr(MSR_EFER) | 1ULL);    // SCE, conservando los demas bits

    // STAR[47:32] = 0x08: SYSCALL carga CS = 0x08 y SS = 0x10.
    // STAR[63:48] = 0x20: SYSRET (64 bits) carga SS = 0x20+8 | 3 = 0x2B
    //                     y CS = 0x20+16 | 3 = 0x33.
    wrmsr(MSR_STAR, ((uint64_t)0x0020 << 48) | ((uint64_t)0x0008 << 32));
    wrmsr(MSR_LSTAR, (uint64_t)(uintptr_t)syscall_entry);
    wrmsr(MSR_SFMASK, SFMASK_VALUE);

    return true;
}

// Lo llama syscall_entry (usermode.S) con las interrupciones desactivadas.
int64_t syscall_c_entry(uint64_t number, const uint64_t* args) {
    return syscall_dispatch(number, args);
}

// Lo llama syscall_entry si el retorno a usuario no seria seguro
// (direccion de retorno no canonica): se mata a la tarea.
__attribute__((noreturn)) void syscall_bad_context(void) {
    sched_exit(-1);
}
