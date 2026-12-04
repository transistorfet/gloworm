
#ifndef _SRC_KERNEL_FS_EXT2_INODES_H
#define _SRC_KERNEL_FS_EXT2_INODES_H

#include <errno.h>
#include <string.h>
#include <endian.h>
#include <sys/stat.h>

#include <kernel/time.h>
#include <kernel/fs/vfs.h>
#include <kernel/utils/macros.h>

#include "ext2.h"
#include "super.h"
#include "bitmaps.h"


struct inode_location {
	ext2_block_t block;
	int offset;
};

static inline int get_inode_group(struct mount *mp, ext2_inode_t ino)
{
	const struct ext2_super *super = EXT2_SUPER(mp->super);
	const int group = (ino - 1) >> super->log_inodes_per_group;
	if (group >= super->num_groups) {
		return -EINVAL;
	}
	return group;
}

static inline struct inode_location get_inode_block_and_offset(struct mount *mp, ext2_inode_t ino)
{
	const struct ext2_super *super = EXT2_SUPER(mp->super);
	const int group = (ino - 1) >> super->log_inodes_per_group;
	if (group >= super->num_groups) {
		const struct inode_location result = { -EINVAL, 0 };
		return result;
	}

	const int group_inode = align_remainder((ino - 1), 1U << super->log_inodes_per_group);
	const ext2_block_t block_offset = group_inode >> super->log_inodes_per_block;
	const int byte_offset = align_remainder(group_inode, 1U << super->log_inodes_per_block) << super->log_inode_size;
	const struct inode_location result = { super->groups[group].inode_table + block_offset, byte_offset };

	return result;
}

static int alloc_inode(struct mount *mp, mode_t mode, uid_t uid, gid_t gid, device_t rdev, ext2_inode_t *result)
{
	int error;
	int group;
	struct buf *inode_buf;
	bitnum_t group_inode_num;
	struct ext2_super *super;
	struct ext2_inode *inode;

	super = EXT2_SUPER(mp->super);

	for (group = 0; group < super->num_groups; group++) {
		// TODO should you try to distribute allocations across block groups?
		if (super->groups[group].free_inode_count > 0) {
			break;
		}
	}
	if (group >= super->num_groups) {
		return -ENOSPC;
	}

	error = bit_alloc(&mp->bufcache, super->groups[group].inode_bitmap, &group_inode_num);
	if (error < 0) {
		return error;
	}
	super->groups[group].free_inode_count -= 1;
	super->super.total_unalloc_inodes -= 1;
	if (S_ISDIR(mode)) {
		super->groups[group].used_dirs_count += 1;
	}
	const ext2_inode_t inodenum = (super->super.inodes_per_group * group) + group_inode_num + 1;

	const ext2_block_t block_offset = group_inode_num >> super->log_inodes_per_block;
	const int byte_offset = align_remainder(group_inode_num, 1U << super->log_inodes_per_block) << super->log_inode_size;
	error = get_buf(&mp->bufcache, super->groups[group].inode_table + block_offset, &inode_buf);
	if (error < 0) {
		return error;
	}

	inode = (struct ext2_inode *) &((char *) inode_buf->block)[byte_offset];
	inode->mode = htole16(mode);
	inode->uid = htole16(uid);
	inode->size = 0;
	inode->gid = gid;
	inode->nlinks = 1;
	inode->mtime = htole32(get_system_time());
	for (short j = 0; j < EXT2_BLOCKNUMS_IN_INODE; j++) {
		inode->blocks[j] = NULL;
	}
	if (S_ISCHR(mode)) {
		inode->blocks[0] = htole16(rdev);
	}

	unref_buf(inode_buf, BF_DIRTY);
	*result = inodenum;
	return 0;
}

static int free_inode(struct mount *mp, mode_t mode, ext2_inode_t ino)
{
	int error;

	const int group = get_inode_group(mp, ino);
	struct ext2_super *const super = EXT2_SUPER(mp->super);
	error = bit_free(&mp->bufcache, super->groups[group].inode_bitmap, ino - (super->super.inodes_per_group * group) - 1);
	if (error < 0) {
		return error;
	}
	super->groups[group].free_inode_count += 1;
	super->super.total_unalloc_inodes += 1;
	if (S_ISDIR(mode)) {
		super->groups[group].used_dirs_count -= 1;
	}
	return 0;
}

static int read_inode(struct vnode *vnode, ext2_inode_t ino)
{
	struct buf *inode_buf;
	struct ext2_inode *inode;

	const struct inode_location result = get_inode_block_and_offset(vnode->mp, ino);
	const int error = get_buf(&vnode->mp->bufcache, result.block, &inode_buf);
	if (error < 0) {
		return error;
	}

	inode = (struct ext2_inode *) &((char *) inode_buf->block)[result.offset];
	vnode->mode = (mode_t) le16toh(inode->mode);
	vnode->uid = (uid_t) le16toh(inode->uid);
	vnode->size = le32toh(inode->size);
	vnode->atime = (time_t) le32toh(inode->atime);
	vnode->mtime = (time_t) le32toh(inode->mtime);
	vnode->ctime = (time_t) le32toh(inode->ctime);
	vnode->gid = (gid_t) le16toh(inode->gid);
	vnode->nlinks = (nlink_t) le16toh(inode->nlinks);
	vnode->rdev = (device_t) le32toh(S_ISDEV(vnode->mode) ? inode->blocks[0] : 0);
	for (short j = 0; j < EXT2_BLOCKNUMS_IN_INODE; j++) {
		// NOTE: the block numbers are not converted, and instead kept in
		// fs-native little endian to make block lookups easier
		EXT2_DATA(vnode).blocks[j] = inode->blocks[j];
	}

	vnode->bits &= ~VBF_DIRTY;
	unref_buf(inode_buf, 0);
	return 0;
}

static int write_inode(struct vnode *vnode, ext2_inode_t ino)
{
	struct buf *inode_buf;
	struct ext2_inode *inode;
	const int block_size = vnode->mp->block_size;

	const struct inode_location result = get_inode_block_and_offset(vnode->mp, ino);

	const int error = get_buf(&vnode->mp->bufcache, result.block, &inode_buf);
	if (error < 0) {
		return error;
	}

	inode = (struct ext2_inode *) &((char *) inode_buf->block)[result.offset];
	inode->mode = htole16((uint16_t) vnode->mode);
	inode->uid = htole16((uint16_t) vnode->uid);
	inode->size = htole32(vnode->size);
	inode->nblocks = htole32(((vnode->size >> 9) + (vnode->size & (block_size - 1) ? 1 : 0)));	// total number of 512-byte blocks
	inode->atime = htole32((uint32_t) vnode->atime);
	inode->mtime = htole32((uint32_t) vnode->mtime);
	inode->ctime = htole32((uint32_t) vnode->ctime);
	inode->gid = htole16((uint16_t) vnode->gid);
	inode->nlinks = htole16((uint16_t) (uint16_t) vnode->nlinks);
	if (S_ISCHR(vnode->mode) || S_ISBLK(vnode->mode)) {
		EXT2_DATA(vnode).blocks[0] = htole32(vnode->rdev);
	}
	for (short j = 0; j < EXT2_BLOCKNUMS_IN_INODE; j++) {
		// NOTE: the block numbers are not converted, and instead kept in
		// fs-native little endian to make block lookups easier
		inode->blocks[j] = EXT2_DATA(vnode).blocks[j];
	}

	vnode->bits &= ~VBF_DIRTY;
	unref_buf(inode_buf, BF_DIRTY);
	return 0;
}

#endif
