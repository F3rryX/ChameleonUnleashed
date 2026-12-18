#include "st25tb/model.h"
#include "iso15693/frame.h"
#include <assert.h>
#include <string.h>

static unsigned command(uint8_t *frame, unsigned length, uint8_t *reply) {
    iso15693_append_crc(frame, length);
    unsigned received = st25tb_reply(frame, length + 2, reply);
    assert(!received || iso15693_check_crc(reply, received));
    return received;
}

static void select_tag(uint8_t *frame, uint8_t *reply) {
    frame[0] = 0x0e;
    frame[1] = 0x5a;
    assert(command(frame, 2, reply) == 3 && reply[0] == 0x5a);
}

static void write(uint8_t *frame, uint8_t *reply, uint8_t address, const void *data) {
    frame[0] = 9;
    frame[1] = address;
    memcpy(frame + 2, data, 4);
    assert(!command(frame, 6, reply));
}

static void read(uint8_t *frame, uint8_t *reply, uint8_t address, const void *expected) {
    frame[0] = 8;
    frame[1] = address;
    assert(command(frame, 2, reply) == 6 && !memcmp(reply, expected, 4));
}

static void four_k(void) {
    static uint8_t work[525];
    uint8_t image[525], saved[525], frame[8], reply[10];
    memset(image, 255, sizeof(image));
    memcpy(image, (uint8_t[]){0xfe, 0x19, 0x81, 0x33, 0x60, 0x00, 0x02, 0xd0}, 8);
    memcpy(image + 8 + 4 * 5, (uint8_t[]){0xfe, 0xff, 0xff, 0x7f}, 4);
    memcpy(image + 8 + 4 * 6, (uint8_t[]){0xc3, 0xe8, 0xff, 0xff}, 4);
    memcpy(image + 8 + 4 * 7, "AAAA", 4);
    memcpy(image + 8 + 4 * 9, "BBBB", 4);
    memcpy(image + 8 + 4 * 16, "CCCC", 4);
    memcpy(image + 8 + 4 * 128, (uint8_t[]){255, 255, 255, 0xfe}, 4); /* Blocks 7 and 8 locked. */
    image[524] = 0x5a;
    assert(!st25tb_load_4k((uint8_t[525]){0}, work) && !st25tb_is_4k());
    assert(st25tb_load_4k(image, work) && st25tb_is_4k() && !st25tb_save(saved));
    assert(st25tb_save_4k(saved) && !memcmp(saved, image, sizeof(image)));
    frame[0] = 6;
    frame[1] = 0;
    assert(command(frame, 2, reply) == 3 && reply[0] == 0x5a);
    select_tag(frame, reply);
    frame[0] = 0x0b;
    assert(command(frame, 1, reply) == 10 && !memcmp(reply, image, 8));
    read(frame, reply, 127, image + 8 + 4 * 127);
    read(frame, reply, 255, image + 8 + 4 * 128);
    frame[0] = 8;
    frame[1] = 128;
    assert(!command(frame, 2, reply));

    write(frame, reply, 7, "XXXX");
    read(frame, reply, 7, "AAAA"); /* b24 protects blocks 7 and 8. */
    write(frame, reply, 9, "YYYY");
    read(frame, reply, 9, "YYYY");
    write(frame, reply, 127, "ZZZZ");
    read(frame, reply, 127, "ZZZZ");

    write(frame, reply, 1, (uint8_t[]){0x0f, 0xff, 0xff, 0xff});
    write(frame, reply, 1, (uint8_t[]){0xff, 0xf0, 0xff, 0xff});
    read(frame, reply, 1, (uint8_t[]){0x0f, 0xf0, 0xff, 0xff}); /* OTP bits only clear. */
    const uint8_t lower[] = {0xc0, 0xe8, 0xff, 0xff};
    const uint8_t higher[] = {0xff, 0xff, 0xff, 0xff};
    write(frame, reply, 6, lower);
    read(frame, reply, 6, lower);
    read(frame, reply, 1, (uint8_t[]){0x0f, 0xf0, 0xff, 0xff}); /* Low counter bits do not reload. */
    write(frame, reply, 6, higher);
    read(frame, reply, 6, lower);
    write(frame, reply, 6, (uint8_t[]){0xc0, 0xe8, 0xdf, 0xff});
    write(frame, reply, 1, "RLD!"); /* Reload counter update adds an erase cycle. */
    read(frame, reply, 1, "RLD!");
    select_tag(frame, reply);
    write(frame, reply, 1, (uint8_t[]){255, 255, 255, 255});
    read(frame, reply, 1, "RLD!"); /* SELECT ends reload mode: the write only clears bits. */

    write(frame, reply, 255, (uint8_t[]){0, 0, 0, 0xfd});
    write(frame, reply, 9, "WWWW");
    read(frame, reply, 9, "WWWW"); /* Locks load at SELECT. */
    select_tag(frame, reply);
    write(frame, reply, 9, "VVVV");
    read(frame, reply, 9, "WWWW");
    read(frame, reply, 255, (uint8_t[]){255, 255, 255, 0xfc});
    assert(st25tb_save_4k(saved) && !memcmp(saved + 8 + 4 * 16, "CCCC", 4));
    assert(!memcmp(work + 8 + 4 * 16, "CCCC", 4)); /* The model edits the caller's storage. */
    st25tb_unload();
}

int main(void) {
    uint8_t image[77];
    uint8_t saved[77];
    uint8_t frame[8];
    uint8_t reply[10];
    assert(!st25tb_loaded() && !st25tb_save(saved));
    memset(image, 255, sizeof(image));
    image[5] = 0x33;
    image[6] = 0x02;
    image[7] = 0xd0;
    image[76] = 0x5a;
    assert(st25tb_load(image) && st25tb_loaded());
    assert(!st25tb_load((uint8_t[77]){0}));
    write(frame, reply, 1, "abcd"); /* Unselected writes are ignored. */
    assert(st25tb_save(saved) && !memcmp(saved, image, 77));

    frame[0] = 6;
    frame[1] = 0;
    assert(command(frame, 2, reply) == 3);
    frame[1] = 4;
    assert(!command(frame, 2, reply)); /* Chip_ID low nibble selects slot 10. */
    frame[0] = 0xa6;
    assert(command(frame, 1, reply) == 3);
    select_tag(frame, reply);
    frame[0] = 0x0b;
    assert(command(frame, 1, reply) == 10 && !memcmp(reply, image, 8));
    /* PM3 dumps re-initiate after UID discovery without a field reset. */
    for (unsigned run = 0; run < 10; run++) {
        frame[0] = 6;
        frame[1] = 0;
        assert(command(frame, 2, reply) == 3 && reply[0] == 0x5a);
        select_tag(frame, reply);
        for (unsigned address = 0; address < 17; address++) {
            read(frame, reply, address == 16 ? 255 : address, image + 8 + 4 * address);
        }
    }
    write(frame, reply, 1, "abcd");
    read(frame, reply, 1, "abcd");

    const uint8_t small[] = {100, 0, 0, 0};
    const uint8_t large[] = {200, 0, 0, 0};
    for (unsigned address = 5; address <= 6; address++) {
        write(frame, reply, address, small);
        write(frame, reply, address, large);
        read(frame, reply, address, small);
    }
    const uint8_t locks[] = {255, 255, 0xfd, 255};
    write(frame, reply, 255, locks);
    write(frame, reply, 1, "efgh"); /* Lock takes effect only at SELECT. */
    select_tag(frame, reply);
    write(frame, reply, 1, "ijkl");
    read(frame, reply, 1, "efgh");
    const uint8_t zero[] = {0, 0, 0, 0};
    const uint8_t ones[] = {255, 255, 255, 255};
    const uint8_t reserved[] = {0, 255, 0, 0};
    write(frame, reply, 255, zero);
    read(frame, reply, 255, reserved);
    write(frame, reply, 255, ones);
    read(frame, reply, 255, reserved); /* OTP/lock bits cannot be set again. */

    frame[0] = 0x0e;
    frame[1] = 0x59;
    assert(!command(frame, 2, reply));
    frame[0] = 6;
    frame[1] = 0;
    assert(!command(frame, 2, reply));
    select_tag(frame, reply); /* A deselected tag can be reselected. */
    frame[0] = 0x0c;
    assert(!command(frame, 1, reply));
    frame[0] = 8;
    frame[1] = 0;
    assert(!command(frame, 2, reply));
    select_tag(frame, reply);
    frame[0] = 0x0f;
    assert(!command(frame, 1, reply));
    frame[0] = 6;
    frame[1] = 0;
    assert(!command(frame, 2, reply));
    assert(st25tb_save(saved));
    st25tb_field_lost();
    assert(st25tb_loaded() && st25tb_save(image) && !memcmp(image, saved, sizeof(image)));
    frame[0] = 0x0e;
    frame[1] = 0x5a;
    assert(!command(frame, 2, reply));
    frame[0] = 8;
    frame[1] = 1;
    assert(!command(frame, 2, reply));
    frame[0] = 0x0b;
    assert(!command(frame, 1, reply));
    frame[0] = 6;
    frame[1] = 0;
    assert(command(frame, 2, reply) == 3);
    select_tag(frame, reply);
    read(frame, reply, 1, "efgh");
    read(frame, reply, 5, small);
    read(frame, reply, 255, reserved);
    write(frame, reply, 1, "mnop");
    read(frame, reply, 1, "efgh");
    frame[0] = 8;
    frame[1] = 16;
    assert(!command(frame, 2, reply)); /* Out-of-range reads are silent. */
    frame[0] = 0x0b;
    iso15693_append_crc(frame, 1);
    frame[2] ^= 1;
    assert(!st25tb_reply(frame, 3, reply));
    assert(!st25tb_reply(frame, 0, reply) && !st25tb_reply(frame, 9, reply));
    st25tb_unload();
    assert(!st25tb_loaded() && !st25tb_save(saved));
    assert(!command(frame, 1, reply));
    four_k();
}
