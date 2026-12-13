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
// the stub game: a small game library written from game/game.h for the tests (no game's own code). Clients connect,
// take a name and a skin from their userinfo, enter the game, move with the engine's Pmove and chat; the map's first
// inline model turns and slides back and forth, so every server frame changes something. On a map the game sets a
// status bar whose numbers change each frame, and centre-prints every two seconds, so the client draws its HUD.
#include "../../game/q_shared.h"
#include "../../game/game.h"
#include "../host/host.h"

#define TAG_GAME	765		// freed when the game ends
#define TAG_LEVEL	766		// freed at each map
#define CENTER_FRAMES	20		// a centre print every 20 server frames

// the client's layout commands (client/cl_scrn.c): health and armour, ammunition with its icon (stat 2), cash, a
// string, a scoreboard string, a picture, and a number drawn while stat 14 (the frags) is not 0
static char statusbar[] =
	"hnum anum 2 frags "
	"xv 0 yb -24 string \"gen_rooms\" "
	"xl 8 yt 40 dmstr 999 \"generated\" "
	"xl 8 yt 64 picn /pics/gen_icon.tga "
	"if 14 xr -64 yt 40 num 3 14 endif";

typedef struct
{
	struct gclient_s	base;		// what the engine reads: ps, ping
	char				name[16];
} game_client_t;

static game_import_t	gi;
static game_export_t	ge;
static edict_t			*edicts;
static game_client_t	*clients;
static int				maxclients;
static int				framenum;
static int				numbounds;
static edict_t			*mover;
static edict_t			*pm_passent;
static int				ammo_icon;

static game_client_t *Client (edict_t *ent)
{
	return &clients[ent - edicts - 1];
}

static void Game_ClientUserinfoChanged (edict_t *ent, char *userinfo)
{
	game_client_t	*cl = Client (ent);
	char			skin[MAX_QPATH];

	snprintf (cl->name, sizeof(cl->name), "%s", Info_ValueForKey (userinfo, "name"));
	snprintf (skin, sizeof(skin), "%s\\%s", cl->name, Info_ValueForKey (userinfo, "skin"));
	gi.configstring (CS_PLAYERSKINS + (int)(ent - edicts) - 1, skin);
}

static qboolean Game_ClientConnect (edict_t *ent, char *userinfo)
{
	ent->client = &Client (ent)->base;
	memset (Client (ent), 0, sizeof(game_client_t));
	Game_ClientUserinfoChanged (ent, userinfo);
	return true;
}

static void Game_ClientBegin (edict_t *ent)
{
	gclient_t	*client = ent->client;

	ent->inuse = true;
	ent->s.modelindex = 255;
	ent->solid = SOLID_BBOX;
	ent->clipmask = MASK_PLAYERSOLID;
	VectorSet (ent->mins, -16, -16, -24);
	VectorSet (ent->maxs, 16, 16, 48);
	VectorSet (ent->s.origin, 128, 128, 32);
	client->ps.pmove.pm_type = PM_SPECTATOR;
	client->ps.pmove.origin[0] = 128 * 8;
	client->ps.pmove.origin[1] = 128 * 8;
	client->ps.pmove.origin[2] = 32 * 8;
	client->ps.fov = 90;
	gi.linkentity (ent);
	gi.bprintf (PRINT_HIGH, "%s entered the game\n", Client (ent)->name);
}

static void Game_ClientDisconnect (edict_t *ent)
{
	if (!ent->client)
		return;
	gi.unlinkentity (ent);
	ent->inuse = false;
	ent->solid = SOLID_NOT;
	ent->s.modelindex = 0;
	gi.configstring (CS_PLAYERSKINS + (int)(ent - edicts) - 1, "");
}

static trace_t Game_PmTrace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	return gi.trace (start, mins, maxs, end, pm_passent, MASK_PLAYERSOLID);
}

static void Game_ClientThink (edict_t *ent, usercmd_t *ucmd)
{
	gclient_t	*client = ent->client;
	pmove_t		pm;
	int			i;

	memset (&pm, 0, sizeof(pm));
	pm.s = client->ps.pmove;
	pm.cmd = *ucmd;
	pm.trace = Game_PmTrace;
	pm.pointcontents = gi.pointcontents;
	pm_passent = ent;
	gi.Pmove (&pm);

	client->ps.pmove = pm.s;
	for (i = 0; i < 3; i++)
	{
		ent->s.origin[i] = pm.s.origin[i] * 0.125f;
		client->ps.viewangles[i] = pm.viewangles[i];
	}
	client->ps.viewoffset[2] = pm.viewheight;
	gi.linkentity (ent);
}

static void Game_ClientCommand (edict_t *ent)
{
	char	*cmd = gi.argv (0);

	if (!strcmp (cmd, "say") || !strcmp (cmd, "say_team"))
		gi.bprintf (PRINT_CHAT, "%s: %s\n", Client (ent)->name, gi.args ());
	else
		gi.cprintf (ent, PRINT_HIGH, "Unknown command \"%s\"\n", cmd);
}

static void Game_SpawnEntities (char *mapname, char *entities, char *spawnpoint)
{
	char	text[16];
	int		i;

	gi.FreeTags (TAG_LEVEL);
	memset (edicts, 0, ge.max_edicts * sizeof(edict_t));
	for (i = 0; i < maxclients; i++)
		edicts[i + 1].client = &clients[i].base;
	edicts[0].inuse = true;
	edicts[0].solid = SOLID_BSP;
	snprintf (text, sizeof(text), "%d", maxclients);
	gi.configstring (CS_MAXCLIENTS, text);

	ge.num_edicts = maxclients + 1;
	mover = NULL;
	framenum = 0;
	if (!entities[0])
		return;		// a demo or a cinematic: no map

	gi.configstring (CS_STATUSBAR, statusbar);
	ammo_icon = gi.imageindex ("/pics/gen_icon.tga");

	mover = &edicts[maxclients + 1];
	mover->inuse = true;
	mover->s.number = maxclients + 1;
	mover->solid = SOLID_BSP;
	gi.setmodel (mover, "*1");
	gi.linkentity (mover);
	ge.num_edicts = maxclients + 2;
}

// the stats the status bar draws: they count up or down each frame, the health past the 25 below which it blinks
static void Game_SetStats (edict_t *ent)
{
	short	*stats = ent->client->ps.stats;

	stats[STAT_HEALTH] = (short)(100 - framenum % 100);
	stats[STAT_AMMO_ICON] = (short)ammo_icon;
	stats[STAT_AMMO] = (short)(framenum % 50);
	stats[STAT_ARMOR3] = (short)(framenum % 100);
	stats[STAT_CASH] = (short)(framenum * 10 % 1000);
	stats[STAT_FRAGS] = (short)(framenum / 10 % 100);
	if (framenum % CENTER_FRAMES == CENTER_FRAMES / 2)
		gi.centerprintf (ent, "generated\nframe %d", framenum);
}

static void Game_RunFrame (void)
{
	int		i;

	framenum++;
	if (!mover)
		return;
	for (i = 1; i <= maxclients; i++)
	{
		if (edicts[i].inuse)
			Game_SetStats (&edicts[i]);
	}
	mover->s.origin[0] = (float)(framenum % 40 < 20 ? framenum % 20 : 20 - framenum % 20) * 4;
	mover->s.angles[1] = (float)(framenum * 9 % 360);
	gi.linkentity (mover);
}

static void Game_Init (void)
{
	maxclients = (int)gi.cvar ("maxclients", "1", 0)->value;
	ge.max_edicts = MAX_EDICTS;
	ge.edict_size = sizeof(edict_t);
	edicts = gi.TagMalloc (ge.max_edicts * sizeof(edict_t), TAG_GAME);
	clients = gi.TagMalloc (maxclients * sizeof(game_client_t), TAG_GAME);
	ge.edicts = edicts;
	ge.num_edicts = maxclients + 1;
}

static void Game_Shutdown (void)
{
	gi.FreeTags (TAG_LEVEL);
	gi.FreeTags (TAG_GAME);
}

static void Game_WriteGame (char *filename, qboolean autosave)
{
}

static void Game_NoFile (char *filename)
{
}

static void Game_ServerCommand (void)
{
}

static int *Game_GetNumObjectBounds (void)
{
	return &numbounds;
}

static void *Game_GetObjectBoundsPointer (void)
{
	return NULL;
}

static int Game_GetNumJuniors (void)
{
	return 0;
}

game_export_t *Game_GetAPI (game_import_t *import)
{
	gi = *import;
	memset (&ge, 0, sizeof(ge));
	ge.apiversion = GAME_API_VERSION;
	ge.Init = Game_Init;
	ge.Shutdown = Game_Shutdown;
	ge.SpawnEntities = Game_SpawnEntities;
	ge.WriteGame = Game_WriteGame;
	ge.ReadGame = Game_NoFile;
	ge.WriteLevel = Game_NoFile;
	ge.ReadLevel = Game_NoFile;
	ge.ClientConnect = Game_ClientConnect;
	ge.ClientBegin = Game_ClientBegin;
	ge.ClientUserinfoChanged = Game_ClientUserinfoChanged;
	ge.ClientDisconnect = Game_ClientDisconnect;
	ge.ClientCommand = Game_ClientCommand;
	ge.ClientThink = Game_ClientThink;
	ge.RunFrame = Game_RunFrame;
	ge.ServerCommand = Game_ServerCommand;
	ge.GetNumObjectBounds = Game_GetNumObjectBounds;
	ge.GetObjectBoundsPointer = Game_GetObjectBoundsPointer;
	ge.GetNumJuniors = Game_GetNumJuniors;
	return &ge;
}
