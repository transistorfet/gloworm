
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <attributes.h>


extern char *itoa_padded(unsigned int num, char *buffer, int radix, char width, char zeropad, char is_signed);

int vsnprintf(char *buffer, size_t n, const char *fmt, va_list args)
{
	size_t len;
	size_t i = 0;

	for (size_t j = 0; i < n - 1 && fmt[j] != '\0'; j++) {
		if (fmt[j] == '%') {
			char type;
			char width = 0;
			char zeropad = 0;
			char numprefix = 0;
			char length = sizeof(unsigned int);

			// Should it be zero padding or spaces
			if (fmt[j + 1] == '0') {
				zeropad = 1;
				j += 1;
			} else if (fmt[j + 1] == '#') {
				numprefix = 1;
				j += 1;
			}

			// Parse the width to pad the data to
			if (isdigit(fmt[j + 1])) {
				char *endptr;
				width = (char) strtol(&fmt[j + 1], &endptr, 10);
				j += endptr - &fmt[j] - 1;
			}

			// TODO parse out the precision

			// Parse out length of data (for numbers mostly)
			if (fmt[j + 1] == 'h') {
				if (fmt[j + 2] == 'h') {
					length = sizeof(char);
					j += 2;
				} else {
					length = sizeof(short);
					j += 1;
				}
			} else if (fmt[j + 1] == 'l') {
				if (fmt[j + 2] == 'l') {
					length = sizeof(long long);
					j += 2;
				} else {
					length = sizeof(long);
					j += 1;
				}
			}

			// Parse the data type
			type = fmt[++j];

			// Fetch the data and format it accordingly
			switch (type) {
				case 's': {
					const char *s;

					s = va_arg(args, const char *);
					len = strlen(s);
					strncpy(&buffer[i], s, n - i - 1);
					i += len;
					break;
				}
				case 'i':
					type = 'd';
					__FALLTHROUGH__;
				case 'p':
				case 'd':
				case 'u':
				case 'o':
				case 'x':
				case 'X': {
					// Extract the data from args based on the requested length
					unsigned long long d;
					if (length <= (char) sizeof(int)) {
						d = va_arg(args, unsigned int);
					} else {
						d = va_arg(args, unsigned long long);
					}

					// Determine what base to display the number in
					int radix = 10;
					if (type == 'x' || type == 'X' || type == 'p') {
						if (numprefix && d) {
							buffer[i++] = '0';
							buffer[i++] = 'x';
						}
						radix = 16;
					} else if (type == 'o') {
						if (numprefix && d) {
							buffer[i++] = '0';
						}
						radix = 8;
					}

					// TODO this will never be able to print a full long long number, but if I made it long long,
					// it would require __udivdi3 and __umoddi3 to be defined, and be less efficient as a result
					itoa_padded((unsigned int) d, &buffer[i], radix, width, zeropad, type == 'd' ? 1 : 0);
					i += strlen(&buffer[i]);
					break;
				}
				case 'c': {
					int c;

					c = va_arg(args, int);
					buffer[i++] = (char) c;
					break;
				}
				default:
					break;
			}
		} else {
			buffer[i++] = fmt[j];
		}
	}
	buffer[i] = '\0';

	return (int) i;
}

