#![no_std]

use core::ptr;

#[repr(C)]
#[derive(Clone, Copy, Default, Debug, Eq, PartialEq)]
pub struct MouseHidReport {
    pub buttons: u8,
    pub x: i8,
    pub y: i8,
    pub wheel: i8,
}

fn signed_byte(value: u8) -> i8 {
    (value as i16 - if value < 0x80 { 0 } else { 0x100 }) as i8
}

/// Decode the 3-byte boot packet or its 4-byte wheel extension.
#[no_mangle]
pub unsafe extern "C" fn mouse_hid_boot_decode(
    packet: *const u8,
    length: usize,
    out: *mut MouseHidReport,
) -> bool {
    if packet.is_null() || out.is_null() || (length != 3 && length != 4) {
        return false;
    }
    // SAFETY: The C API contract requires `packet` and `out` to be valid for the supplied lengths.
    let bytes = unsafe { core::slice::from_raw_parts(packet, length) };
    let decoded = MouseHidReport {
        buttons: bytes[0] & 0x07,
        x: signed_byte(bytes[1]),
        y: signed_byte(bytes[2]),
        wheel: if length == 4 { signed_byte(bytes[3]) } else { 0 },
    };
    // SAFETY: Null was checked; caller provides writable output storage.
    unsafe { ptr::write(out, decoded) };
    true
}



#[cfg(not(test))]
#[panic_handler]
fn mouse_panic_handler(_: &core::panic::PanicInfo) -> ! {
    loop { core::hint::spin_loop(); }
}


