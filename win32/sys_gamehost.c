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

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

// sys_gamehost.c -- starts and stops the 32-bit game host, and the engine's ends of its pipes (server/sv_gamehost.h)

#include "../server/sv_gamehost.h"
#include <windows.h>

#define	GAME_HOST	"kpgamehost.exe"

static HANDLE	host_process;
static HANDLE	host_job;				// ends the host with the engine, however the engine ends
static HANDLE	host_in, host_out;		// the engine's ends: to the host, from the host

static void Sys_CloseHandle (HANDLE *handle)
{
	if (*handle)
		CloseHandle (*handle);
	*handle = NULL;
}

/*
=================
Sys_CreateHostProcess

Runs the program with the two pipe ends as its standard input and output. It inherits those two handles only (not the
sockets).
=================
*/
static qboolean Sys_CreateHostProcess (char *program, HANDLE handles[2])
{
	STARTUPINFOEXA		startup;
	PROCESS_INFORMATION	info;
	SIZE_T				size = 0;
	BOOL				created;

	memset (&startup, 0, sizeof(startup));
	startup.StartupInfo.cb = sizeof(startup);
	startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
	startup.StartupInfo.hStdInput = handles[0];
	startup.StartupInfo.hStdOutput = handles[1];

	InitializeProcThreadAttributeList (NULL, 1, 0, &size);
	startup.lpAttributeList = Z_Malloc (size);
	created = InitializeProcThreadAttributeList (startup.lpAttributeList, 1, 0, &size);
	if (created)
	{
		created = UpdateProcThreadAttribute (startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
			handles, 2 * sizeof(HANDLE), NULL, NULL)
			&& CreateProcessA (program, NULL, NULL, NULL, TRUE,
				CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, NULL, NULL, &startup.StartupInfo, &info);
		DeleteProcThreadAttributeList (startup.lpAttributeList);
	}
	Z_Free (startup.lpAttributeList);
	if (!created)
	{
		Com_Printf ("Couldn't start %s (error %lu)\n", program, GetLastError ());
		return false;
	}

	if (host_job)
		AssignProcessToJobObject (host_job, info.hProcess);
	ResumeThread (info.hThread);
	CloseHandle (info.hThread);
	host_process = info.hProcess;
	return true;
}

/*
=================
Sys_StartGameHost

The host is beside the engine's program
=================
*/
qboolean Sys_StartGameHost (void)
{
	SECURITY_ATTRIBUTES						inherit = { sizeof(inherit), NULL, TRUE };
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION	limit;
	HANDLE									handles[2] = { NULL, NULL };
	char									program[MAX_PATH + sizeof(GAME_HOST)];
	char									*name;
	DWORD									length;
	qboolean								started = false;

	length = GetModuleFileNameA (NULL, program, MAX_PATH);
	if (!length || length == MAX_PATH)
		return false;
	name = strrchr (program, '\\');
	strcpy (name ? name + 1 : program, GAME_HOST);

	host_job = CreateJobObjectA (NULL, NULL);
	memset (&limit, 0, sizeof(limit));
	limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	if (host_job)
		SetInformationJobObject (host_job, JobObjectExtendedLimitInformation, &limit, sizeof(limit));

	if (CreatePipe (&handles[0], &host_in, &inherit, 0x10000) && CreatePipe (&host_out, &handles[1], &inherit, 0x10000)
		&& SetHandleInformation (host_in, HANDLE_FLAG_INHERIT, 0) && SetHandleInformation (host_out, HANDLE_FLAG_INHERIT, 0))
		started = Sys_CreateHostProcess (program, handles);
	Sys_CloseHandle (&handles[0]);
	Sys_CloseHandle (&handles[1]);
	if (!started)
		Sys_StopGameHost ();
	return started;
}

/*
=================
Sys_StopGameHost

The host ends when its input closes; closing the job ends one that does not
=================
*/
void Sys_StopGameHost (void)
{
	Sys_CloseHandle (&host_in);
	Sys_CloseHandle (&host_out);
	if (host_process)
		WaitForSingleObject (host_process, 2000);
	Sys_CloseHandle (&host_process);
	Sys_CloseHandle (&host_job);
}

qboolean GH_Write (const void *data, int length)
{
	DWORD	written;

	return WriteFile (host_in, data, length, &written, NULL) && written == (DWORD)length;
}

qboolean GH_Read (void *data, int length)
{
	DWORD	count;

	for ( ; length > 0 ; length -= count, data = (byte *)data + count)
		if (!ReadFile (host_out, data, length, &count, NULL) || !count)
			return false;
	return true;
}
