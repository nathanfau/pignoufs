#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/types.h>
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

    for (int i = 0; i < SHA1_HASH_SIZE; i++) {
        if (bloc->sha1[i] != temp[i]) {
            return 0;
        }
    }
    return 1;
}

int verif_sha1_inode(int fd, pignoufs_superbloc superbloc, const pignoufs_inode *inode) {
    // 🔹 1. Blocs directs
    for (int j = 0; j < INODE_BLOCKS && inode->blocs[j] != 0; j++) {
        pignoufs_bloc bloc;
        off_t offset = sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap) +
                       superbloc.nb_i * sizeof(pignoufs_inode) +
                       inode->blocs[j] * sizeof(pignoufs_bloc);
        lseek(fd, offset, SEEK_SET);
        read(fd, &bloc, sizeof(bloc));

        if (!verifier_sha1_bloc(&bloc)) {
            fprintf(stderr, "Bloc direct %d invalide (SHA1 non conforme)\n", j);
            return 0;
        }
    }

    // 🔹 2. Indirection simple ou double
    if (inode->bloc_indir != 0) {
        int32_t table[1024];
        off_t indir_offset = sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap) +
                             superbloc.nb_i * sizeof(pignoufs_inode) +
                             inode->bloc_indir * sizeof(pignoufs_bloc);
        lseek(fd, indir_offset, SEEK_SET);
        read(fd, table, sizeof(table));

        for (int i = 0; i < 1024; i++) {
            if (table[i] == 0)
                break;

            // tentative lecture directe
            off_t direct_offset = sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap) +
                                  superbloc.nb_i * sizeof(pignoufs_inode) +
                                  table[i] * sizeof(pignoufs_bloc);
            lseek(fd, direct_offset, SEEK_SET);
            pignoufs_bloc bloc_test;
            read(fd, &bloc_test, sizeof(bloc_test));

            // Si type != 5 ou 6 → on suppose une table indirecte (double indirection)
            if (bloc_test.type != 5 && bloc_test.type != 6) {
                int32_t sous_table[1024];
                lseek(fd, direct_offset, SEEK_SET);
                read(fd, sous_table, sizeof(sous_table));

                for (int j = 0; j < 1024; j++) {
                    if (sous_table[j] == 0)
                        break;

                    off_t final_offset = sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap) +
                                         superbloc.nb_i * sizeof(pignoufs_inode) +
                                         sous_table[j] * sizeof(pignoufs_bloc);
                    lseek(fd, final_offset, SEEK_SET);
                    pignoufs_bloc bloc_final;
                    read(fd, &bloc_final, sizeof(bloc_final));

                    if (!verifier_sha1_bloc(&bloc_final)) {
                        fprintf(stderr, "Bloc indirect double %d/%d invalide (SHA1)\n", i, j);
                        return 0;
                    }
                }

            } else {
                // simple indirection
                if (!verifier_sha1_bloc(&bloc_test)) {
                    fprintf(stderr, "Bloc indirect simple %d invalide (SHA1)\n", i);
                    return 0;
                }
            }
        }
    }

    return 1;
}