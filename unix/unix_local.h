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

// unix_local.h -- what the files of the Linux system layer (unix/) share

#ifndef UNIX_LOCAL_H
#define UNIX_LOCAL_H

int		Sys_ConsoleInputFd (void);	// the descriptor console input is read from, -1 when there is none; NET_Sleep wakes on it
int		Sys_QuitSignal (void);		// the termination signal received (SIGTERM, SIGINT, SIGHUP), 0 when none

// a file the log writes to (kplog.h)
struct kplog_file_s
{
	int		fd;
};

#endif	// UNIX_LOCAL_H
