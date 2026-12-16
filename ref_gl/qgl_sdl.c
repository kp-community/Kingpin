/*
Copyright (C) 1997-2001 Id Software, Inc.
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
** QGL_SDL.C
**
** The qgl function pointers outside Windows, the counterpart of qgl_win.c: QGL_Init asks SDL3 to load the OpenGL
** library (SDL_GL_LoadLibrary) and fetches every OpenGL 1.1 entry point of qgl_funcs.h with SDL_GL_GetProcAddress;
** QGL_Shutdown gives the library back. glw_sdl.c's window and context use the same library: SDL loads it once and
** counts the users.
*/
#define R_LOG_AREA	LA_VIDEO		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#include <SDL3/SDL.h>

static qboolean	qgl_loaded;		// SDL_GL_LoadLibrary succeeded

// OpenGL 1.1 entry points: what the renderer calls (the driver's functions)
#define QGL_PROC( ret, name, params, args )	ret ( APIENTRY * qgl##name ) params;
#include "qgl_funcs.h"

void ( APIENTRY * qglPointParameterfEXT)( GLenum param, GLfloat value );
void ( APIENTRY * qglPointParameterfvEXT)( GLenum param, const GLfloat *value );
void ( APIENTRY * qglSelectTextureSGIS)( GLenum );
void ( APIENTRY * qglClientActiveTextureARB)( GLenum );		// the world vertex buffer sets two texcoord arrays
void ( APIENTRY * qglMTexCoord2fSGIS)( GLenum, GLfloat, GLfloat );

/*
** QGL_LibraryName
**
** The library SDL is asked to load for gl_driver: NULL (SDL's default, the system's OpenGL library) for "opengl32",
** the Windows name a config from Windows carries, with or without ".dll"; any other value is a library name or path.
*/
static const char *QGL_LibraryName( const char *driver )
{
	if ( !driver[0] || !Q_stricmp( (char *) driver, "opengl32" ) || !Q_stricmp( (char *) driver, "opengl32.dll" ) )
		return NULL;
	return driver;
}

void QGL_Shutdown( void )
{
	if ( qgl_loaded )
	{
		SDL_GL_UnloadLibrary();
		qgl_loaded = false;
	}

#define QGL_PROC( ret, name, params, args )	qgl##name = NULL;
#include "qgl_funcs.h"
}

/*
** QGL_Init
**
** Loads the OpenGL library for gl_driver and fetches its OpenGL 1.1 entry points; false (nothing kept) when the library
** cannot be loaded or lacks one of them. SDL3 video must be started (the host does that). The extension pointers are
** cleared: R_Init fetches them after the context exists.
*/
qboolean QGL_Init( const char *dllname )
{
	const char *library = QGL_LibraryName( dllname );

	if ( !SDL_GL_LoadLibrary( library ) )
	{
		R_Printf( PRINT_ALL, "QGL_Init() - SDL_GL_LoadLibrary (\"%s\") failed: %s\n", library ? library : "default", SDL_GetError() );
		return false;
	}
	qgl_loaded = true;

#define QGL_PROC( ret, name, params, args )	\
	if ( ( qgl##name = ( ret ( APIENTRY * ) params ) SDL_GL_GetProcAddress( "gl" #name ) ) == NULL ) \
	{ \
		R_Printf( PRINT_ALL, "QGL_Init() - gl" #name " not found in the OpenGL library\n" ); \
		QGL_Shutdown(); \
		return false; \
	}
#include "qgl_funcs.h"

	qglPointParameterfEXT = NULL;
	qglPointParameterfvEXT = NULL;
	qglSelectTextureSGIS = NULL;
	qglClientActiveTextureARB = NULL;
	qglMTexCoord2fSGIS = NULL;

	return true;
}

/*
** QGL_GetProcAddress (qgl.h): SDL_GL_GetProcAddress of the library QGL_Init loaded.
*/
void *QGL_GetProcAddress( const char *name )
{
	if ( !qgl_loaded )
		return NULL;
	return ( void * ) SDL_GL_GetProcAddress( name );
}

/*
** QGL_SetSwapInterval (qgl.h): gl_swapinterval for the current context.
*/
qboolean QGL_SetSwapInterval( int interval )
{
	if ( SDL_GL_SetSwapInterval( interval ) )
		return true;
	R_Printf( PRINT_DEVELOPER, "...SDL_GL_SetSwapInterval (%d) failed: %s\n", interval, SDL_GetError() );
	return false;
}
