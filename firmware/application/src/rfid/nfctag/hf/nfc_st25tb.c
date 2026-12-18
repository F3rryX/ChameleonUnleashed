#include "nfc_st25tb.h"

#include "fds_util.h"
#include "st25tb/model.h"
#include "tag_persistence.h"
#include "rfid_main.h"
#include "nfc_14a.h"
#include "nrfx_nfct.h"
#include "app_timer.h"
#include "app_buttons.h"
#include "syssleep.h"
#include <string.h>

#define ST25TB_RECORD_SIZE 80u
#define ST25TB4K_RECORD_SIZE 528u

#if defined(PROJECT_CHAMELEON_ULTRA)
extern volatile bool g_usb_led_marquee_enable;
static bool sensing;
static bool watching;
static volatile bool field_active;
static volatile bool probe_due;
static bool probe_timer_created;
static uint32_t last_window;
APP_TIMER_DEF(probe_timer);

static void probe_tick(void *context) {
    (void)context;
    probe_due = true;
}

static void field_event(nrfx_nfct_evt_t const *event) {
    if (event->evt_id != NRFX_NFCT_EVT_FIELD_DETECTED) {
        return;
    }
    field_active = true;
    sleep_timer_stop();
    g_is_tag_emulating = true;
    g_usb_led_marquee_enable = false;
    TAG_FIELD_LED_ON();
}

static void watch_field(void) {
    if (watching || !sensing) {
        return;
    }
    nrf_gpio_cfg_output(HF_ANT_SEL);
    nrf_gpio_pin_set(HF_ANT_SEL);
    nrfx_nfct_config_t config = {.rxtx_int_mask = 0, .cb = field_event};
    if (nrfx_nfct_init(&config) != NRFX_SUCCESS) {
        return;
    }
    nrfx_nfct_autocolres_disable();
    nrfx_nfct_enable();
    watching = true;
}
#endif

uint16_t nfc_st25tb_record_size(tag_specific_type_t type) {
    return type == TAG_TYPE_ST25TB512_AT ? ST25TB_RECORD_SIZE : type == TAG_TYPE_ST25TB4K ? ST25TB4K_RECORD_SIZE : 0;
}

static unsigned image_size(tag_specific_type_t type) {
    return type == TAG_TYPE_ST25TB4K ? ST25TB4K_IMAGE_SIZE : ST25TB_IMAGE_SIZE;
}

static bool image_load(tag_specific_type_t type, tag_data_buffer_t *buffer) {
    if (type != TAG_TYPE_ST25TB4K) {
        return st25tb_load(buffer->buffer);
    }
    /* Only this slot's HF data is resident, so the unused buffer tail holds the live image. */
    tag_data_buffer_t *shared = get_buffer_by_tag_type(type);
    if (!shared || shared->buffer != buffer->buffer || shared->length < ST25TB4K_WORK_OFFSET + ST25TB4K_IMAGE_SIZE) {
        return false;
    }
    return st25tb_load_4k(buffer->buffer, buffer->buffer + ST25TB4K_WORK_OFFSET);
}

int nfc_st25tb_data_loadcb(tag_specific_type_t type, tag_data_buffer_t *buffer) {
    unsigned record = nfc_st25tb_record_size(type);
    if (!record || buffer->length < record) {
        st25tb_unload();
        return 0;
    }
    for (unsigned i = image_size(type); i < record; i++) {
        if (buffer->buffer[i]) {
            st25tb_unload();
            return 0;
        }
    }
    if (!image_load(type, buffer)) {
        st25tb_unload();
        return 0;
    }
    return record;
}

int nfc_st25tb_data_savecb(tag_specific_type_t type, tag_data_buffer_t *buffer) {
    unsigned record = nfc_st25tb_record_size(type);
    bool saved = type == TAG_TYPE_ST25TB4K ? st25tb_save_4k(buffer->buffer) : st25tb_save(buffer->buffer);
    if (!record || buffer->length < record || !saved) {
        return 0;
    }
    memset(buffer->buffer + image_size(type), 0, record - image_size(type));
    return record;
}

bool nfc_st25tb_data_factory(uint8_t slot, tag_specific_type_t type) {
    unsigned record = nfc_st25tb_record_size(type);
    if (!record) {
        return false;
    }
    uint8_t image[ST25TB4K_RECORD_SIZE] = {0};
    image[7] = 0xd0;
    image[6] = 0x02;
    if (type == TAG_TYPE_ST25TB4K) {
        /* Erased 04K: counter 5 starts at FFFFFFFE, everything else at FF. */
        memset(image + 8, 0xff, 4 * ST25TB4K_BLOCK_COUNT + 4);
        image[8 + 4 * 5] = 0xfe;
        image[5] = 0x1f;
    } else {
        image[5] = 0x33;
    }
    fds_slot_record_map_t map;
    get_fds_map_by_slot_sense_type_for_dump(slot, TAG_SENSE_HF, &map);
    return fds_write_sync(map.id, map.key, record, image);
}

bool nfc_st25tb_set_image(const uint8_t *data, unsigned length) {
    uint8_t slot = tag_emulation_get_slot();
    tag_slot_specific_type_t types;
    tag_emulation_get_specific_types_by_slot(slot, &types);
    if (!TAG_TYPE_IS_ST25TB(types.tag_hf) || !data || length != image_size(types.tag_hf)) {
        return false;
    }
    /* Reject invalid identities before touching flash. */
    if (!st25tb_image_valid(types.tag_hf == TAG_TYPE_ST25TB4K, data)) {
        return false;
    }

    tag_data_buffer_t *buffer = get_buffer_by_tag_type(types.tag_hf);
    unsigned record_size = nfc_st25tb_record_size(types.tag_hf);
    if (!buffer || buffer->length < record_size) {
        return false;
    }

    uint8_t record[ST25TB4K_RECORD_SIZE] = {0};
    memcpy(record, data, length);
    fds_slot_record_map_t map;
    get_fds_map_by_slot_sense_type_for_dump(slot, TAG_SENSE_HF, &map);
#if defined(PROJECT_CHAMELEON_ULTRA)
    bool was_sensing = sensing;
#else
    bool was_sensing = false;
#endif
    nfc_st25tb_sense_switch(false);
    if (!fds_write_sync(map.id, map.key, record_size, record)) {
        nfc_st25tb_sense_switch(was_sensing);
        return false;
    }
    // Reload only HF: LF may contain edits that have not been saved to flash.
    memcpy(buffer->buffer, record, record_size);
    bool loaded = tag_emulation_load_by_buffer(types.tag_hf, true);
    if (loaded && get_device_mode() == DEVICE_MODE_TAG) {
        tag_emulation_sense_switch(TAG_SENSE_HF, true);
    }
    return loaded;
}

unsigned nfc_st25tb_get_image(uint8_t *image, unsigned capacity) {
    tag_slot_specific_type_t types;
    tag_emulation_get_specific_types_by_slot(tag_emulation_get_slot(), &types);
    if (!TAG_TYPE_IS_ST25TB(types.tag_hf) || capacity < image_size(types.tag_hf)) {
        return 0;
    }
    bool saved = types.tag_hf == TAG_TYPE_ST25TB4K ? st25tb_save_4k(image) : st25tb_save(image);
    return saved ? image_size(types.tag_hf) : 0;
}

void nfc_st25tb_sense_switch(bool enable) {
#if defined(PROJECT_CHAMELEON_ULTRA)
    bool was_sensing = sensing;
    if (watching && !enable) {
        nrfx_nfct_uninit();
        watching = false;
    }
    if (!enable) {
        nfc_st25tb_radio_stop();
    }
    sensing = enable;
    if (enable && !was_sensing) {
        probe_due = false;
        if (!probe_timer_created) {
            probe_timer_created = app_timer_create(&probe_timer, APP_TIMER_MODE_REPEATED, probe_tick) == NRF_SUCCESS;
        }
        if (probe_timer_created) {
            app_timer_start(probe_timer, APP_TIMER_TICKS(500), NULL);
        }
    } else if (!enable && was_sensing) {
        if (probe_timer_created) {
            app_timer_stop(probe_timer);
        }
        probe_due = false;
    }
    if (!enable && was_sensing) {
        st25tb_field_lost();
        field_active = false;
        g_is_tag_emulating = false;
        TAG_FIELD_LED_OFF();
    } else {
        watch_field();
    }
#endif
}

bool nfc_st25tb_service(void) {
#if defined(PROJECT_CHAMELEON_ULTRA)
    if (!sensing || get_device_mode() != DEVICE_MODE_TAG) {
        return false;
    }
    if (field_active) {
        /* A USB reset must not restart animation while the reader owns the field. */
        g_usb_led_marquee_enable = false;
    }
    if (app_buttons_pending()) {
        return field_active;
    }
    if (!field_active && !probe_due) {
        watch_field();
        return false;
    }
    /* Leave 10 ms after every bounded RF window to drain queued USB replies.
     * Host traffic must not prevent the next listening window. */
    if (app_timer_cnt_diff_compute(app_timer_cnt_get(), last_window) < APP_TIMER_TICKS(10)) {
        return field_active;
    }
    bool active = field_active;
    probe_due = false;
    if (watching) {
        nrfx_nfct_uninit();
        watching = false;
    }
    bool present;
    bool sampled = nfc_st25tb_radio_poll(&present, active);
    last_window = app_timer_cnt_get();
    if (!sampled) {
        if (!active) {
            nfc_st25tb_radio_stop();
            watch_field();
        }
        return active;
    }
    if (present) {
        field_active = true;
        sleep_timer_stop();
        g_is_tag_emulating = true;
        g_usb_led_marquee_enable = false;
        TAG_FIELD_LED_ON();
        return true;
    }
    nfc_st25tb_radio_stop();
    if (active) {
        field_active = false;
        st25tb_field_lost();
        g_is_tag_emulating = false;
        TAG_FIELD_LED_OFF();
        sleep_timer_start(SLEEP_DELAY_MS_FIELD_NFC_LOST);
    }
    watch_field();
#endif
    return false;
}
