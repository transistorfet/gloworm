
#ifndef _SRC_KERNEL_FS_MINIX_DIR_H
#define _SRC_KERNEL_FS_MINIX_DIR_H

#include "minix.h"
#include "inodes.h"
#include "zones.h"


static int dir_setup(struct vnode *vnode, struct vnode *parent)
{
	int error;
	struct buf *buf;
	minix_zone_t zone;
	struct minix_v1_dirent *entries;

	error = minix_alloc_zone(vnode->mp, &zone);
	if (error < 0) {
		return error;
	}
	error = get_buf(&vnode->mp->bufcache, zone, &buf);
	if (error < 0) {
		return error;
	}

	entries = (struct minix_v1_dirent *) buf->block;

	entries[0].inode = htole16((minix_v1_inode_t) vnode->ino);
	strcpy(entries[0].filename, ".");

	entries[1].inode = htole16(parent ? (minix_v1_inode_t) parent->ino : 1);
	strcpy(entries[1].filename, "..");

	unref_buf(buf, BF_DIRTY);

	MINIX_DATA(vnode).zones[0] = htole16((minix_v1_inode_t) zone);
	// Set the initial directory size to include the two default entries
	vnode->size = sizeof(struct minix_v1_dirent) << 1;
	mark_vnode_dirty(vnode);

	return 0;
}

static int dir_is_empty(struct vnode *vnode)
{
	int error;
	minix_zone_t zone;
	struct buf *buf;
	struct minix_v1_dirent *entries;

	for (minix_zone_t znum = 0; 1; znum++) {
		error = zone_lookup(vnode, znum, MFS_LOOKUP_ZONE, &zone);
		if (error < 0) {
			return error;
		} else if (error == MINIX_NOT_FOUND) {
			break;
		}

		error = get_buf(&vnode->mp->bufcache, zone, &buf);
		if (error < 0) {
			return error;
		}
		entries = (struct minix_v1_dirent *) buf->block;
		for (unsigned int i = 0; i < MINIX_V1_DIRENTS_PER_ZONE; i++) {
			if (entries[i].inode && strcmp(entries[i].filename, ".") && strcmp(entries[i].filename, "..")) {
				unref_buf(buf, 0);
				return 0;
			}
		}
		unref_buf(buf, 0);
	}
	return 1;
}

static int dir_find_entry_by_inode(struct vnode *dir, minix_inode_t ino, char create, struct buf **result_buf, struct minix_v1_dirent **result_entry)
{
	int error;
	minix_zone_t zone;
	struct buf *buf;
	struct minix_v1_dirent *entries;

	for (minix_zone_t znum = 0; 1; znum++) {
		error = zone_lookup(dir, znum, create, &zone);
		if (error < 0) {
			return error;
		} else if (error == MINIX_NOT_FOUND) {
			break;
		}

		error = get_buf(&dir->mp->bufcache, zone, &buf);
		if (error < 0) {
			return error;
		}
		entries = (struct minix_v1_dirent *) buf->block;
		for (unsigned int i = 0; i < MINIX_V1_DIRENTS_PER_ZONE; i++) {
			if (le16toh(entries[i].inode) == ino) {
				off_t position = ((znum << MINIX_V1_LOG_DIRENTS_PER_ZONE) + i + 1) << __builtin_ctz(sizeof(struct minix_v1_dirent));
				if (dir->size < position) {
					// TODO this is sort of a hack, isn't it?  Also what about shrinking in size
					dir->size = position;
					mark_vnode_dirty(dir);
				}
				*result_buf = buf;
				*result_entry = &entries[i];
				return 0;
			}
		}
		unref_buf(buf, 0);
	}
	return -ENOENT;
}

static int dir_find_entry_by_name(struct vnode *dir, const char *filename, char create, struct buf **result_buf, struct minix_v1_dirent **result_entry)
{
	int error;
	minix_zone_t zone;
	struct buf *buf;
	struct minix_v1_dirent *entries;

	for (minix_zone_t znum = 0; 1; znum++) {
		error = zone_lookup(dir, znum, create, &zone);
		if (error < 0) {
			return error;
		} else if (error == MINIX_NOT_FOUND) {
			break;
		}

		error = get_buf(&dir->mp->bufcache, zone, &buf);
		if (error < 0) {
			return error;
		}
		entries = (struct minix_v1_dirent *) buf->block;
		for (unsigned int i = 0; i < MINIX_V1_DIRENTS_PER_ZONE; i++) {
			if (entries[i].inode && !strcmp(filename, entries[i].filename)) {
				*result_buf = buf;
				*result_entry = &entries[i];
				return 0;
			}
		}
		unref_buf(buf, 0);
	}
	return -ENOENT;
}


static int dir_alloc_entry(struct vnode *vnode, const char *filename, struct buf **result_buf, struct minix_v1_dirent **result_entry)
{
	int error;

	error = dir_find_entry_by_inode(vnode, 0, MFS_CREATE_ZONE, result_buf, result_entry);
	if (error < 0) {
		return error;
	}

	strncpy((*result_entry)->filename, filename, MINIX_V1_MAX_FILENAME);
	(*result_entry)->filename[MINIX_V1_MAX_FILENAME - 1] = '\0';

	return 0;
}

#endif
