# Kingpin engine: kingpin.exe, and the renderer ref_gl.dll (ref_gl/CMakeLists.txt).
#   cmake --preset win64                                         (in tools/vc14env.cmd x64)
#   cmake --build --preset win64                                 (one of them: add --target kingpin or --target ref_gl)
#   cmake --install build/win64 --prefix <game folder>           (what a player needs; see install() below)
# The build tree is build/<preset>, and kingpin.exe and ref_gl.dll (each with its .pdb and .map) are at its top, side by
# side as in the game folder, with the SDL3.dll the engine loads. The Windows engine is a 64-bit program. It plays a
# 64-bit game library (gamex86_64.dll), or the original game's 32-bit gamex86.dll in kpgamehost.exe, a 32-bit program
# built on its own by the preset
# win32-gamehost (tools/vc14env.cmd, the x86 compiler) and installed beside kingpin.exe:
#   cmake --preset win32-gamehost && cmake --build --preset win32-gamehost
#   cmake --install build/win32-gamehost --prefix <game folder>
# The preset win32-release builds the 32-bit engine and renderer for the tests only (they check the renderer's interface
# with the original engine and the same pictures on x86); nothing of it is installed.
# Outside Windows (presets linux-gcc, linux-clang and linux-asan) the engine is the executable kingpin and the renderer
# ref_gl.so, side by side at the top of the build tree with the SDL3 library both load (libSDL3.so.0, found through
# the run path $ORIGIN).
# Options: -DKP_BUILDID_OVERRIDE=<text> writes <text> as the build's commit, for that configure only (to compare two
# builds file for file). -DKP_BUILD_TESTS=ON builds the tests (tests/CMakeLists.txt); ctest runs them.

cmake_minimum_required(VERSION 3.28)
project(kingpin LANGUAGES C)

option(KP_BUILD_TESTS "Build the tests (tests/) and register them with CTest" OFF)
option(KP_GAMEHOST_ONLY "Build only kpgamehost.exe (32-bit Windows): the program that runs a 32-bit game library for the 64-bit engine" OFF)

include(cmake/compiler.cmake)

# kpgamehost.exe, the 32-bit program in which the 64-bit engine runs a 32-bit game library (server/sv_gamehost.h); it
# goes beside the 64-bit kingpin.exe. A 32-bit program, so only a 32-bit Windows build makes it.
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
	add_executable(kpgamehost win32/gamehost.c server/sv_gamemsg.c server/sv_gameworld.c server/sv_world.c
		qcommon/cmodel.c qcommon/md4.c qcommon/pmove.c qcommon/zone.c game/q_shared.c)
	target_link_libraries(kpgamehost PRIVATE kernel32)
endif()
if(KP_GAMEHOST_ONLY)
	if(NOT TARGET kpgamehost)
		message(FATAL_ERROR "KP_GAMEHOST_ONLY builds kpgamehost.exe, a 32-bit Windows program: use the preset win32-gamehost")
	endif()
	install(TARGETS kpgamehost RUNTIME DESTINATION .)
	return()
endif()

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

set(KP_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/gen")

# the release, the commit and the dirty flag, for common.c (version string) and the version resource
kp_buildid_target(kp_buildid engine "${KP_GEN_DIR}/kp_build.h")

# the platform's system layer and the version resource
if(WIN32)
	set(KP_PLATFORM_SOURCES
		win32/conproc.c win32/in_joy.c win32/kplog_win.c win32/net_wins.c win32/q_shwin.c win32/sys_crash.c
		win32/sys_tcp.c win32/sys_win.c win32/win_focus.c)
	set(KP_RESOURCE win32/kingpin.rc)
else()
	set(KP_PLATFORM_SOURCES
		unix/in_joy_null.c unix/kplog_unix.c unix/net_udp.c unix/q_shunix.c unix/sys_signal.c unix/sys_tcp.c
		unix/sys_unix.c)
endif()
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
	# a 64-bit engine plays 32-bit game libraries in kpgamehost.exe (above)
	list(APPEND KP_PLATFORM_SOURCES server/sv_gamehost.c server/sv_gamemsg.c win32/sys_gamehost.c)
endif()

# the SDL3 layer: the window, input and sound
set(KP_SDL_SOURCES sdl/in_sdl.c sdl/snd_sdl.c sdl/vid_sdl.c)

# In link order. client/stb_vorbis.c is not listed: client/snd_codec.c includes it.
set(KP_ENGINE_SOURCES
	client/cdaudio.c client/cl_anim.c client/cl_animcore.c client/cl_casingcore.c client/cl_casings.c client/cl_cin.c
	client/cl_demoplay.c client/cl_dlsched.c client/cl_ents.c client/cl_fx.c client/cl_inflate.c client/cl_input.c
	client/cl_inv.c client/cl_main.c client/cl_master.c client/cl_movecore.c client/cl_netstats.c client/cl_parse.c
	client/cl_pred.c client/cl_predcore.c client/cl_scrn.c client/cl_srvlist.c client/cl_tent.c client/cl_view.c client/cl_world.c
	client/cl_xdl.c client/console.c client/in_main.c client/keys.c client/menu.c client/qmenu.c
	client/snd_async.c client/snd_codec.c client/snd_dma.c client/snd_mem.c client/snd_mix.c client/snd_music.c
	client/snd_reverb.c client/snd_set.c client/snd_setplay.c
	qcommon/cmd.c qcommon/cmodel.c qcommon/common.c qcommon/crc.c qcommon/cvar.c qcommon/files.c
	qcommon/kplog.c qcommon/kpperf.c qcommon/kptimescale.c qcommon/md4.c qcommon/msg.c qcommon/msg_tent.c qcommon/net_chan.c qcommon/pmove.c qcommon/sha256.c
	qcommon/zone.c
	server/sv_ccmds.c server/sv_collision.c server/sv_demo.c server/sv_ext.c server/sv_file.c server/sv_gamespy.c server/sv_ents.c server/sv_game.c server/sv_gameworld.c
	server/sv_deflate.c server/sv_init.c server/sv_main.c server/sv_send.c server/sv_user.c server/sv_world.c
	${KP_SDL_SOURCES} client/vid_menu.c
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
target_compile_definitions(kingpin PRIVATE $<$<COMPILE_LANGUAGE:C>:KP_TIMEDEMO_UNCAPPED>)
target_include_directories(kingpin PRIVATE "${KP_GEN_DIR}")
# SDL3 is loaded at start-up (never started on a dedicated server), from the engine's own folder: the build copies it there
target_link_libraries(kingpin PRIVATE SDL3::SDL3)
if(WIN32)
	target_link_libraries(kingpin PRIVATE winmm wsock32 kernel32 user32 gdi32 advapi32 ole32 bcrypt)
	add_custom_command(TARGET kingpin POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:SDL3::SDL3-shared>" "$<TARGET_FILE_DIR:kingpin>"
		VERBATIM)
else()
	# Nothing of the engine is exported (C_VISIBILITY_PRESET, and the executable is not linked with -rdynamic). libm stays
	# a needed library even where the linker drops unused ones by default: a game library may take its maths functions
	# from the executable's. SDL3 is found through the run path, under its soname.
	find_package(Threads REQUIRED)
	target_link_libraries(kingpin PRIVATE "-Wl,--push-state,--no-as-needed" m "-Wl,--pop-state"
		${CMAKE_DL_LIBS} Threads::Threads)
	set_target_properties(kingpin PROPERTIES C_VISIBILITY_PRESET hidden BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
	add_custom_command(TARGET kingpin POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_SONAME_FILE:SDL3::SDL3-shared>"
			"$<TARGET_FILE_DIR:kingpin>/$<TARGET_SONAME_FILE_NAME:SDL3::SDL3-shared>"
		VERBATIM)
endif()

# the renderer, ref_gl.dll or ref_gl.so
add_subdirectory(ref_gl)

# what goes into the game folder (the symbols and the map files stay in the build tree): the engine, the renderer,
# main/retail.cfg, and the SDL3 library the engine loads (libSDL3.so.0 outside Windows; SDL3.dll and its licence on
# Windows). The 32-bit Windows build is for the tests and installs nothing: 2.0 ships the 64-bit engine.
if(NOT (WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4))
	install(TARGETS kingpin ref_gl RUNTIME DESTINATION . LIBRARY DESTINATION .)
	install(FILES ship/main/retail.cfg DESTINATION main)
	if(WIN32)
		install(FILES "$<TARGET_FILE:SDL3::SDL3-shared>" DESTINATION .)
		install(FILES "${SDL3_DIR}/../LICENSE.txt" DESTINATION . RENAME SDL3-LICENSE.txt)
	else()
		install(FILES "${CMAKE_BINARY_DIR}/$<TARGET_SONAME_FILE_NAME:SDL3::SDL3-shared>" DESTINATION .)
	endif()
endif()

if(KP_BUILD_TESTS)
	enable_testing()
	add_subdirectory(tests)
endif()
