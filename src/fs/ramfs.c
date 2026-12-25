/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/fs/ramfs.c
 * Description: RAM-based filesystem implementation
 * ============================================================================ */

#include <aeos/ramfs.h>
#include <aeos/vfs.h>
#include <aeos/heap.h>
#include <aeos/string.h>

static vfs_inode_t *new_inode(vfs_filesystem_t *fs, vfs_file_type_t type, uint32_t mode)
{
    static uint64_t next_ino = 1;
    vfs_inode_t *inode = kcalloc(1, sizeof(*inode));
    ramfs_inode_t *data = kcalloc(1, sizeof(*data));

    if (inode == NULL || data == NULL) {
        kfree(inode);
        kfree(data);
        return NULL;
    }
    inode->ino = next_ino++;
    inode->type = type;
    inode->mode = mode;
    inode->refcount = 1;
    inode->fs_data = data;
    inode->fs = fs;
    return inode;
}

static void ramfs_inode_destroy(vfs_inode_t *inode)
{
    ramfs_inode_t *data = inode->fs_data;

    kfree(data->data);
    kfree(data);
    kfree(inode);
}

/* The link that points at name, or the one at the end of the list. */
static ramfs_dirent_t **find(vfs_inode_t *dir, const char *name)
{
    ramfs_dirent_t **link = &((ramfs_inode_t *)dir->fs_data)->entries;

    while (*link != NULL && strcmp((*link)->name, name) != 0) {
        link = &(*link)->next;
    }
    return link;
}

static int ramfs_inode_lookup(vfs_inode_t *dir, const char *name, vfs_inode_t **result)
{
    ramfs_dirent_t *entry = *find(dir, name);

    if (entry == NULL) {
        return -1;
    }
    *result = entry->inode;
    return 0;
}

static int ramfs_inode_create(vfs_inode_t *dir, const char *name, vfs_file_type_t type, uint32_t mode)
{
    ramfs_inode_t *data = dir->fs_data;
    ramfs_dirent_t **link = find(dir, name);

    if (*link != NULL || data->num_entries >= RAMFS_MAX_FILES) {
        return -1;
    }

    ramfs_dirent_t *entry = kmalloc(sizeof(*entry));
    vfs_inode_t *inode = new_inode(dir->fs, type, mode);
    if (entry == NULL || inode == NULL) {
        kfree(entry);
        if (inode != NULL) {
            ramfs_inode_destroy(inode);
        }
        return -1;
    }
    strcpy(entry->name, name);
    entry->inode = inode;
    entry->next = NULL;
    *link = entry;
    data->num_entries++;
    return 0;
}

/* Take name out of dir. A directory has to be empty. */
static int ramfs_inode_remove(vfs_inode_t *dir, const char *name, vfs_file_type_t type)
{
    ramfs_dirent_t **link = find(dir, name);
    ramfs_dirent_t *entry = *link;

    if (entry == NULL || entry->inode->type != type ||
        ((ramfs_inode_t *)entry->inode->fs_data)->num_entries > 0) {
        return -1;
    }
    *link = entry->next;
    ((ramfs_inode_t *)dir->fs_data)->num_entries--;
    if (--entry->inode->refcount == 0) {
        ramfs_inode_destroy(entry->inode);
    }
    kfree(entry);
    return 0;
}

/* Is dir the same as top, or somewhere inside it? */
static bool is_inside(vfs_inode_t *dir, vfs_inode_t *top)
{
    if (dir == top) {
        return true;
    }
    for (ramfs_dirent_t *e = ((ramfs_inode_t *)top->fs_data)->entries; e != NULL; e = e->next) {
        if (is_inside(dir, e->inode)) {
            return true;
        }
    }
    return false;
}

static int ramfs_inode_rename(vfs_inode_t *dir, const char *name,
                              vfs_inode_t *new_dir, const char *new_name)
{
    ramfs_inode_t *from = dir->fs_data;
    ramfs_inode_t *to = new_dir->fs_data;
    ramfs_dirent_t **link = find(dir, name);
    ramfs_dirent_t *entry = *link;
    ramfs_dirent_t *existing = *find(new_dir, new_name);

    if (entry == NULL || is_inside(new_dir, entry->inode)) {
        return -1;
    }
    if (existing == entry) {
        return 0;
    }
    if (existing != NULL) {
        if (entry->inode->type != VFS_FILE_REGULAR || existing->inode->type != VFS_FILE_REGULAR) {
            return -1;
        }
        /* Swap the two files, then remove the old one under the old name. */
        vfs_inode_t *old = existing->inode;
        existing->inode = entry->inode;
        entry->inode = old;
        return ramfs_inode_remove(dir, name, VFS_FILE_REGULAR);
    }
    if (dir != new_dir && to->num_entries >= RAMFS_MAX_FILES) {
        return -1;
    }

    *link = entry->next;
    from->num_entries--;
    strcpy(entry->name, new_name);
    entry->next = NULL;
    *find(new_dir, new_name) = entry;
    to->num_entries++;
    return 0;
}

static ssize_t ramfs_file_read(vfs_inode_t *file, void *buf, size_t count, uint64_t offset)
{
    if (offset >= file->size) {
        return 0;
    }
    if (count > file->size - offset) {
        count = file->size - offset;
    }
    memcpy(buf, ((ramfs_inode_t *)file->fs_data)->data + offset, count);
    return (ssize_t)count;
}

static ssize_t ramfs_file_write(vfs_inode_t *file, const void *buf, size_t count, uint64_t offset)
{
    ramfs_inode_t *data = file->fs_data;

    /* offset is never more than data_size, so this can't wrap around. */
    if (count > RAMFS_MAX_FILE_SIZE - offset) {
        return -1;
    }
    if (offset + count > data->data_size) {
        char *bigger = krealloc(data->data, offset + count);
        if (bigger == NULL) {
            return -1;
        }
        data->data = bigger;
        data->data_size = offset + count;
    }
    memcpy(data->data + offset, buf, count);
    if (offset + count > file->size) {
        file->size = offset + count;
    }
    return (ssize_t)count;
}

static int ramfs_dir_read(vfs_inode_t *dir, uint64_t index, vfs_dirent_t *dirent)
{
    ramfs_dirent_t *entry = ((ramfs_inode_t *)dir->fs_data)->entries;

    while (entry != NULL && index-- > 0) {
        entry = entry->next;
    }
    if (entry == NULL) {
        return -1;
    }
    dirent->ino = entry->inode->ino;
    dirent->type = entry->inode->type;
    dirent->size = entry->inode->size;
    strcpy(dirent->name, entry->name);
    return 0;
}

static const vfs_fs_ops_t ramfs_ops = {
    .inode_lookup = ramfs_inode_lookup,
    .inode_create = ramfs_inode_create,
    .inode_remove = ramfs_inode_remove,
    .inode_rename = ramfs_inode_rename,
    .inode_destroy = ramfs_inode_destroy,
    .file_read = ramfs_file_read,
    .file_write = ramfs_file_write,
    .dir_read = ramfs_dir_read,
};

vfs_filesystem_t *ramfs_create(void)
{
    vfs_filesystem_t *fs = kmalloc(sizeof(*fs));
    if (fs == NULL) {
        return NULL;
    }
    fs->name = "ramfs";
    fs->ops = &ramfs_ops;
    fs->root = new_inode(fs, VFS_FILE_DIRECTORY, 0755);
    if (fs->root == NULL) {
        kfree(fs);
        return NULL;
    }
    return fs;
}

/* ============================================================================
 * End of ramfs.c
 * ============================================================================ */
