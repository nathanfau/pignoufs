#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "pignoufs.h"

extern int trouver_inode_par_nom(int fd, const char *nom);

void pignoufs_cp(const char *fsname, const char *dest, const char *src) {
    if (strncmp(dest, "//", 2) != 0) {
        fprintf(stderr, "Erreur : le nom de fichier interne doit commencer par '//'\n");
        return;
    }

    int interne_src = (strncmp(src, "//", 2) == 0);
    FILE *fsrc = NULL;
    int taille;
    int fd = open(fsname, O_RDWR);
    if (fd == -1) {
        perror("Erreur lors de l'ouverture du conteneur");
        return;
    }

    pignoufs_superbloc superbloc;
    lseek(fd, 0, SEEK_SET);
    read(fd, &superbloc, sizeof(superbloc));

    pignoufs_bitmap bitmap;
    read(fd, &bitmap, sizeof(bitmap));

    pignoufs_inode inode_src;
    if (interne_src) {
        const char *clean_name = src + 2;
        int inode_index = trouver_inode_par_nom(fd, clean_name);
        if (inode_index == -1) {
            fprintf(stderr, "Fichier source interne introuvable.\n");
            close(fd);
            return;
        }
        lseek(fd, sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap) + inode_index * sizeof(pignoufs_inode), SEEK_SET);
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
    }

    int nb_blocs = (taille + DATA_SIZE - 1) / DATA_SIZE;
    int blocs_directs = nb_blocs <= 900 ? nb_blocs : 900;
    int restants = nb_blocs - blocs_directs;
    int blocs_indirects = restants;

    pignoufs_inode inode_dest;
    memset(&inode_dest, 0, sizeof(pignoufs_inode));
    strncpy(inode_dest.nom, dest + 2, MAX_FILENAME);
    inode_dest.taille = taille;

    uint8_t buffer_bloc[DATA_SIZE];

    // Blocs directs
    for (int i = 0; i < blocs_directs; i++) {
        int bloc_libre = -1;
        for (int j = 0; j < MAX_BLOCKS; j++) {
            if (!(bitmap.octets[j / 8] & (1 << (j % 8)))) {
                bloc_libre = j;
                bitmap.octets[j / 8] |= (1 << (j % 8));
                break;
            }
        }
        inode_dest.blocs[i] = bloc_libre;

        if (interne_src) {
            int bloc_source = inode_src.blocs[i];
            lseek(fd, bloc_source * BLOCK_SIZE, SEEK_SET);
            read(fd, buffer_bloc, DATA_SIZE);
        } else {
            fread(buffer_bloc, 1, DATA_SIZE, fsrc);
        }

        lseek(fd, bloc_libre * BLOCK_SIZE, SEEK_SET);
        write(fd, buffer_bloc, DATA_SIZE);
    }

    // Blocs indirects (simple ou double selon la taille)
    if (blocs_indirects > 0) {
        int bloc_indir = -1;
        for (int j = 0; j < MAX_BLOCKS; j++) {
            if (!(bitmap.octets[j / 8] & (1 << (j % 8)))) {
                bloc_indir = j;
                bitmap.octets[j / 8] |= (1 << (j % 8));
                break;
            }
        }
        inode_dest.bloc_indir = bloc_indir;

        int total_indirects = blocs_indirects;
        int indirect_blocks[1024 * 1024]; // supporte jusqu'a 1024*1024 blocs indirects
        int pos = 0;

        for (int i = 0; i < total_indirects; i++) {
            int bloc_libre = -1;
            for (int j = 0; j < MAX_BLOCKS; j++) {
                if (!(bitmap.octets[j / 8] & (1 << (j % 8)))) {
                    bloc_libre = j;
                    bitmap.octets[j / 8] |= (1 << (j % 8));
                    break;
                }
            }
            indirect_blocks[pos++] = bloc_libre;

            if (interne_src) {
                // lecture d'un bloc indirect (simple ou double) dans inode_src
                lseek(fd, inode_src.bloc_indir * BLOCK_SIZE + i * sizeof(int), SEEK_SET);
                int bloc_source;
                read(fd, &bloc_source, sizeof(int));
                lseek(fd, bloc_source * BLOCK_SIZE, SEEK_SET);
                read(fd, buffer_bloc, DATA_SIZE);
            } else {
                fread(buffer_bloc, 1, DATA_SIZE, fsrc);
            }

            lseek(fd, bloc_libre * BLOCK_SIZE, SEEK_SET);
            write(fd, buffer_bloc, DATA_SIZE);
        }

        lseek(fd, bloc_indir * BLOCK_SIZE, SEEK_SET);
        write(fd, indirect_blocks, pos * sizeof(int));
    }

    // Écriture finale de l'inode
    int inode_index = -1;
    for (int i = 0; i < MAX_INODES; i++) {
        off_t pos = sizeof(pignoufs_superbloc) + sizeof(pignoufs_bitmap) + i * sizeof(pignoufs_inode);
        pignoufs_inode tmp;
        lseek(fd, pos, SEEK_SET);
        read(fd, &tmp, sizeof(pignoufs_inode));
        if (tmp.nom[0] == '\0') {
            inode_index = i;
            lseek(fd, pos, SEEK_SET);
            write(fd, &inode_dest, sizeof(pignoufs_inode));
            break;
        }
    }

    // Mise à jour superbloc et bitmap
    lseek(fd, 0, SEEK_SET);
    superbloc.nb_f++;
    write(fd, &superbloc, sizeof(superbloc));
    write(fd, &bitmap, sizeof(bitmap));

    if (fsrc) fclose(fsrc);
    close(fd);
}
