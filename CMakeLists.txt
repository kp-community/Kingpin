# Kingpin engine: kingpin.exe, and the renderer ref_gl.dll (ref_gl/CMakeLists.txt, which also builds on its own).
#   cmake --preset win32-release
#   cmake --build --preset win32-release
# Run from an environment where the x86 compiler is found (tools/vc14env.cmd). The build tree is build/cmake-win32.
# Options: -DKP_BUILDID_OVERRIDE=<text> writes <text> as the build's commit (to compare two builds file for file).

cmake_minimum_required(VERSION 3.28)
project(kingpin LANGUAGES C)
if(WIN32)
	enable_language(RC)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(compiler)
include(warnings)
include(buildid)

set(KP_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(KP_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/gen")

# the release, the commit and the dirty flag, for common.c (version string) and the version resource
kp_buildid_target(kp_buildid engine "${KP_GEN_DIR}/kp_build.h")

# In link order. client/stb_vorbis.c is not listed: client/snd_codec.c includes it.
set(KP_ENGINE_SOURCES
	client/cl_anim.c client/cl_animcore.c client/cl_casingcore.c client/cl_casings.c client/cl_cin.c
	client/cl_dlsched.c client/cl_ents.c client/cl_fx.c client/cl_inflate.c client/cl_input.c
	client/cl_inv.c client/cl_main.c client/cl_master.c client/cl_movecore.c client/cl_netstats.c client/cl_parse.c
	client/cl_pred.c client/cl_scrn.c client/cl_srvlist.c client/cl_tent.c client/cl_view.c
	client/cl_xdl.c client/console.c client/keys.c client/menu.c client/qmenu.c
	client/snd_codec.c client/snd_dma.c client/snd_mem.c client/snd_mix.c client/snd_music.c
	client/snd_set.c client/snd_setplay.c
	qcommon/cmd.c qcommon/cmodel.c qcommon/common.c qcommon/crc.c qcommon/cvar.c qcommon/files.c
	qcommon/kplog.c qcommon/kpperf.c qcommon/kptimescale.c qcommon/md4.c qcommon/net_chan.c qcommon/pmove.c
	server/sv_ccmds.c server/sv_gamespy.c server/sv_ents.c server/sv_game.c
	server/sv_init.c server/sv_main.c server/sv_send.c server/sv_user.c server/sv_world.c
	)
if(WIN32)
	list(APPEND KP_ENGINE_SOURCES
		win32/cd_win.c win32/conproc.c win32/in_win.c win32/net_wins.c win32/q_shwin.c
		win32/snd_win.c win32/sys_crash.c win32/sys_win.c win32/vid_dll.c win32/vid_menu.c)
endif()
list(APPEND KP_ENGINE_SOURCES game/m_flash.c game/q_shared.c)
if(WIN32)
	list(APPEND KP_ENGINE_SOURCES win32/kingpin.rc)
endif()

add_executable(kingpin WIN32 ${KP_ENGINE_SOURCES})
add_dependencies(kingpin kp_buildid)
kp_target_flags(kingpin kingpin)
kp_warnings(kingpin)
target_compile_definitions(kingpin PRIVATE $<$<COMPILE_LANGUAGE:C>:KP_NO_CDCHECK KP_TIMEDEMO_UNCAPPED>)
target_include_directories(kingpin PRIVATE "${KP_GEN_DIR}")
if(WIN32)
	target_link_libraries(kingpin PRIVATE winmm wsock32 kernel32 user32 gdi32 advapi32 ole32)
	set_source_files_properties(win32/kingpin.rc PROPERTIES OBJECT_DEPENDS "${KP_GEN_DIR}/kp_build.h")
endif()
set_source_files_properties(client/snd_codec.c PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/client/stb_vorbis.c")
set_target_properties(kingpin PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# the renderer, ref_gl.dll (build tree's ref_gl folder)
add_subdirectory(ref_gl)
