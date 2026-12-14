#ifndef AUDIO_AC97_H
#define AUDIO_AC97_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AUDIO_AC97_BDL_ENTRIES 32u
#define AUDIO_AC97_BD_IOC (1u << 31)
#define AUDIO_AC97_BD_BUP (1u << 30)

/* One interleaved 16-bit stereo PCM buffer in DMA-visible physical memory. */
struct audio_ac97_buffer {
    uint32_t physical_address;
    uint16_t sample_count; /* Number of 16-bit channel samples; must be even. */
    uint16_t reserved;
};

/* Exact two-DWORD AC'97 buffer descriptor. */
struct audio_ac97_bdl_entry {
    uint32_t buffer_address;
    uint32_t control_length;
};

/* Build 2..32 descriptors. Addresses and ranges must fit the legacy 32-bit
 * DMA address space; sample buffers must be 2-byte aligned and non-empty. */
bool audio_ac97_bdl_build(const struct audio_ac97_buffer *buffers,
                          size_t count,
                          struct audio_ac97_bdl_entry *out,
                          size_t capacity,
                          bool interrupt_each,
                          bool silence_after_last);

/* Validate the 8-byte-aligned 32-bit BDL base accepted by BDBAR. */
bool audio_ac97_bdl_address_valid(uint64_t physical_address);

/* Return the next LVI slot in the 32-entry cyclic descriptor list. */
bool audio_ac97_next_lvi(uint8_t current_lvi, uint8_t *next_lvi);


#define AUDIO_AC97_VENDOR_INTEL 0x8086u
#define AUDIO_AC97_DEVICE_ICH_AC97 0x2415u

struct audio_ac97_platform_ops {
    bool (*in8)(void *context, uint16_t port, uint8_t *value);
    bool (*in16)(void *context, uint16_t port, uint16_t *value);
    bool (*in32)(void *context, uint16_t port, uint32_t *value);
    bool (*out8)(void *context, uint16_t port, uint8_t value);
    bool (*out16)(void *context, uint16_t port, uint16_t value);
    bool (*out32)(void *context, uint16_t port, uint32_t value);
    bool (*dma_alloc)(void *context, size_t size, size_t alignment,
                      void **virtual_address, uint64_t *physical_address);
    void (*dma_free)(void *context, void *virtual_address,
                     uint64_t physical_address, size_t size);
};

size_t audio_ac97_state_size(void);
size_t audio_ac97_state_alignment(void);
bool audio_ac97_supported(uint16_t vendor_id, uint16_t device_id);

/* Caller enables PCI I/O and bus mastering first, and serializes calls per device. */
bool audio_ac97_init(void *state, size_t state_size,
                     const struct audio_ac97_platform_ops *ops,
                     void *platform_context, uint16_t vendor_id,
                     uint16_t device_id, uint16_t mixer_base,
                     uint16_t bus_master_base);
bool audio_ac97_play_s16_stereo(void *state, const int16_t *samples,
                                size_t sample_count, bool silence_after);
bool audio_ac97_playback_done(void *state, bool *done);
bool audio_ac97_stop(void *state);
/* Returns false and retains DMA allocations if the engine cannot be halted. */
bool audio_ac97_destroy(void *state);
#endif

