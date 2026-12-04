
#ifndef _SRC_KERNEL_FS_MINIX_INODES_H
#define _SRC_KERNEL_FS_MINIX_INODES_H

#include <errno.h>
#include <string.h>
#include <endian.h>
#include <sys/stat.h>

#include <kernel/time.h>
#include <kernel/fs/vfs.h>

#include "minix.h"
#include "bitmaps.h"

static int alloc_inode(struct mount *mp, mode_t mode, uid_t uid, gid_t gid, device_t rdev, minix_inode_t *result)
{
	int error;
	bitnum_t inode_num;
	struct buf *inode_buf;
	struct minix_super *super;
	struct minix_v1_inode *inode_table;

	super = MINIX_SUPER(mp->super);
	error = bit_alloc(&mp->bufcache, MINIX_V1_INODE_BITMAP_START, super->super_v1.imap_blocks, &inode_num);
	if (!inode_num) {
		return -ENOSPC;
	}

	short inode_offset = (inode_num - 1) & (MINIX_V1_INODES_PER_ZONE - 1);
	minix_zone_t block_offset = (inode_num - 1) >> MINIX_V1_LOG_INODES_PER_ZONE;
	error = get_buf(&mp->bufcache, MINIX_V1_INODE_TABLE_START(&super->super_v1) + block_offset, &inode_buf);
	if (error < 0) {
		return error;
	}

	inode_table = inode_buf->block;
	inode_table[inode_offset].mode = htole16(mode);
	inode_table[inode_offset].uid = htole16(uid);
	inode_table[inode_offset].size = 0;
	inode_table[inode_offset].gid = (uint8_t) gid;
	inode_table[inode_offset].nlinks = (uint8_t) 1;
	inode_table[inode_offset].mtime = htole32((uint32_t) get_system_time());
	for (short j = 0; j < MINIX_V1_INODE_ZONENUMS; j++) {
		inode_table[inode_offset].zones[j] = NULL;
	}
	if (S_ISCHR(mode)) {
		inode_table[inode_offset].zones[0] = htole16(rdev);
	}

	unref_buf(inode_buf, BF_DIRTY);
	*result = inode_num;
	return 0;
}

static int free_inode(struct mount *mp, minix_inode_t ino)
{
	return bit_free(&mp->bufcache, MINIX_V1_INODE_BITMAP_START, ino);
}

static int read_inode(struct vnode *vnode, minix_inode_t ino)
{
	struct buf *inode_buf;
	struct minix_super *super;
	struct minix_v1_inode *inode_table;

	super = MINIX_SUPER(vnode->mp->super);

	short inode_offset = (ino - 1) & (MINIX_V1_INODES_PER_ZONE - 1);
	minix_zone_t block_offset = (ino - 1) >> MINIX_V1_LOG_INODES_PER_ZONE;
	const int error = get_buf(&vnode->mp->bufcache, MINIX_V1_INODE_TABLE_START(&super->super_v1) + block_offset, &inode_buf);
	if (error < 0) {
		return error;
	}

	inode_table = inode_buf->block;
	vnode->mode = (mode_t) le16toh(inode_table[inode_offset].mode);
	vnode->uid = (uid_t) le16toh(inode_table[inode_offset].uid);
	vnode->size = le32toh(inode_table[inode_offset].size);
	vnode->atime = (time_t) 0;
	vnode->mtime = (time_t) le32toh(inode_table[inode_offset].mtime);
	vnode->ctime = (time_t) 0;
	vnode->gid = (gid_t) inode_table[inode_offset].gid;
	vnode->nlinks = (uint8_t) inode_table[inode_offset].nlinks;
	vnode->rdev = (device_t) le16toh(S_ISDEV(vnode->mode) ? inode_table[inode_offset].zones[0] : 0);
	// NOTE: the zone numbers are stored in little endian in the vnode to make zone lookups easier
	for (short j = 0; j < MINIX_V1_INODE_ZONENUMS; j++) {
		MINIX_DATA(vnode).zones[j] = inode_table[inode_offset].zones[j];
	}

	vnode->bits &= ~VBF_DIRTY;
	unref_buf(inode_buf, 0);
	return 0;
}

static int write_inode(struct vnode *vnode, minix_inode_t ino)
{
	struct buf *inode_buf;
	struct minix_super *super;
	struct minix_v1_inode *inode_table;

	super = MINIX_SUPER(vnode->mp->super);
	short inode_offset = (ino - 1) & (MINIX_V1_INODES_PER_ZONE - 1);
	minix_zone_t block_offset = (ino - 1) >> MINIX_V1_LOG_INODES_PER_ZONE;
	const int error = get_buf(&vnode->mp->bufcache, MINIX_V1_INODE_TABLE_START(&super->super_v1) + block_offset, &inode_buf);
	if (error < 0) {
		return error;
	}

	inode_table = inode_buf->block;
	inode_table[inode_offset].mode = htole16(vnode->mode);
	inode_table[inode_offset].uid = htole16(vnode->uid);
	inode_table[inode_offset].size = htole32(vnode->size);
	inode_table[inode_offset].mtime = htole32((uint32_t) vnode->mtime);
	inode_table[inode_offset].gid = (uint8_t) vnode->gid;
	inode_table[inode_offset].nlinks = (uint8_t) vnode->nlinks;
	if (S_ISCHR(vnode->mode)) {
		MINIX_DATA(vnode).zones[0] = htole16(vnode->rdev);
	}
	// NOTE: the zone numbers are stored in little endian in the vnode to make zone lookups easier
	for (short j = 0; j < MINIX_V1_INODE_ZONENUMS; j++) {
		inode_table[inode_offset].zones[j] = MINIX_DATA(vnode).zones[j];
	}

	vnode->bits &= ~VBF_DIRTY;
	unref_buf(inode_buf, BF_DIRTY);
	return 0;
}


#endif
