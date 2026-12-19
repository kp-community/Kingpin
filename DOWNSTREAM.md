# Building on the engine: the downstream guide

A downstream is a project that builds its own engine and renderer from this repository's source plus files of its own.
The rules are [KP-RFC 0001](rfc/kp-rfc-0001-downstream-interface.txt): what is frozen (section 4.1), the promise
levels (section 4), editing upstream files (section 6), extension points and how to ask for one (section 7), the build
entry (section 8), naming (section 9) and the registry (section 16). This guide holds the lists those rules refer to.
Both are drafts under review.

## Source-stable functions and types

Interface number: `KP_DOWNSTREAM_API_VERSION` in `qcommon/kpmodule.h`, 1 (KP-RFC 0001 section 4.2), from the release
that carries the build entry.

| Function or type | Declared in | What it is for |
|---|---|---|
| `cvar_t`, members `string` and `value` | `game/q_shared.h` | A console variable: `string` is its value as text, `value` the same as a number. The structure is also part of the frozen game interface (KP-RFC 0001 section 4.1); these two members are the ones a downstream reads. |
| `cvar_t *Cvar_FindVar (char *var_name)` | `qcommon/qcommon.h` | The console variable of that name, NULL when there is none. Reads upstream's and the game's variables; a downstream gives them starting values only through its defaults file (KP-RFC 0001 section 9). |
| `void Cbuf_AddText (char *text)` | `qcommon/qcommon.h` | Adds text to the end of the command buffer. Text added while a line of server text runs is server text too. |
| `qboolean Cmd_FromServer (void)` | `qcommon/qcommon.h` | True while a line of server text runs, including what it runs or queues (an alias, an exec, added text). A command only the player may use asks it each time it is called (KP-RFC 0001 section 10). |
| `char *Key_KeynumToString (int keynum)` | `client/client.h` | A key's name; a one-character name is in a static buffer, valid until the next call. |
| `int Key_StringToKeynum (char *str)` | `client/client.h` | A key name's number, -1 when there is none. |

## Provisional extension points

None yet.

## Build entry

Not available yet.

## Prefix registry ("Downstream Prefixes")

| Prefix | Holder | Source | Added |
|---|---|---|---|
| KP | Community Kingpin | this repository | 2026-12-18 |
| EXAMPLE | Community Kingpin (the example downstream and examples in documents) | this repository | 2026-12-18 |

## Tolerated edits

| Prefix | File and function | What the edit does | Why it is needed | Retired by |
|---|---|---|---|---|

None.

## Changes

### Next release

Interface number 1. Source-stable: `Cbuf_AddText`, `Cmd_FromServer`, `Cvar_FindVar` with `cvar_t` (`string`,
`value`), `Key_KeynumToString`, `Key_StringToKeynum`.
