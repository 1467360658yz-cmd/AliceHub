#ifndef ALICEHUB_MANUAL_WIN32_H
#define ALICEHUB_MANUAL_WIN32_H

#include <stdbool.h>
#include <stdint.h>
#include <windows.h>
#include <shellapi.h>

static inline bool open_manual_win32(const wchar_t *path)
{
	return (INT_PTR)ShellExecuteW(NULL, L"open", path, NULL, NULL, SW_SHOWNORMAL) > 32;
}

#endif
