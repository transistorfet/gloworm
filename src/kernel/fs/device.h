
#ifndef _SRC_KERNEL_FS_DEVICE_H
#define _SRC_KERNEL_FS_DEVICE_H

#include <kernel/drivers.h>
#include <kernel/fs/vfs.h>

extern struct vfile_ops device_vfile_ops;

int device_ops_open(struct vfile *file, int flags);
int device_ops_close(struct vfile *file);
ssize_t device_ops_read(struct vfile *file, struct iovec_iter *iter);
ssize_t device_ops_write(struct vfile *file, struct iovec_iter *iter);
int device_ops_ioctl(struct vfile *file, unsigned int request, struct iovec_iter *iter, uid_t uid);
int device_ops_poll(struct vfile *file, int events);
off_t device_ops_seek(struct vfile *file, off_t position, int whence);

#endif
