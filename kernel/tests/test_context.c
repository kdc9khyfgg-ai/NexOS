// Pruebas de la Fase 2 que se pueden hacer en el PC:
// verifican que context_prepare arma la pila exactamente como espera
// context_switch. El cambio real de contexto se prueba dentro del kernel.
#include <stdio.h>
#include "context.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        printf("FALLO linea %d: %s\n", __LINE__, #cond); \
    } \
} while (0)

static void dummy_entry(void* arg) { (void)arg; }
static void dummy_exit(void) { }

static uint8_t stack_a[4096] __attribute__((aligned(16)));
static uint8_t stack_b[4100] __attribute__((aligned(16)));

static void test_layout(void) {
    int marker = 0;
    uint64_t rsp = context_prepare(stack_a, sizeof(stack_a),
                                   dummy_entry, &marker, dummy_exit);
    CHECK(rsp != 0);

    uint64_t* sp = (uint64_t*)(uintptr_t)rsp;
    uintptr_t top = (uintptr_t)stack_a + sizeof(stack_a);

    CHECK(rsp == top - 64);                       // 8 casillas de 8 bytes
    CHECK(rsp % 16 == 0);
    CHECK((uintptr_t)stack_a <= rsp);

    CHECK(sp[0] == 0);                                          // r15
    CHECK(sp[1] == (uint64_t)(uintptr_t)dummy_exit);            // r14
    CHECK(sp[2] == (uint64_t)(uintptr_t)dummy_entry);           // r13
    CHECK(sp[3] == (uint64_t)(uintptr_t)&marker);               // r12
    CHECK(sp[4] == 0);                                          // rbx
    CHECK(sp[5] == 0);                                          // rbp
    CHECK(sp[6] == (uint64_t)(uintptr_t)context_trampoline);    // ret
    CHECK(sp[7] == 0);                                          // retorno falso

    // Despues del ret, RSP queda sobre sp[7]: debe verse como la entrada
    // de una funcion normal (RSP % 16 == 8).
    CHECK(((uintptr_t)&sp[7]) % 16 == 8);
}

static void test_unaligned_end(void) {
    // Un final de pila no alineado se recorta hacia abajo, nunca hacia arriba.
    uint64_t rsp = context_prepare(stack_b + 3, 4097,
                                   dummy_entry, NULL, dummy_exit);
    CHECK(rsp != 0);
    CHECK(rsp % 16 == 0);
    CHECK(rsp >= (uintptr_t)(stack_b + 3));
    CHECK(rsp + 64 <= (uintptr_t)(stack_b + 3) + 4097);
}

static void test_errors(void) {
    CHECK(context_prepare(NULL, 4096, dummy_entry, NULL, dummy_exit) == 0);
    CHECK(context_prepare(stack_a, 4096, NULL, NULL, dummy_exit) == 0);
    CHECK(context_prepare(stack_a, 4096, dummy_entry, NULL, NULL) == 0);
    CHECK(context_prepare(stack_a, CONTEXT_MIN_STACK - 1,
                          dummy_entry, NULL, dummy_exit) == 0);
    CHECK(context_prepare(stack_a, CONTEXT_MIN_STACK,
                          dummy_entry, NULL, dummy_exit) != 0);
}

int main(void) {
    test_layout();
    test_unaligned_end();
    test_errors();

    printf("%d comprobaciones, %d fallos\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
