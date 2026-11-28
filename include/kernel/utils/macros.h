
#ifndef _KERNEL_UTILS_MACROS_H
#define _KERNEL_UTILS_MACROS_H

#include <sys/param.h>

#define align_up(value, size)		(((value) + ((typeof(value)) (size) - 1)) & ~((typeof(value)) (size) - 1))
#define align_down(value, size)		((value) & ~((typeof(value)) (size) - 1))
#define align_remainder(value, size)	((value) & ((typeof(value)) (size) - 1))

#define container_of(ttype, item, member)	\
	((ttype *) (((char *) (item)) - offsetof(ttype, member)))

#define roundup_next_pow2(value)		\
	(1 << (32 - __builtin_clz((value) - 1)))

#endif

