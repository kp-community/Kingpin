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
// the server's side of the extension interface (KP-RFC 0001, server/sv_ext.c) with a module written here: the names the
// registry takes and refuses, the exchange between the server and the module's GetGameExtensions, GetExtension's rules
// (an unknown name, a name with no end within 64 bytes, the same pointer for the same name, no table before the
// exchange, after a decline or after ShutdownGame), and the one line the server prints about a table it rejects.
// sv_ext.c is linked as the engine builds it; the engine's other functions it calls are stubs.
#include "../../server/server.h"
#include "../../game/kp_ext.h"

#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char		printed[1024];		// what the server printed since the last check
static char		error_text[256];	// what Com_Error got
static jmp_buf	error_jump;
static int		failures;

static const void *(KP_EXT_CALL *module_get) (const char *);	// the server's GetExtension, as the module got it
static const kp_game_base_t *(*module_answer) (void);
static void	*(*entry_point) (void);							// what Sys_GetGameProc answers: the module's GetGameExtensions or NULL

static const kp_game_base_t	valid_base = { sizeof(kp_game_base_t), KP_EXT_SPEC_VERSION };
static const kp_game_base_t	small_base = { sizeof(kp_game_base_t) - 4, KP_EXT_SPEC_VERSION };
static const kp_game_base_t	other_version_base = { sizeof(kp_game_base_t), 2 };
static const struct
{
	kp_game_base_t	base;
	uint32_t		later;
} large_base = { { sizeof(large_base), KP_EXT_SPEC_VERSION }, 1 };

void Com_Printf (char *fmt, ...)
{
	va_list	ap;
	size_t	len = strlen (printed);

	va_start (ap, fmt);
	vsnprintf (printed + len, sizeof(printed) - len, fmt, ap);
	va_end (ap);
}

void Com_Error (int code, char *fmt, ...)
{
	va_list	ap;

	(void) code;
	va_start (ap, fmt);
	vsnprintf (error_text, sizeof(error_text), fmt, ap);
	va_end (ap);
	longjmp (error_jump, 1);
}

void Com_sprintf (char *dest, int size, char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (dest, size, fmt, ap);
	va_end (ap);
}

static const kp_game_base_t *KP_EXT_CALL GetGameExtensions (const kp_engine_base_t *engine)
{
	if (engine->struct_size < sizeof(kp_engine_base_t) || engine->spec_version != KP_EXT_SPEC_VERSION
		|| !engine->GetExtension)
		return NULL;
	module_get = engine->GetExtension;
	return module_answer ? module_answer () : NULL;
}

static void *EntryPoint (void)
{
	return (void *)GetGameExtensions;
}

void *Sys_GetGameProc (const char *name)
{
	return !strcmp (name, KP_GET_GAME_EXTENSIONS_NAME) && entry_point ? entry_point () : NULL;
}

static void Check (int ok, const char *what)
{
	if (!ok)
	{
		printf ("FAIL: %s\n", what);
		failures++;
	}
}

static void ExpectNothingPrinted (const char *what)
{
	Check (!printed[0], what);
	printed[0] = 0;
}

// an exchange with a module whose table is base (NULL: it declines)
static const kp_game_base_t *answer;
static const kp_game_base_t *Answer (void)
{
	return answer;
}

static void Exchange (const kp_game_base_t *base)
{
	answer = base;
	module_answer = Answer;
	module_get = NULL;
	printed[0] = 0;
	SV_GameExtensionsInit ();
}

static int Registers (const char *name)
{
	static const int	table;

	if (setjmp (error_jump))
		return 0;
	SV_RegisterExtension (name, &table);
	return 1;
}

static void TestNames (void)
{
	// valid: the names of KP-RFC 0001, Section 4.1, and the edges of its grammar (the prefix, the version, the body)
	static const char	*valid[] = {
		"KP_COLLISION_V1", "KP_DRAFT_COLLISION_2", "MONKEY_SCOREBOARD_V1", "AB_X_V9", "KP_A1_B2_V10",
		"KP_FILE_SERVICE_V12", "ABCDEFGH_X_V1", "KP_X_V100", "KP_DRAFT_X_1", "KP_VALUE_V2"
	};
	static const char	*invalid[] = {
		"", "KP", "KP_", "KP_V1", "KP_X", "KP_X_V", "KP_X_V0", "K_X_V1", "ABCDEFGHI_X_V1", "1P_X_V1", "kp_x_v1",
		"KP_COLLISION__V1", "KP_COLLISION_V01", "KP_COLLISION_V1_", "KP__COLLISION_V1", "KP_X_Y__V1", "KP_1X_V1",
		"KP_DRAFT_COLLISION_V1", "KP_DRAFT_COLLISION_01", "KP_DRAFT_COLLISION_", "KP_DRAFT_1", "KP_DRAFT_DRAFT_1",
		"KP_DRAFT_X_V1", "KP_X-Y_V1", "KP_X Y_V1", "KP_X_V1 "
	};
	char	longname[100];
	size_t	i;

	for (i = 0; i < sizeof(valid) / sizeof(valid[0]); i++)
		if (!Registers (valid[i]))
		{
			printf ("FAIL: \"%s\" is a valid name (%s)\n", valid[i], error_text);
			failures++;
		}
	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
		Check (!Registers (invalid[i]), invalid[i]);

	// 63 bytes is the longest name, 64 is too long
	memset (longname, 'A', 63);
	memcpy (longname, "KP_", 3);
	strcpy (longname + 51, "_FOOBAR_V1");
	Check (strlen (longname) == 61 && Registers (longname), "a name of 61 bytes");
	strcpy (longname + 51, "_FOOBARBA_V1");
	Check (strlen (longname) == 63 && Registers (longname), "a name of 63 bytes");
	strcpy (longname + 51, "_FOOBARBAR_V1");
	Check (strlen (longname) == 64 && !Registers (longname), "a name of 64 bytes");
	Check (!Registers ("KP_COLLISION_V1"), "a name registered twice");
	Check (strstr (error_text, "twice") != NULL, "the error for a name registered twice");

	// the registry holds 32 names (the names above and these)
	for (i = 0; i < 32; i++)
	{
		char	name[32];

		snprintf (name, sizeof(name), "KP_FILL%c%c_V1", 'A' + (int)(i / 26), 'A' + (int)(i % 26));
		if (!Registers (name))
			break;
	}
	Check (i > 0 && i < 32 && strstr (error_text, "no room") != NULL, "a full registry refuses the next name");
}

static void TestExchange (void)
{
	static const char	*name = "KP_COLLISION_V1";
	char		unterminated[KP_EXT_NAME_BYTES], exact[KP_EXT_NAME_BYTES];
	const void	*table;

	// no entry point: nothing is called, nothing is printed, no table
	entry_point = NULL;
	Exchange (&valid_base);
	Check (!module_get, "no GetGameExtensions: the module is not called");
	ExpectNothingPrinted ("no GetGameExtensions: nothing printed");

	// a valid table: the module can look the extension up from the exchange until the shutdown
	entry_point = EntryPoint;
	Exchange (&valid_base);
	Check (module_get != NULL, "the module got the server's table");
	ExpectNothingPrinted ("a valid table: nothing printed");
	table = module_get (name);
	Check (table != NULL, "a registered name");
	Check (!Registers ("KP_LATE_V1") && strstr (error_text, "while a game library is loaded") != NULL,
		"no registration while a library has the table");
	Check (module_get (name) == table, "the same pointer for the same name");
	Check (!module_get ("KP_COLLISION_V2"), "an unregistered name");
	Check (!module_get ("kp_collision_v1"), "the name is compared byte for byte");
	Check (!module_get (""), "an empty name");
	Check (!module_get (NULL), "a NULL name");
	memset (unterminated, 'A', sizeof(unterminated));
	Check (!module_get (unterminated), "a name with no end within 64 bytes");
	memset (exact, 0, sizeof(exact));
	memset (exact, 'A', KP_EXT_NAME_BYTES - 1);		// 63 bytes then NUL: read to its end, no match, no overread
	Check (!module_get (exact), "a name of 63 bytes");
	SV_GameExtensionsShutdown ();
	Check (!module_get (name), "no table after ShutdownGame");

	// a table larger than this revision's is valid
	Exchange (&large_base.base);
	ExpectNothingPrinted ("a larger table: nothing printed");
	Check (module_get (name) != NULL, "a larger table is used");
	SV_GameExtensionsShutdown ();

	// the module declines: no table, nothing printed
	Exchange (NULL);
	ExpectNothingPrinted ("a decline: nothing printed");
	Check (!module_get (name), "no table after the module declined");

	// a table the server rejects: one line saying why, and no table
	Exchange (&small_base);
	Check (strstr (printed, "extension table is not used") && strstr (printed, "size") && !strchr (strchr (printed, '\n') + 1, '\n'),
		"one line for a table that is too small");
	Check (!module_get (name), "no table after a table that is too small");
	Exchange (&other_version_base);
	Check (strstr (printed, "extension table is not used") && strstr (printed, "spec_version") && !strchr (strchr (printed, '\n') + 1, '\n'),
		"one line for another spec_version");
	Check (!module_get (name), "no table after another spec_version");

	// each load repeats the exchange: after a shutdown a new one gives the table again
	Exchange (&valid_base);
	Check (module_get (name) != NULL, "the table again in the next load");
	SV_GameExtensionsShutdown ();
}

int main (void)
{
	TestNames ();
	TestExchange ();
	if (failures)
	{
		printf ("%d checks failed\n", failures);
		return 1;
	}
	printf ("extension interface: ok\n");
	return 0;
}
