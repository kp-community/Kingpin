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

// qcommon.h -- definitions common between client and server, but not game.dll

#ifndef QCOMMON_QCOMMON_H
#define QCOMMON_QCOMMON_H

#include "../game/q_shared.h"
#include "../game/kp_ext.h"
#include "kplog.h"


// this build's release (SemVer). Shown in the menus (bottom left), by the `version` console command and in the start-up
// log; its major.minor (Com_VersionNumber) is the version cvar, the userinfo "ver" and the GameSpy gamever. It is set
// here and nowhere else, except that the test host is built with its own, so that no test's hash follows this one.
#ifndef KP_RELEASE
#define	KP_RELEASE	"1.23.1"
#endif

#define	BASEDIRNAME	"main"	// Kingpin 1.21 (Quake II: "baseq2")

#ifdef WIN32

#ifdef NDEBUG
#define BUILDSTRING "Win32 RELEASE"
#else
#define BUILDSTRING "Win32 DEBUG"
#endif

#ifdef _M_IX86
#define	CPUSTRING	"x86"
#elif defined _M_X64
#define	CPUSTRING	"x86-64"
#elif defined _M_ALPHA
#define	CPUSTRING	"AXP"
#endif

#elif defined __linux__

#define BUILDSTRING "Linux"

#ifdef __i386__
#define CPUSTRING "i386"
#elif defined __x86_64__
#define CPUSTRING "x86-64"
#elif defined __alpha__
#define CPUSTRING "axp"
#else
#define CPUSTRING "Unknown"
#endif

#elif defined __sun__

#define BUILDSTRING "Solaris"

#ifdef __i386__
#define CPUSTRING "i386"
#else
#define CPUSTRING "sparc"
#endif

#else	// !WIN32

#define BUILDSTRING "NON-WIN32"
#define	CPUSTRING	"NON-WIN32"

#endif

//============================================================================

// the kinds of a GAMEDATA item (KP-RFC 0003, Section 9.3)
enum { MI_BYTE = 1, MI_SHORT, MI_LONG, MI_FLOAT, MI_STRING, MI_POS, MI_DIR, MI_ANGLE };

// one write call of the game's, as GAMEDATA carries it
typedef struct
{
	int			kind;			// MI_*
	union
	{
		int64_t		num;		// MI_BYTE, MI_SHORT, MI_LONG: the integer passed; MI_DIR, MI_ANGLE: the byte written
		int64_t		pos[3];		// MI_POS: each coordinate times 8, cut toward zero
		uint32_t	f32;		// MI_FLOAT: its bits
		struct
		{
			const char	*text;	// its bytes, not ended by a zero, in the buffer's data: the item does not outlive them
			int			len;
		} str;					// MI_STRING
	} u;
} msgitem_t;

// the write calls made into a buffer, in order (sizebuf_t.log)
typedef struct
{
	msgitem_t	*item;			// storage for max items, the owner's
	int			count, max;
	qboolean	unusable;		// a raw write, or a full log: the items no longer match the bytes
} msglog_t;

typedef struct sizebuf_s
{
	qboolean	allowoverflow;	// if false, do a Com_Error
	qboolean	overflowed;		// set to true if the buffer size failed
	byte	*data;
	int		maxsize;
	int		cursize;
	int		readcount;
	msglog_t	*log;			// NULL, or the log every MSG_Write call into this buffer adds its item to
	// NULL: the MSG_Read calls read bytes. Else they read GAMEDATA items: it takes the next item at data + readcount and
	// moves readcount past it; false for a malformed item. The MSG_Read calls refuse an integer or a coordinate outside
	// 32 bits themselves. A refused item, as a missing one, leaves readcount past cursize, protocol 32's read past the end
	qboolean	(*item) (struct sizebuf_s *msg, msgitem_t *out);
} sizebuf_t;

void SZ_Init (sizebuf_t *buf, byte *data, int length);
void SZ_Clear (sizebuf_t *buf);
void *SZ_GetSpace (sizebuf_t *buf, int length);
void SZ_Write (sizebuf_t *buf, void *data, int length);
void SZ_Print (sizebuf_t *buf, char *data);	// strcats onto the sizebuf

//============================================================================

struct usercmd_s;
struct entity_state_s;

void MSG_WriteChar (sizebuf_t *sb, int c);
void MSG_WriteByte (sizebuf_t *sb, int c);
void MSG_WriteShort (sizebuf_t *sb, int c);
void MSG_WriteLong (sizebuf_t *sb, int c);
void MSG_WriteFloat (sizebuf_t *sb, float f);
void MSG_WriteString (sizebuf_t *sb, char *s);
void MSG_WriteCoord (sizebuf_t *sb, float f);
void MSG_WritePos (sizebuf_t *sb, vec3_t pos);
void MSG_WriteAngle (sizebuf_t *sb, float f);
void MSG_WriteAngle16 (sizebuf_t *sb, float f);
void MSG_WriteDeltaUsercmd (sizebuf_t *sb, struct usercmd_s *from, struct usercmd_s *cmd);
int MSG_ModelPartChanges (const model_part_t *from, const model_part_t *to);
void MSG_WriteDeltaEntity (struct entity_state_s *from, struct entity_state_s *to, sizebuf_t *msg, qboolean force, qboolean newentity, int closeorigin, int version);
void MSG_WriteDir (sizebuf_t *sb, vec3_t vector);


void	MSG_BeginReading (sizebuf_t *sb);

int		MSG_ReadChar (sizebuf_t *sb);
int		MSG_ReadByte (sizebuf_t *sb);
int		MSG_ReadShort (sizebuf_t *sb);
int		MSG_ReadLong (sizebuf_t *sb);
float	MSG_ReadFloat (sizebuf_t *sb);
char	*MSG_ReadString (sizebuf_t *sb);
char	*MSG_ReadStringLine (sizebuf_t *sb);

float	MSG_ReadCoord (sizebuf_t *sb);
void	MSG_ReadPos (sizebuf_t *sb, vec3_t pos);
float	MSG_ReadAngle (sizebuf_t *sb);
float	MSG_ReadAngle16 (sizebuf_t *sb);
void	MSG_ReadDeltaUsercmd (sizebuf_t *sb, struct usercmd_s *from, struct usercmd_s *cmd);

qboolean	MSG_ReadDir (sizebuf_t *sb, vec3_t vector);

void	MSG_ReadData (sizebuf_t *sb, void *buffer, int size);

// an entity's model parts and lights as protocol 32 sends them: the parts that differ from the base's, each part's
// changes, and the light bits (three light numbers + 1 in 10-bit fields). wide: a part's model index is a varint, not a
// byte (KPNP's parts.wide, for a level whose model table has more than 256 entries)
void	MSG_WriteModelParts (sizebuf_t *msg, const model_part_t *from, const model_part_t *to, qboolean wide);
void	MSG_ReadModelParts (sizebuf_t *msg, model_part_t *to, qboolean wide);	// into the base the parts were written against
int		MSG_ModelLightingBits (const model_lighting_t *lighting);

//============================================================================

extern	qboolean		bigendien;

extern	short	BigShort (short l);
extern	short	LittleShort (short l);
extern	int		BigLong (int l);
extern	int		LittleLong (int l);
extern	float	BigFloat (float l);
extern	float	LittleFloat (float l);

//============================================================================


int	COM_Argc (void);
char *COM_Argv (int arg);	// range and null checked
void COM_ClearArgv (int arg);
int COM_CheckParm (char *parm);

void COM_Init (void);
void COM_InitArgv (int argc, char **argv);

char *CopyString (char *in);

//============================================================================

void Info_Print (char *s);


/* crc.h */

void CRC_Init(unsigned short *crcvalue);
void CRC_ProcessByte(unsigned short *crcvalue, byte data);
unsigned short CRC_Value(unsigned short crcvalue);
unsigned short CRC_Block (byte *start, int count);



/*
==============================================================

PROTOCOL

==============================================================
*/

// protocol.h -- communications protocols

#define	PROTOCOL_VERSION	32	// Kingpin 1.21: CL_SendConnectPacket sends 32 in "connect %i %i %i \"%s\"";

//=========================================

// CL_ParseServerData compares the serverdata long with 32 ("Server returned version %i, not %i").
// CL_ParseFrame also special-cases an older protocol 26 (no suppress-count byte).
#define	PORT_MASTER	27900
#define	PORT_CLIENT	31501
#define	PORT_SERVER	31510

//=========================================

#define	UPDATE_BACKUP	16	// copies of entity_state_t to keep buffered
							// must be power of two
#define	UPDATE_MASK		(UPDATE_BACKUP-1)



//==================
// the svc_strings[] array in cl_parse.c should mirror this
//==================

//
// server to client
//
// Kingpin 1.21 server to client opcodes 0-24
enum svc_ops_e
{
	svc_bad = 0,

	// these ops are known to the game dll
	svc_muzzleflash = 1,
	svc_muzzleflash2 = 2,
	svc_muzzleflash3 = 3,		// Kingpin addition
	svc_temp_entity = 4,
	svc_layout = 5,
	svc_inventory = 6,
	svc_hud = 7,				// Kingpin addition

	// the rest are private to the client and server
	svc_nop = 8,
	svc_disconnect = 9,
	svc_reconnect = 10,
	svc_sound = 11,				// <see code>
	svc_print = 12,				// [byte] id (PRINT_LEVEL_MASK) [string] null terminated string
	svc_stufftext = 13,			// [string] stuffed into client's console buffer, should be \n terminated
	svc_serverdata = 14,		// [long] protocol ...
	svc_configstring = 15,		// [short] [string]
	svc_spawnbaseline = 16,
	svc_centerprint = 17,		// [string] to put in center of the screen
	svc_download = 18,			// [short] size [size bytes]
	svc_playerinfo = 19,		// variable
	svc_packetentities = 20,	// [...]
	svc_deltapacketentities = 21,	// [...]
	svc_frame = 22,
	svc_configstring_pointer = 23,	// Kingpin addition
	svc_pushdownload = 24,			// Kingpin addition
	svc_cpacket = 25,				// fast-downloads: kpded2 to "cmp=1" clients, compressed messages (client/cl_xdl.h; community patch name)
	svc_xdownload = 26				// fast-downloads: kpded2 to "cmp=1" clients, chunked / compressed download (client/cl_xdl.h)
};

#define PRINT_LEVEL_MASK	3		// the print level in svc_print's byte; kpded2 game DLLs put a colour code above it
#define PRINT_COLOR_SHIFT	2		// svc_print's byte above the print level: a colour code 1..7 for the console line (0 and above 7: none)
#define MAX_FRAME_AREABYTES	255		// the most bytes of area bits a svc_frame carries: its length is one byte

//==============================================

//
// client to server
//
enum clc_ops_e
{
	clc_bad,
	clc_nop, 		
	clc_move,				// [[usercmd_t]
	clc_userinfo,			// [[userinfo string]
	clc_stringcmd			// [string] message
};

//==============================================

// plyer_state_t communication

#define	PS_M_TYPE			(1<<0)
#define	PS_M_ORIGIN			(1<<1)
#define	PS_M_VELOCITY		(1<<2)
#define	PS_M_TIME			(1<<3)
#define	PS_M_FLAGS			(1<<4)
#define	PS_M_GRAVITY		(1<<5)
#define	PS_M_DELTA_ANGLES	(1<<6)

// Kingpin 1.21 (CL_ParsePlayerstate): bit 7 is unused and every later flag sits one bit higher than in Q2.
// PS_WEAPONINDEX also carries the weapon model_part_t list (gunindex byte, part mask, per-part sub-masks); the stats mask is
// always sent as a long (no flag).  M_* offsets are the pmove_state_t fields, see pmove_state_t.
#define	PS_VIEWOFFSET		(1<<8)
#define	PS_VIEWANGLES		(1<<9)
#define	PS_KICKANGLES		(1<<10)
#define	PS_BLEND			(1<<11)
#define	PS_FOV				(1<<12)
#define	PS_WEAPONINDEX		(1<<13)
#define	PS_WEAPONFRAME		(1<<14)
#define	PS_RDFLAGS			(1<<15)

//==============================================

// user_cmd_t communication

// ms and light always sent, the others are optional
#define	CM_ANGLE1 	(1<<0)
#define	CM_ANGLE2 	(1<<1)
#define	CM_ANGLE3 	(1<<2)
#define	CM_FORWARD	(1<<3)
#define	CM_SIDE		(1<<4)
#define	CM_UP		(1<<5)
#define	CM_BUTTONS	(1<<6)
#define	CM_IMPULSE	(1<<7)

//==============================================

// a sound without an ent or pos will be a local only sound
#define	SND_VOLUME		(1<<0)		// a byte
#define	SND_ATTENUATION	(1<<1)		// a byte
#define	SND_POS			(1<<2)		// three coordinates
#define	SND_ENT			(1<<3)		// a short 0-2: channel, 3-12: entity
#define	SND_OFFSET		(1<<4)		// a byte, msec offset from frame start (value * 0.001, CL_ParseStartSoundPacket)
#define	SND_OFFSET_NEG	(1<<5)		// Kingpin addition: a byte, negative offset, value * 0.015625

#define DEFAULT_SOUND_PACKET_VOLUME	1.0
#define DEFAULT_SOUND_PACKET_ATTENUATION 1.0

//==============================================

// entity_state_t communication

// try to pack the common update flags into the first byte
#define	U_ORIGIN1	(1<<0)
#define	U_ORIGIN2	(1<<1)
#define	U_ANGLE2	(1<<2)
#define	U_ANGLE3	(1<<3)
#define	U_FRAME8	(1<<4)		// frame is a byte
#define	U_ORIGIN_BYTE	(1<<5)	// Kingpin (CL_ParseDelta): origin1/2/3 are bytes, (b-128)*0.25 added to the old origin;
							// without it they are full coordinates.  This bit was Q2's U_EVENT.
#define	U_REMOVE	(1<<6)		// REMOVE this entity, don't add it
#define	U_MOREBITS1	(1<<7)		// read one additional byte
// second byte
#define	U_NUMBER16	(1<<8)		// NUMBER8 is implicit if not set
#define	U_ORIGIN3	(1<<9)
#define	U_ANGLE1	(1<<10)
#define	U_MODEL		(1<<11)
#define U_RENDERFX8	(1<<12)		// fullbright, etc (reads BOTH renderfx and renderfx2 with the same bits)
#define	U_EVENT		(1<<13)		// Kingpin: event byte; Q2 had this at bit 5.  Cleared when not set.
#define	U_EFFECTS8	(1<<14)		// autorotate, trails, etc
#define	U_MOREBITS2	(1<<15)		// read one additional byte
// third byte
#define	U_SKIN8		(1<<16)
#define	U_FRAME16	(1<<17)		// frame is a short
#define	U_RENDERFX16 (1<<18)	// 8 + 16 = 32
#define	U_EFFECTS16	(1<<19)		// 8 + 16 = 32
#define	U_SOUND16	(1<<20)		// Kingpin: sound index as a short (Q2's U_MODEL2 slot)
#define	U_MODEL3	(1<<21)		// Kingpin: a byte stored in model_parts[3].modelindex, meaning odd
							// (bit 22, Q2's U_MODEL4, is not used by CL_ParseDelta)
#define	U_MOREBITS3	(1<<23)		// read one additional byte
// fourth byte
#define	U_OLDORIGIN	(1<<24)		// FIXME: get rid of this
#define	U_SKIN16	(1<<25)
#define	U_SOUND		(1<<26)
#define	U_SOLID		(1<<27)
// Kingpin additions in the fourth byte (CL_ParseDelta)
#define	U_NUMPARTS		(1<<28)	// num_parts (byte)
#define	U_MODELPARTS	(1<<29)	// part mask byte; per part: sub-mask 1 modelindex (byte), 2 invisible_objects (byte), 4 skinnum mask + bytes
#define	U_MODELLIGHTING	(1<<30)	// long with up to three 10-bit (index+1) fields -> model_lighting_t light_indexes/vecs/colors/...
#define	U_SCALE			(1u<<31)	// byte b -> scale = b*0.007874016 - 1.0


/*
==============================================================

CMD

Command text buffering and command execution

==============================================================
*/

/*

Any number of commands can be added in a frame, from several different sources.
Most commands come from either keybindings or console line input, but remote
servers can also send across commands and entire text files can be execed.

The + command line options are also added to the command buffer.

The game starts with a Cbuf_AddText ("exec quake.rc\n"); Cbuf_Execute ();

*/

#define	EXEC_NOW	0		// don't return until completed
#define	EXEC_INSERT	1		// insert at current position, but don't run yet
#define	EXEC_APPEND	2		// add to end of the command buffer

void Cbuf_Init (void);
// allocates an initial text buffer that will grow as needed

void Cbuf_AddText (char *text);
// as new commands are generated from the console or keybindings,
// the text is added to the end of the command buffer.
// Source-stable (DOWNSTREAM.md). Text added while a line of server text runs is server text too.

void Cbuf_AddServerText (char *text);
// the same for text the server sent (svc_stufftext): it executes as server text, and Cmd_LocalOnly refuses it some
// commands and cvars.

void Cbuf_InsertServerText (char *text);
// Cbuf_InsertText for text that runs as server text (a config file of a downloaded pak).

void Cbuf_AddLocalText (char *text);
// the same for text the engine makes from the player's own files (a game change's binds and autoexec.cfg): it executes
// as the player's text even when server text adds it.

qboolean Cmd_FromServer (void);
// true while a line of server text runs: what it runs or queues (an alias, an exec, added text) counts too.
// Source-stable (DOWNSTREAM.md): a command only the player may use asks it each time it is called.

void Cmd_PrintableText (char *dst, int size, const char *src);
// src into dst (size characters) without its control characters, cut to fit

qboolean Cmd_LocalOnly (char *name);
// true, with a message, when server text runs and name is a command or cvar only the player may use

qboolean Cmd_RefuseServerText (const char *what);
// true, with a message naming what, when server text runs

void Cbuf_InsertText (char *text);
// when a command wants to issue other commands immediately, the text is
// inserted at the beginning of the buffer, before any remaining unexecuted
// commands.

void Cbuf_ExecuteText (int exec_when, char *text);
// this can be used in place of either Cbuf_AddText or Cbuf_InsertText

void Cbuf_AddEarlyCommands (qboolean clear);
// adds all the +set commands from the command line

qboolean Cbuf_AddLateCommands (void);
// adds all the remaining + commands from the command line
// Returns true if any late commands were added, which
// will keep the demoloop from immediately starting

void Cbuf_Execute (void);
// Pulls off \n terminated lines of text from the command buffer and sends
// them through Cmd_ExecuteString.  Stops when the buffer is empty.
// Normally called once per frame, but may be explicitly invoked.
// Do not call inside a command function!

void Cbuf_CopyToDefer (void);
void Cbuf_InsertFromDefer (void);
// These two functions are used to defer any pending commands while a map
// is being loaded

void Cbuf_Abort (void);
// after an error left a command: the text left keeps its mode, and what runs next is the player's

qboolean Cbuf_Pending (void);
// whether commands wait in the buffer for the next Cbuf_Execute (the test host's wakes)

unsigned Cbuf_Runs (void);
// how many times Cbuf_Execute has started (Key_Waiting: a key's command has run once the count moves on)

//===========================================================================

/*

Command execution takes a null terminated string, breaks it into tokens,
then searches for a command or variable that matches the first token.

*/

// Source-stable (DOWNSTREAM.md): xcommand_t, Cmd_AddCommand and Cmd_RemoveCommand. The name is not copied and must stay
// valid until the command is removed; a name in use is refused with a warning; a module removes only its own commands.
typedef void (*xcommand_t) (void);

void	Cmd_Init (void);

void	Cmd_AddCommand (char *cmd_name, xcommand_t function);
// called by the init functions of other parts of the program to
// register commands and functions to call for them.
// The cmd_name is referenced later, so it should not be in temp memory
// if function is NULL, the command will be forwarded to the server
// as a clc_stringcmd instead of executed locally
void	Cmd_RemoveCommand (char *cmd_name);

qboolean Cmd_Exists (char *cmd_name);
// whether a command of that name (case-sensitive) is registered, a forwarded one included

qboolean Cmd_Known (char *name);
// whether a command line that starts with that word runs here instead of going to Cmd_ForwardToServer: a command
// (a forwarded one included) or an alias in any case, or a cvar in exact case

char 	*Cmd_CompleteCommand (char *partial);
// attempts to match a partial command for automatic command line completion
// returns NULL if nothing fits

// Source-stable (DOWNSTREAM.md): Cmd_Argc, Cmd_Argv and Cmd_Args, read only, valid until the command returns.
int		Cmd_Argc (void);
char	*Cmd_Argv (int arg);
char	*Cmd_Args (void);
// The functions that execute commands get their parameters with these
// functions. Cmd_Argv () will return an empty string, not a NULL
// if arg > argc, so string operations are always safe.

void	Cmd_TokenizeString (char *text, qboolean macroExpand);
// Takes a null terminated string.  Does not need to be /n terminated.
// breaks the string up into arg tokens.

void	Cmd_ExecuteString (char *text);
// Parses a single line of text into arguments and tries to execute it
// as if it was typed at the console

void	Cmd_ForwardToServer (void);
// adds the current command line as a clc_stringcmd to the client message.
// things like godmode, noclip, etc, are commands directed to the server,
// so when they are typed in at the console, they will need to be forwarded.

// mark: a player's note, logged by the client and the server and passed on to the game (cl_main.c, sv_user.c)
#define MARK_TEXT_MAX	120		// the longest mark text, in characters
#define MARK_LOG_MSEC	250		// marks are logged at most once in this time (per slot on the server)


/*
==============================================================

CVAR

==============================================================
*/

/*

cvar_t variables are used to hold scalar or string variables that can be changed or displayed at the console or prog code as well as accessed directly
in C code.

The user can access cvars from the console in three ways:
r_draworder			prints the current value
r_draworder 0		sets the current value to 0
set r_draworder 0	as above, but creates the cvar if not present
Cvars are restricted from having the same names as commands to keep this
interface from being ambiguous.
*/

extern	cvar_t	*cvar_vars;

// Source-stable (DOWNSTREAM.md), with CVAR_ARCHIVE, CVAR_USERINFO, CVAR_SERVERINFO and CVAR_NOSET (not CVAR_LATCH):
// an existing variable keeps its value and gains the flags; NULL for a refused info name or value.
cvar_t *Cvar_Get (char *var_name, char *value, int flags);
cvar_t *Cvar_FindVar (char *var_name);	// source-stable (DOWNSTREAM.md): the variable of that name, NULL when none
// creates the variable if it doesn't exist, or returns the existing one
// if it exists, the value will not be changed, but flags will be ORed in
// that allows variables to be unarchived without needing bitflags

cvar_t 	*Cvar_Set (char *var_name, char *value);
// will create the variable if it doesn't exist

cvar_t *Cvar_ForceSet (char *var_name, char *value);
// will set the variable even if NOSET or LATCH

cvar_t 	*Cvar_FullSet (char *var_name, char *value, int flags);

void	Cvar_SetValue (char *var_name, float value);
// expands value to a string and calls Cvar_Set

float	Cvar_VariableValue (char *var_name);
// returns 0 if not defined or non numeric

char	*Cvar_VariableString (char *var_name);
// returns an empty string if not defined

char 	*Cvar_CompleteVariable (char *partial);
// attempts to match a partial variable name for command line completion
// returns NULL if nothing fits

void	Cvar_GetLatchedVars (void);
// any CVAR_LATCHED variables that have been set will now take effect

qboolean Cvar_Command (void);
// called by Cmd_ExecuteString when Cmd_Argv(0) doesn't match a known
// command.  Returns true if the command was a variable reference that
// was handled. (print or change)

void 	Cvar_WriteVariables (char *path);
// appends lines containing "set variable value" for all variables
// with the archive flag set to true.

void	Cvar_Init (void);

void	Cvar_SetChangeHook (void (*changed) (cvar_t *var));
// changed is called after a variable is made or its value changes (one hook; NULL: none)

char	*Cvar_Userinfo (void);
// returns an info string containing all the CVAR_USERINFO cvars

char	*Cvar_Serverinfo (void);
// returns an info string containing all the CVAR_SERVERINFO cvars

extern	qboolean	userinfo_modified;
// this is set each time a CVAR_USERINFO variable is changed
// so that the client knows to send it to the server

/*
==============================================================

NET

==============================================================
*/

// net.h -- quake's interface to the networking layer

#define	PORT_ANY	-1

#define	MAX_MSGLEN		1400		// max length of a message
#define	PACKET_HEADER	10			// two ints and a short

typedef enum {NA_LOOPBACK, NA_BROADCAST, NA_IP} netadrtype_t;

typedef enum {NS_CLIENT, NS_SERVER} netsrc_t;

typedef struct
{
	netadrtype_t	type;

	byte	ip[4];

	unsigned short	port;
} netadr_t;

void		NET_Init (void);
void		NET_Shutdown (void);

void		NET_Config (qboolean multiplayer);

qboolean	NET_GetPacket (netsrc_t sock, netadr_t *net_from, sizebuf_t *net_message);
void		NET_SendPacket (netsrc_t sock, int length, void *data, netadr_t to);

// how many datagrams the in-process loopback holds each way: enough for a KPNP sign-on sent all at once. When it is
// full, a new datagram overwrites the oldest, which is then lost. Must be a power of two.
#define	MAX_LOOPBACK	64
_Static_assert ((MAX_LOOPBACK & (MAX_LOOPBACK - 1)) == 0, "the loopback's index is masked");

qboolean	NET_CompareAdr (netadr_t a, netadr_t b);
qboolean	NET_CompareBaseAdr (netadr_t a, netadr_t b);
qboolean	NET_IsLocalAddress (netadr_t adr);
char		*NET_AdrToString (netadr_t a);
qboolean	NET_StringToAdr (char *s, netadr_t *a);
void		NET_Sleep(int msec);

//============================================================================

#define	OLD_AVG		0.99		// total = oldtotal*OLD_AVG + new*(1-OLD_AVG)

#define	MAX_LATENT	32

/* Quake II 3.19's netchan_t; Kingpin appends a second sizebuf */
typedef struct
{
	qboolean	fatal_error;

	netsrc_t	sock;

	int			dropped;			// between last packet and previous

	int			last_received;		// for timeouts
	int			last_sent;			// for retransmits

	netadr_t	remote_address;
	int			qport;				// qport value to write when transmitting

// sequencing variables
	int			incoming_sequence;
	int			incoming_acknowledged;
	int			incoming_reliable_acknowledged;	// single bit

	int			incoming_reliable_sequence;		// single bit, maintained local
	int			incoming_reliable_sent;			// incoming_reliable_sequence in the last packet sent; -1 before the first

	int			outgoing_sequence;
	int			reliable_sequence;			// single bit
	int			last_reliable_sequence;		// sequence number of last send

// reliable staging and holding areas
	sizebuf_t	message;		// writing buffer to send to server
	byte		message_buf[MAX_MSGLEN-16];		// leave space for header

// message is copied to this buffer when it is first transfered
	int			reliable_length;
	byte		reliable_buf[MAX_MSGLEN-16];	// unacked reliable message

	// Kingpin addition: Netchan_Setup clears it and runs SZ_Init on message2 with message2_buf, allowoverflow = 1.
	// Nothing else uses it.
	sizebuf_t	message2;
	byte		message2_buf[MAX_MSGLEN-16];

	// this engine's own, for the connection's close events: the datagrams sent and those that reached Netchan_Process,
	// with their bytes, and the incoming sequence numbers skipped (a peer's own numbers: not a measure to trust from a
	// hostile one)
	uint64_t	bytes_sent, bytes_received;
	unsigned	datagrams_sent, datagrams_received, drops;
} netchan_t;

extern	netadr_t	net_from;
extern	sizebuf_t	net_message;
extern	byte		net_message_buffer[MAX_MSGLEN];


void Netchan_Init (void);
void Netchan_Setup (netsrc_t sock, netchan_t *chan, netadr_t adr, int qport);

qboolean Netchan_NeedReliable (const netchan_t *chan);
int Netchan_UnreliableRoom (const netchan_t *chan);
void Netchan_Transmit (netchan_t *chan, int length, byte *data);
void Netchan_OutOfBand (int net_socket, netadr_t adr, int length, byte *data);
void Netchan_OutOfBandPrint (int net_socket, netadr_t adr, char *format, ...) KP_PRINTF (3, 4);
qboolean Netchan_Process (netchan_t *chan, sizebuf_t *msg);

qboolean Netchan_CanReliable (netchan_t *chan);


/*
==============================================================

CMODEL

==============================================================
*/


#include "../qcommon/qfiles.h"
#include "../qcommon/q_shsys.h"
#include "../qcommon/cmobox.h"

cmodel_t	*CM_LoadMap (char *name, qboolean clientload, unsigned *checksum);
void		CM_SourcesChanged (void);
qboolean	CM_SourcesStale (void);	// 1 while a change is marked: the last load did not read the file again (a client load while the local server runs)
qboolean	CM_FitsOriginal (void);	// whether the loaded map is one clients of protocol 32 can play (counts and face lightmaps within what the original game takes); false with no map and after a refused load
cmodel_t	*CM_InlineModel (char *name);	// *1, *2, etc

int			CM_NumClusters (void);
int			CM_NumAreas (void);		// the loaded map's areas; 1 for the empty map
int			CM_NumInlineModels (void);
int			CM_NumTextures (void);		// the loaded map's texture infos
const char	*CM_TextureName (int i);	// the texture name of texture info i ("" outside 0 to CM_NumTextures () - 1)
char		*CM_EntityString (void);

// creates a clipping hull for an arbitrary box
int			CM_HeadnodeForBox (vec3_t mins, vec3_t maxs);


// returns an ORed contents mask
int			CM_PointContents (vec3_t p, int headnode);
int			CM_TransformedPointContents (vec3_t p, int headnode, vec3_t origin, vec3_t angles);

trace_t		CM_BoxTrace (vec3_t start, vec3_t end,
						  vec3_t mins, vec3_t maxs,
						  int headnode, int brushmask);
trace_t		CM_TransformedBoxTrace (vec3_t start, vec3_t end,
						  vec3_t mins, vec3_t maxs,
						  int headnode, int brushmask,
						  vec3_t origin, vec3_t angles);

// the shape (a box with axes of its own, a sphere or a capsule) swept from start to end through the tree under
// headnode, stopped by brushmask: CM_BoxTrace's answer for it, a position test when start equals end; a box of no size
// and a sphere of radius 0 are a point (as CM_BoxTrace answers one), a capsule whose ends lie within CMH_EPSILON is a
// sphere about its first end, and a capsule of radius 0 is a zero-thickness box
trace_t		CM_ShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int headnode, int brushmask);
// CM_ShapeTrace through a moved and turned brush model: the points (and a box's axes or a capsule's ends) are taken
// into the model's frame and the plane's normal back out; a box hull is not turned
trace_t		CM_TransformedShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int headnode,
						  int brushmask, const vec3_t origin, const vec3_t angles);

// an entity's own shape (game/kp_entity.h), in place of its upright box
#define	CM_ENTSHAPE_NONE	0		// none: the entity's upright box, or its inline model
#define	CM_ENTSHAPE_BOX		1		// a box along the entity's own axes, about its origin
#define	CM_ENTSHAPE_BALL	2		// a ball: its centre the middle of mins..maxs, its radius half of maxs[0] - mins[0]
#define	CM_ENTSHAPE_CAPSULE	3		// a capsule: every point within a radius of the segment a..b (bounds mins..maxs)
#define	CM_ENTSHAPE_MAX		4096	// each of mins and maxs within this of 0, in units (KP_ENTITY_SHAPE_MAX)
#define	CM_ENTSHAPE_STEP	0.125f	// each of mins and maxs a multiple of this, each max above its min by this or more

typedef struct
{
	int		kind;			// CM_ENTSHAPE_*
	vec3_t	mins, maxs;		// the shape's bounds in the entity's frame: BOX the box, BALL the cube about the ball,
							// CAPSULE the box about the capsule; multiples of CM_ENTSHAPE_STEP, each max above its min
	vec3_t	a, b;			// CAPSULE: the segment's ends in the entity's frame (its radius is how far mins..maxs lie
							// beyond them); zeros for the other kinds
} cmentshape_t;				// a plain record, as cmshape_t

// whether two shape records are the same shape; two of kind none always are
static inline qboolean CM_EntityShapesEqual (const cmentshape_t *x, const cmentshape_t *y)
{
	int		i;

	if (x->kind != y->kind)
		return false;
	if (x->kind == CM_ENTSHAPE_NONE)
		return true;
	for (i=0 ; i<3 ; i++)
	{
		if (x->mins[i] != y->mins[i] || x->maxs[i] != y->maxs[i] || x->a[i] != y->a[i] || x->b[i] != y->b[i])
			return false;
	}
	return true;
}

// whether an entity with angles collides as its own shape: one is set and the three angles are finite (the solid is
// each caller's own rule)
static inline qboolean CM_EntityShapeApplies (const cmentshape_t *entity, const vec3_t angles)
{
	return entity->kind != CM_ENTSHAPE_NONE && isfinite (angles[0]) && isfinite (angles[1]) && isfinite (angles[2]);
}

// CM_ShapeTrace's answer for the shape swept from start to end against an entity's own shape (a box, ball or capsule)
// at origin, turned by angles (CMO_EntityAxes). Its contents are CONTENTS_MONSTER, so a brushmask without that bit hits
// nothing. The plane is the entity's surface at the contact: dist from origin, type and sign bits as a map plane's
trace_t		CM_EntityShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape,
						  const cmentshape_t *entity, const vec3_t origin, const vec3_t angles, int brushmask);
// a ball shape turned by angles: offset is its centre (the middle of mins..maxs) from the entity's origin, radius half
// of maxs[0] - mins[0]
void		CM_EntityBall (const cmentshape_t *entity, const vec3_t angles, vec3_t offset, float *radius);
// a capsule shape turned by angles: its ends' offsets from the entity's origin and its radius
void		CM_EntityCapsule (const cmentshape_t *entity, const vec3_t angles, cmsegment_t *turned, float *radius);
// the bounds along the world's axes of an entity's own shape at origin, turned by angles
void		CM_EntityShapeBounds (const cmentshape_t *entity, const vec3_t origin, const vec3_t angles,
						  vec3_t mins, vec3_t maxs);

// a row is readable as (CM_NumClusters () + 31) >> 5 four-byte words (SV_FatPVS reads whole words); only the bits of the
// map's clusters mean anything
byte		*CM_ClusterPVS (int cluster);
byte		*CM_ClusterPHS (int cluster);

int			CM_PointLeafnum (vec3_t p);

// call with topnode set to the headnode, returns with topnode
// set to the first node that splits the box
int			CM_BoxLeafnums (vec3_t mins, vec3_t maxs, int *list,
							int listsize, int *topnode);

int			CM_LeafContents (int leafnum);
int			CM_LeafCluster (int leafnum);
int			CM_LeafArea (int leafnum);

void		CM_SetAreaPortalState (int portalnum, qboolean open);
qboolean	CM_AreasConnected (int area1, int area2);

int			CM_WriteAreaBits (byte *buffer, int area);
qboolean	CM_HeadnodeVisible (int headnode, byte *visbits);

void		CM_WritePortalState (FILE *f);
void		CM_ReadPortalState (FILE *f);

extern int			numtexinfo;
extern mapsurface_t	*map_surfaces;					// the loaded map's surfaces, by texinfo number
extern int			c_traces, c_brush_traces;		// box traces and brush traces counted since the "showtrace" line last printed them
extern int			c_pointcontents;				// point contents tests counted the same way

/*
==============================================================

PLAYER MOVEMENT CODE

Common between server and client so prediction matches

==============================================================
*/

extern float pm_airaccelerate;
extern qboolean pm_snap_nearest;	// Pmove rounds the final position to the nearest eighth instead of towards 0 (kpded2's "snp")

// a player's position and velocity at 1/8 unit in 32 bits: what wide movement keeps beyond pmove_state_t's 16 bits
typedef struct
{
	int		origin[3];
	int		velocity[3];
} pmwide_t;

// one move with the position and velocity in *w (in and out); pm->s.origin and pm->s.velocity are neither read nor
// written. narrow: *w holds 16-bit values and every value is stored as pmove_state_t's 16 bits store it, which is
// Kingpin 1.21's move; otherwise in 32 bits: a float position or velocity outside the 32-bit range saturates at its
// end, and one that is not a number leaves the value *w held before the move
void PM_MoveState (pmove_t *pm, pmwide_t *w, qboolean narrow);
void Pmove (pmove_t *pmove);		// gi.Pmove: PM_MoveState on pm->s's own position and velocity, narrow
void PM_WidenState (const pmove_state_t *s, pmwide_t *w);	// a 16-bit position and velocity as 32-bit ones
float PM_ClampPitch (float pitch);		// a pitch (-180 to 180, negative looks up) limited to +-89, the limit of Pmove, the client's view and its prediction

extern vec3_t pm_vehicle_vec;	// vehicle pitch (0) and roll (2) from the ground probes; PM_Step copies it to its pmstep_t

#define	PM_NUM_VALUES	16	// a player's movement values (game/kp_move.h), which a movement module's step reads
#define	PM_MODE_FIRST	16		// movement types (pm_type) a movement module declares as its own: PM_MODE_FIRST to
#define	PM_MODE_LAST	255		// PM_MODE_LAST (kpmovecode.h); 10 to 15 are the engine's
#define	PM_STATE_WORDS	64		// a movement state record's words (kpmovecode.h's KPM_MAX_STATE)

// what one movement step takes and gives besides its pmove_t: Pmove's two globals as values, on a wide level the
// position and velocity in 32 bits, and the player's movement values
typedef struct
{
	qboolean	snap_nearest;	// in: round the final position to the nearest eighth instead of towards 0
	pmwide_t	*wide;			// in and out: a wide step's position and velocity, which it reads and writes in place of
								// pm->s's (borrowed for the call); NULL: a classic step, on pm->s's 16 bits
	vec3_t		vehicle_vec;	// out: vehicle pitch (0) and roll (2) from the ground probes, as pm_vehicle_vec
	int			values[PM_NUM_VALUES];	// in: the player's movement values, which a module reads (PM_Step does not)
} pmstep_t;

// a player's movement state record: the words a movement module keeps from one step to the next, which belong to the
// movement type (mode) whose step wrote them
typedef struct
{
	int			mode;
	int			words[PM_STATE_WORDS];
} pmstate_t;

// puts movement type pm_type in s: the engine's (0 to PM_FREEZE), which pmtype_t names, or a movement module's own
// (PM_MODE_FIRST to PM_MODE_LAST), which it does not
static inline void PM_SetType (pmove_state_t *s, int pm_type)
{
	s->pm_type = (pmtype_t)pm_type;	// NOLINT(clang-analyzer-optin.core.EnumCastOutOfRange): a module's own types
}

// a shape (a box with axes of its own or a sphere) swept from start to end through a step's world, stopped by mask;
// mover is the moving player's client slot (from 0), whose entity the sweep leaves out, or -1 for a step that is no
// player's command
typedef trace_t (*pmshapefn_t) (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover);

// the world a step's shaped traces go through, beside pm->trace for its upright ones
typedef struct
{
	pmshapefn_t	trace_shape;	// NULL: a module's oriented and sphere traces trap
	int			mover;			// the moving player's client slot (from 0); -1: no player's step
} pmworld_t;

// one movement step: the engine's or a movement module's; state is the player's record, which a module's step reads
// and writes (NULL: none, the module reads zeros and nothing is kept); world is the world of a module's shaped traces
// (NULL allowed: they trap)
typedef void (*pmstepfn_t) (pmove_t *pm, pmstep_t *step, pmstate_t *state, const pmworld_t *world);

// Pmove with snap_nearest set from step and pm_vehicle_vec copied to it; with step->wide, PM_MoveState on it, not narrow
void PM_Step (pmove_t *pm, pmstep_t *step);

/*
==============================================================

FILESYSTEM

==============================================================
*/

void	FS_InitFilesystem (void);
void	FS_AssembleStartup (const char *why);	// the asset sources' assembly of start-up: why is "startup" or "config" (the fs.sources event)
void	FS_SetGamedir (char *dir);
void	FS_SourcesChanged (void);	// what follows a change of the asset sources: the client, the collision map and the engine parts are told
const char	*FS_GamedirProblem (const char *dir);	// why dir cannot be the game directory (a path, control characters, a leading dot or trailing dot or space, a Windows device name, too long), NULL when it can
char	*FS_Gamedir (void);
qboolean	FS_MarkDownloadedPak (const char *path);	// a pak that arrived by download: its files are filtered by FS_DownloadAllowed when it is mounted (false: not marked)
qboolean	FS_PathIsAbsolute (const char *path);	// a path that starts with '/' or a backslash, or has ':' as its second character
qboolean	FS_NameLeavesGame (const char *name);	// a name that can reach outside the game folders: "..", a leading / or backslash, or a ':'
qboolean	FS_NameInGame (const char *name);	// a name from a command that stays in the game folders (no "..", ":" or leading slash); prints why when not
qboolean	FS_NameInGameUnder (const char *prefix, const char *name);	// the same for a name read under a folder (prefix, with its slash): ".." is allowed while the joined name stays in the game folders
extern const char *const	fs_original_types[2];	// ".mdx", ".md2": the original models the renderer's other formats (.glb .md3) and their .frames and .eject stand beside
qboolean	FS_DownloadAllowed (const char *name);	// the type of file the game downloads (not a program library, script or the like); client and server both check it
extern	qboolean	fs_gamedir_changed;	// the game directory has changed since the game started: config.cfg is no longer written (the menus say so)
char	*FS_BaseGamedir (void);		// where files for main are written
int		FS_FileGamedir (char *filename);	// game directory rank of the file, -1 if absent
qboolean	FS_HasFiles (char *dir, char *ext);	// a file DIR*EXT exists in some game directory (loose or .pak)
char	*FS_NextPath (char *prevpath);
void	FS_ExecAutoexec (void);
extern	cvar_t	*fs_basedir;	// the folder the game directories are in
char	**FS_ListFiles (char *findname, int *numfiles, unsigned musthave, unsigned canthave);

int		FS_FOpenFile (char *filename, FILE **file, int warn);
void	FS_FCloseFile (FILE *f);
int		FS_filelength (FILE *f);
// note: this can't be called from another DLL, due to MS libc issues

int		FS_LoadFile (char *path, void **buffer);
// a null buffer will just return the file length without loading
// a -1 length is not present
int		FS_LoadGameFolderFile (const char *path, int max, void **buffer);	// FS_LoadFile of the loose file in the game folder in play only (no pak, no other folder); -1 also when it is longer than max
#define	FS_HIT_NONE		0	// where a search of the path found a file: not found,
#define	FS_HIT_LINK		1	// in the file a link names,
#define	FS_HIT_FOLDER	2	// loose in a game folder,
#define	FS_HIT_PACK		3	// in a pak file,
#define	FS_HIT_MODULE	4	// supplied by a module (qcommon/kpassets.h)
typedef struct
{
	int		kind;	// FS_HIT_*
	int		rank;	// the game directory's rank (0 for a link's file), -1 when there is no file
} fsfrom_t;
int		FS_LoadFileFrom (char *path, void **buffer, fsfrom_t *from);	// FS_LoadFile that also says where it found the file
int		FS_FOpenFileFrom (char *filename, FILE **file, fsfrom_t *from);	// opens the file FS_LoadFileFrom finds and says where it found it; a module's asset has no file (*file is NULL, the length is the asset's)
#define	FS_GAME_NAME_MAX	63	// the longest game name the asset sources and the file service of game libraries take
// the reads of a game name that never end in an error (the file service of game libraries): FS_TRY_*
#define	FS_TRY_OK			0
#define	FS_TRY_NOT_FOUND	1
#define	FS_TRY_BAD_NAME		2	// not a game name: 1 to FS_GAME_NAME_MAX characters, '/' between folders, no "..", ':', backslash
								// or leading '/'
#define	FS_TRY_TOO_LARGE	3	// 2 GB or more, or a length that cannot be told
#define	FS_TRY_NO_MEMORY	4
#define	FS_TRY_IO_ERROR		5	// there, and not read whole
#define	FS_SOURCE_BYTES		256	// what FS_FileSource writes, with its zero byte, at most
int		FS_TryLoadFile (const char *path, void **data, int *length);	// FS_LoadFile's file in malloc'ed memory, a zero byte after it
int		FS_FileSource (const char *path, char *source);	// where that file is: "install:main/pak0.pak", "home:mymod/-", ...
int		FS_LoadExecFile (char *path, void **buffer, qboolean *fromserver);	// the file exec reads; *fromserver: one a server could have sent, run as server text
#define	FS_LOAD_ON_MAIN	(-2)	// the answer of the two thread lookups when the search meets a module source before a hit: the main thread loads
int		FS_LoadFileThread (char *path, void **buffer);	// FS_LoadFile for the sound loader thread: malloc'ed, silent; -1 not there, FS_LOAD_ON_MAIN
int		FS_FileGamedirThread (char *filename);	// FS_FileGamedir for the sound loader thread: silent; FS_LOAD_ON_MAIN as above
void	S_AsyncWait (void);	// client/snd_async.c: waits until the sound loader thread is idle (it reads the search path)

void	FS_Read (void *buffer, int len, FILE *f);
// properly handles partial reads

void	FS_FreeFile (void *buffer);

void	FS_CreatePath (char *path);

/*
FS_fopen, FS_rename and FS_remove take paths the engine names in the file system (a game directory, the folder
FS_Gamedir gives, a log). A '\' in the path is a '/', and below the folders the game directories are in (basedir,
cddir, the home folder) and in a relative path, names are matched without regard to case, as Windows matches them.
FS_fopen opens a path to read as given and, when that fails, with the names on disk (FS_CasePath) if they differ;
other modes, FS_rename and FS_remove use the names on disk. FS_rename never replaces a file: it fails when a file of
the new name exists, on every system (Sys_Rename).
FS_CasePath changes path in place to the names on disk, as far as they exist, and says whether the whole path exists.
On Windows only a basedir or cddir at its start takes that cvar's spelling, and it returns true.
*/
FILE	*FS_fopen (const char *path, const char *mode);
int		FS_rename (const char *from, const char *to);
int		FS_remove (const char *path);
qboolean	FS_CasePath (char *path);

#define	FS_HASH_BYTES	32
typedef struct
{
	byte	b[FS_HASH_BYTES];
} fs_hash_t;		// a SHA-256

qboolean	FS_FileHash (const char *name, int *length, fs_hash_t *hash);	// the length and SHA-256 of the file the search finds (fs_hash.c, cached); false: none, a module's asset, or it cannot be read
qboolean	FS_DiskFileIs (const char *path, int length, const fs_hash_t *hash);	// the file at path on disk (as FS_fopen takes it) has this length and SHA-256 (main thread)


/*
==============================================================

MISC

==============================================================
*/


#define	ERR_FATAL	0		// exit the entire game with a popup window
#define	ERR_DROP	1		// print to console and disconnect from game
#define	ERR_QUIT	2		// not an error, just a normal exit

#define	EXEC_NOW	0		// don't return until completed
#define	EXEC_INSERT	1		// insert at current position, but don't run yet
#define	EXEC_APPEND	2		// add to end of the command buffer

#define	PRINT_ALL		0
#define PRINT_DEVELOPER	1	// only print when "developer 1"

void		Com_BeginRedirect (int target, char *buffer, int buffersize, void (*flush));
void		Com_EndRedirect (void);
// Source-stable (DOWNSTREAM.md): prints text once, cut at 4095 characters; its level, colour and destination are not
// promised. It may be a macro (KPLOG_AREA, below): a module neither takes its address nor defines KPLOG_AREA.
void 		Com_Printf (char *fmt, ...) KP_PRINTF (1, 2);
void 		Com_DPrintf (char *fmt, ...) KP_PRINTF (1, 2);
void		Com_PrintfEx (int area, int level, int flags, char *fmt, ...) KP_PRINTF (4, 5);	// a print with its log area and level (kplog.h)
void		Com_PrintText (int area, int level, int flags, char *msg);
int			Com_PrintLevel (const char *msg);		// a plain print's level, guessed from its text
// what the server half of a map load did (sv_init.c fills it); the client's one map.load event carries it
// when it loads the map this process's server spawned (cl_view.c): one wide event per thing that happened.
typedef struct
{
	char		map[64];
	const char	*kind;					// game, cinematic, demo, pic
	int			savegame;
	double		t_begin, t_end;			// KPLog_Time
	int			collision_ms, entities_ms, brush_models, edicts;
	unsigned	warn0, err0;			// KPLog_Count at the start
	int			valid;
} sv_loadinfo_t;
extern sv_loadinfo_t	sv_loadinfo;

// the perf area's window events (kpperf.c)
extern int		perf_on;					// perf windows are being collected this frame
extern double	perf_game_s, perf_ref_s;	// this frame's game / renderer seconds, added by sv_main.c / cl_main.c while perf_on
extern double	perf_send_p32_s, perf_send_kpnp_s;	// this frame's seconds sending to each protocol's clients, added by
												// sv_send.c while perf_on
extern double	perf_kpnp_tick_s;					// this frame's seconds storing the KPNP tick (one for all KPNP
												// clients), added by sv_send.c while perf_on
extern int		perf_p32_clients, perf_kpnp_clients;	// the most slots of each in one pass of SV_SendClientMessages in
													// this frame: connecting clients and zombies included, and a
													// client held back for its rate (each took time)
extern double	perf_sleep_s;					// this frame's seconds a dedicated server waited for a packet or its next
												// frame (sv_main.c, while perf_on): not part of a hitch
extern int		perf_sv_frame, perf_srv_frame;	// the server frame just run (sv_main.c); the client's last valid snapshot's
												// server frame (cl_netstats.c; 0: none since the connection or level began)
void		Perf_Reset (void);				// a fresh window (cl_view.c after a map load)
void		Perf_FrameStart (float window, float hitch_ms, const char *map);	// perf_window, perf_hitch_ms, the map
void		Perf_FrameParts (double sv, double cl);

// the engine parts of the downstream modules (kpmodule.c; kpmodule.h for what each call is for)
void		KP_ModulesStartup (void);
void		KP_ModulesShutdown (void);
void		KP_ModulesDefaults (void);
void		KP_ModulesRendererLoaded (void);
void		KP_ModulesGameFolderChanged (void);
void		KP_ModulesAssetSourcesChanged (void);
void		KP_ModulesMapRegistering (void);
int			KP_ModuleCalling (void);						// for upstream's extension points, not for modules
void		KP_ModulesAddDetach (void (*remove) (int module));
extern double	perf_real_ms, perf_clock_ms;	// cl_main.c, frames of a running game at the real clock: their time by the performance counter, and by the client's clock
extern double	perf_cmd_real_ms, perf_cmd_ms;	// the same for the frames that send commands, and the time the commands cover
void		Perf_Present (double ms);		// the screen's buffer swap is over (cl_scrn.c); ms: a performance counter time
// the message pumps' time (microseconds) and the window messages seen, as running totals since the start (sys_win.c,
// vid_sdl.c); the frame trace and the perf window take their own differences
extern double	perf_pump_us, perf_pump2_us;	// the main loop's pump; the pumps inside a frame (Sys_SendKeyEvents), timed only while the trace or the perf window runs
extern unsigned	perf_msgs, perf_msgs_move, perf_msgs_key;	// dispatched by the pumps; mouse motion; key and text events

void		Com_PrintfArea (int area, char *fmt, ...) KP_PRINTF (2, 3);		// Com_Printf in an area (level from the text)
void		Com_DPrintfArea (int area, char *fmt, ...) KP_PRINTF (2, 3);		// Com_DPrintf in an area

// a source file that defines KPLOG_AREA (before its first #include) prints in that log area: its plain
// Com_Printf / Com_DPrintf calls become the ...Area versions. common.c does not define it (it defines the functions).
#ifdef KPLOG_AREA
#define Com_Printf(...)		Com_PrintfArea (KPLOG_AREA, __VA_ARGS__)
#define Com_DPrintf(...)	Com_DPrintfArea (KPLOG_AREA, __VA_ARGS__)
#endif
// Com_Printf, the first time only for key and index in scope (KPLog_Once, kplog.h)
#define Com_PrintfOnce(scope, key, index, ...)	do { if (KPLog_Once (scope, key, index)) Com_Printf (__VA_ARGS__); } while (0)
_Noreturn void	Com_Error (int code, char *fmt, ...) KP_PRINTF (2, 3);
extern const char	*com_drop_reason;	// why the client is dropped (client.disconnect); see Com_Error
extern char			com_drop_msg[256];	// the last Com_Error message
void 		Com_Quit (void);

int			Com_ServerState (void);		// this should have just been a cvar...
int			Com_VersionNumber (void);	// major * 100 + minor of KP_RELEASE: 122 for "1.22.x"
const char	*Com_VersionString (void);	// the same as text: "1.22"
const char	*Com_ReleaseText (void);		// KP_RELEASE, with a downstream build's version suffix (kpidentity.h)
void		Com_SetServerState (int state);

// the resource tables a level may hold past protocol 32's configuration strings (KP_DRAFT_TABLES_1): the game
// extension's table numbers (game/kp_tables.h) and the numbers the KPNP tables have (qcommon/msg_kpnp.c)
typedef enum
{
	RT_MODELS = 1,
	RT_SOUNDS,
	RT_IMAGES,
	RT_MODELSKINS,
	RT_NUM			// one more than the last
} restable_t;

// protocol 32's model index for a player drawn with the player's own model, which clients read before any table: never
// an entry of a model table past protocol 32's (game/kp_tables.h)
#define	RT_PLAYER_MODEL		255
// the last brush model a classic model table holds: "*254", at index 255 (index 1 is the map)
#define	RT_LAST_CLASSIC_BRUSH	(MAX_MODELS - 2)

// a level's table entries in all: KP-RFC 0003 4.5's default max_table_entries, which libkpnp's default level budget
// holds and a client states when it leaves the parameter out
#define	KPNP_TABLE_ENTRIES	65536
// a level's table values in bytes in all: KP-RFC 0003 4.5's default max_table_bytes, which this engine's client states
// and its server's levels are held to
#define	KPNP_TABLE_BYTES	4194304
// what libkpnp 0.4 can send, below the protocol's own bounds (sv_kpnpsnap.c checks the library's version): one table
// entry's value, in whole lights of 256 bytes within its 32768-byte message; and a level's declarations in all, framed
// as stream 0 sends them, within its 262144-byte send queue. libkpnp 0.5.0, sized for KPNP_TABLE_BYTES, lifts both
#define	KPNP_LIB_ENTRY_MOST	32512
#define	KPNP_LIB_LEVEL_MOST	262144

int			RT_ClassicFirst (restable_t t);		// CS_MODELS, CS_SOUNDS, CS_IMAGES, CS_MODELSKINS
int			RT_ClassicSize (restable_t t);		// MAX_MODELS, MAX_SOUNDS, MAX_IMAGES, MAX_MODELS
// how many KPNP table entries a level has in all when its model, sound and image tables have sizes[RT_MODELS] ..
// sizes[RT_IMAGES] entries (the model skins have the models'): MAX_CONFIGSTRINGS plus each table's entries past its
// classic size
int64_t		RT_LevelEntries (const int sizes[RT_NUM]);
// the model index of brush model "*i" on a map of brush_models: i + 1, and one more from "*254" on when they do not fit a
// classic model table (index 255 is the reserved one)
int			RT_BrushIndex (int brush_models, int i);
// true when a walk of table t that stops at its first empty entry goes on past index: the entry has a name, or it is
// the reserved model index (always empty on a level with wide tables, whose entries go on after it)
qboolean	RT_WalkOn (restable_t t, int index, const char *name);

unsigned	Com_BlockChecksum (void *buffer, int length);
byte		COM_BlockSequenceCRCByte (byte *base, int length, int sequence, int challenge);

float	frand(void);	// 0 ti 1
float	crand(void);	// -1 to 1

extern	cvar_t	*developer;
extern	cvar_t	*verbose;		// Kingpin: with developer, enables Com_Dprintf output
extern	cvar_t	*dedicated;
extern	cvar_t	*timescale;		// common.c
extern	cvar_t	*allow_download;		// sv_main.c: what the server sends, and what a client asks for
extern	cvar_t	*allow_download_players;
extern	cvar_t	*allow_download_models;
extern	cvar_t	*allow_download_sounds;
extern	cvar_t	*allow_download_maps;
extern	cvar_t	*fixedtime;
extern	unsigned	com_fixed_ms;	// common.c
extern	cvar_t	*deathmatch;	// Qcommon_Init Cvar_Get
extern	cvar_t	*fs_gamedirvar;	// files.c, Cvar_Get("game")
extern	cvar_t	*host_speeds;
extern	cvar_t	*log_stats;

extern	FILE *log_stats_file;

// host_speeds times
extern	int		time_before_game;
extern	int		time_after_game;
extern	int		time_before_ref;
extern	int		time_after_ref;

void Z_Free (void *ptr);
void *Z_Malloc (int size);			// returns 0 filled memory
void *Z_TagMalloc (int size, int tag);
void Z_FreeTags (int tag);

void Qcommon_Init (int argc, char **argv);
void Qcommon_Frame (int msec);
void Qcommon_Shutdown (void);

extern	vec3_t	bytedirs[NUMVERTEXNORMALS];

// this is in the client code, but can be used for debugging from server
void SCR_DebugGraph (float value, int color);


/*
==============================================================

NON-PORTABLE SYSTEM SERVICES

==============================================================
*/

void	Sys_Init (void);
void	Sys_StopCompatThreads (const char *when);	// ends Windows' Alt+Tab-blocking compatibility thread (win32)

void	Sys_AppActivate (void);

struct game_import_s;
struct game_export_s;

void	Sys_UnloadGame (void);
struct game_export_s	*Sys_GetGameAPI (struct game_import_s *parms);
// loads the game dll and calls the api init function
// the extension entry point of the game library Sys_GetGameAPI loaded (game/kp_ext.h), NULL if it has none
kp_set_game_extensions_t	Sys_GetGameExtensionEntry (void);

char	*Sys_ConsoleInput (void);
const char	*Sys_LogDir (void);		// the folder of the log file and of crash/
void	Sys_ConsoleOutput (char *string);
void	Sys_SendKeyEvents (void);
_Noreturn void	Sys_Error (char *error, ...) KP_PRINTF (1, 2);
void	Sys_CrashReport (const char *why, void *exception_pointers);	// (sys_crash.c): log ring (+ minidump) to crash/
void	Sys_InstallCrashHandler (void);		// (sys_crash.c): the unhandled-exception filter
void	Sys_Quit (void);
char	*Sys_GetClipboardData( void );
qboolean	Sys_FileExists (const char *path);	// path names a file or a directory
qboolean	Sys_FileIsRegular (FILE *f);	// the open file is a file, not a folder or a device
int		Sys_Rename (const char *from, const char *to);	// renames a file, as rename does, but fails when to exists (0: renamed)
FILE	*Sys_FOpenShared (const char *path, const char *mode);	// fopen that lets other programs read the file meanwhile (Windows: not write it)
void	Sys_RandomBytes (void *buffer, size_t size);	// fills buffer from the system's random source
void	Sys_AllowTaskSwitch (void);	// Com_Error calls it: the player can switch away from the game again (Windows: Alt+Tab, even with win_allowalttab 0)
extern	cvar_t	*win_allowalttab;	// the options menu's Alt+Tab setting (win32/win_focus.c, unix/sys_unix.c)
extern	unsigned	sys_frame_time;	// the time of the message pump's latest pass, in milliseconds

/*
==============================================================

CLIENT / SERVER SYSTEMS

==============================================================
*/

void CL_Init (void);
void CL_WriteConfiguration (void);	// config.cfg of the game directory the game started with
void CL_GamedirChange (void);		// before FS_SetGamedir changes the search path
void CL_SourcesChange (void);		// before the asset sources change: the sounds stop and are freed (CL_GamedirChange calls it)
const char *CL_SourcesProblem (void);	// why a reassembly of the asset sources is refused now, or NULL
void CL_SourcesChanged (void);		// after the asset sources have changed: frees the images; a map in play is registered again
int CL_ReloadSounds (void);		// after a reassembly: with a map in play every named sound loads again at once; the number loaded, -1 with no map in play
void CL_Drop (void);
qboolean CL_KpnpPlay (const char *path);	// plays a KPNP demo file (a game path, or a full local path); false, with its line, when it cannot start
void CL_DrawingReset (void);	// after an error's jump: no frame or HUD layer is being drawn
void CL_Shutdown (void);
void CL_Frame (int msec);
void CL_ReadPackets (void);
void Con_Print (char *text);
void SCR_BeginLoadingPlaque (void);
void SCR_EndLoadingPlaque (void);
void Key_Init (void);
void CDAudio_Stop (void);
extern	int	scr_stoprender;	// set by PF_StopRender, cleared by SCR_EndLoadingPlaque; SCR_UpdateScreen then draws the loading plaque
int CL_LogFields (char *buf, int size);		// the client's logfmt fields for the startup event
qboolean CL_DownloadActive (void);		// cl_parse.c: a download is running (the frame loop is then not paced)
float CL_FrameRateLimit (void);			// the frame rate the main loop paces at (sys_win.c); 0 = no limit
extern	cvar_t	*cl_maxfps;

// the frame trace (cl_main.c), marked by the main loop, the server and the platform layer
extern	int		cl_lag_on;				// the trace is recording
extern	double	cl_lag_game_ms;			// the game's time in this frame, added by SV_Frame
double CL_LagMs (void);					// the trace's clock: the performance counter in milliseconds
void CL_LagEvent (const char *kind, const char *name, double ms);	// a mark in the trace
void CL_LagFrameBegin (int msec);
void CL_LagMarkSv (void);
void CL_LagFrameEnd (void);
void CL_LagDump (const char *why);

// the "+activate" / "-activate" button (cl_input.c); the server's user commands press it for the listen server's client
struct kbutton_s;
extern	struct kbutton_s	in_activate;
void KeyDown (struct kbutton_s *b);
void KeyUp (struct kbutton_s *b);

void SV_Init (void);
void SV_Shutdown (char *finalmsg, qboolean reconnect);
void SV_Frame (int msec);
qboolean PF_inPVS (vec3_t p1, vec3_t p2);	// sv_game.c: the game's inPVS, also used by the client's light flares
qboolean SV_CopyConfigstrings (char dest[MAX_CONFIGSTRINGS][MAX_QPATH]);	// the local server's table into the client's; false when no server runs

// playing a demo back (server/sv_demo.c, client/cl_demoplay.c)
#define	DEMO_SPEED_MAX	16				// the fastest playback
qboolean	SV_DemoPlaying (void);			// the server is playing a demo file
float		SV_DemoSpeed (void);			// 1 normal, 0 stopped (1 when no demo plays)
float		SV_DemoTimeScale (void);		// by what the main loop's time runs for it
float		CL_DemoTimeScale (void);		// by what the main loop's time runs for a demo: a KPNP demo's in the client, else the server's (SV_DemoTimeScale)
void		SV_DemoSetSpeed (float speed);
void		SV_DemoStep (void);				// plays one message and stops
qboolean	SV_DemoStopped (void);			// stopped, or about to step
qboolean	SV_DemoRewinding (void);		// being read up to an earlier frame
int			SV_DemoFrames (void);			// messages played since the demo began
int			SV_DemoFrameMsec (void);		// the time a message covers
void		SV_DemoSetFrameMsec (int msec);
int			SV_DemoPercent (void);			// how far into the file
void		SV_DemoMark (int sequence);		// "precache" arrived in that packet: the demo's frames begin after it
int			SV_DemoRewindStart (int back);	// goes back that many messages; returns the count to send up to (0: none)
void		SV_DemoRewindEnd (void);
void		SV_DemoRestart (void);
void		SV_SendClientMessages (void);

#endif // QCOMMON_QCOMMON_H
