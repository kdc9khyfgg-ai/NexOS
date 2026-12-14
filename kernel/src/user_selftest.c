#include <stdint.h>
#include <stddef.h>

#include "user_selftest.h"
#include "usermode.h"
#include "syscall.h"
#include "sched.h"
#include "uvm.h"
#include "pmm.h"

static unsigned failed_step = 0;

#define FAIL(n) do { failed_step = (n); return false; } while (0)

unsigned user_selftest_failed_step(void) {
    return failed_step;
}

#define USER_CODE_ADDR   0x400000ULL
#define USER_STACK_PAGE  0x70000000ULL
#define SYS_TEST_REPORT  16

// Programa de usuario (codigo maquina x86-64):
//     mov  $3, %eax          ; SYS_GETTID
//     syscall
//     mov  %rax, %rdi        ; el id de la tarea
//     mov  $16, %eax         ; SYS_TEST_REPORT
//     syscall
//     xor  %edi, %edi        ; codigo 0
//     xor  %eax, %eax        ; SYS_EXIT
//     syscall
//   1: jmp 1b
static const uint8_t user_program[] = {
    0xb8, 0x03, 0x00, 0x00, 0x00,
    0x0f, 0x05,
    0x48, 0x89, 0xc7,
    0xb8, 0x10, 0x00, 0x00, 0x00,
    0x0f, 0x05,
    0x31, 0xff,
    0x31, 0xc0,
    0x0f, 0x05,
    0xeb, 0xfe
};

struct user_args {
    uint64_t cr3;
    uint64_t rip;
    uint64_t rsp;
};

static struct user_args args;

static volatile uint64_t report_count = 0;
static volatile uint64_t report_value = 0;

// Syscall de prueba: el programa de usuario avisa de lo que hizo.
static int64_t sys_test_report(const uint64_t a[6]) {
    report_count++;
    report_value = a[0];
    return 0;
}

static inline uint64_t read_cr3(void) {
    uint64_t value;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(value));
    return value;
}

// Hilo de kernel que se convierte en proceso de usuario.
static void user_entry(void* p) {
    struct user_args* a = (struct user_args*)p;

    __asm__ volatile ("cli");

    sched_current()->cr3 = a->cr3;
    uvm_switch(a->cr3);

    usermode_enter(a->rip, a->rsp);
}

bool user_selftest_run(void) {
    failed_step = 0;
    report_count = 0;
    report_value = 0;

    if (!usermode_init()) {
        FAIL(1);
    }

    syscall_init();

    if (!syscall_register(SYS_TEST_REPORT, sys_test_report)) {
        FAIL(2);
    }

    sched_init();

    if (!uvm_kernel_init()) {
        FAIL(3);
    }

    uint64_t free_before = pmm_get_free_memory();

    uint64_t cr3 = uvm_create();

    if (cr3 == 0) {
        FAIL(4);
    }

    // Codigo: escribible solo para cargarlo (es una prueba), ejecutable.
    if (!uvm_map_new(cr3, USER_CODE_ADDR, UVM_PROT_WRITE | UVM_PROT_EXEC) ||
        !uvm_map_new(cr3, USER_STACK_PAGE, UVM_PROT_WRITE)) {
        FAIL(5);
    }

    if (!uvm_copy_to_user(cr3, USER_CODE_ADDR, user_program, sizeof(user_program))) {
        FAIL(6);
    }

    args.cr3 = cr3;
    args.rip = USER_CODE_ADDR;
    args.rsp = USER_STACK_PAGE + UVM_PAGE_SIZE;

    struct task* t = sched_create("usuario", user_entry, &args);

    if (t == NULL) {
        FAIL(7);
    }

    task_id_t id = t->id;

    // El proceso corre completo, hace sus syscalls y termina con SYS_EXIT.
    sched_yield();

    if (report_count != 1) {
        FAIL(8);
    }

    if (report_value != id) {
        FAIL(9);
    }

    // Se libera el proceso: el kernel vuelve a quedar solo.
    sched_yield();

    if (task_count() != 1 || sched_zombie_count() != 0) {
        FAIL(10);
    }

    if ((read_cr3() & 0x000FFFFFFFFFF000ULL) != uvm_kernel_cr3()) {
        FAIL(11);
    }

    // Sin fugas: el espacio de direcciones y sus paginas volvieron al PMM.
    if (pmm_get_free_memory() != free_before) {
        FAIL(12);
    }

    return true;
}
