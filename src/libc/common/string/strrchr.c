
#include <string.h>

char *strrchr(const char *str, int ch)
{
	const char *pos = NULL;

	for (; *str; str++) {
		if (*str == ch) {
			pos = str;
		}
	}
	return (char *) pos;
}


