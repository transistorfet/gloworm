
#include <stddef.h>
#include <string.h>

#include <kernel/printk.h>
#include <kernel/drivers.h>
#include <kernel/mm/kmalloc.h>
#include <kernel/fs/bufcache.h>
#include <kernel/utils/queue.h>
#include <kernel/utils/iovec.h>


#define BUFCACHE_MAX		100


static inline struct buf *_find_free_entry(struct bufcache *cache);
static int _load_block(struct bufcache *cache, block_t num, struct buf **result);
static inline struct buf *_create_entry(struct bufcache *cache);
static inline int _read_entry(struct bufcache *cache, struct buf *entry);
static inline int _write_entry(struct bufcache *cache, struct buf *entry);

void init_bufcache(struct bufcache *cache, device_t dev, int block_size)
{
	cache->dev = dev;
	cache->flags = 0;
	cache->block_size = block_size;
	cache->num_entries = 0;
	_queue_init(&cache->blocks);
}

void free_bufcache(struct bufcache *cache)
{
	struct buf *cur, *next;

	for (cur = (struct buf *) cache->blocks.head; cur; cur = next) {
		next = (struct buf *) cur->node.next;
		kmfree(cur->block);
		kmfree(cur);
	}

	// Ensure it won't be used after being freed
	_queue_init(&cache->blocks);
}

void sync_bufcache(struct bufcache *cache)
{
	struct buf *cur;

	for (cur = (struct buf *) cache->blocks.head; cur; cur = (struct buf *) cur->node.next) {
		_write_entry(cache, cur);
	}
}

int get_buf(struct bufcache *cache, block_t num, struct buf **result)
{
	struct buf *cur;

	for (cur = _queue_head(&cache->blocks); cur; cur = _queue_next(&cur->node)) {
		if (cur->num == num) {
			cur->refcount++;

			// Move to the front of the cache list
			_queue_remove(&cache->blocks, &cur->node);
			_queue_insert(&cache->blocks, &cur->node);
			*result = cur;
			return 0;
		}
	}

	return _load_block(cache, num, result);
}

int unref_buf(struct buf *buf, short dirty)
{
	if (dirty) {
		mark_buf_dirty(buf);
	}

	buf->refcount -= 1;
	if (buf->refcount == 0) {
		// TODO we actually maybe don't want to write until this entry is recycled, or else any bit changes will require an immediate writeback
		//_write_entry(cache->dev, buf);
	} else if (buf->refcount < 0) {
		buf->refcount = 0;
		log_warning("warning: possible double free for block %d\n", buf->num);
	}
	return 0;
}

void mark_buf_dirty(struct buf *buf)
{
	buf->flags |= BF_DIRTY;
}

static int _load_block(struct bufcache *cache, block_t num, struct buf **result)
{
	int error;
	struct buf *entry;

	// TODO why is this here?
	if (!cache->dev) {
		log_error("bufcache: device is set to %s%d\n", get_driver_name(cache->dev), DEVMINOR(cache->dev));
		return -ENODEV;
	}

	entry = _find_free_entry(cache);
	if (!entry) {
		return -ENOMEM;
	}

	entry->refcount = 1;
	entry->num = num;
	entry->flags = 0;

	error = _read_entry(cache, entry);
	if (error < 0) {
		entry->refcount = 0;
		return error;
	}

	*result = entry;
	return 0;
}

static inline struct buf *_find_free_entry(struct bufcache *cache)
{
	struct buf *last;

	// Recycle the last used entry
	for (last = _queue_tail(&cache->blocks); last && last->refcount > 0; last = _queue_prev(&last->node)) {}

	if (cache->num_entries < BUFCACHE_MAX) {
		// We haven't reached the limit, so create a new entry instead
		last = _create_entry(cache);
		if (!last) {
			return NULL;
		}
	} else if (!last) {
		panic("Error: ran out of bufcache entries\n");
		return NULL;
	}

	if (last->num != 0 && last->block) {
		log_trace("recycling cached block %d\n", last->num);
		_write_entry(cache, last);
	}
	_queue_remove(&cache->blocks, &last->node);
	_queue_insert(&cache->blocks, &last->node);
	return last;
}

static inline struct buf *_create_entry(struct bufcache *cache)
{
	void *block;
	struct buf *buf;

	buf = kmalloc(sizeof(struct buf));
	if (!buf) {
		return NULL;
	}
	block = kzalloc(cache->block_size);
	if (!block) {
		return NULL;
	}
	_queue_node_init(&buf->node);
	buf->refcount = 0;
	buf->flags = 0;
	buf->num = 0;
	buf->block = block;
	_queue_insert(&cache->blocks, &buf->node);
	cache->num_entries += 1;
	return buf;
}

static inline int _read_entry(struct bufcache *cache, struct buf *entry)
{
	struct kvec kvec;
	struct iovec_iter iter;

	//printk("READING %x: %x <- %x x %x\n", entry->dev, entry->block, (entry->num * cache->block_size), cache->block_size);
	iovec_iter_init_simple_kvec(&iter, &kvec, entry->block, cache->block_size);
	ssize_t result = dev_read(cache->dev, (entry->num * cache->block_size), &iter);
	if (result < 0) {
		return result;
	} else if (result != cache->block_size) {
		log_debug("bufcache: expected %d bytes but only read %d\n", cache->block_size, result);
		return -1;
	}
	return 0;
}

static inline int _write_entry(struct bufcache *cache, struct buf *entry)
{
	struct kvec kvec;
	struct iovec_iter iter;

	if (!(entry->flags & BF_DIRTY)) {
		return 0;
	}

	if (cache->flags & BC_GF_DBG_NOWRITE) {
		log_warning("bufcache: would have written %s%d block %d\n", get_driver_name(cache->dev), DEVMINOR(cache->dev), entry->num);
		return 0;
	}

	//printk("WRITING %x: %x <- %x x %x\n", entry->dev, (entry->num * cache->block_size), entry->block, cache->block_size);
	iovec_iter_init_simple_kvec(&iter, &kvec, entry->block, cache->block_size);
	ssize_t result = dev_write(cache->dev, (entry->num * cache->block_size), &iter);
	if (result < 0) {
		return result;
	} else if (result != cache->block_size) {
		log_debug("bufcache: expected %d bytes but only wrote %d\n", cache->block_size, result);
		return -1;
	}
	entry->flags &= ~BF_DIRTY;
	return 1;
}

