
#ifndef _SRC_KERNEL_FS_MINIX_BITMAPS_H
#define _SRC_KERNEL_FS_MINIX_BITMAPS_H

#include <string.h>
#include <kernel/fs/bufcache.h>

#include "minix.h"

typedef int bitnum_t;

extern struct mount_ops minix_mount_ops;

static inline uint8_t bit_mask(char bits)
{
	uint8_t byte = 0x00;
	for (short j = 0; j < bits; j++) {
		byte = (byte << 1) | 0x01;
	}
	return byte;
}

static inline int bitmap_init(struct bufcache *bufcache, minix_zone_t bitmap_start, int bitmap_size, int num_entries, short reserve)
{
	int error;
	uint8_t *block;
	struct buf *buf;

	// Set only num_entries bits as free, and the rest of the block as reserved (unallocatable)
	for (minix_zone_t i = bitmap_start; i < bitmap_start + bitmap_size; i++) {
		error = get_buf(bufcache, i, &buf);
		if (error < 0) {
			return error;
		}
		block = buf->block;

		if (num_entries < MINIX_V1_BITS_PER_ZONE) {
			int bytes = (num_entries >> 3);
			uint8_t bits = (num_entries & 0x07);

			if (bits) {
				bytes += 1;
			}
			memset(block, 0x00, bytes);
			if (bits) {
				block[bytes - 1] = ~bit_mask(bits);
			}
			memset(&block[bytes], 0xFF, MINIX_V1_ZONE_SIZE - bytes);
			break;
		} else {
			memset(block, 0x00, MINIX_V1_ZONE_SIZE);
		}
		num_entries -= MINIX_V1_BITS_PER_ZONE;

		unref_buf(buf, BF_DIRTY);
	}

	error = get_buf(bufcache, bitmap_start, &buf);
	if (error < 0) {
		return error;
	}
	block = buf->block;

	// Reserve entries at the beginning of table
	short i = 0;
	for (; i < (reserve >> 3); i++) {
		block[i] = 0xFF;
	}
	block[i] = bit_mask(reserve & 0x7);

	unref_buf(buf, BF_DIRTY);
	return 0;
}

static inline int bit_alloc(struct bufcache *bufcache, minix_zone_t bitmap_start, int bitmap_size, bitnum_t *result)
{
	char bit;
	int zone = 0;
	uint8_t *block;
	struct buf *buf;

	for (; zone < bitmap_size; zone++) {
		const int error = get_buf(bufcache, bitmap_start + zone, &buf);
		if (error < 0) {
			return error;
		}
		block = buf->block;

		for (int i = 0; i < MINIX_V1_ZONE_SIZE; i++) {
			if ((uint8_t) ~block[i]) {
				for (bit = 0; bit < 8 && ((0x01 << bit) & block[i]); bit++) {}
				*result = bit + (i * 8) + (zone * MINIX_V1_ZONE_SIZE * 8);
				#if defined(CONFIG_DEBUG)
				if (*result == 0) {
					log_debug("%s: possible corruption or bug, tried to allocate block 0\n", minix_mount_ops.fstype);
					unref_buf(buf, 0);
					return -EFSCORRUPTED;
				}
				#endif
				block[i] |= (0x01 << bit);
				unref_buf(buf, BF_DIRTY);
				return 0;
			}
		}

		unref_buf(buf, 0);
	}
	return -ENOSPC;
}

static inline int bit_free(struct bufcache *bufcache, minix_zone_t bitmap_start, bitnum_t bitnum)
{
	struct buf *buf;

	#if defined(CONFIG_DEBUG)
	if (bitnum == 0) {
		log_debug("%s: possible corruption or bug, tried to free block 0\n", minix_mount_ops.fstype);
		return -EFSCORRUPTED;
	}
	#endif

	minix_zone_t zone = (bitnum >> 3) / MINIX_V1_ZONE_SIZE;
	int i = (bitnum >> 3);
	char bit = (bitnum & 0x7);
	const int error = get_buf(bufcache, bitmap_start + zone, &buf);
	if (error < 0) {
		return error;
	}
	uint8_t *block = buf->block;

	block[i] &= (uint8_t) ~(0x01 << bit);
	unref_buf(buf, BF_DIRTY);
	return 0;
}

#endif
