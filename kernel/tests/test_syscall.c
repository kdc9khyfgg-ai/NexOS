// Pruebas de la tabla de syscalls (C puro, se corren en el PC).
#include <stdio.h>
#include "syscall.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        printf("FALLO linea %d: %s\n", __LINE__, #cond); \
    } \
} while (0)

static uint64_t seen[6];
static int calls = 0;

static int64_t h_sum(const uint64_t a[6]) {
    for (int i = 0; i < 6; i++) seen[i] = a[i];
    calls++;
    return (int64_t)(a[0] + a[1] + a[2] + a[3] + a[4] + a[5]);
}

static int64_t h_error(const uint64_t a[6]) {
    (void)a;
    return -1234;
}

static int64_t h_other(const uint64_t a[6]) {
    (void)a;
    return 7;
}

int main(void) {
    const uint64_t zeros[6] = { 0, 0, 0, 0, 0, 0 };
    const uint64_t args[6] = { 1, 2, 3, 4, 5, 6 };

    syscall_table_init();

    // Todo vacio: ninguna syscall existe.
    CHECK(syscall_dispatch(0, zeros) == SYSCALL_ENOSYS);
    CHECK(syscall_dispatch(SYSCALL_MAX - 1, zeros) == SYSCALL_ENOSYS);

    // Registro y despacho con argumentos.
    CHECK(syscall_register(SYSCALL_FIRST_FREE, h_sum));
    CHECK(syscall_dispatch(SYSCALL_FIRST_FREE, args) == 21);
    CHECK(calls == 1);
    for (int i = 0; i < 6; i++) CHECK(seen[i] == (uint64_t)(i + 1));

    // Un error negativo llega intacto.
    CHECK(syscall_register(SYSCALL_FIRST_FREE + 1, h_error));
    CHECK(syscall_dispatch(SYSCALL_FIRST_FREE + 1, zeros) == -1234);

    // No se puede pisar una syscall existente.
    CHECK(!syscall_register(SYSCALL_FIRST_FREE, h_other));
    CHECK(syscall_dispatch(SYSCALL_FIRST_FREE, args) == 21);

    // Validaciones.
    CHECK(!syscall_register(SYSCALL_MAX, h_other));          // fuera de rango
    CHECK(!syscall_register(SYSCALL_MAX + 1000, h_other));
    CHECK(!syscall_register(~0ULL, h_other));
    CHECK(!syscall_register(SYSCALL_FIRST_FREE + 2, (syscall_fn)0));
    CHECK(syscall_dispatch(SYSCALL_MAX, args) == SYSCALL_ENOSYS);
    CHECK(syscall_dispatch(~0ULL, args) == SYSCALL_ENOSYS);   // indice enorme
    CHECK(syscall_dispatch(SYSCALL_FIRST_FREE, (const uint64_t*)0) == SYSCALL_EINVAL);

    // Baja y re-registro.
    CHECK(syscall_unregister(SYSCALL_FIRST_FREE));
    CHECK(!syscall_unregister(SYSCALL_FIRST_FREE));          // ya no estaba
    CHECK(!syscall_unregister(SYSCALL_MAX));
    CHECK(syscall_dispatch(SYSCALL_FIRST_FREE, args) == SYSCALL_ENOSYS);
    CHECK(syscall_register(SYSCALL_FIRST_FREE, h_other));
    CHECK(syscall_dispatch(SYSCALL_FIRST_FREE, args) == 7);

    // table_init vacia todo.
    syscall_table_init();
    CHECK(syscall_dispatch(SYSCALL_FIRST_FREE, args) == SYSCALL_ENOSYS);
    CHECK(syscall_dispatch(SYSCALL_FIRST_FREE + 1, args) == SYSCALL_ENOSYS);

    // Se pueden llenar todos los casilleros.
    for (uint64_t n = 0; n < SYSCALL_MAX; n++) {
        CHECK(syscall_register(n, h_other));
    }
    CHECK(syscall_dispatch(SYSCALL_MAX - 1, args) == 7);

    printf("%d comprobaciones, %d fallos\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
