
#include <stdio.h>
#include <string.h>

#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <attributes.h>

#include <kconfig.h>
#include <kernel/drivers.h>
#include <kernel/fs/vfs.h>
#include <kernel/fs/nop.h>
#include <kernel/fs/bufcache.h>
#include <kernel/utils/iovec.h>

#include "minix.h"
#include "bitmaps.h"
#include "inodes.h"
#include "vnodes.h"
#include "zones.h"
#include "super.h"
#include "dir.h"

#if defined(CONFIG_MINIX_FS_MKFS)
#include "mkfs.h"
#else
static int minix_mkfs(device_t dev, const struct mkfs_options *opts)
{
	return -ENOENT;
}
#endif


struct vfile_ops minix_vfile_ops = {
	minix_open,
	minix_close,
	minix_read,
	minix_write,
	minix_ioctl,
	nop_poll,
	minix_seek,
	minix_readdir,
};

struct vnode_ops minix_vnode_ops = {
	&minix_vfile_ops,
	minix_create,
	minix_mknod,
	minix_lookup,
	minix_link,
	minix_unlink,
	minix_rename,
	minix_truncate,
	minix_update,
	minix_release,
};

struct mount_ops minix_mount_ops = {
	"minixfs",
	minix_init,
	minix_mkfs,
	minix_mount,
	minix_unmount,
	minix_sync,
};


int minix_init(void)
{
	init_minix_vnodes();
	return 0;
}


int minix_mount(struct mount *mp, __unused struct vnode *parent)
{
	int error;
	struct vnode *root;

	error = load_superblock(mp);
	if (error < 0) {
		return error;
	}

	error = get_vnode(mp, 1, &root);
	if (error < 0) {
		free_superblock((struct minix_super *) mp->super);
		return error;
	}

	mp->root_node = root;

	return 0;
}

int minix_unmount(struct mount *mp)
{
	free_superblock((struct minix_super *) mp->super);
	vfs_unref_vnode(mp->root_node);
	mp->root_node = NULL;
	return 0;
}

int minix_sync(struct mount *mp)
{
	sync_vnodes();
	sync_bufcache(&mp->bufcache);
	return 0;
}

int minix_create(struct vnode *vnode, const char *filename, mode_t mode, uid_t uid, struct vnode **result)
{
	int error;
	struct buf *buf;
	struct vnode *newnode;
	struct minix_v1_dirent *dir;

	if (strlen(filename) > MINIX_V1_MAX_FILENAME) {
		return -ENAMETOOLONG;
	}

	// The dirent wont be 'in use' until we set the vnode reference
	error = dir_alloc_entry(vnode, filename, &buf, &dir);
	if (error < 0) {
		return error;
	}

	// TODO this needs the uid/gid from vfs
	error = alloc_vnode(vnode->mp, mode, uid, 0, 0, &newnode);
	if (error < 0) {
		unref_buf(buf, 0);
		return error;
	}

	if (S_ISDIR(mode)) {
		error = dir_setup(newnode, vnode);
		if (error < 0) {
			vfs_unref_vnode(newnode);
			unref_buf(buf, 0);
			return error;
		}
	}

	dir->inode = htole16((minix_v1_inode_t) newnode->ino);
	unref_buf(buf, BF_DIRTY);

	// TODO need to adjust the size of the directory size

	*result = newnode;
	return 0;
}

int minix_mknod(struct vnode *vnode, const char *filename, mode_t mode, device_t dev, uid_t uid, struct vnode **result)
{
	int error;
	struct buf *buf;
	struct vnode *newnode;
	struct minix_v1_dirent *dir;

	if (strlen(filename) > MINIX_V1_MAX_FILENAME) {
		return -ENAMETOOLONG;
	}

	// The dirent wont be 'in use' until we set the vnode reference
	error = dir_alloc_entry(vnode, filename, &buf, &dir);
	if (error < 0) {
		return error;
	}

	// TODO this needs the uid/gid from vfs
	error = alloc_vnode(vnode->mp, mode, uid, 0, dev, &newnode);
	if (error < 0) {
		unref_buf(buf, 0);
		return error;
	}

	dir->inode = htole16((minix_v1_inode_t) newnode->ino);
	unref_buf(buf, BF_DIRTY);

	*result = newnode;
	return 0;
}

int minix_lookup(struct vnode *vnode, const char *filename, struct vnode **result)
{
	int error;
	struct buf *buf;
	struct minix_v1_dirent *entry;

	if (strlen(filename) > MINIX_V1_MAX_FILENAME) {
		return -ENAMETOOLONG;
	}

	error = dir_find_entry_by_name(vnode, filename, MFS_LOOKUP_ZONE, &buf, &entry);
	if (error < 0) {
		return error;
	}

	if (*result) {
		vfs_unref_vnode(*result);
	}
	error = get_vnode(vnode->mp, le16toh(entry->inode), result);
	unref_buf(buf, 0);
	return error;
}

int minix_link(struct vnode *oldvnode, struct vnode *newparent, const char *filename)
{
	int error;
	struct buf *buf;
	struct minix_v1_dirent *dir;

	if (strlen(filename) > MINIX_V1_MAX_FILENAME) {
		return -ENAMETOOLONG;
	}

	error = dir_alloc_entry(newparent, filename, &buf, &dir);
	if (error < 0) {
		return error;
	}

	oldvnode->nlinks += 1;
	dir->inode = htole16((minix_v1_inode_t) oldvnode->ino);
	unref_buf(buf, BF_DIRTY);
	write_inode(oldvnode, oldvnode->ino);

	return 0;
}

int minix_unlink(struct vnode *parent, struct vnode *vnode, const char *filename)
{
	int error;
	struct buf *buf;
	struct minix_v1_dirent *dir;

	if (S_ISDIR(vnode->mode) && !dir_is_empty(vnode)) {
		return -ENOTEMPTY;
	}

	error = dir_find_entry_by_name(parent, filename, MFS_LOOKUP_ZONE, &buf, &dir);
	if (error < 0) {
		return error;
	}

	dir->inode = htole16(0);
	unref_buf(buf, BF_DIRTY);

	vnode->nlinks -= 1;
	if (vnode->nlinks <= 0) {
		zone_free_all(vnode);
		delete_vnode(vnode);
	} else {
		write_inode(vnode, vnode->ino);
	}
	return 0;
}

int minix_rename(struct vnode *vnode, struct vnode *oldparent, const char *oldname, struct vnode *newparent, const char *newname)
{
	int error;
	struct buf *oldbuf, *newbuf;
	struct minix_v1_dirent *olddir, *newdir;

	error = dir_find_entry_by_name(newparent, newname, MFS_LOOKUP_ZONE, &newbuf, &newdir);
	if (!error) {
		// TODO delete existing file instead of error??
		unref_buf(newbuf, 0);
		return -EEXIST;
	} else {
		error = dir_alloc_entry(newparent, newname, &newbuf, &newdir);
		if (error < 0) {
			return error;
		}
	}

	error = dir_find_entry_by_name(oldparent, oldname, MFS_LOOKUP_ZONE, &oldbuf, &olddir);
	if (error < 0) {
		unref_buf(newbuf, 0);
		return error;
	}

	newdir->inode = htole16((minix_v1_inode_t) vnode->ino);
	olddir->inode = htole16(0);
	unref_buf(newbuf, BF_DIRTY);
	unref_buf(oldbuf, BF_DIRTY);
	vfs_update_time(oldparent, MTIME);
	vfs_update_time(newparent, MTIME);
	return 0;
}

int minix_truncate(struct vnode *vnode)
{
	if (S_ISDIR(vnode->mode)) {
		return -EISDIR;
	}
	zone_free_all(vnode);
	vnode->size = 0;
	vfs_update_time(vnode, MTIME);
	mark_vnode_dirty(vnode);
	return 0;
}

int minix_update(struct vnode *vnode)
{
	write_inode(vnode, vnode->ino);
	return 0;
}

int minix_release(struct vnode *vnode)
{
	// NOTE we only free vnodes who's inode has been deleted.  The vnode cache will free other vnodes when they are pushed out by newer nodes
	if (vnode->ino == 0) {
		free_vnode(vnode);
	} else if (vnode->bits & VBF_DIRTY) {
		write_inode(vnode, vnode->ino);
	}
	return 0;
}


int minix_open(__unused struct vfile *file, __unused int flags)
{
	return 0;
}

int minix_close(__unused struct vfile *file)
{
	return 0;
}

ssize_t minix_read(struct vfile *file, struct iovec_iter *iter)
{
	if (S_ISDIR(file->vnode->mode)) {
		return -EISDIR;
	}

	int error = 0;
	struct buf *buf;
	size_t nbytes;
	size_t wbytes = 0;
	minix_zone_t zpos;
	minix_zone_t zlen;
	minix_zone_t znum;
	minix_zone_t zone;

	nbytes = iovec_iter_remaining(iter);
	if (nbytes > (size_t) (file->vnode->size - file->position)) {
		nbytes = file->vnode->size - file->position;
	}

	znum = file->position >> MINIX_V1_LOG_ZONE_SIZE;
	zpos = file->position & (MINIX_V1_ZONE_SIZE - 1);

	do {
		error = zone_lookup(file->vnode, znum, MFS_LOOKUP_ZONE, &zone);
		if (error != MINIX_FOUND) {
			break;
		}
		error = get_buf(&file->vnode->mp->bufcache, zone, &buf);
		if (error < 0) {
			break;
		}

		zlen = MINIX_V1_ZONE_SIZE - zpos;
		if (zlen > nbytes) {
			zlen = nbytes;
		}

		memcpy_into_iter(iter, &(((char *) buf->block)[zpos]), zlen);
		unref_buf(buf, 0);

		wbytes += zlen;
		nbytes -= zlen;
		znum += 1;
		zpos = 0;
	} while (nbytes > 0);

	file->position += wbytes;
	if (error < 0) {
		return error;
	}
	return wbytes;
}

ssize_t minix_write(struct vfile *file, struct iovec_iter *iter)
{
	if (S_ISDIR(file->vnode->mode)) {
		return -EISDIR;
	}

	int error = 0;
	struct buf *buf;
	size_t nbytes;
	size_t wbytes = 0;
	minix_zone_t zpos;
	minix_zone_t zlen;
	minix_zone_t znum;
	minix_zone_t zone;

	nbytes = iovec_iter_remaining(iter);
	znum = file->position >> MINIX_V1_LOG_ZONE_SIZE;
	zpos = file->position & (MINIX_V1_ZONE_SIZE - 1);

	do {
		error = zone_lookup(file->vnode, znum, MFS_CREATE_ZONE, &zone);
		if (error != MINIX_FOUND) {
			break;
		}
		error = get_buf(&file->vnode->mp->bufcache, zone, &buf);
		if (error < 0) {
			break;
		}

		zlen = MINIX_V1_ZONE_SIZE - zpos;
		if (zlen > nbytes) {
			zlen = nbytes;
		}

		memcpy_out_of_iter(iter, &(((char *) buf->block)[zpos]), zlen);
		unref_buf(buf, BF_DIRTY);

		wbytes += zlen;
		nbytes -= zlen;
		znum += 1;
		zpos = 0;
	} while (nbytes > 0);

	file->position += wbytes;
	if (file->position > file->vnode->size) {
		file->vnode->size = file->position;
		mark_vnode_dirty(file->vnode);
	}

	if (wbytes) {
		vfs_update_time(file->vnode, MTIME);
	}

	if (error < 0) {
		return error;
	}
	return wbytes;
}

int minix_ioctl(__unused struct vfile *file, __unused unsigned int request, __unused struct iovec_iter *iter, __unused uid_t uid)
{
	return -EINVAL;
}

off_t minix_seek(struct vfile *file, off_t position, int whence)
{
	switch (whence) {
		case SEEK_SET:
			break;
		case SEEK_CUR:
			position = file->position + position;
			break;
		case SEEK_END:
			position = file->vnode->size + position;
			break;
		default:
			return -EINVAL;
	}

	// TODO this is a hack for now so I don't have to deal with gaps in files
	if (position > file->vnode->size) {
		position = file->vnode->size;
	}

	file->position = position;
	return file->position;
}

int minix_readdir(struct vfile *file, struct dirent *dir)
{
	int max;
	int error;
	struct buf *buf;
	minix_zone_t zpos;
	minix_zone_t znum;
	minix_zone_t zone;
	struct minix_v1_dirent *entries;

	if (!S_ISDIR(file->vnode->mode)) {
		return -ENOTDIR;
	}

	znum = file->position >> MINIX_V1_LOG_DIRENTS_PER_ZONE;
	zpos = file->position & (MINIX_V1_DIRENTS_PER_ZONE - 1);

	while (1) {
		error = zone_lookup(file->vnode, znum, MFS_LOOKUP_ZONE, &zone);
		if (error == MINIX_NOT_FOUND) {
			return 0;
		} else if (error < 0) {
			return error;
		}
		error = get_buf(&file->vnode->mp->bufcache, zone, &buf);
		if (error < 0) {
			return error;
		}
		entries = (struct minix_v1_dirent *) buf->block;

		// Advance to the next valid directory entry in the block
		for (; zpos < MINIX_V1_DIRENTS_PER_ZONE - 1 && entries[zpos].inode == 0; zpos++) {}

		if (entries[zpos].inode != 0) {
			break;
		}

		unref_buf(buf, 0);
		znum++;
	}

	file->position = ((znum << MINIX_V1_LOG_DIRENTS_PER_ZONE) | zpos) + 1;

	max = MINIX_V1_MAX_FILENAME;

	dir->d_ino = le16toh(entries[zpos].inode);
	strncpy(dir->d_name, entries[zpos].filename, max);
	dir->d_name[max - 1] = '\0';
	unref_buf(buf, BF_DIRTY);

	return 1;
}


