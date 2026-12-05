 
#include <stdio.h>
#include <unistd.h>
#include <sys/syscall.h>

int getchar(void)
{
	unsigned char ch;
	const int error = read(STDIN_FILENO, &ch, 1);
	if (error < 0) {
		return EOF;
	}
	return (int) ch;
}

