#![no_std]

//! MMIO/DMA ownership and validation layer. The platform callbacks perform the
//! actual page-table, cache-type and physical allocator operations.

use core::{cell::UnsafeCell, ffi::c_void, mem, ptr};

const MAGIC: u64 = 0x4E45_584F_5348_574D;
const PAGE_SIZE: u64 = 4096;
const MAX_RESOURCES: usize = 32;

pub const HWMEM_CACHE_UC: u32 = 0;
pub const HWMEM_CACHE_WC: u32 = 1;
pub const HWMEM_CACHE_WT: u32 = 2;
pub const HWMEM_CACHE_WB: u32 = 3;

pub type LockFn = unsafe extern "C" fn(*mut c_void);
pub type MmioMapFn = unsafe extern "C" fn(*mut c_void, u64, usize, u32, *mut *mut c_void) -> bool;
pub type MmioUnmapFn = unsafe extern "C" fn(*mut c_void, *mut c_void, usize) -> bool;
pub type DmaAllocFn =
    unsafe extern "C" fn(*mut c_void, usize, usize, u64, u64, *mut *mut c_void, *mut u64) -> bool;
pub type DmaFreeFn = unsafe extern "C" fn(*mut c_void, *mut c_void, u64, usize) -> bool;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct HwMemPlatformOps {
    pub lock: Option<LockFn>,
    pub unlock: Option<LockFn>,
    pub mmio_map: Option<MmioMapFn>,
    pub mmio_unmap: Option<MmioUnmapFn>,
    pub dma_alloc: Option<DmaAllocFn>,
    pub dma_free: Option<DmaFreeFn>,
}

#[derive(Clone, Copy)]
struct PlatformOps {
    lock: LockFn,
    unlock: LockFn,
    mmio_map: MmioMapFn,
    mmio_unmap: MmioUnmapFn,
    dma_alloc: DmaAllocFn,
    dma_free: DmaFreeFn,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct HwMemMmioRegion {
    pub handle: u64,
    pub virtual_address: *mut c_void,
    pub mapping_base: *mut c_void,
    pub physical_address: u64,
    pub mapped_physical_base: u64,
    pub requested_size: usize,
    pub mapped_size: usize,
    pub offset: usize,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct HwMemDmaBuffer {
    pub handle: u64,
    pub virtual_address: *mut c_void,
    pub physical_address: u64,
    pub size: usize,
}

#[derive(Clone, Copy)]
struct Resource {
    kind: u8, // 0 free, 1 MMIO, 2 DMA, 3/4 retained after failed cleanup
    handle: u64,
    virtual_base: *mut c_void,
    physical_base: u64,
    size: usize,
}

impl Resource {
    const EMPTY: Self = Self {
        kind: 0,
        handle: 0,
        virtual_base: ptr::null_mut(),
        physical_base: 0,
        size: 0,
    };
}

#[repr(C)]
struct Service {
    magic: u64,
    ops: PlatformOps,
    context: *mut c_void,
    inner: UnsafeCell<Inner>,
}

struct Inner {
    next_handle: u64,
    resources: [Resource; MAX_RESOURCES],
}

fn valid_ops(ops: &HwMemPlatformOps) -> bool {
    ops.lock.is_some()
        && ops.unlock.is_some()
        && ops.mmio_map.is_some()
        && ops.mmio_unmap.is_some()
        && ops.dma_alloc.is_some()
        && ops.dma_free.is_some()
}

unsafe fn service_ref<'a>(service: *mut c_void) -> Option<&'a Service> {
    if service.is_null() || (service as usize) & (mem::align_of::<Service>() - 1) != 0 {
        return None;
    }
    // SAFETY: caller must pass live storage initialized by hwmem_service_init.
    // Only immutable fields are read here; mutable state lives in UnsafeCell
    // and is accessed only after the platform lock has been acquired.
    let state = unsafe { &*service.cast::<Service>() };
    if state.magic == MAGIC {
        Some(state)
    } else {
        None
    }
}

unsafe fn lock(state: &Service) {
    // SAFETY: callbacks are validated and made non-null during init.
    unsafe {
        (state.ops.lock)(state.context);
    }
}

unsafe fn unlock(state: &Service) {
    // SAFETY: callbacks are validated and made non-null during init.
    unsafe {
        (state.ops.unlock)(state.context);
    }
}

fn alloc_handle(inner: &mut Inner) -> Option<u64> {
    let handle = inner.next_handle;
    if handle == 0 {
        return None;
    }
    inner.next_handle = handle.checked_add(1).unwrap_or(0);
    Some(handle)
}

fn free_slot(inner: &Inner) -> Option<usize> {
    inner.resources.iter().position(|r| r.kind == 0)
}

fn is_power_of_two(value: u64) -> bool {
    value != 0 && (value & (value - 1)) == 0
}

#[no_mangle]
pub extern "C" fn hwmem_service_state_size() -> usize {
    mem::size_of::<Service>()
}

#[no_mangle]
pub extern "C" fn hwmem_service_state_alignment() -> usize {
    mem::align_of::<Service>()
}

/// Initialize caller-provided state storage. Calls must use the supplied lock.
#[no_mangle]
pub unsafe extern "C" fn hwmem_service_init(
    storage: *mut c_void,
    storage_size: usize,
    ops: *const HwMemPlatformOps,
    context: *mut c_void,
) -> bool {
    if storage.is_null()
        || ops.is_null()
        || (storage as usize) & (mem::align_of::<Service>() - 1) != 0
        || storage_size < mem::size_of::<Service>()
    {
        return false;
    }
    // SAFETY: ABI requires `ops` to point to a readable HwMemPlatformOps.
    let ops_value = unsafe { ptr::read(ops) };
    if !valid_ops(&ops_value) {
        return false;
    }
    let ops_value = PlatformOps {
        lock: match ops_value.lock {
            Some(f) => f,
            None => return false,
        },
        unlock: match ops_value.unlock {
            Some(f) => f,
            None => return false,
        },
        mmio_map: match ops_value.mmio_map {
            Some(f) => f,
            None => return false,
        },
        mmio_unmap: match ops_value.mmio_unmap {
            Some(f) => f,
            None => return false,
        },
        dma_alloc: match ops_value.dma_alloc {
            Some(f) => f,
            None => return false,
        },
        dma_free: match ops_value.dma_free {
            Some(f) => f,
            None => return false,
        },
    };
    let state = Service {
        magic: MAGIC,
        ops: ops_value,
        context,
        inner: UnsafeCell::new(Inner {
            next_handle: 1,
            resources: [Resource::EMPTY; MAX_RESOURCES],
        }),
    };
    // SAFETY: storage size and alignment are checked above.
    unsafe {
        ptr::write(storage.cast::<Service>(), state);
    }
    true
}

/// Map the page-rounded range containing [physical_address, physical_address+size).
/// The backend must implement or reject the requested cache policy; UC is for device registers.
#[no_mangle]
pub unsafe extern "C" fn hwmem_mmio_map(
    service: *mut c_void,
    physical_address: u64,
    size: usize,
    cache_policy: u32,
    out: *mut HwMemMmioRegion,
) -> bool {
    if out.is_null() || size == 0 || cache_policy > HWMEM_CACHE_WB {
        return false;
    }
    let Some(last) = physical_address.checked_add((size as u64).saturating_sub(1)) else {
        return false;
    };
    if last < physical_address {
        return false;
    }
    let base = physical_address & !(PAGE_SIZE - 1);
    let offset = (physical_address - base) as usize;
    let Some(covered) = offset.checked_add(size) else {
        return false;
    };
    let Some(rounded_input) = covered.checked_add(PAGE_SIZE as usize - 1) else {
        return false;
    };
    let mapped_size = rounded_input & !((PAGE_SIZE as usize) - 1);
    let Some(mapped_last) = (mapped_size as u64).checked_sub(1) else {
        return false;
    };
    if base.checked_add(mapped_last).is_none() {
        return false;
    }

    // SAFETY: the caller provides live service state and serializes destruction.
    let Some(state) = (unsafe { service_ref(service) }) else {
        return false;
    };
    unsafe {
        lock(state);
    }
    // SAFETY: the registered lock is held, so this is the only mutable access
    // to the service's resource registry during this call.
    let inner = unsafe { &mut *state.inner.get() };
    let Some(slot) = free_slot(inner) else {
        unsafe {
            unlock(state);
        }
        return false;
    };
    let Some(handle) = alloc_handle(inner) else {
        unsafe {
            unlock(state);
        }
        return false;
    };
    let map_fn = state.ops.mmio_map;
    let unmap_fn = state.ops.mmio_unmap;
    let mut virtual_base = ptr::null_mut();
    // SAFETY: callback contract maps the rounded range with this explicit policy.
    let ok = unsafe {
        map_fn(
            state.context,
            base,
            mapped_size,
            cache_policy,
            &mut virtual_base,
        )
    };
    if !ok || virtual_base.is_null() || (virtual_base as usize & 4095) != 0 {
        if ok && !virtual_base.is_null() {
            let cleaned = unsafe { unmap_fn(state.context, virtual_base, mapped_size) };
            if !cleaned {
                inner.resources[slot] = Resource {
                    kind: 3,
                    handle: 0,
                    virtual_base,
                    physical_base: base,
                    size: mapped_size,
                };
            }
        }
        unsafe {
            unlock(state);
        }
        return false;
    }
    let Some(user_va) = (virtual_base as usize).checked_add(offset) else {
        let cleaned = unsafe { unmap_fn(state.context, virtual_base, mapped_size) };
        if !cleaned {
            inner.resources[slot] = Resource {
                kind: 3,
                handle: 0,
                virtual_base,
                physical_base: base,
                size: mapped_size,
            };
        }
        unsafe {
            unlock(state);
        }
        return false;
    };
    inner.resources[slot] = Resource {
        kind: 1,
        handle,
        virtual_base,
        physical_base: base,
        size: mapped_size,
    };
    // SAFETY: out points to writable storage required by the C ABI.
    unsafe {
        ptr::write(
            out,
            HwMemMmioRegion {
                handle,
                virtual_address: user_va as *mut c_void,
                mapping_base: virtual_base,
                physical_address,
                mapped_physical_base: base,
                requested_size: size,
                mapped_size,
                offset,
            },
        );
    }
    unsafe {
        unlock(state);
    }
    true
}

#[no_mangle]
pub unsafe extern "C" fn hwmem_mmio_unmap(service: *mut c_void, handle: u64) -> bool {
    if handle == 0 {
        return false;
    }
    let Some(state) = (unsafe { service_ref(service) }) else {
        return false;
    };
    unsafe {
        lock(state);
    }
    let inner = unsafe { &mut *state.inner.get() };
    let Some(i) = inner
        .resources
        .iter()
        .position(|r| r.kind == 1 && r.handle == handle)
    else {
        unsafe {
            unlock(state);
        }
        return false;
    };
    let r = inner.resources[i];
    let ok = unsafe { (state.ops.mmio_unmap)(state.context, r.virtual_base, r.size) };
    if ok {
        inner.resources[i] = Resource::EMPTY;
    }
    unsafe {
        unlock(state);
    }
    ok
}

/// Allocate DMA memory. max_address is inclusive; boundary=0 means no boundary.
#[no_mangle]
pub unsafe extern "C" fn hwmem_dma_alloc(
    service: *mut c_void,
    size: usize,
    alignment: usize,
    max_address: u64,
    boundary: u64,
    out: *mut HwMemDmaBuffer,
) -> bool {
    if out.is_null()
        || size == 0
        || alignment == 0
        || !alignment.is_power_of_two()
        || (boundary != 0 && (!is_power_of_two(boundary) || size as u64 > boundary))
    {
        return false;
    }
    let Some(state) = (unsafe { service_ref(service) }) else {
        return false;
    };
    unsafe {
        lock(state);
    }
    let inner = unsafe { &mut *state.inner.get() };
    let Some(slot) = free_slot(inner) else {
        unsafe {
            unlock(state);
        }
        return false;
    };
    let Some(handle) = alloc_handle(inner) else {
        unsafe {
            unlock(state);
        }
        return false;
    };
    let alloc_fn = state.ops.dma_alloc;
    let free_fn = state.ops.dma_free;
    let mut virtual_address = ptr::null_mut();
    let mut physical_address = 0u64;
    // SAFETY: callback must honor constraints or return false without ownership.
    let ok = unsafe {
        alloc_fn(
            state.context,
            size,
            alignment,
            max_address,
            boundary,
            &mut virtual_address,
            &mut physical_address,
        )
    };
    if !ok {
        unsafe {
            unlock(state);
        }
        return false;
    }
    let Some(last) = physical_address.checked_add((size as u64).saturating_sub(1)) else {
        let cleaned = unsafe { free_fn(state.context, virtual_address, physical_address, size) };
        if !cleaned {
            inner.resources[slot] = Resource {
                kind: 4,
                handle: 0,
                virtual_base: virtual_address,
                physical_base: physical_address,
                size,
            };
        }
        unsafe {
            unlock(state);
        }
        return false;
    };
    let aligned = !virtual_address.is_null()
        && (virtual_address as usize & (alignment - 1)) == 0
        && (physical_address as usize & (alignment - 1)) == 0;
    let within_max = last <= max_address;
    let within_boundary = boundary == 0 || physical_address / boundary == last / boundary;
    if !aligned || !within_max || !within_boundary {
        let cleaned = unsafe { free_fn(state.context, virtual_address, physical_address, size) };
        if !cleaned {
            inner.resources[slot] = Resource {
                kind: 4,
                handle: 0,
                virtual_base: virtual_address,
                physical_base: physical_address,
                size,
            };
        }
        unsafe {
            unlock(state);
        }
        return false;
    }
    inner.resources[slot] = Resource {
        kind: 2,
        handle,
        virtual_base: virtual_address,
        physical_base: physical_address,
        size,
    };
    unsafe {
        ptr::write(
            out,
            HwMemDmaBuffer {
                handle,
                virtual_address,
                physical_address,
                size,
            },
        );
    }
    unsafe {
        unlock(state);
    }
    true
}

#[no_mangle]
pub unsafe extern "C" fn hwmem_dma_free(service: *mut c_void, handle: u64) -> bool {
    if handle == 0 {
        return false;
    }
    let Some(state) = (unsafe { service_ref(service) }) else {
        return false;
    };
    unsafe {
        lock(state);
    }
    let inner = unsafe { &mut *state.inner.get() };
    let Some(i) = inner
        .resources
        .iter()
        .position(|r| r.kind == 2 && r.handle == handle)
    else {
        unsafe {
            unlock(state);
        }
        return false;
    };
    let r = inner.resources[i];
    let ok =
        unsafe { (state.ops.dma_free)(state.context, r.virtual_base, r.physical_base, r.size) };
    if ok {
        inner.resources[i] = Resource::EMPTY;
    }
    unsafe {
        unlock(state);
    }
    ok
}

/// Retry backend cleanup failures; failed resources remain owned and quarantined.
#[no_mangle]
pub unsafe extern "C" fn hwmem_retry_cleanup(service: *mut c_void) -> bool {
    let Some(state) = (unsafe { service_ref(service) }) else {
        return false;
    };
    unsafe {
        lock(state);
    }
    let inner = unsafe { &mut *state.inner.get() };
    let mut all_clean = true;
    for i in 0..MAX_RESOURCES {
        let r = inner.resources[i];
        let ok = match r.kind {
            3 => unsafe { (state.ops.mmio_unmap)(state.context, r.virtual_base, r.size) },
            4 => unsafe {
                (state.ops.dma_free)(state.context, r.virtual_base, r.physical_base, r.size)
            },
            _ => continue,
        };
        if ok {
            inner.resources[i] = Resource::EMPTY;
        } else {
            all_clean = false;
        }
    }
    unsafe {
        unlock(state);
    }
    all_clean
}

#[cfg(not(test))]
#[panic_handler]
fn hwmem_panic_handler(_: &core::panic::PanicInfo) -> ! {
    loop {
        core::hint::spin_loop();
    }
}
