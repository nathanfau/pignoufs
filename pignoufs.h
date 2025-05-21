#ifndef PIGNOUFS_H
#define PIGNOUFS_H

#include <stdint.h>
#include <sys/mman.h>    
#include <fcntl.h>       
#include <unistd.h> 
#include <string.h> 
#include <sys/stat.h>

#define BLOCK_SIZE 4096 
#define DATA_SIZE 4000 
#define MAX_FILENAME 255 
#define INODE_BLOCKS 900 

#define TYPE_SUPERBLOC 1
#define TYPE_BITMAP 2
#define TYPE_INODE 3
#define TYPE_BLOC_LIBRE 4
#define TYPE_DONNEE 5
#define TYPE_INDIRECTION_SIMPLE 6
#define TYPE_INDIRECTION_DOUBLE 7


typedef struct {
    char magic[8];     
    int32_t nb_b; 
    int32_t nb_i; 
    int32_t nb_a; 
    int32_t nb_l;    
    int32_t nb_f;    
    char zero[3972];
    uint8_t sha1[20];
    int32_t type;          
    char unused[72];
} pignoufs_superbloc;

typedef struct {
    uint8_t data[DATA_SIZE]; 
    uint8_t sha1[20];        
    int32_t type;          
    char unused[72];
} pignoufs_bloc;

typedef struct {
    uint32_t flags;
    uint32_t taille;
    uint32_t creation;
    uint32_t acces;
    uint32_t modification;
    char nom[256];
    int32_t blocs[INODE_BLOCKS];
    int32_t bloc_indir;
    char extension[120];
} pignoufs_inode_data;

typedef struct {
    int fd;      
    size_t size;  
    void *data; 
} pignoufs_fs;

typedef struct {
    const char *fsname;
    const char *target_file;  // NULL pour tout verifier
} sha1_check_args;


int pignoufs_open_fs(pignoufs_fs *fs, const char *fsname);
void pignoufs_close_fs(pignoufs_fs *fs);
void liberer_bloc(pignoufs_bloc **bitmap_blocs, pignoufs_superbloc *superbloc, pignoufs_fs *fs, int bloc_a_liberer);
int chercher_inode_par_nom(pignoufs_fs *fs, const char *fsname, pignoufs_inode_data **inode_trouve, pignoufs_bloc **bloc_inode_trouve);
int chercher_creer_inode_par_nom(pignoufs_fs *fs, const char *fsname, pignoufs_inode_data **inode_trouve, pignoufs_bloc **bloc_inode_trouve);
uint32_t chercher_bloc_data(pignoufs_fs *fs, pignoufs_inode_data *inode_dest, int bloc_index);
void ajouter_bloc_a_inode(pignoufs_fs *fs, pignoufs_inode_data *inode_dest, int index_libre);
void afficher_superbloc(const char *fsname);
int trouver_bloc_libre(pignoufs_bloc **bitmap_blocs, pignoufs_superbloc *superbloc);
void *sha1_verification_routine(void *arg);

void pignoufs_mkfs(const char *fsname, int nb_inodes, int nb_blocs);

void pignoufs_ls(const char *fsname, int info_l);

void pignoufs_df(const char *fsname);

void pignoufs_cp(const char *fsname, const char *src, const char *dest, int input);

void pignoufs_rm(const char *fsname, const char *target_file);

void pignoufs_chmod(const char *fsname, const char *target_file, const char *mode);

void pignoufs_cat(const char *fsname, const char *target_file, FILE *out);

void pignoufs_fsck(const char *fsname);

int pignoufs_add_data(pignoufs_fs *fs, int fd_src, pignoufs_inode_data *inode_dest, pignoufs_bloc *bloc_inode_dest, int inode_found_or_created);
void pignoufs_add(const char *fsname, const char *src, const char *dest);
void pignoufs_addinput(const char *nom_conteneur, const char *chemin_interne);
void pignoufs_input(const char *fsname, const char *dest);

void handle_sigint(int sig);
int pignoufs_lock(const char *fsname, const char *target_file, const char mode, int bloquant, int pausant);

void lancer_verification_sha1(const char *fsname, const char *fichier);

#endif // PIGNOUFS_H
