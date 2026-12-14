#![no_std]

use core::ptr;

mod e1000;

const ETH_HEADER_LEN: usize = 14;
const ETH_MAX_VLAN_TAGS: usize = 2;
const ETHERTYPE_VLAN: u16 = 0x8100;
const ETHERTYPE_PROVIDER_VLAN: u16 = 0x88a8;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct NetEthernetFrameInfo {
    pub destination: [u8; 6],
    pub source: [u8; 6],
    pub ether_type: u16,
    pub payload_offset: usize,
    pub payload_length: usize,
    pub vlan_count: u8,
    pub vlan_tci: [u16; ETH_MAX_VLAN_TAGS],
}

fn be16(frame: &[u8], offset: usize) -> Option<u16> {
    let hi = *frame.get(offset)?;
    let lo = *frame.get(offset.checked_add(1)?)?;
    Some(u16::from_be_bytes([hi, lo]))
}

fn parse(frame: &[u8]) -> Option<NetEthernetFrameInfo> {
    if frame.len() < ETH_HEADER_LEN {
        return None;
    }
    let mut result = NetEthernetFrameInfo {
        destination: [0; 6],
        source: [0; 6],
        ether_type: be16(frame, 12)?,
        payload_offset: ETH_HEADER_LEN,
        payload_length: 0,
        vlan_count: 0,
        vlan_tci: [0; ETH_MAX_VLAN_TAGS],
    };
    result.destination.copy_from_slice(frame.get(0..6)?);
    result.source.copy_from_slice(frame.get(6..12)?);

    while result.ether_type == ETHERTYPE_VLAN ||
          result.ether_type == ETHERTYPE_PROVIDER_VLAN {
        if result.vlan_count as usize == ETH_MAX_VLAN_TAGS {
            return None;
        }
        let end = result.payload_offset.checked_add(4)?;
        if end > frame.len() {
            return None;
        }
        let i = result.vlan_count as usize;
        result.vlan_tci[i] = be16(frame, result.payload_offset)?;
        result.ether_type = be16(frame, result.payload_offset.checked_add(2)?)?;
        result.vlan_count += 1;
        result.payload_offset = end;
    }
    result.payload_length = frame.len().checked_sub(result.payload_offset)?;
    Some(result)
}

/// Parse an Ethernet II frame; output is written only on success.
#[no_mangle]
pub unsafe extern "C" fn net_ethernet_parse(
    frame: *const u8,
    length: usize,
    out: *mut NetEthernetFrameInfo,
) -> bool {
    if frame.is_null() || out.is_null() || length < ETH_HEADER_LEN || length > isize::MAX as usize {
        return false;
    }
    // SAFETY: The C ABI contract requires a readable frame buffer of `length` bytes.
    let bytes = unsafe { core::slice::from_raw_parts(frame, length) };
    match parse(bytes) {
        Some(info) => {
            // SAFETY: Null was checked; caller provides writable output storage.
            unsafe { ptr::write(out, info) };
            true
        }
        None => false,
    }
}

#[cfg(not(test))]
#[panic_handler]
fn net_panic_handler(_: &core::panic::PanicInfo) -> ! {
    loop { core::hint::spin_loop(); }
}


