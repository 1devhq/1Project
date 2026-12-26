// SPDX-License-Identifier: GPL-2.0-only
#include "cache.h"
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>

struct tile {
	__u64 number;
	int valid;
	__u64 values[OP_TILE_VALUES];
};
struct op_cache {
	struct oneproject_recipe recipe;
	unsigned rounds;
	struct op_cache_stats stats;
	struct tile *tiles;
};

struct op_cache *op_cache_create_mixed(const struct oneproject_recipe *recipe,
				 size_t tiles, unsigned rounds)
{
	struct op_cache *cache;

	if (!recipe || !recipe->count ||
	    recipe->count > ONEPROJECT_MAX_BYTES / sizeof(__u64) ||
	    rounds > OP_MAX_ROUNDS || !tiles || tiles > (SIZE_MAX - sizeof(*cache)) / sizeof(struct tile) ||
	    tiles > ONEPROJECT_MAX_BYTES / sizeof(struct tile)) {
		errno = EINVAL;
		return NULL;
	}
	cache = calloc(1, sizeof(*cache));
	if (!cache)
		return NULL;
	cache->tiles = calloc(tiles, sizeof(*cache->tiles));
	if (!cache->tiles) {
		free(cache);
		return NULL;
	}
	cache->recipe = *recipe;
	cache->rounds = rounds;
	cache->stats.capacity_tiles = tiles;
	cache->stats.allocated_bytes = sizeof(*cache) + tiles * sizeof(struct tile);
	return cache;
}

struct op_cache *op_cache_create(const struct oneproject_recipe *recipe,
				 size_t tiles)
{
	return op_cache_create_mixed(recipe, tiles, 0);
}

void op_cache_destroy(struct op_cache *cache)
{
	if (cache) {
		free(cache->tiles);
		free(cache);
	}
}

int op_cache_read(struct op_cache *cache, __u64 index, __u64 *value)
{
	__u64 number;
	struct tile *tile;

	if (!cache || !value || index >= cache->recipe.count)
		return -EINVAL;
	number = index / OP_TILE_VALUES;
	tile = &cache->tiles[number % cache->stats.capacity_tiles];
	if (tile->valid && tile->number == number) {
		cache->stats.hits++;
	} else {
		cache->stats.misses++;
		if (tile->valid)
			cache->stats.evictions++;
		else
			cache->stats.resident_tiles++;
		tile->number = number;
		tile->valid = 1;
		if (!cache->rounds) {
			cache->stats.generated_values += oneproject_fill(&cache->recipe,
				number * OP_TILE_VALUES, tile->values, OP_TILE_VALUES);
		} else {
			__u64 first = number * OP_TILE_VALUES;
			__u64 n = cache->recipe.count - first;
			if (n > OP_TILE_VALUES)
				n = OP_TILE_VALUES;
			for (__u64 i = 0; i < n; i++)
				tile->values[i] = op_compute(&cache->recipe, first + i, cache->rounds);
			cache->stats.generated_values += n;
		}
	}
	*value = tile->values[index % OP_TILE_VALUES];
	return 0;
}

void op_cache_get_stats(const struct op_cache *cache, struct op_cache_stats *stats)
{
	if (cache && stats)
		*stats = cache->stats;
}
