/*
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.
*/
/*
 * kplog_win.c: the Windows side of the logging framework: the lock, the clock, the log file, and the facts about the
 * machine. See qcommon/kplog_os.h.
 */
#include "../qcommon/qcommon.h"
#include "../qcommon/kplog.h"
#include "../qcommon/kplog_os.h"
#include "winquake.h"
#include <intrin.h>		// __cpuid

static CRITICAL_SECTION	log_cs;
static LARGE_INTEGER	log_t0, log_freq;
static kplog_file_t		log_file;

void KPLog_OsLockInit (void)	{ InitializeCriticalSection (&log_cs); }
void KPLog_OsLock (void)		{ EnterCriticalSection (&log_cs); }
void KPLog_OsUnlock (void)		{ LeaveCriticalSection (&log_cs); }

void KPLog_OsClockStart (void)
{
	QueryPerformanceFrequency (&log_freq);
	QueryPerformanceCounter (&log_t0);
}

double KPLog_OsClock (void)
{
	LARGE_INTEGER	t;

	QueryPerformanceCounter (&t);
	return (double)(t.QuadPart - log_t0.QuadPart) / (double)log_freq.QuadPart;
}

int64_t KPLog_OsWallMs (void)
{
	FILETIME		ft;
	ULARGE_INTEGER	t;

	GetSystemTimeAsFileTime (&ft);		// 100 ns units since 1601
	t.LowPart = ft.dwLowDateTime;
	t.HighPart = ft.dwHighDateTime;
	return (int64_t)((t.QuadPart - 116444736000000000ULL) / 10000);
}

kplog_file_t *KPLog_OsFileCreate (const char *path)
{
	log_file.h = CreateFileA (path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	return log_file.h != INVALID_HANDLE_VALUE ? &log_file : NULL;
}

int KPLog_OsFileRename (const char *path, const char *to)
{
	return MoveFileExA (path, to, MOVEFILE_REPLACE_EXISTING) || GetLastError () != ERROR_SHARING_VIOLATION;
}

void KPLog_OsFileWrite (kplog_file_t *file, const char *s, int len)
{
	DWORD	written;

	WriteFile (file->h, s, len, &written, NULL);
}

void KPLog_OsFileClose (kplog_file_t *file)	{ CloseHandle (file->h); }
unsigned KPLog_OsLastError (void)			{ return (unsigned)GetLastError (); }

const char *KPLog_OsHome (void)	{ return getenv ("USERPROFILE"); }
const char *KPLog_OsUser (void)	{ return getenv ("USERNAME"); }

// Windows' compatibility fixes are DLLs it loads into a process it has an entry for (chosen by executable name and the
// files beside it); which of them are loaded, comma separated, or "-"
const char *KPLog_ShimDlls (void)
{
	static const char	*dlls[] = { "AcGenral", "AcSpecfc", "AcLayers", "AcXtrnal", "AcWinRT" };
	static char			list[80];
	char				name[32];
	int					i;

	list[0] = 0;
	for (i = 0; i < (int)(sizeof(dlls) / sizeof(dlls[0])); i++)
	{
		sprintf (name, "%s.dll", dlls[i]);
		if (!GetModuleHandleA (name))
			continue;
		if (list[0])
			strcat (list, ",");
		strcat (list, dlls[i]);
	}
	if (!list[0])
		strcpy (list, "-");
	return list;
}

void KPLog_Module (const char *what, void *module)
{
	char	path[MAX_PATH];

	if (GetModuleFileNameA ((HMODULE)module, path, sizeof(path)))
		KPLog_ModuleEvent (what, path, module ? (uintptr_t)module : (uintptr_t)GetModuleHandle (NULL));
}

int KPLog_OsVersion (OSVERSIONINFOW *v)
{
	typedef LONG (WINAPI *rtlgetversion_t) (OSVERSIONINFOW *);
	rtlgetversion_t	rgv = (rtlgetversion_t)GetProcAddress (GetModuleHandleA ("ntdll.dll"), "RtlGetVersion");

	memset (v, 0, sizeof(*v));
	v->dwOSVersionInfoSize = sizeof(*v);
	return rgv && rgv (v) == 0;
}

void KPLog_OsFacts (void)
{
	OSVERSIONINFOW		ov;
	MEMORYSTATUSEX		ms;
	SYSTEM_INFO			si;
	int					regs[4];
	char				brand[49];
	char				cmdline[1000];
	SYSTEMTIME			lt;

	GetLocalTime (&lt);
	// the wide copy: WinMain's ParseCommandLine cuts the narrow one into arguments with NULs in place
	cmdline[0] = 0;
	WideCharToMultiByte (CP_ACP, 0, GetCommandLineW (), -1, cmdline, sizeof(cmdline) - 1, NULL, NULL);
	cmdline[sizeof(cmdline) - 1] = 0;
	KPLog_Header ("process", "date=%04d-%02d-%02dT%02d:%02d:%02d pid=%u cmdline=%s", lt.wYear, lt.wMonth, lt.wDay,
		lt.wHour, lt.wMinute, lt.wSecond, (unsigned)GetCurrentProcessId (), KPLog_Q (cmdline));

	KPLog_OsVersion (&ov);

	memset (brand, 0, sizeof(brand));
	__cpuid (regs, 0x80000000);
	if ((unsigned)regs[0] >= 0x80000004)
	{
		__cpuid ((int *)(brand + 0), 0x80000002);
		__cpuid ((int *)(brand + 16), 0x80000003);
		__cpuid ((int *)(brand + 32), 0x80000004);
	}
	GetSystemInfo (&si);
	ms.dwLength = sizeof(ms);
	GlobalMemoryStatusEx (&ms);
	KPLog_Header ("system", "os=%u.%u.%u cpu=%s threads=%u ram_mb=%u", (unsigned)ov.dwMajorVersion, (unsigned)ov.dwMinorVersion,
		(unsigned)ov.dwBuildNumber, KPLog_Q (brand), (unsigned)si.dwNumberOfProcessors, (unsigned)(ms.ullTotalPhys >> 20));

	// Windows' compatibility fixes, which it applies by executable name (and files beside it): the original game's entry
	// blocks Alt+Tab and changes raw input and OpenGL, so a log should say whether they are in this process
	{
		char	exe[MAX_PATH], layer[256], *base;
		DWORD	n;

		exe[0] = 0;
		GetModuleFileNameA (NULL, exe, sizeof(exe));
		exe[sizeof(exe) - 1] = 0;
		base = strrchr (exe, '\\');
		base = base ? base + 1 : exe;
		n = GetEnvironmentVariableA ("__COMPAT_LAYER", layer, sizeof(layer));
		if (!n || n >= sizeof(layer))
			strcpy (layer, "-");
		KPLog_Header ("compat", "exe=%s shim_dlls=%s compat_layer=%s", KPLog_Q (base), KPLog_ShimDlls (), KPLog_Q (layer));
	}
	KPLog_Module ("kingpin.exe", NULL);
}
