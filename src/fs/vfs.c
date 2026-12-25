/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/fs/vfs.c
 * Description: Virtual File System implementation
 * ============================================================================ */

#include <aeos/vfs.h>
#include <aeos/process.h>
#include <aeos/heap.h>
#include <aeos/kprintf.h>
#include <aeos/string.h>

static vfs_filesystem_t *root_fs;

void vfs_mount_root(vfs_filesystem_t *fs)
{
    root_fs = fs;
}

vfs_filesystem_t *vfs_get_root_fs(void)
{
    return root_fs;
}

/* ============================================================================
 * Paths
 * ============================================================================ */

/* Copy the next name of *path and step past it. Returns 1, or 0 when there are
 * no more, or -1 when it is too long. */
static int next_name(const char **path, char name[MAX_FILENAME_LEN])
{
    const char *p = *path;
    size_t length = 0;

    while (*p == '/') {
        p++;
    }
    while (p[length] != '\0' && p[length] != '/') {
        if (length == MAX_FILENAME_LEN - 1) {
            return -1;
        }
        name[length] = p[length];
        length++;
    }
    name[length] = '\0';
    *path = p + length;
    return length > 0;
}

static int lookup(vfs_inode_t *dir, const char *name, vfs_inode_t **result)
{
    if (dir->type != VFS_FILE_DIRECTORY) {
        return -1;
    }
    return dir->fs->ops->inode_lookup(dir, name, result);
}

/* Find the directory that holds the last name of path, and copy that name. It
 * is empty for the root, which no directory holds. */
static int find_parent(const char *path, vfs_inode_t **parent, char name[MAX_FILENAME_LEN])
{
    char next[MAX_FILENAME_LEN];
    vfs_inode_t *dir;
    int more;

    if (root_fs == NULL || path == NULL || next_name(&path, name) < 0) {
        return -1;
    }
    dir = root_fs->root;
    while ((more = next_name(&path, next)) > 0) {
        if (lookup(dir, name, &dir) < 0) {
            return -1;
        }
        strcpy(name, next);
    }
    if (more < 0 || dir->type != VFS_FILE_DIRECTORY) {
        return -1;
    }
    *parent = dir;
    return 0;
}

int vfs_path_lookup(const char *path, vfs_inode_t **result)
{
    char name[MAX_FILENAME_LEN];
    vfs_inode_t *dir;

    if (find_parent(path, &dir, name) < 0) {
        return -1;
    }
    if (name[0] == '\0') {
        *result = dir;
        return 0;
    }
    return lookup(dir, name, result);
}

/* ============================================================================
 * Creating, removing and renaming
 * ============================================================================ */

static int create(const char *path, vfs_file_type_t type, uint32_t mode)
{
    char name[MAX_FILENAME_LEN];
    vfs_inode_t *dir;

    if (find_parent(path, &dir, name) < 0 || name[0] == '\0') {
        return -1;
    }
    return dir->fs->ops->inode_create(dir, name, type, mode);
}

static int remove(const char *path, vfs_file_type_t type)
{
    char name[MAX_FILENAME_LEN];
    vfs_inode_t *dir;

    if (find_parent(path, &dir, name) < 0 || name[0] == '\0') {
        return -1;
    }
    return dir->fs->ops->inode_remove(dir, name, type);
}

int vfs_mkdir(const char *path, uint32_t mode)
{
    return create(path, VFS_FILE_DIRECTORY, mode);
}

int vfs_unlink(const char *path)
{
    return remove(path, VFS_FILE_REGULAR);
}

int vfs_rmdir(const char *path)
{
    return remove(path, VFS_FILE_DIRECTORY);
}

int vfs_rename(const char *from, const char *to)
{
    char name[MAX_FILENAME_LEN], new_name[MAX_FILENAME_LEN];
    vfs_inode_t *dir, *new_dir;

    if (find_parent(from, &dir, name) < 0 || name[0] == '\0' ||
        find_parent(to, &new_dir, new_name) < 0 || new_name[0] == '\0') {
        return -1;
    }
    return dir->fs->ops->inode_rename(dir, name, new_dir, new_name);
}

/* ============================================================================
 * Open files
 * ============================================================================ */

static void file_free(vfs_file_t *file)
{
    vfs_inode_t *inode = file->inode;

    kfree(file);
    if (--inode->refcount == 0) {
        inode->fs->ops->inode_destroy(inode);
    }
}

vfs_fd_table_t *vfs_fd_table_create(void)
{
    return kcalloc(1, sizeof(vfs_fd_table_t));
}

void vfs_fd_table_destroy(vfs_fd_table_t *table)
{
    for (int fd = 0; table != NULL && fd < MAX_OPEN_FILES; fd++) {
        if (table->files[fd] != NULL) {
            file_free(table->files[fd]);
        }
    }
    kfree(table);
}

/* The file behind fd, if it was opened for this kind of access. */
static vfs_file_t *open_file(int fd, uint32_t access)
{
    if (fd < 0 || fd >= MAX_OPEN_FILES) {
        return NULL;
    }
    vfs_file_t *file = process_current()->fd_table->files[fd];
    return file != NULL && (file->flags & access) == access ? file : NULL;
}

int vfs_open(const char *path, uint32_t flags, uint32_t mode)
{
    vfs_fd_table_t *table = process_current()->fd_table;
    vfs_inode_t *inode;
    int fd = 0;

    if (vfs_path_lookup(path, &inode) < 0 &&
        (!(flags & O_CREAT) || create(path, VFS_FILE_REGULAR, mode) < 0 ||
         vfs_path_lookup(path, &inode) < 0)) {
        return -1;
    }
    if (inode->type == VFS_FILE_DIRECTORY && (flags & (O_WRONLY | O_TRUNC))) {
        return -1;
    }

    while (fd < MAX_OPEN_FILES && table->files[fd] != NULL) {
        fd++;
    }
    vfs_file_t *file = fd < MAX_OPEN_FILES ? kmalloc(sizeof(*file)) : NULL;
    if (file == NULL) {
        klog_error("Can't open %s: too many open files, or no memory", path);
        return -1;
    }

    if (flags & O_TRUNC) {
        inode->size = 0;
    }
    inode->refcount++;
    file->inode = inode;
    file->flags = flags;
    file->offset = 0;
    table->files[fd] = file;
    return fd;
}

int vfs_close(int fd)
{
    vfs_file_t *file = open_file(fd, 0);
    if (file == NULL) {
        return -1;
    }
    process_current()->fd_table->files[fd] = NULL;
    file_free(file);
    return 0;
}

ssize_t vfs_read(int fd, void *buf, size_t count)
{
    vfs_file_t *file = open_file(fd, O_RDONLY);
    if (file == NULL || file->inode->type != VFS_FILE_REGULAR) {
        return -1;
    }
    ssize_t done = file->inode->fs->ops->file_read(file->inode, buf, count, file->offset);
    if (done > 0) {
        file->offset += (uint64_t)done;
    }
    return done;
}

ssize_t vfs_write(int fd, const void *buf, size_t count)
{
    vfs_file_t *file = open_file(fd, O_WRONLY);
    if (file == NULL) {
        return -1;
    }
    ssize_t done = file->inode->fs->ops->file_write(file->inode, buf, count, file->offset);
    if (done > 0) {
        file->offset += (uint64_t)done;
    }
    return done;
}

int vfs_readdir(int fd, vfs_dirent_t *dirent)
{
    vfs_file_t *file = open_file(fd, O_RDONLY);
    if (file == NULL || file->inode->type != VFS_FILE_DIRECTORY ||
        file->inode->fs->ops->dir_read(file->inode, file->offset, dirent) < 0) {
        return -1;
    }
    file->offset++;
    return 0;
}

/* ============================================================================
 * End of vfs.c
 * ============================================================================ */
