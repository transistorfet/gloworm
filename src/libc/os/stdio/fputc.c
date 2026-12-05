
#include <stdio.h>
#include "file.h"
#include <unistd.h>

int fputc(int ch, FILE *stream)
{
	// TODO this is unbuffered atm
	unsigned char c = (unsigned char) ch;
	const int error = write(stream->fd, &c, 1);
	if (error < 0) {
		return EOF;
	}
	return (int) c;
}

