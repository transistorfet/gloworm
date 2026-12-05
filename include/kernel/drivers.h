
#ifndef _KERNEL_DRIVERS_H
#define _KERNEL_DRIVERS_H

#include <stddef.h>
#include <sys/types.h>

struct iovec_iter;

#define DEVMAJOR_TTY68681	1
#define DEVMAJOR_TTY		2
#define DEVMAJOR_MEM		3
#define DEVMAJOR_ATA		4
#define DEVMAJOR_SPECIAL	5

#define DEVNUM(major, minor)	(((device_t) (major)) << 8 | ((device_t) (minor)))
#define DEVMAJOR(dev)		((devmajor_t) ((dev) >> 8))
#define DEVMINOR(dev)		((devminor_t) ((dev) & 0xFF))

typedef unsigned short device_t;
typedef unsigned char devmajor_t;
typedef unsigned char devminor_t;

struct driver {
	const char *name;
	int (*init)();
	int (*open)(devminor_t minor, int mode);
	int (*close)(devminor_t minor);
	ssize_t (*read)(devminor_t minor, off_t offset, struct iovec_iter *iter);
	ssize_t (*write)(devminor_t minor, off_t offset, struct iovec_iter *iter);
	int (*ioctl)(devminor_t minor, unsigned int request, struct iovec_iter *iter, uid_t uid);
	int (*poll)(devminor_t minor, int events);
	off_t (*seek)(devminor_t minor, off_t position, int whence, off_t offset);
};


void init_drivers(void);
int register_driver(devmajor_t major, struct driver *driver);
struct driver *get_driver(devmajor_t major);

int dev_open(device_t dev, int access);
int dev_close(device_t dev);
ssize_t dev_read(device_t dev, off_t offset, struct iovec_iter *iter);
ssize_t dev_write(device_t dev, off_t offset, struct iovec_iter *iter);
int dev_ioctl(device_t dev, unsigned int request, struct iovec_iter *iter, uid_t uid);
int dev_poll(device_t dev, int events);
off_t dev_seek(device_t dev, off_t position, int whence, off_t offset);

static inline const char *get_driver_name(device_t dev)
{
	const struct driver *drv = get_driver(DEVMAJOR(dev));
	return drv ? drv->name : "unknown";
}

#endif
