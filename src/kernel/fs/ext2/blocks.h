
#ifndef _SRC_KERNEL_FS_EXT2_BLOCKS_H
#define _SRC_KERNEL_FS_EXT2_BLOCKS_H

#include <string.h>
#include <endian.h>
#include <sys/types.h>

#include <kernel/fs/vfs.h>
#include <kernel/fs/bufcache.h>
#include <kernel/utils/macros.h>

#include "ext2.h"
#include "bitmaps.h"
#include "vnodes.h"


#define EXT2_AF_LOOKUP_BLOCK		0
#define EXT2_AF_CREATE_BLOCK		1


static int ext2_alloc_block(struct mount *mp, ext2_block_t *result)
{
	int error;
	int group;
	bitnum_t bit;
	struct buf *buf;
	struct ext2_super *super;
	const size_t block_size = (size_t) mp->block_size;

	super = EXT2_SUPER(mp->super);

	for (group = 0; group < super->num_groups; group++) {
		// TODO should you try to distribute allocations across block groups?
		if (super->groups[group].free_block_count > 0) {
			break;
		}
	}
	if (group >= super->num_groups) {
		// TODO fix with a better error code
		return -1;
	}

	error = bit_alloc(&mp->bufcache, super->groups[group].block_bitmap, &bit);
	if (error < 0) {
		return error;
	}
	super->groups[group].free_block_count -= 1;
	super->super.total_unalloc_blocks -= 1;

	const ext2_block_t blocknum = (super->super.inodes_per_group * group) + bit;

	error = get_buf(&mp->bufcache, blocknum, &buf);
	if (error < 0) {
		return error;
	}

	memset(buf->block, 0, block_size);
	unref_buf(buf, BF_DIRTY);

	*result = blocknum;
	return 0;
}

static void ext2_free_block(struct mount *mp, ext2_block_t blocknum)
{
	struct ext2_super *super = EXT2_SUPER(mp->super);
	const int group = blocknum >> super->log_blocks_per_group;

	blocknum = align_remainder(blocknum, super->super.blocks_per_group);
	bit_free(&mp->bufcache, super->groups[group].block_bitmap, blocknum);
	super->groups[group].free_block_count += 1;
	super->super.total_unalloc_blocks += 1;
}


static inline char block_calculate_tier(ext2_block_t *tiers, ext2_block_t znum, int log_blocknums_per_block)
{
	const ext2_block_t blocknums_per_block = 1U << log_blocknums_per_block;

	if (znum < EXT2_DIRECT_BLOCKNUMS_IN_INODE) {
		tiers[0] = znum;
		return 1;
	}

	znum -= EXT2_DIRECT_BLOCKNUMS_IN_INODE;
	tiers[0] = EXT2_DIRECT_BLOCKNUMS_IN_INODE;
	if (znum < blocknums_per_block) {
		tiers[1] = znum;
		return 2;
	}

	znum -= blocknums_per_block;
	tiers[0]++;
	if (znum < blocknums_per_block * blocknums_per_block) {
		tiers[1] = (znum >> log_blocknums_per_block);
		tiers[2] = znum & (blocknums_per_block - 1);
		return 3;
	}

	znum -= blocknums_per_block << 2;
	tiers[0]++;
	if (znum < blocknums_per_block * blocknums_per_block) {
		tiers[1] = (znum >> (log_blocknums_per_block << 2));
		tiers[2] = (znum >> log_blocknums_per_block);
		tiers[3] = znum & (blocknums_per_block - 1);
		return 4;
	}

	return -1;
}

static ext2_found_t block_lookup(struct vnode *vnode, ext2_block_t znum, char create, ext2_block_t *result)
{
	char ntiers;
	ext2_block_t *block;
	struct buf *buf = NULL;
	ext2_block_t tiers[EXT2_TIERS];

	ntiers = block_calculate_tier(tiers, znum, EXT2_SUPER(vnode->mp->super)->log_blocknums_per_block);
	if (ntiers <= 0) {
		// TODO better error code here
		return -1;
	}

	for (short tier = 0; tier < ntiers; tier++) {
		if (tier == 0) {
			block = &EXT2_DATA(vnode).blocks[tiers[0]];
		} else {
			if (buf) {
				unref_buf(buf, 0);
			}
			const int error = get_buf(&vnode->mp->bufcache, le32toh(*block), &buf);
			if (error < 0) {
				return error;
			}

			block = &EXT2_BLOCKNUM_TABLE(buf->block)[tiers[tier]];
		}

		if (!*block) {
			if (create) {
				const int error = ext2_alloc_block(vnode->mp, block);
				if (error < 0) {
					return error;
				}
				*block = htole32(*block);
				if (buf) {
					mark_buf_dirty(buf);
				}
			} else {
				if (buf) {
					unref_buf(buf, 0);
				}
				return EXT2_NOT_FOUND;
			}
		}
	}

	*result = (ext2_block_t) le32toh(*block);
	if (buf) {
		unref_buf(buf, 0);
	}
	return EXT2_FOUND;
}

static void block_free_table(struct mount *mp, ext2_block_t blocknum, uint8_t levels_below)
{
	struct buf *buf;

	if (!blocknum) {
		return;
	}

	const int error = get_buf(&mp->bufcache, blocknum, &buf);
	if (error < 0) {
		// TODO fix this???
		return;
	}

	const ext2_block_t *entries = buf->block;
	const ext2_block_t blocks_per_group = 1U << EXT2_SUPER(mp->super)->log_blocknums_per_block;

	if (levels_below > 0) {
		for (ext2_block_t i = 0; i < blocks_per_group; i++) {
			if (entries[i]) {
				block_free_table(mp, le32toh(entries[i]), levels_below - 1);
			}
		}
	}

	for (ext2_block_t i = 0; i < blocks_per_group; i++) {
		if (entries[i]) {
			ext2_free_block(mp, le32toh(entries[i]));
		}
	}

	unref_buf(buf, BF_DIRTY);

	ext2_free_block(mp, blocknum);

	return;
}

static void block_free_all(struct vnode *vnode)
{
	// NOTE this can only be used with files or empty directories

	// If this is a device file, then the block is the device number, so just return
	if (S_ISDEV(vnode->mode)) {
		return;
	}

	block_free_table(vnode->mp, EXT2_DATA(vnode).blocks[EXT2_DIRECT_BLOCKNUMS_IN_INODE + 2], 2);
	block_free_table(vnode->mp, EXT2_DATA(vnode).blocks[EXT2_DIRECT_BLOCKNUMS_IN_INODE + 1], 1);
	block_free_table(vnode->mp, EXT2_DATA(vnode).blocks[EXT2_DIRECT_BLOCKNUMS_IN_INODE], 0);

	// Go through the tier 1 blocknum tables and free each
	for (int i = 0; i < EXT2_DIRECT_BLOCKNUMS_IN_INODE; i++) {
		if (EXT2_DATA(vnode).blocks[i]) {
			ext2_free_block(vnode->mp, le32toh(EXT2_DATA(vnode).blocks[i]));
		}
	}

	for (short i = 0; i < EXT2_BLOCKNUMS_IN_INODE; i++) {
		EXT2_DATA(vnode).blocks[i] = 0;
	}

	mark_vnode_dirty(vnode);
}

#endif
