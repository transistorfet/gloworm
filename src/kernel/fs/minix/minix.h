
#ifndef _SRC_KERNEL_FS_MINIX_MINIX_H
#define _SRC_KERNEL_FS_MINIX_MINIX_H

#include <limits.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <kernel/fs/vfs.h>
#include <kernel/utils/queue.h>

#include "minix-v1.h"

#if NAME_MAX < MINIX_V1_MAX_FILENAME
#error "minixfs requires a maximum filename of at least 14 characters"
#endif

#define MINIX_SUPERBLOCK_SIZE	512

#define MINIX_SUPER(super)	((struct minix_super *) (super))
#define MINIX_BLOCK(block)	((struct minix_block *) (block))
#define MINIX_VNODE(vnode)	((struct minix_vnode *) (vnode))
#define MINIX_DATA(vnode)	(((struct minix_vnode *) (vnode))->data)

#define MBF_DIRTY		0x0001

typedef unsigned int minix_zone_t;
typedef unsigned int minix_inode_t;

typedef enum {
	MINIX_FOUND = 0,
	MINIX_NOT_FOUND = 1
} minix_found_t;

struct minix_super {
	char max_filename;

	union {
		struct minix_v1_superblock super_v1;
	};
};

struct minix_vnode_data {
	struct queue_node node;
	minix_v1_zone_t zones[MINIX_V1_INODE_ZONENUMS];
};

struct minix_vnode {
	struct vnode vn;
	struct minix_vnode_data data;
};


int minix_init(void);
int minix_mount(struct mount *mp, struct vnode *parent);
int minix_unmount(struct mount *mp);
int minix_sync(struct mount *mp);
int minix_load_superblock(device_t dev);

int minix_create(struct vnode *vnode, const char *filename, mode_t mode, uid_t uid, struct vnode **result);
int minix_mknod(struct vnode *vnode, const char *name, mode_t mode, device_t dev, uid_t uid, struct vnode **result);
int minix_lookup(struct vnode *vnode, const char *name, struct vnode **result);
int minix_link(struct vnode *oldvnode, struct vnode *newparent, const char *filename);
int minix_unlink(struct vnode *parent, struct vnode *vnode, const char *filename);
int minix_rename(struct vnode *vnode, struct vnode *oldparent, const char *oldname, struct vnode *newparent, const char *newname);
int minix_truncate(struct vnode *vnode);
int minix_update(struct vnode *vnode);
int minix_release(struct vnode *vnode);

int minix_open(struct vfile *file, int flags);
int minix_close(struct vfile *file);
ssize_t minix_read(struct vfile *file, struct iovec_iter *iter);
ssize_t minix_write(struct vfile *file, struct iovec_iter *iter);
int minix_ioctl(struct vfile *file, unsigned int request, struct iovec_iter *iter, uid_t uid);
off_t minix_seek(struct vfile *file, off_t position, int whence);
int minix_readdir(struct vfile *file, struct dirent *dir);


#endif
