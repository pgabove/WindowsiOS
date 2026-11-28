// SPDX-License-Identifier: GPL-2.0-or-later
// iPad addition: FAT16 disk image from a folder (see winios_fatimg.h).
#include "winios_fatimg.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SECTOR 512u
#define PART_LBA 2048u
#define RESERVED_SECS 4u
#define ROOT_ENTRIES 512u
#define MAX_DEPTH 16
#define MAX_NODES 20000
#define FAT16_MIN_CLUSTERS 4096u
#define FAT16_MAX_CLUSTERS 65524u
/* 2026-01-01 00:00 for every entry */
#define FAT_DATE ((uint16_t)(((2026 - 1980) << 9) | (1 << 5) | 1))

typedef struct Node {
    char *name;            /* UTF-8, as found on disk */
    char *path;            /* full source path */
    int is_dir;
    uint64_t size;         /* files: bytes; dirs: directory table bytes */
    struct Node **kids;
    int nkids;
    uint32_t first_cluster;
    uint32_t nclusters;
    uint8_t short_name[11];
} Node;

typedef struct {
    int nodes;
    char *err;
    unsigned errlen;
} Ctx;

static int fail(Ctx *c, const char *fmt, ...) {
    if (c->err && c->errlen) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(c->err, c->errlen, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static void free_node(Node *n) {
    if (!n) return;
    for (int i = 0; i < n->nkids; i++) free_node(n->kids[i]);
    free(n->kids);
    free(n->name);
    free(n->path);
    free(n);
}

/* UTF-8 to UTF-16; returns the number of units, or -1 if too long or malformed. */
static int utf16_of(const char *s, uint16_t *out, int cap) {
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        uint32_t cp;
        if (*p < 0x80) cp = *p++;
        else if ((*p & 0xe0) == 0xc0 && (p[1] & 0xc0) == 0x80) { cp = ((p[0] & 0x1fu) << 6) | (p[1] & 0x3fu); p += 2; }
        else if ((*p & 0xf0) == 0xe0 && (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80) {
            cp = ((p[0] & 0x0fu) << 12) | ((p[1] & 0x3fu) << 6) | (p[2] & 0x3fu); p += 3;
        } else if ((*p & 0xf8) == 0xf0 && (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80 && (p[3] & 0xc0) == 0x80) {
            cp = ((p[0] & 0x07u) << 18) | ((p[1] & 0x3fu) << 12) | ((p[2] & 0x3fu) << 6) | (p[3] & 0x3fu); p += 4;
        } else return -1;
        if (cp >= 0x10000) {
            if (n + 2 > cap) return -1;
            cp -= 0x10000;
            out[n++] = (uint16_t)(0xd800 | (cp >> 10));
            out[n++] = (uint16_t)(0xdc00 | (cp & 0x3ff));
        } else {
            if (n + 1 > cap) return -1;
            out[n++] = (uint16_t)cp;
        }
    }
    return n;
}

static int lfn_entries(const char *name) {
    uint16_t u[260];
    int n = utf16_of(name, u, 255);
    return n <= 0 ? -1 : (n + 12) / 13;
}

/* Names Windows can't hold on FAT */
static int name_ok(const char *name) {
    if (!*name || strlen(name) > 255) return 0;
    for (const char *p = name; *p; p++)
        if ((unsigned char)*p < 0x20 || strchr("\"*/:<>?\\|", *p)) return 0;
    return name[strlen(name) - 1] != '.' && name[strlen(name) - 1] != ' ';
}

static int cmp_kids(const void *a, const void *b) {
    const Node *x = *(Node *const *)a, *y = *(Node *const *)b;
    return strcmp(x->name, y->name);
}

static Node *scan(Ctx *c, const char *path, const char *name, int depth) {
    struct stat st;
    if (stat(path, &st) != 0) { fail(c, "can't read %s", name); return NULL; }
    if (++c->nodes > MAX_NODES) { fail(c, "too many files in the Drivers folder"); return NULL; }
    Node *n = calloc(1, sizeof *n);
    if (!n) { fail(c, "out of memory"); return NULL; }
    n->name = strdup(name);
    n->path = strdup(path);
    if (S_ISREG(st.st_mode)) {
        n->size = (uint64_t)st.st_size;
        if (n->size >= 0xffffffffull) { fail(c, "%s is too big for the drivers disk", name); free_node(n); return NULL; }
        return n;
    }
    if (!S_ISDIR(st.st_mode)) { free_node(n); return (Node *)-1; }
    n->is_dir = 1;
    if (depth > MAX_DEPTH) { fail(c, "folders nested too deep in the Drivers folder"); free_node(n); return NULL; }
    DIR *d = opendir(path);
    if (!d) { fail(c, "can't open folder %s", name); free_node(n); return NULL; }
    struct dirent *e;
    int cap = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (!name_ok(e->d_name)) continue;
        size_t len = strlen(path) + strlen(e->d_name) + 2;
        char *kp = malloc(len);
        if (!kp) { closedir(d); free_node(n); fail(c, "out of memory"); return NULL; }
        snprintf(kp, len, "%s/%s", path, e->d_name);
        Node *k = scan(c, kp, e->d_name, depth + 1);
        free(kp);
        if (k == (Node *)-1) continue;
        if (!k) { closedir(d); free_node(n); return NULL; }
        if (n->nkids == cap) {
            cap = cap ? cap * 2 : 16;
            Node **nk = realloc(n->kids, (size_t)cap * sizeof *nk);
            if (!nk) { closedir(d); free_node(k); free_node(n); fail(c, "out of memory"); return NULL; }
            n->kids = nk;
        }
        n->kids[n->nkids++] = k;
    }
    closedir(d);
    if (n->nkids > 1) qsort(n->kids, (size_t)n->nkids, sizeof *n->kids, cmp_kids);
    return n;
}

/* Directory table size in entries. The root also holds the volume label; others hold "." and "..". */
static int dir_entries(Node *d, int is_root) {
    int count = is_root ? 1 : 2;
    for (int i = 0; i < d->nkids; i++) {
        int l = lfn_entries(d->kids[i]->name);
        if (l < 0) return -1;
        count += l + 1;
    }
    return count;
}

static int size_dirs(Ctx *c, Node *d, int is_root) {
    int ents = dir_entries(d, is_root);
    if (ents < 0) return fail(c, "a name in the Drivers folder can't be stored");
    if (ents > 65535) return fail(c, "too many files in one folder");
    if (is_root && ents > (int)ROOT_ENTRIES) return fail(c, "too many files at the top of the Drivers folder; put them in subfolders");
    d->size = (uint64_t)ents * 32u;
    for (int i = 0; i < d->nkids; i++)
        if (d->kids[i]->is_dir && size_dirs(c, d->kids[i], 0) != 0) return -1;
    return 0;
}

static uint64_t clusters_needed(Node *d, int is_root, uint32_t cs) {
    uint64_t total = is_root ? 0 : (d->size + cs - 1) / cs;
    for (int i = 0; i < d->nkids; i++) {
        Node *k = d->kids[i];
        total += k->is_dir ? clusters_needed(k, 0, cs) : (k->size + cs - 1) / cs;
    }
    return total;
}

static void assign_clusters(Node *d, int is_root, uint32_t cs, uint32_t *next) {
    if (!is_root) {
        d->nclusters = (uint32_t)((d->size + cs - 1) / cs);
        d->first_cluster = *next;
        *next += d->nclusters;
    }
    for (int i = 0; i < d->nkids; i++) {
        Node *k = d->kids[i];
        if (k->is_dir) assign_clusters(k, 0, cs, next);
        else {
            k->nclusters = (uint32_t)((k->size + cs - 1) / cs);
            k->first_cluster = k->nclusters ? *next : 0;
            *next += k->nclusters;
        }
    }
}

static void make_short_names(Node *d) {
    for (int i = 0; i < d->nkids; i++) {
        Node *k = d->kids[i];
        const char *dot = strrchr(k->name, '.');
        if (dot == k->name) dot = NULL;
        char base[9] = {0}, ext[4] = {0};
        int bl = 0, el = 0;
        for (const char *p = k->name; *p && p != dot && bl < 6; p++) {
            unsigned char ch = (unsigned char)*p;
            if (ch == ' ' || ch == '.') continue;
            if (ch >= 'a' && ch <= 'z') ch = (unsigned char)(ch - 32);
            if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || strchr("!#$%&'()-@^_`{}~", ch))) ch = '_';
            base[bl++] = (char)ch;
        }
        if (!bl) base[bl++] = '_';
        if (dot) for (const char *p = dot + 1; *p && el < 3; p++) {
            unsigned char ch = (unsigned char)*p;
            if (ch == ' ') continue;
            if (ch >= 'a' && ch <= 'z') ch = (unsigned char)(ch - 32);
            if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || strchr("!#$%&'()-@^_`{}~", ch))) ch = '_';
            ext[el++] = (char)ch;
        }
        /* BASE~N, unique within the folder because N is the entry's own position */
        char tail[12];
        snprintf(tail, sizeof tail, "~%d", i + 1);
        int keep = 8 - (int)strlen(tail);
        if (bl > keep) bl = keep;
        memset(k->short_name, ' ', 11);
        memcpy(k->short_name, base, (size_t)bl);
        memcpy(k->short_name + bl, tail, strlen(tail));
        memcpy(k->short_name + 8, ext, (size_t)el);
        if (k->is_dir) make_short_names(k);
    }
}

static uint8_t sfn_checksum(const uint8_t sn[11]) {
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++) sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + sn[i]);
    return sum;
}

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

static void short_entry(uint8_t *e, const uint8_t name[11], uint8_t attr, uint32_t cluster, uint32_t size) {
    memset(e, 0, 32);
    memcpy(e, name, 11);
    e[11] = attr;
    put16(e + 16, FAT_DATE); /* created */
    put16(e + 18, FAT_DATE); /* accessed */
    put16(e + 24, FAT_DATE); /* written */
    put16(e + 26, (uint16_t)cluster);
    put32(e + 28, size);
}

/* Fills a directory table; returns bytes used. */
static size_t fill_dir(uint8_t *tab, Node *d, Node *parent, int is_root) {
    size_t off = 0;
    if (is_root) {
        static const uint8_t label[11] = {'W', 'I', 'N', 'D', 'R', 'I', 'V', 'E', 'R', 'S', ' '};
        short_entry(tab, label, 0x08, 0, 0);
        off += 32;
    } else {
        static const uint8_t dot[11] = {'.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
        static const uint8_t dotdot[11] = {'.', '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
        short_entry(tab, dot, 0x10, d->first_cluster, 0);
        short_entry(tab + 32, dotdot, 0x10, parent ? parent->first_cluster : 0, 0);
        off += 64;
    }
    for (int i = 0; i < d->nkids; i++) {
        Node *k = d->kids[i];
        uint16_t u[260];
        int n = utf16_of(k->name, u, 255);
        int nl = (n + 12) / 13;
        uint8_t sum = sfn_checksum(k->short_name);
        for (int s = nl; s >= 1; s--) {
            uint8_t *e = tab + off;
            memset(e, 0, 32);
            e[0] = (uint8_t)(s | (s == nl ? 0x40 : 0));
            e[11] = 0x0f;
            e[13] = sum;
            static const int pos[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
            for (int j = 0; j < 13; j++) {
                int idx = (s - 1) * 13 + j;
                uint16_t ch = idx < n ? u[idx] : idx == n ? 0x0000 : 0xffff;
                put16(e + pos[j], ch);
            }
            off += 32;
        }
        short_entry(tab + off, k->short_name, k->is_dir ? 0x10 : 0x20, k->first_cluster,
                    k->is_dir ? 0 : (uint32_t)k->size);
        off += 32;
    }
    return off;
}

typedef struct {
    int fd;
    uint64_t data_off;   /* byte offset of cluster 2 */
    uint32_t cs;
    uint16_t *fat;
    uint64_t files;
} Out;

static void chain(Out *o, uint32_t first, uint32_t n) {
    for (uint32_t i = 0; i < n; i++)
        o->fat[first + i] = (i + 1 == n) ? 0xffff : (uint16_t)(first + i + 1);
}

static int pwrite_all(int fd, const void *buf, size_t len, uint64_t off) {
    const uint8_t *p = buf;
    while (len) {
        ssize_t w = pwrite(fd, p, len, (off_t)off);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        p += w; len -= (size_t)w; off += (uint64_t)w;
    }
    return 0;
}

static int write_tree(Ctx *c, Out *o, Node *d, Node *parent, int is_root, uint64_t root_off) {
    uint8_t *tab = calloc(1, is_root ? ROOT_ENTRIES * 32u : (size_t)d->nclusters * o->cs);
    if (!tab) return fail(c, "out of memory");
    size_t used = fill_dir(tab, d, parent, is_root);
    int rc;
    if (is_root) rc = pwrite_all(o->fd, tab, used, root_off);
    else {
        chain(o, d->first_cluster, d->nclusters);
        rc = pwrite_all(o->fd, tab, used, o->data_off + (uint64_t)(d->first_cluster - 2) * o->cs);
    }
    free(tab);
    if (rc) return fail(c, "can't write the drivers disk");
    static uint8_t buf[1 << 20];
    for (int i = 0; i < d->nkids; i++) {
        Node *k = d->kids[i];
        if (k->is_dir) {
            if (write_tree(c, o, k, is_root ? NULL : d, 0, root_off)) return -1;
            continue;
        }
        o->files++;
        if (!k->nclusters) continue;
        chain(o, k->first_cluster, k->nclusters);
        int in = open(k->path, O_RDONLY);
        if (in < 0) return fail(c, "can't read %s", k->name);
        uint64_t off = o->data_off + (uint64_t)(k->first_cluster - 2) * o->cs, left = k->size;
        while (left) {
            ssize_t r = read(in, buf, left < sizeof buf ? (size_t)left : sizeof buf);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) { close(in); return fail(c, "can't read %s", k->name); }
            if (pwrite_all(o->fd, buf, (size_t)r, off)) { close(in); return fail(c, "can't write the drivers disk"); }
            off += (uint64_t)r; left -= (uint64_t)r;
        }
        close(in);
    }
    return 0;
}

int winios_fatimg_build(const char *src_dir, const char *out_path, char *err, unsigned errlen,
                        uint64_t *out_files) {
    Ctx c = {0, err, errlen};
    if (err && errlen) err[0] = 0;
    Node *root = scan(&c, src_dir, "Drivers", 0);
    if (!root || root == (Node *)-1 || !root->is_dir) {
        if (root && root != (Node *)-1) free_node(root);
        return (err && *err) ? -1 : fail(&c, "the Drivers folder is missing");
    }
    if (size_dirs(&c, root, 1) != 0) { free_node(root); return -1; }

    uint32_t spc = 0, nclus = 0, cs = 0;
    for (uint32_t s = 4; s <= 64; s *= 2) {
        uint64_t need = clusters_needed(root, 1, s * SECTOR) + 16;
        if (need <= FAT16_MAX_CLUSTERS) {
            spc = s;
            cs = s * SECTOR;
            nclus = need < FAT16_MIN_CLUSTERS ? FAT16_MIN_CLUSTERS : (uint32_t)need;
            break;
        }
    }
    if (!spc) { free_node(root); return fail(&c, "the Drivers folder holds more than the disk can (about 1.9 GB)"); }

    uint32_t fat_secs = ((nclus + 2) * 2 + SECTOR - 1) / SECTOR;
    uint32_t root_secs = ROOT_ENTRIES * 32 / SECTOR;
    uint32_t vol_secs = RESERVED_SECS + 2 * fat_secs + root_secs + nclus * spc;
    uint64_t disk_bytes = ((uint64_t)PART_LBA + vol_secs) * SECTOR;
    disk_bytes = (disk_bytes + (1u << 20) - 1) & ~(uint64_t)((1u << 20) - 1);

    make_short_names(root);
    uint32_t next = 2;
    assign_clusters(root, 1, cs, &next);

    unlink(out_path);
    int fd = open(out_path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { free_node(root); return fail(&c, "can't create the drivers disk"); }
    if (ftruncate(fd, (off_t)disk_bytes) != 0) { close(fd); unlink(out_path); free_node(root); return fail(&c, "not enough free space for the drivers disk"); }

    uint8_t sec[SECTOR];
    /* MBR with one FAT16 (LBA) partition */
    memset(sec, 0, sizeof sec);
    put32(sec + 440, 0x57494e44u);
    uint8_t *pe = sec + 446;
    pe[1] = 0xfe; pe[2] = 0xff; pe[3] = 0xff;
    pe[4] = 0x0e;
    pe[5] = 0xfe; pe[6] = 0xff; pe[7] = 0xff;
    put32(pe + 8, PART_LBA);
    put32(pe + 12, vol_secs);
    sec[510] = 0x55; sec[511] = 0xaa;
    int rc = pwrite_all(fd, sec, SECTOR, 0);

    /* FAT16 boot sector */
    memset(sec, 0, sizeof sec);
    sec[0] = 0xeb; sec[1] = 0x3c; sec[2] = 0x90;
    memcpy(sec + 3, "MSWIN4.1", 8);
    put16(sec + 11, SECTOR);
    sec[13] = (uint8_t)spc;
    put16(sec + 14, RESERVED_SECS);
    sec[16] = 2;
    put16(sec + 17, ROOT_ENTRIES);
    put16(sec + 19, vol_secs < 65536 ? (uint16_t)vol_secs : 0);
    sec[21] = 0xf8;
    put16(sec + 22, (uint16_t)fat_secs);
    put16(sec + 24, 63);
    put16(sec + 26, 255);
    put32(sec + 28, PART_LBA);
    put32(sec + 32, vol_secs < 65536 ? 0 : vol_secs);
    sec[36] = 0x80;
    sec[38] = 0x29;
    put32(sec + 39, 0x20261128u);
    memcpy(sec + 43, "WINDRIVERS ", 11);
    memcpy(sec + 54, "FAT16   ", 8);
    sec[510] = 0x55; sec[511] = 0xaa;
    uint64_t vol_off = (uint64_t)PART_LBA * SECTOR;
    rc |= pwrite_all(fd, sec, SECTOR, vol_off);

    Out o = {fd, vol_off + (uint64_t)(RESERVED_SECS + 2 * fat_secs + root_secs) * SECTOR, cs, NULL, 0};
    o.fat = calloc(fat_secs * SECTOR / 2, sizeof(uint16_t));
    if (!o.fat || rc) {
        free(o.fat); close(fd); unlink(out_path); free_node(root);
        return fail(&c, rc ? "can't write the drivers disk" : "out of memory");
    }
    o.fat[0] = 0xfff8;
    o.fat[1] = 0xffff;
    uint64_t root_off = vol_off + (uint64_t)(RESERVED_SECS + 2 * fat_secs) * SECTOR;
    if (write_tree(&c, &o, root, NULL, 1, root_off) != 0) {
        free(o.fat); close(fd); unlink(out_path); free_node(root);
        return -1;
    }
    for (int f = 0; f < 2 && !rc; f++)
        rc = pwrite_all(fd, o.fat, (size_t)fat_secs * SECTOR,
                        vol_off + (uint64_t)(RESERVED_SECS + (uint32_t)f * fat_secs) * SECTOR);
    if (!rc) rc = fsync(fd);
    free(o.fat);
    close(fd);
    free_node(root);
    if (rc) { unlink(out_path); return fail(&c, "can't write the drivers disk"); }
    if (out_files) *out_files = o.files;
    return 0;
}
