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
    int blocs_reserves = 1 + 1 + nb_inodes;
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

// POUR ECRIRE UN BLOC (utile notamment dans CP)
void ecrire_bloc(int fd, pignoufs_superbloc superbloc, int bloc_index, const pignoufs_bloc *bloc) {
    off_t offset = sizeof(pignoufs_superbloc)
                 + sizeof(pignoufs_bitmap)
                 + superbloc.nb_i * sizeof(pignoufs_inode)
                 + bloc_index * sizeof(pignoufs_bloc);

    if (lseek(fd, offset, SEEK_SET) == -1) {
        perror("Erreur de positionnement lors de l'écriture d'un bloc");
        exit(EXIT_FAILURE);
    }

    if (write(fd, bloc, sizeof(pignoufs_bloc)) != sizeof(pignoufs_bloc)) {
        perror("Erreur d'écriture d'un bloc");
        exit(EXIT_FAILURE);
    }
}

// POUR TROUVER UN BLOC (destiné à etre de type 5,6 ou 7) libre (utilse notamment dans CP)
int trouver_bloc_libre(pignoufs_bitmap *bitmap, int nb_blocs) {
    for (int i = 0; i < nb_blocs; i++) {
        int byte = i / 8;
        int bit = i % 8;
        if (bitmap->octets[byte] & (1 << bit)) {
            bitmap->octets[byte] &= ~(1 << bit); // le marquer comme occupé
            return i;
        }
    }
    return -1; // Aucun bloc libre trouvé
}

//TOUT EST DANS LE NOM DE LA FONCTION
int trouver_inode_par_nom(int fd, pignoufs_superbloc superbloc, const char *nom) {

    pignoufs_inode inode;
    off_t base = sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap);

    for (int i = 0; i < superbloc.nb_i; i++) {
        lseek(fd, base + i * sizeof(pignoufs_inode), SEEK_SET);
        read(fd, &inode, sizeof(pignoufs_inode));

        if (strncmp(inode.nom, nom, MAX_FILENAME) == 0) {
            return i;
        }
    }
    return -1;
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
        off_t offset = sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap) + i * sizeof(pignoufs_inode);
        lseek(fd, offset, SEEK_SET);
        ssize_t r = read(fd, &inode, sizeof(inode));

        if (r != sizeof(inode)) {
            fprintf(stderr, "Erreur lors de la lecture de l’inode %d\n", i);
            continue;
        }

        if ((inode.flags & 1)) {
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

            if (verif_sha1_inode(fd, superbloc, &inode)) {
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
void pignoufs_cp(const char *fsname, const char *dest, const char *src) {
    if (strncmp(dest, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom de fichier interne doit commencer par '//'.\n");
        return;
    }

    int interne;
    FILE *fsrc = NULL;

    if (strncmp(src, "//", 2) == 0) {
        interne = 1;
    } else {
        interne = 0;
        fsrc = fopen(src, "rb");
        if (!fsrc) {
            perror("Impossible d’ouvrir le fichier source");
            return;
        }
    }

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

    int taille;
    
    pignoufs_inode inode_src;
    if (interne) {
        const char *clean_name = src + 2;
        int inode_src_index = trouver_inode_par_nom(fd, superbloc, clean_name);
        if (inode_src_index == -1) {
            fprintf(stderr, "Fichier source interne introuvable.\n");
            close(fd);
            return;
        }
        lseek(fd, sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap) + inode_src_index * sizeof(pignoufs_inode), SEEK_SET);
        read(fd, &inode_src, sizeof(pignoufs_inode));
        taille = inode_src.taille;
    } else {
        fsrc = fopen(src, "rb");
        if (!fsrc) {
            perror("Impossible d'ouvrir le fichier source");
            close(fd);
            return;
        }
        struct stat st;
        stat(src, &st);
        taille = st.st_size;
        printf("Taille du fichier externe : %d octets\n", taille);
    }

    // BESOIN REEL EN NOMBRE DE BLOCS
    int nb_blocs = (taille + DATA_SIZE - 1) / DATA_SIZE;
    int blocs_t4 = nb_blocs <= 900 ? nb_blocs : 900;
    int restants = nb_blocs - blocs_t4;
    int blocs_t6 = (restants > 0) ? (restants + 999) / 1000 : 0;
    int blocs_t7 = (blocs_t6 > 1) ? 1 : 0;
    int blocs_total = nb_blocs + blocs_t6 + blocs_t7;

    if (blocs_total > superbloc.nb_l) {
        fprintf(stderr, "Pas assez de blocs libres dans le conteneur.\n");
        close(fd);
        fclose(fsrc);
        return;
    }

    // ON PREPARE L'INODE
    pignoufs_inode inode_dest;
    memset(&inode_dest, 0, sizeof(inode_dest));
    inode_dest.flags = 1 | (1 << 1) | (1 << 2);
    inode_dest.taille = taille;
    inode_dest.date_crea = time(NULL);
    inode_dest.date_modif = inode_dest.date_crea;
    strncpy(inode_dest.nom, dest+2, MAX_FILENAME - 1);
    inode_dest.nom[MAX_FILENAME - 1] = '\0';

    // TROUVER UNE INODE LIBRE
    lseek(fd, sizeof(superbloc) + sizeof(bitmap), SEEK_SET);
    int inode_dest_index = -1;
    pignoufs_inode temp;
    for (int i = 0; i < superbloc.nb_i; i++) {
        read(fd, &temp, sizeof(pignoufs_inode));
        if (!(temp.flags & 1)) {
            inode_dest_index = i;
            break;
        }
    }
    if (inode_dest_index == -1) {
        fprintf(stderr, "Aucune inode libre disponible\n");
        close(fd);
        fclose(fsrc);
        return;
    }

    pignoufs_bloc current_bloc;
    memset(&current_bloc, 0, sizeof(current_bloc));

    // BLOC DE DONNEES = TYPE 5
    for (int i = 0; i < blocs_t4; i++) {
        int bloc_index = trouver_bloc_libre(&bitmap, superbloc.nb_b);
        if (bloc_index == -1) {
            fprintf(stderr, "Erreur : plus de blocs libres (directs).\n");
            return;
        }

        if (interne) {
            int bloc_source = inode_src.blocs[i];
            lseek(fd, bloc_source * BLOCK_SIZE, SEEK_SET);
            read(fd, current_bloc.data, DATA_SIZE);
        } else {
            fread(current_bloc.data, 1, DATA_SIZE, fsrc);
        }

        calculer_sha1_bloc(&current_bloc);
        current_bloc.type = 5;

        inode_dest.blocs[i] = bloc_index;
        ecrire_bloc(fd, superbloc, bloc_index, &current_bloc);
    }

    // BLOC INDERECTION SIMPLE = TYPE 6
    int32_t a7[1000];
    for (int i = 0; i < 1000; i++) a7[i] = -1;

    for (int i = 0; i < blocs_t6; i++) {
        int bloc_t6_index = trouver_bloc_libre(&bitmap, superbloc.nb_b);
        if (bloc_t6_index == -1) {
            fprintf(stderr, "Erreur : plus de blocs libres (indirection simple).\n");
            return;
        }

        pignoufs_bloc bloc6;
        memset(&bloc6, 0, sizeof(bloc6));
        bloc6.type = 6;
        int32_t *a6 = (int32_t *)bloc6.data;
        for (int j = 0; j < 1000; j++) a6[j] = -1;

        for (int j = 0; j < 1000 && restants > 0; j++) {
            int bloc_index = trouver_bloc_libre(&bitmap, superbloc.nb_b);
            if (bloc_index == -1) {
                fprintf(stderr, "Erreur : plus de blocs libres (directs).\n");
                return;
            }

            if (interne) {
                int bloc_source = inode_src.blocs[i];
                lseek(fd, bloc_source * BLOCK_SIZE, SEEK_SET);
                read(fd, current_bloc.data, DATA_SIZE);
            } else {
                fread(current_bloc.data, 1, DATA_SIZE, fsrc);
            }

            calculer_sha1_bloc(&current_bloc);
            current_bloc.type = 5;
            ecrire_bloc(fd, superbloc, bloc_index, &current_bloc);

            a6[j] = bloc_index;
            restants--;
        }

        ecrire_bloc(fd, superbloc, bloc_t6_index, &bloc6);

        if (blocs_t7 == 0) {
            inode_dest.bloc_indir = bloc_t6_index;
        } else {
            a7[i] = bloc_t6_index;
        }
    }

    // BLOC INDIRECTION DOUBLE = TYPE 7
    if (blocs_t7 == 1) {
        int bloc_t7_index = trouver_bloc_libre(&bitmap, superbloc.nb_b);
        if (bloc_t7_index == -1) {
            fprintf(stderr, "Erreur : plus de blocs libres (indirection double).\n");
            return;
        }

        pignoufs_bloc bloc7;
        memset(&bloc7, 0, sizeof(bloc7));
        bloc7.type = 7;
        int32_t *b7 = (int32_t *)bloc7.data;
        for (int i = 0; i < 1000; i++) b7[i] = a7[i];

        ecrire_bloc(fd, superbloc, bloc_t7_index, &bloc7);
        inode_dest.bloc_indir = bloc_t7_index;
    }

    // === Écriture finale des structures ===    
    lseek(fd, sizeof(superbloc) + sizeof(bitmap) + inode_dest_index * sizeof(pignoufs_inode), SEEK_SET);
    write(fd, &inode_dest, sizeof(inode_dest));
    lseek(fd, sizeof(superbloc), SEEK_SET);
    write(fd, &bitmap, sizeof(bitmap));
    superbloc.nb_f++;
    superbloc.nb_l -= blocs_total;
    lseek(fd, 0, SEEK_SET);
    write(fd, &superbloc, sizeof(superbloc));

    if (!interne && fsrc) {
        fclose(fsrc);
    }    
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
    int inode_dest_index = -1;

    // ON CHERCHE L'INODE QUI A POUR NOM "target_file" ET ON NOTE SON INDEX
    for (int i = 0; i < superbloc.nb_i; i++) {
        read(fd, &inode, sizeof(inode));
        if ((inode.flags & 1) && strcmp(inode.nom, target_file) == 0) {
            inode_dest_index = i;
            break;
        }
    }

    if (inode_dest_index == -1) {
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
    off_t inode_offset = sizeof(superbloc) + sizeof(bitmap) + inode_dest_index * sizeof(inode);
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
