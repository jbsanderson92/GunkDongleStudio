/**
 * @file cim_nvm_93lc66.c
 * @brief Data-neutral 93LC66A (512 B) + 0x0FC004 (32 B XOR) codec, CAN 0x646 burst
 *        collectors, 16-slot Primary + Mirror CRC-16/MCRF4XX validator/repacker,
 *        and 3-bank CIM_3BANK_MCRF4XX flash integrity helpers for ESP32-P4.
 */

#include "cim_nvm_93lc66.h"
#include <string.h>

/* ========================================================================== */
/* Authoritative 16-Slot Master ROM NVM Descriptor Table (0x0D1CB2..0x0D1D91) */
/* ========================================================================== */

const cim_nvm_slot_entry_t g_cim_nvm_slots[CIM_NVM_MANAGED_SLOT_COUNT] = {
    {  0U, CIM_NVM_REC_ID_01, { 0U, 1U, 28U, 0x12D4U, 0x01BU, 0x01BU, 0x12F0U, 0x04A1U, 0x00U } },
    {  1U, CIM_NVM_REC_ID_03, { 1U, 0U, 42U, 0x12F2U, 0x057U, 0x083U, 0x131CU, 0x04A2U, 0x00U } },
    {  2U, CIM_NVM_REC_ID_04, { 1U, 0U,  8U, 0x131EU, 0x0AFU, 0x0B9U, 0x1326U, 0x04CCU, 0x00U } },
    {  3U, CIM_NVM_REC_ID_05, { 0U, 0U,  2U, 0x1328U, 0x0C3U, 0x0C3U, 0x132AU, 0x04D4U, 0x00U } },
    {  4U, CIM_NVM_REC_ID_06, { 1U, 1U, 20U, 0x132CU, 0x0C7U, 0x0DDU, 0x1340U, 0x04A1U, 0x00U } },
    {  5U, CIM_NVM_REC_ID_07, { 0U, 1U,  8U, 0x1342U, 0x0F3U, 0x0F3U, 0x134AU, 0x04A1U, 0x00U } },
    {  6U, CIM_NVM_REC_ID_08, { 1U, 1U, 35U, 0x134CU, 0x0FDU, 0x122U, 0x136FU, 0x04A1U, 0x00U } },
    {  7U, CIM_NVM_REC_ID_09, { 0U, 1U, 23U, 0x1371U, 0x147U, 0x147U, 0x1388U, 0x04A1U, 0x00U } },
    {  8U, CIM_NVM_REC_ID_0A, { 0U, 2U, 20U, 0x138AU, 0x160U, 0x160U, 0x139EU, 0x04A1U, 0x02U } },
    {  9U, CIM_NVM_REC_ID_0B, { 1U, 1U, 20U, 0x13A0U, 0x176U, 0x18CU, 0x13B4U, 0x04A1U, 0x00U } },
    { 10U, CIM_NVM_REC_ID_0C, { 1U, 1U,  5U, 0x13B6U, 0x1A2U, 0x1A9U, 0x13BBU, 0x04A1U, 0x00U } },
    { 11U, CIM_NVM_REC_ID_0D, { 0U, 2U,  6U, 0x13BDU, 0x1B0U, 0x1B0U, 0x13C3U, 0x04A1U, 0x03U } },
    { 12U, CIM_NVM_REC_ID_0E, { 0U, 0U,  5U, 0x13C5U, 0x1B8U, 0x1B8U, 0x13CAU, 0x04D6U, 0x00U } },
    { 13U, CIM_NVM_REC_ID_0F, { 1U, 1U,  5U, 0x13CCU, 0x1BFU, 0x1C6U, 0x13D1U, 0x04A1U, 0x00U } },
    { 14U, CIM_NVM_REC_ID_12, { 0U, 1U, 12U, 0x13D3U, 0x1E5U, 0x1E5U, 0x13DFU, 0x04A1U, 0x00U } },
    { 15U, CIM_NVM_REC_ID_13, { 1U, 0U,  4U, 0x13E1U, 0x1F3U, 0x1F9U, 0x13E5U, 0x04DBU, 0x00U } },
};

static inline uint16_t cim_read_le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8U));
}

static inline void cim_write_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8U) & 0xFFU);
}

static inline uint16_t cim_read_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8U) | (uint16_t)p[1]);
}

static inline void cim_write_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)((v >> 8U) & 0xFFU);
    p[1] = (uint8_t)(v & 0xFFU);
}

/* ========================================================================== */
/* CRC-16/MCRF4XX, IEEE CRC-32 & Cyclic 32-Byte XOR                           */
/* ========================================================================== */

uint16_t cim_nvm_crc16_mcrf4xx(const uint8_t *data, size_t len) {
    uint16_t crc = CIM_NVM_CRC16_INIT;
    size_t i;
    int bit;
    if (!data && len > 0U) {
        return crc;
    }
    for (i = 0U; i < len; ++i) {
        crc ^= (uint16_t)data[i];
        for (bit = 0; bit < 8; ++bit) {
            if ((crc & 1U) != 0U) {
                crc = (uint16_t)((crc >> 1U) ^ CIM_NVM_CRC16_POLY_REFL);
            } else {
                crc = (uint16_t)(crc >> 1U);
            }
        }
    }
    return crc;
}

uint32_t cim_nvm_crc32_ieee(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFUL;
    size_t i;
    int bit;
    if (!data && len > 0U) {
        return 0UL;
    }
    for (i = 0U; i < len; ++i) {
        crc ^= (uint32_t)data[i];
        for (bit = 0; bit < 8; ++bit) {
            if ((crc & 1UL) != 0UL) {
                crc = (crc >> 1U) ^ 0xEDB88320UL;
            } else {
                crc >>= 1U;
            }
        }
    }
    return ~crc;
}

void cim_nvm_xor_apply_cyclic(const uint8_t in512[CIM_EEPROM_TOTAL_BYTES],
                              const uint8_t xor32[CIM_BOOTROM_XOR_MASK_LEN],
                              uint8_t out512[CIM_EEPROM_TOTAL_BYTES]) {
    size_t i;
    if (!in512 || !xor32 || !out512) {
        return;
    }
    for (i = 0U; i < CIM_EEPROM_TOTAL_BYTES; ++i) {
        out512[i] = (uint8_t)(in512[i] ^ xor32[i & 0x1FU]);
    }
}

const cim_nvm_slot_entry_t *cim_nvm_find_slot_by_rec_id(uint8_t rec_id) {
    size_t i;
    for (i = 0U; i < CIM_NVM_MANAGED_SLOT_COUNT; ++i) {
        if (g_cim_nvm_slots[i].rec_id == rec_id) {
            return &g_cim_nvm_slots[i];
        }
    }
    return NULL;
}

/* ========================================================================== */
/* CAN 0x646 80-Frame EEPROM + 0x0FC004 XOR Burst Collector                   */
/* ========================================================================== */

void cim_nvm_burst_reset(cim_nvm_burst_collector_t *c) {
    if (!c) {
        return;
    }
    memset(c, 0, sizeof(*c));
}

void cim_nvm_burst_feed_646(cim_nvm_burst_collector_t *c, const uint8_t data[8], uint8_t dlc) {
    uint8_t seq;
    if (!c || !data || dlc < 8U) {
        return;
    }
    c->rx_frame_count++;
    seq = data[0];

    /* Trailer frame: [0xFF, 0xEE, ee_lo, ee_hi, xor_lo, xor_hi, 0x93, 0x66] */
    if (seq == 0xFFU && data[1] == 0xEEU && data[6] == 0x93U && data[7] == 0x66U) {
        c->exp_ee_crc16  = cim_read_le16(&data[2]);
        c->exp_xor_crc16 = cim_read_le16(&data[4]);
        c->trailer_seen  = true;
        return;
    }

    if (seq < CIM_NVM_BURST_EE_FRAMES) {
        if (c->ee_seen[seq] == 0U) {
            c->ee_seen[seq] = 1U;
            c->ee_seen_count++;
        }
        memcpy(c->ee_frames[seq], &data[1], 7U);
        return;
    }

    if (seq >= CIM_NVM_BURST_XOR_BASE_SEQ &&
        seq < (uint8_t)(CIM_NVM_BURST_XOR_BASE_SEQ + CIM_NVM_BURST_XOR_FRAMES)) {
        const uint8_t xidx = (uint8_t)(seq - CIM_NVM_BURST_XOR_BASE_SEQ);
        if (c->xor_seen[xidx] == 0U) {
            c->xor_seen[xidx] = 1U;
            c->xor_seen_count++;
        }
        memcpy(c->xor_frames[xidx], &data[1], 7U);
    }
}

bool cim_nvm_burst_is_complete(const cim_nvm_burst_collector_t *c) {
    if (!c) {
        return false;
    }
    return c->trailer_seen &&
           (c->ee_seen_count == CIM_NVM_BURST_EE_FRAMES) &&
           (c->xor_seen_count == CIM_NVM_BURST_XOR_FRAMES);
}

int cim_nvm_burst_finalize(const cim_nvm_burst_collector_t *c,
                           uint8_t raw_out512[CIM_EEPROM_TOTAL_BYTES],
                           uint8_t xor_out32[CIM_BOOTROM_XOR_MASK_LEN],
                           uint8_t unmasked_out512[CIM_EEPROM_TOTAL_BYTES]) {
    size_t i;
    size_t out_off;
    uint16_t calc_ee_crc;
    uint16_t calc_xor_crc;

    if (!c || !raw_out512 || !xor_out32 || !unmasked_out512) {
        return CIM_BURST_ERR_ARG;
    }
    if (!c->trailer_seen) {
        return CIM_BURST_ERR_NO_TRAILER;
    }
    for (i = 0U; i < CIM_NVM_BURST_EE_FRAMES; ++i) {
        if (c->ee_seen[i] == 0U) {
            return CIM_BURST_ERR_MISSING_EE_FRAME;
        }
    }
    for (i = 0U; i < CIM_NVM_BURST_XOR_FRAMES; ++i) {
        if (c->xor_seen[i] == 0U) {
            return CIM_BURST_ERR_MISSING_XOR_FRAME;
        }
    }

    out_off = 0U;
    for (i = 0U; i < CIM_NVM_BURST_EE_FRAMES && out_off < CIM_EEPROM_TOTAL_BYTES; ++i) {
        const size_t rem = CIM_EEPROM_TOTAL_BYTES - out_off;
        const size_t n   = (rem < 7U) ? rem : 7U;
        memcpy(&raw_out512[out_off], c->ee_frames[i], n);
        out_off += n;
    }

    out_off = 0U;
    for (i = 0U; i < CIM_NVM_BURST_XOR_FRAMES && out_off < CIM_BOOTROM_XOR_MASK_LEN; ++i) {
        const size_t rem = CIM_BOOTROM_XOR_MASK_LEN - out_off;
        const size_t n   = (rem < 7U) ? rem : 7U;
        memcpy(&xor_out32[out_off], c->xor_frames[i], n);
        out_off += n;
    }

    calc_ee_crc  = cim_nvm_crc16_mcrf4xx(raw_out512, CIM_EEPROM_TOTAL_BYTES);
    calc_xor_crc = cim_nvm_crc16_mcrf4xx(xor_out32, CIM_BOOTROM_XOR_MASK_LEN);
    if (calc_ee_crc != c->exp_ee_crc16) {
        return CIM_BURST_ERR_EE_CRC_MISMATCH;
    }
    if (calc_xor_crc != c->exp_xor_crc16) {
        return CIM_BURST_ERR_XOR_CRC_MISMATCH;
    }

    cim_nvm_xor_apply_cyclic(raw_out512, xor_out32, unmasked_out512);
    return CIM_BURST_OK;
}

/* ========================================================================== */
/* 16-Slot NVM Validation, Opaque Record Read/Write & Repack                  */
/* ========================================================================== */

void cim_nvm_validate_unmasked(const uint8_t unmasked512[CIM_EEPROM_TOTAL_BYTES],
                               cim_nvm_validation_t *out) {
    size_t i;
    if (!unmasked512 || !out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->total_crc_copies = 24U;

    for (i = 0U; i < CIM_NVM_MANAGED_SLOT_COUNT; ++i) {
        const cim_nvm_slot_entry_t *e = &g_cim_nvm_slots[i];
        const cim_nvm_rom_desc_t   *d = &e->desc;
        cim_nvm_slot_status_t      *s = &out->slots[i];
        const uint16_t p0 = d->eeprom_primary_offset;
        const uint8_t  L  = d->payload_len;

        s->slot              = e->slot;
        s->rec_id            = e->rec_id;
        s->payload_len       = L;
        s->flags             = d->flags;
        s->prim_offset       = p0;
        s->mirr_offset       = d->eeprom_mirror_offset;
        s->has_mirror        = (d->mirror_mode == 1U);
        s->bypasses_boot_crc = ((d->flags & CIM_NVM_FLAG_BYPASS_BOOT_CRC) != 0U);

        s->prim_stored_crc = cim_read_le16(&unmasked512[p0 + L]);
        s->prim_calc_crc   = cim_nvm_crc16_mcrf4xx(&unmasked512[p0], L);
        s->prim_crc_ok     = (s->prim_stored_crc == s->prim_calc_crc);
        if (s->prim_crc_ok || s->bypasses_boot_crc) {
            out->valid_crc_copies++;
        }

        if (s->has_mirror) {
            const uint16_t m0 = d->eeprom_mirror_offset;
            s->mirr_stored_crc = cim_read_le16(&unmasked512[m0 + L]);
            s->mirr_calc_crc   = cim_nvm_crc16_mcrf4xx(&unmasked512[m0], L);
            s->mirr_crc_ok     = (s->mirr_stored_crc == s->mirr_calc_crc);
            s->mirror_equal    = (memcmp(&unmasked512[p0], &unmasked512[m0], (size_t)L + 2U) == 0);
            if (s->mirr_crc_ok) {
                out->valid_crc_copies++;
            }
        } else {
            s->mirr_stored_crc = s->prim_stored_crc;
            s->mirr_calc_crc   = s->prim_calc_crc;
            s->mirr_crc_ok     = s->prim_crc_ok;
            s->mirror_equal    = true;
        }

        s->is_virgin_0321 = (e->rec_id == CIM_NVM_REC_ID_13) &&
                            (s->prim_calc_crc == CIM_NVM_VIRGIN_4ZERO_CRC16) &&
                            (s->mirr_calc_crc == CIM_NVM_VIRGIN_4ZERO_CRC16);

        if (s->bypasses_boot_crc) {
            s->healthy = true;
        } else if (s->has_mirror) {
            s->healthy = (s->prim_crc_ok && s->mirr_crc_ok && s->mirror_equal);
        } else {
            s->healthy = s->prim_crc_ok;
        }

        if (s->healthy) {
            out->healthy_slots++;
        }
    }
}

bool cim_nvm_read_record(const uint8_t unmasked512[CIM_EEPROM_TOTAL_BYTES],
                         uint8_t rec_id,
                         uint8_t *out_payload,
                         uint8_t max_len,
                         uint8_t *out_actual_len) {
    const cim_nvm_slot_entry_t *e;
    uint16_t p0;
    uint8_t L;
    bool prim_ok;
    uint16_t src_off;

    if (!unmasked512) {
        return false;
    }
    e = cim_nvm_find_slot_by_rec_id(rec_id);
    if (!e) {
        return false;
    }
    L = e->desc.payload_len;
    if (out_actual_len) {
        *out_actual_len = L;
    }
    if (!out_payload || max_len < L) {
        return false;
    }

    p0 = e->desc.eeprom_primary_offset;
    prim_ok = ((e->desc.flags & CIM_NVM_FLAG_BYPASS_BOOT_CRC) != 0U) ||
              (cim_read_le16(&unmasked512[p0 + L]) == cim_nvm_crc16_mcrf4xx(&unmasked512[p0], L));
    src_off = p0;
    if (!prim_ok && e->desc.mirror_mode == 1U) {
        const uint16_t m0 = e->desc.eeprom_mirror_offset;
        if (cim_read_le16(&unmasked512[m0 + L]) == cim_nvm_crc16_mcrf4xx(&unmasked512[m0], L)) {
            src_off = m0;
        }
    }
    memcpy(out_payload, &unmasked512[src_off], L);
    return true;
}

bool cim_nvm_write_record(uint8_t unmasked512[CIM_EEPROM_TOTAL_BYTES],
                          uint8_t rec_id,
                          const uint8_t *payload,
                          uint8_t payload_len) {
    const cim_nvm_slot_entry_t *e;
    uint16_t p0;
    uint8_t L;
    uint16_t crc;

    if (!unmasked512 || !payload) {
        return false;
    }
    e = cim_nvm_find_slot_by_rec_id(rec_id);
    if (!e) {
        return false;
    }
    L = e->desc.payload_len;
    if (payload_len != L) {
        return false;
    }

    p0  = e->desc.eeprom_primary_offset;
    crc = cim_nvm_crc16_mcrf4xx(payload, L);
    memcpy(&unmasked512[p0], payload, L);
    cim_write_le16(&unmasked512[p0 + L], crc);

    if (e->desc.mirror_mode == 1U) {
        const uint16_t m0 = e->desc.eeprom_mirror_offset;
        memcpy(&unmasked512[m0], payload, L);
        cim_write_le16(&unmasked512[m0 + L], crc);
    }
    return true;
}

uint16_t cim_nvm_repack_image(uint8_t edited_unmasked512[CIM_EEPROM_TOTAL_BYTES],
                              const uint8_t xor32[CIM_BOOTROM_XOR_MASK_LEN],
                              const uint8_t *optional_baseline_unmasked512,
                              bool heal_from_valid_mirror,
                              uint8_t out_raw512[CIM_EEPROM_TOTAL_BYTES]) {
    size_t i;
    uint16_t changed_bytes = 0U;

    if (!edited_unmasked512 || !xor32 || !out_raw512) {
        return 0U;
    }

    for (i = 0U; i < CIM_NVM_MANAGED_SLOT_COUNT; ++i) {
        const cim_nvm_rom_desc_t *d = &g_cim_nvm_slots[i].desc;
        const uint16_t p0 = d->eeprom_primary_offset;
        const uint8_t  L  = d->payload_len;
        const bool     has_mirror = (d->mirror_mode == 1U);
        const bool     bypass_crc = ((d->flags & CIM_NVM_FLAG_BYPASS_BOOT_CRC) != 0U);
        uint16_t old_prim_crc = cim_read_le16(&edited_unmasked512[p0 + L]);
        uint16_t new_prim_crc = cim_nvm_crc16_mcrf4xx(&edited_unmasked512[p0], L);
        bool update_prim_crc;

        if (has_mirror) {
            const uint16_t m0 = d->eeprom_mirror_offset;
            const uint16_t old_mirr_crc = cim_read_le16(&edited_unmasked512[m0 + L]);
            const uint16_t calc_mirr_crc = cim_nvm_crc16_mcrf4xx(&edited_unmasked512[m0], L);

            if (optional_baseline_unmasked512 != NULL) {
                const bool prim_changed = (memcmp(&edited_unmasked512[p0], &optional_baseline_unmasked512[p0], L) != 0);
                const bool mirr_changed = (memcmp(&edited_unmasked512[m0], &optional_baseline_unmasked512[m0], L) != 0);
                if (mirr_changed && !prim_changed) {
                    memcpy(&edited_unmasked512[p0], &edited_unmasked512[m0], L);
                    new_prim_crc = calc_mirr_crc;
                } else if (!prim_changed && !mirr_changed && heal_from_valid_mirror &&
                           (old_prim_crc != new_prim_crc) && (old_mirr_crc == calc_mirr_crc)) {
                    memcpy(&edited_unmasked512[p0], &edited_unmasked512[m0], L);
                    new_prim_crc = calc_mirr_crc;
                }
            } else if (heal_from_valid_mirror &&
                       (old_prim_crc != new_prim_crc) &&
                       (old_mirr_crc == calc_mirr_crc)) {
                memcpy(&edited_unmasked512[p0], &edited_unmasked512[m0], L);
                new_prim_crc = calc_mirr_crc;
            }
        }

        update_prim_crc = (old_prim_crc != new_prim_crc);
        if (bypass_crc && optional_baseline_unmasked512 != NULL) {
            if (memcmp(&edited_unmasked512[p0], &optional_baseline_unmasked512[p0], (size_t)L + 2U) == 0) {
                update_prim_crc = false;
            }
        }
        if (update_prim_crc) {
            cim_write_le16(&edited_unmasked512[p0 + L], new_prim_crc);
        }

        if (has_mirror) {
            const uint16_t m0 = d->eeprom_mirror_offset;
            memcpy(&edited_unmasked512[m0], &edited_unmasked512[p0], (size_t)L + 2U);
        }
    }

    cim_nvm_xor_apply_cyclic(edited_unmasked512, xor32, out_raw512);

    if (optional_baseline_unmasked512 != NULL) {
        for (i = 0U; i < CIM_EEPROM_TOTAL_BYTES; ++i) {
            const uint8_t base_raw = (uint8_t)(optional_baseline_unmasked512[i] ^ xor32[i & 0x1FU]);
            if (out_raw512[i] != base_raw) {
                changed_bytes++;
            }
        }
    } else {
        changed_bytes = CIM_EEPROM_TOTAL_BYTES;
    }
    return changed_bytes;
}

/* ========================================================================== */
/* CAN 0x646 Windowed Far-Flash Burst Collector (flash_read_loader.bin)       */
/* ========================================================================== */

void cim_flash_win_reset(cim_flash_win_collector_t *c,
                         uint16_t expected_len,
                         uint8_t expected_seq_tag) {
    if (!c) {
        return;
    }
    memset(c, 0, sizeof(*c));
    if (expected_len > CIM_FLASH_WIN_MAX_BYTES) {
        expected_len = CIM_FLASH_WIN_MAX_BYTES;
    }
    c->expected_len     = expected_len;
    c->expected_frames  = (uint8_t)((expected_len + 6U) / 7U);
    c->expected_seq_tag = expected_seq_tag;
}

void cim_flash_win_feed_646(cim_flash_win_collector_t *c,
                            const uint8_t data[8],
                            uint8_t dlc) {
    uint8_t seq;
    if (!c || !data || dlc < 8U) {
        return;
    }
    c->rx_frame_count++;
    seq = data[0];

    /* Trailer: [0xFF, 0xFA, seq_tag, (len >> 8), crc_lo, crc_hi, 0x12, 0x84] */
    if (seq == 0xFFU && data[1] == 0xFAU && data[6] == 0x12U && data[7] == 0x84U) {
        c->trailer_seq_tag = data[2];
        c->trailer_len_hi  = data[3];
        c->exp_win_crc16   = cim_read_le16(&data[4]);
        c->trailer_seen    = true;
        return;
    }

    if (seq < c->expected_frames) {
        if (c->seen[seq] == 0U) {
            c->seen[seq] = 1U;
            c->seen_count++;
        }
        memcpy(c->frames[seq], &data[1], 7U);
    }
}

bool cim_flash_win_is_complete(const cim_flash_win_collector_t *c) {
    if (!c || c->expected_frames == 0U) {
        return false;
    }
    return c->trailer_seen && (c->seen_count == c->expected_frames);
}

int cim_flash_win_finalize(const cim_flash_win_collector_t *c,
                           uint8_t *dst_out,
                           uint16_t *out_calc_crc16) {
    uint8_t i;
    size_t out_off;
    uint16_t calc_crc;

    if (!c || !dst_out || c->expected_len == 0U || c->expected_len > CIM_FLASH_WIN_MAX_BYTES) {
        return CIM_BURST_ERR_ARG;
    }
    if (!c->trailer_seen) {
        return CIM_BURST_ERR_NO_TRAILER;
    }
    if (c->trailer_seq_tag != c->expected_seq_tag ||
        c->trailer_len_hi != (uint8_t)(c->expected_len >> 8U)) {
        return CIM_BURST_ERR_TAG_MISMATCH;
    }
    for (i = 0U; i < c->expected_frames; ++i) {
        if (c->seen[i] == 0U) {
            return CIM_BURST_ERR_MISSING_WIN_FRAME;
        }
    }

    out_off = 0U;
    for (i = 0U; i < c->expected_frames && out_off < c->expected_len; ++i) {
        const size_t rem = (size_t)c->expected_len - out_off;
        const size_t n   = (rem < 7U) ? rem : 7U;
        memcpy(&dst_out[out_off], c->frames[i], n);
        out_off += n;
    }

    calc_crc = cim_nvm_crc16_mcrf4xx(dst_out, c->expected_len);
    if (out_calc_crc16) {
        *out_calc_crc16 = calc_crc;
    }
    if (calc_crc != c->exp_win_crc16) {
        return CIM_BURST_ERR_WIN_CRC_MISMATCH;
    }
    return CIM_BURST_OK;
}

/* ========================================================================== */
/* 3-Bank CIM_3BANK_MCRF4XX & Data-Neutral Patch Hunk Engine                  */
/* ========================================================================== */

bool cim_fw_verify_3bank_crc(const uint8_t *app_buf,
                             size_t app_len,
                             uint16_t out_stored_be[3],
                             uint16_t out_calc_be[3]) {
    uint16_t s[3];
    uint16_t c[3];

    if (!app_buf || app_len != CIM_APP_FLASH_SIZE_BYTES) {
        return false;
    }
    s[0] = cim_read_be16(&app_buf[0]);
    s[1] = cim_read_be16(&app_buf[2]);
    s[2] = cim_read_be16(&app_buf[4]);

    /* Exact bank boundaries from cim_3bank_crc_ref.txt:
     *   Bank 1: 0x0D0006..0x0DFFFF (file 0x00006..0x0FFFF)
     *   Bank 2: 0x0E0000..0x0EFFFF (file 0x10000..0x1FFFF)
     *   Bank 3: 0x0F0000..0x0FBDFF (file 0x20000..0x2BDFF)
     */
    c[0] = cim_nvm_crc16_mcrf4xx(&app_buf[0x00006U], 0x10000U - 0x00006U);
    c[1] = cim_nvm_crc16_mcrf4xx(&app_buf[0x10000U], 0x20000U - 0x10000U);
    c[2] = cim_nvm_crc16_mcrf4xx(&app_buf[0x20000U], 0x2BE00U - 0x20000U);

    if (out_stored_be) {
        out_stored_be[0] = s[0];
        out_stored_be[1] = s[1];
        out_stored_be[2] = s[2];
    }
    if (out_calc_be) {
        out_calc_be[0] = c[0];
        out_calc_be[1] = c[1];
        out_calc_be[2] = c[2];
    }
    return (s[0] == c[0]) && (s[1] == c[1]) && (s[2] == c[2]);
}

bool cim_fw_update_3bank_crc(uint8_t *app_buf,
                             size_t app_len,
                             uint16_t out_crc_be[3]) {
    uint16_t c[3];
    if (!app_buf || app_len != CIM_APP_FLASH_SIZE_BYTES) {
        return false;
    }
    c[0] = cim_nvm_crc16_mcrf4xx(&app_buf[0x00006U], 0x10000U - 0x00006U);
    c[1] = cim_nvm_crc16_mcrf4xx(&app_buf[0x10000U], 0x20000U - 0x10000U);
    c[2] = cim_nvm_crc16_mcrf4xx(&app_buf[0x20000U], 0x2BE00U - 0x20000U);

    cim_write_be16(&app_buf[0], c[0]);
    cim_write_be16(&app_buf[2], c[1]);
    cim_write_be16(&app_buf[4], c[2]);

    if (out_crc_be) {
        out_crc_be[0] = c[0];
        out_crc_be[1] = c[1];
        out_crc_be[2] = c[2];
    }
    return true;
}

cim_fw_patch_state_t cim_fw_detect_hunk_state(const uint8_t *app_buf,
                                              size_t app_len,
                                              const cim_fw_patch_hunk_t *hunks,
                                              size_t hunk_count,
                                              size_t *out_bad_hunk_idx) {
    size_t i;
    bool all_stock = true;
    bool all_mod   = true;

    if (out_bad_hunk_idx) {
        *out_bad_hunk_idx = 0U;
    }
    if (!app_buf || app_len != CIM_APP_FLASH_SIZE_BYTES || !hunks || hunk_count == 0U) {
        return CIM_FW_STATE_UNKNOWN;
    }

    for (i = 0U; i < hunk_count; ++i) {
        const cim_fw_patch_hunk_t *h = &hunks[i];
        bool is_stock;
        bool is_mod;
        if (h->length == 0U ||
            (size_t)h->file_offset + (size_t)h->length > app_len ||
            !h->stock_bytes || !h->mod_bytes) {
            if (out_bad_hunk_idx) {
                *out_bad_hunk_idx = i;
            }
            return CIM_FW_STATE_UNKNOWN;
        }
        is_stock = (memcmp(&app_buf[h->file_offset], h->stock_bytes, h->length) == 0);
        is_mod   = (memcmp(&app_buf[h->file_offset], h->mod_bytes,   h->length) == 0);
        if (!is_stock) {
            all_stock = false;
        }
        if (!is_mod) {
            all_mod = false;
        }
        if (!is_stock && !is_mod) {
            if (out_bad_hunk_idx) {
                *out_bad_hunk_idx = i;
            }
            return CIM_FW_STATE_UNKNOWN;
        }
    }

    if (all_stock) {
        return CIM_FW_STATE_STOCK;
    }
    if (all_mod) {
        return CIM_FW_STATE_MODIFIED;
    }
    if (out_bad_hunk_idx) {
        *out_bad_hunk_idx = 0U;
    }
    return CIM_FW_STATE_UNKNOWN;
}

bool cim_fw_apply_hunks(uint8_t *app_buf,
                        size_t app_len,
                        const cim_fw_patch_hunk_t *hunks,
                        size_t hunk_count,
                        bool apply_mod,
                        uint16_t out_new_bank_crcs[3]) {
    size_t i;
    uint16_t stored[3];
    uint16_t calc[3];

    if (!app_buf || app_len != CIM_APP_FLASH_SIZE_BYTES || !hunks || hunk_count == 0U) {
        return false;
    }
    for (i = 0U; i < hunk_count; ++i) {
        const cim_fw_patch_hunk_t *h = &hunks[i];
        const uint8_t *src = apply_mod ? h->mod_bytes : h->stock_bytes;
        if (h->length == 0U ||
            (size_t)h->file_offset + (size_t)h->length > app_len ||
            !src) {
            return false;
        }
        memcpy(&app_buf[h->file_offset], src, h->length);
    }

    if (!cim_fw_update_3bank_crc(app_buf, app_len, out_new_bank_crcs)) {
        return false;
    }
    return cim_fw_verify_3bank_crc(app_buf, app_len, stored, calc);
}
