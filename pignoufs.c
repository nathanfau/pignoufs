#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "pignoufs.h"

// Initialisation du système de fichiers
void mkfs(const char *filename, int nb_inodes, int nb_blocs) {
    int fd = open(filename, O_CREAT | O_RDWR, 0666);
    if (fd == -1) {
        perror("Erreur lors de la création du conteneur");
        exit(EXIT_FAILURE);
    }

    // Création du superbloc
    pignoufs_superbloc_t superbloc;
    memset(&superbloc, 0, sizeof(superbloc));
    strcpy(superbloc.magic, "pignoufs");
    superbloc.nb_b = nb_blocs;
    superbloc.nb_i = nb_inodes;
    superbloc.nb_a = nb_blocs - 1 - (nb_inodes / (BLOCK_SIZE / sizeof(pignoufs_inode_t)));
    superbloc.nb_l = superbloc.nb_a;
    superbloc.nb_f = 0;

    // Écriture du superbloc
    write(fd, &superbloc, sizeof(superbloc));

    // Création des bitmaps
    pignoufs_bitmap_t bitmap;
    memset(&bitmap, 0xFF, sizeof(bitmap)); // Tous les blocs libres au départ
    write(fd, &bitmap, sizeof(bitmap));

    // Création des inodes (initialement vides)
    pignoufs_inode_t inode;
    memset(&inode, 0, sizeof(inode));
    for (int i = 0; i < nb_inodes; i++) {
        write(fd, &inode, sizeof(inode));
    }

    // Création des blocs de données (vides)
    pignoufs_bloc_t bloc;
    memset(&bloc, 0, sizeof(bloc));
    for (int i = 0; i < superbloc.nb_a; i++) {
        write(fd, &bloc, sizeof(bloc));
    }

    close(fd);
    printf("Système de fichiers initialisé : %s\n", filename);
}

// Lecture et affichage du Superbloc
void afficher_superbloc(const char *filename) {
    pignoufs_superbloc_t superbloc;
    lire_superbloc(filename, &superbloc);

    printf("=== SUPERBLOC ===\n");
    printf("Magic number : %s\n", superbloc.magic);
    printf("Nombre total de blocs : %d\n", superbloc.nb_b);
    printf("Nombre total d'inodes : %d\n", superbloc.nb_i);
    printf("Nombre de blocs allouables : %d\n", superbloc.nb_a);
    printf("Nombre de blocs libres : %d\n", superbloc.nb_l);
    printf("Nombre de fichiers : %d\n", superbloc.nb_f);
}

// Fonction pour lire le superbloc depuis le fichier conteneur
void lire_superbloc(const char *filename, pignoufs_superbloc_t *superbloc) {
    int fd = open(filename, O_RDONLY);
    if (fd == -1) {
        perror("Erreur lors de l'ouverture du conteneur");
        exit(EXIT_FAILURE);
    }

    read(fd, superbloc, sizeof(pignoufs_superbloc_t));
    close(fd);
}