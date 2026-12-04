
#include <kernel/utils/iovec.h>

static inline int iovec_iter_advance_kvec(struct iovec_iter *iter, size_t advance)
{
	iter->seg_offset += advance;
	while (iter->cur_seg < iter->num_segs - 1 && iter->seg_offset > iter->kvec.segs[iter->cur_seg].bytes) {
		iter->seg_start += iter->kvec.segs[iter->cur_seg].bytes;
		iter->seg_offset -= iter->kvec.segs[iter->cur_seg].bytes;
		iter->cur_seg += 1;
	}
	return 0;
}

ssize_t memcpy_into_kvec(struct kvec *kvec, int num_segs, size_t seg_offset, const void *src, size_t nbytes)
{
	int cur_seg = 0;
	char *dest_buf;
	size_t buf_size;
	size_t chunk_size;
	size_t src_index = 0;

	while (1) {
		if (seg_offset >= kvec[cur_seg].bytes) {
			if (cur_seg + 1 >= num_segs) {
				break;
			}
			cur_seg += 1;
			seg_offset = 0;
		}

		dest_buf = (char *) kvec[cur_seg].buf;
		buf_size = kvec[cur_seg].bytes;

		chunk_size = (nbytes - src_index < buf_size - seg_offset) ? nbytes - src_index : buf_size - seg_offset;
		memcpy(&dest_buf[seg_offset], &((char *) src)[src_index], chunk_size);
		seg_offset += chunk_size;

		src_index += chunk_size;
		if (src_index >= nbytes) {
			return src_index;
		}
	}
	return src_index;
}

ssize_t memcpy_out_of_kvec(struct kvec *kvec, int num_segs, size_t seg_offset, void *dest, size_t nbytes)
{
	int cur_seg = 0;
	char *src_buf;
	size_t buf_size;
	size_t chunk_size;
	size_t dest_index = 0;

	while (1) {
		if (seg_offset >= kvec[cur_seg].bytes) {
			if (cur_seg + 1 >= num_segs) {
				break;
			}
			seg_offset = 0;
			cur_seg += 1;
		}

		src_buf = (char *) kvec[cur_seg].buf;
		buf_size = kvec[cur_seg].bytes;

		chunk_size = (nbytes - dest_index < buf_size - seg_offset) ? nbytes - dest_index : buf_size - seg_offset;
		memcpy(&((char *) dest)[dest_index], &src_buf[seg_offset], chunk_size);
		seg_offset += chunk_size;

		dest_index += chunk_size;
		if (dest_index >= nbytes) {
			return dest_index;
		}
	}
	return dest_index;
}

ssize_t strncpy_into_kvec(struct kvec *kvec, int num_segs, size_t seg_offset, const char *src, size_t max)
{
	int cur_seg = 0;
	char *dest_buf;
	size_t buf_size;
	size_t src_index = 0;

	while (cur_seg < num_segs) {
		dest_buf = (char *) kvec[cur_seg].buf;
		buf_size = kvec[cur_seg].bytes;

		for (; 1; seg_offset++, src_index++) {
			if (seg_offset >= buf_size) {
				seg_offset = 0;
				cur_seg += 1;
				break;
			}

			if (src_index >= max) {
				dest_buf[seg_offset] = '\0';
				return src_index;
			}

			dest_buf[seg_offset] = src[src_index];

			if (src[src_index] == '\0') {
				return src_index;
			}
		}
	}
	kvec[num_segs - 1].buf[kvec[num_segs - 1].bytes - 1] = '\0';
	return src_index;
}

ssize_t strncpy_out_of_kvec(struct kvec *kvec, int num_segs, size_t seg_offset, char *dest, size_t max)
{
	int cur_seg = 0;
	char *src_buf;
	size_t buf_size;
	size_t dest_index = 0;

	while (cur_seg < num_segs) {
		src_buf = (char *) kvec[cur_seg].buf;
		buf_size = kvec[cur_seg].bytes;

		for (; 1; seg_offset++, dest_index++) {
			if (seg_offset >= buf_size) {
				seg_offset = 0;
				cur_seg += 1;
				break;
			}

			if (dest_index >= max) {
				dest[dest_index - 1] = '\0';
				return dest_index;
			}

			dest[dest_index] = src_buf[seg_offset];

			if (dest[dest_index] == '\0') {
				return dest_index;
			}
		}
	}
	kvec[num_segs - 1].buf[kvec[num_segs - 1].bytes - 1] = '\0';
	return dest_index;
}

ssize_t memcpy_into_iter(struct iovec_iter *iter, const void *buf, size_t nbytes)
{
	int bytes;

	bytes = (nbytes < iter->length - iter->seg_start - iter->seg_offset) ? nbytes : iter->length - iter->seg_start - iter->seg_offset;
	switch (iter->type) {
		case ITER_USER_BUF: {
			memcpy_to_user(&iter->user_buf.buf[iter->seg_offset], buf, bytes);
			iter->seg_offset += bytes;
			return bytes;
		}
		case ITER_KVEC: {
			bytes = memcpy_into_kvec(&iter->kvec.segs[iter->cur_seg], iter->num_segs - iter->cur_seg, iter->seg_offset, buf, bytes);
			if (bytes > 0) {
				iovec_iter_advance(iter, bytes);
			}
			return bytes;
		}
		default: {
			log_debug("attempting to write into an invalid iovec iter: %d\n", iter->type);
			return -EINVAL;
		}
	}
}

ssize_t memcpy_out_of_iter(struct iovec_iter *iter, void *buf, size_t nbytes)
{
	int bytes;

	bytes = (nbytes < iter->length - iter->seg_start - iter->seg_offset) ? nbytes : iter->length - iter->seg_start - iter->seg_offset;
	switch (iter->type) {
		case ITER_USER_BUF: {
			memcpy_from_user(buf, &iter->user_buf.buf[iter->seg_offset], bytes);
			iter->seg_offset += bytes;
			return bytes;
		}
		case ITER_KVEC: {
			bytes = memcpy_out_of_kvec(&iter->kvec.segs[iter->cur_seg], iter->num_segs - iter->cur_seg, iter->seg_offset, buf, bytes);
			if (bytes > 0) {
				iovec_iter_advance_kvec(iter, bytes);
			}
			return bytes;
		}
		default: {
			log_debug("attempting to write into an invalid iovec iter: %d\n", iter->type);
			return -EINVAL;
		}
	}
}

int iovec_iter_advance(struct iovec_iter *iter, size_t advance)
{
	switch (iter->type) {
		case ITER_USER_BUF: {
			iter->seg_offset += advance;
			if (iter->seg_offset > iter->length) {
				iter->seg_offset = iter->length;
			}
			return 0;
		}
		case ITER_KVEC: {
			return iovec_iter_advance_kvec(iter, advance);
		}
		default: {
			log_debug("attempting to write into an invalid iovec iter: %d\n", iter->type);
			return -EINVAL;
		}
	}
}

int iovec_iter_rewind(struct iovec_iter *iter, size_t rewind)
{
	switch (iter->type) {
		case ITER_USER_BUF: {
			if (iter->seg_offset < rewind) {
				iter->seg_offset = 0;
			} else {
				iter->seg_offset -= rewind;
			}
			return 0;
		}
		case ITER_KVEC: {
			if (iter->seg_start + iter->seg_offset < rewind) {
				iter->cur_seg = 0;
				iter->seg_start = 0;
				iter->seg_offset = 0;
			} else {
				size_t offset = iter->seg_start + iter->seg_offset - rewind;
				while (iter->cur_seg > 0 && offset < iter->seg_start) {
					iter->cur_seg -= 1;
					iter->seg_start -= iter->kvec.segs[iter->cur_seg].bytes;
				}
				iter->seg_offset = offset - iter->seg_start;
			}
			return 0;
		}
		default: {
			log_debug("attempting to write into an invalid iovec iter: %d\n", iter->type);
			return -EINVAL;
		}
	}
}

int iovec_iter_push_back(struct iovec_iter *iter, void *value, size_t size)
{
	int error;
	int cur_seg;
	size_t seg_start;
	size_t seg_offset;

	error = iovec_iter_rewind(iter, size);
	if (error < 0) {
		return error;
	}

	cur_seg = iter->cur_seg;
	seg_start = iter->seg_start;
	seg_offset = iter->seg_offset;

	memcpy_into_iter(iter, value, size);

	iter->cur_seg = cur_seg;
	iter->seg_start = seg_start;
	iter->seg_offset = seg_offset;
	return 0;
}

