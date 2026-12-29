/**
 * @file cim_12842079_cal_patch.h
 * @brief Data-neutral reversible flash patch hunks for CIM 12842079AA (0x0D0000..0x0FBDFF, 179,712 bytes).
 *        3-bank MCRF4XX flash CRCs must be recalculated across the 179,712-byte buffer after applying or reverting.
 */
#ifndef CIM_12842079_CAL_PATCH_H
#define CIM_12842079_CAL_PATCH_H

#include <stdint.h>
#include <stddef.h>

#define CIM_APP_FLASH_BASE_ADDR   (0x0D0000UL)
#define CIM_APP_FLASH_SIZE_BYTES  (179712UL)
#define CIM_STOCK_APP_CRC32       (0x9EDE969FUL)

#ifndef CIM_MOD749_LOADER_LOAD_ADDR
#define CIM_MOD749_LOADER_LOAD_ADDR  (0x0C0000UL)
#endif
#ifndef CIM_MOD749_LOADER_SIZE_BYTES
#define CIM_MOD749_LOADER_SIZE_BYTES (867U)
#endif

/* Editable UI display labels isolated in one place */
#ifndef CIM_UI_APP_TITLE
#define CIM_UI_APP_TITLE          "CIM Adjustments"
#endif
#ifndef CIM_UI_OPT3_MENU_LABEL
#define CIM_UI_OPT3_MENU_LABEL    "CIM Firmware Patch"
#endif
#ifndef CIM_UI_WIZ_STEP3_BTN
#define CIM_UI_WIZ_STEP3_BTN      "APPLY FIRMWARE MOD"
#endif

typedef struct {
    uint32_t       file_offset;   /* Offset inside 179,712-byte app.bin (0x00000..0x2BDFF) */
    uint32_t       flash_addr;    /* M16C 20-bit flash address (0x0D0000 + file_offset)    */
    uint16_t       length;
    const uint8_t *stock_bytes;   /* Expected unmodified OEM bytes                         */
    const uint8_t *mod_bytes;     /* Modified profile bytes                                */
} cim_fw_patch_hunk_t;

static const uint8_t g_cim_hunk_0_stock[11] = { 0xEC, 0x68, 0xD8, 0x02, 0x80, 0x00, 0x6A, 0x0F, 0x97, 0xFD, 0x12 };
static const uint8_t g_cim_hunk_0_mod[11]   = { 0x97, 0xFD, 0x12, 0x12, 0xB7, 0x17, 0x0D, 0xC4, 0x01, 0xB3, 0xF3 };
static const uint8_t g_cim_hunk_1_stock[7] = { 0xEC, 0x68, 0xD8, 0x02, 0x80, 0x00, 0x6A };
static const uint8_t g_cim_hunk_1_mod[7]   = { 0xB7, 0x17, 0x0D, 0xC4, 0x01, 0xB3, 0xF3 };

#define CIM_FW_PATCH_HUNK_COUNT (2U)
static const cim_fw_patch_hunk_t g_cim_12842079_patch_hunks[CIM_FW_PATCH_HUNK_COUNT] = {
    { 0x10578UL, 0x0E0578UL, 11U, g_cim_hunk_0_stock, g_cim_hunk_0_mod },
    { 0x10A02UL, 0x0E0A02UL, 7U, g_cim_hunk_1_stock, g_cim_hunk_1_mod },
};

#endif /* CIM_12842079_CAL_PATCH_H */
