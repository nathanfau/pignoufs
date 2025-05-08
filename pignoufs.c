#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <sys/stat.h>
#include "pignoufs.h"
#include "sha1.h"
#include <sys/file.h>
#include <time.h>
#include <signal.h>

int pignoufs_open_fs(pignoufs_fs *fs, const char *filename) {
    fs->fd = open(filename, O_RDWR);
    if (fs->fd == -1) {
        perror("Erreur ouverture fichier");
        return -1;
    }

    struct stat st;
    if (fstat(fs->fd, &st) == -1) {
        perror("Erreur fstat");
        close(fs->fd);
        return -1;
    }
    fs->size = st.st_size;

    fs->data = mmap(NULL, fs->size, PROT_READ | PROT_WRITE, MAP_SHARED, fs->fd, 0);
    if (fs->data == MAP_FAILED) {
        perror("Erreur mmap");
        close(fs->fd);
        return -1;
    }

    return 0;
}

void pignoufs_close_fs(pignoufs_fs *fs) {
    if (fs->data != MAP_FAILED) {
        msync(fs->data, fs->size, MS_SYNC);
        munmap(fs->data, fs->size);
    }
    if (fs->fd != -1) {
        close(fs->fd);
    }
}

// UTILE PARTOUT
int trouver_bloc_libre(pignoufs_bloc **bitmap_blocs, pignoufs_superbloc *superbloc) {
    for (int j = 0; j < superbloc->nb_a; j++) {
        int byte = j / 8;
        int bloc_idx = byte / BLOCK_SIZE;
        int offset = byte % BLOCK_SIZE;

        if (bitmap_blocs[bloc_idx]->data[offset] & (1 << (j % 8))) {
            bitmap_blocs[bloc_idx]->data[offset] &= ~(1 << (j % 8));
            superbloc->nb_l--;
            return j; 
        }
    }
    return -1; // pas trouvé
}

int compter_blocs_libres(pignoufs_fs *fs) {
    pignoufs_superbloc *superbloc = (pignoufs_superbloc *) fs->data;
    uint8_t *bitmap = (uint8_t *)((char *)fs->data + BLOCK_SIZE); // récupère les blocs de bitmap concaténés

    int start = superbloc->nb_f + superbloc->nb_i + superbloc->nb_a + superbloc->nb_l;
    int libres = 0;

    for (int i = start; i < superbloc->nb_b; i++) {
        if (1 & (*bitmap<<i)) {
            libres++;
        }
    }
    return libres;
}

// POUR RM
void liberer_bloc(pignoufs_bloc **bitmap_blocs, pignoufs_superbloc *superbloc, pignoufs_fs *fs, int bloc_a_liberer) {
    if (bloc_a_liberer == -1) {
        return;
    }

    // ON S'OCCUPE D'ABORD DU BITMAP
    int byte = bloc_a_liberer / 8;
    int bit = bloc_a_liberer % 8;

    int bloc_bitmap = byte / DATA_SIZE;
    int offset_bitmap = byte % DATA_SIZE;

    bitmap_blocs[bloc_bitmap]->data[offset_bitmap] |= (1 << bit);

    // NETTOYAGE DU BLOC MAINTENANT
    pignoufs_bloc *bloc = (pignoufs_bloc *)((char *)fs->data + bloc_a_liberer * BLOCK_SIZE);
    memset(bloc, 0, sizeof(pignoufs_bloc));

    // MAJ SHA
    calculer_sha1_bloc(bloc);

    // MAJ SUPERBLOCMise à jour du nombre de blocs libresMise à jour du nombre de blocs libres
    superbloc->nb_l++;
}

// sotck le résultat dans inode_trouve et bloc_inode_trouve
// Un appel à cette fonction requiert un fs déjà ouvert
int chercher_inode_par_nom(pignoufs_fs *fs, const char *filename, pignoufs_inode_data **inode_trouve, pignoufs_bloc **bloc_inode_trouve) {

    // Récupère infos superbloc
    pignoufs_superbloc *superbloc = (pignoufs_superbloc *)fs->data;
    int nb_blocs_total = superbloc->nb_b;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_allouables = superbloc->nb_a;
    int nb_blocs_utilises = 1 + nb_blocs_inodes + nb_blocs_allouables;
    int nb_blocs_bitmap = nb_blocs_total - nb_blocs_utilises;
    int premier_inode_bloc = 1 + nb_blocs_bitmap;

    // ON CHERCHE L'INODE CORRESPONDANT A NOTRE FICHIER
    for (int i = 0; i < nb_blocs_inodes; i++) {
        pignoufs_bloc *b = (pignoufs_bloc *)((char *)fs->data + (premier_inode_bloc + i) * BLOCK_SIZE);
        if (b->type != TYPE_INODE) continue;

        pignoufs_inode_data *d = (pignoufs_inode_data *)b->data;
        if (!(d->flags & 1)) continue;

        if (strcmp(d->nom, filename) == 0) {
            *inode_trouve = d;
            *bloc_inode_trouve = b;
            return 0;
        }
    }

    return -1;
}

uint32_t chercher_bloc_data(pignoufs_fs *fs, pignoufs_inode_data *inode_dest, int bloc_index) {
    if (bloc_index < 900) {
        // Bloc direct
        return inode_dest->blocs[bloc_index];
    } else {
        // Bloc indirect double
        int relative_index = bloc_index - 900;
        int indirect_index = relative_index / 1000;
        int offset = relative_index % 1000;

        uint32_t *adresses_indirectes = (uint32_t *)((char *)fs->data + inode_dest->bloc_indir * BLOCK_SIZE);
        uint32_t *entrees = (uint32_t *)((char *)fs->data + adresses_indirectes[indirect_index] * BLOCK_SIZE);
        return entrees[offset];
    }
}

void ajouter_bloc_a_inode(pignoufs_fs *fs, pignoufs_inode_data *inode_dest, int index_libre) {
    // Cas où le bloc est à ajouter dans inode->blocs
    if (inode_dest->taille < 900 * DATA_SIZE) {
        inode_dest->blocs[inode_dest->taille / DATA_SIZE] = index_libre;
        inode_dest->taille += DATA_SIZE;
        return;
    }

    // Cas où le bloc est à ajouter via le bloc d'indirection
    /*if (inode_dest->bloc_indir == -1) {
        // possible ?
    }*/

    pignoufs_superbloc *superbloc = (pignoufs_superbloc *) fs->data;

    int nb_blocs_total = superbloc->nb_b;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_allouables = superbloc->nb_a;
    int nb_blocs_utilises = 1 + nb_blocs_inodes + nb_blocs_allouables;
    int nb_blocs_bitmap = nb_blocs_total - nb_blocs_utilises;

    pignoufs_bloc *bitmap_blocs[nb_blocs_bitmap];
    for (int i = 0; i < nb_blocs_bitmap; i++) {
        bitmap_blocs[i] = (pignoufs_bloc *)((char *)fs->data + (1 + i) * BLOCK_SIZE);
    }

    int taille = inode_dest->taille;
    int nb_blocs = (taille / DATA_SIZE) + 1;
    int nb_blocs_indir = nb_blocs - 900;
    int bloc_indir_simple_idx = nb_blocs_indir / 1000;
    int bloc_final_idx = nb_blocs_indir % 1000;

    uint32_t* table_indir_double = (uint32_t *)((char *)fs->data + inode_dest->bloc_indir * BLOCK_SIZE);


    if (table_indir_double[bloc_indir_simple_idx] == (uint32_t) -1) {
        int index = trouver_bloc_libre (bitmap_blocs, superbloc);
        if (index == -1) {
            fprintf(stderr, "Erreur : plus de blocs libres.\n");
        }
        // INITIALISE LE BLOC
        pignoufs_bloc *current_bloc = (pignoufs_bloc *)((char *)fs->data + index * BLOCK_SIZE);
        memset(current_bloc, 0, sizeof(pignoufs_bloc));
        current_bloc->type = TYPE_INDIRECTION_SIMPLE;
        for (int i = 0; i < 1000; i++) {
            current_bloc->data[i] = -1;
        }
    }

    uint32_t* table_indir_simple = (uint32_t *)((char *)fs->data + table_indir_double[bloc_indir_simple_idx] * BLOCK_SIZE);

    table_indir_simple[bloc_final_idx] = index_libre;
}

// MKFS -- CREE LE CONTENEUR ET L'INITIALISE
void pignoufs_mkfs(const char *filename, int nb_inodes, int nb_blocs_a) {
    int fd = open(filename, O_CREAT | O_RDWR | O_TRUNC, 0666);
    if (fd == -1) {
        perror("Erreur création fichier");
        exit(EXIT_FAILURE);
    }

    // CALCULE LE NOMRBE DE BLOCS TOTAL (peut y avoir des porblemes avec le nombre de bitmap pour certaines valeurs a cause des arronids, on fait les aveugles)
    int nb_blocs_total = 1 + nb_inodes + nb_blocs_a; // superbloc + inodes + donnees
    int nb_blocs_bitmap = (nb_blocs_total + 31999) / 32000;
    nb_blocs_total += nb_blocs_bitmap;
    off_t taille_fichier = nb_blocs_total * BLOCK_SIZE;

    if (ftruncate(fd, taille_fichier) == -1) {
        perror("Erreur ftruncate");
        close(fd);
        exit(EXIT_FAILURE);
    }

    void *data = mmap(NULL, taille_fichier, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        perror("Erreur mmap");
        close(fd);
        exit(EXIT_FAILURE);
    }

    // CREATION SUPERBLOC
    pignoufs_superbloc superbloc;
    memset(&superbloc, 0, sizeof(superbloc));
    strcpy(superbloc.magic, "pignoufs");
    superbloc.nb_i = nb_inodes;
    superbloc.nb_a = nb_blocs_a;
    superbloc.nb_b = nb_blocs_total;
    superbloc.nb_l = nb_blocs_a;
    superbloc.nb_f = 0;
    superbloc.type = TYPE_SUPERBLOC;

    memcpy(data, &superbloc, sizeof(superbloc));

    // CREATION BLOCS DONNEES
    pignoufs_bloc bloc;
    memset(&bloc, 0, sizeof(bloc));

    // ON POINTE APRES LE SUPERBLOC
    char *p = (char *)data + BLOCK_SIZE;

    // CREATIONS DES BITMAP
    for (int i = 0; i < nb_blocs_bitmap; i++) {
        bloc.type = TYPE_BITMAP;
        memset(bloc.data, 0xFF, sizeof(bloc.data));
        memcpy(p + i * BLOCK_SIZE, &bloc, sizeof(bloc));
    }

    // CREATION DES INODES
    for (int i = 0; i < nb_inodes; i++) {
        bloc.type = TYPE_INODE;
        memset(bloc.data, 0, sizeof(bloc.data));
        memcpy(p + (nb_blocs_bitmap + i) * BLOCK_SIZE, &bloc, sizeof(bloc));
    }

    // CREATION DES BLOCS DE DONNEES
    for (int i = 0; i < nb_blocs_a; i++) {
        bloc.type = TYPE_DONNEE;
        memset(bloc.data, 0, sizeof(bloc.data));
        memcpy(p + (nb_blocs_bitmap + nb_inodes + i) * BLOCK_SIZE, &bloc, sizeof(bloc));
    }

    // ON MET A JOUR LE (ou les) BITMAP POUR REPRESENTER LES BLOCS OCCUPES
    uint8_t *bitmap_bits = (uint8_t *)(p);
    int blocs_reserves = 1 + nb_blocs_bitmap + nb_inodes;

    for (int i = 0; i < blocs_reserves; i++) {
        int byte_index = i / 8;
        int bit_index = i % 8;
        bitmap_bits[byte_index] &= ~(1 << bit_index);
    }

    // CORRECTION DU DERNIER BITMAP POUR PRENDRE EN COMPTE LA TAILLE REELLE DE MON FS (vourrage de 0 a la fin)

    uint8_t *last_bitmap_bits = (uint8_t *)(p + (nb_blocs_bitmap - 1) * BLOCK_SIZE);

    // BOURRAGE DU BITMAP SI nb_b PAS MULTIPLE DE 32000
    if (nb_blocs_total % 32000 != 0) {
        int bits_a_remplir = 32000 - (nb_blocs_total % 32000);
        int start_bit = nb_blocs_total;

        for (int i = 0; i < bits_a_remplir; i++) {
            int bit_position = start_bit + i;
            int byte_index = bit_position / 8;
            int bit_index = bit_position % 8;
            last_bitmap_bits[byte_index] &= ~(1 << bit_index);
        }
    }

    // JE CALCULE DE SHA1 DE TOUT LE MONDE
    calculer_sha1_superbloc(&superbloc);

    for (int i = 1; i < nb_blocs_total; i++) {
        pignoufs_bloc *bloc = (pignoufs_bloc *)((char *)data + i * BLOCK_SIZE);
        calculer_sha1_bloc(bloc);
    }

    msync(data, taille_fichier, MS_SYNC);

    munmap(data, taille_fichier);
    close(fd);

    printf("Système de fichiers initialisé : %s\n", filename);
}

// COMME SON NOM L'INDIQUE
void afficher_superbloc(const char *filename) {
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, filename) != 0) {
        fprintf(stderr, "Erreur ouverture conteneur dans afficher_superbloc\n");
        return;
    }

    pignoufs_superbloc *superbloc = (pignoufs_superbloc *)fs.data;

    printf("=== SUPERBLOC ===\n");
    printf("Magic number : %s\n", superbloc->magic);
    printf("Nombre total de blocs : %d\n", superbloc->nb_b);
    printf("Nombre total d'inodes : %d\n", superbloc->nb_i);
    printf("Nombre de blocs allouables : %d\n", superbloc->nb_a);
    printf("Nombre de blocs libres : %d\n", superbloc->nb_l);
    printf("Nombre de fichiers : %d\n", superbloc->nb_f);

    pignoufs_close_fs(&fs);
}

// LS -- LISTE LES FICHIERS DANS MON CONETENUR (option à implémenter)
void pignoufs_ls(const char *filename, const char *target_file) {
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, filename) != 0) {
        fprintf(stderr, "Erreur ouverture conteneur dans ls\n");
        return;
    }

    pignoufs_superbloc *superbloc = (pignoufs_superbloc *) fs.data;

    int nb_blocs_total = superbloc->nb_b;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_allouables = superbloc->nb_a;
    int nb_blocs_utilises = nb_blocs_inodes + nb_blocs_allouables + 1;
    int nb_blocs_bitmap = nb_blocs_total - nb_blocs_utilises;

    // INDEX DU PREMIER BLOC INODE
    int premier_inode_bloc = 1 + nb_blocs_bitmap;

    printf("Liste des fichiers présents dans le conteneur %s:\n", filename);

    for (int i = 0; i < nb_blocs_inodes; i++) {
        pignoufs_bloc *bloc = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);

        // VERIFICATION DU TYPE DE BLOC
        if (bloc->type != TYPE_INODE) {
            continue;
        }

        // EST CE QUE L'INODE EST OCCUPEE
        pignoufs_inode_data *inode = (pignoufs_inode_data *)(bloc->data);
        if ((inode->flags & 1) == 0) {
            continue;
        }

        // LIRE INFOS DE L'INODE
        if (target_file == NULL || strcmp(inode->nom, target_file) == 0) {
            printf("%s",inode->nom);
            //printf("Nom        : %s\n", inode->nom);
            //printf("Taille     : %d octets\n", inode->taille);
            //printf("Flags      : 0x%08X\n", inode->flags);
            //printf("Création   : %ld\n", (long)inode->creation);
            //printf("Accès      : %ld\n", (long)inode->acces);
            //printf("Modification : %ld\n", (long)inode->modification);
            printf("\n");
        }
    }

    pignoufs_close_fs(&fs);
}

// FOCNTION DF -- RENVOIE LE NOMBRE DE BLOCS DE 4Kio LIBRE = nb_b_l dans superbloc
void pignoufs_df(const char *filename) {
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, filename) != 0) {
        fprintf(stderr, "Erreur ouverture conteneur dans df\n");
        return;
    }

    pignoufs_superbloc *superbloc = (pignoufs_superbloc *) fs.data;

    printf("Blocs libres : %d\n", superbloc->nb_l);

    pignoufs_close_fs(&fs);
}

// CP -- fait copie interne et externe et l'indirection
void pignoufs_cp(const char *fsname, const char *dest, const char *src) {
    // VERIFICATION NOM FICHIER DEST
    if (strncmp(dest, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom du fichier dest doit commencer par '//'.\n");
        return;
    }

    int interne = 0;
    int fd_src = -1;
    void *data_src = NULL;
    pignoufs_fs fs;
    pignoufs_inode_data *inode_src = NULL;
    int taille = 0;

    // BOOLEEN interne QUI REPRESENTE SI LA COPIE EST INTERNE OU EXTERNE
    if (strncmp(src, "//", 2) == 0) {
        interne = 1;
    } else {
        fd_src = open(src, O_RDONLY);
        if (fd_src == -1) {
            perror("Erreur ouverture fichier source");
            return;
        }
    }

    // APPEL A NOTRE FONCTION D4OUVERTURE
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur ouverture conteneur\n");
        if (fd_src != -1) close(fd_src);
        return;
    }

    // ON RECUPERE LES INFOS DU SUPERBLOC
    pignoufs_superbloc *superbloc = (pignoufs_superbloc *) fs.data;

    // CALCUL DES INDEX (premier bitmap, premier inode etc) DE NOTRE FS
    int nb_blocs_total = superbloc->nb_b;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_allouables = superbloc->nb_a;
    int blocs_utilises = 1 + nb_blocs_inodes + nb_blocs_allouables;
    int nb_blocs_bitmap = nb_blocs_total - blocs_utilises;

    int premier_inode_bloc = 1 + nb_blocs_bitmap;
    //int premier_bloc_donnee = 1 + nb_blocs_bitmap + nb_blocs_inodes;

    // SI LE FICHIER EST INTERNE ALORS ON VA CHERCHER DANS L'INODE DE CELUI-CI LES INFOS QU'ON VEUT
    if (interne) {
        int trouve = 0;
        for (int i = 0; i < nb_blocs_inodes; i++) {
            pignoufs_bloc *b = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);
            if (b->type != TYPE_INODE){
                continue;
            }
            pignoufs_inode_data *d = (pignoufs_inode_data *)b->data;
            if ((d->flags & 1) && strcmp(d->nom, src) == 0) {
                inode_src = d;
                taille = d->taille;
                trouve = 1;
                break;
            }
        }
        if (!trouve) {
            fprintf(stderr, "Erreur : fichier source interne introuvable.\n");
            pignoufs_close_fs(&fs);
            return;
        }
    } 
    // SI LE FICHIER EST EXTERNE ON TROUVE NOS INFOS AVEC STAT ST
    else {
        struct stat st;
        if (fstat(fd_src, &st) != 0) {
            perror("Erreur stat fichier source");
            pignoufs_close_fs(&fs);
            close(fd_src);
            return;
        }
        taille = st.st_size;
        data_src = mmap(NULL, taille, PROT_READ, MAP_PRIVATE, fd_src, 0);
        if (data_src == MAP_FAILED) {
            perror("Erreur mmap fichier source");
            pignoufs_close_fs(&fs);
            close(fd_src);
            return;
        }
    }

    // CALCUL DU NOMBRE DE BLOCS NECESSAIRES A LA COPIE
    int nb_blocs_data = (taille + DATA_SIZE - 1) / DATA_SIZE;
    int nb_blocs_t5 = (nb_blocs_data <= 900) ? nb_blocs_data : 900;
    int restants = nb_blocs_data - nb_blocs_t5;
    int nb_blocs_t6 = (restants > 0) ? (restants <= 1000 ? 1 : (restants + 999) / 1000) : 0;
    int nb_blocs_t7 = (nb_blocs_t6 > 1) ? 1 : 0;
    int blocs_total = nb_blocs_data + nb_blocs_t6 + nb_blocs_t7;

    if (nb_blocs_t7==1 && nb_blocs_t6 >= 1000){
        fprintf(stderr, "Erreur : ficheir trop volumineux.\n");
        goto fin_cp;
    }

    // SI CA DEMANDE PLUS QU'ON PEUT OFFRIR ALORS ECHEC
    if (blocs_total > superbloc->nb_l) {
        fprintf(stderr, "Erreur : pas assez de blocs libres.\n");
        goto fin_cp;
    }

    // CHERCHE UEN INODE LIBRE POUR MON NOUVEAU FICHIER + L'INITIALISE
    int inode_dest_index = -1;
    pignoufs_inode_data *inode_dest = NULL;
    for (int i = 0; i < nb_blocs_inodes; i++) {
        pignoufs_bloc *b = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);
        if (b->type != TYPE_INODE){
            continue;
        }
        pignoufs_inode_data *d = (pignoufs_inode_data *)b->data;
        if (!(d->flags & 1)) {
            inode_dest = d;
            memset(inode_dest, 0, sizeof(pignoufs_inode_data));
            inode_dest_index = i;
            break;
        }
    }
    if (!inode_dest) {
        fprintf(stderr, "Erreur : aucune inode libre.\n");
        goto fin_cp;
    }

    // ON REMPLIT NOTRE INODE AVEC LES BONNES INFOS
    inode_dest->flags = 1 | (1 << 1) | (1 << 2);
    inode_dest->taille = taille;
    inode_dest->creation = time(NULL);
    inode_dest->modification = inode_dest->creation;
    inode_dest->acces = inode_dest->creation;
    strncpy(inode_dest->nom, dest, 255);
    inode_dest->nom[255] = '\0';

    // ON RECUPERE LE (ou les) BITMAP
    pignoufs_bloc **bitmap_blocs = malloc(nb_blocs_bitmap * sizeof(pignoufs_bloc *));
    if (!bitmap_blocs) {
        fprintf(stderr, "Erreur malloc bitmap_blocs\n");
        goto fin_cp;
    }
    for (int i = 0; i < nb_blocs_bitmap; i++) {
        bitmap_blocs[i] = (pignoufs_bloc *)((char *)fs.data + (1 + i) * BLOCK_SIZE);
    }

    // COMPTEUR 
    int octets_ecrits = 0;

    // BOUCLE SUR LES BLOCS 'SIMPLE' (type 5)
    for (int i = 0; i < nb_blocs_t5; i++) {
        // CHERCHE BLOC LIBRE
        int current_index = trouver_bloc_libre(bitmap_blocs, superbloc);
        if (current_index == -1) {
            fprintf(stderr, "Erreur : plus de blocs libres.\n");
            goto fin_cp;
        }
        // INITIALISE LE BLOC
        pignoufs_bloc *current_bloc = (pignoufs_bloc *)((char *)fs.data + current_index * BLOCK_SIZE);
        memset(current_bloc, 0, sizeof(pignoufs_bloc));
        current_bloc->type = TYPE_DONNEE;

        // COPIE LES DONNEES
        size_t to_copy = (taille - octets_ecrits >= DATA_SIZE) ? DATA_SIZE : (taille - octets_ecrits);
        if (interne) {
            int bloc_src = inode_src->blocs[i];
            pignoufs_bloc *b_src = (pignoufs_bloc *)((char *)fs.data + bloc_src * BLOCK_SIZE);
            memcpy(current_bloc->data, b_src->data, to_copy);
        } 
        else {
            memcpy(current_bloc->data, (char *)data_src + octets_ecrits, to_copy);
        }
        calculer_sha1_bloc(current_bloc);

        inode_dest->blocs[i] = current_index;
        octets_ecrits += to_copy;
    }

    // BOUCLE BLOC INDIRECTION SIMPLE
    int32_t a7[1000];
    for (int i = 0; i < 1000; i++) a7[i] = -1;

    for (int i = 0; i < nb_blocs_t6; i++) {
        int current_indir_index = trouver_bloc_libre(bitmap_blocs, superbloc);
        if (current_indir_index == -1) {
            fprintf(stderr, "Erreur : plus de blocs libres.\n");
            goto fin_cp;
        }

        pignoufs_bloc *current_bloc_indir = (pignoufs_bloc *)((char *)fs.data + current_indir_index * BLOCK_SIZE);
        memset(current_bloc_indir, 0, sizeof(pignoufs_bloc));
        memset(current_bloc_indir->data, -1, sizeof(current_bloc_indir->data));
        current_bloc_indir->type = TYPE_INDIRECTION_SIMPLE;

        int32_t a6[1000];
        for (int i = 0; i < 1000; i++) a6[i] = -1;
        
        // BOUCLE SUR LES 1000 BLOCS DE DONNEES DU BLOC D'INDIR ACTUEL
        for (int j = 0; j < 1000 && restants > 0; j++) {
            int current_index = trouver_bloc_libre(bitmap_blocs, superbloc);
            if (current_index == -1) {
                fprintf(stderr, "Erreur : plus de blocs libres.\n");
                goto fin_cp;
            }

            // INITIALISE LE BLOC
            pignoufs_bloc *current_bloc = (pignoufs_bloc *)((char *)fs.data + current_index * BLOCK_SIZE);
            memset(current_bloc, 0, sizeof(pignoufs_bloc));
            current_bloc->type = TYPE_DONNEE;

            // COPIE LES DONNEES
            size_t to_copy = (taille - octets_ecrits >= DATA_SIZE) ? DATA_SIZE : (taille - octets_ecrits);
            if (interne) {
                int bloc_src = -1;
                // CAS OU LE FICHIER SOURCE INTERNE N'A QU'1 BLOC D'INDIR (t6)
                if (nb_blocs_t6 == 1) {
                    int *ptr = (int *)((char *)fs.data + inode_src->bloc_indir * BLOCK_SIZE);
                    bloc_src = ptr[j];
                } 
                // CAS OU IL Y EN A PLUSIEURS (donc avce un t7)
                else {
                    int *ptr_t7 = (int *)((char *)fs.data + inode_src->bloc_indir * BLOCK_SIZE);
                    int bloc_indir_simple = ptr_t7[i];
                    int *ptr_t6 = (int *)((char *)fs.data + bloc_indir_simple * BLOCK_SIZE);
                    bloc_src = ptr_t6[j];
                }
                if (bloc_src != -1) {
                    pignoufs_bloc *b_src = (pignoufs_bloc *)((char *)fs.data + bloc_src * BLOCK_SIZE);
                    memcpy(current_bloc->data, b_src->data, to_copy);
                }
            }
            else {
                memcpy(current_bloc->data, (char *)data_src + octets_ecrits, to_copy);
            }
            calculer_sha1_bloc(current_bloc);

            octets_ecrits += to_copy;
            restants--;
            a6[j] = current_index;
        }
        
        // COPIE LE TABLEAU DES BLOCS D'INDIRECTION SIMPLE DANS LE BLOC INDIR D
        memcpy(current_bloc_indir->data, a6, sizeof(a6));

        // S'IL Y A UN BLOC D'INDIR DOUBLE, ON SAUVEGARDE L'ADRESSE DANS CELUI CI
        if (nb_blocs_t7 == 1) {
            a7[i]=current_indir_index;
        }
        // SINON
        else if (nb_blocs_t6==1){
            inode_dest->bloc_indir = current_indir_index;
        }
    }

    if (nb_blocs_t7 == 1) {
        int bloc_t7_index = trouver_bloc_libre(bitmap_blocs, superbloc);
        if (bloc_t7_index == -1) {
            fprintf(stderr, "Erreur : plus de blocs libres (indirection double).\n");
            goto fin_cp;
        }

        // INITIALISE LE BLOC
        pignoufs_bloc *current_bloc = (pignoufs_bloc *)((char *)fs.data + bloc_t7_index * BLOCK_SIZE);
        memset(current_bloc, 0, sizeof(pignoufs_bloc));
        current_bloc->type = TYPE_INDIRECTION_DOUBLE;
        memcpy(current_bloc->data, a7, sizeof(a7));
        inode_dest->bloc_indir = bloc_t7_index;

        calculer_sha1_bloc(current_bloc);
    }

    superbloc->nb_f++;

    calculer_sha1_superbloc(superbloc); 
    for (int i=0; i<nb_blocs_bitmap; i++){
        calculer_sha1_bloc(bitmap_blocs[i]);
    }
    calculer_sha1_bloc((pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + inode_dest_index) * BLOCK_SIZE));


    fin_cp:
    msync(fs.data, fs.size, MS_SYNC);
    if (data_src) munmap(data_src, taille);
    if (fd_src != -1) close(fd_src);
    pignoufs_close_fs(&fs);

    free(bitmap_blocs);

    printf("Fichier '%s' copié sous le nom '%s' dans le conteneur.\n", src, dest);
}
    
// RM -- vide l'inode et les blocs utilisés et met a jour le bitmap et le superbloc
void pignoufs_rm(const char *filename, const char *target) {
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, filename) != 0) {
        fprintf(stderr, "Erreur : ouverture conteneur dans rm\n");
        return;
    }

    // ON RECUPERE LES INFOS SUR LE SUPERBLOC
    pignoufs_superbloc *superbloc = (pignoufs_superbloc *)fs.data;
    int nb_blocs_total = superbloc->nb_b;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_allouables = superbloc->nb_a;
    int nb_blocs_utilises = 1 + nb_blocs_inodes + nb_blocs_allouables;
    int nb_blocs_bitmap = nb_blocs_total - nb_blocs_utilises;
    int premier_inode_bloc = 1 + nb_blocs_bitmap;

    // ON RECUPERE LES BITMAP (ou le)
    pignoufs_bloc *bitmap_blocs[nb_blocs_bitmap];
    for (int i = 0; i < nb_blocs_bitmap; i++) {
        bitmap_blocs[i] = (pignoufs_bloc *)((char *)fs.data + (1 + i) * BLOCK_SIZE);
    }

    pignoufs_inode_data *inode = NULL;
    pignoufs_bloc *bloc_inode = NULL;

    // ON CHERCHE L'INODE CORRESPONDANT A NOTRE FICHIER
    for (int i = 0; i < nb_blocs_inodes; i++) {
        pignoufs_bloc *b = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);
        if (b->type != TYPE_INODE) continue;

        pignoufs_inode_data *d = (pignoufs_inode_data *)b->data;
        if (!(d->flags & 1)) continue;

        if (strcmp(d->nom, target) == 0) {
            inode = d;
            bloc_inode = b;
            break;
        }
    }

    if (inode == NULL) {
        fprintf(stderr, "Erreur : fichier '%s' non trouvé.\n", target);
        pignoufs_close_fs(&fs);
        return;
    }


    // ON VIDE LES 900 BLOCS DU CHAMP BLOC DE L'INODE
    for (int j = 0; j < 900; j++) {
        if (inode->blocs[j] != 0) {
            liberer_bloc(bitmap_blocs,  superbloc, &fs, inode->blocs[j]);
        }
    }

    // ON LIBERE SUIVANT LE CHAMP BLOC_INDIR 
    if (inode->bloc_indir != -1) {
        pignoufs_bloc *current_bloc_indir = (pignoufs_bloc *)((char *)fs.data + inode->bloc_indir * BLOCK_SIZE);

        if (current_bloc_indir->type == TYPE_INDIRECTION_SIMPLE) {
            int *indir = (int *)current_bloc_indir->data;
            for (int j = 0; j < 1000; j++) {
                if (indir[j] != -1) {
                    liberer_bloc(bitmap_blocs,  superbloc, &fs, indir[j]);
                }
            }
            liberer_bloc(bitmap_blocs,  superbloc, &fs, inode->bloc_indir);
        }
        else if (current_bloc_indir->type == TYPE_INDIRECTION_DOUBLE) {
            int *indir_double = (int *)current_bloc_indir->data;
            for (int j = 0; j < 1000; j++) {
                if (indir_double[j] != -1) {
                    pignoufs_bloc *indir_simple_bloc = (pignoufs_bloc *)((char *)fs.data + indir_double[j] * BLOCK_SIZE);
                    int *indir_simple = (int *)indir_simple_bloc->data;

                    for (int k = 0; k < 1000; k++) {
                        if (indir_simple[k] != -1) {
                            liberer_bloc(bitmap_blocs,  superbloc, &fs, indir_simple[k]);
                        }
                    }
                    liberer_bloc(bitmap_blocs,  superbloc, &fs, indir_double[j]);
                }
            }
            liberer_bloc(bitmap_blocs,  superbloc, &fs, inode->bloc_indir);
        }
    }

    // Nettoyage de l'inode
    memset(inode, 0, sizeof(pignoufs_inode_data));
    calculer_sha1_bloc(bloc_inode);

    superbloc->nb_f--;
    calculer_sha1_superbloc(superbloc);

    msync(fs.data, fs.size, MS_SYNC);
    pignoufs_close_fs(&fs);

    printf("Fichier '%s' supprimé.\n", target);
}

// CHMOD -- adapte l'inode du fichier filename changer les droits en lecture ou écriture selon mode
void pignoufs_chmod(const char *fsname, const char *filename, const char *mode) {
    // VERIFICATION NOM FICHIER DEST
    if (strncmp(filename, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom du fichier dest doit commencer par '//'.\n");
        return;
    }

    // VERIFICATION MODE VALIDE
    if (strlen(mode) != 2) {
        fprintf(stderr, "Erreur : mode invalide. Utilisez +r, -r, +w ou -w.\n");
        return;
    }
    
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur : ouverture conteneur dans chmod\n");
        return;
    }

    // ON RECUPERE LES INFOS SUR LE SUPERBLOC
    pignoufs_superbloc *superbloc = (pignoufs_superbloc *)fs.data;
    int nb_blocs_total = superbloc->nb_b;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_allouables = superbloc->nb_a;
    int nb_blocs_utilises = 1 + nb_blocs_inodes + nb_blocs_allouables;
    int nb_blocs_bitmap = nb_blocs_total - nb_blocs_utilises;
    int premier_inode_bloc = 1 + nb_blocs_bitmap;

    pignoufs_inode_data *inode = NULL;
    pignoufs_bloc *bloc_inode = NULL;

    // ON CHERCHE L'INODE CORRESPONDANT A NOTRE FICHIER
    for (int i = 0; i < nb_blocs_inodes; i++) {
        pignoufs_bloc *b = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);
        if (b->type != TYPE_INODE) continue;

        pignoufs_inode_data *d = (pignoufs_inode_data *)b->data;
        if (!(d->flags & 1)) continue;

        if (strcmp(d->nom, filename) == 0) {
            inode = d;
            bloc_inode = b;
            break;
        }
    }

    if (inode == NULL) {
        fprintf(stderr, "Erreur : fichier '%s' non trouvé.\n", filename);
        pignoufs_close_fs(&fs);
        return;
    }

    int bit_to_change = 1;
    if (mode[1] == 'w') {
        bit_to_change = 2;
    } else if (mode[1] != 'r') {
        fprintf(stderr, "Erreur : mode invalide. Utilisez +r, -r, +w ou -w.\n");
        return;
    }

    if (mode[0] == '-') {
        inode->flags &= ~(1 << bit_to_change);
    } else if (mode[0] == '+') {
        inode->flags |= (1 << bit_to_change);
    } else {
        fprintf(stderr, "Erreur : mode invalide. Utilisez +r, -r, +w ou -w.\n");
        return;
    }

    calculer_sha1_bloc(bloc_inode);
    msync(fs.data, fs.size, MS_SYNC);
    pignoufs_close_fs(&fs);

    printf("Droits du fichier '%s' modifiés.\n", filename);
}

// CAT -- affiche le contenu du fichier filename dans le terminal
void pignoufs_cat(const char *fsname, const char *filename) {
    // VERIFICATION NOM FICHIER DEST
    if (strncmp(filename, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom du fichier dest doit commencer par '//'.\n");
        return;
    }
    
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur : ouverture conteneur dans cat\n");
        return;
    }

    // ON RECUPERE LES INFOS SUR LE SUPERBLOC
    pignoufs_superbloc *superbloc = (pignoufs_superbloc *)fs.data;
    int nb_blocs_total = superbloc->nb_b;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_allouables = superbloc->nb_a;
    int nb_blocs_utilises = 1 + nb_blocs_inodes + nb_blocs_allouables;
    int nb_blocs_bitmap = nb_blocs_total - nb_blocs_utilises;
    int premier_inode_bloc = 1 + nb_blocs_bitmap;

    pignoufs_inode_data *inode = NULL;
    pignoufs_bloc *bloc_inode = NULL;

    // ON CHERCHE L'INODE CORRESPONDANT A NOTRE FICHIER
    for (int i = 0; i < nb_blocs_inodes; i++) {
        pignoufs_bloc *b = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);
        if (b->type != TYPE_INODE) continue;

        pignoufs_inode_data *d = (pignoufs_inode_data *)b->data;
        if (!(d->flags & 1)) continue;

        if (strcmp(d->nom, filename) == 0) {
            inode = d;
            bloc_inode = b;
            break;
        }
    }

    if (inode == NULL) {
        fprintf(stderr, "Erreur : fichier '%s' non trouvé.\n", filename);
        pignoufs_close_fs(&fs);
        return;
    }

    // ON VERIFIE QU'ON A LES DROITS EN LECTURE DU FICHIER
    if (!(inode->flags & (1 << 1))) {
        fprintf(stderr, "Erreur : fichier non lisible (pas de droit de lecture).\n");
        pignoufs_close_fs(&fs);
        return;
    }
    
    // ON VERIFIE QUE LE BLOC N'EST PAS VEROUILLE EN ECRITURE
    if (inode->flags & (1 << 4)) {
        fprintf(stderr, "Erreur : fichier verrouillé en écriture.\n");
        pignoufs_close_fs(&fs);
        return;
    }
    // ON POSE UN VERROU DE LECTURE
    inode->flags |= (1 << 3);  // verrou lecture

    // LECTURE DU COTNENU DES BLOCS

    // Taille restante à lire depuis le fichier
    int taille_restante = inode->taille;

    // Pour chaque bloc de données direct (max 900)
    for (int i = 0; i < INODE_BLOCKS && taille_restante > 0; i++) {
        int bloc_id = inode->blocs[i];

        // Si le bloc est invalide, on arrête
        if (bloc_id == -1) {
            break;
        }

        // On accède au bloc de données via mmap
        pignoufs_bloc *bloc = (pignoufs_bloc *)((char *)fs.data + bloc_id * BLOCK_SIZE);

        // Nombre d'octets à lire dans ce bloc (max DATA_SIZE ou le reste du fichier)
        int nb_octets = (taille_restante < DATA_SIZE) ? taille_restante : DATA_SIZE;

        // On affiche les octets du bloc
        fwrite(bloc->data, 1, nb_octets, stdout);

        // On décrémente la taille restante
        taille_restante -= nb_octets;
    }


    if (inode->bloc_indir != -1) {
        // Accès au bloc d'indirection
        pignoufs_bloc *bloc_indir = (pignoufs_bloc *)((char *)fs.data + inode->bloc_indir * BLOCK_SIZE);
    
        // Vérification du type
        if (bloc_indir->type == TYPE_INDIRECTION_SIMPLE) {
            // On traite son contenu comme un tableau d'entiers (bloc_id)
            int32_t *blocs_data = (int32_t *)bloc_indir->data;
    
            for (int i = 0; i < 1000 && taille_restante > 0; i++) {
                int bloc_id = blocs_data[i];
    
                if (bloc_id == -1) break;
    
                // On accède au bloc de données pointé
                pignoufs_bloc *bloc = (pignoufs_bloc *)((char *)fs.data + bloc_id * BLOCK_SIZE);
    
                int nb_octets = (taille_restante < DATA_SIZE) ? taille_restante : DATA_SIZE;
    
                fwrite(bloc->data, 1, nb_octets, stdout);
    
                taille_restante -= nb_octets;
            }
        }
    }
    
    if (inode->bloc_indir != -1) {
        pignoufs_bloc *bloc_indir = (pignoufs_bloc *)((char *)fs.data + inode->bloc_indir * BLOCK_SIZE);
    
        if (bloc_indir->type == TYPE_INDIRECTION_DOUBLE) {
            int32_t *blocs_indirects = (int32_t *)bloc_indir->data;
    
            for (int i = 0; i < 1000 && taille_restante > 0; i++) {
                int bloc_indir_simple_id = blocs_indirects[i];
                if (bloc_indir_simple_id == -1) break;
    
                // Accès au bloc d'indirection simple
                pignoufs_bloc *bloc_indir_simple = (pignoufs_bloc *)((char *)fs.data + bloc_indir_simple_id * BLOCK_SIZE);
                int32_t *blocs_data = (int32_t *)bloc_indir_simple->data;
    
                for (int j = 0; j < 1000 && taille_restante > 0; j++) {
                    int bloc_data_id = blocs_data[j];
                    if (bloc_data_id == -1) break;
    
                    pignoufs_bloc *bloc = (pignoufs_bloc *)((char *)fs.data + bloc_data_id * BLOCK_SIZE);
                    int nb_octets = (taille_restante < DATA_SIZE) ? taille_restante : DATA_SIZE;
                    fwrite(bloc->data, 1, nb_octets, stdout);
                    taille_restante -= nb_octets;
                }
            }
        }
    }
    

    // ENLEVER LE VERROU DE LECTURE DE L'INOCE DU FICHIER
    inode->flags &= ~(1 << 3);  // verrou lecture

    calculer_sha1_bloc(bloc_inode);
    msync(fs.data, fs.size, MS_SYNC);

    printf("Contenu du fichier '%s' affiché.\n", filename);
    pignoufs_close_fs(&fs);
}

/*
// ADD -- ajouter le fichier externe src à la suite du fichier interne dest
void pignoufs_add(const char *fsname, const char *src, const char *dest) {
    // 1. Vérification nom de dest
    if (strncmp(dest, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom du fichier dest doit commencer par '//'.\n");
        return;
    }
    // 2. Ouverture du FS via pignoufs_open_fs
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur : ouverture conteneur dans add\n");
        return;
    }
    pignoufs_superbloc *superbloc = (pignoufs_superbloc *) fs.data;

    // 3. Ouverture du fichier source avec open()
    int fd_src = -1;
    void *data_src = NULL;
    int taille = 0;

    // ON OUVRE D'ABORD LE FICHIER SOURCE (pour vérifier qu'il existe également)
    fd_src = open(src, O_RDONLY);
    if (fd_src == -1) {
        perror("Erreur ouverture fichier source");
        return;
    }

    // 4. Stat + mmap du fichier source → obtenir taille + data_src
    struct stat st;
    if (fstat(fd_src, &st) != 0) {
        perror("Erreur stat fichier source");
        pignoufs_close_fs(&fs);
        close(fd_src);
        return;
    }
    taille = st.st_size;
    data_src = mmap(NULL, taille, PROT_READ, MAP_PRIVATE, fd_src, 0);
    if (data_src == MAP_FAILED) {
        perror("Erreur mmap fichier source");
        pignoufs_close_fs(&fs);
        close(fd_src);
        return;
    }

    // 5. Chercher l’inode de dest avec chercher_inode_par_nom
    //    - Si l'inode n'existe pas, le créer (à faire si tu veux gérer cela)
    pignoufs_inode_data *inode_dest = NULL;
    pignoufs_bloc *bloc_inode_dest = NULL;

    int recherche_inode = chercher_inode_par_nom(&fs, dest, &inode_dest, &bloc_inode_dest);

    // Cas où l'inode n'existe pas, ; création
    if (recherche_inode == -1) {
        int nb_blocs_inodes = superbloc->nb_i;
        int premier_inode_bloc = superbloc->nb_b - (nb_blocs_inodes + superbloc->nb_a);

        for (int i = 0; i < nb_blocs_inodes; i++) {
            pignoufs_bloc *bloc_courant = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);
            if (bloc_courant->type != TYPE_INODE){
                continue;
            }
            pignoufs_inode_data *d = (pignoufs_inode_data *)bloc_courant->data;
            if (!(d->flags & 1)) {
                inode_dest = d;
                bloc_inode_dest = bloc_courant;
                memset(inode_dest, 0, sizeof(pignoufs_inode_data));
                break;
            }
        }

        if (!inode_dest) {
            fprintf(stderr, "Erreur : aucune inode libre.\n");
            goto fin_add;
        }

        inode_dest->creation = time(NULL);
        inode_dest->flags = 1 | (1 << 1) | (1 << 2);
        strncpy(inode_dest->nom, dest + 2, 255);
    }

    // 6. Vérifier les droits sur le fichier dest (écriture, verrou, etc.)
    //    - Si droits insuffisants ou verrou, sortir proprement
    // ON VERIFIE QU'ON A LES DROITS EN LECTURE DU FICHIER
    if (!(inode_dest->flags & (1 << 2))) {
        fprintf(stderr, "Erreur : impossible d'écrire dans le fichier (pas de droit d'écriture).\n");
        pignoufs_close_fs(&fs);
        return;
    }

    // ON VERIFIE QUE LE BLOC N'EST PAS VERROUILLE EN LECTURE
    if (inode_dest->flags & (1 << 3)) {
        fprintf(stderr, "Erreur : fichier verrouillé en lecture.\n");
        pignoufs_close_fs(&fs);
        return;
    }
    
    // ON VERIFIE QUE LE BLOC N'EST PAS VERROUILLE EN ECRITURE
    if (inode_dest->flags & (1 << 4)) {
        fprintf(stderr, "Erreur : fichier verrouillé en écriture.\n");
        pignoufs_close_fs(&fs);
        return;
    }


    // 7. Poser un verrou d’écriture sur dest
    // ON POSE UN VERROU D'ECRITURE
    inode_dest->flags |= (1 << 4);  // verrou ecriture

    // 8. Calculer le nombre de blocs nécessaires POUR LE FICHIER SOURCE
    //    - Attention : ce n’est pas taille totale, mais juste ce que src rajoute
        // CALCUL DU NOMBRE DE BLOCS NECESSAIRES A LA COPIE
        int nb_blocs_data = (taille + DATA_SIZE - 1) / DATA_SIZE;
        int nb_blocs_t5 = (nb_blocs_data <= 900) ? nb_blocs_data : 900;
        int restants = nb_blocs_data - nb_blocs_t5;
        int nb_blocs_t6 = (restants > 0) ? (restants <= 1000 ? 1 : (restants + 999) / 1000) : 0;
        int nb_blocs_t7 = (nb_blocs_t6 > 1) ? 1 : 0;
        int blocs_total = nb_blocs_data + nb_blocs_t6 + nb_blocs_t7;


    // 9. Calculer combien d’espace reste dans le dernier bloc de dest$
        int taille_source = taille;                       //taille va être modifée
        int offset = inode_dest->taille % DATA_SIZE;

    // 10. Compter les blocs libres disponibles (compter_blocs_libres)
    //     - Vérifier que ça suffit pour le complément
    int blocs_disponibles = compter_blocs_libres(&fs);
    

    // VOIR AVEC NATHAN POUR BIEN COMPRENDRE LE BITMAP
    // 11. Récupérer le bitmap (recuperer_bitmap)
    uint8_t *bitmap = (uint8_t *)((char *)fs.data + BLOCK_SIZE);

    // 12. Copier les données :
    //     a. Commencer par remplir la fin du dernier bloc si nécessaire
    // Trouver le dernier bloc utilisé par dest

    int bloc_index = inode_dest->taille / DATA_SIZE;  // index du dernier bloc plein
    offset = inode_dest->taille % DATA_SIZE;      // combien d'espace reste dans ce bloc
    void *data_src_orig = data_src;
    int a_copier = 0;

    if (offset != 0) {
        // Aller chercher le bloc partiellement rempli
        pignoufs_bloc *bloc_partiel = chercher_bloc_data(&fs, inode_dest, bloc_index);

        // Combien d’octets peut-on copier ?
        if (DATA_SIZE - offset < taille) {
            a_copier = DATA_SIZE - offset;
        } else {
            a_copier = taille;
        }
        memcpy(bloc_partiel->data + offset, data_src, a_copier);
        calculer_sha1_bloc(bloc_partiel);

        // Avancer dans data_src
        data_src += a_copier;
        taille -= a_copier;
    }

    //     b. Puis allouer de nouveaux blocs et copier le reste des données
    //        (utilise ecrire_data_dans_fs, que tu adapteras si besoin)
    while (taille > 0) {
        // Trouver un bloc libre dans le bitmap
        int index_libre = trouver_bloc_libre(bitmap, superbloc);
        if (index_libre == -1) goto fin_add;
    
        // Le marquer comme utilisé
        bitmap[index_libre / 8] |= (1 << (index_libre % 8));
    
        // Ajouter ce bloc à la table de l’inode (Soit l'ajouter aux champs blocs, soit au prochain bloc indirect simple dispo)
        ajouter_bloc_a_inode(&fs, inode_dest, index_libre);

    
        // Copier les données dans le bloc
        pignoufs_bloc *bloc_data = (pignoufs_bloc *)((char *)fs.data + index_libre * BLOCK_SIZE);
        calculer_sha1_bloc(bloc_data);
        if (DATA_SIZE - offset < taille) {
            a_copier = DATA_SIZE - offset;
        } else {
            a_copier = taille;
        }
        memcpy(bloc_data->data, data_src, a_copier);
    
        // Avancer
        data_src += a_copier;
        taille -= a_copier;
    }
    

    // 13. Mettre à jour :
    //     - inode_dest->taille += taille_source
    //     - inode_dest->modification et acces à maintenant
    // ON MET A JOUR LES INFOS DE L'INODE
    inode_dest->taille += taille_source;
    inode_dest->modification = time(NULL);
    inode_dest->acces = time(NULL);


    fin_add:
    // 14. Retirer le verrou d’écriture
    // ON LIBERE LE VERROU D'ECRITURE
    inode_dest->flags &= ~(1 << 4);  // retire le verrou écriture

    // 15. SHA1 du bloc inode + msync()
    calculer_sha1_bloc(bloc_inode_dest);
    msync(fs.data, fs.size, MS_SYNC);
    calculer_sha1_superbloc(superbloc);

    // 16. Libération : munmap, close fichier source, fermeture FS
    if (data_src) munmap(data_src, taille);
    if (fd_src != -1) close(fd_src);
    if (data_src_orig) munmap(data_src_orig, st.st_size);
    pignoufs_close_fs(&fs);

    

    printf("Fichier externe '%s' au fichier interne '%s' dans le conteneur.\n", src, dest);
}
*/

void pignoufs_add(const char *fsname, const char *src, const char *dest) {
    // VERIFICATION NOM FICHIER DEST
    if (strncmp(dest, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom du fichier dest doit commencer par '//'.\n");
        return;
    }

    int fd_src = -1;
    void *data_src = NULL;
    pignoufs_fs fs;
    int taille_src = 0;

    fd_src = open(src, O_RDONLY);
    if (fd_src == -1) {
        perror("Erreur ouverture fichier source");
        return;
    }

    // APPEL A NOTRE FONCTION D'OUVERTURE
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur ouverture conteneur\n");
        if (fd_src != -1) close(fd_src);
        return;
    }

    // ON RECUPERE LES INFOS DU SUPERBLOC
    pignoufs_superbloc *superbloc = (pignoufs_superbloc *) fs.data;

    // CALCUL DES INDEX (premier bitmap, premier inode etc) DE NOTRE FS
    int nb_blocs_superbloc = superbloc->nb_b;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_allouables = superbloc->nb_a;
    int blocs_utilises = 1 + nb_blocs_inodes + nb_blocs_allouables;
    int nb_blocs_bitmap = nb_blocs_superbloc - blocs_utilises;

    int premier_inode_bloc = 1 + nb_blocs_bitmap;

    // LE FICHIER EST EXTERNE, ON TROUVE NOS INFOS AVEC STAT ST    
    struct stat st;
    if (fstat(fd_src, &st) != 0) {
        perror("Erreur stat fichier source");
        pignoufs_close_fs(&fs);
        close(fd_src);
        return;
    }
    taille_src = st.st_size;
    data_src = mmap(NULL, taille_src, PROT_READ, MAP_PRIVATE, fd_src, 0);
    if (data_src == MAP_FAILED) {
        perror("Erreur mmap fichier source");
        pignoufs_close_fs(&fs);
        close(fd_src);
        return;
    }
    
    // DIVERGER A PARTIR D'ICI
    
    /* Etape 1 : chercher si le fichier existe déjà
    Si ce n'est pas le cas, on crée son inode
    */

    // CHERCHE UNE INODE LIBRE POUR MON NOUVEAU FICHIER + L'INITIALISE
    int inode_dest_index = -1;
    pignoufs_inode_data *inode_dest = NULL;
    pignoufs_bloc *bloc_inode_dest = NULL;
    int inode_found = chercher_inode_par_nom(&fs, dest, &inode_dest, &bloc_inode_dest);

    // cas où l'inode n'existe pas encore, on la crée
    if (inode_found == -1) {
        for (int i = 0; i < nb_blocs_inodes; i++) {
            pignoufs_bloc *b = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);
            if (b->type != TYPE_INODE){
                continue;
            }
            pignoufs_inode_data *d = (pignoufs_inode_data *)b->data;
            if (!(d->flags & 1)) {
                inode_dest = d;
                memset(inode_dest, 0, sizeof(pignoufs_inode_data));
                inode_dest_index = i;
                bloc_inode_dest = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + inode_dest_index) * BLOCK_SIZE);
                break;
            }
        }
        if (!inode_dest) {
            fprintf(stderr, "Erreur : aucune inode libre.\n");
            goto fin_add;
        }

        // ON REMPLIT NOTRE INODE AVEC LES BONNES INFOS
        inode_dest->flags = 1 | (1 << 1) | (1 << 2);
        inode_dest->taille = 0;
        inode_dest->creation = time(NULL);
        strncpy(inode_dest->nom, dest, 255);
        inode_dest->nom[255] = '\0';
    }
    inode_dest->acces = inode_dest->creation;

    // Vérifier les droits sur le fichier dest (écriture, verrou, etc.)
    //    - Si droits insuffisants ou verrou, sortir proprement
    // ON VERIFIE QU'ON A LES DROITS EN LECTURE DU FICHIER
    if (!(inode_dest->flags & (1 << 2))) {
        fprintf(stderr, "Erreur : impossible d'écrire dans le fichier (pas de droit d'écriture).\n");
        goto fin_add;
    }

    // ON VERIFIE QUE LE BLOC N'EST PAS VERROUILLE EN LECTURE
    if (inode_dest->flags & (1 << 3)) {
        fprintf(stderr, "Erreur : fichier verrouillé en lecture.\n");
        goto fin_add;
    }
    
    // ON VERIFIE QUE LE BLOC N'EST PAS VERROUILLE EN ECRITURE
    if (inode_dest->flags & (1 << 4)) {
        fprintf(stderr, "Erreur : fichier verrouillé en écriture.\n");
        goto fin_add;
    }

    // ON POSE UN VERROU D'ECRITURE
    inode_dest->flags |= (1 << 4);  // verrou ecriture

    /* Etape 2 : Compléter le dernier bloc
    */
    // nombre d'octets libres dans le dernier bloc déjà alloué de l'inode
    int espace_libre_dernier_bloc = DATA_SIZE - (inode_dest->taille % DATA_SIZE);
    int existe_bloc_incomplet = 0;
    if (espace_libre_dernier_bloc > 0) {
        existe_bloc_incomplet = 1;
    }

    // CALCUL DU NOMBRE DE BLOCS A AJOUTER + CALCUL DU NOMBRE DE BLOCS AU TOTAL DU FICHIER
    // On compte ce qu'il y a déjà
    int nb_blocs_data_actuel = ((inode_dest->taille) / DATA_SIZE) + existe_bloc_incomplet;
    int nb_blocs_t5_actuel = (nb_blocs_data_actuel <= 900) ? nb_blocs_data_actuel : 900;
    int restants_actuel = nb_blocs_data_actuel - nb_blocs_t5_actuel;
    int nb_blocs_t6_actuel = (restants_actuel > 0) ? (restants_actuel <= 1000 ? 1 : (restants_actuel) / 1000 + existe_bloc_incomplet) : 0;
    int nb_blocs_t7_actuel = (nb_blocs_t6_actuel > 1) ? 1 : 0;
    int nb_blocs_actuel = nb_blocs_data_actuel + nb_blocs_t6_actuel + nb_blocs_t7_actuel;

    int nb_blocs_data_a_creer = ((taille_src - espace_libre_dernier_bloc) / DATA_SIZE > 0) ? 
    ((taille_src - espace_libre_dernier_bloc) / DATA_SIZE) : 0;

    // On compte ce qu'il y aura dans la version finale
    int nb_blocs_data_total = nb_blocs_data_actuel + nb_blocs_data_a_creer;
    int nb_blocs_t5_total = (nb_blocs_data_total <= 900) ? nb_blocs_data_total : 900;
    int restants_total = nb_blocs_data_total - nb_blocs_t5_total;
    int nb_blocs_t6_total = (restants_total > 0) ? (restants_total <= 1000 ? 1 : (restants_total + 999) / 1000) : 0;
    int nb_blocs_t7_total = (nb_blocs_t6_total > 1) ? 1 : 0;
    int nb_blocs_total = nb_blocs_data_total + nb_blocs_t6_total + nb_blocs_t7_total;

    // On en déduit ce qu'il faut créer
    int nb_blocs_t5_a_creer = nb_blocs_t5_total - nb_blocs_t5_actuel;
    // int nb_blocs_t6_a_creer = nb_blocs_t6_total - nb_blocs_t6_actuel;
    int nb_blocs_t7_a_creer = nb_blocs_t7_total - nb_blocs_t7_actuel;
    int restants_a_creer = restants_total - restants_actuel;
    int nb_blocs_a_creer = nb_blocs_total - nb_blocs_actuel;
    


    // On vérifie que le fichier final respectera les limites de tailles
    if (nb_blocs_t7_total==1 && nb_blocs_t6_total >= 1000){
        fprintf(stderr, "Erreur : ficheir trop volumineux.\n");
        goto fin_add;
    }

    // On vérifie qu'on a assez de blocs 
    if (nb_blocs_a_creer > superbloc->nb_l) {
        fprintf(stderr, "Erreur : pas assez de blocs libres.\n");
        goto fin_add;
    }


    // ON RECUPERE LE (ou les) BITMAP
    pignoufs_bloc **bitmap_blocs = malloc(nb_blocs_bitmap * sizeof(pignoufs_bloc *));
    if (!bitmap_blocs) {
        fprintf(stderr, "Erreur malloc bitmap_blocs\n");
        goto fin_add;
    }
    for (int i = 0; i < nb_blocs_bitmap; i++) {
        bitmap_blocs[i] = (pignoufs_bloc *)((char *)fs.data + (1 + i) * BLOCK_SIZE);
    }

    inode_dest->taille += taille_src;
    inode_dest->modification = inode_dest->creation;

    pignoufs_bloc *dernier_bloc = NULL;
    int index_dernier_bloc = inode_dest->taille / DATA_SIZE;

    pignoufs_bloc *bloc_indir_simple = NULL;
    pignoufs_bloc *bloc_indir_double = NULL;

    // récupérer le dernier bloc à remplir dans dernier_bloc
    if (index_dernier_bloc < 900) {
        dernier_bloc = (pignoufs_bloc *)((char *)fs.data + (inode_dest->blocs[index_dernier_bloc]) * BLOCK_SIZE);
    } else {
        index_dernier_bloc -= 900;
        int32_t indice_indir_simple;

        if (index_dernier_bloc < 1000) {
            indice_indir_simple = inode_dest->bloc_indir;
        } else {
            int32_t indice_indir_double = inode_dest->bloc_indir;
            bloc_indir_double = (pignoufs_bloc *)((char *)fs.data + (indice_indir_double) * BLOCK_SIZE);
    
            indice_indir_simple = *((int32_t*)&(bloc_indir_double->data[(index_dernier_bloc)/1000]));
            index_dernier_bloc %= 1000;
        }
        
        bloc_indir_simple = (pignoufs_bloc *)((char *)fs.data + (indice_indir_simple) * BLOCK_SIZE);
        
        int32_t indice_dernier_bloc = *((int32_t*)&(bloc_indir_simple->data[index_dernier_bloc]));
        dernier_bloc = (pignoufs_bloc *)((char *)fs.data + (indice_dernier_bloc) * BLOCK_SIZE);
    }


    // COMPTEUR 
    int octets_ecrits = 0;
    size_t to_copy = espace_libre_dernier_bloc;

    memcpy(dernier_bloc->data + (DATA_SIZE - to_copy), data_src, to_copy);
    octets_ecrits += to_copy;
    calculer_sha1_bloc(dernier_bloc);
    
    // BOUCLE SUR LES BLOCS 'SIMPLE' (type 5)
    for (int i = 0; i < nb_blocs_t5_a_creer; i++) {
        // CHERCHE BLOC LIBRE
        int current_index = trouver_bloc_libre(bitmap_blocs, superbloc);
        if (current_index == -1) {
            fprintf(stderr, "Erreur : plus de blocs libres.\n");
            goto fin_add;
        }
        // INITIALISE LE BLOC
        pignoufs_bloc *current_bloc = (pignoufs_bloc *)((char *)fs.data + current_index * BLOCK_SIZE);
        memset(current_bloc, 0, sizeof(pignoufs_bloc));
        current_bloc->type = TYPE_DONNEE;

        // COPIE LES DONNEES
        size_t to_copy = (taille_src - octets_ecrits >= DATA_SIZE) ? DATA_SIZE : (taille_src - octets_ecrits);
        memcpy(current_bloc->data, (char *)data_src + octets_ecrits, to_copy);
        calculer_sha1_bloc(current_bloc);

        inode_dest->blocs[nb_blocs_t5_actuel + i] = current_index;
        octets_ecrits += to_copy;
    }








    // On initialise le bloc d'indirection double si besoin
    int32_t a7[1000];
    for (int i = 0; i < 1000; i++) a7[i] = -1;
    if (nb_blocs_t6_actuel == 1 && nb_blocs_t7_a_creer == 1) {
        a7[0] = inode_dest->bloc_indir;
    } else if (nb_blocs_t7_actuel == 1) {
        int32_t indice_indir_double = inode_dest->bloc_indir;
        pignoufs_bloc *bloc_indir_double = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + indice_indir_double) * BLOCK_SIZE);
        memcpy(a7, bloc_indir_double->data, sizeof(a7));
    }


    // On sait combien de blocs_t6 il y a actuellement, et combien il faut en créer
    // Le dernier bloc t6 est stocké dans bloc_indir_simple

    // BOUCLE BLOC INDIRECTION SIMPLE

    for (int i = nb_blocs_t6_actuel; i < nb_blocs_t6_total; i++) {
        pignoufs_bloc *current_bloc_indir = NULL;
        int32_t a6[1000];
        for (int i = 0; i < 1000; i++) a6[i] = -1;
        int index = 0;
        int current_indir_index = -1;

        // On récupère le dernier bloc d'indirection simple qui était en train d'être écrit
        // et on initialise à index la position de la prochain adresse de bloc de data à mettre dans le bloc d'indirection simple
        // Sinon, on le crée, index = 0
        if (bloc_indir_simple != NULL && i==nb_blocs_t6_actuel) {
            current_bloc_indir = bloc_indir_double;
            memcpy(a6, current_bloc_indir->data, sizeof(a7));
            index = (nb_blocs_data_actuel - 900) % 1000;

        } else {        
            current_indir_index = trouver_bloc_libre(bitmap_blocs, superbloc);
            if (current_indir_index == -1) {
                fprintf(stderr, "Erreur : plus de blocs libres.\n");
                goto fin_add;
            }

            pignoufs_bloc *current_bloc_indir = (pignoufs_bloc *)((char *)fs.data + current_indir_index * BLOCK_SIZE);
            memset(current_bloc_indir, 0, sizeof(pignoufs_bloc));
            memset(current_bloc_indir->data, -1, sizeof(current_bloc_indir->data));
            current_bloc_indir->type = TYPE_INDIRECTION_SIMPLE;
        }

        
        
        
        // BOUCLE SUR LES 1000 BLOCS DE DONNEES DU BLOC D'INDIR ACTUEL
        for (int j = index; j < 1000 && restants_a_creer > 0; j++) {
            int current_index = trouver_bloc_libre(bitmap_blocs, superbloc);
            if (current_index == -1) {
                fprintf(stderr, "Erreur : plus de blocs libres.\n");
                goto fin_add;
            }

            // INITIALISE LE BLOC
            pignoufs_bloc *current_bloc = (pignoufs_bloc *)((char *)fs.data + current_index * BLOCK_SIZE);
            memset(current_bloc, 0, sizeof(pignoufs_bloc));
            current_bloc->type = TYPE_DONNEE;

            // COPIE LES DONNEES
            size_t to_copy = (taille_src - octets_ecrits >= DATA_SIZE) ? DATA_SIZE : (taille_src - octets_ecrits);
            memcpy(current_bloc->data, (char *)data_src + octets_ecrits, to_copy);
            calculer_sha1_bloc(current_bloc);

            octets_ecrits += to_copy;
            restants_a_creer--;
            a6[j] = current_index;
        }
        

        // COPIE LE TABLEAU DES BLOCS D'INDIRECTION SIMPLE DANS LE BLOC INDIR D
        memcpy(current_bloc_indir->data, a6, sizeof(a6));

        // S'IL Y A UN BLOC D'INDIR DOUBLE, ON SAUVEGARDE L'ADRESSE DANS CELUI CI
        if (nb_blocs_t7_total == 1 && current_indir_index != -1) {
            a7[i]=current_indir_index;
        }
        // SINON
        else if (nb_blocs_t6_total==1 && current_indir_index != -1){
            inode_dest->bloc_indir = current_indir_index;
        }
    }

    if (nb_blocs_t7_total == 1) {

        // On récupère le bloc d'indirection double s'il existe déjà
        pignoufs_bloc *current_bloc = bloc_indir_double;

        // On le crée s'il n'existe pas encore
        if (current_bloc == NULL) {
            int bloc_t7_index = trouver_bloc_libre(bitmap_blocs, superbloc);
            if (bloc_t7_index == -1) {
                fprintf(stderr, "Erreur : plus de blocs libres (indirection double).\n");
                goto fin_add;
            }

            // INITIALISE LE BLOC
            current_bloc = (pignoufs_bloc *)((char *)fs.data + bloc_t7_index * BLOCK_SIZE);
            memset(current_bloc, 0, sizeof(pignoufs_bloc));
            current_bloc->type = TYPE_INDIRECTION_DOUBLE;
        }

        // On le met à jour
        memcpy(current_bloc->data, a7, sizeof(a7));
        calculer_sha1_bloc(current_bloc);
        
    }

    superbloc->nb_f += (1 - inode_found);

    calculer_sha1_superbloc(superbloc); 
    for (int i=0; i<nb_blocs_bitmap; i++){
        calculer_sha1_bloc(bitmap_blocs[i]);
    }
    calculer_sha1_bloc(bloc_inode_dest);

    printf("Fichier '%s' add à '%s' dans le conteneur.\n", src, dest);

    fin_add:
    // ON LIBERE LE VERROU D'ECRITURE
    inode_dest->flags &= ~(1 << 4);  // retire le verrou écriture

    msync(fs.data, fs.size, MS_SYNC);
    if (data_src) munmap(data_src, taille_src);
    if (fd_src != -1) close(fd_src);
    pignoufs_close_fs(&fs);

    free(bitmap_blocs);
}