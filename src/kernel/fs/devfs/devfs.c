
#include <string.h>

#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <attributes.h>
#include <kernel/drivers.h>
#include <kernel/fs/nop.h>
#include <kernel/fs/vfs.h>
 
#include "devfs.h"

struct vfile_ops devfs_vfile_ops = {
	devfs_open,
	devfs_close,
	devfs_read,
	devfs_write,
	devfs_ioctl,
	nop_poll,
	devfs_seek,
	nop_readdir,
};

struct vnode_ops devfs_vnode_ops = {
	&devfs_vfile_ops,
	NULL,
	devfs_mknod,
	devfs_lookup,
	nop_link,
	nop_unlink,
	nop_rename,
	nop_truncate,
	nop_update,
	devfs_release,
};

#define MAX_VNODES	6

struct vnode *devfs_root;
static struct vnode vnode_table[MAX_VNODES];
static struct devfs_dirent devices[DEVFS_DIRENT_MAX];


static inline struct devfs_dirent *_new_dirent();
static struct vnode *_new_vnode(device_t dev, mode_t mode, struct vnode_ops *ops);

int init_devfs(void)
{
	devfs_root = _new_vnode(0, 0755, &devfs_vnode_ops);

	for (short i = 0; i < DEVFS_DIRENT_MAX; i++) {
		devices[i].vnode = NULL;
	}
	return 0;
}

int devfs_create(__unused struct vnode *vnode, __unused const char *filename, __unused mode_t mode, __unused uid_t uid, __unused struct vnode **result)
{

	return 0;
}

int devfs_mknod(struct vnode *vnode, const char *filename, mode_t mode, device_t dev, __unused uid_t uid, struct vnode **result)
{
	struct vnode *newnode;
	struct devfs_dirent *dir;

	// Only support a single level of vnodes below the root vnode
	if (vnode != devfs_root) {
		return -ENOTDIR;
	}

	// TODO check for name conflict

	dir = _new_dirent();
	if (!dir) {
		return -ENOSPC;
	}

	newnode = _new_vnode(dev, mode, &devfs_vnode_ops);
	if (!newnode) {
		return -EMFILE;
	}

	dir->vnode = newnode;
	strncpy(dir->name, filename, DEVFS_MAX_FILENAME);
	dir->name[DEVFS_MAX_FILENAME - 1] = '\0';

	if (result) {
		*result = newnode;
	}
	return 0;
}

int devfs_lookup(struct vnode *vnode, const char *filename, struct vnode **result)
{
	// If a valid pointer isn't provided, return invalid argument
	if (!result) {
		return -EINVAL;
	}

	// Only support a single level of vnodes below the root vnode
	if (vnode != devfs_root) {
		return -ENOTDIR;
	}

	for (short i = 0; i < DEVFS_DIRENT_MAX; i++) {
		if (devices[i].vnode && !strcmp(filename, devices[i].name)) {
			if (*result) {
				vfs_unref_vnode(*result);
			}
			*result = devices[i].vnode;
			return 0;
		}
	}
	return -ENOENT;
}

int devfs_release(__unused struct vnode *vnode)
{

	return 0;
}

int devfs_open(__unused struct vfile *file, __unused int flags)
{
	return 0;
}

int devfs_close(struct vfile *file)
{
	return dev_close(DEVFS_DATA(file->vnode).device);
}

ssize_t devfs_read(struct vfile *file, struct iovec_iter *iter)
{
	return dev_read(DEVFS_DATA(file->vnode).device, 0, iter);
}

ssize_t devfs_write(struct vfile *file, struct iovec_iter *iter)
{
	return dev_write(DEVFS_DATA(file->vnode).device, 0, iter);
}

int devfs_ioctl(struct vfile *file, unsigned int request, struct iovec_iter *iter, uid_t uid)
{
	return dev_ioctl(DEVFS_DATA(file->vnode).device, request, iter, uid);
}

off_t devfs_seek(__unused struct vfile *file, __unused off_t position, __unused int whence)
{
	return -1;
}


static inline struct devfs_dirent *_new_dirent()
{
	for (short i = 0; i < DEVFS_DIRENT_MAX; i++) {
		if (!devices[i].vnode) {
			return &devices[i];
		}
	}
	return NULL;
}

static struct vnode *_new_vnode(device_t dev, mode_t mode, struct vnode_ops *ops)
{
	for (short i = 0; i < MAX_VNODES; i++) {
		if (vnode_table[i].refcount <= 0) {
			vfs_init_vnode(&vnode_table[i], ops, NULL, mode, 1, 0, 0, 0, dev, 0, 0, 0, 0);
			DEVFS_DATA(&vnode_table[i]).device = dev;
			return &vnode_table[i];
		}
	}
	return NULL;
}


