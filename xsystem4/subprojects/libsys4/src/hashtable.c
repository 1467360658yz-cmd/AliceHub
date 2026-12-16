/* Copyright (C) 2019 Nunuhara Cabbage <nunuhara@haniwa.technology>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "system4.h"
#include "system4/hashtable.h"

/*
 * Flat power-of-2 open-addressing hash table with 1-byte control tags:
 *   0x00          : EMPTY
 *   0x01          : TOMBSTONE
 *   0x80 | h2(7b) : OCCUPIED with 7-bit hash fingerprint
 *
 * Both slots[] and ctrl[] live in a single contiguous heap allocation.
 * Explicit control tags distinguish EMPTY/TOMBSTONE from OCCUPIED, so
 * integer keys 0, -1, INT_MIN, etc. and NULL values are all supported.
 */
#define HT_MIN_CAP      16u
#define HT_EMPTY        0x00u
#define HT_TOMBSTONE    0x01u
#define HT_OCCUPIED_BIT 0x80u

struct hash_table {
	size_t cap;            /* power of 2 >= HT_MIN_CAP */
	size_t len;            /* live occupied entries */
	size_t used;           /* occupied + tombstone entries */
	uint8_t *ctrl;         /* cap bytes, located immediately after slots */
	struct ht_slot *slots; /* cap slots */
};

static inline size_t ht_max_used(size_t cap)
{
	/* 11/16 = 68.75% load threshold (guarantees >= 5/16 EMPTY slots) */
	return (cap >> 1) + (cap >> 3) + (cap >> 4);
}

static uint64_t string_hash(const char *_str)
{
	const unsigned char *str = (const unsigned char *)_str;
	uint64_t h = 14695981039346656037ULL;
	unsigned char c;

	while ((c = *str++)) {
		h ^= (uint64_t)c;
		h *= 1099511628211ULL;
	}
	h ^= h >> 33;
	h *= 0xff51afd7ed558ccdULL;
	h ^= h >> 33;
	return h;
}

static inline uint8_t tag_from_u64(uint64_t h)
{
	return (uint8_t)(HT_OCCUPIED_BIT | (h >> 57));
}

static uint32_t int_hash(uint32_t x)
{
	x = ((x >> 16) ^ x) * 0x45d9f3bu;
	x = ((x >> 16) ^ x) * 0x45d9f3bu;
	x = (x >> 16) ^ x;
	return x;
}

static inline uint8_t tag_from_u32(uint32_t h)
{
	return (uint8_t)(HT_OCCUPIED_BIT | (h >> 25));
}

static char *ht_strdup(const char *s)
{
	size_t n = strlen(s) + 1;
	char *copy = xmalloc(n);
	memcpy(copy, s, n);
	return copy;
}

static void ht_alloc_storage(struct hash_table *ht, size_t cap)
{
	const size_t entry_bytes = sizeof(struct ht_slot) + sizeof(uint8_t);
	if (cap > SIZE_MAX / entry_bytes)
		abort();
	struct ht_slot *slots = xmalloc(cap * entry_bytes);
	uint8_t *ctrl = (uint8_t *)(slots + cap);
	memset(ctrl, HT_EMPTY, cap);
	ht->cap = cap;
	ht->slots = slots;
	ht->ctrl = ctrl;
}

static size_t ht_next_rehash_cap(const struct hash_table *ht)
{
	size_t max_cap = (size_t)1 << (sizeof(size_t) * 8 - 1);
	if (ht->len >= (ht->cap >> 1)) {
		if (ht->cap >= max_cap)
			abort();
		return ht->cap << 1;
	}
	/* Tombstone-heavy table: compact in-place at the same capacity. */
	return ht->cap;
}

static void ht_rehash_str(struct hash_table *ht, size_t new_cap)
{
	size_t old_cap = ht->cap;
	uint8_t *old_ctrl = ht->ctrl;
	struct ht_slot *old_slots = ht->slots;

	ht_alloc_storage(ht, new_cap);
	size_t mask = new_cap - 1;
	for (size_t i = 0; i < old_cap; i++) {
		if (!(old_ctrl[i] & HT_OCCUPIED_BIT))
			continue;
		uint64_t h = string_hash(old_slots[i].key);
		uint8_t tag = tag_from_u64(h);
		size_t idx = (size_t)h & mask;
		while (ht->ctrl[idx] != HT_EMPTY)
			idx = (idx + 1) & mask;
		ht->ctrl[idx] = tag;
		ht->slots[idx] = old_slots[i];
	}
	ht->used = ht->len;
	free(old_slots);
}

static void ht_rehash_int(struct hash_table *ht, size_t new_cap)
{
	size_t old_cap = ht->cap;
	uint8_t *old_ctrl = ht->ctrl;
	struct ht_slot *old_slots = ht->slots;

	ht_alloc_storage(ht, new_cap);
	size_t mask = new_cap - 1;
	for (size_t i = 0; i < old_cap; i++) {
		if (!(old_ctrl[i] & HT_OCCUPIED_BIT))
			continue;
		uint32_t h = int_hash((uint32_t)old_slots[i].ikey);
		uint8_t tag = tag_from_u32(h);
		size_t idx = (size_t)h & mask;
		while (ht->ctrl[idx] != HT_EMPTY)
			idx = (idx + 1) & mask;
		ht->ctrl[idx] = tag;
		ht->slots[idx] = old_slots[i];
	}
	ht->used = ht->len;
	free(old_slots);
}

struct hash_table *ht_create(size_t _nr_buckets)
{
	size_t cap = HT_MIN_CAP;
	size_t max_cap = (size_t)1 << (sizeof(size_t) * 8 - 1);
	if (_nr_buckets >= max_cap) {
		cap = max_cap;
	} else {
		while (cap < _nr_buckets)
			cap <<= 1;
	}

	struct hash_table *ht = xmalloc(sizeof(struct hash_table));
	ht->len = 0;
	ht->used = 0;
	ht_alloc_storage(ht, cap);
	return ht;
}

bool _ht_get(struct hash_table *ht, const char *key, void **out)
{
	if (!ht || !key)
		return false;
	uint64_t h = string_hash(key);
	uint8_t tag = tag_from_u64(h);
	size_t mask = ht->cap - 1;
	size_t idx = (size_t)h & mask;

	for (;;) {
		uint8_t c = ht->ctrl[idx];
		if (c == HT_EMPTY)
			return false;
		if (c == tag && !strcmp(ht->slots[idx].key, key)) {
			*out = ht->slots[idx].value;
			return true;
		}
		idx = (idx + 1) & mask;
	}
}

void *ht_get(struct hash_table *ht, const char *key, void *dflt)
{
	_ht_get(ht, key, &dflt);
	return dflt;
}

struct ht_slot *ht_put(struct hash_table *ht, const char *key, void *dflt)
{
	uint64_t h = string_hash(key);
	uint8_t tag = tag_from_u64(h);
	size_t mask = ht->cap - 1;
	size_t idx = (size_t)h & mask;
	size_t first_tombstone = SIZE_MAX;

	for (;;) {
		uint8_t c = ht->ctrl[idx];
		if (c == HT_EMPTY)
			break;
		if (c == HT_TOMBSTONE) {
			if (first_tombstone == SIZE_MAX)
				first_tombstone = idx;
		} else if (c == tag && !strcmp(ht->slots[idx].key, key)) {
			return &ht->slots[idx];
		}
		idx = (idx + 1) & mask;
	}

	if (first_tombstone != SIZE_MAX) {
		ht->ctrl[first_tombstone] = tag;
		ht->slots[first_tombstone].key = ht_strdup(key);
		ht->slots[first_tombstone].value = dflt;
		ht->len++;
		return &ht->slots[first_tombstone];
	}

	if (ht->used >= ht_max_used(ht->cap)) {
		ht_rehash_str(ht, ht_next_rehash_cap(ht));
		mask = ht->cap - 1;
		idx = (size_t)h & mask;
		while (ht->ctrl[idx] != HT_EMPTY)
			idx = (idx + 1) & mask;
	}

	ht->ctrl[idx] = tag;
	ht->slots[idx].key = ht_strdup(key);
	ht->slots[idx].value = dflt;
	ht->len++;
	ht->used++;
	return &ht->slots[idx];
}

void ht_foreach_value(struct hash_table *ht, void(*fun)(void*))
{
	if (!ht)
		return;
	for (size_t i = 0; i < ht->cap; i++) {
		if (ht->ctrl[i] & HT_OCCUPIED_BIT)
			fun(ht->slots[i].value);
	}
}

void ht_foreach(struct hash_table *ht, void(*fun)(struct ht_slot*, void*), void *data)
{
	if (!ht)
		return;
	for (size_t i = 0; i < ht->cap; i++) {
		if (ht->ctrl[i] & HT_OCCUPIED_BIT)
			fun(&ht->slots[i], data);
	}
}

void ht_free(struct hash_table *ht)
{
	if (!ht)
		return;
	for (size_t i = 0; i < ht->cap; i++) {
		if (ht->ctrl[i] & HT_OCCUPIED_BIT)
			free(ht->slots[i].key);
	}
	free(ht->slots);
	free(ht);
}

void ht_free_int(struct hash_table *ht)
{
	if (!ht)
		return;
	free(ht->slots);
	free(ht);
}

void *ht_get_int(struct hash_table *ht, int key, void *dflt)
{
	if (!ht)
		return dflt;
	uint32_t h = int_hash((uint32_t)key);
	uint8_t tag = tag_from_u32(h);
	size_t mask = ht->cap - 1;
	size_t idx = (size_t)h & mask;

	for (;;) {
		uint8_t c = ht->ctrl[idx];
		if (c == HT_EMPTY)
			return dflt;
		if (c == tag && ht->slots[idx].ikey == key)
			return ht->slots[idx].value;
		idx = (idx + 1) & mask;
	}
}

struct ht_slot *ht_put_int(struct hash_table *ht, int key, void *dflt)
{
	uint32_t h = int_hash((uint32_t)key);
	uint8_t tag = tag_from_u32(h);
	size_t mask = ht->cap - 1;
	size_t idx = (size_t)h & mask;
	size_t first_tombstone = SIZE_MAX;

	for (;;) {
		uint8_t c = ht->ctrl[idx];
		if (c == HT_EMPTY)
			break;
		if (c == HT_TOMBSTONE) {
			if (first_tombstone == SIZE_MAX)
				first_tombstone = idx;
		} else if (c == tag && ht->slots[idx].ikey == key) {
			return &ht->slots[idx];
		}
		idx = (idx + 1) & mask;
	}

	if (first_tombstone != SIZE_MAX) {
		ht->ctrl[first_tombstone] = tag;
		ht->slots[first_tombstone].ikey = key;
		ht->slots[first_tombstone].value = dflt;
		ht->len++;
		return &ht->slots[first_tombstone];
	}

	if (ht->used >= ht_max_used(ht->cap)) {
		ht_rehash_int(ht, ht_next_rehash_cap(ht));
		mask = ht->cap - 1;
		idx = (size_t)h & mask;
		while (ht->ctrl[idx] != HT_EMPTY)
			idx = (idx + 1) & mask;
	}

	ht->ctrl[idx] = tag;
	ht->slots[idx].ikey = key;
	ht->slots[idx].value = dflt;
	ht->len++;
	ht->used++;
	return &ht->slots[idx];
}

void ht_remove_int(struct hash_table *ht, int key)
{
	if (!ht)
		return;
	uint32_t h = int_hash((uint32_t)key);
	uint8_t tag = tag_from_u32(h);
	size_t mask = ht->cap - 1;
	size_t idx = (size_t)h & mask;

	for (;;) {
		uint8_t c = ht->ctrl[idx];
		if (c == HT_EMPTY)
			return;
		if (c == tag && ht->slots[idx].ikey == key) {
			ht->len--;
			ht->slots[idx].value = NULL;
			if (ht->ctrl[(idx + 1) & mask] == HT_EMPTY) {
				ht->ctrl[idx] = HT_EMPTY;
				ht->used--;
			} else {
				ht->ctrl[idx] = HT_TOMBSTONE;
			}
			return;
		}
		idx = (idx + 1) & mask;
	}
}
