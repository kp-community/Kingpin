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
// the engine services the unit tests' units call (fakes.h): a datagram transport the test controls, a table of cvars, the
// console text and the error call, the game library's extension entry point, the clock
#include "fakes.h"

fake_packet_t	fake_sent[FAKE_MAX_PACKETS];
int				fake_sent_count;
int				fake_ms;
char			fake_log[8192];
int				fake_error_code;
char			fake_error_text[256];
jmp_buf			fake_error_jump;
int				fake_error_armed;
int				fake_module_calling = -1;
void			(*fake_detach) (int module);
int				fake_detach_count;
int				fake_frame;
kp_set_game_extensions_t	fake_game_extension_entry;
unsigned char	kplog_max[LA_NUM];

int				curtime;
static cvar_t	fake_fixedtime;
cvar_t			*fixedtime = &fake_fixedtime;	// 0 unless a test sets it
unsigned		com_fixed_ms;
int				perf_sv_frame, perf_srv_frame;

#define FAKE_MAX_CVARS	16

static cvar_t	fake_cvars[FAKE_MAX_CVARS];
static char		fake_cvar_text[FAKE_MAX_CVARS][64];
static int		fake_cvar_count;

void Fake_Reset (void)
{
	memset (fake_sent, 0, sizeof(fake_sent));
	fake_sent_count = 0;
	fake_ms = 0;
	curtime = 0;
	fake_fixedtime.value = 0;
	com_fixed_ms = 0;
	fake_log[0] = 0;
	fake_error_code = 0;
	fake_error_text[0] = 0;
	fake_error_armed = 0;
	fake_module_calling = -1;
	fake_frame = 0;
	fake_game_extension_entry = NULL;
	memset (kplog_max, 0, sizeof(kplog_max));		// the log off: a test turns an area on
	memset (fake_cvars, 0, sizeof(fake_cvars));
	fake_cvar_count = 0;
	Swap_Init ();		// the byte order functions of q_shared.c, which every unit links
}

netadr_t Fake_Address (int last_byte, int port)
{
	netadr_t	a;

	memset (&a, 0, sizeof(a));
	a.type = NA_IP;
	a.ip[0] = 10;
	a.ip[3] = (byte)last_byte;
	a.port = (unsigned short)port;
	return a;
}

// ---- the transport ----

void NET_SendPacket (netsrc_t sock, int length, void *data, netadr_t to)
{
	fake_packet_t	*p;

	if (fake_sent_count == FAKE_MAX_PACKETS || length > MAX_MSGLEN)
		abort ();	// the test did not collect the packets it caused, or the unit sent more than a packet holds
	p = &fake_sent[fake_sent_count++];
	p->sock = sock;
	p->to = to;
	p->length = length;
	memcpy (p->data, data, length);
}

char *NET_AdrToString (netadr_t a)
{
	static char	s[32];

	snprintf (s, sizeof(s), "%i.%i.%i.%i:%i", a.ip[0], a.ip[1], a.ip[2], a.ip[3], a.port);
	return s;
}

// ---- the console and errors ----

static void fake_log_add (const char *fmt, va_list argptr)
{
	size_t	used = strlen (fake_log);

	vsnprintf (fake_log + used, sizeof(fake_log) - used, fmt, argptr);
}

// both entry points: a file that defines KPLOG_AREA prints through the Area one (qcommon.h)
void Com_PrintfArea (int area, char *fmt, ...)
{
	va_list	argptr;

	va_start (argptr, fmt);
	fake_log_add (fmt, argptr);
	va_end (argptr);
}

void Com_Printf (char *fmt, ...)
{
	va_list	argptr;

	va_start (argptr, fmt);
	fake_log_add (fmt, argptr);
	va_end (argptr);
}

void Com_DPrintf (char *fmt, ...)
{
	va_list	argptr;

	va_start (argptr, fmt);
	fake_log_add (fmt, argptr);
	va_end (argptr);
}

_Noreturn void Com_Error (int code, char *fmt, ...)
{
	va_list	argptr;

	fake_error_code = code;
	va_start (argptr, fmt);
	vsnprintf (fake_error_text, sizeof(fake_error_text), fmt, argptr);
	va_end (argptr);
	if (!fake_error_armed)
		abort ();	// an error the test did not expect
	fake_error_armed = 0;
	longjmp (fake_error_jump, 1);
}

double KPLog_Time (void)
{
	return 0;
}

// a value quoted, as the log quotes one (no escapes: the tests' values have no quotes)
const char *KPLog_Q (const char *s)
{
	static char	buf[4][512];
	static int	next;

	next = (next + 1) & 3;
	snprintf (buf[next], sizeof(buf[next]), "\"%s\"", s);
	return buf[next];
}

// ---- the downstream modules: the calling module, and the removal an extension point hands over ----

int KP_ModuleCalling (void)
{
	return fake_module_calling;
}

void KP_ModulesAddDetach (void (*remove) (int module))
{
	fake_detach = remove;
	fake_detach_count++;
}

// ---- the log: an area is off until a test sets kplog_max; an event is added to fake_log as a line, "<event> <text>" ----

int KPLog_FrameCount (void)
{
	return fake_frame;
}

void KPLog_Event (int area, int level, const char *event, const char *fmt, ...)
{
	va_list	argptr;
	size_t	used = strlen (fake_log);

	snprintf (fake_log + used, sizeof(fake_log) - used, "%s ", event);
	used = strlen (fake_log);
	va_start (argptr, fmt);
	vsnprintf (fake_log + used, sizeof(fake_log) - used, fmt, argptr);
	va_end (argptr);
	used = strlen (fake_log);
	snprintf (fake_log + used, sizeof(fake_log) - used, "\n");
}

// ---- cvars: a table of what the unit asks for, with the value the default string gives ----

cvar_t *Cvar_Get (char *var_name, char *value, int flags)
{
	cvar_t	*v;
	int		i;

	for (i = 0; i < fake_cvar_count; i++)
		if (!strcmp (fake_cvars[i].name, var_name))
			return &fake_cvars[i];
	if (fake_cvar_count == FAKE_MAX_CVARS)
		abort ();
	i = fake_cvar_count++;
	v = &fake_cvars[i];
	snprintf (fake_cvar_text[i], sizeof(fake_cvar_text[i]), "%s", value);
	v->name = var_name;
	v->string = fake_cvar_text[i];
	v->flags = flags;
	v->value = (float)atof (value);
	return v;
}

// ---- the game library: the extension entry point the test gives it ----

kp_set_game_extensions_t Sys_GetGameExtensionEntry (void)
{
	return fake_game_extension_entry;
}

// ---- the clock ----

int Sys_Milliseconds (void)
{
	curtime = fake_ms;
	return curtime;
}
