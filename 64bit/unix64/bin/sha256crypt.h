/* The "$5$" password hash of crypt(): 5000 rounds of SHA-256 with a salt of up
 * to 16 characters, as `openssl passwd -5` makes it. Only its default number of
 * rounds is known.
 */
#ifndef MOWKOW_UNIX_BIN_SHA256CRYPT_H
#define MOWKOW_UNIX_BIN_SHA256CRYPT_H

#include <stddef.h>
#include <stdint.h>

#define SHA256_SIZE 32
#define CRYPT_KEY_MAX 127
#define CRYPT_SALT_MAX 16
/* "$5$", salt, "$", 43 digits and the end. */
#define CRYPT_SIZE (3 + CRYPT_SALT_MAX + 1 + 43 + 1)

struct sha256 {
	uint32_t state[8];
	uint64_t size;
	uint8_t block[64];
};

static const char crypt_digits[] =
	"./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

static uint32_t sha256_turn(uint32_t value, int bits)
{
	return value >> bits | value << (32 - bits);
}

static void sha256_block(struct sha256 *hash)
{
	static const uint32_t keys[64] = {
		0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
		0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
		0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
		0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
		0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
		0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
		0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
		0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
		0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
		0xc67178f2,
	};
	uint32_t words[64], now[8];

	for (int i = 0; i < 8; i++) { now[i] = hash->state[i]; }
	for (int i = 0; i < 64; i++) {
		uint32_t a = now[0], e = now[4], sum;

		if (i < 16) {
			const uint8_t *in = hash->block + i * 4;

			words[i] = (uint32_t) in[0] << 24 | (uint32_t) in[1] << 16 |
				(uint32_t) in[2] << 8 | in[3];
		} else {
			uint32_t x = words[i - 15], y = words[i - 2];

			words[i] = words[i - 16] + words[i - 7] +
				(sha256_turn(x, 7) ^ sha256_turn(x, 18) ^ x >> 3) +
				(sha256_turn(y, 17) ^ sha256_turn(y, 19) ^ y >> 10);
		}
		sum = now[7] + (sha256_turn(e, 6) ^ sha256_turn(e, 11) ^ sha256_turn(e, 25)) +
			((e & now[5]) ^ (~e & now[6])) + keys[i] + words[i];
		for (int j = 7; j > 0; j--) { now[j] = now[j - 1]; }
		now[4] += sum;
		now[0] = sum + (sha256_turn(a, 2) ^ sha256_turn(a, 13) ^ sha256_turn(a, 22)) +
			((a & now[2]) ^ (a & now[3]) ^ (now[2] & now[3]));
	}
	for (int i = 0; i < 8; i++) { hash->state[i] += now[i]; }
}

static void sha256_begin(struct sha256 *hash)
{
	*hash = (struct sha256) {.state = {
		0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
		0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
	}};
}

static void sha256_add(struct sha256 *hash, const void *bytes, size_t size)
{
	for (size_t i = 0; i < size; i++) {
		hash->block[hash->size++ % 64] = ((const uint8_t *) bytes)[i];
		if (hash->size % 64 == 0) { sha256_block(hash); }
	}
}

static void sha256_end(struct sha256 *hash, uint8_t *output)
{
	uint64_t bits = hash->size * 8;
	uint8_t tail = 0x80;

	do {
		sha256_add(hash, &tail, 1);
		tail = 0;
	} while (hash->size % 64 != 56);
	for (int i = 7; i >= 0; i--) {
		tail = (uint8_t) (bits >> (8 * i));
		sha256_add(hash, &tail, 1);
	}
	for (int i = 0; i < SHA256_SIZE; i++) {
		output[i] = (uint8_t) (hash->state[i / 4] >> (24 - 8 * (i % 4)));
	}
}

/* `size` bytes of `digest` over and over. */
static void sha256_repeat(struct sha256 *hash, const uint8_t *digest, size_t size)
{
	for (; size > SHA256_SIZE; size -= SHA256_SIZE) { sha256_add(hash, digest, SHA256_SIZE); }
	sha256_add(hash, digest, size);
}

/* Characters of the salt in "$5$salt" or a whole hash, or -1 for another kind. */
static int crypt_salt(const char *setting)
{
	int size = 0;

	if (setting[0] != '$' || setting[1] != '5' || setting[2] != '$') { return -1; }
	for (setting += 3; setting[size] != '\0' && setting[size] != '$'; size++) {
		if (size == CRYPT_SALT_MAX || setting[size] == '=') { return -1; }
	}
	return size > 0 ? size : -1;
}

/* Hash `key` with the salt of `setting` into CRYPT_SIZE characters: 0, or -1
 * for a key that is too long or a setting of another kind.
 */
static int sha256_crypt(const char *key, const char *setting, char *output)
{
	uint8_t digest[SHA256_SIZE], other[SHA256_SIZE], salts[SHA256_SIZE];
	struct sha256 hash;
	const char *salt = setting + 3;
	int salt_found = crypt_salt(setting);
	size_t key_size = 0, salt_size, at = 0;

	while (key[key_size] != '\0') { key_size++; }
	if (salt_found < 0 || key_size > CRYPT_KEY_MAX) { return -1; }
	salt_size = (size_t) salt_found;
	sha256_begin(&hash);
	sha256_add(&hash, key, key_size);
	sha256_add(&hash, salt, salt_size);
	sha256_add(&hash, key, key_size);
	sha256_end(&hash, other);
	sha256_begin(&hash);
	sha256_add(&hash, key, key_size);
	sha256_add(&hash, salt, salt_size);
	sha256_repeat(&hash, other, key_size);
	for (size_t bits = key_size; bits > 0; bits >>= 1) {
		if (bits & 1) {
			sha256_add(&hash, other, SHA256_SIZE);
		} else {
			sha256_add(&hash, key, key_size);
		}
	}
	sha256_end(&hash, digest);
	/* From here on, digests stand for the key and the salt. */
	sha256_begin(&hash);
	for (size_t i = 0; i < key_size; i++) { sha256_add(&hash, key, key_size); }
	sha256_end(&hash, other);
	sha256_begin(&hash);
	for (int i = 0; i < 16 + digest[0]; i++) { sha256_add(&hash, salt, salt_size); }
	sha256_end(&hash, salts);
	for (int round = 0; round < 5000; round++) {
		sha256_begin(&hash);
		if (round & 1) {
			sha256_repeat(&hash, other, key_size);
		} else {
			sha256_add(&hash, digest, SHA256_SIZE);
		}
		if (round % 3 != 0) { sha256_add(&hash, salts, salt_size); }
		if (round % 7 != 0) { sha256_repeat(&hash, other, key_size); }
		if (round & 1) {
			sha256_add(&hash, digest, SHA256_SIZE);
		} else {
			sha256_repeat(&hash, other, key_size);
		}
		sha256_end(&hash, digest);
	}
	for (size_t i = 0; i < 3 + salt_size; i++) { output[at++] = setting[i]; }
	output[at++] = '$';
	/* Three bytes, ten apart and turning, make four digits. */
	for (int i = 0; i < 11; i++) {
		int first = i * 21 % 30, digits = i < 10 ? 4 : 3;
		uint32_t value = i == 10 ? (uint32_t) digest[31] << 8 | digest[30] :
			(uint32_t) digest[first] << 16 | (uint32_t) digest[(first + 10) % 30] << 8 |
			digest[(first + 20) % 30];

		for (; digits > 0; digits--) {
			output[at++] = crypt_digits[value & 63];
			value >>= 6;
		}
	}
	output[at] = '\0';
	return 0;
}

#endif
