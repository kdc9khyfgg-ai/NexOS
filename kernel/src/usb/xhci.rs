//! Bounds-checked xHCI capability-register decoder.
//!
//! This is the discovery layer only. It does not reset or start a controller;
//! those operations require the kernel's uncached-MMIO and DMA services.

use core::{
    ffi::c_void,
    mem, ptr,
    sync::atomic::{compiler_fence, Ordering},
};

const TRB_BYTES: usize = 16;
const DMA_RING_ALIGNMENT: usize = 64;
const EVENT_RING_MIN_TRBS: usize = 16;
const EVENT_RING_MAX_TRBS: usize = 4096;
const TRB_LINK_TYPE: u32 = 6;
const TRB_NOOP_COMMAND_TYPE: u32 = 23;
const TRB_ENABLE_SLOT_COMMAND_TYPE: u32 = 9;
const TRB_DISABLE_SLOT_COMMAND_TYPE: u32 = 10;
const TRB_COMMAND_COMPLETION_EVENT_TYPE: u32 = 33;
const TRB_CYCLE_BIT: u32 = 1;
const TRB_TOGGLE_CYCLE_BIT: u32 = 1 << 1;
const RING_MAGIC: u64 = 0x5848_4349_5249_4E47;
const EVENT_RING_MAGIC: u64 = 0x5848_4349_4556_5247;

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct UsbXhciCapabilities {
    pub version: u16,
    pub capability_length: u8,
    pub context_size: u8,
    pub max_device_slots: u8,
    pub max_interrupters: u16,
    pub max_ports: u8,
    pub address_64bit: u8,
    pub operational_offset: u32,
    pub doorbell_offset: u32,
    pub runtime_offset: u32,
    pub extended_capabilities_offset: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct UsbXhciExtendedCapability {
    pub capability_id: u8,
    pub reserved: [u8; 3],
    pub offset: u32,
    pub next_offset: u32,
    pub header: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct UsbXhciSupportedProtocol {
    pub major_revision: u8,
    pub minor_revision: u8,
    pub name_string: u32,
    pub compatible_port_offset: u8,
    pub compatible_port_count: u8,
    pub protocol_defined: u16,
    pub slot_type: u8,
    pub psi_count: u8,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct UsbXhciTrb {
    pub parameter: u64,
    pub status: u32,
    pub control: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct UsbXhciErstEntry {
    pub segment_base: u64,
    pub segment_size: u16,
    pub reserved0: u16,
    pub reserved1: u32,
}

#[repr(C)]
struct UsbXhciRing {
    magic: u64,
    trbs: *mut UsbXhciTrb,
    physical_base: u64,
    trb_count: usize,
    enqueue_index: usize,
    dequeue_index: usize,
    used: usize,
    producer_cycle: u8,
}

#[repr(C)]
struct UsbXhciEventRing {
    magic: u64,
    trbs: *mut UsbXhciTrb,
    physical_base: u64,
    trb_count: usize,
    dequeue_index: usize,
    consumer_cycle: u8,
}

unsafe fn event_ring_mut<'a>(ring: *mut c_void) -> Option<&'a mut UsbXhciEventRing> {
    if ring.is_null() || (ring as usize) & (mem::align_of::<UsbXhciEventRing>() - 1) != 0 {
        return None;
    }
    // SAFETY: caller provides initialized state and serializes access.
    let state = unsafe { &mut *ring.cast::<UsbXhciEventRing>() };
    if state.magic == EVENT_RING_MAGIC {
        Some(state)
    } else {
        None
    }
}

unsafe fn ring_mut<'a>(ring: *mut c_void) -> Option<&'a mut UsbXhciRing> {
    if ring.is_null() || (ring as usize) & (mem::align_of::<UsbXhciRing>() - 1) != 0 {
        return None;
    }
    // SAFETY: caller provides state initialized by usb_xhci_ring_init and
    // serializes access; the magic check rejects other storage.
    let state = unsafe { &mut *ring.cast::<UsbXhciRing>() };
    if state.magic == RING_MAGIC {
        Some(state)
    } else {
        None
    }
}

unsafe fn ring_write_trb(dst: *mut UsbXhciTrb, trb: UsbXhciTrb, cycle: u8) {
    let words = dst.cast::<u32>();
    // x86_64 is little-endian. Publish the cycle/ownership bit last so the
    // controller cannot observe a TRB before its parameter and status fields.
    unsafe {
        ptr::write_volatile(words, trb.parameter as u32);
        ptr::write_volatile(words.add(1), (trb.parameter >> 32) as u32);
        ptr::write_volatile(words.add(2), trb.status);
        compiler_fence(Ordering::Release);
        ptr::write_volatile(
            words.add(3),
            (trb.control & !TRB_CYCLE_BIT) | u32::from(cycle),
        );
    }
}

fn make_link_trb(physical_base: u64, cycle: u8) -> UsbXhciTrb {
    UsbXhciTrb {
        parameter: physical_base,
        status: 0,
        control: (TRB_LINK_TYPE << 10) | TRB_TOGGLE_CYCLE_BIT | u32::from(cycle),
    }
}

fn command_trb(trb_type: u32, control_fields: u32) -> UsbXhciTrb {
    UsbXhciTrb {
        parameter: 0,
        status: 0,
        control: (trb_type << 10) | control_fields,
    }
}

/// Build a No Op Command TRB. The ring producer supplies the Cycle bit.
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_build_noop_command(out: *mut UsbXhciTrb) -> bool {
    if out.is_null() {
        return false;
    }
    unsafe { ptr::write(out, command_trb(TRB_NOOP_COMMAND_TYPE, 0)) };
    true
}

/// Build an Enable Slot Command TRB using the protocol slot type (0..=31).
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_build_enable_slot_command(
    slot_type: u8,
    out: *mut UsbXhciTrb,
) -> bool {
    if out.is_null() || slot_type > 31 {
        return false;
    }
    let fields = u32::from(slot_type) << 16;
    unsafe { ptr::write(out, command_trb(TRB_ENABLE_SLOT_COMMAND_TYPE, fields)) };
    true
}

/// Build a Disable Slot Command TRB. Slot ID zero is reserved.
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_build_disable_slot_command(
    slot_id: u8,
    out: *mut UsbXhciTrb,
) -> bool {
    if out.is_null() || slot_id == 0 {
        return false;
    }
    let fields = u32::from(slot_id) << 24;
    unsafe { ptr::write(out, command_trb(TRB_DISABLE_SLOT_COMMAND_TYPE, fields)) };
    true
}

/// Decode a Command Completion Event TRB into the completed command address,
/// completion code, and slot ID. Outputs are written only for a matching event.
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_decode_command_completion(
    event: *const UsbXhciTrb,
    out_command_physical: *mut u64,
    out_completion_code: *mut u8,
    out_slot_id: *mut u8,
) -> bool {
    if event.is_null()
        || out_command_physical.is_null()
        || out_completion_code.is_null()
        || out_slot_id.is_null()
    {
        return false;
    }
    // SAFETY: caller provides one readable TRB.
    let event = unsafe { ptr::read(event) };
    let trb_type = (event.control >> 10) & 0x3f;
    if trb_type != TRB_COMMAND_COMPLETION_EVENT_TYPE || event.parameter & 0xf != 0 {
        return false;
    }
    let command_physical = event.parameter;
    let completion_code = (event.status >> 24) as u8;
    let slot_id = (event.control >> 24) as u8;
    // SAFETY: output pointers are required writable by the C ABI.
    unsafe {
        ptr::write(out_command_physical, command_physical);
        ptr::write(out_completion_code, completion_code);
        ptr::write(out_slot_id, slot_id);
    }
    true
}

#[no_mangle]
pub extern "C" fn usb_xhci_ring_state_size() -> usize {
    mem::size_of::<UsbXhciRing>()
}

#[no_mangle]
pub extern "C" fn usb_xhci_ring_state_alignment() -> usize {
    mem::align_of::<UsbXhciRing>()
}

/// Initialize a single-segment producer ring in caller-owned DMA memory.
/// The segment's final TRB is reserved for the Link TRB; usable capacity is N-1.
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_ring_init(
    state_storage: *mut c_void,
    state_storage_size: usize,
    trb_buffer: *mut c_void,
    trb_buffer_size: usize,
    physical_base: u64,
    trb_count: usize,
    initial_cycle: bool,
) -> bool {
    if state_storage.is_null()
        || trb_buffer.is_null()
        || trb_count < 2
        || state_storage_size < mem::size_of::<UsbXhciRing>()
        || (state_storage as usize) & (mem::align_of::<UsbXhciRing>() - 1) != 0
        || (trb_buffer as usize) & (DMA_RING_ALIGNMENT - 1) != 0
        || physical_base & (DMA_RING_ALIGNMENT as u64 - 1) != 0
        || trb_count > usize::MAX / TRB_BYTES
    {
        return false;
    }
    let bytes = trb_count * TRB_BYTES;
    if trb_buffer_size < bytes || physical_base.checked_add((bytes - 1) as u64).is_none() {
        return false;
    }

    let trbs = trb_buffer.cast::<UsbXhciTrb>();
    for i in 0..trb_count {
        // SAFETY: buffer size and alignment were checked; caller owns writable DMA memory.
        unsafe {
            ptr::write_volatile(trbs.add(i), UsbXhciTrb::default());
        }
    }
    let cycle = u8::from(initial_cycle);
    // The spec requires all Cycle bits to start at zero; the Link TRB is
    // published with the current PCS only when the producer reaches it.
    let link = make_link_trb(physical_base, 0);
    // SAFETY: final entry is reserved for the Link TRB.
    unsafe {
        ring_write_trb(trbs.add(trb_count - 1), link, 0);
    }

    let state = UsbXhciRing {
        magic: RING_MAGIC,
        trbs,
        physical_base,
        trb_count,
        enqueue_index: 0,
        dequeue_index: 0,
        used: 0,
        producer_cycle: cycle,
    };
    // SAFETY: state_storage is correctly aligned and large enough.
    unsafe {
        ptr::write(state_storage.cast::<UsbXhciRing>(), state);
    }
    true
}

/// Enqueue one non-Link TRB. The optional output receives its physical address.
/// Caller must serialize access and reclaim completed TRBs in ring order.
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_ring_enqueue(
    ring: *mut c_void,
    input: *const UsbXhciTrb,
    out_physical: *mut u64,
) -> bool {
    if input.is_null() {
        return false;
    }
    // SAFETY: caller provides initialized state and serializes ring access.
    let Some(state) = (unsafe { ring_mut(ring) }) else {
        return false;
    };
    if state.used >= state.trb_count - 1 {
        return false;
    }
    // SAFETY: input must point to one readable TRB per the C ABI.
    let trb = unsafe { ptr::read(input) };
    let trb_type = (trb.control >> 10) & 0x3f;
    if trb_type == TRB_LINK_TYPE {
        return false;
    }
    let index = state.enqueue_index;
    let cycle = state.producer_cycle;
    let output_address = if out_physical.is_null() {
        None
    } else {
        let Some(offset) = (index as u64).checked_mul(TRB_BYTES as u64) else {
            return false;
        };
        let Some(address) = state.physical_base.checked_add(offset) else {
            return false;
        };
        Some(address)
    };
    // SAFETY: enqueue_index is maintained inside the usable ring segment.
    unsafe {
        ring_write_trb(state.trbs.add(index), trb, cycle);
    }
    if let Some(address) = output_address {
        // SAFETY: optional output must point to writable u64 storage.
        unsafe {
            ptr::write(out_physical, address);
        }
    }
    state.used += 1;
    state.enqueue_index += 1;
    if state.enqueue_index == state.trb_count - 1 {
        let link = make_link_trb(state.physical_base, cycle);
        // SAFETY: final entry is the permanent Link TRB slot.
        unsafe {
            ring_write_trb(state.trbs.add(state.trb_count - 1), link, cycle);
        }
        state.enqueue_index = 0;
        state.producer_cycle ^= 1;
    }
    true
}

/// Reclaim `count` completed TRBs in submission order; does not read hardware.
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_ring_reclaim(ring: *mut c_void, count: usize) -> bool {
    let Some(state) = (unsafe { ring_mut(ring) }) else {
        return false;
    };
    if count > state.used {
        return false;
    }
    for _ in 0..count {
        state.dequeue_index += 1;
        if state.dequeue_index == state.trb_count - 1 {
            state.dequeue_index = 0;
        }
    }
    state.used -= count;
    true
}

#[no_mangle]
pub unsafe extern "C" fn usb_xhci_ring_used(ring: *mut c_void) -> usize {
    match unsafe { ring_mut(ring) } {
        Some(state) => state.used,
        None => 0,
    }
}

#[no_mangle]
pub extern "C" fn usb_xhci_event_ring_state_size() -> usize {
    mem::size_of::<UsbXhciEventRing>()
}

#[no_mangle]
pub extern "C" fn usb_xhci_event_ring_state_alignment() -> usize {
    mem::align_of::<UsbXhciEventRing>()
}

/// Initialize a single-segment event ring. Empty entries have Cycle=0; CCS starts at 1.
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_event_ring_init(
    state_storage: *mut c_void,
    state_storage_size: usize,
    trb_buffer: *mut c_void,
    trb_buffer_size: usize,
    physical_base: u64,
    trb_count: usize,
) -> bool {
    if state_storage.is_null()
        || trb_buffer.is_null()
        || !(EVENT_RING_MIN_TRBS..=EVENT_RING_MAX_TRBS).contains(&trb_count)
        || state_storage_size < mem::size_of::<UsbXhciEventRing>()
        || (state_storage as usize) & (mem::align_of::<UsbXhciEventRing>() - 1) != 0
        || (trb_buffer as usize) & (DMA_RING_ALIGNMENT - 1) != 0
        || physical_base & (DMA_RING_ALIGNMENT as u64 - 1) != 0
        || trb_count > usize::MAX / TRB_BYTES
    {
        return false;
    }
    let bytes = trb_count * TRB_BYTES;
    let Some(rounded_input) = bytes.checked_add(DMA_RING_ALIGNMENT - 1) else {
        return false;
    };
    let allocated_bytes = rounded_input & !(DMA_RING_ALIGNMENT - 1);
    if trb_buffer_size < allocated_bytes
        || physical_base
            .checked_add((allocated_bytes - 1) as u64)
            .is_none()
    {
        return false;
    }
    let trbs = trb_buffer.cast::<UsbXhciTrb>();
    for i in 0..(allocated_bytes / TRB_BYTES) {
        // SAFETY: caller supplied aligned writable storage large enough for all entries.
        unsafe {
            ptr::write_volatile(trbs.add(i), UsbXhciTrb::default());
        }
    }
    let state = UsbXhciEventRing {
        magic: EVENT_RING_MAGIC,
        trbs,
        physical_base,
        trb_count,
        dequeue_index: 0,
        consumer_cycle: 1,
    };
    // SAFETY: state storage size and alignment were checked above.
    unsafe {
        ptr::write(state_storage.cast::<UsbXhciEventRing>(), state);
    }
    true
}

/// Initialize one ERST entry in a 64-byte-rounded, 64-byte-aligned table.
/// The caller programs ERSTSZ=1 and ERSTBA=table_physical after initialization.
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_erst_init_single(
    table_buffer: *mut c_void,
    table_buffer_size: usize,
    table_physical: u64,
    segment_physical: u64,
    segment_trb_count: usize,
) -> bool {
    if table_buffer.is_null()
        || table_buffer_size < 64
        || (table_buffer as usize) & 63 != 0
        || table_physical & 63 != 0
        || table_physical.checked_add(63).is_none()
        || segment_physical & 63 != 0
        || !(EVENT_RING_MIN_TRBS..=EVENT_RING_MAX_TRBS).contains(&segment_trb_count)
    {
        return false;
    }
    let segment_bytes = segment_trb_count * TRB_BYTES;
    let Some(rounded_input) = segment_bytes.checked_add(DMA_RING_ALIGNMENT - 1) else {
        return false;
    };
    let allocated_bytes = rounded_input & !(DMA_RING_ALIGNMENT - 1);
    if segment_physical
        .checked_add((allocated_bytes - 1) as u64)
        .is_none()
    {
        return false;
    }

    let bytes = table_buffer.cast::<u8>();
    for i in 0..64 {
        // SAFETY: caller provides a writable, 64-byte aligned DMA table buffer.
        unsafe {
            ptr::write_volatile(bytes.add(i), 0);
        }
    }
    let entry = UsbXhciErstEntry {
        segment_base: segment_physical,
        segment_size: segment_trb_count as u16,
        reserved0: 0,
        reserved1: 0,
    };
    // SAFETY: the table is aligned and has room for one ERST entry.
    unsafe { ptr::write_volatile(table_buffer.cast::<UsbXhciErstEntry>(), entry) };
    true
}

/// Consume one event if its Cycle bit matches CCS. `out_erdp` receives the
/// physical address of that event, as required for the ERDP acknowledgement.
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_event_ring_pop(
    ring: *mut c_void,
    out_event: *mut UsbXhciTrb,
    out_erdp: *mut u64,
) -> bool {
    if out_event.is_null() || out_erdp.is_null() {
        return false;
    }
    // SAFETY: caller provides initialized state and serializes access.
    let Some(state) = (unsafe { event_ring_mut(ring) }) else {
        return false;
    };
    let slot = unsafe { state.trbs.add(state.dequeue_index) };
    // Ownership is published through Cycle, so read it first and acquire prior
    // to reading the rest of the event fields.
    let control_ptr = unsafe { slot.cast::<u32>().add(3) };
    let control = unsafe { ptr::read_volatile(control_ptr) };
    if (control & TRB_CYCLE_BIT) as u8 != state.consumer_cycle {
        return false;
    }
    compiler_fence(Ordering::Acquire);
    let words = slot.cast::<u32>();
    let parameter_lo = unsafe { ptr::read_volatile(words) };
    let parameter_hi = unsafe { ptr::read_volatile(words.add(1)) };
    let status = unsafe { ptr::read_volatile(words.add(2)) };
    let event = UsbXhciTrb {
        parameter: (u64::from(parameter_hi) << 32) | u64::from(parameter_lo),
        status,
        control,
    };
    let Some(event_offset) = (state.dequeue_index as u64).checked_mul(TRB_BYTES as u64) else {
        return false;
    };
    let Some(event_address) = state.physical_base.checked_add(event_offset) else {
        return false;
    };
    let mut next_index = state.dequeue_index + 1;
    if next_index == state.trb_count {
        next_index = 0;
    }
    // SAFETY: C ABI requires writable storage for one TRB and optional ERDP value.
    unsafe {
        ptr::write(out_event, event);
    }
    unsafe {
        ptr::write(out_erdp, event_address);
    }
    state.dequeue_index = next_index;
    if next_index == 0 {
        state.consumer_cycle ^= 1;
    }
    true
}

fn read_u32(base: *const u8, len: usize, offset: usize) -> Option<u32> {
    let end = offset.checked_add(4)?;
    if (offset & 3) != 0 || end > len {
        return None;
    }
    // SAFETY: the caller promises a valid MMIO aperture of `len` bytes; the
    // range and alignment were checked above, and volatile is required for MMIO.
    Some(unsafe { ptr::read_volatile(base.add(offset).cast::<u32>()) })
}

fn read_extended_capability(
    mmio: *const u8,
    mmio_len: usize,
    offset: usize,
) -> Option<UsbXhciExtendedCapability> {
    let cap0 = read_u32(mmio, mmio_len, 0)?;
    let cap_len = (cap0 & 0xff) as usize;
    if offset < cap_len || offset < 0x20 || (offset & 3) != 0 {
        return None;
    }
    let header = read_u32(mmio, mmio_len, offset)?;
    let next_dwords = usize::from(((header >> 8) & 0xff) as u8);
    let next_offset = if next_dwords == 0 {
        0
    } else {
        let next = offset.checked_add(next_dwords.checked_mul(4)?)?;
        read_u32(mmio, mmio_len, next)?;
        u32::try_from(next).ok()?
    };
    Some(UsbXhciExtendedCapability {
        capability_id: header as u8,
        reserved: [0; 3],
        offset: u32::try_from(offset).ok()?,
        next_offset,
        header,
    })
}

fn parse_supported_protocol(
    mmio: *const u8,
    mmio_len: usize,
    offset: usize,
    max_ports: u8,
) -> Option<UsbXhciSupportedProtocol> {
    let extended = read_extended_capability(mmio, mmio_len, offset)?;
    if extended.capability_id != 2 {
        return None;
    }
    let revision = extended.header;
    let name_string = read_u32(mmio, mmio_len, offset.checked_add(4)?)?;
    let ports = read_u32(mmio, mmio_len, offset.checked_add(8)?)?;
    let slot = read_u32(mmio, mmio_len, offset.checked_add(12)?)?;
    let port_offset = (ports & 0xff) as u8;
    let port_count = ((ports >> 8) & 0xff) as u8;
    let psic = ((ports >> 28) & 0xf) as u8;
    let slot_type = (slot & 0x1f) as u8;
    let port_end = usize::from(port_offset)
        .checked_add(usize::from(port_count))?
        .checked_sub(1)?;
    if port_offset == 0 || port_count == 0 || port_end > usize::from(max_ports) {
        return None;
    }
    let psi_bytes = usize::from(psic).checked_mul(4)?;
    let psi_offset = offset.checked_add(16)?;
    let end = psi_offset.checked_add(psi_bytes)?;
    if end > mmio_len {
        return None;
    }
    if extended.next_offset != 0 && usize::try_from(extended.next_offset).ok()? < end {
        return None;
    }
    for i in 0..usize::from(psic) {
        read_u32(mmio, mmio_len, psi_offset.checked_add(i.checked_mul(4)?)?)?;
    }
    Some(UsbXhciSupportedProtocol {
        major_revision: (revision >> 24) as u8,
        minor_revision: (revision >> 16) as u8,
        name_string,
        compatible_port_offset: port_offset,
        compatible_port_count: port_count,
        protocol_defined: ((ports >> 16) & 0x0fff) as u16,
        slot_type,
        psi_count: psic,
    })
}

/// Decode fixed xHCI capability registers from a mapped MMIO aperture.
///
/// Does not write to hardware. The caller must pass a valid, uncached MMIO
/// mapping and retain it while using the returned offsets. Returns false for
/// truncated, misaligned, or internally inconsistent register layouts.
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_parse_capabilities(
    mmio: *const u8,
    mmio_len: usize,
    out: *mut UsbXhciCapabilities,
) -> bool {
    if mmio.is_null()
        || out.is_null()
        || mmio_len < 0x20
        || mmio_len > isize::MAX as usize
        || (mmio as usize & 3) != 0
    {
        return false;
    }

    let Some(cap0) = read_u32(mmio, mmio_len, 0) else {
        return false;
    };
    let Some(hcs1) = read_u32(mmio, mmio_len, 4) else {
        return false;
    };
    let Some(hcc1) = read_u32(mmio, mmio_len, 0x10) else {
        return false;
    };
    let Some(db_raw) = read_u32(mmio, mmio_len, 0x14) else {
        return false;
    };
    let Some(rt_raw) = read_u32(mmio, mmio_len, 0x18) else {
        return false;
    };

    let cap_len = (cap0 & 0xff) as usize;
    let version = (cap0 >> 16) as u16;
    let max_slots = (hcs1 & 0xff) as u8;
    let max_intrs = ((hcs1 >> 8) & 0x7ff) as u16;
    let max_ports = (hcs1 >> 24) as u8;
    let db_off = (db_raw & !0x3) as usize;
    let rt_off = (rt_raw & !0x1f) as usize;
    let extended_off = (((hcc1 >> 16) & 0xffff) as usize) * 4;
    let Some(op_bytes) = 0x400usize.checked_add(usize::from(max_ports) * 0x10) else {
        return false;
    };
    let Some(op_end) = cap_len.checked_add(op_bytes) else {
        return false;
    };
    let Some(db_bytes) = (usize::from(max_slots) + 1).checked_mul(4) else {
        return false;
    };
    let Some(db_end) = db_off.checked_add(db_bytes) else {
        return false;
    };
    let Some(rt_bytes) = 0x20usize.checked_add(usize::from(max_intrs) * 0x20) else {
        return false;
    };
    let Some(rt_end) = rt_off.checked_add(rt_bytes) else {
        return false;
    };

    if version == 0
        || cap_len < 0x20
        || cap_len > mmio_len
        || max_slots == 0
        || max_intrs == 0
        || max_ports == 0
        || db_off < cap_len
        || rt_off < cap_len
        || (extended_off != 0 && extended_off < cap_len)
        || op_end > mmio_len
        || db_end > mmio_len
        || rt_end > mmio_len
        || (extended_off != 0
            && extended_off
                .checked_add(4)
                .map_or(true, |end| end > mmio_len))
        || (db_off & 3) != 0
        || (rt_off & 0x1f) != 0
    {
        return false;
    }

    let caps = UsbXhciCapabilities {
        version,
        capability_length: cap_len as u8,
        context_size: if (hcc1 & (1 << 2)) != 0 { 64 } else { 32 },
        max_device_slots: max_slots,
        max_interrupters: max_intrs,
        max_ports,
        address_64bit: (hcc1 & 1) as u8,
        operational_offset: cap_len as u32,
        doorbell_offset: db_off as u32,
        runtime_offset: rt_off as u32,
        extended_capabilities_offset: extended_off as u32,
    };

    // SAFETY: out is non-null. The C ABI contract requires writable storage for
    // one UsbXhciCapabilities; write only after all validation succeeds.
    unsafe {
        ptr::write(out, caps);
    }
    true
}

/// Read one xHCI extended-capability header and validate its optional next link.
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_read_extended_capability(
    mmio: *const u8,
    mmio_len: usize,
    offset: u32,
    out: *mut UsbXhciExtendedCapability,
) -> bool {
    if mmio.is_null()
        || out.is_null()
        || mmio_len < 0x20
        || mmio_len > isize::MAX as usize
        || (mmio as usize & 3) != 0
    {
        return false;
    }
    let Some(capability) = read_extended_capability(mmio, mmio_len, offset as usize) else {
        return false;
    };
    // SAFETY: out is non-null and the ABI requires writable storage.
    unsafe { ptr::write(out, capability) };
    true
}

/// Decode one Supported Protocol extended capability (Capability ID 2).
#[no_mangle]
pub unsafe extern "C" fn usb_xhci_parse_supported_protocol(
    mmio: *const u8,
    mmio_len: usize,
    offset: u32,
    max_ports: u8,
    out: *mut UsbXhciSupportedProtocol,
) -> bool {
    if mmio.is_null()
        || out.is_null()
        || max_ports == 0
        || mmio_len < 0x20
        || mmio_len > isize::MAX as usize
        || (mmio as usize & 3) != 0
    {
        return false;
    }
    let Some(protocol) = parse_supported_protocol(mmio, mmio_len, offset as usize, max_ports)
    else {
        return false;
    };
    // SAFETY: out is non-null and the ABI requires writable storage.
    unsafe { ptr::write(out, protocol) };
    true
}
