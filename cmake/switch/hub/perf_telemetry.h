#ifndef ALICEHUB_PERF_TELEMETRY_H
#define ALICEHUB_PERF_TELEMETRY_H

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOGDI
#define NOGDI
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

static void perf_json_string(FILE *out, const char *text)
{
	fputc('"', out);
	for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
		if (*p == '"' || *p == '\\')
			fprintf(out, "\\%c", *p);
		else if (*p < 32)
			fprintf(out, "\\u%04x", (unsigned)*p);
		else
			fputc(*p, out);
	}
	fputc('"', out);
}

static int perf_compare_times(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;
	return (x > y) - (x < y);
}

static void perf_record_present(const char *engine, const char *renderer)
{
	enum { capacity = 120 };
	static double recent[capacity];
	static Uint64 previous, published, frames;
	static unsigned count, cursor;
	const char *path = SDL_getenv("ALICEHUB_PERF_TELEMETRY_FILE");
	if (!path || !*path)
		return;

	Uint64 now = SDL_GetPerformanceCounter(), freq = SDL_GetPerformanceFrequency();
	++frames;
	if (previous && now > previous) {
		if (now - previous >= freq * 3) {
			count = cursor = 0;
		} else {
			recent[cursor] = (now - previous) * 1000.0 / freq;
			cursor = (cursor + 1) % capacity;
			if (count < capacity)
				++count;
		}
	}
	previous = now;
	if (!count || (published && now - published < freq / 4))
		return;
	published = now;

	double sorted[capacity], sum = 0, tail_sum = 0;
	for (unsigned i = 0; i < count; ++i) {
		sorted[i] = recent[(cursor + capacity - count + i) % capacity];
		sum += sorted[i];
	}
	qsort(sorted, count, sizeof(double), perf_compare_times);
	unsigned tail = (count + 99) / 100;
	for (unsigned i = count - tail; i < count; ++i)
		tail_sum += sorted[i];

#ifdef _WIN32
	unsigned long pid = GetCurrentProcessId();
	FILETIME wall;
	GetSystemTimeAsFileTime(&wall);
	Uint64 unix_ms = (((Uint64)wall.dwHighDateTime << 32 | wall.dwLowDateTime)
		- 116444736000000000ULL) / 10000;
#else
	unsigned long pid = (unsigned long)getpid();
	struct timespec wall;
	if (clock_gettime(CLOCK_REALTIME, &wall))
		return;
	Uint64 unix_ms = (Uint64)wall.tv_sec * 1000 + wall.tv_nsec / 1000000;
#endif
	char tmp[4096];
	int length = snprintf(tmp, sizeof(tmp), "%s.%lu.tmp", path, pid);
	if (length < 0 || (size_t)length >= sizeof(tmp))
		return;
#ifdef _WIN32
	wchar_t wide_tmp[4096], wide_path[4096];
	if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, tmp, -1, wide_tmp, 4096) ||
	    !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide_path, 4096))
		return;
	FILE *out = _wfopen(wide_tmp, L"wb");
#else
	FILE *out = fopen(tmp, "wb");
#endif
	if (!out)
		return;
	fprintf(out, "{\"engine\":\"%s\",\"pid\":%lu,\"renderer\":", engine, pid);
	perf_json_string(out, renderer ? renderer : "Unknown");
	fprintf(out, ",\"fps\":%.6f,\"avg_frame_ms\":%.6f,\"one_percent_low_fps\":%.6f,"
		"\"p95_frame_ms\":%.6f,\"max_frame_ms\":%.6f,\"total_frames\":%llu,"
		"\"updated_at_ms\":%llu,\"recent_frame_times_ms\":[",
		count * 1000.0 / sum, sum / count, tail * 1000.0 / tail_sum,
		sorted[(count * 95 + 99) / 100 - 1], sorted[count - 1],
		(unsigned long long)frames, (unsigned long long)unix_ms);
	for (unsigned i = 0; i < count; ++i)
		fprintf(out, "%s%.6f", i ? "," : "", recent[(cursor + capacity - count + i) % capacity]);
	fputs("]}\n", out);
	int failed = ferror(out);
	failed |= fclose(out) != 0;
#ifdef _WIN32
	if (failed || !MoveFileExW(wide_tmp, wide_path, MOVEFILE_REPLACE_EXISTING))
		DeleteFileW(wide_tmp);
#else
	if (failed || rename(tmp, path))
		remove(tmp);
#endif
}

static inline void perf_record_sdl_present(const char *engine, SDL_Renderer *renderer)
{
	if (SDL_getenv("ALICEHUB_PERF_TELEMETRY_FILE")) {
		SDL_RendererInfo info;
		perf_record_present(engine, SDL_GetRendererInfo(renderer, &info) == 0 ? info.name : NULL);
	}
}

#endif
