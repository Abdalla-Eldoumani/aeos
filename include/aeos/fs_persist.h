/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/fs_persist.h
 * Description: Filesystem persistence (save/load state)
 * ============================================================================ */

#ifndef AEOS_FS_PERSIST_H
#define AEOS_FS_PERSIST_H

#include <aeos/types.h>
#include <aeos/vfs.h>

/* The file on the host, in the folder QEMU was started from */
#define FS_IMAGE_FILENAME "aeos_fs.img"

#define FS_MAGIC 0x41454F53     /* "AEOS" */
#define FS_VERSION 1
#define FS_IMAGE_MAX_SIZE (2 * 1024 * 1024)

/* An image is this header, then the root's entry with everything inside it. An
 * entry is followed by the file's bytes, or by one entry for each child. */
typedef struct fs_image_header {
    uint32_t magic;
    uint32_t version;
    uint32_t unused[3];
    uint32_t data_size;     /* Bytes after the header */
} fs_image_header_t;

typedef struct fs_inode_entry {
    uint64_t ino;
    uint32_t type;
    uint32_t mode;
    uint64_t size;
    uint64_t parent_ino;    /* 0 for the root */
    char name[64];
    uint32_t data_offset;   /* Where the file's bytes start, 0 if it's empty */
    uint32_t num_children;
} fs_inode_entry_t;

/**
 * Write fs into buffer. Returns how many bytes it took, or -1 if they don't fit.
 */
ssize_t fs_save(vfs_filesystem_t *fs, void *buffer, size_t buffer_size);

/**
 * Add everything in an image to fs, which should be empty. Returns -1 when the
 * image is damaged. The files before the damage are there then.
 */
int fs_load(vfs_filesystem_t *fs, const void *buffer, size_t buffer_size);

/**
 * The same through FS_IMAGE_FILENAME. Both need semihosting, and both say in
 * the log what went wrong when they return -1.
 */
int fs_save_to_disk(vfs_filesystem_t *fs);
int fs_load_from_disk(vfs_filesystem_t *fs);

#endif /* AEOS_FS_PERSIST_H */

/* ============================================================================
 * End of fs_persist.h
 * ============================================================================ */
