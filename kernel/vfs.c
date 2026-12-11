/* =============================================================================
 *  MistiOS - Sistema de archivos virtual (VFS)
 *
 *  Arbol jerarquico de nodos-i en memoria. Cada nodo es un directorio, un
 *  archivo regular (ramfs: datos en el heap del kernel) o un archivo virtual
 *  de /proc (procfs: su contenido se GENERA al leerlo, a partir del estado del
 *  kernel). La shell usa la misma interfaz (lookup/read/write) para todos:
 *  esa es la idea de un VFS.
 * ===========================================================================*/
#include "vfs.h"
#include "lib.h"
#include "memory.h"
#include "timer.h"
#include "io.h"

vnode_t vnodes[VFS_MAX_NODES];

static int node_alloc(void) {
    for (int i = 1; i < VFS_MAX_NODES; i++)
        if (vnodes[i].type == VN_FREE) return i;
    return -1;
}

static int find_child(int dir, const char* name, int len) {
    for (int c = vnodes[dir].child; c >= 0; c = vnodes[c].sibling)
        if ((int)strlen(vnodes[c].name) == len && !strncmp(vnodes[c].name, name, len)) return c;
    return -1;
}

/* Inserta en orden alfabetico para que ls salga ordenado */
static void link_child(int dir, int n) {
    vnodes[n].parent = dir;
    int* pp = &vnodes[dir].child;
    while (*pp >= 0 && strcmp(vnodes[*pp].name, vnodes[n].name) < 0) pp = &vnodes[*pp].sibling;
    vnodes[n].sibling = *pp;
    *pp = n;
}

static void unlink_child(int n) {
    int* pp = &vnodes[vnodes[n].parent].child;
    while (*pp >= 0) {
        if (*pp == n) { *pp = vnodes[n].sibling; return; }
        pp = &vnodes[*pp].sibling;
    }
}

int vfs_lookup(int cwd, const char* path) {
    int cur = (path[0] == '/') ? 0 : cwd;
    const char* p = path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char* s = p;
        while (*p && *p != '/') p++;
        int len = p - s;
        if (vnodes[cur].type != VN_DIR) return VFS_ENOTDIR;
        if (len == 1 && s[0] == '.') continue;
        if (len == 2 && s[0] == '.' && s[1] == '.') { cur = vnodes[cur].parent; continue; }
        int c = find_child(cur, s, len);
        if (c < 0) return VFS_ENOENT;
        cur = c;
    }
    return cur;
}

/* Separa "a/b/c" en directorio padre "a/b" y nombre "c" */
static int split_parent(int cwd, const char* path, char* name) {
    char tmp[128];
    strlcpy(tmp, path, sizeof(tmp));
    int l = strlen(tmp);
    while (l > 1 && tmp[l - 1] == '/') tmp[--l] = 0;
    char* slash = strrchr(tmp, '/');
    int parent;
    const char* base;
    if (!slash) { parent = cwd; base = tmp; }
    else if (slash == tmp) { parent = 0; base = tmp + 1; }
    else { *slash = 0; parent = vfs_lookup(cwd, tmp); base = slash + 1; }
    if (parent < 0) return parent;
    if (vnodes[parent].type != VN_DIR) return VFS_ENOTDIR;
    int bl = strlen(base);
    if (bl == 0 || bl >= VFS_NAME_LEN || !strcmp(base, ".") || !strcmp(base, "..")) return VFS_EINVAL;
    strlcpy(name, base, VFS_NAME_LEN);
    return parent;
}

int vfs_create(int cwd, const char* path, vtype_t type) {
    char name[VFS_NAME_LEN];
    int parent = split_parent(cwd, path, name);
    if (parent < 0) return parent;
    if (parent == vfs_lookup(0, "/proc")) return VFS_EROFS;
    if (find_child(parent, name, strlen(name)) >= 0) return VFS_EEXIST;
    int n = node_alloc();
    if (n < 0) return VFS_ENOSPC;
    memset(&vnodes[n], 0, sizeof(vnode_t));
    strlcpy(vnodes[n].name, name, VFS_NAME_LEN);
    vnodes[n].type = type;
    vnodes[n].child = -1;
    vnodes[n].ctime = vnodes[n].mtime = ticks;
    link_child(parent, n);
    return n;
}

int vfs_write(int n, const char* data, u32 len, int append) {
    vnode_t* v = &vnodes[n];
    if (v->type == VN_DIR) return VFS_EISDIR;
    if (v->type == VN_PROC) return VFS_EROFS;
    u32 newsize = append ? v->size + len : len;
    if (newsize > v->cap) {                       /* crecer el bloque de datos */
        u32 cap = (newsize + 63) & ~63u;
        char* nd = kmalloc(cap);
        if (!nd) return VFS_ENOSPC;
        if (append && v->data) memcpy(nd, v->data, v->size);
        kfree(v->data);
        v->data = nd;
        v->cap = cap;
    }
    memcpy(v->data + (append ? v->size : 0), data, len);
    v->size = newsize;
    v->mtime = ticks;
    return len;
}

int vfs_read(int n, char* buf, u32 max) {
    vnode_t* v = &vnodes[n];
    if (v->type == VN_DIR) return VFS_EISDIR;
    if (v->type == VN_PROC) return v->gen(buf, max);   /* contenido generado */
    u32 len = v->size < max ? v->size : max;
    if (len) memcpy(buf, v->data, len);
    return len;
}

int vfs_remove(int cwd, const char* path) {
    int n = vfs_lookup(cwd, path);
    if (n < 0) return n;
    if (n == 0 || vnodes[n].type == VN_PROC || n == vfs_lookup(0, "/proc")) return VFS_EROFS;
    if (vnodes[n].type == VN_DIR && vnodes[n].child >= 0) return VFS_ENOTEMPTY;
    for (int c = cwd; ; c = vnodes[c].parent) {        /* no borrar el dir. actual */
        if (c == n) return VFS_EBUSY;
        if (c == 0) break;
    }
    unlink_child(n);
    kfree(vnodes[n].data);
    vnodes[n].type = VN_FREE;
    return VFS_OK;
}

int vfs_move(int cwd, const char* src, const char* dst) {
    int n = vfs_lookup(cwd, src);
    if (n < 0) return n;
    if (n == 0 || vnodes[n].type == VN_PROC) return VFS_EROFS;
    int d = vfs_lookup(cwd, dst);
    char name[VFS_NAME_LEN];
    int parent;
    if (d >= 0 && vnodes[d].type == VN_DIR) {          /* mover dentro de un directorio */
        parent = d;
        strlcpy(name, vnodes[n].name, VFS_NAME_LEN);
    } else if (d >= 0) {
        return VFS_EEXIST;
    } else {
        parent = split_parent(cwd, dst, name);
        if (parent < 0) return parent;
    }
    for (int c = parent; ; c = vnodes[c].parent) {     /* evitar mover un dir dentro de si mismo */
        if (c == n) return VFS_EINVAL;
        if (c == 0) break;
    }
    if (find_child(parent, name, strlen(name)) >= 0) return VFS_EEXIST;
    unlink_child(n);
    strlcpy(vnodes[n].name, name, VFS_NAME_LEN);
    link_child(parent, n);
    return VFS_OK;
}

void vfs_path(int n, char* buf, int max) {
    if (n == 0) { strlcpy(buf, "/", max); return; }
    int chain[32], depth = 0;
    for (int c = n; c != 0 && depth < 32; c = vnodes[c].parent) chain[depth++] = c;
    buf[0] = 0;
    int pos = 0;
    for (int i = depth - 1; i >= 0; i--) {
        pos += snprintf(buf + pos, max - pos, "/%s", vnodes[chain[i]].name);
        if (pos >= max) break;
    }
}

const char* vfs_strerror(int e) {
    switch (e) {
    case VFS_ENOENT:    return "no existe el archivo o directorio";
    case VFS_EEXIST:    return "ya existe";
    case VFS_ENOTDIR:   return "no es un directorio";
    case VFS_ENOTEMPTY: return "el directorio no está vacío";
    case VFS_ENOSPC:    return "no hay espacio (nodos o memoria)";
    case VFS_EINVAL:    return "nombre o ruta inválida";
    case VFS_EISDIR:    return "es un directorio";
    case VFS_EROFS:     return "sistema de archivos de solo lectura (/proc)";
    case VFS_EBUSY:     return "el directorio está en uso";
    }
    return "error desconocido";
}

void vfs_stats(int* nodes, u32* bytes) {
    *nodes = 0; *bytes = 0;
    for (int i = 0; i < VFS_MAX_NODES; i++)
        if (vnodes[i].type != VN_FREE) { (*nodes)++; *bytes += vnodes[i].size; }
}

void vfs_register_proc(const char* name, vgen_t gen) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%s", name);
    char nm[VFS_NAME_LEN];
    int parent = split_parent(0, path, nm);
    if (parent < 0) return;
    int n = node_alloc();
    if (n < 0) return;
    memset(&vnodes[n], 0, sizeof(vnode_t));
    strlcpy(vnodes[n].name, nm, VFS_NAME_LEN);
    vnodes[n].type = VN_PROC;
    vnodes[n].child = -1;
    vnodes[n].gen = gen;
    vnodes[n].ctime = vnodes[n].mtime = ticks;
    link_child(parent, n);
}

static void put_file(const char* path, const char* text) {
    int n = vfs_create(0, path, VN_FILE);
    if (n >= 0) vfs_write(n, text, strlen(text), 0);
}

void vfs_init(void) {
    memset(vnodes, 0, sizeof(vnodes));
    strlcpy(vnodes[0].name, "/", VFS_NAME_LEN);
    vnodes[0].type = VN_DIR;
    vnodes[0].parent = 0;
    vnodes[0].child = -1;
    vnodes[0].sibling = -1;

    vfs_create(0, "/bin", VN_DIR);
    vfs_create(0, "/etc", VN_DIR);
    vfs_create(0, "/home", VN_DIR);
    vfs_create(0, "/tmp", VN_DIR);
    vfs_create(0, "/proc", VN_DIR);

    put_file("/README.txt",
        "MistiOS - Mini Sistema Operativo educativo\n"
        "Escribe 'help' para ver los comandos disponibles.\n"
        "Los archivos viven en memoria (ramfs): se pierden al apagar.\n");
    put_file("/etc/motd", "Bienvenido a MistiOS. Que tengas un buen día!\n");
    put_file("/etc/version", "MistiOS 1.0 (i386, 32 bits)\n");
    put_file("/home/notas.txt", "Proyecto final de Sistemas Operativos - UNSA 2026-B\n");
}
