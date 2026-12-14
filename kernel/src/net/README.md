# Red Ethernet

`net.rs` parses Ethernet II and up to two VLAN tags. `e1000.rs` implements a polling driver for Intel 82540EM (PCI 8086:100E): reset, MAC readout, RX/TX descriptor rings, packet transmission and reception.

The caller must first enable PCI memory space and bus mastering, map BAR0 uncached, and supply platform callbacks for checked MMIO and coherent, physically contiguous DMA allocations. The kernel currently has no public DMA allocator or uncached-MMIO mapper, so the hardware adapter is not yet connected to NexOS. Calls on one device state must be serialized; interrupts are masked and RX/TX are polled.

The mock test exercises reset, initialization, DMA failure cleanup, MAC/link reads, TX, RX, short output buffers, and shutdown without claiming physical hardware validation. Shutdown resets the device before freeing DMA memory; if it cannot verify reset completion, allocations are retained.

