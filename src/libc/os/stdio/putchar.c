 
#include <stdio.h>
#include <unistd.h>

int putchar(int ch)
{
	unsigned char c = (char) ch;
	const int error = write(STDOUT_FILENO, &c, 1);
	if (error < 0) {
		return EOF;
	}
	return (int) ch;
}

