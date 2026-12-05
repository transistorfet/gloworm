
#ifndef _SRC_KERNEL_FS_MINIX_MKFS_H
#define _SRC_KERNEL_FS_MINIX_MKFS_H

#include <errno.h>

#include "super.h"
#include "minix.h"

extern struct mount_ops minix_mount_ops;

static int minix_mkfs(device_t dev, const struct mkfs_options *opts)
{
	int error;
	struct buf *dir_buf;
	struct buf *super_buf;
	struct buf *inode_buf;
	struct bufcache bufcache;
	struct minix_v1_superblock *super_v1;
	struct minix_v1_superblock super_v1_cached;

	log_notice("%s: initializing disk %s%d\n", minix_mount_ops.fstype, get_driver_name(dev), DEVMINOR(dev));

	if (opts->block_size && opts->block_size != MINIX_V1_ZONE_SIZE) {
		log_error("%s: block size must be %d\n", minix_mount_ops.fstype, MINIX_V1_ZONE_SIZE);
		return -EINVAL;
	}

	if (opts->blocks > UINT16_MAX) {
		log_error("%s: number of disk blocks exceeds maximum disk size for this file system\n", minix_mount_ops.fstype);
		return -EINVAL;
	}

	init_bufcache(&bufcache, dev, MINIX_V1_ZONE_SIZE);

	super_v1 = &super_v1_cached;

	super_v1->num_inodes = 0x40;
	super_v1->num_zones = (uint16_t) opts->blocks;
	super_v1->imap_blocks = 1;
	super_v1->zmap_blocks = 1;
	super_v1->first_zone = 6;
	super_v1->log_zone_size = MINIX_V1_LOG_ZONE_SIZE - 10;
	super_v1->max_file_size = 67108864;
	super_v1->magic = MINIX_MAGIC;
	super_v1->state = 0x0001;

	// Write the superblock
	error = get_buf(&bufcache, MINIX_V1_SUPER_ZONE, &super_buf);
	if (error < 0) {
		return error;
	}
	super_v1 = (struct minix_v1_superblock *) super_buf->block;

	// TODO we assume this is not a disk yet, so manually initialize it
	memset(super_buf->block, 0x00, MINIX_V1_ZONE_SIZE);
	super_v1->num_inodes = htole16(super_v1_cached.num_inodes);
	super_v1->num_zones = htole16(super_v1_cached.num_zones);
	super_v1->imap_blocks = htole16(super_v1_cached.imap_blocks);
	super_v1->zmap_blocks = htole16(super_v1_cached.zmap_blocks);
	super_v1->first_zone = htole16(super_v1_cached.first_zone);
	super_v1->log_zone_size = htole16(super_v1_cached.log_zone_size);
	super_v1->max_file_size = htole32(super_v1_cached.max_file_size);
	super_v1->magic = htole16(super_v1_cached.magic);
	super_v1->state = htole16(super_v1_cached.state);

	unref_buf(super_buf, BF_DIRTY);

	super_v1 = &super_v1_cached;

	// Initialize bitmap zones
	bitmap_init(&bufcache, MINIX_V1_INODE_BITMAP_START, super_v1->imap_blocks, super_v1->num_inodes, 2);
	bitmap_init(&bufcache, MINIX_V1_ZONE_BITMAP_START(super_v1), super_v1->zmap_blocks, super_v1->num_zones, 2);

	// Zero the inode table
	for (int i = 0; i < (super_v1->num_inodes >> MINIX_V1_LOG_INODES_PER_ZONE); i++) {
		error = get_buf(&bufcache, MINIX_V1_INODE_TABLE_START(super_v1) + i, &inode_buf);
		if (error < 0) {
			return error;
		}
		memset(inode_buf->block, 0x00, MINIX_V1_ZONE_SIZE);
		unref_buf(inode_buf, BF_DIRTY);
	}

	minix_inode_t root_ino = 1;
	minix_v1_zone_t dir_zone = super_v1->first_zone;

	// Initialize root inode
	error = get_buf(&bufcache, MINIX_V1_INODE_TABLE_START(super_v1), &inode_buf);
	if (error < 0) {
		return error;
	}
	struct minix_v1_inode *inode_table = inode_buf->block;

	inode_table[0].mode = htole16(S_IFDIR | S_IRWXU | S_IRWXG | S_IRWXO);
	inode_table[0].uid = htole16(SU_UID);
	inode_table[0].gid = 0;
	inode_table[0].size = htole32(0);
	inode_table[0].nlinks = 1;
	inode_table[0].zones[0] = htole16(dir_zone);
	unref_buf(inode_buf, BF_DIRTY);

	// Initialize root directory
	error = get_buf(&bufcache, dir_zone, &dir_buf);
	if (error < 0) {
		return error;
	}
	struct minix_v1_dirent *entries = dir_buf->block;
	memset(dir_buf->block, 0, MINIX_V1_ZONE_SIZE);

	entries[0].inode = htole16((minix_v1_inode_t) root_ino);
	strcpy(entries[0].filename, ".");
	entries[1].inode = htole16((minix_v1_inode_t) root_ino);
	strcpy(entries[1].filename, "..");

	unref_buf(dir_buf, BF_DIRTY);

	sync_bufcache(&bufcache);
	free_bufcache(&bufcache);

	return 0;
}

#endif
