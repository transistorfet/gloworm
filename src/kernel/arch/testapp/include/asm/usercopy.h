
#ifndef _ARCH_TESTAPP_ASM_USERCOPY_H
#define _ARCH_TESTAPP_ASM_USERCOPY_H

#include <stdint.h>
#include <string.h>

#include <kconfig.h>
#include <kernel/utils/usercopy.h>


static inline uint8_t get_user_uint8(const void __user *src)
{
	return *((uint8_t *) src);
}

static inline void put_user_uint8(void __user *dest, uint8_t value)
{
	*((uint8_t *) dest) = value;
}

static inline uintptr_t get_user_uintptr(const void __user *src)
{
	return *((uintptr_t *) src);
}

static inline void put_user_uintptr(void __user *dest, uintptr_t value)
{
	*((uintptr_t *) dest) = value;
}

static inline size_t memcpy_from_user(void *dest, const void __user *src, size_t n)
{
	memcpy(dest, src, n);
	return n;
}

static inline size_t memcpy_to_user(void __user *dest, const void *src, size_t n)
{
	memcpy(dest, src, n);
	return n;
}

static inline size_t strncpy_from_user(char *dest, const char __user *src, size_t max)
{
	int size;

	strncpy(dest, src, max);
	size = strnlen(dest, max);
	if (size == max) {
		dest[max - 1] = '\0';
	}
	return size;
}

static inline size_t strncpy_to_user(char __user *dest, const char *src, size_t max)
{
	int size;

	strncpy(dest, src, max);
	size = strnlen(dest, max);
	if (size == max) {
		dest[max - 1] = '\0';
	}
	return size;
}

#endif

