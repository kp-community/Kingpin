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

// ref_version.h -- the project's name and the renderer's version: the one place to change them (the version
// resources, the start-up console line, GetRefVersion and the problem reports read them)

#ifndef REF_VERSION_H
#define REF_VERSION_H

#define REF_PRODUCT_NAME		"Community Kingpin"
// problem reports go to REF_REPORTS_DIR in the game folder, or to REF_LOCAL_DIR\reports under %LOCALAPPDATA%
#define REF_LOCAL_DIR			"community-kingpin"
#define REF_REPORTS_DIR			REF_LOCAL_DIR "-reports"
#define REF_VERSION_MAJOR		1
#define REF_VERSION_MINOR		3
#define REF_VERSION_PATCH		1
#define REF_VERSION_STRING		"1.3.1"

// (major << 16) | (minor << 8) | patch, as returned by GetRefVersion
#define REF_VERSION_NUMBER		((REF_VERSION_MAJOR << 16) | (REF_VERSION_MINOR << 8) | REF_VERSION_PATCH)

#endif	// REF_VERSION_H
