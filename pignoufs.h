#ifndef PIGNOUFS_H
#define PIGNOUFS_H

#include <stdint.h>

#define BLOCK_SIZE 4096      // Taille d'un bloc (4Ko)
#define DATA_SIZE 4000       // Taille réelle des données dans un bloc
#define MAX_INODES 100       // Nombre maximum d'inodes
#define MAX_BLOCKS 10000     // Nombre total de blocs dans le système
#define MAX_FILENAME 255     // Taille max du nom de fichier
#define INODE_BLOCKS 900     // Nombre d'adresses de blocs directes dans une inode

// Définition du Superbloc
typedef struct {
    char magic[8];          // Signature du système ("pignoufs")
    int32_t nb_b;          // Nombre total de blocs
    int32_t nb_i;          // Nombre total d'inodes
    int32_t nb_a;          // Nombre total de blocs allouables
    int32_t nb_l;          // Nombre de blocs libres
    int32_t nb_f;          // Nombre de fichiers existants
    char zero[3972];       // Remplissage pour alignement
} pignoufs_superbloc;

// Définition du Bitmap des blocs libres
typedef struct {
    uint8_t octets[4000];     // Chaque bit représente un bloc (1 = libre, 0 = occupé)
    char unused[96];        // Alignement
} pignoufs_bitmap;

// Définition de l'Inode (métadonnées d'un fichier)
typedef struct {
    int32_t flags;           // Permissions et types (lecture/écriture/répertoire)
    int32_t taille;          // Taille du fichier en octets
    int32_t date_crea;       // Date de création (timestamp)
    int32_t date_modif;      // Date de modification
    char nom[MAX_FILENAME];  // Nom du fichier (max 255 caractères)
    int32_t blocs[INODE_BLOCKS]; // Liste des blocs où sont stockées les données du fichier
    int32_t bloc_indir;     // Bloc d’indirection simple ou double (si fichier trop gros)
    char extension[120];     // Extensions possibles
} pignoufs_inode;

// Définition d'un bloc de données
typedef struct {
    uint8_t data[DATA_SIZE];   // Données du fichier (4000 octets)
    uint8_t sha1[20];         // Empreinte SHA1 pour intégrité
    int32_t type;          // Type de bloc (données, inode, bitmap, etc.)
    char unused[72];       // Alignement
} pignoufs_bloc;

// Fonctions de gestion du système de fichiers
void pignoufs_mkfs(const char *filename, int nb_inodes, int nb_blocs);
void afficher_superbloc(const char *filename);
void lire_superbloc(const char *filename, pignoufs_superbloc *superbloc);
void ecrire_bloc(int fd, pignoufs_superbloc superbloc, int bloc_index, const pignoufs_bloc *bloc);
int trouver_bloc_libre(pignoufs_bitmap *bitmap, int nb_blocs_allouables);
void pignoufs_ls(const char *filename, const char *target_file);
void pignoufs_cp(const char *fsname, const char *src, const char *dest);
void pignoufs_df(const char *fsname);
void pignoufs_rm(const char *fsname, const char *dest);


#endif // PIGNOUFS_H