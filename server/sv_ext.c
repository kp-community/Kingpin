/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// sv_ext.c: the extension interface between the server and a game module (KP-RFC 0001, game/kp_ext.h).
//
// A module that exports GetGameExtensions gets the server's base table after GetGameAPI and before its Init, and looks
// extensions up by name through that table's GetExtension. The registry holds the tables that parts of the engine
// register with SV_RegisterExtension; it is filled once, at start-up, and outlives every load of a module. Nothing here
// calls into a game module beyond that one entry point, and nothing here ends in a long jump out of a function the
// module calls (KP-RFC 0001, Section 6).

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

static qboolean		ext_open;		// a module has the server's base table: from the exchange until the server calls its Shutdown

static qboolean SV_ExtUpper (char c) { return c >= 'A' && c <= 'Z'; }
static qboolean SV_ExtDigit (char c) { return c >= '0' && c <= '9'; }

/*
===============
SV_ExtensionNameValid

KP-RFC 0001, Section 4.1: PREFIX_BODY_Vn or PREFIX_DRAFT_BODY_n, 4 to 63 bytes. The prefix is a capital letter and 1
to 7 capital letters or digits. A body starts with a capital letter and has an underscore only between letters or
digits; its first segment is never DRAFT. The version is digits without a leading zero.
===============
*/
static qboolean SV_ExtensionNameValid (const char *name)
{
	const char	*p, *body, *ver, *end;
	size_t		len = strlen (name);
	qboolean	draft;

	if (len < 4 || len >= KP_EXT_NAME_BYTES)
		return false;
	for (p = name; *p; p++)
		if (!SV_ExtUpper (*p) && !SV_ExtDigit (*p) && *p != '_')
			return false;

	if (!SV_ExtUpper (name[0]))
		return false;
	for (p = name + 1; SV_ExtUpper (*p) || SV_ExtDigit (*p); p++)
		;
	if (*p != '_' || p - name < 2 || p - name > 8)
		return false;
	body = p + 1;
	draft = !strncmp (body, "DRAFT_", 6);
	if (draft)
		body += 6;

	// the version follows the last underscore, after a "V" in a final name; the body ends at that underscore
	end = strrchr (body, '_');
	if (!end)
		return false;
	ver = end + 1;
	if (!draft)
	{
		if (*ver != 'V')
			return false;
		ver++;
	}
	if (*ver < '1' || *ver > '9')
		return false;
	for (p = ver; *p; p++)
		if (!SV_ExtDigit (*p))
			return false;

	if (end <= body || !SV_ExtUpper (*body))
		return false;
	if (!strncmp (body, "DRAFT", 5) && (body[5] == '_' || body + 5 == end))
		return false;
	for (p = body; p < end; p++)
		if (!SV_ExtUpper (*p) && !SV_ExtDigit (*p) && !(*p == '_' && p + 1 < end && p[1] != '_'))
			return false;
	return true;
}

/*
===============
SV_RegisterExtension

Offers an extension to the modules that load after this call: the name must be valid and new. Called at start-up by
the part of the engine that provides the extension, never while a module has the server's table (a name must give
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
		Com_Error (ERR_FATAL, "SV_RegisterExtension: \"%s\" while a game library is loaded", name);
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

The server's GetExtension (KP_ENGINE_BASE): the table registered under the name, or NULL. It reads no more than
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

The exchange of KP-RFC 0001, Section 3.3, steps 3 to 5, between SV_InitGameProgs' GetGameAPI and the module's Init.
A game library the server did not load itself (run in the game host, or none) is not offered it.
===============
*/
void SV_GameExtensionsInit (void)
{
	kp_get_game_extensions_t	get;
	const kp_game_base_t		*base;

	ext_open = false;
	*(void **)&get = Sys_GetGameProc (KP_GET_GAME_EXTENSIONS_NAME);
	if (!get)
		return;				// a Kingpin 1.21 module, or none: nothing to do

	ext_open = true;		// the module may call GetExtension from inside GetGameExtensions
	base = get (&engine_base);
	if (!base)
	{
		ext_open = false;	// the module declined
		return;
	}
	if (base->struct_size < sizeof(kp_game_base_t))
	{
		Com_Printf ("The game library's extension table is not used: its size is %u bytes, the smallest is %u\n",
			(unsigned)base->struct_size, (unsigned)sizeof(kp_game_base_t));
		ext_open = false;
	}
	else if (base->spec_version != KP_EXT_SPEC_VERSION)
	{
		Com_Printf ("The game library's extension table is not used: its spec_version is %u, not %u\n",
			(unsigned)base->spec_version, (unsigned)KP_EXT_SPEC_VERSION);
		ext_open = false;
	}
}

/*
===============
SV_GameExtensionsShutdown

From here the module must not use the server's table, and the server holds nothing from the module: KP-RFC 0001,
Section 5. Called when the server begins to shut the game down, before it calls the module's Shutdown.
===============
*/
void SV_GameExtensionsShutdown (void)
{
	ext_open = false;
}
