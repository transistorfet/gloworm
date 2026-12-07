
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int puts(const char *str)
{
	const int error = write(STDIN_FILENO, str, strlen(str));
	if (error < 0) {
		return error;
	}
	return write(STDIN_FILENO, "\n", 1);
}

