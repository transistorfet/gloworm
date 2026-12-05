
#ifndef STDINT_H
#define STDINT_H

#if __SIZEOF_INT__ == 4

typedef signed char int8_t;
typedef signed short int16_t;
typedef signed int int32_t;
typedef signed long long int64_t;

typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long long uint64_t;

#elif __SIZEOF_INT__ == 4 && __SIZEOF_LONG__ == 8

typedef signed char int8_t;
typedef signed short int16_t;
typedef signed int int32_t;
typedef signed long long int64_t;

typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;

#elif __SIZEOF_INT__ == 2 && __SIZEOF_LONG__ == 4

typedef signed char int8_t;
typedef signed int int16_t;
typedef signed long int32_t;
typedef signed long long int64_t;

typedef unsigned char uint8_t;
typedef unsigned int uint16_t;
typedef unsigned long uint32_t;
typedef unsigned long long uint64_t;

#endif


typedef signed long intptr_t;
typedef unsigned long uintptr_t;


# define INT8_MIN		(__INT8_MIN__)
# define INT16_MIN		(__INT16_MIN__)
# define INT32_MIN		(__INT32_MIN__)
# define INT64_MIN		(__INT64_MIN__)

# define INT8_MAX		(__INT8_MAX__)
# define INT16_MAX		(__INT16_MAX__)
# define INT32_MAX		(__INT32_MAX__)
# define INT64_MAX		(__INT64_MAX__)

# define UINT8_MAX		(__UINT8_MAX__)
# define UINT16_MAX		(__UINT16_MAX__)
# define UINT32_MAX		(__UINT32_MAX__)
# define UINT64_MAX		(__UINT64_MAX__)

#endif

