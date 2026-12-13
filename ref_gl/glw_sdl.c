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
** GLW_SDL.C
**
** The window and GL context made with SDL3: the glimp_t table glimp_sdl (gl_local.h), chosen by GetRefAPIEx when
** the host offers REFEX_HOST_SDL. The host loads SDL3, starts its video and pumps the window's events; nothing here
** calls SDL_Init or SDL_Quit. On Windows SDL3.dll is delay-loaded, so no SDL3 function is called (and the DLL is not
** looked for) unless GLimp_SDLUsable found the host's copy in the process. The GL entry points stay those of the
** qgl layer (qgl_win.c on Windows, qgl_sdl.c elsewhere), and SDL's context comes from the same library: on Windows it
** is told to use the gl_driver DLL, elsewhere qgl_sdl.c has already had it load the library.
*/
#define R_LOG_AREA	LA_VIDEO		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#ifdef _WIN32
#include "glw_win.h"				// glw_state.log_fp: qgl_win.c's gl_log file, closed with the window as glw_imp.c does
#endif
#include <SDL3/SDL.h>

static SDL_Window		*glw_window;
static SDL_GLContext	glw_context;
#ifdef _WIN32
static qboolean			glw_libloaded;		// SDL_GL_LoadLibrary succeeded for this window
#endif

/*
** GLimp_SDLUsable
**
** True when the host's SDL3 is in the process and at least the minor release this renderer was built with (a
** function it calls may be missing from an older one).
*/
qboolean GLimp_SDLUsable( void )
{
#ifdef _WIN32
	if ( !GetModuleHandleA( "SDL3.dll" ) )
		return false;	// the host has none: never let the delay-load look for one
#endif
	return SDL_GetVersion() >= SDL_VERSIONNUM( SDL_MAJOR_VERSION, SDL_MINOR_VERSION, 0 );
}

static qboolean GLimp_Init_sdl( void *hinstance, void *wndproc )
{
	int version = SDL_GetVersion();

	if ( !SDL_WasInit( SDL_INIT_VIDEO ) )
	{
		R_Printf( PRINT_ALL, "GLimp_Init() - SDL3 video is not started\n" );
		return false;
	}
	R_Printf( PRINT_DEVELOPER, "...SDL3 %d.%d.%d, video driver %s\n", SDL_VERSIONNUM_MAJOR( version ),
		SDL_VERSIONNUM_MINOR( version ), SDL_VERSIONNUM_MICRO( version ), SDL_GetCurrentVideoDriver() );
	return true;
}

static void GLimp_Shutdown_sdl( void )
{
	if ( glw_context )
	{
		SDL_GL_MakeCurrent( glw_window, NULL );
		SDL_GL_DestroyContext( glw_context );
		glw_context = NULL;
	}
	if ( glw_window )
	{
		SDL_DestroyWindow( glw_window );
		glw_window = NULL;
	}
#ifdef _WIN32
	if ( glw_libloaded )
	{
		SDL_GL_UnloadLibrary();
		glw_libloaded = false;
	}
	if ( glw_state.log_fp )
	{
		fclose( glw_state.log_fp );
		glw_state.log_fp = NULL;
	}
#endif
	gl_state.fullscreen = false;
}

/*
** GLW_CreateWindowGL
**
** A hidden window and a current context for one pixel format: colour 24, no alpha, double buffered, as glw_imp.c asks,
** depth 24: no driver offers a 32-bit depth window format, and where nothing matches the request SDL 3.4 on Windows
** falls back to pixel format 1, which is not double buffered. An 8-bit stencil buffer (the model shadows draw once
** per pixel), else none, as glw_imp.c.
*/
static qboolean GLW_CreateWindowGL( int width, int height, SDL_WindowFlags flags, int samples, int stereo )
{
	int		stencil;

	for ( stencil = 8; stencil >= 0; stencil -= 8 )
	{
		SDL_GL_ResetAttributes();
		SDL_GL_SetAttribute( SDL_GL_RED_SIZE, 8 );
		SDL_GL_SetAttribute( SDL_GL_GREEN_SIZE, 8 );
		SDL_GL_SetAttribute( SDL_GL_BLUE_SIZE, 8 );
		SDL_GL_SetAttribute( SDL_GL_ALPHA_SIZE, 0 );
		SDL_GL_SetAttribute( SDL_GL_DEPTH_SIZE, 24 );
		SDL_GL_SetAttribute( SDL_GL_STENCIL_SIZE, stencil );
		SDL_GL_SetAttribute( SDL_GL_DOUBLEBUFFER, 1 );
		SDL_GL_SetAttribute( SDL_GL_STEREO, stereo );
		SDL_GL_SetAttribute( SDL_GL_MULTISAMPLEBUFFERS, samples ? 1 : 0 );
		SDL_GL_SetAttribute( SDL_GL_MULTISAMPLESAMPLES, samples );
		SDL_GL_SetAttribute( SDL_GL_ACCELERATED_VISUAL, 1 );	// no unaccelerated format in place of a refused one

		if ( ( glw_window = SDL_CreateWindow( "Kingpin", width, height, flags ) ) == NULL )
			continue;		// where the window's pixel format is chosen with it (X11)
		if ( ( glw_context = SDL_GL_CreateContext( glw_window ) ) != NULL )		// and makes it current
			return true;
		SDL_DestroyWindow( glw_window );
		glw_window = NULL;
	}
	return false;
}

/*
** GLW_InitGL
**
** The window and context, with glw_imp.c's choices: gl_multisample samples, halved while refused, then none;
** stereo with cl_stereo, dropped when refused; no software renderer unless gl_allow_software.
*/
static qboolean GLW_InitGL( int width, int height, SDL_WindowFlags flags )
{
	extern cvar_t *gl_allow_software;
	cvar_t		*stereo;
	const char	*renderer;
	int			want_samples = 0, samples, want_stereo, got_stereo = 0, colour[3] = { 0, 0, 0 }, depth = 0, stencil = 0;
	int			doublebuffer = 0, accelerated = 0;
	qboolean	made = false;

	stereo = ri.Cvar_Get( "cl_stereo", "0", 0 );
	want_stereo = stereo->value != 0;
	if ( want_stereo )
		R_Printf( PRINT_ALL, "...attempting to use stereo\n" );
	if ( gl_multisample->value >= 2 )
		want_samples = gl_multisample->value > 16 ? 16 : (int) gl_multisample->value;

	for ( ; want_stereo >= 0 && !made; want_stereo-- )
	{
		for ( samples = want_samples; samples >= 2; samples /= 2 )
		{
			made = GLW_CreateWindowGL( width, height, flags, samples, want_stereo );
			if ( made )
				break;
		}
		if ( !made )
		{
			samples = 0;
			made = GLW_CreateWindowGL( width, height, flags, 0, want_stereo );
		}
	}
	if ( !made )
	{
		R_Printf( PRINT_ALL, "GLimp_Init() - no window with an OpenGL context: %s\n", SDL_GetError() );
		return false;
	}
	gl_swapinterval->modified = true;	// GL_UpdateSwapInterval sets it for the new context

	if ( want_samples )
	{
		if ( samples )
		{
			R_Printf( PRINT_ALL, "...using %dx multisampling\n", samples );
			r_logstats.msaa = samples;	// gl_logstats.c
		}
		else
			RLOGF( LA_VIDEO, LL_WARN, "WARNING: multisampling not available, using the ordinary pixel format\n" );
	}

	SDL_GL_GetAttribute( SDL_GL_STEREO, &got_stereo );
	gl_state.stereo_enabled = got_stereo != 0;
	if ( !got_stereo && stereo->value != 0 )
	{
		RLOGF( LA_VIDEO, LL_WARN, "WARNING: failed to select stereo pixel format\n" );
		ri.Cvar_SetValue( "cl_stereo", 0 );
	}

	renderer = (const char *) qglGetString( GL_RENDERER );
	if ( renderer && !Q_stricmp( (char *) renderer, "gdi generic" ) && !gl_allow_software->value )
	{
		R_Printf( PRINT_ALL, "GLimp_Init() - no hardware acceleration detected\n" );
		return false;
	}

	SDL_GL_GetAttribute( SDL_GL_RED_SIZE, &colour[0] );
	SDL_GL_GetAttribute( SDL_GL_GREEN_SIZE, &colour[1] );
	SDL_GL_GetAttribute( SDL_GL_BLUE_SIZE, &colour[2] );
	SDL_GL_GetAttribute( SDL_GL_DEPTH_SIZE, &depth );
	SDL_GL_GetAttribute( SDL_GL_STENCIL_SIZE, &stencil );
	SDL_GL_GetAttribute( SDL_GL_DOUBLEBUFFER, &doublebuffer );
	SDL_GL_GetAttribute( SDL_GL_ACCELERATED_VISUAL, &accelerated );
	R_Printf( PRINT_DEVELOPER, "GL PFD: color(%d-bits) Z(%d-bit) stencil(%d-bit)\n", colour[0] + colour[1] + colour[2], depth, stencil );
	RLOG( LA_VIDEO, doublebuffer ? LL_INFO : LL_WARN, "video.pixelformat",
		"colour=%d depth=%d stencil=%d samples=%d stereo=%d doublebuffer=%d accelerated=%d",
		colour[0] + colour[1] + colour[2], depth, stencil, samples, got_stereo != 0, doublebuffer, accelerated );
	if ( !doublebuffer )
		RLOGF( LA_VIDEO, LL_WARN, "WARNING: the window's pixel format is not double buffered: the picture may not be shown\n" );
	return true;
}

/*
** GLW_CreateWindow
**
** Windowed: the outer frame's corner at vid_xpos / vid_ypos, resizable with vid_nativefs. Fullscreen: on the display
** under vid_xpos / vid_ypos (the one the window was last on), in display mode *mode, or at the desktop's size without
** a mode change when mode is NULL. False when any step failed; nothing is left behind then.
*/
static qboolean GLW_CreateWindow( int width, int height, qboolean fullscreen, SDL_DisplayID display,
	const SDL_DisplayMode *mode )
{
	SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN;
	int			x, y, top = 0, left = 0;

	if ( !fullscreen && vid_nativefs->value )
		flags |= SDL_WINDOW_RESIZABLE;

#ifdef _WIN32
	// SDL's context comes from the gl_driver DLL qgl_win.c loaded the qgl entry points from
	if ( !SDL_GL_LoadLibrary( gl_driver->string ) )
	{
		R_Printf( PRINT_ALL, "GLimp_Init() - SDL_GL_LoadLibrary (\"%s\") failed: %s\n", gl_driver->string, SDL_GetError() );
		return false;
	}
	glw_libloaded = true;
#endif

	if ( !GLW_InitGL( width, height, flags ) )
		goto fail;

	if ( fullscreen )
	{
		SDL_SetWindowPosition( glw_window, SDL_WINDOWPOS_CENTERED_DISPLAY( display ), SDL_WINDOWPOS_CENTERED_DISPLAY( display ) );
		if ( !SDL_SetWindowFullscreenMode( glw_window, mode ) || !SDL_SetWindowFullscreen( glw_window, true ) )
		{
			R_Printf( PRINT_ALL, "...fullscreen failed: %s\n", SDL_GetError() );
			goto fail;
		}
	}
	else
	{
		x = (int) ri.Cvar_Get( "vid_xpos", "0", 0 )->value;
		y = (int) ri.Cvar_Get( "vid_ypos", "0", 0 )->value;
		SDL_GetWindowBordersSize( glw_window, &top, &left, NULL, NULL );
		SDL_SetWindowPosition( glw_window, x + left, y + top );
	}

	SDL_ShowWindow( glw_window );
	SDL_RaiseWindow( glw_window );
	SDL_SyncWindow( glw_window );
	gl_state.fullscreen = fullscreen;

	// the sound and input systems need the new window
	ri.Vid_NewWindow( width, height );
	return true;

fail:
	GLimp_Shutdown_sdl();
	return false;
}

/*
** GLimp_SetMode_sdl
**
** glw_imp.c's choices with SDL3 calls: vid_nativefs fullscreen is a borderless window of the desktop's size; without
** it, fullscreen changes the display mode, falling back to a window when the display has no mode of that size.
** gl_bitdepth has no effect.
*/
static rserr_t GLimp_SetMode_sdl( int *pwidth, int *pheight, int mode, qboolean fullscreen )
{
	int						width, height;
	const char				*win_fs[] = { "W", "FS" };
	SDL_Rect				where;
	SDL_DisplayID			display;
	const SDL_DisplayMode	*desktop;
	SDL_DisplayMode			dm;

	R_Printf( PRINT_DEVELOPER, "Initializing OpenGL display\n" );

	R_Printf( PRINT_ALL, "...setting mode %d:", mode );

	if ( !ri.Vid_GetModeInfo( &width, &height, mode ) )
	{
		R_Printf( PRINT_ALL, " invalid mode\n" );
		return rserr_invalid_mode;
	}

	R_Printf( PRINT_ALL, " %d %d %s\n", width, height, win_fs[fullscreen] );

	// destroy the existing window
	if ( glw_window )
		GLimp_Shutdown_sdl();

	// the display under the window's last position
	where.x = (int) ri.Cvar_Get( "vid_xpos", "0", 0 )->value;
	where.y = (int) ri.Cvar_Get( "vid_ypos", "0", 0 )->value;
	where.w = width;
	where.h = height;
	if ( ( display = SDL_GetDisplayForRect( &where ) ) == 0 )
		display = SDL_GetPrimaryDisplay();

	if ( fullscreen && vid_nativefs->value )
	{
		if ( ( desktop = SDL_GetDesktopDisplayMode( display ) ) != NULL )
		{
			width = desktop->w;
			height = desktop->h;
		}
		R_Printf( PRINT_ALL, "...desktop fullscreen %d %d\n", width, height );

		*pwidth = width;
		*pheight = height;
		if ( !GLW_CreateWindow( width, height, true, display, NULL ) )
			return rserr_invalid_mode;
		return rserr_ok;
	}

	*pwidth = width;
	*pheight = height;

	if ( fullscreen )
	{
		R_Printf( PRINT_ALL, "...attempting fullscreen\n" );
		if ( SDL_GetClosestFullscreenDisplayMode( display, width, height, 0.0f, false, &dm ) && dm.w == width && dm.h == height
			&& GLW_CreateWindow( width, height, true, display, &dm ) )
			return rserr_ok;

		R_Printf( PRINT_ALL, "...no fullscreen mode %d %d, setting windowed mode\n", width, height );
		if ( !GLW_CreateWindow( width, height, false, display, NULL ) )
			return rserr_invalid_mode;
		return rserr_invalid_fullscreen;
	}

	R_Printf( PRINT_ALL, "...setting windowed mode\n" );
	if ( !GLW_CreateWindow( width, height, false, display, NULL ) )
		return rserr_invalid_mode;
	return rserr_ok;
}

/*
** GLimp_CheckResize_sdl
**
** Windowed mode with vid_nativefs: the render size follows the window's (R_WindowResized).
*/
static void GLimp_CheckResize_sdl( void )
{
	int w, h;

	if ( !glw_window || gl_state.fullscreen || !vid_nativefs->value )
		return;
	if ( SDL_GetWindowFlags( glw_window ) & SDL_WINDOW_MINIMIZED )
		return;
	if ( SDL_GetWindowSizeInPixels( glw_window, &w, &h ) )
		R_WindowResized( w, h );
}

static void GLimp_EndFrame_sdl( void )
{
	if ( Q_stricmp( gl_drawbuffer->string, "GL_BACK" ) == 0 )
	{
		if ( !SDL_GL_SwapWindow( glw_window ) )
			ri.Sys_Error( ERR_FATAL, "GLimp_EndFrame() - SwapBuffers() failed!\n" );
	}
}

/*
** GLimp_AppActivate_sdl
**
** Nothing to do: SDL minimises a fullscreen window that loses the focus (the host sets
** SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS), and the system restores and raises the window it gives the focus to.
*/
static void GLimp_AppActivate_sdl( qboolean active )
{
}

const glimp_t glimp_sdl =
{
	GLimp_Init_sdl, GLimp_Shutdown_sdl, GLimp_SetMode_sdl, GLimp_CheckResize_sdl,
	GLimp_EndFrame_sdl, GLimp_AppActivate_sdl
};
