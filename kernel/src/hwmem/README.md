# MMIO and DMA resource service

`hwmem.rs` is a Rust `no_std` ownership and validation layer with a C ABI. It
does not change page tables or allocate physical pages itself. The kernel must
provide backend callbacks that implement those operations and enforce each
requested memory type and DMA constraint.

The service tracks up to 32 live resources and returns opaque handles. Only a
matching handle can release a tracked mapping or allocation. If releasing an
ordinary handle fails, that handle remains valid and can be retried. If cleanup
fails while rejecting an invalid backend result, the resource is quarantined
and can be retried with `hwmem_retry_cleanup`. Backend callbacks must return
false without retaining resources, must not re-enter this service, and must
honor its lock/unlock serialization callbacks.

For device registers, callers should request `HWMEM_CACHE_UC`. The backend must
confirm that the kernel's PAT/page-table configuration can implement that
policy; this crate does not assume PAT is configured. DMA allocations must be
physically contiguous, coherent for the device, aligned in both virtual and
physical addresses, below the inclusive maximum address, and contained within
the requested physical boundary. `UINT64_MAX` means no address ceiling; a zero
boundary means no boundary restriction.

The backend must also prevent conflicting cache-type aliases. The service can
track its own handles but cannot detect mappings made through other kernel APIs.

The current PMM/VMM do not yet provide the required backend callbacks. The
service can be mock-tested now, but real hardware integration remains pending
until those primitives are implemented and wired up.

Without an IOMMU, the DMA address supplied to the device must equal the returned
physical address and be reachable by that device. The backend must reject a
request if those conditions cannot be guaranteed.

Host mock test from the kernel root in MSYS2 UCRT64:

```sh
rustc --crate-type staticlib --target x86_64-pc-windows-gnu --edition=2021 \
  -C panic=abort src/hwmem/hwmem.rs -o /tmp/nexos-hwmem.a
gcc -std=c11 -Wall -Wextra -Werror -I src tests/test_hwmem.c \
  /tmp/nexos-hwmem.a -o /tmp/nexos-test-hwmem.exe
/tmp/nexos-test-hwmem.exe
```
