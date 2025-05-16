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

int pignoufs_open_fs(pignoufs_fs *fs, const char *filename);
void pignoufs_close_fs(pignoufs_fs *fs);
void liberer_bloc(pignoufs_bloc **bitmap_blocs, pignoufs_superbloc *superbloc, pignoufs_fs *fs, int bloc_a_liberer);
int chercher_inode_par_nom(pignoufs_fs *fs, const char *filename, pignoufs_inode_data **inode_trouve, pignoufs_bloc **bloc_inode_trouve);
uint32_t chercher_bloc_data(pignoufs_fs *fs, pignoufs_inode_data *inode_dest, int bloc_index);
void ajouter_bloc_a_inode(pignoufs_fs *fs, pignoufs_inode_data *inode_dest, int index_libre);
void pignoufs_mkfs(const char *filename, int nb_inodes, int nb_blocs);
void afficher_superbloc(const char *filename);
int trouver_bloc_libre(pignoufs_bloc **bitmap_blocs, pignoufs_superbloc *superbloc);
void pignoufs_ls(const char *filename, const char *target_file);
void pignoufs_df(const char *filename);
void pignoufs_cp(const char *filename, const char *dest, const char *src);
void pignoufs_rm(const char *filename, const char *target_file);
void pignoufs_chmod(const char *filename, const char *target_file, const char *mode);
void pignoufs_cat(const char *filename, const char *target_file);
void pignoufs_add(const char *fsname, const char *src, const char *dest);

void handle_sigint(int sig);
void pignoufs_lock(const char *filename, const char *target_file, const char mode, int bloquant);

#endif // PIGNOUFS_H
