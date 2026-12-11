/* MistiOS - sistema de archivos virtual (VFS) */
#ifndef VFS_H
#define VFS_H
#include "types.h"

#define VFS_MAX_NODES 128
#define VFS_NAME_LEN  28

typedef enum { VN_FREE = 0, VN_DIR, VN_FILE, VN_PROC } vtype_t;
typedef int (*vgen_t)(char* buf, int max);    /* generador de contenido (procfs) */

/* Nodo-i (inodo) del VFS */
typedef struct vnode {
    char name[VFS_NAME_LEN];
    vtype_t type;
    int parent, child, sibling;    /* arbol: primer hijo y siguiente hermano */
    char* data;                    /* contenido (ramfs) */
    u32 size, cap;
    u32 ctime, mtime;              /* ticks de creacion y modificacion */
    vgen_t gen;
} vnode_t;

enum { VFS_OK = 0, VFS_ENOENT = -1, VFS_EEXIST = -2, VFS_ENOTDIR = -3, VFS_ENOTEMPTY = -4,
       VFS_ENOSPC = -5, VFS_EINVAL = -6, VFS_EISDIR = -7, VFS_EROFS = -8, VFS_EBUSY = -9 };

extern vnode_t vnodes[VFS_MAX_NODES];

void vfs_init(void);
int  vfs_lookup(int cwd, const char* path);
int  vfs_create(int cwd, const char* path, vtype_t type);
int  vfs_write(int n, const char* data, u32 len, int append);
int  vfs_read(int n, char* buf, u32 max);
int  vfs_remove(int cwd, const char* path);
int  vfs_move(int cwd, const char* src, const char* dst);
void vfs_path(int n, char* buf, int max);
const char* vfs_strerror(int e);
void vfs_stats(int* nodes, u32* bytes);
void vfs_register_proc(const char* name, vgen_t gen);

#endif
