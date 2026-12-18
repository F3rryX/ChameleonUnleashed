#pragma once
#include <stdbool.h>
#include <stdint.h>

#define ST25TB_IMAGE_SIZE 77u
#define ST25TB4K_BLOCK_COUNT 128u
/* Wire UID, 128 4-byte blocks, system block, fixed inventory Chip_ID. */
#define ST25TB4K_IMAGE_SIZE 525u
/* Offset of the 4-Kbit working image inside the shared HF slot buffer, past its 528-byte record. */
#define ST25TB4K_WORK_OFFSET 1024u
#define ST25TB_REQUEST_MAX 8u
#define ST25TB_RESPONSE_MAX 10u

/* Wire UID, sixteen 4-byte blocks, system block, fixed inventory Chip_ID. */
bool st25tb_load(const uint8_t image[ST25TB_IMAGE_SIZE]);
bool st25tb_save(uint8_t image[ST25TB_IMAGE_SIZE]);
bool st25tb_image_valid(bool four_k, const uint8_t *image);
/* The model edits `work`, which must stay valid until the next load or unload. */
bool st25tb_load_4k(const uint8_t image[ST25TB4K_IMAGE_SIZE], uint8_t work[ST25TB4K_IMAGE_SIZE]);
bool st25tb_save_4k(uint8_t image[ST25TB4K_IMAGE_SIZE]);
bool st25tb_is_4k(void);
bool st25tb_loaded(void);
void st25tb_unload(void);
void st25tb_field_lost(void);
unsigned st25tb_reply(const uint8_t *frame, unsigned length,
                      uint8_t reply[ST25TB_RESPONSE_MAX]);
