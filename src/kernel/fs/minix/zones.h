
#ifndef _SRC_KERNEL_FS_MINIX_ZONES_H
#define _SRC_KERNEL_FS_MINIX_ZONES_H

#include <string.h>
#include <endian.h>
#include <sys/types.h>

#include <kernel/fs/vfs.h>
#include <kernel/fs/bufcache.h>

#include "minix.h"
#include "bitmaps.h"
#include "vnodes.h"


#define MFS_LOOKUP_ZONE		0
#define MFS_CREATE_ZONE		1


static int minix_alloc_zone(struct mount *mp, minix_zone_t *result)
{
	int error;
	bitnum_t bit;
	struct buf *buf;
	struct minix_super *super;

	super = MINIX_SUPER(mp->super);
	error = bit_alloc(&mp->bufcache, MINIX_V1_ZONE_BITMAP_START(&super->super_v1), super->super_v1.zmap_blocks, &bit);
	if (error < 0) {
		return error;
	}
	bit += super->super_v1.first_zone - 1;

	error = get_buf(&mp->bufcache, bit, &buf);
	if (error < 0) {
		return error;
	}

	memset(buf->block, 0, MINIX_V1_ZONE_SIZE);
	unref_buf(buf, BF_DIRTY);
	*result = bit;
	return 0;
}

static void minix_free_zone(struct mount *mp, minix_zone_t zonenum)
{
	struct minix_super *super;

	super = MINIX_SUPER(mp->super);
	bit_free(&mp->bufcache, MINIX_V1_ZONE_BITMAP_START(&super->super_v1), zonenum - super->super_v1.first_zone + 1);
}


static inline char zone_calculate_tier(minix_zone_t *tiers, minix_zone_t znum)
{
	if (znum < MINIX_V1_TIER1_ZONENUMS) {
		tiers[0] = znum;
		return 1;
	}

	znum -= MINIX_V1_TIER1_ZONENUMS;
	tiers[0] = MINIX_V1_TIER1_ZONENUMS;
	if (znum < MINIX_V1_ZONENUMS_PER_ZONE) {
		tiers[1] = znum;
		return 2;
	}

	znum -= MINIX_V1_ZONENUMS_PER_ZONE;
	tiers[0]++;
	if (znum < MINIX_V1_ZONENUMS_PER_ZONE * MINIX_V1_ZONENUMS_PER_ZONE) {
		tiers[1] = (znum >> MINIX_V1_LOG_ZONENUMS_PER_ZONE);
		tiers[2] = znum & (MINIX_V1_ZONENUMS_PER_ZONE - 1);
		return 3;
	}

	// TODO a 4th tier?
	return -1;
}

static minix_found_t zone_lookup(struct vnode *vnode, minix_zone_t znum, char create, minix_zone_t *result)
{
	char ntiers;
	minix_v1_zone_t *zone;
	minix_zone_t tiers[MINIX_V1_TIERS];
	struct buf *buf = NULL;

	ntiers = zone_calculate_tier(tiers, znum);
	if (ntiers < 0) {
		// TODO better error code here
		return -1;
	}

	for (short tier = 0; tier < ntiers; tier++) {
		if (tier == 0) {
			zone = &MINIX_DATA(vnode).zones[tiers[0]];
		} else {
			if (buf) {
				unref_buf(buf, 0);
			}
			const int error = get_buf(&vnode->mp->bufcache, le16toh(*zone), &buf);
			if (error < 0) {
				return error;
			}

			zone = &MINIX_V1_ZONENUM_TABLE(buf->block)[tiers[tier]];
		}

		if (!*zone) {
			if (create) {
				const int error = minix_alloc_zone(vnode->mp, result);
				if (error < 0) {
					return error;
				}
				*zone = htole16((minix_v1_zone_t) *result);
				if (buf) {
					mark_buf_dirty(buf);
				}
			} else {
				if (buf) {
					unref_buf(buf, 0);
				}
				return MINIX_NOT_FOUND;
			}
		}
	}

	*result = (minix_zone_t) le16toh(*zone);
	if (buf) {
		unref_buf(buf, 0);
	}
	return MINIX_FOUND;
}

static void zone_free_all(struct vnode *vnode)
{
	struct buf *buf;
	minix_zone_t zone;

	// NOTE this can only be used with files or empty directories

	// If this is a device file, then the zone is the device number, so just return
	if (S_ISDEV(vnode->mode)) {
		return;
	}

	// Traverse all zones and free each
	for (minix_zone_t znum = 0; zone_lookup(vnode, znum, MFS_LOOKUP_ZONE, &zone) == MINIX_FOUND; znum++) {
		minix_free_zone(vnode->mp, zone);
	}

	// Go through the tier 2 zonenum tables and free each
	if (MINIX_DATA(vnode).zones[8]) {
		const int error = get_buf(&vnode->mp->bufcache, le16toh(MINIX_DATA(vnode).zones[8]), &buf);
		// TODO report error somehow
		if (error == 0) {
			minix_v1_zone_t *entries = buf->block;
			for (minix_zone_t i = 0; i < MINIX_V1_ZONENUMS_PER_ZONE; i++) {
				if (entries[i]) {
					minix_free_zone(vnode->mp, le16toh(entries[i]));
				}
			}
			unref_buf(buf, 0);
		}
	}

	// Go through the tier 1 zonenum tables and free each
	for (short i = MINIX_V1_TIER1_ZONENUMS; i < MINIX_V1_TOTAL_ZONENUMS; i++) {
		if (MINIX_DATA(vnode).zones[i]) {
			minix_free_zone(vnode->mp, le16toh(MINIX_DATA(vnode).zones[i]));
		}
	}

	// Go through the tier 0 zonenum tables (the inode zones) and free each
	for (short i = 0; i < MINIX_V1_TOTAL_ZONENUMS; i++) {
		MINIX_DATA(vnode).zones[i] = 0;
	}

	mark_vnode_dirty(vnode);
}

#endif
