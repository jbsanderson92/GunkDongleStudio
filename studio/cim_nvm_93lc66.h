/**
 * @file cim_nvm_93lc66.h
 * @brief Data-neutral 93LC66A (512 B) + 0x0FC004 (32 B XOR) codec, CAN 0x646 burst
 *        collectors, 16-slot Primary + Mirror CRC-16/MCRF4XX validator/repacker,
 *        and 3-bank CIM_3BANK_MCRF4XX flash integrity helpers for ESP32-P4.
 *
 * Data-Neutral Rule:
 *   All 93LC66A NVM record payloads (rec_01..rec_13) and app.bin calibration hunks
 *   are processed strictly as opaque uint8_t[] byte arrays with CRC-16/MCRF4XX checks.
 */

#ifndef CIM_NVM_93LC66_H
#define CIM_NVM_93LC66_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "gunk_cim_nvm_map.h"
#include "cim_12842079_cal_patch.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ========================================================================== */
/* 1. Constants                                                               */
/* ========================================================================== */

#define CIM_CAN_BURST_ID                 (0x646U)
#define CIM_NVM_BURST_EE_FRAMES          (74U)    /* seq 0x00..0x49 (73*7 + 1 = 512 B) */
#define CIM_NVM_BURST_XOR_BASE_SEQ       (0x4AU)
#define CIM_NVM_BURST_XOR_FRAMES         (5U)     /* seq 0x4A..0x4E (4*7 + 4 = 32 B)   */
#define CIM_NVM_BURST_TOTAL_FRAMES       (80U)    /* 74 EE + 5 XOR + 1 trailer         */

#define CIM_NVM_SNAPSHOT_TOTAL_BYTES     (544U)   /* raw512 (512 B) + xor32 (32 B)     */

#define CIM_FLASH_WIN_MAX_BYTES          (1024U)
#define CIM_FLASH_WIN_MAX_FRAMES         (147U)   /* ceil(1024 / 7) = 147 (0x00..0x92) */

/* Burst / Window finalize status codes */
#define CIM_BURST_OK                     (0)
#define CIM_BURST_ERR_ARG                (-1)
#define CIM_BURST_ERR_NO_TRAILER         (-2)
#define CIM_BURST_ERR_MISSING_EE_FRAME   (-3)
#define CIM_BURST_ERR_MISSING_XOR_FRAME  (-4)
#define CIM_BURST_ERR_EE_CRC_MISMATCH    (-5)
#define CIM_BURST_ERR_XOR_CRC_MISMATCH   (-6)
#define CIM_BURST_ERR_TAG_MISMATCH       (-7)
#define CIM_BURST_ERR_MISSING_WIN_FRAME  (-8)
#define CIM_BURST_ERR_WIN_CRC_MISMATCH   (-9)

/* ========================================================================== */
/* 2. Master 16-Slot Descriptor Table & Validation Types                      */
/* ========================================================================== */

typedef struct {
    uint8_t            slot;
    uint8_t            rec_id;
    cim_nvm_rom_desc_t desc;
} cim_nvm_slot_entry_t;

extern const cim_nvm_slot_entry_t g_cim_nvm_slots[CIM_NVM_MANAGED_SLOT_COUNT];

typedef struct {
    uint8_t  slot;
    uint8_t  rec_id;
    uint8_t  payload_len;
    uint8_t  flags;
    uint16_t prim_offset;
    uint16_t mirr_offset;
    bool     has_mirror;
    bool     bypasses_boot_crc;
    uint16_t prim_stored_crc;
    uint16_t prim_calc_crc;
    bool     prim_crc_ok;
    uint16_t mirr_stored_crc;
    uint16_t mirr_calc_crc;
    bool     mirr_crc_ok;
    bool     mirror_equal;
    bool     is_virgin_0321;
    bool     healthy;
} cim_nvm_slot_status_t;

typedef struct {
    uint8_t               healthy_slots;     /* 0..16 */
    uint8_t               valid_crc_copies;  /* 0..24 */
    uint8_t               total_crc_copies;  /* 24    */
    cim_nvm_slot_status_t slots[CIM_NVM_MANAGED_SLOT_COUNT];
} cim_nvm_validation_t;

/* ========================================================================== */
/* 3. CAN ID 0x646 Stream Collectors (EEPROM 80-Frame & Flash Window)         */
/* ========================================================================== */

typedef struct {
    uint8_t  ee_frames[CIM_NVM_BURST_EE_FRAMES][7];
    uint8_t  ee_seen[CIM_NVM_BURST_EE_FRAMES];
    uint8_t  xor_frames[CIM_NVM_BURST_XOR_FRAMES][7];
    uint8_t  xor_seen[CIM_NVM_BURST_XOR_FRAMES];
    bool     trailer_seen;
    uint16_t exp_ee_crc16;
    uint16_t exp_xor_crc16;
    uint16_t ee_seen_count;
    uint16_t xor_seen_count;
    uint32_t rx_frame_count;
} cim_nvm_burst_collector_t;

typedef struct {
    uint16_t expected_len;
    uint8_t  expected_frames;
    uint8_t  expected_seq_tag;
    uint8_t  frames[CIM_FLASH_WIN_MAX_FRAMES][7];
    uint8_t  seen[CIM_FLASH_WIN_MAX_FRAMES];
    bool     trailer_seen;
    uint8_t  trailer_seq_tag;
    uint8_t  trailer_len_hi;
    uint16_t exp_win_crc16;
    uint16_t seen_count;
    uint32_t rx_frame_count;
} cim_flash_win_collector_t;

/* ========================================================================== */
/* 4. Core Codec, Burst Collector & 16-Slot NVM API                           */
/* ========================================================================== */

uint16_t cim_nvm_crc16_mcrf4xx(const uint8_t *data, size_t len);
uint32_t cim_nvm_crc32_ieee(const uint8_t *data, size_t len);

void cim_nvm_xor_apply_cyclic(const uint8_t in512[CIM_EEPROM_TOTAL_BYTES],
                              const uint8_t xor32[CIM_BOOTROM_XOR_MASK_LEN],
                              uint8_t out512[CIM_EEPROM_TOTAL_BYTES]);

const cim_nvm_slot_entry_t *cim_nvm_find_slot_by_rec_id(uint8_t rec_id);

void cim_nvm_burst_reset(cim_nvm_burst_collector_t *c);
void cim_nvm_burst_feed_646(cim_nvm_burst_collector_t *c, const uint8_t data[8], uint8_t dlc);
bool cim_nvm_burst_is_complete(const cim_nvm_burst_collector_t *c);
int  cim_nvm_burst_finalize(const cim_nvm_burst_collector_t *c,
                            uint8_t raw_out512[CIM_EEPROM_TOTAL_BYTES],
                            uint8_t xor_out32[CIM_BOOTROM_XOR_MASK_LEN],
                            uint8_t unmasked_out512[CIM_EEPROM_TOTAL_BYTES]);

void cim_nvm_validate_unmasked(const uint8_t unmasked512[CIM_EEPROM_TOTAL_BYTES],
                               cim_nvm_validation_t *out);

bool cim_nvm_read_record(const uint8_t unmasked512[CIM_EEPROM_TOTAL_BYTES],
                         uint8_t rec_id,
                         uint8_t *out_payload,
                         uint8_t max_len,
                         uint8_t *out_actual_len);

bool cim_nvm_write_record(uint8_t unmasked512[CIM_EEPROM_TOTAL_BYTES],
                          uint8_t rec_id,
                          const uint8_t *payload,
                          uint8_t payload_len);

uint16_t cim_nvm_repack_image(uint8_t edited_unmasked512[CIM_EEPROM_TOTAL_BYTES],
                              const uint8_t xor32[CIM_BOOTROM_XOR_MASK_LEN],
                              const uint8_t *optional_baseline_unmasked512,
                              bool heal_from_valid_mirror,
                              uint8_t out_raw512[CIM_EEPROM_TOTAL_BYTES]);

/* ========================================================================== */
/* 5. Flash Window Collector & 3-Bank CIM_3BANK_MCRF4XX Firmware Patch API    */
/* ========================================================================== */

typedef enum {
    CIM_FW_STATE_UNKNOWN  = 0,
    CIM_FW_STATE_STOCK    = 1,
    CIM_FW_STATE_MODIFIED = 2
} cim_fw_patch_state_t;

void cim_flash_win_reset(cim_flash_win_collector_t *c,
                         uint16_t expected_len,
                         uint8_t expected_seq_tag);

void cim_flash_win_feed_646(cim_flash_win_collector_t *c,
                            const uint8_t data[8],
                            uint8_t dlc);

bool cim_flash_win_is_complete(const cim_flash_win_collector_t *c);

int  cim_flash_win_finalize(const cim_flash_win_collector_t *c,
                            uint8_t *dst_out,
                            uint16_t *out_calc_crc16);

bool cim_fw_verify_3bank_crc(const uint8_t *app_buf,
                             size_t app_len,
                             uint16_t out_stored_be[3],
                             uint16_t out_calc_be[3]);

bool cim_fw_update_3bank_crc(uint8_t *app_buf,
                             size_t app_len,
                             uint16_t out_crc_be[3]);

cim_fw_patch_state_t cim_fw_detect_hunk_state(const uint8_t *app_buf,
                                              size_t app_len,
                                              const cim_fw_patch_hunk_t *hunks,
                                              size_t hunk_count,
                                              size_t *out_bad_hunk_idx);

bool cim_fw_apply_hunks(uint8_t *app_buf,
                        size_t app_len,
                        const cim_fw_patch_hunk_t *hunks,
                        size_t hunk_count,
                        bool apply_mod,
                        uint16_t out_new_bank_crcs[3]);

#ifdef __cplusplus
}
#endif

#endif /* CIM_NVM_93LC66_H */
