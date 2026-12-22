#ifndef ALICEHUB_GAME_TRANSLATION_H
#define ALICEHUB_GAME_TRANSLATION_H

#ifdef _WIN32
#pragma push_macro("ERROR")
#pragma push_macro("NOGDI")
#pragma push_macro("NOMINMAX")
#undef ERROR
#define NOGDI
#define NOMINMAX
#include <windows.h>
#pragma pop_macro("NOMINMAX")
#pragma pop_macro("NOGDI")
#pragma pop_macro("ERROR")
#else
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#endif
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define ALICEHUB_TRANSLATION_MAX 8192
#define ALICEHUB_TRANSLATION_PIPE_TIMEOUT_MS 300

static inline int alicehub_translation_mode(void)
{
	static int mode = -1;
	if (mode < 0) {
		const char *name = getenv("ALICEHUB_TRANSLATION_MODE");
		mode = !name || !getenv("ALICEHUB_TRANSLATION_PIPE") ? 0 :
			!strcmp(name, "inject") ? 'I' : !strcmp(name, "subtitles") ? 'S' : 0;
	}
	return mode;
}

#ifdef _WIN32
static inline char *alicehub_translation_request(char kind, const char *text, bool (*pump)(void))
{
	if (!text || !*text || !alicehub_translation_mode())
		return NULL;
	size_t len = strlen(text);
	if (len > ALICEHUB_TRANSLATION_MAX)
		return NULL;
	const char *name = getenv("ALICEHUB_TRANSLATION_PIPE");
	if (strlen(name) != 53 || strncmp(name, "AliceHub-translation-", 21) ||
		strspn(name + 21, "0123456789abcdef") != 32)
		return NULL;
	char path[64] = "\\\\.\\pipe\\";
	strcat(path, name);
	HANDLE pipe = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
	if (pipe == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PIPE_BUSY) {
		if (WaitNamedPipeA(path, ALICEHUB_TRANSLATION_PIPE_TIMEOUT_MS))
			pipe = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
	}
	if (pipe == INVALID_HANDLE_VALUE)
		return NULL;
	OVERLAPPED io = {0};
	io.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
	if (!io.hEvent) {
		CloseHandle(pipe);
		return NULL;
	}
	char buffer[ALICEHUB_TRANSLATION_MAX + 1];
	buffer[0] = kind;
	memcpy(buffer + 1, text, len);
	DWORD count = 0;
	BOOL ok = WriteFile(pipe, buffer, (DWORD)len + 1, &count, &io);
	if (!ok && GetLastError() == ERROR_IO_PENDING) {
		if (WaitForSingleObject(io.hEvent, ALICEHUB_TRANSLATION_PIPE_TIMEOUT_MS) != WAIT_OBJECT_0)
			CancelIo(pipe);
		ok = GetOverlappedResult(pipe, &io, &count, TRUE);
	}
	char *result = NULL;
	if (ok && kind != 'S' && kind != 'P') {
		ResetEvent(io.hEvent);
		ok = ReadFile(pipe, buffer, ALICEHUB_TRANSLATION_MAX, &count, &io);
		if (!ok && GetLastError() == ERROR_IO_PENDING) {
			const char *timeout = getenv("ALICEHUB_TRANSLATION_TIMEOUT");
			int seconds = timeout ? atoi(timeout) : 20;
			DWORD budget = kind == 'C' ? 100 : (seconds >= 5 && seconds <= 60 ? seconds + 1 : 21) * 1000;
			DWORD start = GetTickCount();
			while (WaitForSingleObject(io.hEvent, 15) == WAIT_TIMEOUT) {
				if (GetTickCount() - start >= budget || (pump && !pump())) {
					CancelIo(pipe);
					break;
				}
			}
			ok = GetOverlappedResult(pipe, &io, &count, TRUE);
		}
		if (ok && count && !memchr(buffer, 0, count)) {
			result = (char *)malloc(count + 1);
			if (result) {
				memcpy(result, buffer, count);
				result[count] = '\0';
			}
		}
	}
	CloseHandle(io.hEvent);
	CloseHandle(pipe);
	return result;
}

#else /* POSIX: AliceHub KDE client, AF_UNIX stream socket with length framing. */

static inline uint64_t alicehub_translation_now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

/* Waits for fd readiness in 15 ms slices so the caller can keep pumping events. */
static inline bool alicehub_translation_wait(int fd, short events, uint64_t deadline, bool (*pump)(void))
{
	for (;;) {
		struct pollfd p = { fd, events, 0 };
		int r = poll(&p, 1, 15);
		if (r > 0)
			return (p.revents & events) != 0;
		if (r < 0 && errno != EINTR)
			return false;
		if (alicehub_translation_now_ms() >= deadline || (pump && !pump()))
			return false;
	}
}

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static inline bool alicehub_translation_io(int fd, char *buf, size_t len, bool writing, uint64_t deadline, bool (*pump)(void))
{
	size_t done = 0;
	while (done < len) {
		if (!alicehub_translation_wait(fd, writing ? POLLOUT : POLLIN, deadline, pump))
			return false;
		ssize_t n = writing ? send(fd, buf + done, len - done, MSG_NOSIGNAL) : recv(fd, buf + done, len - done, 0);
		if (n < 0 && (errno == EINTR || errno == EAGAIN))
			continue;
		if (n <= 0)
			return false;
		done += (size_t)n;
	}
	return true;
}

/* Socket path must be absolute and end in AliceHub-translation-<32 hex>.sock. */
static inline bool alicehub_translation_valid_path(const char *path)
{
	if (!path || path[0] != '/')
		return false;
	size_t len = strlen(path);
	if (len >= sizeof(((struct sockaddr_un *)0)->sun_path))
		return false;
	const char *base = strrchr(path, '/') + 1;
	return strlen(base) == 58 && !strncmp(base, "AliceHub-translation-", 21) &&
		strspn(base + 21, "0123456789abcdef") == 32 && !strcmp(base + 53, ".sock");
}

static inline char *alicehub_translation_request(char kind, const char *text, bool (*pump)(void))
{
	if (!text || !*text || !alicehub_translation_mode())
		return NULL;
	size_t len = strlen(text);
	if (len > ALICEHUB_TRANSLATION_MAX)
		return NULL;
	const char *name = getenv("ALICEHUB_TRANSLATION_PIPE");
	if (!alicehub_translation_valid_path(name))
		return NULL;
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0)
		return NULL;
	(void)fcntl(fd, F_SETFD, FD_CLOEXEC);
	int fl = fcntl(fd, F_GETFL, 0);
	if (fl >= 0)
		(void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
#ifdef SO_NOSIGPIPE
	int nosig = 1;
	(void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof(nosig));
#endif
	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	memcpy(addr.sun_path, name, strlen(name));
	uint64_t start = alicehub_translation_now_ms();
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 &&
	    (errno != EINPROGRESS || !alicehub_translation_wait(fd, POLLOUT, start + ALICEHUB_TRANSLATION_PIPE_TIMEOUT_MS, NULL))) {
		close(fd);
		return NULL;
	}
	char buffer[ALICEHUB_TRANSLATION_MAX + 5];
	uint32_t frame = (uint32_t)len + 1;
	buffer[0] = (char)(frame & 0xff);
	buffer[1] = (char)((frame >> 8) & 0xff);
	buffer[2] = (char)((frame >> 16) & 0xff);
	buffer[3] = (char)((frame >> 24) & 0xff);
	buffer[4] = kind;
	memcpy(buffer + 5, text, len);
	char *result = NULL;
	if (alicehub_translation_io(fd, buffer, len + 5, true, start + 200, NULL) && kind != 'S' && kind != 'P') {
		const char *timeout = getenv("ALICEHUB_TRANSLATION_TIMEOUT");
		int seconds = timeout ? atoi(timeout) : 20;
		uint64_t budget = kind == 'C' ? 100 : (uint64_t)(seconds >= 5 && seconds <= 60 ? seconds + 1 : 21) * 1000u;
		uint64_t deadline = alicehub_translation_now_ms() + budget;
		unsigned char hdr[4];
		if (alicehub_translation_io(fd, (char *)hdr, 4, false, deadline, pump)) {
			uint32_t count = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8) | ((uint32_t)hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
			if (count > 0 && count <= ALICEHUB_TRANSLATION_MAX &&
			    alicehub_translation_io(fd, buffer, count, false, deadline, pump) && !memchr(buffer, 0, count)) {
				result = (char *)malloc(count + 1);
				if (result) {
					memcpy(result, buffer, count);
					result[count] = '\0';
				}
			}
		}
	}
	close(fd);
	return result;
}
#endif /* _WIN32 */

#endif
