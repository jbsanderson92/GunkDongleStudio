/**
 * @file gunk_cim_nvm_map.h
 * @brief Clean-room Renesas M16C/60 NVM (93LC66A Microwire EEPROM) driver API,
 *        ROM descriptor layout, and SRAM shadow buffer map for CIM 12842079AA (app.bin).
 *
 * Data-Neutral Rule: All NVM record payloads are typed strictly as raw opaque
 * uint8_t byte arrays (uint8_t data[N]) followed by their 16-bit Little-Endian
 * CRC-16/MCRF4XX trailer.
 */

#ifndef GUNK_CIM_NVM_MAP_H
#define GUNK_CIM_NVM_MAP_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ========================================================================== */
/* 1. 93LC66A Microwire Physical Layer (GPIO Bit-Bang & Hardware CRC SFRs)    */
/* ========================================================================== */

#define CIM_SFR_P4_ADDR                 (0x03E8U) /* Port 4 Data Register */
#define CIM_SFR_P5_ADDR                 (0x03E9U) /* Port 5 Data Register */
#define CIM_SFR_PD4_ADDR                (0x03EAU) /* Port 4 Direction Register (init 0xBF) */
#define CIM_SFR_PD5_ADDR                (0x03EBU) /* Port 5 Direction Register (init 0x29) */
#define CIM_SFR_PUR_CTRL_ADDR           (0x03FDU) /* Pull-Up Control (bit 3 enabled for P5_7) */

#define CIM_EEPROM_P4_SK_MASK           (0x08U)   /* P4.3: Microwire Serial Clock (SK/CLK), output */
#define CIM_EEPROM_P4_CS_MASK           (0x10U)   /* P4.4: Microwire Chip Select (CS, active HIGH), output */
#define CIM_EEPROM_P4_DI_MASK           (0x20U)   /* P4.5: Microwire Serial Data In (DI/MOSI), output */
#define CIM_EEPROM_P5_DO_MASK           (0x80U)   /* P5.7: Microwire Serial Data Out / Ready-Busy (DO/MISO), input */

#define CIM_EEPROM_TOTAL_BYTES          (512U)    /* 93LC66A: 512 x 8 organization (9-bit byte address 0x000..0x1FF) */
#define CIM_EEPROM_ADDR_BITS            (9U)
#define CIM_EEPROM_EWEN_CMD_BYTE        (0x98U)   /* 12 clocks -> 10011_0000000b (Write Enable) */
#define CIM_EEPROM_EWDS_CMD_BYTE        (0x80U)   /* 12 clocks -> 10000_0000000b (Write Disable) */

/* External BOOT_ROM 32-byte cyclic physical XOR mask table */
#define CIM_BOOTROM_XOR_MASK_ADDR       (0x0FC004UL)
#define CIM_BOOTROM_XOR_MASK_LEN        (32U)

/* M16C/60 Hardware CRC-16/MCRF4XX Peripheral Registers */
#define CIM_SFR_CRCD_ADDR               (0x03BCU) /* 16-bit CRC Data Register (seed = 0xFFFF) */
#define CIM_SFR_CRCIN_ADDR              (0x03BEU) /* 8-bit CRC Input Register (poly 0x1021 / reflected 0x8408) */
#define CIM_NVM_CRC16_INIT              (0xFFFFU)
#define CIM_NVM_CRC16_POLY_REFL         (0x8408U)
#define CIM_NVM_VIRGIN_4ZERO_CRC16      (0x0321U) /* CRC-16/MCRF4XX of {0x00, 0x00, 0x00, 0x00} */

/* ========================================================================== */
/* 2. Master ROM NVM Descriptor Table (0x0D1CB2..0x0D1D91, 16 x 14 Bytes)     */
/* ========================================================================== */

#define CIM_NVM_ROM_DESC_TABLE_ADDR     (0x0D1CB2UL)
#define CIM_NVM_MANAGED_SLOT_COUNT      (16U)
#define CIM_NVM_ROM_DESC_STRIDE         (14U)

/* Descriptor flags (+0x0D) */
#define CIM_NVM_FLAG_ALLOW_MODE3_WRITE  (0x01U)
#define CIM_NVM_FLAG_BYPASS_BOOT_CRC    (0x02U)

#pragma pack(push, 1)
typedef struct {
    uint8_t  mirror_mode;           /* +0x00: 0 = single copy, 1 = mirrored (Primary + Mirror) */
    uint8_t  default_init_mode;     /* +0x01: 0 = copy from default_sram_ptr, 1 = zero-fill, 2 = raw */
    uint8_t  payload_len;           /* +0x02: payload byte length L (total stored size = L + 2) */
    uint16_t sram_shadow_ptr;       /* +0x03: 16-bit SRAM shadow buffer base address */
    uint16_t eeprom_primary_offset; /* +0x05: 9-bit EEPROM primary byte offset */
    uint16_t eeprom_mirror_offset;  /* +0x07: 9-bit EEPROM mirror byte offset */
    uint16_t sram_crc_ptr;          /* +0x09: 16-bit SRAM CRC-16 trailer address (sram_shadow_ptr + L) */
    uint16_t default_sram_ptr;      /* +0x0B: 16-bit .data SRAM default payload pointer */
    uint8_t  flags;                 /* +0x0D: CIM_NVM_FLAG_* bitmask */
} cim_nvm_rom_desc_t;
#pragma pack(pop)

/* Managed NVM Record IDs (stored in g_nvm_slot_rec_id[0..15] at SRAM 0x0490 / ROM 0x0D0076) */
#define CIM_NVM_REC_ID_01               (0x01U) /* Slot  0 */
#define CIM_NVM_REC_ID_03               (0x03U) /* Slot  1 */
#define CIM_NVM_REC_ID_04               (0x04U) /* Slot  2 */
#define CIM_NVM_REC_ID_05               (0x05U) /* Slot  3 */
#define CIM_NVM_REC_ID_06               (0x06U) /* Slot  4 */
#define CIM_NVM_REC_ID_07               (0x07U) /* Slot  5 */
#define CIM_NVM_REC_ID_08               (0x08U) /* Slot  6 */
#define CIM_NVM_REC_ID_09               (0x09U) /* Slot  7 */
#define CIM_NVM_REC_ID_0A               (0x0AU) /* Slot  8 */
#define CIM_NVM_REC_ID_0B               (0x0BU) /* Slot  9 */
#define CIM_NVM_REC_ID_0C               (0x0CU) /* Slot 10 */
#define CIM_NVM_REC_ID_0D               (0x0DU) /* Slot 11 */
#define CIM_NVM_REC_ID_0E               (0x0EU) /* Slot 12 */
#define CIM_NVM_REC_ID_0F               (0x0FU) /* Slot 13 */
#define CIM_NVM_REC_ID_12               (0x12U) /* Slot 14 */
#define CIM_NVM_REC_ID_13               (0x13U) /* Slot 15 */

/* ========================================================================== */
/* 3. Complete 512-Byte (0x000..0x1FF) 93LC66A EEPROM Offset & Length Map     */
/* ========================================================================== */

/* Direct non-table partitions */
#define CIM_EE_DIRECT_HDR_A_OFFSET      (0x000U) /* 4 B: written by 0x0D8632 (0x000..0x003) */
#define CIM_EE_DIRECT_HDR_A_LEN         (4U)
#define CIM_EE_DIRECT_HDR_B_OFFSET      (0x004U) /* 1 B: read by 0x0D8729 (0x004) */
#define CIM_EE_DIRECT_HDR_B_LEN         (1U)
#define CIM_EE_BOOT_RSVD_005_OFFSET     (0x005U) /* 22 B: BOOT_ROM / raw $23/$3B-$76 (0x005..0x01A) */
#define CIM_EE_BOOT_RSVD_005_LEN        (22U)

#define CIM_EE_DIRECT_SUB3X10_BASE      (0x039U) /* 3 x 10 B = 30 B: 0x039..0x056 (0x0D8143/0x0D816F/0x0D8214) */
#define CIM_EE_DIRECT_SUB3X10_STRIDE    (10U)
#define CIM_EE_DIRECT_SUB3X10_COUNT     (3U)

#define CIM_EE_BOOT_RSVD_1CD_OFFSET     (0x1CDU) /* 11 B: BOOT_ROM / raw $23/$3B-$76 (0x1CD..0x1D7) */
#define CIM_EE_BOOT_RSVD_1CD_LEN        (11U)
#define CIM_EE_DIRECT_INFO_1D8_OFFSET   (0x1D8U) /* 13 B: read by 0x0D7C50 (0x1D8..0x1E4) */
#define CIM_EE_DIRECT_INFO_1D8_LEN      (13U)
#define CIM_EE_SPARE_1FF_OFFSET         (0x1FFU) /* 1 B: trailing spare byte */

/* Managed descriptor table EEPROM offsets & payload/total lengths */
#define CIM_EE_REC_01_PRIM_OFFSET       (0x01BU) /* 0x01B..0x038 (28B payload + 2B CRC = 30B) */
#define CIM_EE_REC_01_PAYLOAD_LEN       (28U)

#define CIM_EE_REC_03_PRIM_OFFSET       (0x057U) /* 0x057..0x082 (42B payload + 2B CRC = 44B) */
#define CIM_EE_REC_03_MIRR_OFFSET       (0x083U) /* 0x083..0x0AE */
#define CIM_EE_REC_03_PAYLOAD_LEN       (42U)

#define CIM_EE_REC_04_PRIM_OFFSET       (0x0AFU) /* 0x0AF..0x0B8 (8B payload + 2B CRC = 10B) */
#define CIM_EE_REC_04_MIRR_OFFSET       (0x0B9U) /* 0x0B9..0x0C2 */
#define CIM_EE_REC_04_PAYLOAD_LEN       (8U)

#define CIM_EE_REC_05_PRIM_OFFSET       (0x0C3U) /* 0x0C3..0x0C6 (2B payload + 2B CRC = 4B) */
#define CIM_EE_REC_05_PAYLOAD_LEN       (2U)

#define CIM_EE_REC_06_PRIM_OFFSET       (0x0C7U) /* 0x0C7..0x0DC (20B payload + 2B CRC = 22B) */
#define CIM_EE_REC_06_MIRR_OFFSET       (0x0DDU) /* 0x0DD..0x0F2 */
#define CIM_EE_REC_06_PAYLOAD_LEN       (20U)

#define CIM_EE_REC_07_PRIM_OFFSET       (0x0F3U) /* 0x0F3..0x0FC (8B payload + 2B CRC = 10B) */
#define CIM_EE_REC_07_PAYLOAD_LEN       (8U)

#define CIM_EE_REC_08_PRIM_OFFSET       (0x0FDU) /* 0x0FD..0x121 (35B payload + 2B CRC = 37B) */
#define CIM_EE_REC_08_MIRR_OFFSET       (0x122U) /* 0x122..0x146 */
#define CIM_EE_REC_08_PAYLOAD_LEN       (35U)

#define CIM_EE_REC_09_PRIM_OFFSET       (0x147U) /* 0x147..0x15F (23B payload + 2B CRC = 25B) */
#define CIM_EE_REC_09_PAYLOAD_LEN       (23U)

#define CIM_EE_REC_0A_PRIM_OFFSET       (0x160U) /* 0x160..0x175 (20B payload + 2B trailer = 22B) */
#define CIM_EE_REC_0A_PAYLOAD_LEN       (20U)

#define CIM_EE_REC_0B_PRIM_OFFSET       (0x176U) /* 0x176..0x18B (20B payload + 2B CRC = 22B) */
#define CIM_EE_REC_0B_MIRR_OFFSET       (0x18CU) /* 0x18C..0x1A1 */
#define CIM_EE_REC_0B_PAYLOAD_LEN       (20U)

#define CIM_EE_REC_0C_PRIM_OFFSET       (0x1A2U) /* 0x1A2..0x1A8 (5B payload + 2B CRC = 7B) */
#define CIM_EE_REC_0C_MIRR_OFFSET       (0x1A9U) /* 0x1A9..0x1AF */
#define CIM_EE_REC_0C_PAYLOAD_LEN       (5U)

#define CIM_EE_REC_0D_PRIM_OFFSET       (0x1B0U) /* 0x1B0..0x1B7 (6B payload + 2B trailer = 8B) */
#define CIM_EE_REC_0D_PAYLOAD_LEN       (6U)

#define CIM_EE_REC_0E_PRIM_OFFSET       (0x1B8U) /* 0x1B8..0x1BE (5B payload + 2B CRC = 7B) */
#define CIM_EE_REC_0E_PAYLOAD_LEN       (5U)

#define CIM_EE_REC_0F_PRIM_OFFSET       (0x1BFU) /* 0x1BF..0x1C5 (5B payload + 2B CRC = 7B) */
#define CIM_EE_REC_0F_MIRR_OFFSET       (0x1C6U) /* 0x1C6..0x1CC */
#define CIM_EE_REC_0F_PAYLOAD_LEN       (5U)

#define CIM_EE_REC_12_PRIM_OFFSET       (0x1E5U) /* 0x1E5..0x1F2 (12B payload + 2B CRC = 14B) */
#define CIM_EE_REC_12_PAYLOAD_LEN       (12U)

#define CIM_EE_REC_13_PRIM_OFFSET       (0x1F3U) /* 0x1F3..0x1F8 (4B payload + 2B CRC = 6B) */
#define CIM_EE_REC_13_MIRR_OFFSET       (0x1F9U) /* 0x1F9..0x1FE */
#define CIM_EE_REC_13_PAYLOAD_LEN       (4U)

/* ========================================================================== */
/* 4. SRAM Shadow Buffer Pointers & Data-Neutral Record Structs               */
/* ========================================================================== */

#define CIM_SRAM_NVM_SHADOW_BASE        (0x12D4U) /* Contiguous 275-byte region 0x12D4..0x13E6 */

#define CIM_SRAM_REC_01_ADDR            (0x12D4U) /* CRC16 @ 0x12F0 */
#define CIM_SRAM_REC_03_ADDR            (0x12F2U) /* CRC16 @ 0x131C */
#define CIM_SRAM_REC_04_ADDR            (0x131EU) /* CRC16 @ 0x1326 */
#define CIM_SRAM_REC_05_ADDR            (0x1328U) /* CRC16 @ 0x132A */
#define CIM_SRAM_REC_06_ADDR            (0x132CU) /* CRC16 @ 0x1340 */
#define CIM_SRAM_REC_07_ADDR            (0x1342U) /* CRC16 @ 0x134A */
#define CIM_SRAM_REC_08_ADDR            (0x134CU) /* CRC16 @ 0x136F */
#define CIM_SRAM_REC_09_ADDR            (0x1371U) /* CRC16 @ 0x1388 */
#define CIM_SRAM_REC_0A_ADDR            (0x138AU) /* Trailer @ 0x139E */
#define CIM_SRAM_REC_0B_ADDR            (0x13A0U) /* CRC16 @ 0x13B4 */
#define CIM_SRAM_REC_0C_ADDR            (0x13B6U) /* CRC16 @ 0x13BB */
#define CIM_SRAM_REC_0D_ADDR            (0x13BDU) /* Trailer @ 0x13C3 */
#define CIM_SRAM_REC_0E_ADDR            (0x13C5U) /* CRC16 @ 0x13CA */
#define CIM_SRAM_REC_0F_ADDR            (0x13CCU) /* CRC16 @ 0x13D1 */
#define CIM_SRAM_REC_12_ADDR            (0x13D3U) /* CRC16 @ 0x13DF */
#define CIM_SRAM_REC_13_ADDR            (0x13E1U) /* CRC16 @ 0x13E5 */

/* ROM / .data Default Payload Pointers */
#define CIM_SRAM_DEF_DUMMY_ADDR         (0x04A1U) /* ROM 0x0D0087 (1B)  */
#define CIM_SRAM_DEF_REC_03_ADDR        (0x04A2U) /* ROM 0x0D0088 (42B) */
#define CIM_SRAM_DEF_REC_04_ADDR        (0x04CCU) /* ROM 0x0D00B2 (8B)  */
#define CIM_SRAM_DEF_REC_05_ADDR        (0x04D4U) /* ROM 0x0D00BA (2B)  */
#define CIM_SRAM_DEF_REC_0E_ADDR        (0x04D6U) /* ROM 0x0D00BC (5B)  */
#define CIM_SRAM_DEF_REC_13_ADDR        (0x04DBU) /* ROM 0x0D00C1 (4B)  */

#define CIM_ROM_DEF_REC_03_ADDR         (0x0D0088UL)
#define CIM_ROM_DEF_REC_04_ADDR         (0x0D00B2UL)
#define CIM_ROM_DEF_REC_05_ADDR         (0x0D00BAUL)
#define CIM_ROM_DEF_REC_0E_ADDR         (0x0D00BCUL)
#define CIM_ROM_DEF_REC_13_ADDR         (0x0D00C1UL)

#pragma pack(push, 1)
typedef struct { uint8_t data[28]; uint16_t crc16_le; } cim_nvm_rec_01_t;
typedef struct { uint8_t data[42]; uint16_t crc16_le; } cim_nvm_rec_03_t;
typedef struct { uint8_t data[8];  uint16_t crc16_le; } cim_nvm_rec_04_t;
typedef struct { uint8_t data[2];  uint16_t crc16_le; } cim_nvm_rec_05_t;
typedef struct { uint8_t data[20]; uint16_t crc16_le; } cim_nvm_rec_06_t;
typedef struct { uint8_t data[8];  uint16_t crc16_le; } cim_nvm_rec_07_t;
typedef struct { uint8_t data[35]; uint16_t crc16_le; } cim_nvm_rec_08_t;
typedef struct { uint8_t data[23]; uint16_t crc16_le; } cim_nvm_rec_09_t;
typedef struct { uint8_t data[20]; uint16_t crc16_le; } cim_nvm_rec_0a_t;
typedef struct { uint8_t data[20]; uint16_t crc16_le; } cim_nvm_rec_0b_t;
typedef struct { uint8_t data[5];  uint16_t crc16_le; } cim_nvm_rec_0c_t;
typedef struct { uint8_t data[6];  uint16_t crc16_le; } cim_nvm_rec_0d_t;
typedef struct { uint8_t data[5];  uint16_t crc16_le; } cim_nvm_rec_0e_t;
typedef struct { uint8_t data[5];  uint16_t crc16_le; } cim_nvm_rec_0f_t;
typedef struct { uint8_t data[12]; uint16_t crc16_le; } cim_nvm_rec_12_t;
typedef struct { uint8_t data[4];  uint16_t crc16_le; } cim_nvm_rec_13_t;

typedef struct {
    cim_nvm_rec_01_t rec_01; /* 0x12D4..0x12F1 */
    cim_nvm_rec_03_t rec_03; /* 0x12F2..0x131D */
    cim_nvm_rec_04_t rec_04; /* 0x131E..0x1327 */
    cim_nvm_rec_05_t rec_05; /* 0x1328..0x132B */
    cim_nvm_rec_06_t rec_06; /* 0x132C..0x1341 */
    cim_nvm_rec_07_t rec_07; /* 0x1342..0x134B */
    cim_nvm_rec_08_t rec_08; /* 0x134C..0x1370 */
    cim_nvm_rec_09_t rec_09; /* 0x1371..0x1389 */
    cim_nvm_rec_0a_t rec_0a; /* 0x138A..0x139F */
    cim_nvm_rec_0b_t rec_0b; /* 0x13A0..0x13B5 */
    cim_nvm_rec_0c_t rec_0c; /* 0x13B6..0x13BC */
    cim_nvm_rec_0d_t rec_0d; /* 0x13BD..0x13C4 */
    cim_nvm_rec_0e_t rec_0e; /* 0x13C5..0x13CB */
    cim_nvm_rec_0f_t rec_0f; /* 0x13CC..0x13D2 */
    cim_nvm_rec_12_t rec_12; /* 0x13D3..0x13E0 */
    cim_nvm_rec_13_t rec_13; /* 0x13E1..0x13E6 */
} cim_nvm_sram_map_t;
#pragma pack(pop)

#define CIM_NVM_SRAM                    ((volatile cim_nvm_sram_map_t *)CIM_SRAM_NVM_SHADOW_BASE)

/* ========================================================================== */
/* 5. NVM Manager Dirty-Bit Arrays & Async State Machine SRAM Addresses       */
/* ========================================================================== */

#define CIM_SRAM_NVM_SLOT_REC_ID_ADDR   (0x0490U) /* uint8_t[16] (ROM 0x0D0076) */
#define CIM_SRAM_NVM_VIRGIN_SLOT_ADDR   (0x04A0U) /* uint8_t = 0x0F (ROM 0x0D0086) */
#define CIM_SRAM_NVM_MIRR_DONE_ADDR     (0x04DFU) /* uint8_t */
#define CIM_SRAM_NVM_MGR_STATE_ADDR     (0x0546U) /* uint16_t: 0=scan, 1=start_write, 2=wait_done */

#define CIM_SRAM_NVM_DIRTY_BM_ADDR      (0x0C1BU) /* uint8_t[3]: bit (id&7) in [id>>3] queues flush */
#define CIM_SRAM_NVM_DONE_BM_ADDR       (0x0C1EU) /* uint8_t[3]: bit set on write completion */
#define CIM_SRAM_NVM_ERR_BM_ADDR        (0x0C21U) /* uint8_t[3]: bit set on 3x verify failure */
#define CIM_SRAM_NVM_CRC_FAULT_BM_ADDR  (0x0C24U) /* uint8_t[3]: bit set on boot CRC fallback */
#define CIM_SRAM_NVM_PRIM_OK_BM_ADDR    (0x0C27U) /* uint8_t[3]: bit set when Primary written, Mirror pending */
#define CIM_SRAM_NVM_STAGING_BUF_ADDR   (0x0C2AU) /* uint8_t[48]: atomic write/verify staging buffer */

#define CIM_SRAM_NVM_LOOP_SLOT_ADDR     (0x0C5AU) /* uint8_t */
#define CIM_SRAM_NVM_SCAN_SLOT_ADDR     (0x0C5BU) /* uint8_t */
#define CIM_SRAM_NVM_CURR_RECID_ADDR    (0x0C5CU) /* uint8_t */
#define CIM_SRAM_NVM_ACT_RECID_ADDR     (0x0C5DU) /* uint8_t */
#define CIM_SRAM_NVM_TGT_EE_OFF_ADDR    (0x0C5EU) /* uint16_t */
#define CIM_SRAM_NVM_TGT_LEN_ADDR       (0x0C60U) /* uint8_t */

#define CIM_SRAM_EE_PHYS_STATUS_ADDR    (0x0C62U) /* uint8_t: 0x01=BUSY,0x02=WR_OK,0x04=WR_ERR,0x08=RD_OK,0x10=DO_ERR */
#define CIM_SRAM_EE_SRAM_PTR_ADDR       (0x0C63U) /* uint16_t */
#define CIM_SRAM_EE_ADDR_CUR_ADDR       (0x0C65U) /* uint16_t */
#define CIM_SRAM_EE_REM_LEN_ADDR        (0x0C67U) /* uint16_t */
#define CIM_SRAM_EE_RETRY_CNT_ADDR      (0x0C69U) /* uint8_t (init 3) */
#define CIM_SRAM_EE_ASYNC_STATE_ADDR    (0x0C6AU) /* uint8_t: 0=idle, 1=wr_next, 2=poll_verify, 3=rd_chunk6 */
#define CIM_SRAM_EE_RD_CHUNK_ADDR       (0x0C6BU) /* uint8_t (max 6) */
#define CIM_SRAM_EE_WAIT_TIMER_ADDR     (0x0F37U) /* uint8_t (init 3 ticks) */

#define CIM_EE_STATUS_BUSY              (0x01U)
#define CIM_EE_STATUS_WRITE_DONE        (0x02U)
#define CIM_EE_STATUS_WRITE_VERIFY_ERR  (0x04U)
#define CIM_EE_STATUS_READ_DONE         (0x08U)
#define CIM_EE_STATUS_DO_BUS_FAULT      (0x10U)

#define CIM_NVM_BITMAP_IDX(rec_id)      ((uint8_t)((rec_id) >> 3))
#define CIM_NVM_BITMAP_MASK(rec_id)     ((uint8_t)(1U << ((rec_id) & 7U)))

/* ========================================================================== */
/* 6. Firmware Function Entry Point Addresses (app.bin @ 0x0D0000..0x0FBDFF)  */
/* ========================================================================== */

#define CIM_FN_CRC16_MCRF4XX_HW_ADDR            (0x0D5FEFUL)
#define CIM_FN_CRC16_APPEND_LE_ADDR             (0x0D6013UL)
#define CIM_FN_EEPROM_SYNC_WRITE_VERIFY_ADDR    (0x0DCFC5UL)
#define CIM_FN_DIAG_BOOT_POLL_EEPROM_LOOP_ADDR  (0x0DD00DUL)
#define CIM_FN_NVM_RESET_STATE_ADDR             (0x0DD20EUL)
#define CIM_FN_NVM_TASK_SET_READY_ADDR          (0x0DD256UL)
#define CIM_FN_NVM_TASK_CLEAR_READY_ADDR        (0x0DD25BUL)
#define CIM_FN_NVM_MANAGER_STEP_ADDR            (0x0DD260UL)
#define CIM_FN_NVM_BOOT_LOAD_ALL_ADDR           (0x0DD480UL)
#define CIM_FN_NVM_RESYNC_CORRUPTED_SRAM_ADDR   (0x0DD558UL)
#define CIM_FN_NVM_WAKE_RELOAD_AND_VERIFY_ADDR  (0x0DD560UL)
#define CIM_FN_NVM_MARK_RECORD_DIRTY_ADDR       (0x0DD571UL)
#define CIM_FN_NVM_VERIFY_MIRRORS_ON_BOOT_ADDR  (0x0DD59AUL)
#define CIM_FN_NVM_VERIFY_SRAM_SHADOWS_ADDR     (0x0DD612UL)
#define CIM_FN_NVM_REPORT_DTC_FAULT_ADDR        (0x0DD69BUL)
#define CIM_FN_NVM_VALIDATE_OR_RECOVER_ADDR     (0x0DD6C5UL)
#define CIM_FN_EEPROM_READ_BLOCK_SYNC_ADDR      (0x0DD807UL)
#define CIM_FN_EEPROM_START_ASYNC_WRITE_ADDR    (0x0DD850UL)
#define CIM_FN_EEPROM_START_ASYNC_READ_ADDR     (0x0DD89AUL)
#define CIM_FN_EEPROM_RESET_ASYNC_SM_ADDR       (0x0DD8DDUL)
#define CIM_FN_EEPROM_ASYNC_SM_STEP_ADDR        (0x0DD8E5UL)
#define CIM_FN_EEPROM_VERIFY_CURR_BYTE_ADDR     (0x0DD9F1UL)
#define CIM_FN_EEPROM_MICROWIRE_EWCMD_ADDR      (0x0DD9FFUL)
#define CIM_FN_EEPROM_MICROWIRE_WRITE_BYTE_ADDR (0x0DDA31UL)
#define CIM_FN_EEPROM_MICROWIRE_OP_READ_ADDR    (0x0DDAA1UL)
#define CIM_FN_EEPROM_MICROWIRE_OP_BIT0_ADDR    (0x0DDAAAUL)
#define CIM_FN_EEPROM_MICROWIRE_POLL_READY_ADDR (0x0DDAB7UL)
#define CIM_FN_EEPROM_MICROWIRE_READ_BYTE_ADDR  (0x0DDAC3UL)
#define CIM_FN_EEPROM_MICROWIRE_RX_BYTE_ADDR    (0x0DDB06UL)
#define CIM_FN_EEPROM_MICROWIRE_TX_ADDR9_ADDR   (0x0DDB2CUL)
#define CIM_FN_EEPROM_MICROWIRE_START_SB_ADDR   (0x0DDB5DUL)
#define CIM_FN_EEPROM_MICROWIRE_READ_SEQ_ADDR   (0x0DDB6EUL)

#ifdef __cplusplus
}
#endif

#endif /* GUNK_CIM_NVM_MAP_H */
