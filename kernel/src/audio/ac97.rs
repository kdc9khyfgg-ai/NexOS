#![no_std]

use core::ptr;

mod driver;

pub const AC97_BDL_ENTRIES: usize = 32;
pub const AC97_BD_IOC: u32 = 1 << 31;
pub const AC97_BD_BUP: u32 = 1 << 30;
const AC97_BD_LENGTH_MASK: u32 = 0xffff;

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct AudioAc97Buffer {
    pub physical_address: u32,
    pub sample_count: u16,
    pub reserved: u16,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct AudioAc97BdlEntry {
    pub buffer_address: u32,
    pub control_length: u32,
}

fn build(
    buffers: &[AudioAc97Buffer],
    out: &mut [AudioAc97BdlEntry],
    interrupt_each: bool,
    silence_after_last: bool,
) -> Option<()> {
    if buffers.len() < 2 || buffers.len() > AC97_BDL_ENTRIES || out.len() < buffers.len() {
        return None;
    }
    for buffer in buffers.iter() {
        let samples = buffer.sample_count as u32;
        if buffer.reserved != 0 || buffer.physical_address & 1 != 0 ||
           samples == 0 || samples & 1 != 0 {
            return None;
        }
        let byte_length = (samples as u64).checked_mul(2)?;
        let end = (buffer.physical_address as u64).checked_add(byte_length)?;
        if end > (u32::MAX as u64) + 1 {
            return None;
        }
    }
    for (index, buffer) in buffers.iter().enumerate() {
        let mut control = (buffer.sample_count as u32) & AC97_BD_LENGTH_MASK;
        if interrupt_each { control |= AC97_BD_IOC; }
        if silence_after_last && index + 1 == buffers.len() {
            control |= AC97_BD_BUP;
        }
        *out.get_mut(index)? = AudioAc97BdlEntry {
            buffer_address: buffer.physical_address,
            control_length: control,
        };
    }
    Some(())
}

/// Fill a caller-owned BDL with stereo S16 buffers in physical memory.
#[no_mangle]
pub unsafe extern "C" fn audio_ac97_bdl_build(
    buffers: *const AudioAc97Buffer,
    count: usize,
    out: *mut AudioAc97BdlEntry,
    capacity: usize,
    interrupt_each: bool,
    silence_after_last: bool,
) -> bool {
    if buffers.is_null() || out.is_null() || count > capacity ||
       count > AC97_BDL_ENTRIES || count > isize::MAX as usize {
        return false;
    }
    // SAFETY: The C ABI requires `count` readable inputs and `capacity`
    // writable output entries; count/capacity are validated against the BDL maximum.
    let input = unsafe { core::slice::from_raw_parts(buffers, count) };
    let output = unsafe { core::slice::from_raw_parts_mut(out, count) };
    build(input, output, interrupt_each, silence_after_last).is_some()
}

/// Validate the 32-bit BDBAR physical base and its required 8-byte alignment.
#[no_mangle]
pub extern "C" fn audio_ac97_bdl_address_valid(physical_address: u64) -> bool {
    physical_address <= u32::MAX as u64 && physical_address & 7 == 0
}

/// Compute the next slot after the current AC'97 last-valid index.
#[no_mangle]
pub unsafe extern "C" fn audio_ac97_next_lvi(
    current_lvi: u8,
    next_lvi: *mut u8,
) -> bool {
    if current_lvi >= AC97_BDL_ENTRIES as u8 || next_lvi.is_null() {
        return false;
    }
    // SAFETY: Null was checked and the caller provides one writable byte.
    unsafe { ptr::write(next_lvi, (current_lvi + 1) & 0x1f) };
    true
}

#[cfg(not(test))]
#[panic_handler]
fn audio_panic_handler(_: &core::panic::PanicInfo) -> ! {
    loop { core::hint::spin_loop(); }
}


