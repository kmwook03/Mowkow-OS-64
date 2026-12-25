#ifndef MOWKOW_BUSYBOX_INPUT64_H
#define MOWKOW_BUSYBOX_INPUT64_H

#include <stdio.h>
#include <string.h>
#include <utf864.h>

/* A short or malformed scalar consumes one byte. Keep any lookahead
 * for the next call, even if the underlying stream is already at EOF.
 */
struct wc_input64 {
	char bytes[4];
	size_t used;
};

static inline int wc_scalar64(struct wc_input64 *input, FILE *file, size_t *consumed)
{
	if (!input->used) {
		int byte = getc(file);

		if (byte == EOF || byte < 0x80) {
			*consumed = byte == EOF ? 0 : 1;
			return byte;
		}
		input->bytes[input->used++] = (char) byte;
	}
	size_t width = (size_t) utf8_byte_len64((unsigned char) input->bytes[0]);

	while (input->used < width && input->used < sizeof(input->bytes)) {
		int byte = getc(file);

		if (byte == EOF) { break; }
		input->bytes[input->used++] = (char) byte;
		if ((byte & 0xc0) != 0x80) { break; }
	}
	uint32_t scalar;

	(void) utf8_decode64(input->bytes, input->used, &scalar, consumed);
	input->used -= *consumed;
	memmove(input->bytes, input->bytes + *consumed, input->used);
	return (int) scalar;
}

#endif
