
#ifndef _SRC_KERNEL_FS_EXT2_DIR_H
#define _SRC_KERNEL_FS_EXT2_DIR_H

#include <endian.h>
#include <kernel/fs/vfs.h>

#include "ext2.h"
#include "inodes.h"
#include "blocks.h"


void dir_set_filetype(struct ext2_dirent *dir, short mode)
{
	if (S_ISREG(mode)) {
		dir->filetype = EXT2_FT_REG_FILE;
	} else if (S_ISDIR(mode)) {
		dir->filetype = EXT2_FT_DIR;
	} else if (S_ISCHR(mode)) {
		dir->filetype = EXT2_FT_CHRDEV;
	} else if (S_ISBLK(mode)) {
		dir->filetype = EXT2_FT_BLKDEV;
	} else if (S_ISFIFO(mode)) {
		dir->filetype = EXT2_FT_FIFO;
	} else if (S_ISSOCK(mode)) {
		dir->filetype = EXT2_FT_SOCK;
	} else {
		dir->filetype = EXT2_FT_UNKNOWN;
	}
}

static int dir_setup(struct vnode *vnode, struct vnode *parent)
{
	int error;
	char *data;
	ext2_block_t block;
	struct buf *buf;
	struct ext2_dirent *current_entry;

	if (!parent) {
		parent = vnode->mp->root_node;
	}

	error = ext2_alloc_block(vnode->mp, &block);
	if (error < 0) {
		return error;
	}
	error = get_buf(&vnode->mp->bufcache, block, &buf);
	if (error < 0) {
		return error;
	}
	data = buf->block;

	const uint16_t dot_entry_len = sizeof(struct ext2_dirent) + 4;
	current_entry = (struct ext2_dirent *) data;
	current_entry->inode = htole32((ext2_inode_t) vnode->ino);
	current_entry->filetype = EXT2_FT_DIR;
	current_entry->entry_len = htole16(dot_entry_len);
	current_entry->name_len = 1;
	memcpy(EXT2_DIRENT_FILENAME(current_entry), ".", current_entry->name_len);

	current_entry = (struct ext2_dirent *) &data[dot_entry_len];
	current_entry->inode = htole32(parent->ino);
	current_entry->filetype = EXT2_FT_DIR;
	current_entry->entry_len = htole16((uint16_t) (vnode->mp->block_size - dot_entry_len));
	current_entry->name_len = 2;
	memcpy(EXT2_DIRENT_FILENAME(current_entry), "..", current_entry->name_len);

	unref_buf(buf, BF_DIRTY);

	// Increment the link count for the parent directory
	parent->nlinks += 1;
	mark_vnode_dirty(parent);

	EXT2_DATA(vnode).blocks[0] = htole32(block);
	// Set the initial directory size, which is always one whole block
	vnode->size = vnode->mp->block_size;
	mark_vnode_dirty(vnode);

	return 0;
}

static int dir_is_empty(struct vnode *vnode)
{
	int error;
	char *data;
	ext2_block_t block;
	struct buf *buf;
	struct ext2_dirent *current_entry;
	const int block_size = vnode->mp->block_size;

	for (ext2_block_t znum = 0; 1; znum++) {
		error = block_lookup(vnode, znum, EXT2_AF_LOOKUP_BLOCK, &block);
		if (error < 0) {
			return error;
		} else if (error == EXT2_NOT_FOUND) {
			break;
		}

		error = get_buf(&vnode->mp->bufcache, block, &buf);
		if (error < 0) {
			return error;
		}

		data = buf->block;
		for (int i = 0; i < block_size; i += le16toh(current_entry->entry_len)) {
			current_entry = (struct ext2_dirent *) &data[i];
			if (current_entry->inode
			    && !(current_entry->name_len == 1 && !strcmp(EXT2_DIRENT_FILENAME(current_entry), "."))
			    && !(current_entry->name_len == 2 && !strcmp(EXT2_DIRENT_FILENAME(current_entry), ".."))) {
				unref_buf(buf, 0);
				return 0;
			}
		}
		unref_buf(buf, 0);
	}
	return 1;
}

static int dir_find_entry_by_name(struct vnode *dir, const char *filename, char create, struct buf **result_buf, struct ext2_dirent **result_entry)
{
	int error;
	char *data;
	ext2_block_t block;
	struct buf *buf;
	struct ext2_dirent *current_entry;
	const int block_size = dir->mp->block_size;
	const uint8_t filename_len = (uint8_t) strnlen(filename, 0xFF);

	for (ext2_block_t znum = 0; 1; znum++) {
		error = block_lookup(dir, znum, create, &block);
		if (error < 0) {
			return error;
		} else if (error == EXT2_NOT_FOUND) {
			break;
		}

		error = get_buf(&dir->mp->bufcache, block, &buf);
		if (error < 0) {
			return error;
		}
		data = buf->block;
		for (int i = 0; i < block_size; i += le16toh(current_entry->entry_len)) {
			current_entry = (struct ext2_dirent *) &data[i];
			if (current_entry->inode && filename_len == current_entry->name_len && !memcmp(filename, EXT2_DIRENT_FILENAME(current_entry), current_entry->name_len)) {
				*result_buf = buf;
				*result_entry = current_entry;
				return 0;
			}
		}
		unref_buf(buf, 0);
	}
	return ENOSPC;
}

static int dir_find_empty_entry(struct vnode *dir, uint16_t filename_len, struct buf **result_buf, struct ext2_dirent **result_entry)
{
	int error;
	char *data;
	ext2_block_t block;
	struct buf *buf;
	struct ext2_dirent *current_entry;
	const int block_size = dir->mp->block_size;
	const uint16_t new_entry_len = (uint16_t) align_up(sizeof(struct ext2_dirent) + filename_len, 4);

	for (ext2_block_t znum = 0; 1; znum++) {
		error = block_lookup(dir, znum, EXT2_AF_CREATE_BLOCK, &block);
		if (error < 0) {
			return error;
		} else if (error == EXT2_NOT_FOUND) {
			break;
		}

		error = get_buf(&dir->mp->bufcache, block, &buf);
		if (error < 0) {
			return error;
		}
		data = buf->block;
		for (int i = 0; i < block_size; i += le16toh(current_entry->entry_len)) {
			current_entry = (struct ext2_dirent *) &data[i];
			if (current_entry->entry_len == 0) {
				// A new block was created (initialized to 0s) so set the size
				current_entry->entry_len = htole16((uint16_t) block_size);

				if (dir->size < i) {
					dir->size = i;
					mark_vnode_dirty(dir);
				}
			}

			if (current_entry->inode == 0 && current_entry->entry_len >= new_entry_len) {
				*result_buf = buf;
				*result_entry = current_entry;
				return 0;
			}

			const uint16_t entry_len = le16toh(current_entry->entry_len);
			const uint16_t entry_min_len = align_up(sizeof(struct ext2_dirent) + current_entry->name_len, 4);
			if (entry_len >= entry_min_len + new_entry_len) {
				// Split the directory entry in two
				current_entry->entry_len = htole16(entry_min_len);
				current_entry = (struct ext2_dirent *) &data[i + entry_min_len];
				current_entry->entry_len = htole16(entry_len - entry_min_len);

				*result_buf = buf;
				*result_entry = current_entry;
				return 0;
			}
		}
		unref_buf(buf, 0);
	}
	return ENOSPC;
}

static int dir_alloc_entry(struct vnode *vnode, const char *filename, struct buf **result_buf, struct ext2_dirent **result_entry)
{
	int error;
	char *entry_filename;
	const uint8_t filename_len = (uint8_t) strnlen(filename, 0xFF);

	error = dir_find_empty_entry(vnode, filename_len, result_buf, result_entry);
	if (error < 0) {
		return error;
	}

	entry_filename = EXT2_DIRENT_FILENAME(*result_entry);
	memcpy(entry_filename, filename, filename_len);
	entry_filename[filename_len] = '\0';
	(*result_entry)->name_len = filename_len;

	return 0;
}

static int dir_free_entry(struct vnode *parent, struct vnode *vnode, const char *filename)
{
	int error;
	char *data;
	ext2_block_t block;
	struct buf *buf;
	struct ext2_dirent *cur, *prev;
	const int block_size = parent->mp->block_size;
	const uint8_t filename_len = (uint8_t) strnlen(filename, 0xFF);

	for (ext2_block_t znum = 0; 1 == EXT2_FOUND; znum++) {
		error = block_lookup(parent, znum, EXT2_AF_LOOKUP_BLOCK, &block);
		if (error < 0) {
			return error;
		} else if (error == EXT2_NOT_FOUND) {
			break;
		}

		error = get_buf(&parent->mp->bufcache, block, &buf);
		if (error < 0) {
			return error;
		}
		data = buf->block;
		prev = NULL;
		for (int i = 0; i < block_size; i += le16toh(cur->entry_len)) {
			cur = (struct ext2_dirent *) &data[i];
			if (cur->inode && filename_len == cur->name_len && !memcmp(filename, EXT2_DIRENT_FILENAME(cur), cur->name_len)) {
				cur->inode = 0;
				if (prev) {
					// If there's a previous entry, merge the deleted entry into that one
					prev->entry_len += cur->entry_len;
				}
				unref_buf(buf, BF_DIRTY);

				if (S_ISDIR(vnode->mode)) {
					parent->nlinks -= 1;
					mark_vnode_dirty(parent);
				}
				return 0;
			}
			prev = cur;
		}
		unref_buf(buf, 0);
	}
	return ENOENT;
}

#endif
