# Kingpin engine: kingpin.exe, and the renderer ref_gl.dll (ref_gl/CMakeLists.txt).
#   cmake --preset win32-release
#   cmake --build --preset win32-release                         (one of them: add --target kingpin or --target ref_gl)
#   cmake --install build/win32-release --prefix <game folder>    (what a player needs; see install() below)
# Run from an environment where the x86 compiler is found (tools/vc14env.cmd). The build tree is build/<preset>, and
# kingpin.exe and ref_gl.dll (each with its .pdb and .map) are at its top, side by side as in the game folder.
# Preset win64 (tools/vc14env.cmd x64) builds both for x64 in build/win64: a check that the code compiles and links as
# 64-bit, never run or shipped.
# Outside Windows (presets linux-gcc, linux-clang and linux-asan) the engine is the executable kingpin and the renderer
# ref_gl.so, side by side at the top of the build tree with the SDL3 library both load (libSDL3.so.0, found through
# the run path $ORIGIN).
# Options: -DKP_BUILDID_OVERRIDE=<text> writes <text> as the build's commit, for that configure only (to compare two
# builds file for file).
#   -DKP_PLATFORM=win32|sdl: on Windows, the platform layer for the window, input and sound: win32 (the default), the
#   Windows API layer of win32/, or sdl, the SDL3 layer of sdl/, the only one elsewhere (preset win32-sdl).
#   ref_gl.dll needs SDL3 to build with either: it can make its window with the host's SDL3, which it delay-loads.

cmake_minimum_required(VERSION 3.28)
project(kingpin LANGUAGES C)

include(cmake/compiler.cmake)
include(cmake/buildid.cmake)

# 3.2.12 is the first SDL3 whose wheel events count whole clicks
find_package(SDL3 3.2.12 CONFIG COMPONENTS SDL3-shared)
if(NOT SDL3_FOUND)
	message(FATAL_ERROR "SDL3 3.2.12 or later not found. Windows: unpack SDL3-devel-<version>-VC.zip, from the SDL "
		"project's releases, into deps/ (the presets look there), or configure with -DSDL3_ROOT=<the unpacked folder>. "
		"Debian and Ubuntu: apt install libsdl3-dev.")
endif()
message(STATUS "SDL3 ${SDL3_VERSION}: ${SDL3_DIR}")

# the programs at the top of the build tree, laid out as in the game folder (outside Windows ref_gl.so is a library
# output, not a runtime one)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

if(WIN32)
	set(KP_PLATFORM win32 CACHE STRING "Platform layer for the window, input and sound: win32 or sdl")
	set_property(CACHE KP_PLATFORM PROPERTY STRINGS win32 sdl)
else()
	set(KP_PLATFORM sdl)
endif()

set(KP_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/gen")

# the release, the commit and the dirty flag, for common.c (version string) and the version resource
kp_buildid_target(kp_buildid engine "${KP_GEN_DIR}/kp_build.h")

# the platform layer's input, sound and window files
if(KP_PLATFORM STREQUAL "win32")
	set(KP_INPUT_SOURCE win32/in_win.c)
	set(KP_SOUND_SOURCE win32/snd_win.c)
	set(KP_VIDEO_SOURCE win32/vid_dll.c)
elseif(KP_PLATFORM STREQUAL "sdl")
	set(KP_INPUT_SOURCE sdl/in_sdl.c)
	set(KP_SOUND_SOURCE sdl/snd_sdl.c)
	set(KP_VIDEO_SOURCE sdl/vid_sdl.c)
else()
	message(FATAL_ERROR "KP_PLATFORM is \"${KP_PLATFORM}\": win32 or sdl")
endif()

# the platform's system layer and the version resource; client/vid_menu.c keeps its place in the link order (it was
# win32/vid_menu.c)
if(WIN32)
	set(KP_PLATFORM_SOURCES
		win32/cd_win.c win32/conproc.c win32/in_joy.c ${KP_INPUT_SOURCE} win32/net_wins.c win32/q_shwin.c
		${KP_SOUND_SOURCE} win32/sys_crash.c win32/sys_tcp.c win32/sys_win.c ${KP_VIDEO_SOURCE} win32/win_focus.c
		client/vid_menu.c)
	set(KP_RESOURCE win32/kingpin.rc)
else()
	set(KP_PLATFORM_SOURCES
		unix/cd_null.c unix/in_joy_null.c unix/net_udp.c unix/q_shunix.c unix/sys_signal.c unix/sys_tcp.c
		unix/sys_unix.c ${KP_INPUT_SOURCE} ${KP_SOUND_SOURCE} ${KP_VIDEO_SOURCE} client/vid_menu.c)
endif()
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
	# a 64-bit engine plays 32-bit game libraries in kpgamehost.exe (below)
	list(APPEND KP_PLATFORM_SOURCES server/sv_gamehost.c server/sv_gamemsg.c win32/sys_gamehost.c)
endif()

# In link order. client/stb_vorbis.c is not listed: client/snd_codec.c includes it.
set(KP_ENGINE_SOURCES
	client/cl_anim.c client/cl_animcore.c client/cl_casingcore.c client/cl_casings.c client/cl_cin.c
	client/cl_dlsched.c client/cl_ents.c client/cl_fx.c client/cl_inflate.c client/cl_input.c
	client/cl_inv.c client/cl_main.c client/cl_master.c client/cl_movecore.c client/cl_netstats.c client/cl_parse.c
	client/cl_pred.c client/cl_scrn.c client/cl_srvlist.c client/cl_tent.c client/cl_view.c
	client/cl_xdl.c client/console.c client/in_main.c client/keys.c client/menu.c client/qmenu.c
	client/snd_codec.c client/snd_dma.c client/snd_mem.c client/snd_mix.c client/snd_music.c
	client/snd_set.c client/snd_setplay.c
	qcommon/cmd.c qcommon/cmodel.c qcommon/common.c qcommon/crc.c qcommon/cvar.c qcommon/files.c
	qcommon/kplog.c qcommon/kpperf.c qcommon/kptimescale.c qcommon/md4.c qcommon/net_chan.c qcommon/pmove.c
	qcommon/zone.c
	server/sv_ccmds.c server/sv_gamespy.c server/sv_ents.c server/sv_game.c server/sv_gameworld.c
	server/sv_init.c server/sv_main.c server/sv_send.c server/sv_user.c server/sv_world.c
	${KP_PLATFORM_SOURCES}
	game/m_flash.c game/q_shared.c
	${KP_RESOURCE}
	)

if(WIN32)
	add_executable(kingpin WIN32 ${KP_ENGINE_SOURCES})
else()
	add_executable(kingpin ${KP_ENGINE_SOURCES})
endif()
add_dependencies(kingpin kp_buildid)
target_compile_definitions(kingpin PRIVATE $<$<COMPILE_LANGUAGE:C>:KP_NO_CDCHECK KP_TIMEDEMO_UNCAPPED>)
target_include_directories(kingpin PRIVATE "${KP_GEN_DIR}")
if(WIN32)
	target_link_libraries(kingpin PRIVATE winmm wsock32 kernel32 user32 gdi32 advapi32 ole32)
	if(KP_PLATFORM STREQUAL "sdl")
		# SDL3.dll is loaded at start-up, so it goes beside kingpin.exe
		target_link_libraries(kingpin PRIVATE SDL3::SDL3)
		add_custom_command(TARGET kingpin POST_BUILD
			COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:SDL3::SDL3-shared>" "$<TARGET_FILE_DIR:kingpin>"
			VERBATIM)
	endif()
else()
	# Nothing of the engine is exported (C_VISIBILITY_PRESET, and the executable is not linked with -rdynamic). libm stays
	# a needed library even where the linker drops unused ones by default: a game library may take its maths functions
	# from the executable's. SDL3 is loaded at start-up (never started on a dedicated server), from the binary's own
	# folder first: the library is copied there under its soname.
	find_package(Threads REQUIRED)
	target_link_libraries(kingpin PRIVATE SDL3::SDL3 "-Wl,--push-state,--no-as-needed" m "-Wl,--pop-state"
		${CMAKE_DL_LIBS} Threads::Threads)
	set_target_properties(kingpin PROPERTIES C_VISIBILITY_PRESET hidden BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
	add_custom_command(TARGET kingpin POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_SONAME_FILE:SDL3::SDL3-shared>"
			"$<TARGET_FILE_DIR:kingpin>/$<TARGET_SONAME_FILE_NAME:SDL3::SDL3-shared>"
		VERBATIM)
endif()

# kpgamehost.exe, the 32-bit program in which the 64-bit engine runs a 32-bit game library (server/sv_gamehost.h); it
# goes beside the 64-bit kingpin.exe. A 32-bit program, so it is built by the 32-bit Windows presets.
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
	add_executable(kpgamehost win32/gamehost.c server/sv_gamemsg.c server/sv_gameworld.c server/sv_world.c
		qcommon/cmodel.c qcommon/md4.c qcommon/pmove.c qcommon/zone.c game/q_shared.c)
	target_link_libraries(kpgamehost PRIVATE kernel32)
	install(TARGETS kpgamehost RUNTIME DESTINATION . COMPONENT gamehost EXCLUDE_FROM_ALL)
endif()

# the renderer, ref_gl.dll or ref_gl.so
add_subdirectory(ref_gl)

# what goes into the game folder (the symbols and the map files stay in the build tree): the engine, the renderer,
# main/retail.cfg, and the SDL3 library the engine loads (libSDL3.so.0 outside Windows; SDL3.dll and its licence in
# SDL builds on Windows)
install(TARGETS kingpin ref_gl RUNTIME DESTINATION . LIBRARY DESTINATION .)
install(FILES ship/main/retail.cfg DESTINATION main)
if(NOT WIN32)
	install(FILES "${CMAKE_BINARY_DIR}/$<TARGET_SONAME_FILE_NAME:SDL3::SDL3-shared>" DESTINATION .)
elseif(KP_PLATFORM STREQUAL "sdl")
	install(FILES "$<TARGET_FILE:SDL3::SDL3-shared>" DESTINATION .)
	install(FILES "${SDL3_DIR}/../LICENSE.txt" DESTINATION . RENAME SDL3-LICENSE.txt)
endif()
