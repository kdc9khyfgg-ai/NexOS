#![cfg_attr(not(test), no_std)]

mod xhci;

use core::{ptr, slice};

pub const USB_DESCRIPTOR_CONFIGURATION: u8 = 2;
pub const USB_DESCRIPTOR_INTERFACE: u8 = 4;
pub const USB_DESCRIPTOR_ENDPOINT: u8 = 5;
pub const USB_CONFIG_MAX_INTERFACES: usize = 32;
pub const USB_CONFIG_MAX_ENDPOINTS: usize = 64;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct UsbDescriptorView {
    pub bytes: *const u8,
    pub length: u8,
    pub descriptor_type: u8,
}

#[repr(C)]
pub struct UsbDescriptorIter {
    pub bytes: *const u8,
    pub length: usize,
    pub offset: usize,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct UsbInterfaceInfo {
    pub number: u8,
    pub alternate_setting: u8,
    pub class_code: u8,
    pub subclass: u8,
    pub protocol: u8,
    pub declared_endpoints: u8,
    pub endpoint_count: u8,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct UsbEndpointInfo {
    pub interface_index: u8,
    pub address: u8,
    pub attributes: u8,
    pub max_packet_size: u16,
    pub interval: u8,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct UsbConfigurationInfo {
    pub value: u8,
    pub declared_interfaces: u8,
    pub interface_count: u8,
    pub attributes: u8,
    pub max_power_2ma: u8,
    pub total_length: usize,
    pub interface_alt_count: usize,
    pub endpoint_count: usize,
    pub interfaces: [UsbInterfaceInfo; USB_CONFIG_MAX_INTERFACES],
    pub endpoints: [UsbEndpointInfo; USB_CONFIG_MAX_ENDPOINTS],
}

impl Default for UsbConfigurationInfo {
    fn default() -> Self {
        Self {
            value: 0,
            declared_interfaces: 0,
            interface_count: 0,
            attributes: 0,
            max_power_2ma: 0,
            total_length: 0,
            interface_alt_count: 0,
            endpoint_count: 0,
            interfaces: [UsbInterfaceInfo::default(); USB_CONFIG_MAX_INTERFACES],
            endpoints: [UsbEndpointInfo::default(); USB_CONFIG_MAX_ENDPOINTS],
        }
    }
}

fn read_u8(data: &[u8], offset: usize) -> Option<u8> {
    data.get(offset).copied()
}

fn read_le16(data: &[u8], offset: usize) -> Option<u16> {
    let lo = *data.get(offset)?;
    let hi = *data.get(offset.checked_add(1)?)?;
    Some(u16::from_le_bytes([lo, hi]))
}

impl UsbDescriptorIter {
    fn next(&mut self) -> Option<UsbDescriptorView> {
        if self.bytes.is_null() || self.length > isize::MAX as usize || self.offset >= self.length {
            return None;
        }
        let remaining = self.length.checked_sub(self.offset)?;
        if remaining < 2 {
            return None;
        }
        // SAFETY: The caller provides a readable descriptor buffer of `length` bytes.
        let data = unsafe { slice::from_raw_parts(self.bytes, self.length) };
        let descriptor = data.get(self.offset..)?;
        let n = *descriptor.first()? as usize;
        if n < 2 || n > remaining {
            return None;
        }
        let result = UsbDescriptorView {
            bytes: unsafe { self.bytes.add(self.offset) },
            length: n as u8,
            descriptor_type: *descriptor.get(1)?,
        };
        self.offset = self.offset.checked_add(n)?;
        Some(result)
    }
}

/// Initialize a C-compatible descriptor iterator.
#[no_mangle]
pub unsafe extern "C" fn usb_descriptor_iter_init(
    iter: *mut UsbDescriptorIter,
    bytes: *const u8,
    length: usize,
) {
    if iter.is_null() {
        return;
    }
    // SAFETY: Null was checked; the caller must provide writable iterator storage.
    unsafe {
        ptr::write(
            iter,
            UsbDescriptorIter {
                bytes: if bytes.is_null() { ptr::null() } else { bytes },
                length: if bytes.is_null() { 0 } else { length },
                offset: 0,
            },
        );
    }
}

/// Return the next descriptor, or false at end of input or on malformed data.
#[no_mangle]
pub unsafe extern "C" fn usb_descriptor_next(
    iter: *mut UsbDescriptorIter,
    out: *mut UsbDescriptorView,
) -> bool {
    if iter.is_null() || out.is_null() {
        return false;
    }
    // SAFETY: Null pointers were checked and caller owns both structures.
    let (iter_ref, out_ref) = unsafe { (&mut *iter, &mut *out) };
    match iter_ref.next() {
        Some(view) => {
            *out_ref = view;
            true
        }
        None => false,
    }
}

fn parse_configuration(data: &[u8]) -> Option<UsbConfigurationInfo> {
    if data.len() < 9 || read_u8(data, 0)? < 9 || read_u8(data, 1)? != USB_DESCRIPTOR_CONFIGURATION
    {
        return None;
    }
    let total = read_le16(data, 2)? as usize;
    if total != data.len() || total < read_u8(data, 0)? as usize {
        return None;
    }

    let mut parsed = UsbConfigurationInfo::default();
    parsed.declared_interfaces = read_u8(data, 4)?;
    parsed.value = read_u8(data, 5)?;
    parsed.attributes = read_u8(data, 7)?;
    parsed.max_power_2ma = read_u8(data, 8)?;
    parsed.total_length = total;

    let mut iter = UsbDescriptorIter {
        bytes: data.as_ptr(),
        length: total,
        offset: 0,
    };
    let mut first = true;
    let mut current: Option<usize> = None;
    let mut seen_numbers = [false; 256];

    while iter.offset < iter.length {
        let previous = iter.offset;
        let view = iter.next()?;
        // SAFETY: `iter.next` returns a view within `data` and its length is valid.
        let desc = unsafe { slice::from_raw_parts(view.bytes, view.length as usize) };
        if first {
            first = false;
            if view.descriptor_type != USB_DESCRIPTOR_CONFIGURATION || view.length < 9 {
                return None;
            }
            continue;
        }
        if view.descriptor_type == USB_DESCRIPTOR_INTERFACE {
            if view.length < 9 || parsed.interface_alt_count >= USB_CONFIG_MAX_INTERFACES {
                return None;
            }
            let interface = UsbInterfaceInfo {
                number: read_u8(desc, 2)?,
                alternate_setting: read_u8(desc, 3)?,
                declared_endpoints: read_u8(desc, 4)?,
                class_code: read_u8(desc, 5)?,
                subclass: read_u8(desc, 6)?,
                protocol: read_u8(desc, 7)?,
                endpoint_count: 0,
            };
            for existing in parsed.interfaces.iter().take(parsed.interface_alt_count) {
                if existing.number == interface.number
                    && existing.alternate_setting == interface.alternate_setting
                {
                    return None;
                }
            }
            let number_slot = seen_numbers.get_mut(interface.number as usize)?;
            if !*number_slot {
                *number_slot = true;
                parsed.interface_count = parsed.interface_count.checked_add(1)?;
            }
            let index = parsed.interface_alt_count;
            *parsed.interfaces.get_mut(index)? = interface;
            parsed.interface_alt_count = parsed.interface_alt_count.checked_add(1)?;
            current = Some(index);
        } else if view.descriptor_type == USB_DESCRIPTOR_ENDPOINT {
            if view.length < 7 || parsed.endpoint_count >= USB_CONFIG_MAX_ENDPOINTS {
                return None;
            }
            let index = current?;
            let address = read_u8(desc, 2)?;
            if address & 0x70 != 0 || address & 0x0f == 0 {
                return None;
            }
            let attributes = read_u8(desc, 3)?;
            let transfer_type = attributes & 0x03;
            if attributes & 0xc0 != 0
                || transfer_type == 0
                || (transfer_type == 2 && attributes & 0x3c != 0)
                || (transfer_type == 3
                    && (((attributes >> 4) & 0x03 == 0x03) || ((attributes >> 2) & 0x03 == 0x03)))
            {
                return None;
            }
            let max_packet_size = read_le16(desc, 4)?;
            if max_packet_size & 0xe000 != 0
                || max_packet_size & 0x07ff == 0
                || (max_packet_size >> 11) & 0x03 == 0x03
            {
                return None;
            }
            if parsed
                .endpoints
                .iter()
                .take(parsed.endpoint_count)
                .any(|endpoint| {
                    usize::from(endpoint.interface_index) == index && endpoint.address == address
                })
            {
                return None;
            }
            let interface = parsed.interfaces.get_mut(index)?;
            interface.endpoint_count = interface.endpoint_count.checked_add(1)?;
            let endpoint = UsbEndpointInfo {
                interface_index: u8::try_from(index).ok()?,
                address,
                attributes,
                max_packet_size,
                interval: read_u8(desc, 6)?,
            };
            *parsed.endpoints.get_mut(parsed.endpoint_count)? = endpoint;
            parsed.endpoint_count = parsed.endpoint_count.checked_add(1)?;
        }
        if iter.offset <= previous {
            return None;
        }
    }
    if first || parsed.interface_count != parsed.declared_interfaces {
        return None;
    }
    for interface in parsed.interfaces.iter().take(parsed.interface_alt_count) {
        if interface.endpoint_count != interface.declared_endpoints {
            return None;
        }
    }
    Some(parsed)
}

/// Parse a complete configuration descriptor block into caller-owned storage.
#[no_mangle]
pub unsafe extern "C" fn usb_parse_configuration(
    bytes: *const u8,
    length: usize,
    out: *mut UsbConfigurationInfo,
) -> bool {
    if bytes.is_null() || out.is_null() || length > isize::MAX as usize {
        return false;
    }
    // SAFETY: The C API contract requires `bytes` to reference `length` readable bytes.
    let data = unsafe { slice::from_raw_parts(bytes, length) };
    match parse_configuration(data) {
        Some(parsed) => {
            // SAFETY: The C API contract requires `out` to point to writable storage.
            unsafe { ptr::write(out, parsed) };
            true
        }
        None => false,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const VALID_CONFIG: &[u8] = &[
        9, 2, 50, 0, 2, 1, 0, 0x80, 50, 9, 4, 0, 0, 1, 3, 1, 2, 0, 7, 5, 0x81, 3, 8, 0, 10, 9, 4,
        0, 1, 0, 3, 1, 2, 0, 9, 4, 1, 0, 1, 8, 6, 0x50, 0, 7, 5, 0x02, 2, 64, 0, 0,
    ];
    const DUPLICATE_ENDPOINT_CONFIG: &[u8] = &[
        9, 2, 32, 0, 1, 1, 0, 0x80, 50, 9, 4, 0, 0, 2, 3, 1, 2, 0, 7, 5, 0x81, 3, 8, 0, 10, 7, 5,
        0x81, 3, 8, 0, 10,
    ];

    #[test]
    fn parses_valid_configuration_with_alternate_settings() {
        let parsed = parse_configuration(VALID_CONFIG).expect("valid config");
        assert_eq!(parsed.interface_count, 2);
        assert_eq!(parsed.interface_alt_count, 3);
        assert_eq!(parsed.endpoint_count, 2);
    }

    #[test]
    fn rejects_duplicate_endpoint_address_in_one_alternate() {
        assert!(parse_configuration(DUPLICATE_ENDPOINT_CONFIG).is_none());
    }

    #[test]
    fn rejects_reserved_endpoint_attribute_bits() {
        let mut config = VALID_CONFIG.to_vec();
        config[21] = 0x83;
        assert!(parse_configuration(&config).is_none());
    }

    #[test]
    fn rejects_length_larger_than_rust_slice_limit_before_reading() {
        let mut out = UsbConfigurationInfo::default();
        let oversized = isize::MAX as usize + 1;
        // SAFETY: the function must reject this length before dereferencing bytes.
        assert!(!unsafe { usb_parse_configuration(VALID_CONFIG.as_ptr(), oversized, &mut out) });
    }
}

#[cfg(not(test))]
#[panic_handler]
fn usb_panic_handler(_: &core::panic::PanicInfo) -> ! {
    loop {
        core::hint::spin_loop();
    }
}
