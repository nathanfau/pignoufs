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

        // Crée le conteneur
        pignoufs_mkfs(filename, nb_inodes, nb_blocs);

        // Affiche le superbloc directement
        afficher_superbloc(filename);
    }
    else if (strcmp(commande, "ls") == 0) {
        const char *target_file = (argc > 3) ? argv[3] : NULL;
        pignoufs_ls(filename, target_file);
    }
    else if (strcmp(commande, "afficher_superbloc") == 0) {
        afficher_superbloc(filename);
    }
    else if (strcmp(commande, "cp") == 0 && argc >= 5) {
        const char *dest = argv[3];
        const char *src = argv[4];
        pignoufs_cp(filename, dest, src);
    }
    else if (strcmp(commande, "df") == 0) {
        pignoufs_df(filename);
    }
    else if (strcmp(commande, "rm") == 0 && argc >= 4) {
        const char *target = argv[3];
        pignoufs_rm(filename, target);
    }
    else if (strcmp(commande, "chmod") == 0 && argc >= 5) {
        const char *target = argv[3];
        const char *mode = argv[4];
        pignoufs_chmod(filename, target, mode);
    }   
    else if (strcmp(commande, "cat") == 0 && argc >= 4) {
        const char *target = argv[3];
        pignoufs_cat(filename, target);
    }    
    else if (strcmp(commande, "lock") == 0 && argc >= 4) {
        const char *target = argv[3];
        const char mode = (argc > 4) ? argv[4][0] : 'r'; // PAR DEFAUT 'r'
        pignoufs_lock(filename, target, mode, 1);
    }
    /*else if (strcmp(commande, "lock") == 0 && argc >= 4) {
        const char *target = argv[3];
        const char *mode = (argc > 4) ? argv[4] : "r"; // PAR DEFAUT 'r'
        pignoufs_lock(filename, target, mode);
    }*/
    else {
        printf("Commande inconnue : %s\n", commande);
        return 1;
    }

    return 0;
}
