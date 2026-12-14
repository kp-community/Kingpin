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
// the replay host's Windows layer
#include <windows.h>
#include <direct.h>
#include <GL/gl.h>
#include <stdlib.h>
#include <float.h>
#include "kpreplay.h"

const char	host_os[] = "windows";

void Host_Mkdir (const char *path)
{
	_mkdir (path);
}

void *Host_LoadLibrary (const char *path)
{
	HMODULE	lib = LoadLibraryA (path);

	if (!lib)
		fprintf (stderr, "kpreplay: cannot load %s (error %lu)\n", path, GetLastError ());
	return lib;
}

void Host_FreeLibrary (void *library)
{
	FreeLibrary (library);
}

void *Host_GetProcAddress (void *library, const char *name)
{
	return (void *)GetProcAddress (library, name);
}

static LONG WINAPI Fault (EXCEPTION_POINTERS *e)
{
	HMODULE	m = NULL;
	char	name[MAX_PATH] = "?", what[MAX_PATH + 100];
	void	*at = e->ExceptionRecord->ExceptionAddress;

	GetModuleHandleExA (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, at, &m);
	if (m)
		GetModuleFileNameA (m, name, sizeof (name));
	snprintf (what, sizeof (what), "%08lx at %s+%tx", e->ExceptionRecord->ExceptionCode, name,
		m ? (char *)at - (char *)m : (ptrdiff_t)0);
	Play_Fault (what);
	_Exit (REPLAY_FAULT);
}

// a fault ends the replay with its own exit code (no error dialog)
void Host_CatchFaults (void)
{
	SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
	SetUnhandledExceptionFilter (Fault);
}

// Init's arguments: the program's instance and a window procedure (the renderer makes its own window)
void Host_WindowArgs (void **hinstance, void **wndproc)
{
	*hinstance = GetModuleHandleA (NULL);
	*wndproc = (void *)DefWindowProcA;
}

void Host_PumpMessages (void)
{
	MSG	msg;

	while (PeekMessageA (&msg, NULL, 0, 0, PM_REMOVE))
	{
		TranslateMessage (&msg);
		DispatchMessageA (&msg);
	}
}

// size bytes that end where a no-access page starts; *block is what Host_GuardFree releases
void *Host_GuardAlloc (size_t size, void **block)
{
	SYSTEM_INFO	si;
	size_t		page, n;
	DWORD		old;
	char		*b;

	GetSystemInfo (&si);
	page = si.dwPageSize;
	n = (size + page - 1) / page * page + page;
	b = VirtualAlloc (NULL, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
	if (!b || !VirtualProtect (b + n - page, page, PAGE_NOACCESS, &old))
	{
		fprintf (stderr, "kpreplay: no guard page (error %lu)\n", GetLastError ());
		_Exit (REPLAY_FAULT);
	}
	*block = b;
	return b + n - page - size;
}

void Host_GuardFree (void *block)
{
	if (block)
		VirtualFree (block, 0, MEM_RELEASE);
}

// ---- the recorded clock: the renderer's imports of timeGetTime and the performance counter are pointed here ----

static DWORD WINAPI Clock_timeGetTime (void)
{
	return Imp_ClockTime ();
}

static BOOL WINAPI Clock_QueryPerformanceCounter (LARGE_INTEGER *c)
{
	long long	recorded = Imp_ClockCounter ();

	if (!recorded)
		return QueryPerformanceCounter (c);
	c->QuadPart = recorded;
	return TRUE;
}

static BOOL WINAPI Clock_QueryPerformanceFrequency (LARGE_INTEGER *f)
{
	long long	recorded = Imp_ClockFrequency ();

	if (!recorded)
		return QueryPerformanceFrequency (f);
	f->QuadPart = recorded;
	return TRUE;
}

// replaces the import dll!name of module m with fn; false when the module does not import it
static qboolean PatchImport (HMODULE m, const char *dll, const char *name, void *fn)
{
	unsigned char				*base = (unsigned char *)m;
	IMAGE_NT_HEADERS			*nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	IMAGE_DATA_DIRECTORY		*dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	IMAGE_IMPORT_DESCRIPTOR		*d;
	IMAGE_THUNK_DATA			*names, *addrs;
	DWORD						old;

	if (!dir->VirtualAddress)
		return false;
	for (d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir->VirtualAddress); d->Name; d++)
	{
		if (_stricmp ((char *)base + d->Name, dll))
			continue;
		names = (IMAGE_THUNK_DATA *)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
		addrs = (IMAGE_THUNK_DATA *)(base + d->FirstThunk);
		for (; names->u1.AddressOfData; names++, addrs++)
		{
			if (IMAGE_SNAP_BY_ORDINAL (names->u1.Ordinal)
				|| strcmp ((char *)((IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData))->Name, name))
				continue;
			if (!VirtualProtect (&addrs->u1.Function, sizeof (addrs->u1.Function), PAGE_READWRITE, &old))
			{
				printf ("cannot patch the renderer's import of %s (error %lu)\n", name, GetLastError ());
				return false;
			}
			addrs->u1.Function = (ULONG_PTR)fn;
			VirtualProtect (&addrs->u1.Function, sizeof (addrs->u1.Function), old, &old);
			return true;
		}
	}
	return false;
}

// ---- the window: unless --show-window, the renderer's window stays hidden and takes no focus ----

static HWND WINAPI Window_CreateWindowExA (DWORD ex_style, LPCSTR class_name, LPCSTR title, DWORD style, int x, int y,
	int width, int height, HWND parent, HMENU menu, HINSTANCE instance, LPVOID param)
{
	return CreateWindowExA (ex_style, class_name, title, style & ~WS_VISIBLE, x, y, width, height, parent, menu, instance,
		param);
}

static BOOL WINAPI Window_ShowWindow (HWND window, int show)
{
	return show == SW_HIDE ? ShowWindow (window, show) : FALSE;
}

static BOOL WINAPI Window_SetForegroundWindow (HWND window)
{
	return TRUE;
}

static HWND WINAPI Window_SetFocus (HWND window)
{
	return NULL;
}

// points the renderer's clock imports at the recorded clock and, unless --show-window, its window imports at the
// hidden window's; each patch is logged
void Host_HookImports (void *library)
{
	static const struct
	{
		const char	*dll, *name;
		void		*fn;
		qboolean	window;
	} hooks[] =
	{
		{ "WINMM.dll", "timeGetTime", (void *)Clock_timeGetTime, false },
		{ "KERNEL32.dll", "QueryPerformanceCounter", (void *)Clock_QueryPerformanceCounter, false },
		{ "KERNEL32.dll", "QueryPerformanceFrequency", (void *)Clock_QueryPerformanceFrequency, false },
		{ "USER32.dll", "CreateWindowExA", (void *)Window_CreateWindowExA, true },
		{ "USER32.dll", "ShowWindow", (void *)Window_ShowWindow, true },
		{ "USER32.dll", "SetForegroundWindow", (void *)Window_SetForegroundWindow, true },
		{ "USER32.dll", "SetFocus", (void *)Window_SetFocus, true }
	};
	size_t	i;

	for (i = 0; i < sizeof (hooks) / sizeof (hooks[0]); i++)
	{
		if (hooks[i].window && opt.show_window)
			continue;
		Rec_Log ("%s: %s\n", hooks[i].name, PatchImport (library, hooks[i].dll, hooks[i].name, hooks[i].fn) ?
			"patched" : "the system's (not imported)");
	}
}

// ---- the floating-point state: the engine's x87 precision is part of what the renderer computes with ----

#if KP_MSVC_X86
// the recorded x87 control word and MXCSR, set through the CRT field by field: exception masks, x87 precision, rounding
// and the SSE denormal modes
#define X87_MASKS		(_MCW_EM | _MCW_PC | _MCW_RC)
#define SSE_MASKS		(_MCW_EM | _MCW_RC | _MCW_DN)

static unsigned	host_x87, host_sse;

// the six exception mask bits (invalid, denormal, zero divide, overflow, underflow, inexact; the same order in the
// control word and in MXCSR) from bit 0 of bits
static unsigned ExceptionMasks (unsigned bits)
{
	static const unsigned	em[] = { _EM_INVALID, _EM_DENORMAL, _EM_ZERODIVIDE, _EM_OVERFLOW, _EM_UNDERFLOW, _EM_INEXACT };
	unsigned				crt = 0;
	size_t					i;

	for (i = 0; i < sizeof (em) / sizeof (em[0]); i++)
		if (bits >> i & 1)
			crt |= em[i];
	return crt;
}

static const unsigned	rounding[] = { _RC_NEAR, _RC_DOWN, _RC_UP, _RC_CHOP };

static unsigned X87State (unsigned short cw)
{
	static const unsigned	precision[] = { _PC_24, _PC_24, _PC_53, _PC_64 };		// 1 is a reserved value

	return ExceptionMasks (cw) | precision[cw >> 8 & 3] | rounding[cw >> 10 & 3];
}

static unsigned SSEState (unsigned mxcsr)
{
	// indexed by flush to zero (bit 15) and denormals are zero (bit 6)
	static const unsigned	denormals[] = { _DN_SAVE, _DN_FLUSH_OPERANDS_SAVE_RESULTS, _DN_SAVE_OPERANDS_FLUSH_RESULTS,
		_DN_FLUSH };

	return ExceptionMasks (mxcsr >> 7) | rounding[mxcsr >> 13 & 3] | denormals[(mxcsr >> 15 & 1) << 1 | (mxcsr >> 6 & 1)];
}

static void SetState (unsigned x87, unsigned sse)
{
	unsigned	x87_now, sse_now;

	__control87_2 (x87, X87_MASKS, &x87_now, NULL);
	__control87_2 (sse, SSE_MASKS, NULL, &sse_now);
}

void Host_KeepFloatState (void)
{
	__control87_2 (0, 0, &host_x87, &host_sse);
}

void Host_SetFloatState (unsigned short cw, unsigned mxcsr)
{
	SetState (X87State (cw), SSEState (mxcsr));
}

void Host_RestoreFloatState (void)
{
	SetState (host_x87, host_sse);
}
#else
// no x87 on x64: the host's state stays (MXCSR is the default the engine uses as well)
void Host_KeepFloatState (void)
{
}

void Host_SetFloatState (unsigned short cw, unsigned mxcsr)
{
}

void Host_RestoreFloatState (void)
{
}
#endif

// ---- the frame, read back through the OpenGL library the renderer loaded ----

typedef void			(APIENTRY *pixelstorei_t) (GLenum, GLint);
typedef void			(APIENTRY *glenum_t) (GLenum);
typedef void			(APIENTRY *readpixels_t) (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
typedef const GLubyte	*(APIENTRY *getstring_t) (GLenum);
typedef void			(APIENTRY *glbitfield_t) (GLbitfield);
typedef void			(APIENTRY *colormask_t) (GLboolean, GLboolean, GLboolean, GLboolean);
typedef void			(APIENTRY *clearcolor_t) (GLclampf, GLclampf, GLclampf, GLclampf);
typedef void			(APIENTRY *popattrib_t) (void);

static const char	*gl_name = "opengl32";

void Host_UseGL (const char *library)
{
	gl_name = library;
}

// an entry point of the library the renderer has loaded (the host holds no reference: a video restart unloads it)
static PROC GLProc (const char *name)
{
	HMODULE	gl_lib = GetModuleHandleA (gl_name);

	return gl_lib ? GetProcAddress (gl_lib, name) : NULL;
}

// the back buffer, width x height RGB pixels from the bottom-left corner
unsigned char *Host_ReadBack (int width, int height)
{
	pixelstorei_t	pixelstorei = (pixelstorei_t)GLProc ("glPixelStorei");
	glenum_t		readbuffer = (glenum_t)GLProc ("glReadBuffer");
	readpixels_t	readpixels = (readpixels_t)GLProc ("glReadPixels");
	unsigned char	*rgb;

	if (!pixelstorei || !readbuffer || !readpixels)
		return NULL;
	rgb = malloc ((size_t)width * height * 3);
	if (!rgb)
		return NULL;
	pixelstorei (GL_PACK_ALIGNMENT, 1);
	readbuffer (GL_BACK);
	readpixels (0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, rgb);
	return rgb;
}

// --mark-undrawn: the back buffer filled with magenta, the renderer's colour, scissor and draw buffer state kept
qboolean Host_FillMarker (void)
{
	glbitfield_t	pushattrib = (glbitfield_t)GLProc ("glPushAttrib");
	popattrib_t		popattrib = (popattrib_t)GLProc ("glPopAttrib");
	glenum_t		disable = (glenum_t)GLProc ("glDisable");
	glenum_t		drawbuffer = (glenum_t)GLProc ("glDrawBuffer");
	colormask_t		colormask = (colormask_t)GLProc ("glColorMask");
	clearcolor_t	clearcolor = (clearcolor_t)GLProc ("glClearColor");
	glbitfield_t	clear = (glbitfield_t)GLProc ("glClear");

	if (!pushattrib || !popattrib || !disable || !drawbuffer || !colormask || !clearcolor || !clear)
		return false;
	pushattrib (GL_COLOR_BUFFER_BIT | GL_SCISSOR_BIT);
	disable (GL_SCISSOR_TEST);
	drawbuffer (GL_BACK);
	colormask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	clearcolor (1, 0, 1, 1);
	clear (GL_COLOR_BUFFER_BIT);
	popattrib ();
	return true;
}

void Host_GLStrings (const char **renderer, const char **version)
{
	getstring_t		getstring = (getstring_t)GLProc ("glGetString");
	const GLubyte	*r = getstring ? getstring (GL_RENDERER) : NULL;
	const GLubyte	*v = getstring ? getstring (GL_VERSION) : NULL;

	*renderer = r ? (const char *)r : "";
	*version = v ? (const char *)v : "";
}
