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
#include <sys/wait.h>
#include <pthread.h>
#include <signal.h>

int pignoufs_open_fs(pignoufs_fs *fs, const char *fsname) {
    fs->fd = open(fsname, O_RDWR);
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

    // MAJ SUPERBLOC
    superbloc->nb_l++;
}

// sotck le résultat dans inode_trouve et bloc_inode_trouve
// retourne -1 si si le fichier n'existe pas, 0 si on l'a trouvé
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

// Comme la fonction précédente, mais crée l'inode si elle n'existe pas. 
// Renvoie 0 si le fichier a été trouvé, 1 s'il a été créé, -1 en cas d'erreur
int chercher_creer_inode_par_nom(pignoufs_fs *fs, const char *filename, pignoufs_inode_data **inode_file, pignoufs_bloc **bloc_inode_file) {
    // CHERCHE UNE INODE LIBRE POUR MON NOUVEAU FICHIER + L'INITIALISE
    pignoufs_inode_data *inode_res = NULL;
    pignoufs_bloc *bloc_inode_res = NULL;
    int inode_found_or_created = chercher_inode_par_nom(fs, filename, &inode_res, &bloc_inode_res);


    // cas où l'inode n'existe pas encore, on la crée
    if (inode_found_or_created == -1) {
        int inode_res_index = -1;

        // Récupère infos superbloc
        pignoufs_superbloc *superbloc = (pignoufs_superbloc *)fs->data;
        int nb_blocs_total = superbloc->nb_b;
        int nb_blocs_inodes = superbloc->nb_i;
        int nb_blocs_allouables = superbloc->nb_a;
        int nb_blocs_utilises = 1 + nb_blocs_inodes + nb_blocs_allouables;
        int nb_blocs_bitmap = nb_blocs_total - nb_blocs_utilises;
        int premier_inode_bloc = 1 + nb_blocs_bitmap;

        for (int i = 0; i < nb_blocs_inodes; i++) {
            pignoufs_bloc *b = (pignoufs_bloc *)((char *)fs->data + (premier_inode_bloc + i) * BLOCK_SIZE);
            if (b->type != TYPE_INODE){
                continue;
            }
            pignoufs_inode_data *d = (pignoufs_inode_data *)b->data;
            if (!(d->flags & 1)) {
                inode_res = d;
                memset(inode_res, 0, sizeof(pignoufs_inode_data));
                inode_res_index = i;
                bloc_inode_res = (pignoufs_bloc *)((char *)fs->data + (premier_inode_bloc + inode_res_index) * BLOCK_SIZE);
                break;
            }
        }
        if (!inode_res) {
            fprintf(stderr, "Erreur : aucune inode libre.\n");
            return -1;
        }

        // ON REMPLIT NOTRE INODE AVEC LES BONNES INFOS
        inode_res->flags = 1 | (1 << 1) | (1 << 2);
        inode_res->taille = 0;
        inode_res->creation = time(NULL);
        strncpy(inode_res->nom, filename, 255);
        inode_res->nom[255] = '\0';

        inode_found_or_created = 1;
    }
    inode_res->acces = time(NULL);

    *inode_file = inode_res;
    *bloc_inode_file = bloc_inode_res;

    return inode_found_or_created;
}

// MKFS -- CREE LE CONTENEUR ET L'INITIALISE
void pignoufs_mkfs(const char *fsname, int nb_inodes, int nb_blocs_a) {
    int fd = open(fsname, O_CREAT | O_RDWR | O_TRUNC, 0666);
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
    memcpy(superbloc.magic, "pignoufs", 8);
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

    printf("Système de fichiers initialisé : %s\n", fsname);
}

// COMME SON NOM L'INDIQUE
void afficher_superbloc(const char *fsname) {
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur ouverture conteneur dans afficher_superbloc\n");
        return;
    }

    pignoufs_superbloc *superbloc = (pignoufs_superbloc *)fs.data;

    printf("=== SUPERBLOC ===\n");
    printf("Magic number : %.8s\n", superbloc->magic);
    printf("Nombre total de blocs : %d\n", superbloc->nb_b);
    printf("Nombre total d'inodes : %d\n", superbloc->nb_i);
    printf("Nombre de blocs allouables : %d\n", superbloc->nb_a);
    printf("Nombre de blocs libres : %d\n", superbloc->nb_l);
    printf("Nombre de fichiers : %d\n", superbloc->nb_f);

    pignoufs_close_fs(&fs);
}

// LS -- LISTE LES FICHIERS DANS MON CONETENUR (option à implémenter)
void pignoufs_ls(const char *fsname, int info_l) {
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur ouverture conteneur dans ls\n");
        return;
    }

    pignoufs_superbloc *superbloc = (pignoufs_superbloc *) fs.data;

    int nb_blocs_total = superbloc->nb_b;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_allouables = superbloc->nb_a;
    int nb_blocs_utilises = nb_blocs_inodes + nb_blocs_allouables + 1;
    int nb_blocs_bitmap = nb_blocs_total - nb_blocs_utilises;

    int premier_inode_bloc = 1 + nb_blocs_bitmap;

    // verrou lecture sur tous les inodes
    struct flock fl = {0};
    fl.l_type = F_RDLCK;
    fl.l_whence = SEEK_SET;
    fl.l_start = premier_inode_bloc * BLOCK_SIZE;
    fl.l_len = nb_blocs_inodes * BLOCK_SIZE;
    if (fcntl(fs.fd, F_SETLKW, &fl) == -1) {
        perror("Erreur verrou lecture inode");
        pignoufs_close_fs(&fs);
        return;
    }

    printf("Liste des fichiers dans le conteneur %s:\n", fsname);

    for (int i = 0; i < nb_blocs_inodes; i++) {
        pignoufs_bloc *bloc = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);
        if (bloc->type != TYPE_INODE) continue;

        pignoufs_inode_data *inode = (pignoufs_inode_data *)(bloc->data);
        if ((inode->flags & 1) == 0) continue;

        if (info_l) {
            char permissions[5];
            permissions[0] = '-';
            permissions[1] = (inode->flags & (1 << 1)) ? 'r' : '-';
            permissions[2] = (inode->flags & (1 << 2)) ? 'w' : '-';
            permissions[3] = '-';
            permissions[4] = '\0';

            time_t t_modif = (time_t)inode->modification;
            struct tm *tm_info = localtime(&t_modif);
            char date_str[20];
            strftime(date_str, sizeof(date_str), "%b %d %H:%M", tm_info);

            printf("%s %8d %s %s\n", permissions, inode->taille, date_str, inode->nom);
        } else {
            printf("%s\n", inode->nom);
        }
    }

    fl.l_type = F_UNLCK;
    if (fcntl(fs.fd, F_SETLK, &fl) == -1) {
        perror("Erreur déverrouillage inodes");
    }

    lancer_verification_sha1(fsname,NULL);

    pignoufs_close_fs(&fs);
}

// FOCNTION DF -- RENVOIE LE NOMBRE DE BLOCS DE 4Kio LIBRE = nb_b_l dans superbloc
void pignoufs_df(const char *fsname) {
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur ouverture conteneur dans df\n");
        return;
    }

    pignoufs_superbloc *superbloc = (pignoufs_superbloc *) fs.data;

    printf("Blocs libres : %d\n", superbloc->nb_l);

    pignoufs_close_fs(&fs);
}

// CP --  fait copie interne et externe et l'indirection
void pignoufs_cp(const char *fsname, const char *src, const char *dest, int input) {   
    // VERIFICATION NOM FICHIER DEST
    if (strcmp(src, dest) == 0) {
        fprintf(stderr, "Erreur : le fichier source et le fichier destination sont identiques.\n");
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

    if (interne && strncmp(dest, "//", 2) != 0){
        FILE *f = fopen(dest, "wb");
        if (!f) {
            perror("Erreur fopen");
            return;
        }
        pignoufs_cat(fsname, src, f);
        printf("Fichier interne '%s' copié en externe sous '%s'.\n", src, dest);
        fclose(f);
        return;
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

    // CREATION DU VERROU
    struct flock verrou_global = {0};
    verrou_global.l_len = BLOCK_SIZE;
    verrou_global.l_whence = SEEK_SET;

    // SI LE FICHIER EST INTERNE ALORS ON VA CHERCHER DANS L'INODE DE CELUI-CI LES INFOS QU'ON VEUT
    if (interne) {
        pignoufs_bloc *bloc_inode_src = NULL;
        if (chercher_inode_par_nom(&fs, src, &inode_src, &bloc_inode_src) != 0) {
            fprintf(stderr, "Erreur : fichier source interne introuvable.\n");
            pignoufs_close_fs(&fs);
            return;
        }
        taille = inode_src->taille;
        pignoufs_lock(fsname, src, 'r', 1, 0);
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

    // On verifie si le fichier dest n'esxiste pas déjà
    uint32_t ancienne_creation = 0;
    int ecrasement = 0;

    pignoufs_inode_data *inode_existante = NULL;
    pignoufs_bloc *bloc_inode_existante = NULL;
    if (chercher_inode_par_nom(&fs, dest, &inode_existante, &bloc_inode_existante) == 0) {
        ancienne_creation = inode_existante->creation;
        ecrasement = 1;
        pignoufs_rm(fsname, dest);
    }


    // CHERCHE UNE INODE LIBRE POUR MON NOUVEAU FICHIER + L'INITIALISE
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
    verrou_global.l_start = (char *)inode_dest - (char *)fs.data;
    verrou_global.l_type = F_WRLCK;
    if (fcntl(fs.fd, F_SETLKW, &verrou_global) == -1) {
        perror("Erreur verrou lecture inode dest");
        goto fin_cp;
    }

    // ON REMPLIT NOTRE INODE AVEC LES BONNES INFOS
    inode_dest->flags = 1 | (1 << 1) | (1 << 2);
    inode_dest->taille = taille;
    inode_dest->creation = ecrasement ? ancienne_creation : time(NULL);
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
        verrou_global.l_start = current_index * BLOCK_SIZE;
        verrou_global.l_type = F_WRLCK;
        if (fcntl(fs.fd, F_SETLKW, &verrou_global) == -1) {
            perror("Erreur verrou ecriture bloc t5");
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

        verrou_global.l_type = F_UNLCK;
        verrou_global.l_start = current_index * BLOCK_SIZE;
        fcntl(fs.fd, F_SETLK, &verrou_global);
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

        verrou_global.l_start = current_indir_index * BLOCK_SIZE;
        verrou_global.l_type = F_WRLCK;
        if (fcntl(fs.fd, F_SETLKW, &verrou_global) == -1) {
            perror("Erreur verrou ecriture bloc t6");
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

            verrou_global.l_start = current_index * BLOCK_SIZE;
            verrou_global.l_type = F_WRLCK;
            if (fcntl(fs.fd, F_SETLKW, &verrou_global) == -1) {
                perror("Erreur verrou ecriture bloc t5 dans t6");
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

            verrou_global.l_type = F_UNLCK;
            verrou_global.l_start = current_index * BLOCK_SIZE;
            fcntl(fs.fd, F_SETLK, &verrou_global);
        }
        
        // COPIE LE TABLEAU DES BLOCS D'INDIRECTION SIMPLE DANS LE BLOC INDIR D
        memcpy(current_bloc_indir->data, a6, sizeof(a6));
        verrou_global.l_type = F_UNLCK;
        verrou_global.l_start = current_indir_index * BLOCK_SIZE;
        fcntl(fs.fd, F_SETLK, &verrou_global);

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

        verrou_global.l_start = bloc_t7_index * BLOCK_SIZE;
        verrou_global.l_type = F_WRLCK;
        if (fcntl(fs.fd, F_SETLKW, &verrou_global) == -1) {
            perror("Erreur verrou ecriture bloc t7");
            goto fin_cp;
        }

        // INITIALISE LE BLOC
        pignoufs_bloc *current_bloc = (pignoufs_bloc *)((char *)fs.data + bloc_t7_index * BLOCK_SIZE);
        memset(current_bloc, 0, sizeof(pignoufs_bloc));
        current_bloc->type = TYPE_INDIRECTION_DOUBLE;
        memcpy(current_bloc->data, a7, sizeof(a7));
        inode_dest->bloc_indir = bloc_t7_index;

        calculer_sha1_bloc(current_bloc);

        verrou_global.l_type = F_UNLCK;
        verrou_global.l_start = bloc_t7_index * BLOCK_SIZE;
        fcntl(fs.fd, F_SETLK, &verrou_global);
    }

    superbloc->nb_f++;

    calculer_sha1_superbloc(superbloc);
    for (int i=0; i<nb_blocs_bitmap; i++){
        calculer_sha1_bloc(bitmap_blocs[i]);
    }
    calculer_sha1_bloc((pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + inode_dest_index) * BLOCK_SIZE));
   
    verrou_global.l_start = (char *)inode_dest - (char *)fs.data;
    fcntl(fs.fd, F_SETLK, &verrou_global);

    fin_cp:
    msync(fs.data, fs.size, MS_SYNC);
    if (data_src) munmap(data_src, taille);
    if (fd_src != -1) close(fd_src);
    if (interne){
        handle_sigint(0);
    }
    if(interne){
        lancer_verification_sha1(fsname, src);
    }
    pignoufs_close_fs(&fs);

    free(bitmap_blocs);

    if (taille == octets_ecrits){
        if(input){
            printf("\nEntrée standard copiée sous le nom '%s' dans le conteneur.\n",dest);
        }
        else{
            printf("Fichier '%s' copié sous le nom '%s' dans le conteneur.\n", src, dest);
        }
    }
    else {
        printf("Erreur dans la copie");
    }
}

// RM -- vide l'inode et les blocs utilisés et met a jour le nitmap et le superbloc
void pignoufs_rm(const char *fsname, const char *target_file) {
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, fsname) != 0) {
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

    // ON RECUPERE LES BITMAP (ou le)
    pignoufs_bloc *bitmap_blocs[nb_blocs_bitmap];
    for (int i = 0; i < nb_blocs_bitmap; i++) {
        bitmap_blocs[i] = (pignoufs_bloc *)((char *)fs.data + (1 + i) * BLOCK_SIZE);
    }

    pignoufs_inode_data *inode = NULL;
    pignoufs_bloc *bloc_inode = NULL;

    // ON CHERCHE L'INODE CORRESPONDANT A NOTRE FICHIER
    if (chercher_inode_par_nom(&fs, target_file, &inode, &bloc_inode) != 0) {
        fprintf(stderr, "Erreur : fichier '%s' non trouvé.\n", target_file);
        pignoufs_close_fs(&fs);
        return;
    }

    // ON VERIFIE QU'ON A LES DROITS EN LECTURE DU FICHIER
    if (!(inode->flags & (1 << 1))) {
        fprintf(stderr, "Erreur : fichier non lisible (pas de droit de lecture).\n");
        pignoufs_close_fs(&fs);
        return;
    }
    // ON VERIFIE QU'ON A LES DROITS EN ECRITURE DU FICHIER
    if (!(inode->flags & (1 << 2))) {
        fprintf(stderr, "Erreur : fichier non modifiable (pas de droit d'écriture).\n");
        pignoufs_close_fs(&fs);
        return;
    }

    pignoufs_lock(fsname, target_file, 'w', 1, 0);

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
    for (int i=0; i<nb_blocs_bitmap; i++){
        calculer_sha1_bloc(bitmap_blocs[i]);
    }

    msync(fs.data, fs.size, MS_SYNC);
    handle_sigint(0);
    pignoufs_close_fs(&fs);

    printf("Fichier '%s' supprimé.\n", target_file);
}

void pignoufs_chmod(const char *fsname, const char *target_file, const char *mode) {
    // VERIFICATION NOM FICHIER DEST
    if (strncmp(target_file, "//", 2) != 0) {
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

    pignoufs_inode_data *inode = NULL;
    pignoufs_bloc *bloc_inode = NULL;

    // ON CHERCHE L'INODE CORRESPONDANT A NOTRE FICHIER
    if (chercher_inode_par_nom(&fs, target_file, &inode, &bloc_inode) != 0) {
        fprintf(stderr, "Erreur : fichier '%s' non trouvé.\n", target_file);
        pignoufs_close_fs(&fs);
        return;
    }

    // ON VERIFIE QU'ON A LES DROITS EN LECTURE DU FICHIER
    if (!(inode->flags & (1 << 1))) {
        fprintf(stderr, "Erreur : fichier non lisible (pas de droit de lecture).\n");
        pignoufs_close_fs(&fs);
        return;
    }

    pignoufs_lock(fsname, target_file, 'w', 1, 0);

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
    handle_sigint(0);
    lancer_verification_sha1(fsname, target_file);
    pignoufs_close_fs(&fs);

    printf("Droits du fichier '%s' modifiés.\n", target_file);
}

void pignoufs_cat(const char *fsname, const char *target_file, FILE *out) {
    // VERIFICATION NOM FICHIER DEST
    if (out == NULL){
        out = stdout;
    }
    if (strncmp(target_file, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom du fichier dest doit commencer par '//'.\n");
        return;
    }
    
    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur : ouverture conteneur dans chmod\n");
        return;
    }

    pignoufs_inode_data *inode = NULL;
    pignoufs_bloc *bloc_inode = NULL;

    // On cherche l'inode correspondant au fichier qu'on traite
    if (chercher_inode_par_nom(&fs, target_file, &inode, &bloc_inode) != 0) {
        fprintf(stderr, "Erreur : fichier '%s' non trouvé.\n", target_file);
        pignoufs_close_fs(&fs);
        return;
    }

    // On vérifie qu'on a les droits en lecture du fichier
    if (!(inode->flags & (1 << 1))) {
        fprintf(stderr, "Erreur : fichier non lisible (pas de droit de lecture).\n");
        pignoufs_close_fs(&fs);
        return;
    }

    pignoufs_lock(fsname, target_file, 'r',1,0);
    
    // On vérifie que le fichier n'est pas verrouillé en écriture
    if (inode->flags & (1 << 4)) {
        fprintf(stderr, "Erreur : fichier verrouillé en écriture.\n");
        pignoufs_close_fs(&fs);
        return;
    }
    // On met à jour le verrou de lecture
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
        fwrite(bloc->data, 1, nb_octets, out);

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
                
                // On écrit dans la sortie standard
                int nb_octets = (taille_restante < DATA_SIZE) ? taille_restante : DATA_SIZE;    
                fwrite(bloc->data, 1, nb_octets, stdout);   
                taille_restante -= nb_octets;
            }
        }
    }
    
    // On poursuit avec la même logique en parcourant le bloc d'idnirection 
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
                    fwrite(bloc->data, 1, nb_octets, out);
                    taille_restante -= nb_octets;
                }
            }
        }
    }
    

    // ENLEVER LE VERROU DE LECTURE DE L'INOCE DU FICHIER
    inode->flags &= ~(1 << 3);  // verrou lecture

    calculer_sha1_bloc(bloc_inode);
    msync(fs.data, fs.size, MS_SYNC);
    handle_sigint(0);
    lancer_verification_sha1(fsname, target_file);
    pignoufs_close_fs(&fs);
    if (out == stdout){
        printf("\nContenu du fichier '%s' affiché.\n", target_file);
    }
}

// VARIABLE GLOBALE POUR STOCKER LE NOM DU FS A UTILISER DANS LE SIGNAL HANDLER
static int fd_lock;
static char fsname_global[256];

// FONCTION DE GESTION DU SIGNAL SIGINT POUR DEVERROUILLER LES BLOC
void handle_sigint(int sig) {
    pid_t mon_pid = getpid(); // RÉCUPÈRE LE PID DU PROCESSUS ACTUEL

    if (sig != SIGINT && sig != 0) {
        return;  // Ne gère que SIGINT ou appel manuel (sig == 0)
    }    

    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, fsname_global) != 0) {
        perror("Erreur ouverture fs dans handle_singint");
        return;
    }

    int verrou_releve = 0;

    pignoufs_superbloc *superbloc = (pignoufs_superbloc *) fs.data;
    int nb_blocs_total = superbloc->nb_b;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_allouables = superbloc->nb_a;
    int nb_blocs_utilises = nb_blocs_inodes + nb_blocs_allouables + 1;
    int nb_blocs_bitmap = nb_blocs_total - nb_blocs_utilises;
    int premier_inode_bloc = 1 + nb_blocs_bitmap;

    // PARCOURS DE TOUS LES INODES POUR TROUVER CEUX VERROUILLÉS PAR CE PROCESSUS
    for (int i = 0; i < nb_blocs_inodes; i++) {
        pignoufs_bloc *bloc = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);
        if (bloc->type != TYPE_INODE) continue;

        pignoufs_inode_data *inode = (pignoufs_inode_data *)bloc->data;
        if ((inode->flags & 1) == 0) continue;

        struct flock testlock = {0};
        testlock.l_type = F_WRLCK;
        testlock.l_whence = SEEK_SET;
        testlock.l_start = (char *)bloc - (char *)fs.data;
        testlock.l_len = BLOCK_SIZE;

        // VERIFICATION SI LE VERROU APPARTIENT À CE PROCESSUS
        if (fcntl(fs.fd, F_GETLK, &testlock) == -1) {
            perror("F_GETLK échoué");
            continue;
        }

        if (testlock.l_type != F_UNLCK && testlock.l_pid == mon_pid) {
            // DÉVERROUILLE INODE
            verrou_releve = 1;
            struct flock fl = testlock;
            fl.l_type = F_UNLCK;
            fcntl(fs.fd, F_SETLK, &fl);

            // DÉVERROUILLE BLOCS DIRECTS
            for (int j = 0; j < 900; j++) {
                if (inode->blocs[j] == -1) continue;
                fl.l_start = inode->blocs[j] * BLOCK_SIZE;
                fcntl(fs.fd, F_SETLK, &fl);
            }

            // DÉVERROUILLE BLOCS INDIRECTS
            if (inode->bloc_indir != -1) {
                pignoufs_bloc *bloc_indir = (pignoufs_bloc *)((char *)fs.data + inode->bloc_indir * BLOCK_SIZE);
                fl.l_start = inode->bloc_indir * BLOCK_SIZE;
                fcntl(fs.fd, F_SETLK, &fl);

                if (bloc_indir->type == TYPE_INDIRECTION_SIMPLE) {
                    int *ptrs = (int *)bloc_indir->data;
                    for (int k = 0; k < 1000; k++) {
                        if (ptrs[k] == -1) continue;
                        fl.l_start = ptrs[k] * BLOCK_SIZE;
                        fcntl(fs.fd, F_SETLK, &fl);
                    }
                } else if (bloc_indir->type == TYPE_INDIRECTION_DOUBLE) {
                    int *t7 = (int *)bloc_indir->data;
                    for (int m = 0; m < 1000; m++) {
                        if (t7[m] == -1) continue;
                        fl.l_start = t7[m] * BLOCK_SIZE;
                        fcntl(fs.fd, F_SETLK, &fl);

                        pignoufs_bloc *b_t6 = (pignoufs_bloc *)((char *)fs.data + t7[m] * BLOCK_SIZE);
                        int *t6 = (int *)b_t6->data;
                        for (int n = 0; n < 1000; n++) {
                            if (t6[n] == -1) continue;
                            fl.l_start = t6[n] * BLOCK_SIZE;
                            fcntl(fs.fd, F_SETLK, &fl);
                        }
                    }
                }
            }
        }
    }
    
    pignoufs_close_fs(&fs);

    // SI LA FONCTION A ÉTÉ DÉCLENCHÉE PAR UN SIGNAL, ON TERMINE LE PROCESSUS
    if (sig != 0 && verrou_releve) {
        printf("verrou relâché.\n");
        exit(0);
    }
    else if (sig != 0 && !verrou_releve) {
        exit(0);  // silencieux si rien n'était verrouillé
    }
}

int pignoufs_lock(const char *fsname, const char *target_file, const char mode, int bloquant, int pausant) {
    int reussite_si_non_bloquant=-1;

    strncpy(fsname_global, fsname, sizeof(fsname_global) - 1);
    fsname_global[sizeof(fsname_global) - 1] = '\0';
    signal(SIGINT, handle_sigint);

    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        perror("Erreur ouverture fs dans lock");
        return -2;
    }

    fd_lock = fs.fd;

    pignoufs_inode_data *inode = NULL;
    pignoufs_bloc *bloc_inode = NULL;

    if (chercher_inode_par_nom(&fs, target_file, &inode, &bloc_inode) != 0) {
        fprintf(stderr, "Erreur : fichier '%s' non trouvé.\n", target_file);
        pignoufs_close_fs(&fs);
        return -2;
    }

    short lock_type = (mode == 'r') ? F_RDLCK : F_WRLCK;
    struct flock fl = {0};
    fl.l_type = lock_type;
    fl.l_whence = SEEK_SET;

    // VERROUILLAGE INODE
    fl.l_start = (char *)bloc_inode - (char *)fs.data;
    fl.l_len = BLOCK_SIZE;
    if(bloquant){
        fcntl(fs.fd, F_SETLKW, &fl);
    }
    else{
        reussite_si_non_bloquant = fcntl(fs.fd, F_SETLK, &fl);    
    }
      

    // VERROUILLAGE BLOCS DIRECTS
    for (int j = 0; j < 900; j++) {
        if (inode->blocs[j] == -1) continue;
        fl.l_start = inode->blocs[j] * BLOCK_SIZE;
        if(bloquant){
            fcntl(fs.fd, F_SETLKW, &fl);
        }
        else{
            reussite_si_non_bloquant = fcntl(fs.fd, F_SETLK, &fl);       
        }
    }

    // VERROUILLAGE INDIRECTS
    if (inode->bloc_indir != -1) {
        pignoufs_bloc *indir_bloc = (pignoufs_bloc *)((char *)fs.data + inode->bloc_indir * BLOCK_SIZE);
        fl.l_start = inode->bloc_indir * BLOCK_SIZE;
        fcntl(fs.fd, F_SETLKW, &fl);

        if (indir_bloc->type == TYPE_INDIRECTION_SIMPLE) {
            int *ptrs = (int *)indir_bloc->data;
            for (int k = 0; k < 1000; k++) {
                if (ptrs[k] == -1) continue;
                fl.l_start = ptrs[k] * BLOCK_SIZE;
                if(bloquant){
                    fcntl(fs.fd, F_SETLKW, &fl);
                }
                else{
                    reussite_si_non_bloquant = fcntl(fs.fd, F_SETLK, &fl);    
                }
            }
        } else if (indir_bloc->type == TYPE_INDIRECTION_DOUBLE) {
            int *ptr7 = (int *)indir_bloc->data;
            for (int k = 0; k < 1000; k++) {
                if (ptr7[k] == -1) continue;
                fl.l_start = ptr7[k] * BLOCK_SIZE;
                if(bloquant){
                    fcntl(fs.fd, F_SETLKW, &fl);
                }
                else{
                    reussite_si_non_bloquant = fcntl(fs.fd, F_SETLK, &fl);      
                }

                pignoufs_bloc *b_t6 = (pignoufs_bloc *)((char *)fs.data + ptr7[k] * BLOCK_SIZE);
                int *ptr6 = (int *)b_t6->data;
                for (int m = 0; m < 1000; m++) {
                    if (ptr6[m] == -1) continue;
                    fl.l_start = ptr6[m] * BLOCK_SIZE;
                    if(bloquant){
                        fcntl(fs.fd, F_SETLKW, &fl);
                    }
                    else{
                        reussite_si_non_bloquant = fcntl(fs.fd, F_SETLK, &fl);   
                    }
                }
            }
        }
    }


    if (pausant) {
        printf("verrou pris\n");
        pause(); // ON ATTEND UN SIGINT POUR DÉVERROUILLER
    }
    pignoufs_close_fs(&fs);
    if(!bloquant){
        if (reussite_si_non_bloquant == -1){
            return -1;
        }
        else{
            return 0;
        }
    }
    return 0;
}

void* sha1_verification_routine(void* arg) {
    sha1_check_args *args = (sha1_check_args *)arg;
    const char *fsname = args->fsname;
    const char *target_file = args->target_file;

    pignoufs_fs fs;
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "\n[SHA1] Erreur ouverture conteneur.\n");
        return NULL;
    }

    pignoufs_superbloc *superbloc = (pignoufs_superbloc *)fs.data;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_total = superbloc->nb_b;
    int nb_blocs_allouables = superbloc->nb_a;
    int nb_blocs_utilises = nb_blocs_inodes + nb_blocs_allouables + 1;
    int nb_blocs_bitmap = nb_blocs_total - nb_blocs_utilises;
    int premier_inode_bloc = 1 + nb_blocs_bitmap;

    // CAS OU ON VERIFIE QU'UN SEUL FICHIER
    if (target_file) {
        pignoufs_inode_data *inode = NULL;
        pignoufs_bloc *bloc_inode = NULL;

        // ON CHERCHE L'INODE CORRESPONDANT A NOTRE FICHIER
        if (chercher_inode_par_nom(&fs, target_file, &inode, &bloc_inode) != 0) {
            fprintf(stderr, "Erreur : fichier '%s' non trouvé.\n", target_file);
            pignoufs_close_fs(&fs);
            return NULL;
        }

        // ON VERIFIE QU'ON A LES DROITS EN LECTURE DU FICHIER
        if (!(inode->flags & (1 << 1))) {
            fprintf(stderr, "Erreur : fichier non lisible (pas de droit de lecture).\n");
            pignoufs_close_fs(&fs);
            return NULL;
        }

        pignoufs_lock(fsname, target_file, 'r', 1, 0);

        if (verifier_sha1_bloc(bloc_inode)){
            fprintf(stderr, "\n[SHA1] Erreur d'intégrité sur l'inode de '%s'.\n", inode->nom);
        }
        if (verifier_sha1_fichier(&fs, inode)){
            fprintf(stderr, "`[SHA1] Erreur d'intégrité sur '%s'.\n", inode->nom);
        }else {
            printf("\n[SHA1] OK : %s\n", inode->nom);
        }

        handle_sigint(0);
    } 
    // SI ON EST DNAS LE CAS OU ON VERIFIE TOUT LE SUPERBLOC
    else {
        int reussite;
        // verrou lecture sur tout le debut du contenur (sueprbloc + bitmap(s))
        struct flock fl = {0};
        fl.l_type = F_RDLCK;
        fl.l_whence = SEEK_SET;
        fl.l_start = 0;
        fl.l_len = (1 + nb_blocs_bitmap) * BLOCK_SIZE;
        if (fcntl(fs.fd, F_SETLKW, &fl) == -1) {
            perror("\n[SHA1] Erreur verrou lecture !\n");
            pignoufs_close_fs(&fs);
            return NULL;
        }

        if (verifier_sha1_superbloc(superbloc)){
            fprintf(stderr, "[SHA1] Erreur d'intégrité Sueprbloc.\n");
        }else {
            printf("[SHA1] OK : Superbloc\n");
        }

        for (int i=1; i< 1 + nb_blocs_bitmap;i++){
            pignoufs_bloc *bloc = (pignoufs_bloc *)((char *)fs.data + i * BLOCK_SIZE);
            if (verifier_sha1_bloc(bloc)){
                fprintf(stderr, "[SHA1] Erreur d'intégrité Bitmap.\n");
            }else {
                printf("[SHA1] OK : Bitmap\n");
            }
        }

        for (int i = 0; i < nb_blocs_inodes; i++) {
            pignoufs_bloc *bloc = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);
            if (bloc->type != TYPE_INODE) continue;
    
            pignoufs_inode_data *inode = (pignoufs_inode_data *)(bloc->data);
            if ((inode->flags & 1) == 0) continue;
    
            reussite = pignoufs_lock(fsname, inode->nom, 'r', 0, 0);

            if(reussite==0){
                if (verifier_sha1_bloc(bloc)){
                    fprintf(stderr, "[SHA1] Erreur d'intégrité sur l'inode de '%s'.\n", inode->nom);
                }

                if (verifier_sha1_fichier(&fs, inode)){
                    fprintf(stderr, "[SHA1] Erreur d'intégrité sur '%s'.\n", inode->nom);
                }else {
                    printf("[SHA1] OK : %s\n", inode->nom);
                }

                handle_sigint(0);
            }
        }
    
        fl.l_type = F_UNLCK;
        if (fcntl(fs.fd, F_SETLK, &fl) == -1) {
            perror("Erreur déverrouillage inodes");
        }

    }

    pignoufs_close_fs(&fs);
    return NULL;
}

int pignoufs_add_data(pignoufs_fs *fs, int fd_src, pignoufs_inode_data *inode_dest, pignoufs_bloc *bloc_inode_dest, int inode_found_or_created) {
    // added est la valeur de retour : 0 pour un échec, 1 pour un succès
    int added = 0;    

    void *data_src = NULL;
    int taille_src = 0;

    // Le fichier est externe, on récupère ses infos avec stat    
    struct stat st;
    if (fstat(fd_src, &st) != 0) {
        perror("Erreur stat fichier source");
        pignoufs_close_fs(fs);
        close(fd_src);
        return added;
    }
    taille_src = st.st_size;
    data_src = mmap(NULL, taille_src, PROT_READ, MAP_PRIVATE, fd_src, 0);
    if (data_src == MAP_FAILED) {
        perror("Erreur mmap fichier source");
        pignoufs_close_fs(fs);
        close(fd_src);
        return added;
    }
    
    // ON RECUPERE LES INFOS DU SUPERBLOC
    pignoufs_superbloc *superbloc = (pignoufs_superbloc *) fs->data;

    // CALCUL DES INDEX (premier bitmap, premier inode etc) DE NOTRE FS
    int nb_blocs_superbloc = superbloc->nb_b;
    int nb_blocs_inodes = superbloc->nb_i;
    int nb_blocs_allouables = superbloc->nb_a;
    int blocs_utilises = 1 + nb_blocs_inodes + nb_blocs_allouables;
    int nb_blocs_bitmap = nb_blocs_superbloc - blocs_utilises;

    int premier_inode_bloc = 1 + nb_blocs_bitmap;


    // ON POSE UN VERROU D'ECRITURE
    inode_dest->flags |= (1 << 4);  // verrou ecriture

    // CREATION DU VERROU
    struct flock verrou_global = {0};
    verrou_global.l_len = BLOCK_SIZE;
    verrou_global.l_whence = SEEK_SET;

    // nombre d'octets libres dans le dernier bloc déjà alloué de l'inode
    int espace_libre_dernier_bloc = (DATA_SIZE - (inode_dest->taille % DATA_SIZE)) % DATA_SIZE;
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


    // On compte ce qu'il y aura dans la version finale
    int nb_blocs_data_total = (taille_src + inode_dest->taille) / DATA_SIZE;
    if ((taille_src + inode_dest->taille)%4096 != 0) {nb_blocs_data_total += 1;}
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
        goto fin_add_data;
    }

    // On vérifie qu'on a assez de blocs 
    if (nb_blocs_a_creer > superbloc->nb_l) {
        fprintf(stderr, "Erreur : pas assez de blocs libres.\n");
        goto fin_add_data;
    }


    // ON RECUPERE LE (ou les) BITMAP
    pignoufs_bloc **bitmap_blocs = malloc(nb_blocs_bitmap * sizeof(pignoufs_bloc *));
    if (!bitmap_blocs) {
        fprintf(stderr, "Erreur malloc bitmap_blocs\n");
        goto fin_add_data;
    }
    for (int i = 0; i < nb_blocs_bitmap; i++) {
        bitmap_blocs[i] = (pignoufs_bloc *)((char *)fs->data + (1 + i) * BLOCK_SIZE);
    }

    pignoufs_bloc *dernier_bloc = NULL;
    int index_dernier_bloc = inode_dest->taille / DATA_SIZE;

    pignoufs_bloc *bloc_indir_simple = NULL;
    pignoufs_bloc *bloc_indir_double = NULL;

    // récupérer le dernier bloc à remplir dans dernier_bloc
    if (index_dernier_bloc < 900) {
        dernier_bloc = (pignoufs_bloc *)((char *)fs->data + (inode_dest->blocs[index_dernier_bloc]) * BLOCK_SIZE);
    } else {
        index_dernier_bloc -= 900;
        int32_t indice_indir_simple;

        if (index_dernier_bloc < 1000) {
            indice_indir_simple = inode_dest->bloc_indir;
        } else {
            int32_t indice_indir_double = inode_dest->bloc_indir;
            bloc_indir_double = (pignoufs_bloc *)((char *)fs->data + (indice_indir_double) * BLOCK_SIZE);
    
            indice_indir_simple = *((int32_t*)&(bloc_indir_double->data[(index_dernier_bloc)/1000]));
            index_dernier_bloc %= 1000;
        }
        
        bloc_indir_simple = (pignoufs_bloc *)((char *)fs->data + (indice_indir_simple) * BLOCK_SIZE);
        
        int32_t indice_dernier_bloc = *((int32_t*)&(bloc_indir_simple->data[index_dernier_bloc]));
        dernier_bloc = (pignoufs_bloc *)((char *)fs->data + (indice_dernier_bloc) * BLOCK_SIZE);
    }

    // COMPTEUR 
    int octets_ecrits = 0;
    size_t to_copy = espace_libre_dernier_bloc;

    if(to_copy != 0){
        memcpy(dernier_bloc->data + (DATA_SIZE - to_copy), data_src, to_copy);
    }

    octets_ecrits += to_copy;
    calculer_sha1_bloc(dernier_bloc);
    
    // BOUCLE SUR LES BLOCS 'SIMPLE' (type 5)
    for (int i = 0; i < nb_blocs_t5_a_creer; i++) {
        // CHERCHE BLOC LIBRE
        int current_index = trouver_bloc_libre(bitmap_blocs, superbloc);
        if (current_index == -1) {
            fprintf(stderr, "Erreur : plus de blocs libres.\n");
            goto fin_add_data;
        }
        verrou_global.l_start = current_index * BLOCK_SIZE;
        verrou_global.l_type = F_WRLCK;
        if (fcntl(fd_src, F_SETLKW, &verrou_global) == -1) {
            perror("Erreur verrou ecriture bloc t5");
            goto fin_add_data;
        }
        // INITIALISE LE BLOC
        pignoufs_bloc *current_bloc = (pignoufs_bloc *)((char *)fs->data + current_index * BLOCK_SIZE);
        memset(current_bloc, 0, sizeof(pignoufs_bloc));
        current_bloc->type = TYPE_DONNEE;

        // COPIE LES DONNEES
        size_t to_copy = (taille_src - octets_ecrits >= DATA_SIZE) ? DATA_SIZE : (taille_src - octets_ecrits);
        memcpy(current_bloc->data, (char *)data_src + octets_ecrits, to_copy);
        calculer_sha1_bloc(current_bloc);

        inode_dest->blocs[nb_blocs_t5_actuel + i] = current_index;
        octets_ecrits += to_copy;

        verrou_global.l_type = F_UNLCK;
        verrou_global.l_start = current_index * BLOCK_SIZE;
        fcntl(fd_src, F_SETLK, &verrou_global);
    }

    // On initialise le bloc d'indirection double si besoin
    int32_t a7[1000];
    for (int i = 0; i < 1000; i++) a7[i] = -1;
    if (nb_blocs_t6_actuel == 1 && nb_blocs_t7_a_creer == 1) {
        a7[0] = inode_dest->bloc_indir;
    } else if (nb_blocs_t7_actuel == 1) {
        int32_t indice_indir_double = inode_dest->bloc_indir;
        pignoufs_bloc *bloc_indir_double = (pignoufs_bloc *)((char *)fs->data + (premier_inode_bloc + indice_indir_double) * BLOCK_SIZE);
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
                goto fin_add_data;
            }
            verrou_global.l_start = current_indir_index * BLOCK_SIZE;
            verrou_global.l_type = F_WRLCK;
            if (fcntl(fd_src, F_SETLKW, &verrou_global) == -1) {
                perror("Erreur verrou ecriture bloc t6");
                goto fin_add_data;
            }

            pignoufs_bloc *current_bloc_indir = (pignoufs_bloc *)((char *)fs->data + current_indir_index * BLOCK_SIZE);
            memset(current_bloc_indir, 0, sizeof(pignoufs_bloc));
            memset(current_bloc_indir->data, -1, sizeof(current_bloc_indir->data));
            current_bloc_indir->type = TYPE_INDIRECTION_SIMPLE;
        }

        
        
        
        // BOUCLE SUR LES 1000 BLOCS DE DONNEES DU BLOC D'INDIR ACTUEL
        for (int j = index; j < 1000 && restants_a_creer > 0; j++) {
            int current_index = trouver_bloc_libre(bitmap_blocs, superbloc);
            if (current_index == -1) {
                fprintf(stderr, "Erreur : plus de blocs libres.\n");
                goto fin_add_data;
            }

            verrou_global.l_start = current_indir_index * BLOCK_SIZE;
            verrou_global.l_type = F_WRLCK;
            if (fcntl(fd_src, F_SETLKW, &verrou_global) == -1) {
                perror("Erreur verrou ecriture bloc t6");
                goto fin_add_data;
            }

            // INITIALISE LE BLOC
            pignoufs_bloc *current_bloc = (pignoufs_bloc *)((char *)fs->data + current_index * BLOCK_SIZE);
            memset(current_bloc, 0, sizeof(pignoufs_bloc));
            current_bloc->type = TYPE_DONNEE;

            // COPIE LES DONNEES
            size_t to_copy = (taille_src - octets_ecrits >= DATA_SIZE) ? DATA_SIZE : (taille_src - octets_ecrits);
            memcpy(current_bloc->data, (char *)data_src + octets_ecrits, to_copy);
            calculer_sha1_bloc(current_bloc);

            octets_ecrits += to_copy;
            restants_a_creer--;
            a6[j] = current_index;

            verrou_global.l_type = F_UNLCK;
            verrou_global.l_start = current_index * BLOCK_SIZE;
            fcntl(fd_src, F_SETLK, &verrou_global);
        }
        

        // COPIE LE TABLEAU DES BLOCS D'INDIRECTION SIMPLE DANS LE BLOC INDIR D
        memcpy(current_bloc_indir->data, a6, sizeof(a6));

        memcpy(current_bloc_indir->data, a6, sizeof(a6));
        verrou_global.l_type = F_UNLCK;
        verrou_global.l_start = current_indir_index * BLOCK_SIZE;
        fcntl(fd_src, F_SETLK, &verrou_global);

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
        int bloc_t7_index =-1;

        // On le crée s'il n'existe pas encore
        if (current_bloc == NULL) {
            bloc_t7_index = trouver_bloc_libre(bitmap_blocs, superbloc);
            if (bloc_t7_index == -1) {
                fprintf(stderr, "Erreur : plus de blocs libres (indirection double).\n");
                goto fin_add_data;
            }

            verrou_global.l_start = bloc_t7_index * BLOCK_SIZE;
            verrou_global.l_type = F_WRLCK;
            if (fcntl(fd_src, F_SETLKW, &verrou_global) == -1) {
                perror("Erreur verrou ecriture bloc t7");
                goto fin_add_data;
            }

            // INITIALISE LE BLOC
            current_bloc = (pignoufs_bloc *)((char *)fs->data + bloc_t7_index * BLOCK_SIZE);
            memset(current_bloc, 0, sizeof(pignoufs_bloc));
            current_bloc->type = TYPE_INDIRECTION_DOUBLE;
        }
        else{
            bloc_t7_index = inode_dest->bloc_indir;

            verrou_global.l_start = bloc_t7_index * BLOCK_SIZE;
            verrou_global.l_type = F_WRLCK;
            if (fcntl(fd_src, F_SETLKW, &verrou_global) == -1) {
                perror("Erreur verrou ecriture bloc t7");
                goto fin_add_data;
            }
        }

        // On le met à jour
        memcpy(current_bloc->data, a7, sizeof(a7));
        calculer_sha1_bloc(current_bloc);

        verrou_global.l_type = F_UNLCK;
        verrou_global.l_start = bloc_t7_index * BLOCK_SIZE;
        fcntl(fd_src, F_SETLK, &verrou_global);        
    }

    added = 1;
    inode_dest->taille += taille_src;
    inode_dest->modification = inode_dest->creation;
    superbloc->nb_f += inode_found_or_created;

    fin_add_data:
    // ON LIBERE LE VERROU D'ECRITURE
    inode_dest->flags &= ~(1 << 4); 

    calculer_sha1_superbloc(superbloc); 
    for (int i=0; i<nb_blocs_bitmap; i++){
        calculer_sha1_bloc(bitmap_blocs[i]);
    }
    calculer_sha1_bloc(bloc_inode_dest);

    msync(fs->data, fs->size, MS_SYNC);
    if (data_src) munmap(data_src, taille_src);
    if (fd_src != -1) close(fd_src);
    free(bitmap_blocs);
    return added;
}

void pignoufs_add(const char *fsname, const char *src, const char *dest) {
    // VERIFICATION NOM FICHIER DEST
    if (strncmp(dest, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom du fichier dest doit commencer par '//'.\n");
        return;
    }

    int fd_src = -1;
    pignoufs_fs fs;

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

    // CHERCHE UNE INODE LIBRE POUR MON NOUVEAU FICHIER + L'INITIALISE
    pignoufs_inode_data *inode_dest = NULL;
    pignoufs_bloc *bloc_inode_dest = NULL;
    int inode_found_or_created = chercher_creer_inode_par_nom(&fs, dest, &inode_dest, &bloc_inode_dest);

    if (inode_found_or_created == -1) {
        fprintf(stderr, "Erreur : impossible de trouver ou créer votre fichier (problème inode)\n");
        goto fin_add;
    }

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

    pignoufs_lock(fsname, dest, 'w', 1, 0);

    int added = pignoufs_add_data(&fs, fd_src, inode_dest, bloc_inode_dest, inode_found_or_created);
    if (added) {
        printf("Fichier '%s' add à '%s' dans le conteneur.\n", src, dest);
    }

    handle_sigint(0);

    if (inode_found_or_created==0){
        lancer_verification_sha1(fsname,dest);
    }

    fin_add :
    pignoufs_close_fs(&fs);
}

// Lis l'entrée standard et crée ou écris à la suite d'un fichier au nom de dest dans le conteneur
void pignoufs_addinput(const char *fsname, const char *dest) {
    // VERIFICATION NOM FICHIER DEST
    if (strncmp(dest, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom du fichier dest doit commencer par '//'.\n");
        return;
    }

    int fd_src = -1;
    pignoufs_fs fs;

    // Création d'un fichier temporaire
    char tmp_filename[] = "/tmp/pignoufs_tmp_XXXXXX";
    fd_src = mkstemp(tmp_filename);
    unlink(tmp_filename);
    if (fd_src == -1) {
        perror("Erreur création fichier temporaire");
        return;
    }

    // Lecture depuis stdin jusqu'à EOF (Ctrl+D) et écriture dans le fichier temporaire
    char buffer[4096];
    ssize_t bytes_read;
    while ((bytes_read = read(STDIN_FILENO, buffer, sizeof(buffer))) > 0) {
        if (write(fd_src, buffer, bytes_read) != bytes_read) {
            perror("Erreur écriture dans le fichier temporaire");
            close(fd_src);
            unlink(tmp_filename);
            return;
        }
    }
    if (bytes_read == -1) {
        perror("Erreur lecture de l'entrée standard");
        close(fd_src);
        unlink(tmp_filename);
        return;
    }

    // Revenir au début du fichier temporaire
    if (lseek(fd_src, 0, SEEK_SET) == -1) {
        perror("Erreur repositionnement dans le fichier temporaire");
        close(fd_src);
        unlink(tmp_filename);
        return;
    }

    // Ouverture du système de fichiers
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur ouverture conteneur\n");
        close(fd_src);
        unlink(tmp_filename);
        return;
    }

    // Cherche une l'inode correspondante, l'initialise si elle n'exsite pas
    pignoufs_inode_data *inode_dest = NULL;
    pignoufs_bloc *bloc_inode_dest = NULL;
    int inode_found_or_created = chercher_creer_inode_par_nom(&fs, dest, &inode_dest, &bloc_inode_dest);

    if (inode_found_or_created == -1) {
        fprintf(stderr, "Erreur : impossible de trouver ou créer votre fichier (problème inode)\n");
        goto fin_add;
    }

    // Vérification des droits
    if (!(inode_dest->flags & (1 << 2))) {
        fprintf(stderr, "Erreur : impossible d'écrire dans le fichier (pas de droit d'écriture).\n");
        goto fin_add;
    }

    if (inode_dest->flags & (1 << 3)) {
        fprintf(stderr, "Erreur : fichier verrouillé en lecture.\n");
        goto fin_add;
    }

    if (inode_dest->flags & (1 << 4)) {
        fprintf(stderr, "Erreur : fichier verrouillé en écriture.\n");
        goto fin_add;
    }

    int added = pignoufs_add_data(&fs, fd_src, inode_dest, bloc_inode_dest, inode_found_or_created);
    if (added) {
        printf("Contenu de l'entrée standard ajouté à '%s' dans le conteneur.\n", dest);
    }

fin_add:
    close(fd_src);
    pignoufs_close_fs(&fs);
}

// Lis l'entrée standard et crée ou écrase un fichier au nom de dest dans le conteneur
// En pratique : crée un fichier temporaire à partir de l'input et appelle pignoufs_cp dessus
void pignoufs_input(const char *fsname, const char *dest) {
    // VERIFICATION NOM FICHIER DEST
    if (strncmp(dest, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom du fichier dest doit commencer par '//'.\n");
        return;
    }

    int fd_src = -1;
    pignoufs_fs fs;

    // Création d'un fichier temporaire
    char tmp_filename[] = "/tmp/pignoufs_tmp_XXXXXX";
    fd_src = mkstemp(tmp_filename);
    if (fd_src == -1) {
        perror("Erreur création fichier temporaire");
        return;
    }

    // Lecture depuis stdin jusqu'à EOF (Ctrl+D) et écriture dans le fichier temporaire
    char buffer[4096];
    ssize_t bytes_read;
    while ((bytes_read = read(STDIN_FILENO, buffer, sizeof(buffer))) > 0) {
        if (write(fd_src, buffer, bytes_read) != bytes_read) {
            perror("Erreur écriture dans le fichier temporaire");
            close(fd_src);
            unlink(tmp_filename);
            return;
        }
    }
    if (bytes_read == -1) {
        perror("Erreur lecture de l'entrée standard");
        close(fd_src);
        unlink(tmp_filename);
        return;
    }

    // Revenir au début du fichier temporaire
    if (lseek(fd_src, 0, SEEK_SET) == -1) {
        perror("Erreur repositionnement dans le fichier temporaire");
        close(fd_src);
        unlink(tmp_filename);
        return;
    }

    // Ouverture du système de fichiers
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur ouverture conteneur\n");
        close(fd_src);
        unlink(tmp_filename);
        return;
    }


    pignoufs_cp(fsname, tmp_filename, dest, 1);
    unlink(tmp_filename);

    close(fd_src);
    pignoufs_close_fs(&fs);
}

void lancer_verification_sha1(const char *fsname, const char *fichier) {

    pthread_t tid;
    sha1_check_args *args = malloc(sizeof(sha1_check_args));
    if (!args) {
        fprintf(stderr, "Erreur malloc args SHA1\n");
        return;
    }

    args->fsname = fsname;
    args->target_file = fichier;

    if (pthread_create(&tid, NULL, sha1_verification_routine, args) != 0) {
        perror("Erreur pthread_create");
        free(args);
        return;
    }

    if (pthread_join(tid, NULL) != 0) {
        perror("Erreur pthread_join");
    }

    free(args);
    return;
}

void pignoufs_fsck(const char *fsname) {
    pignoufs_fs fs;
    // APPEL A NOTRE FONCTION D4OUVERTURE
    if (pignoufs_open_fs(&fs, fsname) != 0) {
        fprintf(stderr, "Erreur ouverture conteneur\n");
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
    int premier_bloc_donnee = 1 + nb_blocs_bitmap + nb_blocs_inodes;

    // ON PARCOURT LES INODES LIBRES
    for (int i = 0; i < nb_blocs_inodes; i++) {
        pignoufs_bloc *b = (pignoufs_bloc *)((char *)fs.data + (premier_inode_bloc + i) * BLOCK_SIZE);
        if (b->type != TYPE_INODE) continue;

        pignoufs_inode_data *d = (pignoufs_inode_data *)b->data;
        if ((d->flags & 1)) continue;

        int est_vide = 1;
        for (int k = 0; k < DATA_SIZE; k++) {
            if (b->data[k] != 0) {
                est_vide = 0;
                break;
            }
        }

        if (!est_vide) {
            fprintf(stderr, "Erreur : inode %d est libre mais contient des données non nulles.\n", i);
        }
    }

    // ON RECUPERE LE (ou les) BITMAP
    pignoufs_bloc **bitmap_blocs = malloc(nb_blocs_bitmap * sizeof(pignoufs_bloc *));
    if (!bitmap_blocs) {
        fprintf(stderr, "Erreur malloc bitmap_blocs\n");
        pignoufs_close_fs(&fs);
        return;
    }
    for (int i = 0; i < nb_blocs_bitmap; i++) {
        bitmap_blocs[i] = (pignoufs_bloc *)((char *)fs.data + (1 + i) * BLOCK_SIZE);
    }


    for (int bloc_id = premier_bloc_donnee; bloc_id < superbloc->nb_a; bloc_id++) {
        int byte_index = bloc_id / 8;
        int bit_index = bloc_id % 8;

        // Localise dans le bon bloc de bitmap
        int bitmap_bloc_index = byte_index / BLOCK_SIZE;
        int offset_dans_bloc = byte_index % BLOCK_SIZE;

        uint8_t *bitmap_bytes = bitmap_blocs[bitmap_bloc_index]->data;
        int est_libre = (bitmap_bytes[offset_dans_bloc] >> bit_index) & 1;

        pignoufs_bloc *bloc = (pignoufs_bloc *)((char *)fs.data + bloc_id * BLOCK_SIZE);

        if (est_libre) {
            // Vérifie que tout le contenu est nul
            int est_vide = 1;
            for (int i = 0; i < DATA_SIZE; i++) {
                if (bloc->data[i] != 0) {
                    est_vide = 0;
                    break;
                }
            }

            if (!est_vide) {
                fprintf(stderr, "Erreur : bloc %d est libre dans le bitmap mais contient des données.\n", bloc_id);
            }
        }
    }
    
    // Vérification du magic number
    if (memcmp(superbloc->magic, "pignoufs", 8) != 0) {
        printf("magicnb: %s\n",superbloc->magic);
        fprintf(stderr, "Erreur : magic number invalide.\n");
        pignoufs_close_fs(&fs);
        return;
    }

    // Appel SHA1
    lancer_verification_sha1(fsname, NULL);

    pignoufs_close_fs(&fs);

    printf("FSCK terminé : système de fichiers %s vérifié.\n", fsname);
}
