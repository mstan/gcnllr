/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_CARD_FORMAT_H
#define GCNLLR_CARD_FORMAT_H
#include <stdint.h>
#include <string.h>

enum {
    GCN_CARD_BLOCK_SIZE = 0x2000,
    GCN_CARD_SYSTEM_BLOCKS = 5,
    GCN_CARD_STANDARD_BLOCKS = 256,
};

static inline uint16_t gcn_card_read_word(const uint8_t* bytes) {
    return (uint16_t)((unsigned)bytes[0] * 256u + bytes[1]);
}

static inline void gcn_card_store_word(uint8_t* bytes, unsigned value) {
    bytes[0] = (uint8_t)(value >> 8);
    bytes[1] = (uint8_t)value;
}

static inline void gcn_card_seal(const uint8_t* data, unsigned length, uint8_t* checksum) {
    uint16_t sum = 0, inverse = 0;
    for (unsigned offset = 0; offset < length; offset += 2) {
        const uint16_t word = gcn_card_read_word(data + offset);
        sum = (uint16_t)(sum + word);
        inverse = (uint16_t)(inverse + (UINT16_MAX ^ word));
    }
    gcn_card_store_word(checksum, sum == UINT16_MAX ? 0 : sum);
    gcn_card_store_word(checksum + 2, inverse == UINT16_MAX ? 0 : inverse);
}

/* The caller owns blocks * GCN_CARD_BLOCK_SIZE bytes and supplies the serial
 * and the format time in GameCube clock ticks. */
static inline void gcn_card_format_blank(uint8_t* data, unsigned blocks, unsigned slot,
                                         const uint8_t serial[12], uint64_t ticks) {
    memset(data, 0xff, (size_t)blocks * GCN_CARD_BLOCK_SIZE);
    memset(data, 0, 0x26);
    memcpy(data, serial, 12);
    for (unsigned i = 0; i < 8; ++i)
        data[12 + i] = (uint8_t)(ticks >> (56 - 8 * i));
    /* A single-device card has device ID zero, whichever EXI port owns it. */
    (void)slot;
    gcn_card_store_word(data + 0x20, 0);
    gcn_card_store_word(data + 0x22, blocks / 16);
    gcn_card_seal(data, 0x1fc, data + 0x1fc);

    uint8_t* directory = data + GCN_CARD_BLOCK_SIZE;
    gcn_card_store_word(directory + 0x1ffa, 0);
    gcn_card_seal(directory, 0x1ffc, directory + 0x1ffc);
    memcpy(directory + GCN_CARD_BLOCK_SIZE, directory, GCN_CARD_BLOCK_SIZE);

    uint8_t* allocation = data + 3 * GCN_CARD_BLOCK_SIZE;
    memset(allocation, 0, GCN_CARD_BLOCK_SIZE);
    gcn_card_store_word(allocation + 6, blocks - GCN_CARD_SYSTEM_BLOCKS);
    gcn_card_store_word(allocation + 8, GCN_CARD_SYSTEM_BLOCKS - 1);
    gcn_card_seal(allocation + 4, GCN_CARD_BLOCK_SIZE - 4, allocation);
    memcpy(allocation + GCN_CARD_BLOCK_SIZE, allocation, GCN_CARD_BLOCK_SIZE);
}
#endif
