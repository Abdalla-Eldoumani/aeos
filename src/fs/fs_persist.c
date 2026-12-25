/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/fs/fs_persist.c
 * Description: Filesystem persistence implementation
 * ============================================================================ */

#include <aeos/fs_persist.h>
#include <aeos/vfs.h>
#include <aeos/ramfs.h>
#include <aeos/kprintf.h>
#include <aeos/string.h>
#include <aeos/semihosting.h>

/* No path reaches further down than this, and it keeps a made-up image from
 * using up the stack. */
#define MAX_DEPTH (MAX_PATH_LEN / 2)

static char storage[FS_IMAGE_MAX_SIZE];

typedef struct {
    char *data;
    size_t size;
    size_t at;
} image_t;

/* ============================================================================
 * Saving
 * ============================================================================ */

static bool save_inode(image_t *image, const vfs_inode_t *inode, const char *name,
                       uint64_t parent_ino)
{
    const ramfs_inode_t *contents = inode->fs_data;
    size_t bytes = inode->size;
    fs_inode_entry_t entry = {
        .ino = inode->ino,
        .type = inode->type,
        .mode = inode->mode,
        .size = bytes,
        .parent_ino = parent_ino,
        .data_offset = bytes > 0 ? (uint32_t)(image->at + sizeof(entry)) : 0,
        .num_children = (uint32_t)contents->num_entries,
    };

    if (image->size - image->at < sizeof(entry) + bytes) {
        return false;
    }
    strcpy(entry.name, name);
    memcpy(image->data + image->at, &entry, sizeof(entry));
    image->at += sizeof(entry);
    memcpy(image->data + image->at, contents->data, bytes);
    image->at += bytes;

    for (ramfs_dirent_t *child = contents->entries; child != NULL; child = child->next) {
        if (!save_inode(image, child->inode, child->name, inode->ino)) {
            return false;
        }
    }
    return true;
}

ssize_t fs_save(vfs_filesystem_t *fs, void *buffer, size_t buffer_size)
{
    fs_image_header_t header = { .magic = FS_MAGIC, .version = FS_VERSION };
    image_t image = { buffer, buffer_size, sizeof(header) };

    if (buffer_size < sizeof(header) || !save_inode(&image, fs->root, "/", 0)) {
        return -1;
    }
    header.data_size = (uint32_t)(image.at - sizeof(header));
    memcpy(buffer, &header, sizeof(header));
    return (ssize_t)image.at;
}

int fs_save_to_disk(vfs_filesystem_t *fs)
{
    if (!semihost_available()) {
        klog_warn("QEMU runs without semihosting, so files can't be saved");
        return -1;
    }

    ssize_t length = fs_save(fs, storage, sizeof(storage));
    if (length < 0) {
        klog_error("The files don't fit in a %u KB image", (uint32_t)(sizeof(storage) / 1024));
        return -1;
    }

    int fd = semihost_open(FS_IMAGE_FILENAME, SEMIHOST_OPEN_WB);
    if (fd < 0) {
        klog_error("Can't write %s on the host", FS_IMAGE_FILENAME);
        return -1;
    }
    size_t left = semihost_write(fd, storage, (size_t)length);
    semihost_close(fd);
    if (left != 0) {
        klog_error("%s on the host is short by %u bytes", FS_IMAGE_FILENAME, (uint32_t)left);
        return -1;
    }
    return 0;
}

/* ============================================================================
 * Loading
 *
 * The image comes from outside the kernel, so every number and name in it is
 * checked before it's used.
 * ============================================================================ */

static bool read_entry(image_t *image, fs_inode_entry_t *entry)
{
    if (image->size - image->at < sizeof(*entry)) {
        return false;
    }
    memcpy(entry, image->data + image->at, sizeof(*entry));
    image->at += sizeof(*entry);
    return entry->type == VFS_FILE_REGULAR || entry->type == VFS_FILE_DIRECTORY;
}

static bool valid_name(const char name[MAX_FILENAME_LEN])
{
    size_t length = 0;

    while (length < MAX_FILENAME_LEN && name[length] != '\0' && name[length] != '/') {
        length++;
    }
    return length > 0 && length < MAX_FILENAME_LEN && name[length] == '\0';
}

static bool load_children(image_t *image, vfs_inode_t *dir, uint32_t count, uint32_t depth)
{
    const vfs_fs_ops_t *ops = dir->fs->ops;
    fs_inode_entry_t entry;
    vfs_inode_t *inode;

    if (depth > MAX_DEPTH) {
        return false;
    }
    for (; count > 0; count--) {
        if (!read_entry(image, &entry) || !valid_name(entry.name) ||
            ops->inode_create(dir, entry.name, entry.type, entry.mode) < 0 ||
            ops->inode_lookup(dir, entry.name, &inode) < 0) {
            return false;
        }
        if (entry.type == VFS_FILE_DIRECTORY) {
            if (!load_children(image, inode, entry.num_children, depth + 1)) {
                return false;
            }
        } else if (entry.size > 0) {
            if (entry.data_offset != image->at || entry.size > image->size - image->at ||
                ops->file_write(inode, image->data + image->at, entry.size, 0) < 0) {
                return false;
            }
            image->at += entry.size;
        }
    }
    return true;
}

int fs_load(vfs_filesystem_t *fs, const void *buffer, size_t buffer_size)
{
    image_t image = { (char *)buffer, buffer_size, sizeof(fs_image_header_t) };
    fs_image_header_t header;
    fs_inode_entry_t root;

    if (buffer_size < sizeof(header)) {
        return -1;
    }
    memcpy(&header, buffer, sizeof(header));
    if (header.magic != FS_MAGIC || header.version != FS_VERSION ||
        !read_entry(&image, &root) || root.type != VFS_FILE_DIRECTORY) {
        return -1;
    }
    return load_children(&image, fs->root, root.num_children, 1) ? 0 : -1;
}

int fs_load_from_disk(vfs_filesystem_t *fs)
{
    int fd = semihost_open(FS_IMAGE_FILENAME, SEMIHOST_OPEN_RB);
    if (fd < 0) {
        klog_info("No %s on the host, so the filesystem starts empty", FS_IMAGE_FILENAME);
        return -1;
    }

    ssize_t length = semihost_flen(fd);
    bool read = length > 0 && (size_t)length <= sizeof(storage) &&
                semihost_read(fd, storage, (size_t)length) == 0;
    semihost_close(fd);
    if (!read) {
        klog_error("Can't read %s from the host", FS_IMAGE_FILENAME);
        return -1;
    }
    if (fs_load(fs, storage, (size_t)length) < 0) {
        klog_error("%s is damaged. Only the files before the damage are here", FS_IMAGE_FILENAME);
        return -1;
    }
    klog_info("Loaded %s (%d bytes)", FS_IMAGE_FILENAME, (int)length);
    return 0;
}

/* ============================================================================
 * End of fs_persist.c
 * ============================================================================ */
