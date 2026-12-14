use core::{ffi::c_void, mem, ptr, slice, sync::atomic::{compiler_fence, Ordering}};
use super::{AudioAc97Buffer, AudioAc97BdlEntry, AC97_BDL_ENTRIES};

const INTEL_VENDOR: u16 = 0x8086;
const ICH_AC97_DEVICE: u16 = 0x2415;
const STATE_MAGIC: u64 = 0x4143_3937_4e45_584f;
const BM_PO_BDBAR: u16 = 0x10;
const BM_PO_LVI: u16 = 0x15;
const BM_PO_SR: u16 = 0x16;
const BM_PO_CR: u16 = 0x1b;
const BM_GLOB_STA: u16 = 0x30;
const CODEC_MASTER_VOLUME: u16 = 0x02;
const CODEC_PCM_VOLUME: u16 = 0x18;
const STATUS_DCH: u16 = 1;
const STATUS_CLEAR: u16 = 0x1c;
const CONTROL_RUN: u8 = 1;
const CONTROL_RESET: u8 = 2;
const MAX_BUFFER_BYTES: usize = 4096;
const DMA_BYTES: usize = AC97_BDL_ENTRIES * MAX_BUFFER_BYTES;
const READY_POLLS: usize = 1_000_000;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct AudioAc97PlatformOps {
    pub in8: Option<unsafe extern "C" fn(*mut c_void, u16, *mut u8) -> bool>,
    pub in16: Option<unsafe extern "C" fn(*mut c_void, u16, *mut u16) -> bool>,
    pub in32: Option<unsafe extern "C" fn(*mut c_void, u16, *mut u32) -> bool>,
    pub out8: Option<unsafe extern "C" fn(*mut c_void, u16, u8) -> bool>,
    pub out16: Option<unsafe extern "C" fn(*mut c_void, u16, u16) -> bool>,
    pub out32: Option<unsafe extern "C" fn(*mut c_void, u16, u32) -> bool>,
    pub dma_alloc: Option<unsafe extern "C" fn(*mut c_void, usize, usize, *mut *mut c_void, *mut u64) -> bool>,
    pub dma_free: Option<unsafe extern "C" fn(*mut c_void, *mut c_void, u64, usize)>,
}

#[repr(C)]
struct AudioAc97State {
    magic: u64,
    initialized: bool,
    ops: AudioAc97PlatformOps,
    context: *mut c_void,
    mixer_base: u16,
    bus_master_base: u16,
    bdl: *mut AudioAc97BdlEntry,
    bdl_phys: u64,
    pcm: *mut u8,
    pcm_phys: u64,
}

impl AudioAc97State {
    fn port(base: u16, offset: u16) -> Option<u16> { base.checked_add(offset) }
    fn in8(&self, port: u16) -> Option<u8> {
        let f=self.ops.in8?; let mut v=0;
        if unsafe { f(self.context,port,&mut v) } {Some(v)} else {None}
    }
    fn in16(&self, port: u16) -> Option<u16> {
        let f=self.ops.in16?; let mut v=0;
        if unsafe { f(self.context,port,&mut v) } {Some(v)} else {None}
    }
    fn in32(&self, port: u16) -> Option<u32> {
        let f=self.ops.in32?; let mut v=0;
        if unsafe { f(self.context,port,&mut v) } {Some(v)} else {None}
    }
    fn out8(&self, port:u16, v:u8)->bool { self.ops.out8.map_or(false,|f| unsafe{f(self.context,port,v)}) }
    fn out16(&self, port:u16, v:u16)->bool { self.ops.out16.map_or(false,|f| unsafe{f(self.context,port,v)}) }
    fn out32(&self, port:u16, v:u32)->bool { self.ops.out32.map_or(false,|f| unsafe{f(self.context,port,v)}) }

    fn alloc_dma(&self,size:usize,align:usize)->Option<(*mut u8,u64)> {
        let f=self.ops.dma_alloc?; let mut va:*mut c_void=ptr::null_mut(); let mut pa=0u64;
        if !unsafe{f(self.context,size,align,&mut va,&mut pa)} || va.is_null(){return None;}
        let Some(end)=size.checked_sub(1).and_then(|n|pa.checked_add(n as u64)) else { if let Some(free)=self.ops.dma_free {unsafe{free(self.context,va,pa,size)}} return None; };
        if (va as usize)&(align-1)!=0 || pa&(align as u64-1)!=0 || end>u32::MAX as u64 {
            if let Some(free)=self.ops.dma_free {unsafe{free(self.context,va,pa,size)}}
            return None;
        }
        unsafe{ptr::write_bytes(va.cast::<u8>(),0,size)};
        Some((va.cast(),pa))
    }
    fn free_dma(&self,va:*mut u8,pa:u64,size:usize){
        if !va.is_null(){if let Some(f)=self.ops.dma_free {unsafe{f(self.context,va.cast(),pa,size)}}}
    }
    fn stop(&mut self)->bool {
        let Some(cr)=Self::port(self.bus_master_base,BM_PO_CR) else{return false};
        let Some(sr)=Self::port(self.bus_master_base,BM_PO_SR) else{return false};
        if !self.out8(cr,0){return false;}
        for _ in 0..READY_POLLS {
            match self.in16(sr) {
                Some(v) if v&STATUS_DCH!=0 => return self.out16(sr,STATUS_CLEAR),
                Some(_) => core::hint::spin_loop(),
                None => return false,
            }
        }
        false
    }
    fn release(&mut self)->bool {
        if self.initialized && !self.stop(){return false;}
        self.free_dma(self.pcm,self.pcm_phys,DMA_BYTES);
        self.free_dma(self.bdl.cast(),self.bdl_phys,AC97_BDL_ENTRIES*mem::size_of::<AudioAc97BdlEntry>());
        self.pcm=ptr::null_mut(); self.bdl=ptr::null_mut(); self.initialized=false;
        true
    }    fn reset_channel(&self)->bool {
        let Some(cr)=Self::port(self.bus_master_base,BM_PO_CR) else{return false};
        let Some(sr)=Self::port(self.bus_master_base,BM_PO_SR) else{return false};
        if !self.out8(cr,CONTROL_RESET){return false;}
        for _ in 0..READY_POLLS { match self.in8(cr){Some(v) if v&CONTROL_RESET==0=>break,Some(_)=>core::hint::spin_loop(),None=>return false} }
        if self.in8(cr).map_or(true,|v|v&CONTROL_RESET!=0) {return false;}
        if !self.out8(cr,0) {return false;}
        for _ in 0..READY_POLLS { match self.in16(sr){Some(v) if v&STATUS_DCH!=0=>return self.out16(sr,STATUS_CLEAR),Some(_)=>core::hint::spin_loop(),None=>return false} }
        false
    }
}

#[no_mangle]
pub extern "C" fn audio_ac97_supported(vendor:u16,device:u16)->bool {vendor==INTEL_VENDOR&&device==ICH_AC97_DEVICE}
#[no_mangle]
pub extern "C" fn audio_ac97_state_size()->usize {mem::size_of::<AudioAc97State>()}
#[no_mangle]
pub extern "C" fn audio_ac97_state_alignment()->usize {mem::align_of::<AudioAc97State>()}

/// Initialize Intel ICH AC'97 PCM output after PCI I/O and bus-master enable.
/// `mixer_base` is BAR0/NAMBAR; `bus_master_base` is BAR1/NABMBAR.
#[no_mangle]
pub unsafe extern "C" fn audio_ac97_init(
    storage:*mut c_void, storage_size:usize, ops:*const AudioAc97PlatformOps,
    context:*mut c_void, vendor:u16, device:u16, mixer_base:u16, bus_master_base:u16,
)->bool {
    if storage.is_null()||ops.is_null()||!audio_ac97_supported(vendor,device)||
       storage_size<mem::size_of::<AudioAc97State>()||
       (storage as usize)&(mem::align_of::<AudioAc97State>()-1)!=0||
       mixer_base==0||bus_master_base==0||mixer_base.checked_add(0x1a).is_none()||
       bus_master_base.checked_add(BM_GLOB_STA).is_none(){return false;}
    let op=unsafe{ptr::read(ops)};
    if op.in8.is_none()||op.in16.is_none()||op.in32.is_none()||op.out8.is_none()||
       op.out16.is_none()||op.out32.is_none()||op.dma_alloc.is_none()||op.dma_free.is_none(){return false;}
    let state=storage.cast::<AudioAc97State>();
    unsafe{ptr::write(state,AudioAc97State{magic:STATE_MAGIC,initialized:false,ops:op,context,mixer_base,bus_master_base,bdl:ptr::null_mut(),bdl_phys:0,pcm:ptr::null_mut(),pcm_phys:0})};
    let s=unsafe{&mut *state};
    let Some((bdl,bp))=s.alloc_dma(AC97_BDL_ENTRIES*mem::size_of::<AudioAc97BdlEntry>(),8) else{return false};
    s.bdl=bdl.cast();s.bdl_phys=bp;
    let Some((pcm,pp))=s.alloc_dma(DMA_BYTES,4096) else{let _=s.release();return false};
    s.pcm=pcm;s.pcm_phys=pp;
    if !s.reset_channel(){let _=s.release();return false;}
    let Some(glob)=AudioAc97State::port(bus_master_base,BM_GLOB_STA) else{let _=s.release();return false};
    let mut codec_ready=false;
    for _ in 0..READY_POLLS {match s.in32(glob){Some(v) if v&(1<<8)!=0=>{codec_ready=true;break},Some(_)=>core::hint::spin_loop(),None=>break}}
    if !codec_ready {let _=s.release();return false;}
    if !s.out16(mixer_base+CODEC_MASTER_VOLUME,0x0808)||!s.out16(mixer_base+CODEC_PCM_VOLUME,0x0808){let _=s.release();return false;}
    s.initialized=true; true
}

unsafe fn state_mut<'a>(storage:*mut c_void)->Option<&'a mut AudioAc97State>{
    if storage.is_null(){return None;} let s=unsafe{&mut *storage.cast::<AudioAc97State>()};
    if s.magic!=STATE_MAGIC||!s.initialized{return None;} Some(s)
}

/// Submit interleaved signed 16-bit stereo samples at the codec's reset rate (48 kHz).
/// One-shot streams are limited to 32 DMA buffers; calls on one state must be serialized.
#[no_mangle]
pub unsafe extern "C" fn audio_ac97_play_s16_stereo(storage:*mut c_void,samples:*const i16,sample_count:usize,silence_after:bool)->bool{
    if samples.is_null()||sample_count<2||sample_count&1!=0||sample_count>DMA_BYTES/2{return false;}
    let Some(s)=(unsafe{state_mut(storage)}) else{return false;};
    let Some(cr)=AudioAc97State::port(s.bus_master_base,BM_PO_CR) else{return false;};
    let Some(lvi)=AudioAc97State::port(s.bus_master_base,BM_PO_LVI) else{return false;};
    let Some(sr)=AudioAc97State::port(s.bus_master_base,BM_PO_SR) else{return false;};
    if s.in16(sr).map_or(true,|v|v&STATUS_DCH==0){return false;}
    let byte_count=match sample_count.checked_mul(2){Some(v)=>v,None=>return false};
    unsafe{ptr::copy_nonoverlapping(samples.cast::<u8>(),s.pcm,byte_count)};
    let mut descs=[AudioAc97Buffer::default();AC97_BDL_ENTRIES];
    let mut count=0usize; let mut offset=0usize;
    while offset<byte_count {
        let bytes=(byte_count-offset).min(MAX_BUFFER_BYTES);
        if bytes==0||bytes&1!=0||count>=AC97_BDL_ENTRIES{return false;}
        let pa=match s.pcm_phys.checked_add(offset as u64){Some(v) if v<=u32::MAX as u64=>v as u32,_=>return false};
        descs[count]=AudioAc97Buffer{physical_address:pa,sample_count:(bytes/2) as u16,reserved:0};
        count+=1;offset+=bytes;
    }
    if count==1 {
        if count>=AC97_BDL_ENTRIES{return false;}
        unsafe{ptr::write_bytes(s.pcm.add(MAX_BUFFER_BYTES),0,4)};
        let pa=match s.pcm_phys.checked_add(MAX_BUFFER_BYTES as u64){Some(v) if v<=u32::MAX as u64=>v as u32,_=>return false};
        descs[1]=AudioAc97Buffer{physical_address:pa,sample_count:2,reserved:0}; count=2;
    }
    let output=unsafe{slice::from_raw_parts_mut(s.bdl,count)};
    if super::build(&descs[..count],output,true,silence_after).is_none(){return false;}
    compiler_fence(Ordering::Release);
    let Some(bdbar)=AudioAc97State::port(s.bus_master_base,BM_PO_BDBAR) else{return false;};
    if !s.out32(bdbar,s.bdl_phys as u32)||!s.out16(sr,STATUS_CLEAR)||
       !s.out8(lvi,(count-1) as u8)||!s.out8(cr,CONTROL_RUN){return false;}
    true
}

/// Poll the DMA halt bit; no interrupts are enabled by this implementation.
#[no_mangle]
pub unsafe extern "C" fn audio_ac97_playback_done(storage:*mut c_void,out:*mut bool)->bool{
    if out.is_null(){return false;} let Some(s)=(unsafe{state_mut(storage)}) else{return false;};
    let Some(sr)=AudioAc97State::port(s.bus_master_base,BM_PO_SR) else{return false;};
    let Some(status)=s.in16(sr) else{return false;}; let done=status&STATUS_DCH!=0;
    unsafe{ptr::write(out,done)};true
}

#[no_mangle]
pub unsafe extern "C" fn audio_ac97_stop(storage:*mut c_void)->bool{
    let Some(s)=(unsafe{state_mut(storage)}) else{return false;};
    s.stop()
}
#[no_mangle]
pub unsafe extern "C" fn audio_ac97_destroy(storage:*mut c_void)->bool{
    if storage.is_null(){return false;}
    let s=unsafe{&mut *storage.cast::<AudioAc97State>()};
    if s.magic!=STATE_MAGIC || !s.release(){return false;}
    s.magic=0;
    true
}
