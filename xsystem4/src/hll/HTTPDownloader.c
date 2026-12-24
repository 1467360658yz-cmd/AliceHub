/* Copyright (C) 2025 kichikuou <KichikuouChrome@gmail.com>
 * Copyright (C) 2026 AliceHub Contributors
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

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOGDI
#define NOGDI
#endif
#include <windows.h>
#include <winhttp.h>
#include <process.h>
#ifdef ERROR
#undef ERROR
#endif
#elif defined(__EMSCRIPTEN__)
#include <emscripten.h>
#else
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
#endif

#ifdef __ANDROID__
#include <jni.h>
#include <SDL.h>
#endif

#ifdef HAVE_LIBCURL
#include <curl/curl.h>
#ifdef __SWITCH__
#include <switch.h>
#endif
#endif

#include <ctype.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "http_downloader.h"
#include "hll.h"

#define HTTP_MAX_URL_BYTES      8192u
#define HTTP_MAX_POST_BYTES     (4u * 1024u * 1024u)
#define HTTP_MAX_RESPONSE_BYTES (16u * 1024u * 1024u)
#define HTTP_CONNECT_TIMEOUT_MS 5000
#define HTTP_TOTAL_TIMEOUT_MS   12000

/* ------------------------------------------------------------------------- */
/* Cross-platform synchronization                                            */
/* ------------------------------------------------------------------------- */

#ifdef _WIN32
static INIT_ONCE g_http_lock_once = INIT_ONCE_STATIC_INIT;
static CRITICAL_SECTION g_http_lock;

static BOOL CALLBACK http_lock_init_cb(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
	(void)once;
	(void)param;
	(void)ctx;
	InitializeCriticalSection(&g_http_lock);
	return TRUE;
}

static void http_lock(void)
{
	InitOnceExecuteOnce(&g_http_lock_once, http_lock_init_cb, NULL, NULL);
	EnterCriticalSection(&g_http_lock);
}

static void http_unlock(void)
{
	LeaveCriticalSection(&g_http_lock);
}
#elif defined(__EMSCRIPTEN__)
static void http_lock(void) {}
static void http_unlock(void) {}
#else
static pthread_mutex_t g_http_lock = PTHREAD_MUTEX_INITIALIZER;

static void http_lock(void)
{
	pthread_mutex_lock(&g_http_lock);
}

static void http_unlock(void)
{
	pthread_mutex_unlock(&g_http_lock);
}
#endif

/* ------------------------------------------------------------------------- */
/* Shared downloader state                                                   */
/* ------------------------------------------------------------------------- */

struct http_downloader_state {
	uint32_t next_req_id;
	uint32_t active_req_id;
	bool is_run;
	bool resp_ok;
	uint8_t *resp_buf;
	size_t resp_len;
	size_t read_pos;
	alicehub_http_start_fn custom_start;
	alicehub_http_cancel_fn custom_cancel;
};

static struct http_downloader_state g_http = { 0 };

static uint32_t http_alloc_req_id_locked(void)
{
	g_http.next_req_id++;
	if (g_http.next_req_id == 0)
		g_http.next_req_id = 1;
	return g_http.next_req_id;
}

static void http_clear_response_locked(void)
{
	free(g_http.resp_buf);
	g_http.resp_buf = NULL;
	g_http.resp_len = 0;
	g_http.read_pos = 0;
	g_http.resp_ok = false;
}

static bool http_ascii_ieq_prefix(const char *s, size_t len, const char *prefix)
{
	size_t plen = strlen(prefix);
	if (len < plen)
		return false;
	for (size_t i = 0; i < plen; i++) {
		if (tolower((unsigned char)s[i]) != tolower((unsigned char)prefix[i]))
			return false;
	}
	return true;
}

static bool http_validate_url(const char *url, size_t len)
{
	if (!url || len == 0 || len > HTTP_MAX_URL_BYTES)
		return false;
	size_t host_off = 0;
	if (http_ascii_ieq_prefix(url, len, "https://"))
		host_off = 8;
	else if (http_ascii_ieq_prefix(url, len, "http://"))
		host_off = 7;
	else
		return false;
	if (host_off >= len)
		return false;
	unsigned char first_host = (unsigned char)url[host_off];
	if (first_host <= 0x20 || first_host == '/' || first_host == '?' || first_host == '#')
		return false;
	for (size_t i = 0; i < len; i++) {
		unsigned char c = (unsigned char)url[i];
		if (c < 0x20 || c == 0x7F)
			return false;
	}
	return true;
}

/* ------------------------------------------------------------------------- */
/* Built-in platform transports                                              */
/* ------------------------------------------------------------------------- */

#if defined(__EMSCRIPTEN__)

static bool platform_http_start(uint32_t req_id, bool is_post,
				const char *url,
				const uint8_t *body, size_t body_len)
{
	int ok = EM_ASM_INT({
		if (typeof globalThis.alicehubHttpRequest !== 'function')
			return 0;
		return globalThis.alicehubHttpRequest($0 >>> 0, $1 !== 0, $2, $3, $4) ? 1 : 0;
	}, (int)req_id, is_post ? 1 : 0, url, body, (int)body_len);
	return ok != 0;
}

static void platform_http_cancel(uint32_t req_id)
{
	EM_ASM({
		if (typeof globalThis.alicehubHttpAbort === 'function') {
			globalThis.alicehubHttpAbort($0 >>> 0);
		}
	}, (int)req_id);
}

#elif defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS)

static bool platform_http_start(uint32_t req_id, bool is_post,
				const char *url,
				const uint8_t *body, size_t body_len)
{
	return alicehub_apple_http_start(req_id, is_post, url, body, body_len);
}

static void platform_http_cancel(uint32_t req_id)
{
	alicehub_apple_http_cancel(req_id);
}

#elif defined(__ANDROID__)

static pthread_mutex_t g_android_jni_lock = PTHREAD_MUTEX_INITIALIZER;
static JavaVM *g_android_jvm = NULL;
static jclass g_android_bridge_cls = NULL;
static jmethodID g_android_req_mid = NULL;
static jmethodID g_android_cancel_mid = NULL;

struct android_http_job {
	uint32_t req_id;
	bool is_post;
	char *url;
	uint8_t *body;
	size_t body_len;
};

static bool android_http_ensure_jni(void)
{
	pthread_mutex_lock(&g_android_jni_lock);
	if (g_android_jvm && g_android_bridge_cls && g_android_req_mid && g_android_cancel_mid) {
		pthread_mutex_unlock(&g_android_jni_lock);
		return true;
	}
	JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
	if (!env) {
		pthread_mutex_unlock(&g_android_jni_lock);
		return false;
	}
	if (!g_android_jvm) {
		if ((*env)->GetJavaVM(env, &g_android_jvm) != JNI_OK)
			g_android_jvm = NULL;
	}
	if (g_android_jvm && !g_android_bridge_cls) {
		jclass local_cls = (*env)->FindClass(env, "io/github/kichikuou/xsystem4/HttpDownloaderBridge");
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
			local_cls = NULL;
		}
		if (local_cls) {
			g_android_bridge_cls = (jclass)(*env)->NewGlobalRef(env, local_cls);
			(*env)->DeleteLocalRef(env, local_cls);
		}
	}
	if (g_android_bridge_cls && !g_android_req_mid) {
		g_android_req_mid = (*env)->GetStaticMethodID(
			env, g_android_bridge_cls, "request", "(I[B[B)[B");
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
			g_android_req_mid = NULL;
		}
	}
	if (g_android_bridge_cls && !g_android_cancel_mid) {
		g_android_cancel_mid = (*env)->GetStaticMethodID(
			env, g_android_bridge_cls, "cancel", "(I)V");
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
			g_android_cancel_mid = NULL;
		}
	}
	bool ready = g_android_jvm && g_android_bridge_cls && g_android_req_mid && g_android_cancel_mid;
	pthread_mutex_unlock(&g_android_jni_lock);
	return ready;
}

static void *android_http_worker(void *arg)
{
	struct android_http_job *job = (struct android_http_job *)arg;
	JavaVM *jvm = NULL;
	jclass cls = NULL;
	jmethodID mid = NULL;

	pthread_mutex_lock(&g_android_jni_lock);
	jvm = g_android_jvm;
	cls = g_android_bridge_cls;
	mid = g_android_req_mid;
	pthread_mutex_unlock(&g_android_jni_lock);

	bool ok = false;
	uint8_t *out_buf = NULL;
	size_t out_len = 0;

	if (jvm && cls && mid) {
		JNIEnv *env = NULL;
		bool attached = false;
		jint rc = (*jvm)->GetEnv(jvm, (void **)&env, JNI_VERSION_1_6);
		if (rc == JNI_EDETACHED) {
			if ((*jvm)->AttachCurrentThread(jvm, &env, NULL) == JNI_OK && env)
				attached = true;
			else
				env = NULL;
		} else if (rc != JNI_OK) {
			env = NULL;
		}

		if (env) {
			size_t url_len = strlen(job->url);
			jbyteArray url_arr = (*env)->NewByteArray(env, (jsize)url_len);
			jbyteArray body_arr = NULL;
			if (url_arr) {
				(*env)->SetByteArrayRegion(env, url_arr, 0, (jsize)url_len,
							   (const jbyte *)job->url);
				if (job->is_post) {
					body_arr = (*env)->NewByteArray(env, (jsize)job->body_len);
					if (body_arr && job->body_len > 0) {
						(*env)->SetByteArrayRegion(env, body_arr, 0,
									   (jsize)job->body_len,
									   (const jbyte *)job->body);
					}
				}
				if (!job->is_post || body_arr) {
					jbyteArray res = (jbyteArray)(*env)->CallStaticObjectMethod(
						env, cls, mid, (jint)job->req_id, url_arr, body_arr);
					if ((*env)->ExceptionCheck(env)) {
						(*env)->ExceptionClear(env);
						res = NULL;
					}
					if (res) {
						jsize rlen = (*env)->GetArrayLength(env, res);
						if (rlen >= 0 && (size_t)rlen <= HTTP_MAX_RESPONSE_BYTES) {
							if (rlen > 0) {
								out_buf = (uint8_t *)malloc((size_t)rlen);
								if (out_buf) {
									(*env)->GetByteArrayRegion(
										env, res, 0, rlen, (jbyte *)out_buf);
									if ((*env)->ExceptionCheck(env)) {
										(*env)->ExceptionClear(env);
										free(out_buf);
										out_buf = NULL;
									} else {
										out_len = (size_t)rlen;
										ok = true;
									}
								}
							} else {
								ok = true;
							}
						}
						(*env)->DeleteLocalRef(env, res);
					}
				}
				if (body_arr)
					(*env)->DeleteLocalRef(env, body_arr);
				(*env)->DeleteLocalRef(env, url_arr);
			}
			if (attached)
				(*jvm)->DetachCurrentThread(jvm);
		}
	}

	alicehub_xsystem4_http_complete(job->req_id, ok, out_buf, out_len);
	free(out_buf);
	free(job->url);
	free(job->body);
	free(job);
	return NULL;
}

static bool platform_http_start(uint32_t req_id, bool is_post,
				const char *url,
				const uint8_t *body, size_t body_len)
{
	if (!android_http_ensure_jni())
		return false;

	struct android_http_job *job = (struct android_http_job *)calloc(1, sizeof(*job));
	if (!job)
		return false;
	job->req_id = req_id;
	job->is_post = is_post;
	job->url = strdup(url);
	if (!job->url) {
		free(job);
		return false;
	}
	if (is_post && body_len > 0) {
		job->body = (uint8_t *)malloc(body_len);
		if (!job->body) {
			free(job->url);
			free(job);
			return false;
		}
		memcpy(job->body, body, body_len);
		job->body_len = body_len;
	}

	pthread_t tid;
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	int rc = pthread_create(&tid, &attr, android_http_worker, job);
	pthread_attr_destroy(&attr);
	if (rc != 0) {
		free(job->body);
		free(job->url);
		free(job);
		return false;
	}
	return true;
}

static void platform_http_cancel(uint32_t req_id)
{
	JavaVM *jvm = NULL;
	jclass cls = NULL;
	jmethodID mid = NULL;

	pthread_mutex_lock(&g_android_jni_lock);
	jvm = g_android_jvm;
	cls = g_android_bridge_cls;
	mid = g_android_cancel_mid;
	pthread_mutex_unlock(&g_android_jni_lock);

	if (!jvm || !cls || !mid)
		return;

	JNIEnv *env = NULL;
	bool attached = false;
	jint rc = (*jvm)->GetEnv(jvm, (void **)&env, JNI_VERSION_1_6);
	if (rc == JNI_EDETACHED) {
		if ((*jvm)->AttachCurrentThread(jvm, &env, NULL) == JNI_OK && env)
			attached = true;
		else
			env = NULL;
	} else if (rc != JNI_OK) {
		env = NULL;
	}
	if (env) {
		(*env)->CallStaticVoidMethod(env, cls, mid, (jint)req_id);
		if ((*env)->ExceptionCheck(env))
			(*env)->ExceptionClear(env);
		if (attached)
			(*jvm)->DetachCurrentThread(jvm);
	}
}

#elif defined(_WIN32)

struct winhttp_job {
	LONG refs;
	volatile LONG cancelled;
	uint32_t req_id;
	bool is_post;
	char *url;
	uint8_t *body;
	size_t body_len;
	HINTERNET volatile hRequest;
	HINTERNET volatile hConnect;
	HINTERNET volatile hSession;
};

static struct winhttp_job *g_winhttp_active = NULL;

static void winhttp_job_release(struct winhttp_job *job)
{
	if (!job)
		return;
	if (InterlockedDecrement(&job->refs) == 0) {
		free(job->url);
		free(job->body);
		free(job);
	}
}

static void winhttp_close_once(HINTERNET volatile *slot)
{
	HINTERNET h = (HINTERNET)InterlockedExchangePointer((PVOID volatile *)slot, NULL);
	if (h)
		WinHttpCloseHandle(h);
}

static unsigned __stdcall winhttp_worker(void *arg)
{
	struct winhttp_job *job = (struct winhttp_job *)arg;
	bool ok = false;
	uint8_t *out_buf = NULL;
	size_t out_len = 0;
	size_t out_cap = 0;

	int wlen = MultiByteToWideChar(CP_UTF8, 0, job->url, -1, NULL, 0);
	wchar_t *wurl = wlen > 0 ? (wchar_t *)malloc((size_t)wlen * sizeof(wchar_t)) : NULL;
	if (wurl && MultiByteToWideChar(CP_UTF8, 0, job->url, -1, wurl, wlen) > 0) {
		URL_COMPONENTSW uc;
		memset(&uc, 0, sizeof(uc));
		uc.dwStructSize = sizeof(uc);
		uc.dwSchemeLength = (DWORD)-1;
		uc.dwHostNameLength = (DWORD)-1;
		uc.dwUrlPathLength = (DWORD)-1;
		uc.dwExtraInfoLength = (DWORD)-1;

		if (WinHttpCrackUrl(wurl, 0, 0, &uc) &&
		    (uc.nScheme == INTERNET_SCHEME_HTTP || uc.nScheme == INTERNET_SCHEME_HTTPS) &&
		    uc.dwHostNameLength > 0 &&
		    !InterlockedCompareExchange(&job->cancelled, 0, 0)) {
			wchar_t *host = (wchar_t *)malloc((uc.dwHostNameLength + 1) * sizeof(wchar_t));
			size_t path_len = uc.dwUrlPathLength + uc.dwExtraInfoLength;
			wchar_t *path = (wchar_t *)malloc((path_len + 2) * sizeof(wchar_t));
			if (host && path) {
				memcpy(host, uc.lpszHostName, uc.dwHostNameLength * sizeof(wchar_t));
				host[uc.dwHostNameLength] = L'\0';
				if (path_len == 0) {
					path[0] = L'/';
					path[1] = L'\0';
				} else {
					if (uc.dwUrlPathLength > 0) {
						memcpy(path, uc.lpszUrlPath,
						       uc.dwUrlPathLength * sizeof(wchar_t));
					}
					if (uc.dwExtraInfoLength > 0) {
						memcpy(path + uc.dwUrlPathLength, uc.lpszExtraInfo,
						       uc.dwExtraInfoLength * sizeof(wchar_t));
					}
					path[path_len] = L'\0';
				}

				HINTERNET hSession = NULL;
#ifdef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
				hSession = WinHttpOpen(
					L"AliceHub",
					WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
					WINHTTP_NO_PROXY_NAME,
					WINHTTP_NO_PROXY_BYPASS, 0);
#endif
				if (!hSession) {
					hSession = WinHttpOpen(
						L"AliceHub",
						WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
						WINHTTP_NO_PROXY_NAME,
						WINHTTP_NO_PROXY_BYPASS, 0);
				}
				if (hSession) {
					InterlockedExchangePointer((PVOID volatile *)&job->hSession, hSession);
					WinHttpSetTimeouts(hSession,
							   HTTP_CONNECT_TIMEOUT_MS,
							   HTTP_CONNECT_TIMEOUT_MS,
							   HTTP_TOTAL_TIMEOUT_MS,
							   HTTP_TOTAL_TIMEOUT_MS);
#if defined(WINHTTP_OPTION_REDIRECT_POLICY) && defined(WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP)
					DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
					WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY,
							 &redirect_policy, sizeof(redirect_policy));
#endif

					HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
					if (hConnect && !InterlockedCompareExchange(&job->cancelled, 0, 0)) {
						InterlockedExchangePointer((PVOID volatile *)&job->hConnect, hConnect);
						DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS)
							? WINHTTP_FLAG_SECURE : 0;
						HINTERNET hRequest = WinHttpOpenRequest(
							hConnect,
							job->is_post ? L"POST" : L"GET",
							path, NULL, WINHTTP_NO_REFERER,
							WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
						if (hRequest && !InterlockedCompareExchange(&job->cancelled, 0, 0)) {
							InterlockedExchangePointer((PVOID volatile *)&job->hRequest, hRequest);
							const wchar_t *headers = job->is_post
								? L"Content-Type: application/x-www-form-urlencoded\r\n"
								: WINHTTP_NO_ADDITIONAL_HEADERS;
							DWORD headers_len = job->is_post ? (DWORD)-1L : 0;
							LPVOID send_body = (job->is_post && job->body_len > 0)
								? (LPVOID)job->body : WINHTTP_NO_REQUEST_DATA;
							DWORD send_len = job->is_post ? (DWORD)job->body_len : 0;

							if (WinHttpSendRequest(hRequest, headers, headers_len,
									       send_body, send_len, send_len, 0) &&
							    WinHttpReceiveResponse(hRequest, NULL)) {
								DWORD status = 0;
								DWORD status_sz = sizeof(status);
								if (WinHttpQueryHeaders(
									    hRequest,
									    WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
									    WINHTTP_HEADER_NAME_BY_INDEX,
									    &status, &status_sz, WINHTTP_NO_HEADER_INDEX) &&
								    status >= 200 && status < 300) {
									bool read_ok = true;
									for (;;) {
										if (InterlockedCompareExchange(&job->cancelled, 0, 0)) {
											read_ok = false;
											break;
										}
										DWORD avail = 0;
										if (!WinHttpQueryDataAvailable(hRequest, &avail)) {
											read_ok = false;
											break;
										}
										if (avail == 0)
											break;
										if (avail > HTTP_MAX_RESPONSE_BYTES - out_len) {
											read_ok = false;
											break;
										}
										if (out_len + avail > out_cap) {
											size_t next_cap = out_cap ? out_cap * 2 : 4096;
											while (next_cap < out_len + avail)
												next_cap *= 2;
											if (next_cap > HTTP_MAX_RESPONSE_BYTES)
												next_cap = HTTP_MAX_RESPONSE_BYTES;
											uint8_t *nb = (uint8_t *)realloc(out_buf, next_cap);
											if (!nb) {
												read_ok = false;
												break;
											}
											out_buf = nb;
											out_cap = next_cap;
										}
										DWORD got = 0;
										if (!WinHttpReadData(hRequest, out_buf + out_len, avail, &got)) {
											read_ok = false;
											break;
										}
										if (got == 0)
											break;
										out_len += got;
									}
									ok = read_ok;
								}
							}
						} else if (hRequest) {
							WinHttpCloseHandle(hRequest);
						}
					} else if (hConnect) {
						WinHttpCloseHandle(hConnect);
					}
				}
			}
			free(host);
			free(path);
		}
	}
	free(wurl);

	winhttp_close_once(&job->hRequest);
	winhttp_close_once(&job->hConnect);
	winhttp_close_once(&job->hSession);

	http_lock();
	if (g_winhttp_active == job) {
		g_winhttp_active = NULL;
		http_unlock();
		winhttp_job_release(job);
	} else {
		http_unlock();
	}

	alicehub_xsystem4_http_complete(job->req_id, ok, out_buf, out_len);
	free(out_buf);
	winhttp_job_release(job);
	return 0;
}

static bool platform_http_start(uint32_t req_id, bool is_post,
				const char *url,
				const uint8_t *body, size_t body_len)
{
	struct winhttp_job *job = (struct winhttp_job *)calloc(1, sizeof(*job));
	if (!job)
		return false;
	job->refs = 2; /* 1 for worker, 1 for g_winhttp_active */
	job->req_id = req_id;
	job->is_post = is_post;
	job->url = strdup(url);
	if (!job->url) {
		free(job);
		return false;
	}
	if (is_post && body_len > 0) {
		job->body = (uint8_t *)malloc(body_len);
		if (!job->body) {
			free(job->url);
			free(job);
			return false;
		}
		memcpy(job->body, body, body_len);
		job->body_len = body_len;
	}

	http_lock();
	struct winhttp_job *prev = g_winhttp_active;
	g_winhttp_active = job;
	http_unlock();
	if (prev) {
		InterlockedExchange(&prev->cancelled, 1);
		winhttp_close_once(&prev->hRequest);
		winhttp_close_once(&prev->hConnect);
		winhttp_job_release(prev);
	}

	uintptr_t th = _beginthreadex(NULL, 0, winhttp_worker, job, 0, NULL);
	if (th == 0) {
		http_lock();
		if (g_winhttp_active == job) {
			g_winhttp_active = NULL;
			http_unlock();
			winhttp_job_release(job);
		} else {
			http_unlock();
		}
		winhttp_job_release(job);
		return false;
	}
	CloseHandle((HANDLE)th);
	return true;
}

static void platform_http_cancel(uint32_t req_id)
{
	http_lock();
	struct winhttp_job *job = g_winhttp_active;
	if (job && job->req_id == req_id) {
		g_winhttp_active = NULL;
	} else {
		job = NULL;
	}
	http_unlock();

	if (job) {
		InterlockedExchange(&job->cancelled, 1);
		winhttp_close_once(&job->hRequest);
		winhttp_close_once(&job->hConnect);
		winhttp_job_release(job);
	}
}

#elif defined(HAVE_LIBCURL)

struct curl_job {
	atomic_int refs;
	atomic_bool cancelled;
	uint32_t req_id;
	bool is_post;
	char *url;
	uint8_t *body;
	size_t body_len;
};

struct curl_resp_buf {
	struct curl_job *job;
	uint8_t *data;
	size_t len;
	size_t cap;
	bool overflow;
};

static struct curl_job *g_curl_active = NULL;
static pthread_once_t g_curl_init_once = PTHREAD_ONCE_INIT;

#ifdef __SWITCH__
static bool g_switch_socket_owned = false;

static void switch_socket_cleanup(void)
{
	if (g_switch_socket_owned) {
		socketExit();
		g_switch_socket_owned = false;
	}
}
#endif

static void http_curl_global_init_cb(void)
{
#ifdef __SWITCH__
	if (R_SUCCEEDED(socketInitializeDefault())) {
		g_switch_socket_owned = true;
		atexit(switch_socket_cleanup);
	}
#endif
	curl_global_init(CURL_GLOBAL_DEFAULT);
}

static void curl_job_release(struct curl_job *job)
{
	if (!job)
		return;
	if (atomic_fetch_sub_explicit(&job->refs, 1, memory_order_acq_rel) == 1) {
		free(job->url);
		free(job->body);
		free(job);
	}
}

static int curl_xfer_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
			curl_off_t ultotal, curl_off_t ulnow)
{
	(void)dltotal;
	(void)dlnow;
	(void)ultotal;
	(void)ulnow;
	struct curl_job *job = (struct curl_job *)clientp;
	return atomic_load_explicit(&job->cancelled, memory_order_acquire) ? 1 : 0;
}

static size_t curl_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata)
{
	struct curl_resp_buf *rb = (struct curl_resp_buf *)userdata;
	if (atomic_load_explicit(&rb->job->cancelled, memory_order_acquire))
		return 0;
	if (size == 0 || nmemb == 0)
		return 0;
	if (nmemb > SIZE_MAX / size) {
		rb->overflow = true;
		return 0;
	}
	size_t chunk = size * nmemb;
	if (chunk > HTTP_MAX_RESPONSE_BYTES - rb->len) {
		rb->overflow = true;
		return 0;
	}
	if (rb->len + chunk > rb->cap) {
		size_t next_cap = rb->cap ? rb->cap * 2 : 4096;
		while (next_cap < rb->len + chunk)
			next_cap *= 2;
		if (next_cap > HTTP_MAX_RESPONSE_BYTES)
			next_cap = HTTP_MAX_RESPONSE_BYTES;
		uint8_t *nb = (uint8_t *)realloc(rb->data, next_cap);
		if (!nb) {
			rb->overflow = true;
			return 0;
		}
		rb->data = nb;
		rb->cap = next_cap;
	}
	memcpy(rb->data + rb->len, ptr, chunk);
	rb->len += chunk;
	return chunk;
}

static void curl_apply_linux_ca(CURL *curl)
{
#ifndef __SWITCH__
	static const char *const candidates[] = {
		"/etc/ssl/certs/ca-certificates.crt",
		"/etc/pki/tls/certs/ca-bundle.crt",
		"/etc/ssl/ca-bundle.pem",
		"/etc/ssl/cert.pem",
	};
	const char *env_ca = getenv("CURL_CA_BUNDLE");
	if (env_ca && *env_ca && access(env_ca, R_OK) == 0) {
		curl_easy_setopt(curl, CURLOPT_CAINFO, env_ca);
		return;
	}
	for (size_t i = 0; i < sizeof(candidates) / sizeof(*candidates); i++) {
		if (access(candidates[i], R_OK) == 0) {
			curl_easy_setopt(curl, CURLOPT_CAINFO, candidates[i]);
			return;
		}
	}
#else
	(void)curl;
#endif
}

static void *curl_http_worker(void *arg)
{
	struct curl_job *job = (struct curl_job *)arg;
	struct curl_resp_buf rb = { .job = job };
	bool ok = false;

	CURL *curl = curl_easy_init();
	if (curl && !atomic_load_explicit(&job->cancelled, memory_order_acquire)) {
		struct curl_slist *headers = NULL;
		curl_easy_setopt(curl, CURLOPT_URL, job->url);
		curl_easy_setopt(curl, CURLOPT_USERAGENT, "AliceHub");
		curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
		curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
		curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
		curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long)HTTP_CONNECT_TIMEOUT_MS);
		curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)HTTP_TOTAL_TIMEOUT_MS);
		curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
		curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
#if defined(LIBCURL_VERSION_NUM) && LIBCURL_VERSION_NUM >= 0x075500
		curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
		curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
		curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
		curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
		curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
		curl_easy_setopt(curl, CURLOPT_WRITEDATA, &rb);
		curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
		curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curl_xfer_cb);
		curl_easy_setopt(curl, CURLOPT_XFERINFODATA, job);
		curl_apply_linux_ca(curl);

		if (job->is_post) {
			headers = curl_slist_append(headers, "Content-Type: application/x-www-form-urlencoded");
			if (headers)
				curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
			curl_easy_setopt(curl, CURLOPT_POST, 1L);
			curl_easy_setopt(curl, CURLOPT_POSTFIELDS, job->body ? (const char *)job->body : "");
			curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)job->body_len);
		}

		CURLcode rc = curl_easy_perform(curl);
		long status = 0;
		if (rc == CURLE_OK &&
		    !rb.overflow &&
		    !atomic_load_explicit(&job->cancelled, memory_order_acquire) &&
		    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) == CURLE_OK &&
		    status >= 200 && status < 300) {
			ok = true;
		}
		if (headers)
			curl_slist_free_all(headers);
		curl_easy_cleanup(curl);
	}

	http_lock();
	if (g_curl_active == job) {
		g_curl_active = NULL;
		http_unlock();
		curl_job_release(job);
	} else {
		http_unlock();
	}

	alicehub_xsystem4_http_complete(job->req_id, ok, rb.data, rb.len);
	free(rb.data);
	curl_job_release(job);
	return NULL;
}

static bool platform_http_start(uint32_t req_id, bool is_post,
				const char *url,
				const uint8_t *body, size_t body_len)
{
	pthread_once(&g_curl_init_once, http_curl_global_init_cb);

	struct curl_job *job = (struct curl_job *)calloc(1, sizeof(*job));
	if (!job)
		return false;
	atomic_init(&job->refs, 2); /* 1 for worker, 1 for g_curl_active */
	atomic_init(&job->cancelled, false);
	job->req_id = req_id;
	job->is_post = is_post;
	job->url = strdup(url);
	if (!job->url) {
		free(job);
		return false;
	}
	if (is_post && body_len > 0) {
		job->body = (uint8_t *)malloc(body_len);
		if (!job->body) {
			free(job->url);
			free(job);
			return false;
		}
		memcpy(job->body, body, body_len);
		job->body_len = body_len;
	}

	http_lock();
	struct curl_job *prev = g_curl_active;
	g_curl_active = job;
	http_unlock();
	if (prev) {
		atomic_store_explicit(&prev->cancelled, true, memory_order_release);
		curl_job_release(prev);
	}

	pthread_t tid;
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	int rc = pthread_create(&tid, &attr, curl_http_worker, job);
	pthread_attr_destroy(&attr);
	if (rc != 0) {
		http_lock();
		if (g_curl_active == job) {
			g_curl_active = NULL;
			http_unlock();
			curl_job_release(job);
		} else {
			http_unlock();
		}
		curl_job_release(job);
		return false;
	}
	return true;
}

static void platform_http_cancel(uint32_t req_id)
{
	http_lock();
	struct curl_job *job = g_curl_active;
	if (job && job->req_id == req_id) {
		g_curl_active = NULL;
	} else {
		job = NULL;
	}
	http_unlock();

	if (job) {
		atomic_store_explicit(&job->cancelled, true, memory_order_release);
		curl_job_release(job);
	}
}

#else

static bool platform_http_start(uint32_t req_id, bool is_post,
				const char *url,
				const uint8_t *body, size_t body_len)
{
	(void)req_id;
	(void)is_post;
	(void)url;
	(void)body;
	(void)body_len;
	WARNING("HTTPDownloader: no HTTP transport available on this platform");
	return false;
}

static void platform_http_cancel(uint32_t req_id)
{
	(void)req_id;
}

#endif

/* ------------------------------------------------------------------------- */
/* External backend registration & completion API                            */
/* ------------------------------------------------------------------------- */

__attribute__((visibility("default")))
void alicehub_xsystem4_set_http_backend(alicehub_http_start_fn start_fn,
					alicehub_http_cancel_fn cancel_fn)
{
	uint32_t cancel_id = 0;
	alicehub_http_cancel_fn prev_cancel = NULL;

	http_lock();
	if (g_http.is_run && g_http.active_req_id != 0) {
		cancel_id = g_http.active_req_id;
		prev_cancel = g_http.custom_start ? g_http.custom_cancel : platform_http_cancel;
	}
	g_http.active_req_id = http_alloc_req_id_locked();
	g_http.is_run = false;
	http_clear_response_locked();
	g_http.custom_start = start_fn;
	g_http.custom_cancel = cancel_fn;
	http_unlock();

	if (cancel_id != 0 && prev_cancel)
		prev_cancel(cancel_id);
}

__attribute__((visibility("default")))
void alicehub_xsystem4_http_complete(uint32_t req_id, bool ok,
				     const uint8_t *data, size_t len)
{
	if (req_id == 0)
		return;
	if (ok && len > HTTP_MAX_RESPONSE_BYTES)
		ok = false;

	uint8_t *copy = NULL;
	if (ok && len > 0) {
		if (!data) {
			ok = false;
		} else {
			copy = (uint8_t *)malloc(len);
			if (!copy) {
				ok = false;
			} else {
				memcpy(copy, data, len);
			}
		}
	}

	http_lock();
	if (g_http.active_req_id != req_id || !g_http.is_run) {
		http_unlock();
		free(copy);
		return;
	}
	http_clear_response_locked();
	if (ok) {
		g_http.resp_buf = copy;
		g_http.resp_len = len;
		g_http.read_pos = 0;
		g_http.resp_ok = true;
		copy = NULL;
	}
	g_http.is_run = false;
	http_unlock();

	free(copy);
}

/* ------------------------------------------------------------------------- */
/* HLL functions                                                             */
/* ------------------------------------------------------------------------- */

static bool http_start_request(bool is_post, struct string *url_str, struct string *param_str)
{
	if (!url_str || !http_validate_url(url_str->text, (size_t)url_str->size))
		return false;
	size_t body_len = 0;
	const uint8_t *body = NULL;
	if (is_post && param_str && param_str->size > 0) {
		body_len = (size_t)param_str->size;
		if (body_len > HTTP_MAX_POST_BYTES)
			return false;
		body = (const uint8_t *)param_str->text;
	}

	char *url_copy = (char *)malloc((size_t)url_str->size + 1);
	if (!url_copy)
		return false;
	memcpy(url_copy, url_str->text, (size_t)url_str->size);
	url_copy[url_str->size] = '\0';

	uint32_t prev_id = 0;
	alicehub_http_cancel_fn prev_cancel = NULL;
	alicehub_http_start_fn start_fn = NULL;
	uint32_t req_id = 0;

	http_lock();
	if (g_http.is_run && g_http.active_req_id != 0) {
		prev_id = g_http.active_req_id;
		prev_cancel = g_http.custom_start ? g_http.custom_cancel : platform_http_cancel;
	}
	req_id = http_alloc_req_id_locked();
	g_http.active_req_id = req_id;
	g_http.is_run = true;
	http_clear_response_locked();
	start_fn = g_http.custom_start ? g_http.custom_start : platform_http_start;
	http_unlock();

	if (prev_id != 0 && prev_cancel)
		prev_cancel(prev_id);

	bool started = start_fn(req_id, is_post, url_copy, body, body_len);
	free(url_copy);

	if (!started) {
		http_lock();
		if (g_http.active_req_id == req_id) {
			g_http.is_run = false;
			http_clear_response_locked();
		}
		http_unlock();
		return false;
	}
	return true;
}

static bool HTTPDownloader_Get(struct string *pIURL)
{
	return http_start_request(false, pIURL, NULL);
}

static bool HTTPDownloader_Post(struct string *pIURL, struct string *pIParam)
{
	return http_start_request(true, pIURL, pIParam);
}

static bool HTTPDownloader_IsRun(void)
{
	http_lock();
	bool running = g_http.is_run;
	http_unlock();
	return running;
}

static void HTTPDownloader_Stop(void)
{
	uint32_t cancel_id = 0;
	alicehub_http_cancel_fn cancel_fn = NULL;

	http_lock();
	if (g_http.is_run && g_http.active_req_id != 0) {
		cancel_id = g_http.active_req_id;
		cancel_fn = g_http.custom_start ? g_http.custom_cancel : platform_http_cancel;
	}
	g_http.active_req_id = http_alloc_req_id_locked();
	g_http.is_run = false;
	http_clear_response_locked();
	http_unlock();

	if (cancel_id != 0 && cancel_fn)
		cancel_fn(cancel_id);
}

static void HTTPDownloader_ModuleFini(void)
{
	HTTPDownloader_Stop();
}

static int HTTPDownloader_GetReadSize(void)
{
	http_lock();
	if (g_http.is_run || !g_http.resp_ok || g_http.read_pos >= g_http.resp_len) {
		http_unlock();
		return 0;
	}
	size_t rem = g_http.resp_len - g_http.read_pos;
	http_unlock();
	return rem > (size_t)INT_MAX ? INT_MAX : (int)rem;
}

static bool HTTPDownloader_ReadString(struct string **pIString)
{
	if (!pIString)
		return false;

	http_lock();
	if (g_http.is_run || !g_http.resp_ok || g_http.read_pos >= g_http.resp_len) {
		http_unlock();
		return false;
	}
	size_t avail = g_http.resp_len - g_http.read_pos;
	struct string *out = make_string((const char *)g_http.resp_buf + g_http.read_pos,
					 (unsigned int)avail);
	g_http.read_pos = g_http.resp_len;
	http_unlock();

	if (*pIString)
		free_string(*pIString);
	*pIString = out;
	return true;
}

static bool HTTPDownloader_ReadAllString(struct string **pIString)
{
	if (!pIString)
		return false;

	http_lock();
	if (g_http.is_run || !g_http.resp_ok || g_http.resp_len == 0) {
		http_unlock();
		return false;
	}
	struct string *out = make_string((const char *)g_http.resp_buf,
					 (unsigned int)g_http.resp_len);
	g_http.read_pos = g_http.resp_len;
	http_unlock();

	if (*pIString)
		free_string(*pIString);
	*pIString = out;
	return true;
}

static bool HTTPDownloader_ReadStringUTF8ToSJIS(struct string **pIString)
{
	if (!pIString)
		return false;

	http_lock();
	if (g_http.is_run || !g_http.resp_ok || g_http.read_pos >= g_http.resp_len) {
		http_unlock();
		return false;
	}
	size_t avail = g_http.resp_len - g_http.read_pos;
	char *converted = utf2sjis((const char *)g_http.resp_buf + g_http.read_pos, avail);
	g_http.read_pos = g_http.resp_len;
	http_unlock();

	if (!converted)
		return false;
	struct string *out = cstr_to_string(converted);
	free(converted);
	if (*pIString)
		free_string(*pIString);
	*pIString = out;
	return true;
}

static bool HTTPDownloader_ReadByte(int *v)
{
	if (!v)
		return false;
	http_lock();
	if (g_http.is_run || !g_http.resp_ok || g_http.read_pos >= g_http.resp_len) {
		http_unlock();
		*v = 0;
		return false;
	}
	*v = (int)g_http.resp_buf[g_http.read_pos++];
	http_unlock();
	return true;
}

static bool HTTPDownloader_ReadInt(int *v)
{
	if (!v)
		return false;
	http_lock();
	if (g_http.is_run || !g_http.resp_ok || g_http.resp_len - g_http.read_pos < 4) {
		http_unlock();
		*v = 0;
		return false;
	}
	int32_t val = 0;
	memcpy(&val, g_http.resp_buf + g_http.read_pos, 4);
	g_http.read_pos += 4;
	http_unlock();
	*v = (int)val;
	return true;
}

static bool HTTPDownloader_ReadFloat(float *v)
{
	if (!v)
		return false;
	http_lock();
	if (g_http.is_run || !g_http.resp_ok || g_http.resp_len - g_http.read_pos < 4) {
		http_unlock();
		*v = 0.0f;
		return false;
	}
	float val = 0.0f;
	memcpy(&val, g_http.resp_buf + g_http.read_pos, 4);
	g_http.read_pos += 4;
	http_unlock();
	*v = val;
	return true;
}

static bool HTTPDownloader_UTF8ToSJIS(struct string **pIString)
{
	if (!pIString || !*pIString)
		return false;
	if ((*pIString)->size <= 0)
		return true;
	char *converted = utf2sjis((*pIString)->text, (size_t)(*pIString)->size);
	if (!converted)
		return false;
	struct string *out = cstr_to_string(converted);
	free(converted);
	free_string(*pIString);
	*pIString = out;
	return true;
}

static bool HTTPDownloader_SJISToUTF8(struct string **pIString)
{
	if (!pIString || !*pIString)
		return false;
	if ((*pIString)->size <= 0)
		return true;
	char *converted = sjis2utf((*pIString)->text, (size_t)(*pIString)->size);
	if (!converted)
		return false;
	struct string *out = cstr_to_string(converted);
	free(converted);
	free_string(*pIString);
	*pIString = out;
	return true;
}

static bool http_is_unreserved(unsigned char c)
{
	return (c >= 'A' && c <= 'Z') ||
	       (c >= 'a' && c <= 'z') ||
	       (c >= '0' && c <= '9') ||
	       c == '-' || c == '_' || c == '.' || c == '~';
}

static int http_hex_val(unsigned char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}

static bool HTTPDownloader_EncodeString(struct string **pIString)
{
	static const char hex[] = "0123456789ABCDEF";
	if (!pIString || !*pIString)
		return false;
	size_t n = (size_t)(*pIString)->size;
	if (n == 0)
		return true;
	if (n > SIZE_MAX / 3 - 1)
		return false;
	char *buf = (char *)malloc(n * 3 + 1);
	if (!buf)
		return false;
	size_t out_len = 0;
	const unsigned char *src = (const unsigned char *)(*pIString)->text;
	for (size_t i = 0; i < n; i++) {
		unsigned char c = src[i];
		if (http_is_unreserved(c)) {
			buf[out_len++] = (char)c;
		} else {
			buf[out_len++] = '%';
			buf[out_len++] = hex[(c >> 4) & 0xF];
			buf[out_len++] = hex[c & 0xF];
		}
	}
	buf[out_len] = '\0';
	struct string *out = make_string(buf, (unsigned int)out_len);
	free(buf);
	free_string(*pIString);
	*pIString = out;
	return true;
}

static bool HTTPDownloader_DecodeString(struct string **pIString)
{
	if (!pIString || !*pIString)
		return false;
	size_t n = (size_t)(*pIString)->size;
	if (n == 0)
		return true;
	char *buf = (char *)malloc(n + 1);
	if (!buf)
		return false;
	size_t out_len = 0;
	const unsigned char *src = (const unsigned char *)(*pIString)->text;
	for (size_t i = 0; i < n; i++) {
		if (src[i] == '%' && i + 2 < n) {
			int hi = http_hex_val(src[i + 1]);
			int lo = http_hex_val(src[i + 2]);
			if (hi >= 0 && lo >= 0) {
				buf[out_len++] = (char)((hi << 4) | lo);
				i += 2;
				continue;
			}
		} else if (src[i] == '+') {
			buf[out_len++] = ' ';
			continue;
		}
		buf[out_len++] = (char)src[i];
	}
	buf[out_len] = '\0';
	struct string *out = make_string(buf, (unsigned int)out_len);
	free(buf);
	free_string(*pIString);
	*pIString = out;
	return true;
}

HLL_LIBRARY(HTTPDownloader,
	    HLL_EXPORT(_ModuleFini, HTTPDownloader_ModuleFini),
	    HLL_EXPORT(Get, HTTPDownloader_Get),
	    HLL_EXPORT(Post, HTTPDownloader_Post),
	    HLL_EXPORT(IsRun, HTTPDownloader_IsRun),
	    HLL_EXPORT(Stop, HTTPDownloader_Stop),
	    HLL_EXPORT(GetReadSize, HTTPDownloader_GetReadSize),
	    HLL_EXPORT(ReadAllString, HTTPDownloader_ReadAllString),
	    HLL_EXPORT(ReadByte, HTTPDownloader_ReadByte),
	    HLL_EXPORT(ReadInt, HTTPDownloader_ReadInt),
	    HLL_EXPORT(ReadFloat, HTTPDownloader_ReadFloat),
	    HLL_EXPORT(ReadString, HTTPDownloader_ReadString),
	    HLL_EXPORT(ReadStringUTF8ToSJIS, HTTPDownloader_ReadStringUTF8ToSJIS),
	    HLL_EXPORT(UTF8ToSJIS, HTTPDownloader_UTF8ToSJIS),
	    HLL_EXPORT(SJISToUTF8, HTTPDownloader_SJISToUTF8),
	    HLL_EXPORT(EncodeString, HTTPDownloader_EncodeString),
	    HLL_EXPORT(DecodeString, HTTPDownloader_DecodeString));
