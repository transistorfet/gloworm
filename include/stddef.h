
#ifndef STDDEF_H
#define STDDEF_H

#define NULL	0

#define offsetof(type, member)	\
	((size_t) &(((type *) NULL)->member))


#if __SIZEOF_POINTER__ == __SIZEOF_INT__

typedef signed int ssize_t;
typedef unsigned int size_t;

#elif __SIZEOF_POINTER__ == __SIZEOF_LONG__

typedef signed long ssize_t;
typedef unsigned long size_t;

#endif

#endif

