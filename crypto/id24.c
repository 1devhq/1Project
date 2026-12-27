// SPDX-License-Identifier: GPL-2.0-only
/*
 * The 1Project ID24 automatic lossless memory codec.
 * Exact affine recipe recognition, with ordinary LZ4 fallback.
 */
#include <linux/atomic.h>
#include <linux/crypto.h>
#include <linux/init.h>
#include <linux/lz4.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/vmalloc.h>
#include <crypto/internal/scompress.h>
#include "../oneproject/include/id24_codec.h"

static bool profile;
module_param(profile, bool, 0444);
MODULE_PARM_DESC(profile, "Count codec operations for VM validation");

static atomic64_t affine_encoded, lz4_encoded, affine_decoded, lz4_decoded;
static atomic64_t incompressible;

static int id24_stats_get(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE,
		"affine_encoded=%lld lz4_encoded=%lld affine_decoded=%lld "
		"lz4_decoded=%lld incompressible=%lld\n",
		(long long)atomic64_read(&affine_encoded),
		(long long)atomic64_read(&lz4_encoded),
		(long long)atomic64_read(&affine_decoded),
		(long long)atomic64_read(&lz4_decoded),
		(long long)atomic64_read(&incompressible));
}

static const struct kernel_param_ops id24_stats_ops = {
	.get = id24_stats_get,
};
module_param_cb(stats, &id24_stats_ops, NULL, 0444);

static void *id24_alloc_ctx(void)
{
	void *ctx = vmalloc(LZ4_MEM_COMPRESS);

	return ctx ? ctx : ERR_PTR(-ENOMEM);
}

static void id24_free_ctx(void *ctx)
{
	vfree(ctx);
}

static int id24_compress(struct crypto_scomp *tfm, const u8 *src,
			 unsigned int slen, u8 *dst, unsigned int *dlen,
			 void *ctx)
{
	int n = id24_codec_encode(src, slen, dst, *dlen,
				  LZ4_compress_default, ctx);

	if (n < 0) {
		if (profile)
			atomic64_inc(&incompressible);
		return -EINVAL;
	}
	*dlen = n;
	if (profile)
		atomic64_inc(dst[0] == ID24_AFFINE_TAG ?
			     &affine_encoded : &lz4_encoded);
	return 0;
}

static int id24_decompress(struct crypto_scomp *tfm, const u8 *src,
			   unsigned int slen, u8 *dst, unsigned int *dlen,
			   void *ctx)
{
	int n = id24_codec_decode(src, slen, dst, *dlen, LZ4_decompress_safe);

	if (n <= 0)
		return -EINVAL;

	*dlen = n;
	if (profile)
		atomic64_inc(src[0] == ID24_AFFINE_TAG ?
			     &affine_decoded : &lz4_decoded);
	return 0;
}

static struct scomp_alg id24_alg = {
	.streams = {
		.alloc_ctx = id24_alloc_ctx,
		.free_ctx = id24_free_ctx,
	},
	.compress = id24_compress,
	.decompress = id24_decompress,
	.base = {
		.cra_name = "id24",
		.cra_driver_name = "id24-scomp",
		.cra_module = THIS_MODULE,
	},
};

static int __init id24_init(void)
{
	return crypto_register_scomp(&id24_alg);
}

static void __exit id24_exit(void)
{
	crypto_unregister_scomp(&id24_alg);
}

module_init(id24_init);
module_exit(id24_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("The 1Project ID24 lossless recipe/LZ4 codec");
MODULE_ALIAS_CRYPTO("id24");
