#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include "pignoufs.h"
#include "sha1.h"
#include <sys/stat.h>
#include <stdint.h>

// Implémentation de SHA1
// Sources : 
// Premier jet : https://openclassrooms.com/forum/sujet/sha1-en-c-77019 
// Normes NIST : https://csrc.nist.gov/pubs/fips/180-4/upd1/final

#define SHA1_ROTL(x,n) (((x) << (n)) | ((x) >> (32 - (n))))

void sha1_transform(uint32_t state[5], const uint8_t buffer[64]) {
    uint32_t a, b, c, d, e, t, w[80];
    for (int i = 0; i < 16; i++) {
        w[i] = (buffer[i * 4 + 3] << 24) | (buffer[i * 4 + 2] << 16) |
               (buffer[i * 4 + 1] << 8) | (buffer[i * 4 + 0]);
    }
    for (int i = 16; i < 80; i++) {
        w[i] = SHA1_ROTL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    a = state[0]; b = state[1]; c = state[2]; d = state[3]; e = state[4];
    for (int i = 0; i < 80; i++) {
        if (i < 20)
            t = SHA1_ROTL(a,5) + ((b & c) | ((~b) & d)) + e + w[i] + 0x5A827999;
        else if (i < 40)
            t = SHA1_ROTL(a,5) + (b ^ c ^ d) + e + w[i] + 0x6ED9EBA1;
        else if (i < 60)
            t = SHA1_ROTL(a,5) + ((b & c) | (b & d) | (c & d)) + e + w[i] + 0x8F1BBCDC;
        else
            t = SHA1_ROTL(a,5) + (b ^ c ^ d) + e + w[i] + 0xCA62C1D6;
        e = d; d = c; c = SHA1_ROTL(b, 30); b = a; a = t;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d; state[4] += e;
}

void sha1(const uint8_t *data, size_t len, uint8_t hash[20]) {
    uint32_t state[5] = {
        0x67452301, 0xEFCDAB89, 0x98BADCFE,
        0x10325476, 0xC3D2E1F0
    };
    uint8_t buffer[64];
    size_t i;
    for (i = 0; i + 64 <= len; i += 64) {
        sha1_transform(state, data + i);
    }
    size_t r = len - i;
    memcpy(buffer, data + i, r);
    buffer[r++] = 0x80;
    if (r > 56) {
        memset(buffer + r, 0, 64 - r);
        sha1_transform(state, buffer);
        memset(buffer, 0, 56);
    } else {
        memset(buffer + r, 0, 56 - r);
    }
    uint64_t total_bits = len * 8;
    for (int j = 0; j < 8; j++) {
        buffer[63 - j] = total_bits & 0xFF;
        total_bits >>= 8;
    }
    sha1_transform(state, buffer);
    for (int j = 0; j < 5; j++) {
        hash[j * 4 + 0] = state[j] & 0xFF;
        hash[j * 4 + 1] = (state[j] >> 8) & 0xFF;
        hash[j * 4 + 2] = (state[j] >> 16) & 0xFF;
        hash[j * 4 + 3] = (state[j] >> 24) & 0xFF;
    }
}


void calculer_sha1_bloc(pignoufs_bloc_t *bloc) {
    sha1((uint8_t *)bloc->data, DATA_SIZE, (uint8_t *)bloc->sha1);
}

int verifier_sha1_bloc(const pignoufs_bloc_t *bloc) {
    uint8_t hash_calcule[20];
    sha1((const uint8_t *)bloc->data, DATA_SIZE, hash_calcule);
    return memcmp(bloc->sha1, hash_calcule, 20) == 0;
}