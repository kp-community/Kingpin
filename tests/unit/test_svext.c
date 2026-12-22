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
// unit tests of the server's side of the extension interface (server/sv_ext.c, KP-RFC 0002): the names the registry
// takes and refuses, the exchange with a module's GetGameExtensionBase, GetExtension's rules (an unknown name, a name
// with no end within 64 bytes, the same pointer for the same name, no table after a decline or after ShutdownGame) and
// the one line the server prints about a table it rejects. The module is written here, and the fake
// Sys_GetGameExtensionBase offers its entry point
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_ext.h"

static const char	registered[] = "KP_COLLISION_V1";	// the name each case of the exchange registers

// ---- the module ----

// the server's GetExtension, as the module got it
static const void			*(KP_EXT_CALL *module_get) (const char *name);
static const kp_game_base_t	*module_answer;		// what the module returns (NULL: it declines)
static int					module_calls;		// of its GetGameExtensionBase
static const void			*module_found;		// what it looked up during the exchange

static const kp_game_base_t	valid_base = { sizeof(kp_game_base_t), KP_EXT_SPEC_VERSION };
static const kp_game_base_t	small_base = { sizeof(kp_game_base_t) - 4, KP_EXT_SPEC_VERSION };
static const kp_game_base_t	other_version_base = { sizeof(kp_game_base_t), KP_EXT_SPEC_VERSION + 1 };
static const struct
{
	kp_game_base_t	base;
	uint32_t		member_of_a_later_revision;
} large_base = { { sizeof(large_base), KP_EXT_SPEC_VERSION }, 1 };

// the checks KP-RFC 0002, Section 3.4 asks of a module, then a lookup during the exchange
static const kp_game_base_t *KP_EXT_CALL GetGameExtensionBase (const kp_engine_base_t *engine)
{
	module_calls++;
	if (!engine || engine->struct_size < sizeof(kp_engine_base_t) || engine->spec_version != KP_EXT_SPEC_VERSION
		|| !engine->GetExtension)
		return NULL;
	module_get = engine->GetExtension;
	module_found = module_get (registered);
	return module_answer;
}

// ---- the server ----

// registers a name; 0 when the registry refuses it, with the reason in fake_error_text
static int Registers (const char *name)
{
	static const int	table;

	fake_error_armed = 1;
	if (setjmp (fake_error_jump))
		return 0;
	SV_RegisterExtension (name, &table);
	fake_error_armed = 0;
	return 1;
}

// a load of the module, which answers base (NULL: it declines)
static void Exchange (const kp_game_base_t *base)
{
	module_answer = base;
	module_get = NULL;
	module_found = NULL;
	fake_log[0] = 0;
	SV_GameExtensionsInit ();
}

// an aware module and one registered extension
static void Start (void)
{
	Fake_Reset ();
	module_calls = 0;
	fake_game_extension_base = GetGameExtensionBase;
	TEST_ASSERT (Registers (registered));
}

// one line printed, which names the reason
static int OneLine (const char *reason)
{
	const char	*end = strchr (fake_log, '\n');

	return strstr (fake_log, "extension table is not used") && strstr (fake_log, reason) && end && !end[1];
}

// ---- the names ----

static void test_names_valid (void)
{
	// the names of KP-RFC 0002, Section 4.1, and the edges of its grammar: the prefix, the version, the body
	static const char	*valid[] = {
		"KP_COLLISION_V1", "KP_DRAFT_COLLISION_2", "MONKEY_SCOREBOARD_V1", "AB_X_V9", "KP_A1_B2_V10",
		"KP_FILE_SERVICE_V12", "ABCDEFGH_X_V1", "KP_X_V100", "KP_DRAFT_X_1", "KP_VALUE_V2"
	};
	size_t	i;

	Fake_Reset ();
	for (i = 0; i < sizeof(valid) / sizeof(valid[0]); i++)
	{
		TEST_CHECK (Registers (valid[i]));
		TEST_MSG ("%s: %s", valid[i], fake_error_text);
	}
}

static void test_names_invalid (void)
{
	static const char	*invalid[] = {
		"", "KP", "KP_", "KP_V1", "KP_X", "KP_X_V", "KP_X_V0", "K_X_V1", "ABCDEFGHI_X_V1", "1P_X_V1", "kp_x_v1",
		"KP_COLLISION__V1", "KP_COLLISION_V01", "KP_COLLISION_V1_", "KP__COLLISION_V1", "KP_X_Y__V1", "KP_1X_V1",
		"KP_DRAFT_COLLISION_V1", "KP_DRAFT_COLLISION_01", "KP_DRAFT_COLLISION_", "KP_DRAFT_1", "KP_DRAFT_DRAFT_1",
		"KP_DRAFT_X_V1", "KP_X-Y_V1", "KP_X Y_V1", "KP_X_V1 "
	};
	size_t	i;

	Fake_Reset ();
	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
	{
		TEST_CHECK (!Registers (invalid[i]) && strstr (fake_error_text, "is not an extension name"));
		TEST_MSG ("\"%s\"", invalid[i]);
	}
}

// 63 bytes is the longest name, which GetExtension finds; 64 is too long
static void test_name_length (void)
{
	char	body[49], name[100], longest[KP_EXT_NAME_BYTES];

	Start ();
	memset (body, 'A', sizeof(body) - 1);
	body[sizeof(body) - 1] = 0;
	snprintf (name, sizeof(name), "KP_%s_FOOBAR_V1", body);
	TEST_CHECK (strlen (name) == 61 && Registers (name));
	snprintf (longest, sizeof(longest), "KP_%s_FOOBARBA_V1", body);
	TEST_CHECK (strlen (longest) == KP_EXT_NAME_BYTES - 1 && Registers (longest));
	snprintf (name, sizeof(name), "KP_%s_FOOBARBAR_V1", body);
	TEST_CHECK (strlen (name) == KP_EXT_NAME_BYTES && !Registers (name));
	Exchange (&valid_base);
	TEST_ASSERT (module_get != NULL);
	TEST_CHECK (module_get (longest) != NULL);
}

static void test_name_twice (void)
{
	Fake_Reset ();
	TEST_CHECK (Registers (registered));
	TEST_CHECK (!Registers (registered) && strstr (fake_error_text, "twice"));
}

static void test_no_table (void)
{
	Fake_Reset ();
	fake_error_armed = 1;
	if (!setjmp (fake_error_jump))
		SV_RegisterExtension (registered, NULL);
	TEST_CHECK (strstr (fake_error_text, "has no table") != NULL);
}

// the registry holds 32 names (MAX_EXTENSIONS in sv_ext.c)
static void test_registry_full (void)
{
	char	name[32];
	int		i;

	Fake_Reset ();
	for (i = 0; i < 32; i++)
	{
		snprintf (name, sizeof(name), "KP_FILL%c%c_V1", 'A' + i / 26, 'A' + i % 26);
		TEST_CHECK (Registers (name));
		TEST_MSG ("%s: %s", name, fake_error_text);
	}
	TEST_CHECK (!Registers ("KP_ONE_MORE_V1") && strstr (fake_error_text, "no room"));
}

// a name must give the same answer for the life of a load
static void test_register_while_loaded (void)
{
	Start ();
	Exchange (&valid_base);
	TEST_CHECK (!Registers ("KP_LATE_V1") && strstr (fake_error_text, "while a game library holds the server's table"));
	SV_GameExtensionsShutdown ();
	TEST_CHECK (Registers ("KP_LATE_V1"));
}

// ---- the exchange ----

// a Kingpin 1.21 module, or none: nothing is called, nothing is printed
static void test_no_entry_point (void)
{
	Start ();
	fake_game_extension_base = NULL;
	Exchange (&valid_base);
	TEST_CHECK (module_calls == 0 && !fake_log[0]);
}

// a valid table: the module looks extensions up from the exchange until the shutdown
static void test_valid_table (void)
{
	char		unterminated[KP_EXT_NAME_BYTES], longest[KP_EXT_NAME_BYTES];
	const void	*table;

	Start ();
	Exchange (&valid_base);
	TEST_ASSERT (module_calls == 1 && module_get);
	TEST_CHECK (!fake_log[0]);
	TEST_CHECK (module_found != NULL);
	table = module_get (registered);
	TEST_CHECK (table == module_found);
	TEST_CHECK (!module_get ("KP_COLLISION_V2"));
	TEST_CHECK (!module_get ("kp_collision_v1"));
	TEST_CHECK (!module_get (""));
	TEST_CHECK (!module_get (NULL));
	memset (unterminated, 'A', sizeof(unterminated));
	TEST_CHECK (!module_get (unterminated));
	memset (longest, 'A', sizeof(longest) - 1);
	longest[sizeof(longest) - 1] = 0;
	TEST_CHECK (!module_get (longest));
	SV_GameExtensionsShutdown ();
	TEST_CHECK (!module_get (registered));
}

// a table larger than this revision's is valid
static void test_larger_table (void)
{
	Start ();
	Exchange (&large_base.base);
	TEST_CHECK (!fake_log[0]);
	TEST_CHECK (module_get (registered) != NULL);
}

// the module declines: no table, nothing printed
static void test_decline (void)
{
	Start ();
	Exchange (NULL);
	TEST_ASSERT (module_calls == 1 && module_get);
	TEST_CHECK (module_found != NULL);	// it could look up during the exchange
	TEST_CHECK (!fake_log[0]);
	TEST_CHECK (!module_get (registered));
}

// a table the server rejects: one line saying why, and no table
static void test_rejected_tables (void)
{
	Start ();
	Exchange (&small_base);
	TEST_CHECK (OneLine ("size"));
	TEST_MSG ("%s", fake_log);
	TEST_CHECK (!module_get (registered));
	Exchange (&other_version_base);
	TEST_CHECK (OneLine ("spec_version"));
	TEST_MSG ("%s", fake_log);
	TEST_CHECK (!module_get (registered));
}

// each load repeats the exchange: after a shutdown or a rejected table, the next load gives the table again
static void test_reload (void)
{
	Start ();
	Exchange (&valid_base);
	SV_GameExtensionsShutdown ();
	Exchange (&small_base);
	Exchange (&valid_base);
	TEST_CHECK (module_calls == 3);
	TEST_CHECK (module_get (registered) != NULL);
}

TEST_LIST = {
	{ "names_valid", test_names_valid },
	{ "names_invalid", test_names_invalid },
	{ "name_length", test_name_length },
	{ "name_twice", test_name_twice },
	{ "no_table", test_no_table },
	{ "registry_full", test_registry_full },
	{ "register_while_loaded", test_register_while_loaded },
	{ "no_entry_point", test_no_entry_point },
	{ "valid_table", test_valid_table },
	{ "larger_table", test_larger_table },
	{ "decline", test_decline },
	{ "rejected_tables", test_rejected_tables },
	{ "reload", test_reload },
	{ NULL, NULL }
};
