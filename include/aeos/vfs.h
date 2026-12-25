/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/vfs.h
 * Description: Virtual File System interface
 * ============================================================================ */

#ifndef AEOS_VFS_H
#define AEOS_VFS_H

#include <aeos/types.h>

/* Maximum number of open files per process */
#define MAX_OPEN_FILES     16

/* Longest path and longest name in it, counting the terminator */
#define MAX_PATH_LEN       256
#define MAX_FILENAME_LEN   64

typedef enum {
    VFS_FILE_REGULAR = 0,
    VFS_FILE_DIRECTORY
} vfs_file_type_t;

/* Flags for vfs_open */
#define O_RDONLY    0x0001
#define O_WRONLY    0x0002
#define O_RDWR      0x0003
#define O_CREAT     0x0100  /* Create it if it isn't there */
#define O_TRUNC     0x0200  /* Empty it first */

struct vfs_filesystem;

/* A file or a directory */
typedef struct vfs_inode {
    uint64_t ino;
    vfs_file_type_t type;
    uint32_t mode;              /* Stored and saved, but nothing checks it */
    uint64_t size;              /* In bytes */
    uint32_t refcount;          /* 1 for the directory entry and 1 for every
                                 * open file. The inode is freed at 0. */
    void *fs_data;              /* Belongs to the filesystem */
    struct vfs_filesystem *fs;
} vfs_inode_t;

typedef struct vfs_dirent {
    uint64_t ino;
    vfs_file_type_t type;
    uint64_t size;
    char name[MAX_FILENAME_LEN];
} vfs_dirent_t;

/* What a filesystem implements. The VFS has already checked that dir is a
 * directory and that the name fits. */
typedef struct vfs_fs_ops {
    int (*inode_lookup)(vfs_inode_t *dir, const char *name, vfs_inode_t **result);
    int (*inode_create)(vfs_inode_t *dir, const char *name, vfs_file_type_t type, uint32_t mode);
    int (*inode_remove)(vfs_inode_t *dir, const char *name, vfs_file_type_t type);
    int (*inode_rename)(vfs_inode_t *dir, const char *name,
                        vfs_inode_t *new_dir, const char *new_name);
    void (*inode_destroy)(vfs_inode_t *inode);

    ssize_t (*file_read)(vfs_inode_t *file, void *buf, size_t count, uint64_t offset);
    ssize_t (*file_write)(vfs_inode_t *file, const void *buf, size_t count, uint64_t offset);
    int (*dir_read)(vfs_inode_t *dir, uint64_t index, vfs_dirent_t *dirent);
} vfs_fs_ops_t;

typedef struct vfs_filesystem {
    const char *name;
    const vfs_fs_ops_t *ops;
    vfs_inode_t *root;
} vfs_filesystem_t;

/* An open file */
typedef struct vfs_file {
    vfs_inode_t *inode;
    uint32_t flags;             /* What vfs_open was given */
    uint64_t offset;            /* Next byte, or next entry in a directory */
} vfs_file_t;

/* Every process has one. A file descriptor is an index into it. */
typedef struct vfs_fd_table {
    vfs_file_t *files[MAX_OPEN_FILES];
} vfs_fd_table_t;

/*
 * Paths are absolute. "." and ".." mean nothing here: the shell takes them out
 * before it calls any of this.
 *
 * shortcut: no locks, because only the main thread opens files. A second one
 * needs a lock around every call.
 */

/**
 * Make fs the root filesystem. There is only the one.
 */
void vfs_mount_root(vfs_filesystem_t *fs);
vfs_filesystem_t *vfs_get_root_fs(void);

/**
 * Find a file or directory. Returns 0, or -1 when it isn't there.
 */
int vfs_path_lookup(const char *path, vfs_inode_t **result);

/**
 * Open a file, or a directory for reading. Returns a file descriptor or -1.
 */
int vfs_open(const char *path, uint32_t flags, uint32_t mode);
int vfs_close(int fd);

/**
 * Both return how many bytes they moved, or -1. A write that doesn't fit
 * changes nothing.
 */
ssize_t vfs_read(int fd, void *buf, size_t count);
ssize_t vfs_write(int fd, const void *buf, size_t count);

/**
 * Read the next entry of an open directory. Returns -1 after the last one.
 */
int vfs_readdir(int fd, vfs_dirent_t *dirent);

int vfs_mkdir(const char *path, uint32_t mode);

/**
 * Remove a file, or a directory that is empty. A file that is still open stays
 * readable until it's closed.
 */
int vfs_unlink(const char *path);
int vfs_rmdir(const char *path);

/**
 * Move from to to. A file that already has that name is replaced. A directory
 * isn't, and a directory can't go inside itself.
 */
int vfs_rename(const char *from, const char *to);

vfs_fd_table_t *vfs_fd_table_create(void);
void vfs_fd_table_destroy(vfs_fd_table_t *table);

#endif /* AEOS_VFS_H */

/* ============================================================================
 * End of vfs.h
 * ============================================================================ */
