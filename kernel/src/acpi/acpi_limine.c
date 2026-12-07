#include <limine.h>
#include "acpi.h"

__attribute__((used, section(".limine_requests")))
static volatile struct limine_rsdp_request acpi_rsdp_request = {
    .id = LIMINE_RSDP_REQUEST_ID,
    .revision = 0,
    .response = NULL
};

static struct acpi_context limine_context;
static bool limine_context_initialized;

bool acpi_init_from_limine(uint64_t hhdm_offset) {
    limine_context_initialized = false;
    limine_context.root_table = NULL;

    if (acpi_rsdp_request.response == NULL ||
        acpi_rsdp_request.response->address == NULL) {
        return false;
    }

    uintptr_t address = (uintptr_t)acpi_rsdp_request.response->address;
    /* Limine base revision 3 returns physical RSDP; >=4 returns HHDM. */
    if ((uint64_t)address < hhdm_offset) {
        if ((uint64_t)address > UINT64_MAX - hhdm_offset ||
            hhdm_offset > UINTPTR_MAX - address) {
            return false;
        }
        address += (uintptr_t)hhdm_offset;
    }

    const struct acpi_rsdp_v1 *rsdp =
        (const struct acpi_rsdp_v1 *)address;
    size_t available = sizeof(*rsdp);
    if (rsdp->revision >= 2) {
        const struct acpi_rsdp_v2 *rsdp2 =
            (const struct acpi_rsdp_v2 *)address;
        if (rsdp2->length < sizeof(*rsdp2) ||
            rsdp2->length > ACPI_MAX_RSDP_LENGTH) {
            return false;
        }
        available = rsdp2->length;
    }

    limine_context_initialized = acpi_init(
        &limine_context, rsdp, available, hhdm_offset);
    return limine_context_initialized;
}

const struct acpi_context *acpi_limine_context(void) {
    return limine_context_initialized ? &limine_context : NULL;
}

const struct acpi_sdt_header *acpi_find_limine_table(
    const char signature[4]) {
    const struct acpi_context *context = acpi_limine_context();
    return context == NULL ? NULL : acpi_find_table(context, signature);
}
