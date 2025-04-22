#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "sha1.h"

#define ROTL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))

void sha1_transform(uint32_t state[5], const uint8_t block[64]) {
    uint32_t w[80], a, b, c, d, e, f, k, temp;

    for (int i = 0; i < 16; ++i) {
        w[i] = (block[i * 4] << 24) |
               (block[i * 4 + 1] << 16) |
               (block[i * 4 + 2] << 8) |
               (block[i * 4 + 3]);
    }
    for (int i = 16; i < 80; ++i) {
        w[i] = ROTL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }

    a = state[0]; b = state[1]; c = state[2]; d = state[3]; e = state[4];

    for (int i = 0; i < 80; ++i) {
        if (i < 20) {
            f = (b & c) | ((~b) & d); k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d; k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d; k = 0xCA62C1D6;
        }

        temp = ROTL(a, 5) + f + e + k + w[i];
        e = d; d = c; c = ROTL(b, 30); b = a; a = temp;
    }

    state[0] += a; state[1] += b; state[2] += c;
    state[3] += d; state[4] += e;
}

void sha1(const uint8_t *data, size_t len, uint8_t hash[20]) {
    uint8_t padded_data[DATA_SIZE]; // 4000 octets

    // Copier les données réelles
    memcpy(padded_data, data, len);

    // SHA1 classique sur padded_data
    uint32_t state[5] = {
        0x67452301, 0xEFCDAB89, 0x98BADCFE,
        0x10325476, 0xC3D2E1F0
    };

    uint8_t block[64];
    size_t i;

    for (i = 0; i + 64 <= DATA_SIZE; i += 64) {
        sha1_transform(state, padded_data + i);
    }

    size_t rem = DATA_SIZE - i;
    memcpy(block, padded_data + i, rem);
    block[rem++] = 0x80;

    if (rem > 56) {
        memset(block + rem, 0, 64 - rem);
        sha1_transform(state, block);
        memset(block, 0, 56);
    } else {
        memset(block + rem, 0, 56 - rem);
    }

    uint64_t bit_len = (uint64_t)DATA_SIZE * 8;
    for (int j = 0; j < 8; j++) {
        block[63 - j] = bit_len & 0xFF;
        bit_len >>= 8;
    }

    sha1_transform(state, block);

    for (int j = 0; j < 5; j++) {
        hash[j * 4 + 0] = (state[j] >> 24) & 0xFF;
        hash[j * 4 + 1] = (state[j] >> 16) & 0xFF;
        hash[j * 4 + 2] = (state[j] >> 8) & 0xFF;
        hash[j * 4 + 3] = state[j] & 0xFF;
    }
}


void calculer_sha1_bloc(pignoufs_bloc *bloc) {
    sha1(bloc->data, DATA_SIZE, bloc->sha1);
}

int verifier_sha1_bloc(const pignoufs_bloc *bloc) {
    uint8_t temp[SHA1_HASH_SIZE];
    sha1(bloc->data, DATA_SIZE, temp);

    printf("SHA1 RECONSTRUIT : ");
    for (int i = 0; i < SHA1_HASH_SIZE; i++) printf("%02x", temp[i]);
    printf("\n");

    printf("SHA1 STOCKÉ     : ");
    for (int i = 0; i < SHA1_HASH_SIZE; i++) printf("%02x", bloc->sha1[i]);
    printf("\n");

    for (int i = 0; i < SHA1_HASH_SIZE; i++) {
        if (bloc->sha1[i] != temp[i]) {
            return 0;
        }
    }
    return 1;
}