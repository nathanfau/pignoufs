#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include "pignoufs.h"
#include <sys/stat.h>

// MKFS
void pignoufs_mkfs(const char *filename, int nb_inodes, int nb_blocs_a) {
    int fd = open(filename, O_CREAT | O_RDWR, 0666);
    if (fd == -1) {
        perror("Erreur lors de la création du conteneur");
        exit(EXIT_FAILURE);
    }

    // SUPERBLOC, TOUT EST INITIALISE AVEC LES VALEURS DE BASES SAUF nb_a CAR ON PREND EN COMPTE LE SUPERBLOC
    pignoufs_superbloc_t superbloc;
    memset(&superbloc, 0, sizeof(superbloc));
    strcpy(superbloc.magic, "pignoufs");
    superbloc.nb_i = nb_inodes;
    superbloc.nb_a = nb_blocs_a ;
    superbloc.nb_b = nb_blocs_a + 1 + nb_inodes;
    superbloc.nb_l = superbloc.nb_a;
    superbloc.nb_f = 0;

    write(fd, &superbloc, sizeof(superbloc));

    // BITMAP, ON MET CERTAINS BLOCS EN OCCUPE = 0 (le superbloc, le bitmap et les inodes)
    pignoufs_bitmap_t bitmap;
    memset(&bitmap, 0xFF, sizeof(bitmap));
    int blocs_reserves = 1 + 1 + (nb_inodes * sizeof(pignoufs_inode_t)) / BLOCK_SIZE;
    if ((nb_inodes * sizeof(pignoufs_inode_t)) % BLOCK_SIZE != 0)
        blocs_reserves += 1; // Si ça déborde un bloc

    for (int i = 0; i < blocs_reserves; i++) {
        int byte = i / 8;
        int bit = i % 8;
        bitmap.bits[byte] &= ~(1 << bit); // Marque le bloc comme occupé
    }

    write(fd, &bitmap, sizeof(bitmap));

    // INODES
    pignoufs_inode_t inode;
    memset(&inode, 0, sizeof(inode));
    for (int i = 0; i < nb_inodes; i++) {
        write(fd, &inode, sizeof(inode));
    }

    // BLOCS
    pignoufs_bloc_t bloc;
    memset(&bloc, 0, sizeof(bloc));
    for (int i = 0; i < superbloc.nb_a; i++) {
        write(fd, &bloc, sizeof(bloc));
    }

    close(fd);
    printf("Système de fichiers initialisé : %s\n", filename);
}

// AFFICHAGE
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

// LECTURE (peut etre qu'on peut juste utiliser read dans la fonction d'affichage ?????)
void lire_superbloc(const char *filename, pignoufs_superbloc_t *superbloc) {
    int fd = open(filename, O_RDONLY);
    if (fd == -1) {
        perror("Erreur lors de l'ouverture du conteneur");
        exit(EXIT_FAILURE);
    }

    read(fd, superbloc, sizeof(pignoufs_superbloc_t));
    close(fd);
}

// COMMANDE 2 = LS
void pignoufs_ls(const char *filename, const char *target_file) {
    int fd = open(filename, O_RDONLY);
    if (fd == -1) {
        perror("Erreur lors de l'ouverture du conteneur");
        exit(EXIT_FAILURE);
    }
    pignoufs_superbloc_t superbloc;
    read(fd, &superbloc, sizeof(superbloc));

    // ON DEPLACE LA TETE DE LECTURE APRES LE SUPERBLOC ET LE BITMAP
    lseek(fd, sizeof(pignoufs_superbloc_t) + sizeof(pignoufs_bitmap_t), SEEK_SET);

    printf("Liste des fichiers stockés dans %s:\n", filename);
    // COMPTEUR
    int found = 0;

    for (int i = 0; i < superbloc.nb_i; i++) {
        pignoufs_inode_t inode;
        read(fd, &inode, sizeof(inode));

        // VERIFIE SI L'INODE COURANT EST ACTIF (est ce que le premeir bit du flag =1 ?)
        if (inode.flags & 1) {
            // SI ON A PRECISE UN FICHIER CIBLE ON COMAPRE inode.nom AVEC CELUI-CI (si c'est FALSE alors on passe à l'inode suivant)
            if (target_file && strcmp(inode.nom, target_file) != 0) {
                continue;
            }

            found = 1;

            // AFFICHAGE DES INFOS DU FICHIER
            printf("Fichier : %s\n", inode.nom);
            printf("Taille : %d octets\n", inode.taille);
            
            // AFFICHAGE DATE (pas compris)
            char date_buf[32];
            time_t modif_time = inode.date_modif;
            struct tm *tm_info = localtime(&modif_time);
            strftime(date_buf, sizeof(date_buf), "%Y-%m-%d %H:%M:%S", tm_info);
            printf("   Modifié : %s\n", date_buf);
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
    pignoufs_superbloc_t superbloc;
    read(fd, &superbloc, sizeof(superbloc));


    printf("%d blocs libres (%d io libres)\n", superbloc.nb_l, superbloc.nb_l * 4);

    close(fd);
}


// COMMANDE 4 = CP
void pignoufs_cp(const char *fsname, const char *src, const char *dest) {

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

    pignoufs_superbloc_t superbloc;
    read(fd, &superbloc, sizeof(superbloc));

    // VERIFICATION DE LA PLACE DISPO
    if (nb_blocs > superbloc.nb_l) {
        fprintf(stderr, "Pas assez de blocs libres dans le conteneur.\n");
        close(fd);
        fclose(fsrc);
        return;
    }

    pignoufs_bitmap_t bitmap;
    read(fd, &bitmap, sizeof(bitmap));

    // CHERCHE UNE INODE LIBRE (de la meme maniere que tout à l'heure, en regardant le premier bit du flag)
    lseek(fd, sizeof(superbloc) + sizeof(bitmap), SEEK_SET);
    pignoufs_inode_t inode;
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

    // ON CONSTRUIT L'IONODE
    memset(&inode, 0, sizeof(inode));
    inode.flags = 1 | (1 << 1) | (1 << 2);
    inode.taille = taille;
    inode.date_crea = time(NULL);
    inode.date_modif = inode.date_crea;

    // ON ENLEVE LES "//"
    strncpy(inode.nom, dest + 2, MAX_FILENAME - 1);

    // ECRITURE
    for (int i = 0; i < nb_blocs; i++) {
        int bloc_index = -1;
        //ON PARCOUT LES BLOCS A LA RECHERCHE DE PLACE
        for (int b = 0; b < superbloc.nb_b; b++) {
            int byte = b / 8;
            int bit = b % 8;
            // QUAND ON TROUVE UNE PLACE LIBRE ON NOTE SON INDEX ET ON LE MET EN OCCUP2 ET ON PEUT BREAK LA RECHERCHE
            if (bitmap.bits[byte] & (1 << bit)) {
                bitmap.bits[byte] &= ~(1 << bit);
                bloc_index = b;
                break;
            }
        }

        if (bloc_index == -1) {
            fprintf(stderr, "Erreur : plus de blocs disponibles\n");
            break;
        }

        // ON MET LA TETE D'ECRITURE AU BON ENDROIT
        off_t bloc_offset = bloc_index * BLOCK_SIZE;
        lseek(fd, bloc_offset, SEEK_SET);

        // ON CONSTRUIT UN BLOC DE TYPE 5="données"
        pignoufs_bloc_t bloc;
        memset(&bloc, 0, sizeof(bloc));
        bloc.type = 5;

        // ON LIT + ECRIT DATA_SIZE BITS DANS LE BLOC CREE JUSTE AVANT
        size_t n = fread(bloc.data, 1, DATA_SIZE, fsrc);

        // ON ECRIT LE BLOC DANS NOTRE CONTENEUR
        write(fd, &bloc, sizeof(bloc));

        // ON AJOUTE L'ADRESSE DE CE BLOC A L'INODE DU FICHIER
        inode.blocs[i] = bloc_index;
    }

    // ON ENREGISTRE NOTRE INODE DANS LE REPERTOIRE
    off_t inode_offset = sizeof(superbloc) + sizeof(bitmap) + inode_index * sizeof(inode);
    lseek(fd, inode_offset, SEEK_SET);
    write(fd, &inode, sizeof(inode));

    // ON MET A JOUR LE BITMAP
    lseek(fd, sizeof(superbloc), SEEK_SET);
    write(fd, &bitmap, sizeof(bitmap));

    // ON MET A JOUR LE SUPERBLOC
    superbloc.nb_f++;
    superbloc.nb_l -= nb_blocs;
    lseek(fd, 0, SEEK_SET);
    write(fd, &superbloc, sizeof(superbloc));

    printf("Fichier '%s' copié sous le nom '%s' dans le conteneur.\n", src, dest+2);

    close(fd);
    fclose(fsrc);
}

// COMMANDE 5 = RM

void pignoufs_rm(const char *fsname, const char *target_file) {

    int fd = open(fsname, O_RDWR);
    if (fd == -1) {
        perror("Erreur lors de l'ouverture du conteneur");
        return;
    }

    pignoufs_superbloc_t superbloc;
    read(fd, &superbloc, sizeof(superbloc));

    pignoufs_bitmap_t bitmap;
    read(fd, &bitmap, sizeof(bitmap));

    // DEPLACE LA TETE DE LECTURE LA OU SONT RANGES LES INODES
    lseek(fd, sizeof(superbloc) + sizeof(bitmap), SEEK_SET);

    pignoufs_inode_t inode;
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
            bitmap.bits[byte] |= (1 << bit);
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
