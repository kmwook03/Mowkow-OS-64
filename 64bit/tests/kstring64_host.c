/* Every small offset and length of the kernel's memcpy and memset, with the
 * bytes around them. The macros keep the host's own functions apart.
 */
#include <stdint.h>
#include <stdio.h>
#define memcpy kernel_memcpy64
#define memset kernel_memset64
#include "../src64/lib/kstring64.c"

int main(void)
{
	static _Alignas(8) uint8_t input[128], output[128];

	for (unsigned int i = 0; i < sizeof(input); i++) { input[i] = (uint8_t) (i + 100); }
	for (unsigned int to = 0; to < 9; to++) {
		for (unsigned int from = 0; from < 9; from++) {
			for (unsigned int size = 0; size <= sizeof(output) - 8; size++) {
				int copied, filled;

				for (unsigned int i = 0; i < sizeof(output); i++) { output[i] = 1; }
				copied = memcpy(output + to, input + from, size) == output + to;
				for (unsigned int i = 0; i < sizeof(output); i++) {
					copied &= output[i] == (i >= to && i < to + size ? input[i - to + from] : 1);
				}
				filled = memset(output + to, 0x1f0 + (int) from, size) == output + to;
				for (unsigned int i = 0; i < sizeof(output); i++) {
					filled &= output[i] == (i >= to && i < to + size ? 0xf0 + from : 1);
				}
				if (!copied || !filled) {
					printf("to %u from %u size %u\n", to, from, size);
					return 1;
				}
			}
		}
	}
	return 0;
}
