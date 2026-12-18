/* SPDX-License-Identifier: GPL-3.0-only */
/* ST25TB512-AT and 4-Kbit (SRIX4K/ST25TB04K) models.
 * RF writes affect RAM only. Counter and lock behavior follows each datasheet. */
#include "model.h"
#include "iso15693/frame.h"
#include <string.h>

typedef enum { READY, INVENTORY, SELECTED, DESELECTED, DEACTIVATED } state_t;
static uint8_t image_512[ST25TB_IMAGE_SIZE];
/* The 4-Kbit image is caller-provided working storage; see ST25TB4K_WORK_OFFSET. */
static uint8_t *image = image_512;
static state_t state;
static uint16_t active_locks;
static bool loaded;
static bool large;
/* Writing the reload counter makes writes to blocks 0..4 erase first, until SELECT or field loss. */
static bool reload_mode;

#define BLOCKS(v) ((v) ? ST25TB4K_BLOCK_COUNT : 16u)
#define SYSTEM_OFFSET(v) (8u + 4u * BLOCKS(v))
#define CHIP_OFFSET(v) (SYSTEM_OFFSET(v) + 4u)

static uint32_t read32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
bool st25tb_loaded(void) { return loaded; }
bool st25tb_is_4k(void) { return loaded && large; }
void st25tb_unload(void) { loaded = false; state = READY; reload_mode = false; image = image_512; }
void st25tb_field_lost(void) { state = READY; reload_mode = false; }
static void load_locks(void) {
    uint32_t system = read32(image + SYSTEM_OFFSET(large));
    /* 4-Kbit lock bits are b31..b24; b24 covers blocks 7 and 8. Store one bit per block. */
    active_locks = large ? (system >> 24) : (system >> 16);
}
bool st25tb_save(uint8_t data[ST25TB_IMAGE_SIZE]) {
    if (!loaded || large) return false;
    memcpy(data, image, ST25TB_IMAGE_SIZE);
    return true;
}
bool st25tb_image_valid(bool four_k, const uint8_t *data) {
    if (!data || data[7] != 0xd0 || data[6] != 0x02) return false;
    /* Product 0x33 is the 512-bit AT variant. Codes 0x00..0x03 and 0x0c..0x0f are
     * SRIX4K, 0x1c..0x1f ST25TB04K. */
    unsigned family = data[5] >> 2;
    return four_k ? family == 0 || family == 3 || family == 7 : data[5] == 0x33;
}
bool st25tb_load(const uint8_t data[ST25TB_IMAGE_SIZE]) {
    if (!st25tb_image_valid(false, data))
        return false;
    image = image_512;
    memcpy(image, data, ST25TB_IMAGE_SIZE);
    state = READY;
    reload_mode = false;
    large = false;
    loaded = true;
    load_locks();
    return true;
}
bool st25tb_save_4k(uint8_t data[ST25TB4K_IMAGE_SIZE]) {
    if (!loaded || !large) return false;
    memcpy(data, image, ST25TB4K_IMAGE_SIZE);
    return true;
}
bool st25tb_load_4k(const uint8_t data[ST25TB4K_IMAGE_SIZE], uint8_t work[ST25TB4K_IMAGE_SIZE]) {
    if (!work || !st25tb_image_valid(true, data))
        return false;
    image = work;
    memcpy(image, data, ST25TB4K_IMAGE_SIZE);
    state = READY;
    reload_mode = false;
    large = true;
    loaded = true;
    load_locks();
    return true;
}
static void write_block_4k(unsigned address, const uint8_t *data) {
    uint32_t value = read32(data);
    uint8_t *block = image + 8 + 4 * address;
    uint32_t old = address < ST25TB4K_BLOCK_COUNT ? read32(block) : read32(image + SYSTEM_OFFSET(true));
    if (address <= 4) {
        /* Resettable OTP: bits only clear unless reload mode adds an erase cycle. */
        value = reload_mode ? value : old & value;
    } else if (address <= 6) {
        if (value >= old) return;
        /* Block 6 bits 31..21 are the reload counter. */
        if (address == 6 && (value ^ old) >> 21) reload_mode = true;
    } else if (address <= 15) {
        unsigned bit = address <= 8 ? 0 : address - 8;
        if (!(active_locks & (1u << bit))) return;
    } else if (address == 255) {
        /* Only OTP_Lock_Reg changes; other system bits stay as manufactured. */
        value = old & (value | 0x00ffffffu);
        block = image + SYSTEM_OFFSET(true);
    } else if (address >= ST25TB4K_BLOCK_COUNT) {
        return;
    }
    for (unsigned b = 0; b < 4; b++) block[b] = value >> (8 * b);
}
static void write_block(unsigned address, const uint8_t *data) {
    if (large) {
        write_block_4k(address, data);
        return;
    }
    uint32_t value = read32(data);
    if (address < 16 && (active_locks & (1u << address))) {
        uint8_t *block = image + 8 + 4 * address;
        if ((address != 5 && address != 6) || value < read32(block))
            memcpy(block, data, 4);
        return;
    }
    if (address != 255) return;
    /* Factory-reserved bits 15..8 stay unchanged; OTP and locks only clear. */
    value = read32(image + 72) & (value | 0x0000ff00u);
    for (unsigned b = 0; b < 4; b++) image[72 + b] = value >> (8 * b);
}
unsigned st25tb_reply(const uint8_t *frame, unsigned length,
                      uint8_t reply[ST25TB_RESPONSE_MAX]) {
    /* CRC-B and ISO15693 share the same CRC parameters and wire order. */
    if (!loaded || length < 3 || length > ST25TB_REQUEST_MAX ||
            !iso15693_check_crc(frame, length)) return 0;
    unsigned n = 0, payload = length - 2;
    uint8_t command = frame[0], chip = image[CHIP_OFFSET(large)];
    if (payload == 2 && command == 6) {
        if (frame[1] == 0 && (state == READY || state == INVENTORY || state == SELECTED)) {
            state = INVENTORY;
            reply[n++] = chip;
        } else if (frame[1] == 4 && state == INVENTORY && !(chip & 15)) {
            reply[n++] = chip;
        }
    } else if (payload == 1 && (command & 15) == 6 && state == INVENTORY) {
        if ((command >> 4) == (chip & 15)) reply[n++] = chip;
    } else if (payload == 2 && command == 0x0e) {
        if (frame[1] == chip && (state == INVENTORY || state == SELECTED || state == DESELECTED)) {
            state = SELECTED;
            load_locks();
            reload_mode = false;
            reply[n++] = chip;
        } else if (state == SELECTED && frame[1] != chip) {
            state = DESELECTED;
        }
    } else if (state == SELECTED) {
        if (payload == 1 && command == 0x0b) {
            memcpy(reply, image, 8);
            n = 8;
        } else if (payload == 2 && command == 8) {
            unsigned address = frame[1];
            if (address < BLOCKS(large) || address == 255) {
                memcpy(reply, image + (address == 255 ? SYSTEM_OFFSET(large) : 8 + address * 4), 4);
                n = 4;
            }
        } else if (payload == 1 && command == 0x0c) {
            state = INVENTORY;
        } else if (payload == 1 && command == 0x0f) {
            state = DEACTIVATED;
        } else if (payload == 6 && command == 9) {
            write_block(frame[1], frame + 2);
        }
    }
    if (!n) return 0;
    iso15693_append_crc(reply, n);
    return n + 2;
}
