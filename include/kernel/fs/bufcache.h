
#ifndef _KERNEL_FS_BLOCKCACHE_H
#define _KERNEL_FS_BLOCKCACHE_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <asm/addresses.h>
#include <kernel/utils/iovec.h>
#include <kernel/utils/queue.h>

#define BC_GF_DBG_NOWRITE	0x1000

#define BF_DIRTY		0x0001

typedef unsigned int block_t;

struct bufcache {
	device_t dev;
	uint16_t flags;
	int block_size;
	int num_entries;
	struct queue blocks;
};

struct buf {
	struct queue_node node;
	int refcount;
	uint16_t flags;
	//device_t dev;
	block_t num;
	void *block;
	//physical_address_t page;
	//int num_sectors;
	//struct kvec sectors[];
};

void init_bufcache(struct bufcache *cache, device_t dev, int block_size);
void free_bufcache(struct bufcache *cache);
void sync_bufcache(struct bufcache *cache);
int get_buf(struct bufcache *cache, block_t num, struct buf **result);
int unref_buf(struct buf *buf, short dirty);
void mark_buf_dirty(struct buf *buf);

#endif
