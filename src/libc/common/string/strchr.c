
#include <string.h>

char *strchr(const char *str, int ch)
{
	for (; *str; str++) {
		if (*str == ch) {
			return (char *) str;
		}
	}
	return NULL;
}

