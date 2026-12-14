use core::{ffi::c_void, mem, ptr, sync::atomic::{compiler_fence, Ordering}};

const VENDOR_INTEL: u16 = 0x8086;
const DEVICE_82540EM: u16 = 0x100e;
const RING_COUNT: usize = 8;
const MAX_FRAME: usize = 1518;
const RX_BUFFER_SIZE: usize = 2048;
const STATE_MAGIC: u64 = 0x4e45_584f_5345_3130;

const REG_CTRL: u32 = 0x0000;
const REG_STATUS: u32 = 0x0008;
const REG_TCTL: u32 = 0x0400;
const REG_TIPG: u32 = 0x0410;
const REG_RCTL: u32 = 0x0100;
const REG_TDBAL: u32 = 0x3800;
const REG_TDBAH: u32 = 0x3804;
const REG_TDLEN: u32 = 0x3808;
const REG_TDH: u32 = 0x3810;
const REG_TDT: u32 = 0x3818;
const REG_RDBAL: u32 = 0x2800;
const REG_RDBAH: u32 = 0x2804;
const REG_RDLEN: u32 = 0x2808;
const REG_RDH: u32 = 0x2810;
const REG_RDT: u32 = 0x2818;
const REG_IMC: u32 = 0x00d8;
const REG_RAL0: u32 = 0x5400;
const REG_RAH0: u32 = 0x5404;

const CTRL_RST: u32 = 1 << 26;
const STATUS_LINK_UP: u32 = 1 << 1;
const RCTL_EN: u32 = 1 << 1;
const RCTL_BAM: u32 = 1 << 15;
const RCTL_SECRC: u32 = 1 << 26;
const TCTL_EN: u32 = 1 << 1;
const TCTL_PSP: u32 = 1 << 3;
const TCTL_CT: u32 = 0x10 << 4;
const TCTL_COLD: u32 = 0x40 << 12;
const TX_CMD_EOP_IFCS_RS: u8 = 0x0b;
const TX_STATUS_DD: u8 = 1;
const RX_STATUS_DD: u8 = 1;
const RESET_POLLS: usize = 1_000_000;

#[repr(C)]
#[derive(Clone, Copy)]
struct E1000TxDescriptor {
    address: u64,
    length: u16,
    checksum_offset: u8,
    command: u8,
    status: u8,
    checksum_start: u8,
    special: u16,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct E1000RxDescriptor {
    address: u64,
    length: u16,
    checksum: u16,
    status: u8,
    errors: u8,
    special: u16,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct NetE1000PlatformOps {
    pub mmio_read32: Option<unsafe extern "C" fn(*mut c_void, u32, *mut u32) -> bool>,
    pub mmio_write32: Option<unsafe extern "C" fn(*mut c_void, u32, u32) -> bool>,
    pub dma_alloc: Option<unsafe extern "C" fn(*mut c_void, usize, usize, *mut *mut c_void, *mut u64) -> bool>,
    pub dma_free: Option<unsafe extern "C" fn(*mut c_void, *mut c_void, u64, usize)>,
}

#[repr(C)]
struct E1000State {
    magic: u64,
    initialized: bool,
    ops: NetE1000PlatformOps,
    context: *mut c_void,
    mmio_bytes: usize,
    tx_ring: *mut E1000TxDescriptor,
    tx_ring_phys: u64,
    rx_ring: *mut E1000RxDescriptor,
    rx_ring_phys: u64,
    tx_buffers: [*mut u8; RING_COUNT],
    tx_buffer_phys: [u64; RING_COUNT],
    rx_buffers: [*mut u8; RING_COUNT],
    rx_buffer_phys: [u64; RING_COUNT],
    tx_next: usize,
    rx_next: usize,
    mac: [u8; 6],
}

impl E1000State {
    fn empty(ops: NetE1000PlatformOps, context: *mut c_void, mmio_bytes: usize) -> Self {
        Self {
            magic: STATE_MAGIC, initialized: false, ops, context, mmio_bytes,
            tx_ring: ptr::null_mut(), tx_ring_phys: 0,
            rx_ring: ptr::null_mut(), rx_ring_phys: 0,
            tx_buffers: [ptr::null_mut(); RING_COUNT], tx_buffer_phys: [0; RING_COUNT],
            rx_buffers: [ptr::null_mut(); RING_COUNT], rx_buffer_phys: [0; RING_COUNT],
            tx_next: 0, rx_next: 0, mac: [0; 6],
        }
    }

    fn read(&self, offset: u32) -> Option<u32> {
        if offset & 3 != 0 || (offset as usize).checked_add(4)? > self.mmio_bytes { return None; }
        let f = self.ops.mmio_read32?;
        let mut value = 0;
        // SAFETY: The platform callback owns and validates the mapped BAR access.
        if unsafe { f(self.context, offset, &mut value) } { Some(value) } else { None }
    }

    fn write(&self, offset: u32, value: u32) -> bool {
        if offset & 3 != 0 || (offset as usize).checked_add(4).map_or(true, |e| e > self.mmio_bytes) { return false; }
        let Some(f) = self.ops.mmio_write32 else { return false; };
        // SAFETY: The platform callback owns and validates the mapped BAR access.
        unsafe { f(self.context, offset, value) }
    }

    fn alloc(&self, size: usize, alignment: usize) -> Option<(*mut u8, u64)> {
        let f = self.ops.dma_alloc?;
        let mut virtual_address: *mut c_void = ptr::null_mut();
        let mut physical_address = 0u64;
        // SAFETY: The platform callback returns a stable, coherent DMA mapping or false.
        if !unsafe { f(self.context, size, alignment, &mut virtual_address, &mut physical_address) } || virtual_address.is_null() {
            return None;
        }
        let va = virtual_address as *mut u8;
        let end_ok = physical_address.checked_add(size.saturating_sub(1) as u64).is_some();
        if (va as usize) & (alignment - 1) != 0 || physical_address & (alignment as u64 - 1) != 0 || !end_ok {
            if let Some(free) = self.ops.dma_free {
                // SAFETY: This allocation came from the paired platform callback.
                unsafe { free(self.context, virtual_address, physical_address, size) };
            }
            return None;
        }
        unsafe { ptr::write_bytes(va, 0, size) };
        Some((va, physical_address))
    }

    fn free_one(&self, address: *mut u8, physical: u64, size: usize) {
        if address.is_null() { return; }
        if let Some(free) = self.ops.dma_free {
            // SAFETY: Address and size match a successful allocation from the platform.
            unsafe { free(self.context, address.cast(), physical, size) };
        }
    }

    fn halt(&self)->bool {
        if !self.write(REG_RCTL,0) || !self.write(REG_TCTL,0) { return false; }
        let Some(ctrl)=self.read(REG_CTRL) else{return false;};
        if !self.write(REG_CTRL,ctrl|CTRL_RST){return false;}
        for _ in 0..RESET_POLLS {
            match self.read(REG_CTRL) {
                Some(v) if v&CTRL_RST==0=>return true,
                Some(_)=>core::hint::spin_loop(),
                None=>return false,
            }
        }
        false
    }

    fn release(&mut self)->bool {
        if !self.halt(){return false;}
        for i in 0..RING_COUNT {
            self.free_one(self.rx_buffers[i], self.rx_buffer_phys[i], RX_BUFFER_SIZE);
            self.free_one(self.tx_buffers[i], self.tx_buffer_phys[i], MAX_FRAME);
        }
        self.free_one(self.rx_ring.cast(), self.rx_ring_phys, RING_COUNT * mem::size_of::<E1000RxDescriptor>());
        self.free_one(self.tx_ring.cast(), self.tx_ring_phys, RING_COUNT * mem::size_of::<E1000TxDescriptor>());
        self.rx_buffers = [ptr::null_mut(); RING_COUNT];
        self.tx_buffers = [ptr::null_mut(); RING_COUNT];
        self.rx_ring = ptr::null_mut();
        self.tx_ring = ptr::null_mut();
        self.initialized = false;
        true
    }
    fn reset(&self) -> bool {
        if !self.write(REG_IMC, u32::MAX) { return false; }
        let ctrl = match self.read(REG_CTRL) { Some(v) => v, None => return false };
        if !self.write(REG_CTRL, ctrl | CTRL_RST) { return false; }
        for _ in 0..RESET_POLLS {
            match self.read(REG_CTRL) {
                Some(v) if v & CTRL_RST == 0 => return true,
                Some(_) => core::hint::spin_loop(),
                None => return false,
            }
        }
        false
    }

    fn init_hardware(&mut self) -> bool {
        if !self.reset() { return false; }
        let ral = match self.read(REG_RAL0) { Some(v) => v, None => return false };
        let rah = match self.read(REG_RAH0) { Some(v) => v, None => return false };
        self.mac = [ral as u8, (ral >> 8) as u8, (ral >> 16) as u8,
                    (ral >> 24) as u8, rah as u8, (rah >> 8) as u8];
        if rah & (1 << 31) == 0 || self.mac.iter().all(|b| *b == 0) || self.mac.iter().all(|b| *b == 0xff) || self.mac[0] & 1 != 0 {
            return false;
        }

        let tx_size = RING_COUNT * mem::size_of::<E1000TxDescriptor>();
        let rx_size = RING_COUNT * mem::size_of::<E1000RxDescriptor>();
        let Some((tx_ring, tx_phys)) = self.alloc(tx_size, 16) else { return false; };
        self.tx_ring = tx_ring.cast(); self.tx_ring_phys = tx_phys;
        let Some((rx_ring, rx_phys)) = self.alloc(rx_size, 16) else { return false; };
        self.rx_ring = rx_ring.cast(); self.rx_ring_phys = rx_phys;
        for i in 0..RING_COUNT {
            let Some((rx, rxp)) = self.alloc(RX_BUFFER_SIZE, 16) else { return false; };
            self.rx_buffers[i] = rx; self.rx_buffer_phys[i] = rxp;
            let Some((tx, txp)) = self.alloc(MAX_FRAME, 16) else { return false; };
            self.tx_buffers[i] = tx; self.tx_buffer_phys[i] = txp;
        }
        for i in 0..RING_COUNT {
            let tx = E1000TxDescriptor { address: self.tx_buffer_phys[i], length: 0,
                checksum_offset: 0, command: 0, status: TX_STATUS_DD,
                checksum_start: 0, special: 0 };
            let rx = E1000RxDescriptor { address: self.rx_buffer_phys[i], length: 0,
                checksum: 0, status: 0, errors: 0, special: 0 };
            // SAFETY: Rings are DMA allocations sized for exactly RING_COUNT descriptors.
            unsafe { ptr::write_volatile(self.tx_ring.add(i), tx); ptr::write_volatile(self.rx_ring.add(i), rx); }
        }
        compiler_fence(Ordering::Release);
        let tx_len = tx_size as u32;
        let rx_len = rx_size as u32;
        if !self.write(REG_TDBAL, tx_phys as u32) || !self.write(REG_TDBAH, (tx_phys >> 32) as u32) ||
           !self.write(REG_TDLEN, tx_len) || !self.write(REG_TDH, 0) || !self.write(REG_TDT, 0) ||
           !self.write(REG_RDBAL, rx_phys as u32) || !self.write(REG_RDBAH, (rx_phys >> 32) as u32) ||
           !self.write(REG_RDLEN, rx_len) || !self.write(REG_RDH, 0) || !self.write(REG_RDT, (RING_COUNT - 1) as u32) ||
           !self.write(REG_TIPG, 0x0060_200a) || !self.write(REG_TCTL, TCTL_EN | TCTL_PSP | TCTL_CT | TCTL_COLD) ||
           !self.write(REG_RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC) {
            return false;
        }
        self.initialized = true;
        true
    }
}

#[no_mangle]
pub extern "C" fn net_e1000_state_size() -> usize { mem::size_of::<E1000State>() }
#[no_mangle]
pub extern "C" fn net_e1000_state_alignment() -> usize { mem::align_of::<E1000State>() }
#[no_mangle]
pub extern "C" fn net_e1000_supported(vendor_id: u16, device_id: u16) -> bool {
    vendor_id == VENDOR_INTEL && device_id == DEVICE_82540EM
}

/// Initialize one 82540EM after the caller enables PCI memory and bus mastering
/// and maps BAR0 uncached. State storage must be writable and correctly aligned.
#[no_mangle]
pub unsafe extern "C" fn net_e1000_init(
    storage: *mut c_void,
    storage_size: usize,
    ops: *const NetE1000PlatformOps,
    context: *mut c_void,
    vendor_id: u16,
    device_id: u16,
    mmio_bytes: usize,
) -> bool {
    if storage.is_null() || ops.is_null() || !net_e1000_supported(vendor_id, device_id) ||
       storage_size < mem::size_of::<E1000State>() ||
       (storage as usize) & (mem::align_of::<E1000State>() - 1) != 0 || mmio_bytes < (REG_RAH0 + 4) as usize {
        return false;
    }
    // SAFETY: Caller provides a readable platform ops structure.
    let ops_value = unsafe { ptr::read(ops) };
    if ops_value.mmio_read32.is_none() || ops_value.mmio_write32.is_none() ||
       ops_value.dma_alloc.is_none() || ops_value.dma_free.is_none() { return false; }
    let state = storage.cast::<E1000State>();
    // SAFETY: Storage size/alignment have been checked and caller provides writable memory.
    unsafe { ptr::write(state, E1000State::empty(ops_value, context, mmio_bytes)); }
    // SAFETY: State has just been initialized in caller-provided storage.
    let state_ref = unsafe { &mut *state };
    if !state_ref.init_hardware() {
        let _=state_ref.release();
        return false;
    }
    true
}

unsafe fn state_mut<'a>(storage: *mut c_void) -> Option<&'a mut E1000State> {
    if storage.is_null() { return None; }
    let state = unsafe { &mut *storage.cast::<E1000State>() };
    if state.magic != STATE_MAGIC || !state.initialized { return None; }
    Some(state)
}

#[no_mangle]
pub unsafe extern "C" fn net_e1000_destroy(storage: *mut c_void) -> bool {
    if storage.is_null() { return false; }
    // SAFETY: Caller must pass storage previously initialized by net_e1000_init.
    let state = unsafe { &mut *storage.cast::<E1000State>() };
    if state.magic != STATE_MAGIC || !state.release() { return false; }
    state.magic = 0;
    true
}
#[no_mangle]
pub unsafe extern "C" fn net_e1000_get_mac(storage: *mut c_void, out: *mut u8) -> bool {
    if out.is_null() { return false; }
    // SAFETY: Caller passes a valid initialized state and six writable bytes.
    let Some(state) = (unsafe { state_mut(storage) }) else { return false; };
    unsafe { ptr::copy_nonoverlapping(state.mac.as_ptr(), out, 6); }
    true
}

#[no_mangle]
pub unsafe extern "C" fn net_e1000_link_up(storage: *mut c_void, out: *mut bool) -> bool {
    if out.is_null() { return false; }
    // SAFETY: Caller passes a valid initialized state and writable bool.
    let Some(state) = (unsafe { state_mut(storage) }) else { return false; };
    let Some(status) = state.read(REG_STATUS) else { return false; };
    unsafe { ptr::write(out, status & STATUS_LINK_UP != 0); }
    true
}

#[no_mangle]
pub unsafe extern "C" fn net_e1000_transmit(storage: *mut c_void, frame: *const u8, length: usize) -> bool {
    if frame.is_null() || length == 0 || length > MAX_FRAME { return false; }
    // SAFETY: Caller passes a valid initialized state and readable packet bytes.
    let Some(state) = (unsafe { state_mut(storage) }) else { return false; };
    let index = state.tx_next;
    // SAFETY: tx_next is kept in the fixed 0..RING_COUNT range.
    let desc = unsafe { state.tx_ring.add(index) };
    // SAFETY: Descriptor memory is DMA-visible, aligned, and owned by this driver.
    if unsafe { ptr::read_volatile(ptr::addr_of!((*desc).status)) } & TX_STATUS_DD == 0 { return false; }
    // SAFETY: TX buffer has MAX_FRAME bytes and input length was bounded above.
    unsafe { ptr::copy_nonoverlapping(frame, state.tx_buffers[index], length); }
    // SAFETY: Descriptor pointer addresses a live ring entry.
    unsafe {
        ptr::write_volatile(ptr::addr_of_mut!((*desc).length), length as u16);
        ptr::write_volatile(ptr::addr_of_mut!((*desc).command), TX_CMD_EOP_IFCS_RS);
        ptr::write_volatile(ptr::addr_of_mut!((*desc).status), 0);
    }
    compiler_fence(Ordering::Release);
    let next = (index + 1) % RING_COUNT;
    if !state.write(REG_TDT, next as u32) {
        unsafe { ptr::write_volatile(ptr::addr_of_mut!((*desc).length), 0); ptr::write_volatile(ptr::addr_of_mut!((*desc).command), 0); ptr::write_volatile(ptr::addr_of_mut!((*desc).status), TX_STATUS_DD); }
        return false;
    }
    state.tx_next = next;
    true
}

#[no_mangle]
pub unsafe extern "C" fn net_e1000_receive(
    storage: *mut c_void,
    buffer: *mut u8,
    capacity: usize,
    out_length: *mut usize,
) -> i32 {
    if out_length.is_null() { return -1; }
    unsafe { ptr::write(out_length, 0); }
    // SAFETY: Caller passes a valid initialized state and writable length output.
    let Some(state) = (unsafe { state_mut(storage) }) else { return -1; };
    let index = state.rx_next;
    // SAFETY: rx_next is kept in the fixed 0..RING_COUNT range.
    let desc = unsafe { state.rx_ring.add(index) };
    // SAFETY: Descriptor memory is DMA-visible and owned by the device/driver ring.
    let status = unsafe { ptr::read_volatile(ptr::addr_of!((*desc).status)) };
    if status & RX_STATUS_DD == 0 { unsafe { ptr::write(out_length, 0); } return 0; }
    compiler_fence(Ordering::Acquire);
    // SAFETY: Descriptor pointer addresses a live ring entry.
    let (length, errors) = unsafe {
        (ptr::read_volatile(ptr::addr_of!((*desc).length)) as usize,
         ptr::read_volatile(ptr::addr_of!((*desc).errors)))
    };
    let result = if errors != 0 || length < 14 || length > MAX_FRAME {
        3
    } else {
        unsafe { ptr::write(out_length, length); }
        if capacity < length || buffer.is_null() {
            2
        } else {
            // SAFETY: DMA buffer has RX_BUFFER_SIZE bytes; descriptor length is bounded by MAX_FRAME.
            unsafe { ptr::copy_nonoverlapping(state.rx_buffers[index], buffer, length); }
            1
        }
    };
    // Recycle the descriptor even when dropping an invalid or oversized frame.
    // SAFETY: Descriptor is in our live DMA ring and device ownership is returned through RDT.
    unsafe {
        ptr::write_volatile(ptr::addr_of_mut!((*desc).length), 0);
        ptr::write_volatile(ptr::addr_of_mut!((*desc).errors), 0);
        ptr::write_volatile(ptr::addr_of_mut!((*desc).status), 0);
    }
    compiler_fence(Ordering::Release);
    let _ = state.write(REG_RDT, index as u32);
    state.rx_next = (index + 1) % RING_COUNT;
    result
}



