#include <stdio.h>
#include "pignoufs.h"

int main() {
    const char *filename = "conteneur.fs";
    int nb_inodes = 100;
    int nb_blocs = 10000;

    // Initialiser le système de fichiers
    mkfs(filename, nb_inodes, nb_blocs);

    // Afficher les informations du superbloc
    afficher_superbloc(filename);

    return 0;
}