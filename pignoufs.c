#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include "pignoufs.h"
#include "sha1.h"
#include <sys/stat.h>

// MKFS
void pignoufs_mkfs(const char *filename, int nb_inodes, int nb_blocs_a) {
    int fd = open(filename, O_CREAT | O_RDWR, 0666);
    if (fd == -1) {
        perror("Erreur lors de la création du conteneur");
        exit(EXIT_FAILURE);
    }

    // SUPERBLOC, TOUT EST INITIALISE AVEC LES VALEURS DE BASES SAUF nb_a CAR ON PREND EN COMPTE LE SUPERBLOC
    pignoufs_superbloc superbloc;
    memset(&superbloc, 0, sizeof(superbloc));
    strcpy(superbloc.magic, "pignoufs");
    superbloc.nb_i = nb_inodes;
    superbloc.nb_a = nb_blocs_a ;
    superbloc.nb_b = nb_blocs_a + 1 + nb_inodes;
    superbloc.nb_l = superbloc.nb_a;
    superbloc.nb_f = 0;

    write(fd, &superbloc, sizeof(superbloc));

    // BITMAP, ON MET CERTAINS BLOCS EN OCCUPE = 0 (le superbloc, le bitmap et les inodes)
    pignoufs_bitmap bitmap;
    memset(&bitmap, 0xFF, sizeof(bitmap));
    int blocs_reserves = 1 + 1 + (nb_inodes * sizeof(pignoufs_inode)) / BLOCK_SIZE;
    if ((nb_inodes * sizeof(pignoufs_inode)) % BLOCK_SIZE != 0)
        blocs_reserves += 1; // Si ça déborde un bloc

    for (int i = 0; i < blocs_reserves; i++) {
        int byte = i / 8;
        int bit = i % 8;
        bitmap.octets[byte] &= ~(1 << bit); // Marque le bloc comme occupé
    }

    write(fd, &bitmap, sizeof(bitmap));

    // INODES
    pignoufs_inode inode;
    memset(&inode, 0, sizeof(inode));
    for (int i = 0; i < nb_inodes; i++) {
        write(fd, &inode, sizeof(inode));
    }

    // BLOCS
    pignoufs_bloc bloc;
    memset(&bloc, 0, sizeof(bloc));
    for (int i = 0; i < superbloc.nb_a; i++) {
        write(fd, &bloc, sizeof(bloc));
    }

    close(fd);
    printf("Système de fichiers initialisé : %s\n", filename);
}

// AFFICHAGE
void afficher_superbloc(const char *filename) {
    pignoufs_superbloc superbloc;
    lire_superbloc(filename, &superbloc);

    printf("=== SUPERBLOC ===\n");
    printf("Magic number : %s\n", superbloc.magic);
    printf("Nombre total de blocs : %d\n", superbloc.nb_b);
    printf("Nombre total d'inodes : %d\n", superbloc.nb_i);
    printf("Nombre de blocs allouables : %d\n", superbloc.nb_a);
    printf("Nombre de blocs libres : %d\n", superbloc.nb_l);
    printf("Nombre de fichiers : %d\n", superbloc.nb_f);
}

// LECTURE (peut etre qu'on peut juste utiliser read dans la fonction d'affichage ?????)
void lire_superbloc(const char *filename, pignoufs_superbloc *superbloc) {
    int fd = open(filename, O_RDONLY);
    if (fd == -1) {
        perror("Erreur lors de l'ouverture du conteneur");
        exit(EXIT_FAILURE);
    }

    read(fd, superbloc, sizeof(pignoufs_superbloc));
    close(fd);
}

// COMMANDE 2 = LS
void pignoufs_ls(const char *filename, const char *target_file) {
    int fd = open(filename, O_RDONLY);
    if (fd == -1) {
        perror("Erreur lors de l'ouverture du conteneur");
        exit(EXIT_FAILURE);
    }

    pignoufs_superbloc superbloc;
    read(fd, &superbloc, sizeof(superbloc));

    lseek(fd, sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap), SEEK_SET);


    printf("Liste des fichiers stockés dans %s:\n", filename);
    int found = 0;

    for (int i = 0; i < superbloc.nb_i; i++) {
        pignoufs_inode inode;
        read(fd, &inode, sizeof(inode));

        if ((inode.flags & 1) && strncmp(inode.nom, "//", 2) == 0) {
            if (target_file && strcmp(inode.nom, target_file) != 0) {
                continue;
            }

            printf("Fichier : %s\n", inode.nom);
            printf("Taille : %d octets\n", inode.taille);

            char *modif = ctime((time_t*)&inode.date_modif);
            if (modif) {
                modif[strlen(modif) - 1] = '\0'; // remove newline
                printf("   Modifié : %s\n", modif);
            }

            int bloc_valide = 1;

            for (int j = 0; j < INODE_BLOCKS && inode.blocs[j] != 0; j++) {
                pignoufs_bloc bloc;
                off_t offset = sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap) + superbloc.nb_i * sizeof(pignoufs_inode) + inode.blocs[j] * sizeof(pignoufs_bloc);
                lseek(fd, offset, SEEK_SET);
                read(fd, &bloc, sizeof(bloc));

                if (!verifier_sha1_bloc(&bloc)) {
                    fprintf(stderr, "Bloc %d invalide (SHA1 non conforme)\n", j);
                    bloc_valide = 0;
                }
            }

            if (bloc_valide) {
                printf("Intégrité vérifiée (SHA1 conforme)\n");
            } else {
                printf("fichier corrompu !\n");
            }


            found = 1;
        }
    }

    if (!found) {
        printf("Aucun fichier trouvé.\n");
    }

    close(fd);
}

// COMMANDE 3 = DF
void pignoufs_df(const char *fsname) {
    int fd = open(fsname, O_RDONLY);
    if (fd == -1) {
        perror("Erreur lors de l'ouverture du conteneur");
        return;
    }

    //JE CONSTRUIT LES 2 STRUCT QUE JE VAIS LIRE
    pignoufs_superbloc superbloc;
    read(fd, &superbloc, sizeof(superbloc));


    printf("%d blocs libres (%d io libres)\n", superbloc.nb_l, superbloc.nb_l * 4);

    close(fd);
}


// COMMANDE 4 = CP
void pignoufs_cp(const char *fsname, const char *src, const char *dest) {

    if (strncmp(dest, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom de fichier interne doit commencer par '//'.\n");
        return;
    }

    FILE *fsrc = fopen(src, "rb");
    if (!fsrc) {
        perror("Impossible d’ouvrir le fichier source");
        return;
    }

    // UTILISE LA struct stat POUR RECUPERER LA TAILLE DU FICHIER A COPIER
    struct stat st;
    stat(src, &st);
    int taille = st.st_size;
    int nb_blocs = (taille + DATA_SIZE - 1) / DATA_SIZE;

    int fd = open(fsname, O_RDWR);
    if (fd == -1) {
        perror("Erreur lors de l'ouverture du conteneur");
        fclose(fsrc);
        return;
    }

    pignoufs_superbloc superbloc;
    read(fd, &superbloc, sizeof(superbloc));

    pignoufs_bitmap bitmap;
    read(fd, &bitmap, sizeof(bitmap));

    // VERIFICATION DE LA PLACE DISPO
    if (nb_blocs > superbloc.nb_l) {
        fprintf(stderr, "Pas assez de blocs libres dans le conteneur.\n");
        close(fd);
        fclose(fsrc);
        return;
    }

    // CHERCHE UNE INODE LIBRE (de la meme maniere que tout à l'heure, en regardant le premier bit du flag)
    lseek(fd, sizeof(superbloc) + sizeof(bitmap), SEEK_SET);
    pignoufs_inode inode;
    int inode_index = -1;
    for (int i = 0; i < superbloc.nb_i; i++) {
        read(fd, &inode, sizeof(inode));
        if (!(inode.flags & 1)) {
            inode_index = i;
            break;
        }
    }

    if (inode_index == -1) {
        fprintf(stderr, "Aucune inode libre disponible\n");
        close(fd);
        fclose(fsrc);
        return;
    }

    // ON CONSTRUIT L'INODE
    memset(&inode, 0, sizeof(inode));
    inode.flags = 1 | (1 << 1) | (1 << 2); // utilisé + rw
    inode.taille = taille;
    inode.date_crea = time(NULL);
    inode.date_modif = inode.date_crea;

    // ON ENLEVE LES "//"
    strncpy(inode.nom, dest, MAX_FILENAME - 1);
    inode.nom[MAX_FILENAME - 1] = '\0';

    // BOUCLE QUI COPIE CHAQUE BLOC
    for (int i = 0; i < nb_blocs; i++) {
        // CHERCHE UN BLOC LIBRE
        int bloc_index = -1;
        for (int j = 0; j < superbloc.nb_a; j++) {
            int byte = j / 8;
            int bit = j % 8;
            if (bitmap.octets[byte] & (1 << bit)) {
                bitmap.octets[byte] &= ~(1 << bit);
                bloc_index = j;
                break;
            }
        }

        if (bloc_index == -1) {
            fprintf(stderr, "Erreur : plus de blocs libres pendant la copie.\n");
            break;
        }

        inode.blocs[i] = bloc_index;

        pignoufs_bloc bloc;
        memset(&bloc, 0, sizeof(bloc));
        size_t n = fread(bloc.data, 1, DATA_SIZE, fsrc);
        calculer_sha1_bloc(&bloc);

        // ÉCRIT LE BLOC DANS LE CONTENEUR
        off_t offset = sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap) + superbloc.nb_i * sizeof(pignoufs_inode) + bloc_index * sizeof(pignoufs_bloc);
        lseek(fd, offset, SEEK_SET);
        write(fd, &bloc, sizeof(bloc));
    }

    // MET À JOUR L'INODE ET LE BITMAP
    lseek(fd, sizeof(superbloc), SEEK_SET);
    write(fd, &bitmap, sizeof(bitmap));

    lseek(fd, sizeof(superbloc) + sizeof(bitmap) + inode_index * sizeof(pignoufs_inode), SEEK_SET);
    write(fd, &inode, sizeof(inode));

    // MET À JOUR LE SUPERBLOC
    superbloc.nb_f++;
    superbloc.nb_l -= nb_blocs;
    lseek(fd, 0, SEEK_SET);
    write(fd, &superbloc, sizeof(superbloc));

    fclose(fsrc);
    close(fd);

    printf("Fichier '%s' copié sous le nom '%s' dans le conteneur.\n", src, dest);
}


// COMMANDE 5 = RM
void pignoufs_rm(const char *fsname, const char *target_file) {

    int fd = open(fsname, O_RDWR);
    if (fd == -1) {
        perror("Erreur lors de l'ouverture du conteneur");
        return;
    }

    pignoufs_superbloc superbloc;
    read(fd, &superbloc, sizeof(superbloc));

    pignoufs_bitmap bitmap;
    read(fd, &bitmap, sizeof(bitmap));

    // DEPLACE LA TETE DE LECTURE LA OU SONT RANGES LES INODES
    lseek(fd, sizeof(superbloc) + sizeof(bitmap), SEEK_SET);

    pignoufs_inode inode;
    int inode_index = -1;

    // ON CHERCHE L'INODE QUI A POUR NOM "target_file" ET ON NOTE SON INDEX
    for (int i = 0; i < superbloc.nb_i; i++) {
        read(fd, &inode, sizeof(inode));
        if ((inode.flags & 1) && strcmp(inode.nom, target_file) == 0) {
            inode_index = i;
            break;
        }
    }

    if (inode_index == -1) {
        fprintf(stderr, "Fichier '%s' non trouvé.\n", target_file);
        close(fd);
        return;
    }

    // ON VIDE LES BLOCS UTILISES (on sait où ils sont avec l'attribut inode.blocs[i] voir struct)
    int nb_blocs = (inode.taille + DATA_SIZE - 1) / DATA_SIZE;
    for (int i = 0; i < nb_blocs; i++) {
        int b = inode.blocs[i];
        if (b >= 0) {
            int byte = b / 8;
            int bit = b % 8;
            // ON MET A JOUR LE BITMAP
            bitmap.octets[byte] |= (1 << bit);
        }
    }

    // ON MET A JOUR L'INODE
    memset(&inode, 0, sizeof(inode));

    // ON ECRIT PAR DESSUS L4ANCIENNE
    off_t inode_offset = sizeof(superbloc) + sizeof(bitmap) + inode_index * sizeof(inode);
    lseek(fd, inode_offset, SEEK_SET);
    write(fd, &inode, sizeof(inode));

    // ON MET A JOUR LE SUPERBLOC
    superbloc.nb_f--;
    superbloc.nb_l += nb_blocs;

    // ON ECRUIT PAR DESSUS LE SUPERBLOC ET LE BITMAP
    lseek(fd, 0, SEEK_SET);
    write(fd, &superbloc, sizeof(superbloc));

    lseek(fd, sizeof(superbloc), SEEK_SET);
    write(fd, &bitmap, sizeof(bitmap));

    printf("Fichier '%s' supprimé avec succès.\n", target_file);

    close(fd);
}
