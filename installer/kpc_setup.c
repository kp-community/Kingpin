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
 * kpc_setup.c: the installer's custom actions (installer/community-kingpin.wxs). FindKingpin sets KINGPINDIR to the
 * player's Kingpin folder when it finds one; CheckKingpin sets KPC_GAME_OK when KINGPINDIR holds the game.
 */
#include <windows.h>
#include <msi.h>
#include <msiquery.h>
#include <stdio.h>
#include <wchar.h>

#define DIR_CHARS	MAX_PATH

// a game folder holds kingpin.exe and main\pak0.pak
static BOOL IsKingpinDir (const wchar_t *dir)
{
	static const wchar_t *const files[] = { L"kingpin.exe", L"main\\pak0.pak" };
	const size_t	len = wcslen (dir);
	const wchar_t	*sep = (len && dir[len - 1] == L'\\') ? L"" : L"\\";
	wchar_t			path[DIR_CHARS];
	DWORD			attr;
	int				i;

	if (!len)
		return FALSE;
	for (i = 0; i < ARRAYSIZE (files); i++)
	{
		if (swprintf (path, DIR_CHARS, L"%s%s%s", dir, sep, files[i]) < 0)
			return FALSE;
		attr = GetFileAttributesW (path);
		if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY))
			return FALSE;
	}
	return TRUE;
}

// the folder in the value name of HKLM\key (view: KEY_WOW64_32KEY or KEY_WOW64_64KEY), if it holds the game
static BOOL FromRegistry (const wchar_t *key, const wchar_t *name, REGSAM view, wchar_t *dir)
{
	HKEY	h;
	DWORD	bytes = DIR_CHARS * sizeof (wchar_t);
	LSTATUS	r;

	if (RegOpenKeyExW (HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | view, &h) != ERROR_SUCCESS)
		return FALSE;
	r = RegGetValueW (h, NULL, name, RRF_RT_REG_SZ, NULL, dir, &bytes);
	RegCloseKey (h);
	return r == ERROR_SUCCESS && IsKingpinDir (dir);
}

// GOG's games, each in HKLM\SOFTWARE\GOG.com\Games\<id> with its folder in "path"
static BOOL FromGog (wchar_t *dir)
{
	HKEY	games;
	wchar_t	id[64];
	DWORD	i, len;
	BOOL	found = FALSE;

	if (RegOpenKeyExW (HKEY_LOCAL_MACHINE, L"SOFTWARE\\GOG.com\\Games", 0, KEY_READ | KEY_WOW64_32KEY, &games) != ERROR_SUCCESS)
		return FALSE;
	for (i = 0; !found; i++)
	{
		DWORD bytes = DIR_CHARS * sizeof (wchar_t);

		len = ARRAYSIZE (id);
		if (RegEnumKeyExW (games, i, id, &len, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
			break;
		found = RegGetValueW (games, id, L"path", RRF_RT_REG_SZ, NULL, dir, &bytes) == ERROR_SUCCESS
			&& IsKingpinDir (dir);
	}
	RegCloseKey (games);
	return found;
}

// the usual folders on each fixed drive
static BOOL FromDrives (wchar_t *dir)
{
	static const wchar_t *const folders[] = {
		L"Program Files (x86)\\Kingpin", L"Program Files\\Kingpin", L"Games\\Kingpin", L"Kingpin" };
	const DWORD	drives = GetLogicalDrives ();
	wchar_t		root[] = L"A:\\";
	int			d, f;

	for (d = 0; d < 26; d++)
	{
		if (!(drives & (1u << d)))
			continue;
		root[0] = (wchar_t)(L'A' + d);
		if (GetDriveTypeW (root) != DRIVE_FIXED)
			continue;
		for (f = 0; f < ARRAYSIZE (folders); f++)
			if (swprintf (dir, DIR_CHARS, L"%s%s", root, folders[f]) >= 0 && IsKingpinDir (dir))
				return TRUE;
	}
	return FALSE;
}

// Steam's (app 38430), GOG's, then the usual folders on each fixed drive
UINT __stdcall FindKingpin (MSIHANDLE install)
{
	static const wchar_t steam[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Steam App 38430";
	wchar_t	dir[DIR_CHARS];
	DWORD	len = ARRAYSIZE (dir);
	UINT	r = MsiGetPropertyW (install, L"KINGPINDIR", dir, &len);

	// given on the command line, or the folder of the last install: keep it
	if (r == ERROR_MORE_DATA || (r == ERROR_SUCCESS && dir[0]))
		return ERROR_SUCCESS;
	if (FromRegistry (steam, L"InstallLocation", KEY_WOW64_64KEY, dir)
		|| FromRegistry (steam, L"InstallLocation", KEY_WOW64_32KEY, dir)
		|| FromGog (dir) || FromDrives (dir))
		MsiSetPropertyW (install, L"KINGPINDIR", dir);
	return ERROR_SUCCESS;
}

UINT __stdcall CheckKingpin (MSIHANDLE install)
{
	wchar_t	dir[DIR_CHARS];
	DWORD	len = ARRAYSIZE (dir);
	const BOOL ok = MsiGetPropertyW (install, L"KINGPINDIR", dir, &len) == ERROR_SUCCESS && IsKingpinDir (dir);

	MsiSetPropertyW (install, L"KPC_GAME_OK", ok ? L"1" : L"");
	return ERROR_SUCCESS;
}
