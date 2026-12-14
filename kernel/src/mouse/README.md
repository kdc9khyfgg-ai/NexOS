# Mouse

`mouse.rs` decodes USB HID boot-protocol relative mouse packets and exposes a C ABI in `hid.h`. It handles three button bits, signed X/Y deltas, and an optional signed wheel byte. Non-boot HID report descriptors require a report-descriptor parser and are not guessed here.

USB transport is provided by the USB host stack. This island consumes complete reports and does not access controller registers or interrupts.
