# USB subsystem

The USB configuration descriptor parser is implemented in Rust `no_std` and exposes a C ABI through `usb.h`. It validates descriptor boundaries, interface alternate settings, endpoint fields, duplicate alternates, and configured limits. The `xhci` module decodes fixed and extended capability registers, including Supported Protocol port ranges, builds common command TRBs, provides a bounded single-segment producer ring with a Link TRB, builds one ERST entry, and consumes a single-segment Event Ring using the Consumer Cycle State. Event Ring segments follow xHCI's 16–4096 TRB count and 64-byte alignment/size rules. Callers must serialize ring access, reclaim producer TRBs in order, and update ERDP after processing events. It does not reset or run the controller yet.

USB host-controller enumeration and interrupt delivery are separate integration work. `src/hwmem` defines the MMIO/DMA ownership interface, but NexOS still needs a concrete backend connected to its page tables and physical allocator before an xHCI controller can be safely started. The USB mouse class driver belongs to `src/mouse` and consumes reports delivered by the host stack.

## Build dependency

Install the Rust bare-metal target once with `rustup target add x86_64-unknown-none`. The top-level `GNUmakefile` builds this island as a Rust static library.

## Host test

On MSYS2 UCRT64, build the crate for the host ABI and link the C API tests with Clang:

```sh
rustc --crate-type staticlib --target x86_64-pc-windows-gnu --edition=2021 -C panic=abort src/usb/usb.rs -o tests/usb_test.a
for test in test_usb test_xhci test_xhci_commands test_xhci_ring test_xhci_event_ring test_xhci_erst; do
    clang -std=c11 -Wall -Wextra -Werror -I src tests/$test.c tests/usb_test.a -o tests/$test.exe || exit 1
    ./tests/$test.exe || exit 1
done
```

The producer ring mock is `tests/test_xhci_ring.c`. It tests capacity, cycle-bit
toggle on wrap, Link TRB construction, and ordered reclamation.

The command TRB mock checks No Op, Enable Slot, and Disable Slot encodings,
rejects invalid slot IDs, and verifies Command Completion Event decoding.

The Event Ring consumer mock is `tests/test_xhci_event_ring.c`. It tests empty
slots, event copying, ERDP acknowledgement addresses (the address of the event
just processed, as specified by xHCI), and CCS toggling after wrap.

`tests/test_xhci_erst.c` checks the ERST entry layout, zeroed reserved/padding
bytes, alignment, and legal segment sizes.

The Rust parser unit tests can also be run on the Windows host:

```sh
rustc --test --target x86_64-pc-windows-gnu --edition=2021 -C linker=clang -C link-arg=-fuse-ld=lld src/usb/usb.rs -o tests/usb_rust_tests.exe
./tests/usb_rust_tests.exe
```
