// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdint.h>
#include "../include/id24_codec.h"

static int (*lz4_encode)(const char *, char *, int, int);
static int (*lz4_decode)(const char *, char *, int, int);

static int encode_adapter(const char *src, char *dst, int len, int cap, void *ctx)
{
	(void)ctx;
	return lz4_encode(src, dst, len, cap);
}

static uint64_t rng(uint64_t *state)
{
	uint64_t x = *state;

	x ^= x << 13;
	x ^= x >> 7;
	x ^= x << 17;
	return *state = x;
}

int main(void)
{
	void *lib = dlopen("liblz4.so.1", RTLD_NOW);
	assert(lib);
	lz4_encode = dlsym(lib, "LZ4_compress_default");
	lz4_decode = dlsym(lib, "LZ4_decompress_safe");
	assert(lz4_encode && lz4_decode);

	__u8 input[4097], encoded[4097], output[4097];
	uint64_t state = 17;
	unsigned int affine = 0, lz4 = 0, raw = 0;

	for (unsigned int trial = 0; trial < 6000; trial++) {
		unsigned int len = trial % 3 == 0 ? 4096 : 32 + rng(&state) % 4065;
		unsigned int kind = trial % 3;
		uint64_t value = rng(&state), stride = rng(&state);

		if (kind == 0) {
			for (unsigned int i = 0; i < len; i += 8, value += stride)
				memcpy(input + i, &value, 8);
		} else if (kind == 1) {
			for (unsigned int i = 0; i < len; i++)
				input[i] = (i % 17) ^ 0x69;
		} else {
			for (unsigned int i = 0; i < len; i++)
				input[i] = rng(&state);
		}
		int n = id24_codec_encode(input, len, encoded, len, encode_adapter, NULL);
		if (n < 0) {
			assert(kind != 0);
			raw++;
			continue;
		}
		assert((unsigned int)n < len);
		if (encoded[0] == ID24_AFFINE_TAG) {
			assert(kind == 0);
			assert(n == ID24_AFFINE_SIZE);
			affine++;
		} else {
			assert(encoded[0] == ID24_LZ4_TAG);
			lz4++;
		}

		memset(output, 0xcc, sizeof(output));
		assert(id24_codec_decode(encoded, n, output, len, lz4_decode) == (int)len);
		assert(!memcmp(input, output, len));
		assert(output[len] == 0xcc);
		assert(id24_codec_decode(encoded, n, output, len - 1, lz4_decode) < 0);
	}
	/* A late mismatching word must not be treated as a recipe. */
	for (unsigned int i = 0; i < 4096; i += 8) {
		uint64_t value = UINT64_MAX - 3 + 17 * (uint64_t)(i / 8);
		memcpy(input+i, &value, 8);
	}
	input[4096-16] ^= 1;
	assert(id24_affine_encode(input, 4096, encoded, 4096) == 0);
	assert(id24_codec_encode(input, 4096, encoded, 1, encode_adapter, NULL) < 0);
	encoded[0] = 255;
	assert(id24_codec_decode(encoded, 21, output, 4096, lz4_decode) < 0);
	encoded[0] = ID24_AFFINE_TAG;
	assert(id24_codec_decode(encoded, 20, output, 4096, lz4_decode) < 0);
	memset(encoded + 1, 0xff, 4);
	assert(id24_codec_decode(encoded, 21, output, 4096, lz4_decode) < 0);
	assert(affine && lz4 && raw);
	printf("ID24 exact codec: PASS (%u recipes, %u LZ4 blocks, %u raw fallbacks; malformed bounds)\n",
	       affine, lz4, raw);
	dlclose(lib);
	return 0;
}
