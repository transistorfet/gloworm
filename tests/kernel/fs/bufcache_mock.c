
#include <stdlib.h>
#include <assert.h>

#include <kernel/fs/bufcache.h>
#include <attributes.h>

#define MAX_TEST_BUFS		100

struct buf mock_bufs[MAX_TEST_BUFS];

void init_bufcache(struct bufcache *cache, device_t dev, int block_size)
{
	cache->dev = dev;
	cache->flags = 0;
	cache->block_size = block_size;
	cache->num_entries = MAX_TEST_BUFS;
	for (int i = 0; i < MAX_TEST_BUFS; i++) {
		_queue_node_init(&mock_bufs[i].node);
		mock_bufs[i].refcount = 0;
		mock_bufs[i].flags = 0;
		mock_bufs[i].num = i;
		mock_bufs[i].block = malloc(block_size);
	}
}

void free_bufcache(__unused struct bufcache *cache)
{
	log_info("free_bufcache called\n");
	for (int i = 0; i < MAX_TEST_BUFS; i++) {
		free(mock_bufs[i].block);
	}
}

void sync_bufcache(__unused struct bufcache *cache)
{
	log_info("sync_bufcache called\n");
}

int get_buf(__unused struct bufcache *cache, block_t num, struct buf **result)
{
	if (num > MAX_TEST_BUFS) {
		log_error("error: invalid block number %d\n", num);
		return -EAGAIN;
	}

	mock_bufs[num].refcount += 1;
	*result = &mock_bufs[num];
	return 0;
}

int unref_buf(struct buf *buf, __unused short dirty)
{
	if (--buf->refcount == 0) {
		log_info("would write back block %d\n", buf->num);
	} else if (buf->refcount < 0) {
		log_error("error: double free for block %d\n", buf->num);
		assert(buf->refcount == 0);
	}
	return 0;
}

void mark_buf_dirty(struct buf *buf)
{
	buf->flags |= BF_DIRTY;
}

