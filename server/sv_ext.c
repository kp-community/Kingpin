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
// sv_ext.c: the extension interface between the server and a game module (KP-RFC 0002, game/kp_ext.h).
//
// A module that exports GetGameExtensionBase gets the server's base table after GetGameAPI and before its Init, and
// looks extensions up by name through that table's GetExtension. The registry holds the tables that parts of the engine
// register with SV_RegisterExtension; it is filled once, at start-up, and outlives every load of a module. Nothing here
// calls into a game module beyond that one entry point, and nothing here ends in a long jump out of a function the
// module calls (KP-RFC 0002, Section 6).

#include "server.h"
#include "../game/kp_ext.h"

#define	MAX_EXTENSIONS	32

typedef struct
{
	char		name[KP_EXT_NAME_BYTES];
	const void	*table;
} extension_t;

static extension_t	extensions[MAX_EXTENSIONS];
static int			num_extensions;

static qboolean		ext_open;		// a module holds the server's base table: from the exchange until its Shutdown

#define	EXT_UPPER	"ABCDEFGHIJKLMNOPQRSTUVWXYZ"
#define	EXT_DIGIT	"0123456789"
#define	EXT_ALNUM	EXT_UPPER EXT_DIGIT

/*
===============
SV_ExtBodyValid

The body of a name, from body to end: segments of capital letters and digits with one underscore between two, the
first starting with a capital letter and not DRAFT
===============
*/
static qboolean SV_ExtBodyValid (const char *body, const char *end)
{
	const char	*p = body;
	size_t		len;

	if (!strspn (body, EXT_UPPER) || (!strncmp (body, "DRAFT", 5) && (body + 5 == end || body[5] == '_')))
		return false;
	for (;;)
	{
		len = strspn (p, EXT_ALNUM);	// stops at end, which is an underscore
		if (!len)
			return false;
		p += len;
		if (p == end)
			return true;
		if (*p != '_')
			return false;
		p++;
	}
}

/*
===============
SV_ExtVersionValid

Digits without a leading zero, to the end of the name
===============
*/
static qboolean SV_ExtVersionValid (const char *ver)
{
	return *ver >= '1' && *ver <= '9' && !ver[strspn (ver, EXT_DIGIT)];
}

/*
===============
SV_ExtensionNameValid

KP-RFC 0002, Section 4.1: PREFIX_BODY_Vn or PREFIX_DRAFT_BODY_n, at most 63 bytes. The prefix is a capital letter and
1 to 7 capital letters or digits; the version follows the last underscore.
===============
*/
static qboolean SV_ExtensionNameValid (const char *name)
{
	const char	*body, *end;
	size_t		prefix;
	qboolean	draft;

	if (strlen (name) >= KP_EXT_NAME_BYTES || !strspn (name, EXT_UPPER))
		return false;
	prefix = strspn (name, EXT_ALNUM);
	if (prefix < 2 || prefix > 8 || name[prefix] != '_')
		return false;
	body = name + prefix + 1;
	draft = !strncmp (body, "DRAFT_", 6);
	if (draft)
		body += 6;
	end = strrchr (body, '_');
	if (!end || !SV_ExtBodyValid (body, end))
		return false;
	if (draft)
		return SV_ExtVersionValid (end + 1);
	return end[1] == 'V' && SV_ExtVersionValid (end + 2);
}

/*
===============
SV_RegisterExtension

Offers an extension to the modules that load after this call: the name must be valid and new. Called at start-up by
the part of the engine that provides the extension, never while a module holds the server's table (a name must give
the same answer for the life of a load); a bad registration is a bug in the engine, not in a module.
The table is not copied: it must stay valid for the life of the process.
===============
*/
void SV_RegisterExtension (const char *name, const void *table)
{
	int		i;

	if (!SV_ExtensionNameValid (name))
		Com_Error (ERR_FATAL, "SV_RegisterExtension: \"%s\" is not an extension name", name);
	if (!table)
		Com_Error (ERR_FATAL, "SV_RegisterExtension: \"%s\" has no table", name);
	if (ext_open)
		Com_Error (ERR_FATAL, "SV_RegisterExtension: \"%s\" while a game library holds the server's table", name);
	for (i = 0; i < num_extensions; i++)
		if (!strcmp (extensions[i].name, name))
			Com_Error (ERR_FATAL, "SV_RegisterExtension: \"%s\" is registered twice", name);
	if (num_extensions == MAX_EXTENSIONS)
		Com_Error (ERR_FATAL, "SV_RegisterExtension: no room for \"%s\"", name);

	Com_sprintf (extensions[num_extensions].name, sizeof(extensions[num_extensions].name), "%s", name);
	extensions[num_extensions].table = table;
	num_extensions++;
}

/*
===============
SV_GetExtension

The server's GetExtension (kp_engine_base_t): the table registered under the name, or NULL. It reads no more than
KP_EXT_NAME_BYTES of the name and never fails in any other way: the module calls it from inside its own code.
===============
*/
static const void *KP_EXT_CALL SV_GetExtension (const char *name)
{
	int		i;

	if (!ext_open || !name || !memchr (name, 0, KP_EXT_NAME_BYTES))
		return NULL;
	for (i = 0; i < num_extensions; i++)
		if (!strcmp (extensions[i].name, name))
			return extensions[i].table;
	return NULL;
}

static const kp_engine_base_t	engine_base = { sizeof(kp_engine_base_t), KP_EXT_SPEC_VERSION, SV_GetExtension };

/*
===============
SV_GameExtensionsInit

The exchange of KP-RFC 0002, Section 3.3, steps 2, 4 and 5, between SV_InitGameProgs' GetGameAPI and the module's Init.
===============
*/
void SV_GameExtensionsInit (void)
{
	kp_get_game_extension_base_t	get = Sys_GetGameExtensionBase ();
	const kp_game_base_t			*base;

	ext_open = false;
	if (!get)
		return;				// a Kingpin 1.21 module, or none: nothing to do

	ext_open = true;		// the module may call GetExtension from inside GetGameExtensionBase
	base = get (&engine_base);
	ext_open = false;
	if (!base)
		return;				// the module declined
	if (base->struct_size < sizeof(kp_game_base_t))
	{
		Com_Printf ("The game library's extension table is not used: its size is %u bytes, the smallest is %u\n",
			(unsigned)base->struct_size, (unsigned)sizeof(kp_game_base_t));
		return;
	}
	if (base->spec_version != KP_EXT_SPEC_VERSION)
	{
		Com_Printf ("The game library's extension table is not used: its spec_version is %u, not %u\n",
			(unsigned)base->spec_version, (unsigned)KP_EXT_SPEC_VERSION);
		return;
	}
	ext_open = true;
}

/*
===============
SV_GameExtensionsShutdown

From here the module must not use the server's table, and the server holds nothing from the module: KP-RFC 0002,
Section 5. Called when the server begins to shut the game down, before it calls the module's Shutdown.
===============
*/
void SV_GameExtensionsShutdown (void)
{
	ext_open = false;
}
