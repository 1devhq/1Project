// SPDX-License-Identifier: GPL-2.0-only
#ifndef ONEPROJECT_ID24_CODEC_H
#define ONEPROJECT_ID24_CODEC_H

#include <linux/types.h>
#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif

/*
 * Internal, native-endian, volatile-memory format (not an on-disk ABI).
 * Recipe: tag + original byte length + base + stride.
 * Fallback: tag + an ordinary LZ4 block. The decoder receives its capacity.
 * Never approximate data. Incompressible input is rejected to the caller,
 * which must retain its original contents or use the normal swap device.
 */
#define ID24_LZ4_TAG 0U
#define ID24_AFFINE_TAG 1U
#define ID24_AFFINE_SIZE 21U
#define ID24_MAX_INPUT 0x7e000000U

typedef int (*id24_compress_fn)(const char *, char *, int, int, void *);
typedef int (*id24_decompress_fn)(const char *, char *, int, int);

static inline __u64 id24_read64(const __u8 *p)
{
	__u64 v;

	memcpy(&v, p, sizeof(v));
	return v;
}

static inline int id24_affine_encode(const __u8 *src, unsigned int slen,
				    __u8 *dst, unsigned int cap)
{
	__u64 base, stride, value;
	__u32 length = slen;
	unsigned int i;

	if (slen < 32 || slen % 8 || cap < ID24_AFFINE_SIZE)
		return 0;

	base = id24_read64(src);
	stride = id24_read64(src + 8) - base;
	/* Cheap rejection of arbitrary data before walking the whole page. */
	if (id24_read64(src + 16) != base + 2 * stride ||
	    id24_read64(src + slen - 8) != base + (slen / 8 - 1) * stride)
		return 0;
	value = base + 3 * stride;
	for (i = 24; i < slen; i += 8, value += stride)
		if (id24_read64(src + i) != value)
			return 0;

	dst[0] = ID24_AFFINE_TAG;
	memcpy(dst + 1, &length, sizeof(length));
	memcpy(dst + 5, &base, sizeof(base));
	memcpy(dst + 13, &stride, sizeof(stride));
	return ID24_AFFINE_SIZE;
}

static inline int id24_codec_encode(const __u8 *src, unsigned int slen,
				   __u8 *dst, unsigned int cap,
				   id24_compress_fn fallback, void *ctx)
{
	int n;

	if (!slen || slen > ID24_MAX_INPUT || cap < 2 ||
	    cap > ID24_MAX_INPUT)
		return -1;
	n = id24_affine_encode(src, slen, dst, cap);
	if (n)
		return n;

	n = fallback((const char *)src, (char *)dst + 1, slen, cap - 1,
		     ctx);
	if (n <= 0 || (unsigned int)n >= cap ||
	    (unsigned int)n + 1 >= slen)
		return -1;
	dst[0] = ID24_LZ4_TAG;
	return n + 1;
}

static inline int id24_codec_decode(const __u8 *src, unsigned int slen,
				   __u8 *dst, unsigned int cap,
				   id24_decompress_fn fallback)
{
	__u32 length;
	__u64 value, stride;
	unsigned int i;

	if (!slen || slen > ID24_MAX_INPUT || !cap ||
	    cap > ID24_MAX_INPUT)
		return -1;
	switch (src[0]) {
	case ID24_AFFINE_TAG:
		if (slen != ID24_AFFINE_SIZE)
			return -1;
		memcpy(&length, src + 1, sizeof(length));
		if (length < 32 || length % 8 || length > cap)
			return -1;
		value = id24_read64(src + 5);
		stride = id24_read64(src + 13);
		for (i = 0; i < length; i += 8, value += stride)
			memcpy(dst + i, &value, sizeof(value));
		return length;
	case ID24_LZ4_TAG:
		if (slen < 2)
			return -1;
		return fallback((const char *)src + 1, (char *)dst,
				slen - 1, cap);
	default:
		return -1;
	}
}
#endif
