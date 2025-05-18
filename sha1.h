#ifndef SHA1_H
#define SHA1_H

#include <stdint.h>
#include <stddef.h>

#include "pignoufs.h"

// Taille du hachage SHA-1 en octets
#define SHA1_HASH_SIZE 20

// Taille d'un bloc de données (64 octets) traité par SHA-1
#define SHA1_BLOCK_SIZE 64

// Prototype de la fonction de transformation SHA-1
void sha1_transform(uint32_t state[5], const uint8_t buffer[SHA1_BLOCK_SIZE]);

// Prototype de la fonction de calcul du hachage SHA-1
void sha1(const uint8_t *data, size_t len, uint8_t hash[SHA1_HASH_SIZE]);

// Prototype de la fonction de calcul du SHA-1 pour un bloc de données
void calculer_sha1_bloc(pignoufs_bloc *bloc);

// Prototype de la fonction de vérification du SHA-1 pour un bloc de données
int verifier_sha1_bloc(const pignoufs_bloc *bloc);

int verifier_sha1_superbloc(const pignoufs_superbloc *sb);

void calculer_sha1_superbloc(pignoufs_superbloc *sb);

int verifier_sha1_fichier(const pignoufs_fs *fs, const pignoufs_inode_data *inode);

#endif // SHA1_H
