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
    const char *fsname = argv[2];

    if (strcmp(commande, "mkfs") == 0) {
        if (argc != 5) {
            printf("Usage: %s mkfs <fichier_conteneur> <nb_inodes> <nb_blocs>\n", argv[0]);
            return 1;
        }
        int nb_inodes = atoi(argv[3]);
        int nb_blocs = atoi(argv[4]);

        // Crée le conteneur
        pignoufs_mkfs(fsname, nb_inodes, nb_blocs);

        // Affiche le superbloc directement
        afficher_superbloc(fsname);
    }
    else if (strcmp(commande, "ls") == 0) {
        int info_l = 0;
        if (argc >= 4 && strcmp(argv[3], "-l") == 0) {
            info_l = 1;
        }
        pignoufs_ls(fsname, info_l);
    }
    else if (strcmp(commande, "afficher_superbloc") == 0) {
        afficher_superbloc(fsname);
    }
    else if (strcmp(commande, "cp") == 0 && argc >= 5) {
        const char *src = argv[3];
        const char *dest = argv[4];
        pignoufs_cp(fsname, src, dest);
    }
    else if (strcmp(commande, "df") == 0) {
        pignoufs_df(fsname);
    }
    else if (strcmp(commande, "rm") == 0 && argc >= 4) {
        const char *target = argv[3];
        pignoufs_rm(fsname, target);
    }
    else if (strcmp(commande, "lock") == 0 && argc >= 4) {
        const char *target = argv[3];
        const char mode = (argc > 4) ? argv[4][0] : 'r'; // PAR DEFAUT 'r'
        pignoufs_lock(fsname, target, mode, 1, 1);
    }
    else if (strcmp(commande, "chmod") == 0 && argc >= 4) {
        const char *target = argv[3];
        const char *mode = argv[4];
        pignoufs_chmod(fsname, target, mode);
    }
    else if (strcmp(commande, "cat") == 0 && argc >= 4) {
        const char *target = argv[3];
        pignoufs_cat(fsname, target);
    }
    else if (strcmp(commande, "add") == 0 && argc >= 5) {
        const char *src = argv[3];
        const char *dest = argv[4];
        pignoufs_add(fsname, src, dest);
    }
    else if (strcmp(commande, "sha1") == 0) {
        if (argc < 3) {
            printf("Usage: %s sha1 <fichier_conteneur> [//nom_fichier]\n", argv[0]);
            return 1;
        }
    
        const char *target_file = NULL;
    
        if (argc >= 4) {
            target_file = argv[3];
        }
    
    lancer_verification_sha1(fsname, target_file);
    }
    else if (strcmp(commande, "addinput") == 0 && argc >= 4) {
        const char *dest = argv[3];
        pignoufs_addinput(fsname, dest);
    }
    else if (strcmp(commande, "input") == 0 && argc >= 4) {
        const char *dest = argv[3];
        pignoufs_input(fsname, dest);
    }
    else {
        printf("Commande inconnue : %s\n", commande);
        return 1;
    }

    return 0;
}
