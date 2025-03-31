#include <stdio.h>
#include "pignoufs.h"
#include <string.h>
#include <stdlib.h> // pour atoi

int main(int argc, char *argv[]) {
    if (argc < 3) {
        printf("Usage: %s <commande> <fichier_conteneur> [options]\n", argv[0]);
        return 1;
    }

    const char *commande = argv[1];
    const char *filename = argv[2];

    if (strcmp(commande, "mkfs") == 0) {
        if (argc != 5) {
            printf("Usage: %s mkfs <fichier_conteneur> <nb_inodes> <nb_blocs>\n", argv[0]);
            return 1;
        }
        int nb_inodes = atoi(argv[3]);
        int nb_blocs = atoi(argv[4]);
        pignoufs_mkfs(filename, nb_inodes, nb_blocs);
        afficher_superbloc(filename);
    }
    else if (strcmp(commande, "ls") == 0) {
        const char *target_file = (argc > 3) ? argv[3] : NULL;
        pignoufs_ls(filename, target_file);
    }
    else if (strcmp(commande, "afficher_superbloc") == 0) {
        afficher_superbloc(filename);
    }
    else if (strcmp(commande, "cp") == 0 && argc == 5) {
        pignoufs_cp(argv[2], argv[3], argv[4]);
    }
    else if (strcmp(commande, "df") == 0){
        pignoufs_df(filename);
    }
    else if (strcmp(commande, "rm") == 0){
        const char *target_file = (argc > 3) ? argv[3] : NULL;
        pignoufs_rm(filename, target_file);
    }
    else {
        printf("Commande inconnue.\n");
    }

    return 0;
}
