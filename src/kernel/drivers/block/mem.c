
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <attributes.h>

#include <kconfig.h>

#include <sys/stat.h>
#include <kernel/printk.h>
#include <kernel/drivers.h>
#include <kernel/fs/vfs.h>
#include <kernel/utils/iovec.h>

// Address calculations
extern const void __kernel_end;
#if defined(CONFIG_MEM_LAYOUT_AUTO)
#define MEMDISK0_START	((physical_address_t) &__kernel_end)
#else
#define MEMDISK0_START	CONFIG_MEMDISK0_START
#endif


// Driver Definition
int mem_init(void);
int mem_open(devminor_t minor, int access);
int mem_close(devminor_t minor);
ssize_t mem_read(devminor_t minor, off_t offset, struct iovec_iter *iter);
ssize_t mem_write(devminor_t minor, off_t offset, struct iovec_iter *iter);
int mem_ioctl(devminor_t minor, unsigned int request, struct iovec_iter *iter, uid_t uid);
int mem_poll(devminor_t minor, int events);
off_t mem_seek(devminor_t minor, off_t position, int whence, off_t offset);


struct driver mem_driver = {
	"mem",
	mem_init,
	mem_open,
	mem_close,
	mem_read,
	mem_write,
	mem_ioctl,
	mem_poll,
	mem_seek,
};

struct mem_geometry {
	physical_address_t base;
	size_t size;
};

#define MAX_DEVICES 1
static int num_devices = 0;
static struct mem_geometry devices[MAX_DEVICES];

int mem_add_geometry(physical_address_t base, size_t size)
{
	if (num_devices >= MAX_DEVICES) {
		log_error("%s: exceeded maximum number of disk devices\n", mem_driver.name);
		return -EINVAL;
	}

	devices[num_devices].base = base;
	devices[num_devices].size = size;
	num_devices++;

	return 0;
}

int mem_init(void)
{
	int error;

	num_devices = 0;

	error = mem_add_geometry(MEMDISK0_START, CONFIG_MEMDISK0_SIZE);
	if (error < 0) {
		return error;
	}

	error = register_driver(DEVMAJOR_MEM, &mem_driver);
	if (error < 0) {
		return error;
	}

	for (short i = 0; i < num_devices; i++) {
		log_notice("mem%d: ram disk of %d bytes @ %#p\n", i, devices[i].size, devices[i].base);
	}
	return 0;
}

int mem_open(devminor_t minor, __unused int access)
{
	if (minor >= num_devices) {
		return -ENXIO;
	}
	return 0;
}

int mem_close(devminor_t minor)
{
	if (minor >= num_devices) {
		return -ENXIO;
	}
	return 0;
}

ssize_t mem_read(devminor_t minor, off_t offset, struct iovec_iter *iter)
{
	if (minor >= num_devices) {
		return -ENXIO;
	}
	size_t size = iovec_iter_remaining(iter);
	struct mem_geometry *geo = &devices[minor];

	if ((size_t) offset > geo->size) {
		return -EINVAL;
	}
	if ((size_t) offset + size > geo->size) {
		size = geo->size - (size_t) offset;
	}
	memcpy_into_iter(iter, ((uint8_t*) geo->base) + (size_t) offset, size);
	return size;
}

ssize_t mem_write(devminor_t minor, off_t offset, struct iovec_iter *iter)
{
	if (minor >= num_devices) {
		return -ENXIO;
	}
	size_t size = iovec_iter_remaining(iter);
	struct mem_geometry *geo = &devices[minor];

	if ((size_t) offset > geo->size) {
		return -EINVAL;
	}
	if ((size_t) offset + size > geo->size) {
		size = geo->size - (size_t) offset;
	}
	memcpy_out_of_iter(iter, ((uint8_t*) geo->base) + (size_t) offset, size);
	return size;
}

int mem_ioctl(devminor_t minor, __unused unsigned int request, __unused struct iovec_iter *iter, __unused uid_t uid)
{
	if (minor >= num_devices) {
		return -ENXIO;
	}
	return -EINVAL;
}

int mem_poll(__unused devminor_t minor, int events)
{
	return events & (VFS_POLL_READ | VFS_POLL_WRITE);
}

off_t mem_seek(devminor_t minor, off_t position, int whence, off_t offset)
{
	if (minor >= num_devices) {
		return -ENXIO;
	}
	struct mem_geometry *geo = &devices[minor];

	switch (whence) {
		case SEEK_SET:
			break;
		case SEEK_CUR:
			position = offset + position;
			break;
		case SEEK_END:
			position = geo->size + position;
			break;
		default:
			return -EINVAL;
	}

	if (position > (off_t) geo->size) {
		position = (off_t) geo->size;
	}
	return position;
}

