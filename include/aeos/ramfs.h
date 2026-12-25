/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/ramfs.h
 * Description: RAM-based filesystem (in-memory filesystem)
 * ============================================================================ */

#ifndef AEOS_RAMFS_H
#define AEOS_RAMFS_H

#include <aeos/vfs.h>
#include <aeos/types.h>

#define RAMFS_MAX_FILE_SIZE  (256 * 1024)
#define RAMFS_MAX_FILES      64     /* per directory */

typedef struct ramfs_dirent {
    char name[MAX_FILENAME_LEN];
    vfs_inode_t *inode;
    struct ramfs_dirent *next;
} ramfs_dirent_t;

/* What fs_data of a ramfs inode points at */
typedef struct ramfs_inode {
    char *data;                 /* A file's contents */
    size_t data_size;           /* Room in data. The file's size is in the inode. */
    ramfs_dirent_t *entries;    /* A directory's entries, oldest first */
    size_t num_entries;
} ramfs_inode_t;

/**
 * Make an empty filesystem. Returns NULL when there is no memory.
 */
vfs_filesystem_t *ramfs_create(void);

#endif /* AEOS_RAMFS_H */

/* ============================================================================
 * End of ramfs.h
 * ============================================================================ */
