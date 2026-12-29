// =============================================================================
// cim_93lc66_codec.h - Shared 03_CIM (12842079AA) 93LC66A 512B Codec
// -----------------------------------------------------------------------------
// Supports plaintext ($23 RAM shadow) and physical chip (0x0FC004 32-byte XOR)
// 512-byte images, 16-block descriptor table (0x0D1CB3..0x0D1D92),
// CRC-16/MCRF4XX (0x0D5FEF, 24 total copies), BFS XOR auto-solver, and
// factory-default provisioning transform.
// =============================================================================
#ifndef S3_MASTER_SAAB_DIAG_CIM_93LC66_CODEC_H
#define S3_MASTER_SAAB_DIAG_CIM_93LC66_CODEC_H

#include <stddef.h>
#include <stdint.h>

namespace Cim93Lc66 {

static constexpr size_t EEPROM_SIZE       = 512U;
static constexpr size_t TOTAL_BLOCKS      = 16U;
static constexpr size_t TOTAL_CRC_COPIES  = 24U;
static constexpr size_t MIN_VALID_CRCS    = 16U;

struct BlockDesc {
    uint8_t     id;
    uint8_t     len;
    uint16_t    ramAddr;
    uint16_t    ee1;
    uint16_t    ee2;
    bool        clearedOnDefault;
    const char* label;
};

struct BlockStatus {
    uint8_t  blockId;
    uint8_t  len;
    uint16_t ramAddr;
    uint16_t ee1;
    uint16_t ee2;
    bool     dualCopy;
    bool     crc1Ok;
    bool     crc2Ok;
    bool     clearedOnDefault;
    uint16_t storedCrc1;
    uint16_t calcCrc1;
    uint16_t storedCrc2;
    uint16_t calcCrc2;
    const char* label;
};

struct Report {
    uint8_t     validCrcs24;
    uint8_t     validBlocks16;
    bool        isXorMasked;
    bool        isWordSwapped;
    uint8_t     key32[32];
    uint8_t     pin4[4];
    uint8_t     keyCount;
    uint8_t     keyIds[5][4];
    uint8_t     mask4C;
    uint8_t     mask4B;
    uint8_t     mask4A;
    char        vin[18];
    BlockStatus blocks[TOTAL_BLOCKS];
};

extern const BlockDesc kBlocks[TOTAL_BLOCKS];
extern const uint8_t   kBlk0BDefault[6];

uint16_t crc16Mcrf4xx(const uint8_t* data, size_t len);
uint8_t  countValidCrcs24(const uint8_t buf[EEPROM_SIZE]);
uint8_t  countValidBlocks16(const uint8_t buf[EEPROM_SIZE]);
void     wordSwap512(const uint8_t in[EEPROM_SIZE], uint8_t out[EEPROM_SIZE]);
bool     isPrintableVin17(const uint8_t* p, size_t len);

// Inspects a 512B buffer (plaintext, 16-bit word-swapped, or 0x0FC004 XOR-32 masked).
// Caller supplies PSRAM plainOut512 & scratch512 to avoid stack bloat.
bool inspectAndDecode(const uint8_t raw512[EEPROM_SIZE],
                      uint8_t plainOut512[EEPROM_SIZE],
                      uint8_t scratch512[EEPROM_SIZE],
                      Report& out);

// Reconstructs canonical 512B plaintext image from live $23 header (optional) + RAM shadow.
bool assembleFromLive23(const uint8_t* hdr27,
                        size_t hdrLen,
                        const uint8_t shadow275[275],
                        uint8_t plainOut512[EEPROM_SIZE],
                        Report& out);

// Applies factory-default provisioning transform on a canonical plaintext 512B image.
// Preserves Blocks 01 (SAS), 03, 05, 08 (Part/Cal), 0C, 0F (ECU masks); heals 01/0F (and 0D if keepScl).
// Clears 17B VIN + write counter in Block 00 unless keepVin. Zeros 02,04,06(KeyCount=0),07,09,0A,0E (+0D unless keepScl).
// Sets Block 0B to 01 02 03 00 05 06 and recomputes all CRC-16/MCRF4XX trailers (24/24 valid).
bool provisionDefaultImage(const uint8_t plainIn512[EEPROM_SIZE],
                           uint8_t plainOut512[EEPROM_SIZE],
                           bool keepVin,
                           bool keepScl);

// Re-encodes canonical plaintext back into chip byte order / XOR-32 mask.
void encodeForChip(const uint8_t plain512[EEPROM_SIZE],
                   uint8_t out512[EEPROM_SIZE],
                   bool applyXor,
                   const uint8_t key32[32],
                   bool applyWordSwap);

} // namespace Cim93Lc66

#endif // S3_MASTER_SAAB_DIAG_CIM_93LC66_CODEC_H
