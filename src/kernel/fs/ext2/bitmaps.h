
#ifndef _SRC_KERNEL_FS_EXT2_BITMAPS_H
#define _SRC_KERNEL_FS_EXT2_BITMAPS_H

#include <string.h>
#include <kernel/fs/bufcache.h>
#include <kernel/utils/macros.h>

#include "ext2.h"

typedef int bitnum_t;

extern struct mount_ops ext2_mount_ops;

static int bit_alloc(struct bufcache *bufcache, ext2_block_t bitmap_blocknum, bitnum_t *result);

static inline uint8_t bit_mask(char bits)
{
	uint8_t byte = 0x00;
	for (short j = 0; j < bits; j++) {
		byte = (byte << 1) | 0x01;
	}
	return byte;
}

static int bitmap_init(struct bufcache *bufcache, ext2_block_t bitmap_blocknum, int num_entries, int reserve)
{
	uint8_t *block;
	struct buf *buf;

	const int error = get_buf(bufcache, bitmap_blocknum, &buf);
	if (error < 0) {
		return error;
	}
	block = buf->block;

	const int last_byte = num_entries >> 3;
	const char last_bits = (char) (num_entries & 0x07);
	memset(block, 0x00, last_byte);
	if (last_byte < bufcache->block_size) {
		block[last_byte] = bit_mask(last_bits);
	}
	if (last_byte + 1 < bufcache->block_size) {
		memset(&block[last_byte + 1], 0xFF, bufcache->block_size - last_byte - 1);
	}

	int i = 0;
	while (reserve > 8) {
		block[i++] = 0xFF;
		reserve -= 8;
	}
	block[i++] = bit_mask((char) reserve);

	unref_buf(buf, BF_DIRTY);
	return 0;
}

static int bit_alloc(struct bufcache *bufcache, ext2_block_t bitmap_blocknum, bitnum_t *result)
{
	char bit;
	uint8_t *data;
	struct buf *buf;
	const int block_size = bufcache->block_size;

	const int error = get_buf(bufcache, bitmap_blocknum, &buf);
	if (error < 0) {
		return error;
	}
	data = buf->block;

	for (int i = 0; i < block_size; i++) {
		if ((uint8_t) ~data[i]) {
			for (bit = 0; bit < 8 && ((0x01 << bit) & data[i]); bit++) {}
			*result = bit + (i * 8);
			#if defined(CONFIG_DEBUG)
			if (*result == 0) {
				log_debug("%s: possible corruption or bug, tried to allocate block 0\n", ext2_mount_ops.fstype);
				unref_buf(buf, 0);
				return -EFSCORRUPTED;
			}
			#endif
			data[i] |= (0x01 << bit);
			unref_buf(buf, BF_DIRTY);
			return 0;
		}
	}
	unref_buf(buf, 0);
	return -ENOSPC;
}

static inline int bit_free(struct bufcache *bufcache, ext2_block_t bitmap_blocknum, bitnum_t bitnum)
{
	struct buf *buf;

	#if defined(CONFIG_DEBUG)
	if (bitnum == 0) {
		log_debug("%s: possible corruption or bug, tried to free block 0\n", ext2_mount_ops.fstype);
		return -EFSCORRUPTED;
	}
	#endif

	bitnum_t byte = (bitnum >> 3);
	char bit = (bitnum & 0x7);
	const int error = get_buf(bufcache, bitmap_blocknum, &buf);
	if (error < 0) {
		return error;
	}

	((uint8_t *) buf->block)[byte] &= (uint8_t) ~(0x01 << bit);
	unref_buf(buf, BF_DIRTY);
	return 0;
}

#endif
