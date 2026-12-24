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

#ifndef SYSTEM4_HTTP_DOWNLOADER_H
#define SYSTEM4_HTTP_DOWNLOADER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef bool (*alicehub_http_start_fn)(uint32_t req_id, bool is_post,
				       const char *url,
				       const uint8_t *body, size_t body_len);
typedef void (*alicehub_http_cancel_fn)(uint32_t req_id);

/* Register an external async HTTP backend (e.g. OHOS ArkTS or native tests).
 * Pass NULL, NULL to restore the platform default backend. */
void alicehub_xsystem4_set_http_backend(alicehub_http_start_fn start_fn,
					alicehub_http_cancel_fn cancel_fn);

/* Deliver completion of an async HTTP request started with req_id.
 * Thread-safe; stale or cancelled req_ids are ignored safely. */
void alicehub_xsystem4_http_complete(uint32_t req_id, bool ok,
				     const uint8_t *data, size_t len);

#if defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS)
bool alicehub_apple_http_start(uint32_t req_id, bool is_post,
			       const char *url,
			       const uint8_t *body, size_t body_len);
void alicehub_apple_http_cancel(uint32_t req_id);
#endif

#ifdef __cplusplus
}
#endif

#endif /* SYSTEM4_HTTP_DOWNLOADER_H */
