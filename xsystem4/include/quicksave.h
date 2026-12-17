/* Copyright (C) 2026 AliceHub Contributors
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

#ifndef SYSTEM4_QUICKSAVE_H
#define SYSTEM4_QUICKSAVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define QUICKSAVE_MAX_SLOTS 10
#define QUICKSAVE_DEFAULT_SLOT 1
#define QUICKSAVE_FORMAT_VERSION 1

struct rsave;

// Thread-safe external entry points (called from modifier_api / JNI on a worker thread).
// Each returns a newly allocated JSON string (caller must free()).
char *quicksave_request_save_json(int slot);
char *quicksave_request_load_json(int slot);
char *quicksave_list_json(void);
char *quicksave_delete_json(int slot);

// Non-blocking enqueue for in-process VM-thread callers (e.g. Switch/Steam Deck runtime_menu).
// Executes on the next vm_execute() instruction boundary once the menu closes.
bool quicksave_enqueue_async(bool is_load, int slot, char *err_buf, size_t err_size);
bool quicksave_take_async_result(bool *ok_out, bool *is_load_out, int *slot_out, char *err_buf, size_t err_size);

// Called from vm_execute() when vm_execute_depth == 1 (between instructions).
// Returns true if a quickload restored VM state (caller should `continue;` immediately).
bool quicksave_service_vm_boundary(void);
bool quicksave_has_pending_request(void);

// Called on vm_free() / session teardown to wake any waiting caller cleanly.
void quicksave_cancel_pending(void);

// Internal VM rsave helpers implemented in resume.c
uint8_t *vm_quicksave_serialize(size_t *len_out);
bool vm_quicksave_validate(const uint8_t *buf, size_t len, struct rsave **out_rsave);
bool vm_quicksave_restore(struct rsave *save);

// Low-level container helpers (also used by native regression tests)
uint64_t quicksave_compute_ain_signature(void);
bool quicksave_write_slot_now(int slot, uint64_t *timestamp_out, char *err_buf, size_t err_size);
bool quicksave_load_slot_now(int slot, char *err_buf, size_t err_size);

#endif /* SYSTEM4_QUICKSAVE_H */
