# kp-refgl: the renderer (ref_gl.dll) for Kingpin: Life of Crime. A target of the repository's top-level
# CMakeLists.txt (add_subdirectory(ref_gl)), which puts the DLL beside kingpin.exe.

set(REF_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/gen")

# the commit the build comes from and whether tracked files differ from it, for gl_crash.c and the version resource
kp_buildid_target(ref_buildid ref "${REF_GEN_DIR}/ref_build.h")

# the window and OpenGL binding, the platform layer, the version resource and the exports (ref_gl.def: GetRefAPI,
# GetRefAPIEx, GetRefVersion)
if(WIN32)
	set(REF_GL_WINDOW_SOURCES glw_imp.c)
	set(REF_GL_PLATFORM_SOURCES q_shwin.c qgl_win.c)
	set(REF_GL_RESOURCE ref_gl.rc ref_gl.def)
endif()

# In link order.
set(REF_GL_SOURCES
	gl_draw.c gl_image.c gl_light.c gl_mesh.c gl_model.c
	gl_rmain.c gl_rmisc.c gl_rsurf.c gl_warp.c
	${REF_GL_WINDOW_SOURCES}
	q_shared.c
	${REF_GL_PLATFORM_SOURCES}
	gl_envmap.c gl_sprfx.c gl_part.c gl_mlight.c gl_refl.c gl_lpaint.c
	gl_prof.c gl_fx.c gl_glstate.c gl_fxtest.c gl_mdigest.c gl_imgdec.c
	gl_imgenc.c gl_rmload.c gl_rmhd.c gl_rmgltf.c gl_rmmd3.c gl_rmskel.c gl_rmanim.c gl_rmprops.c
	gl_cgltf.c gl_rmdraw.c gl_rmgpu.c gl_rworld.c gl_rovl.c gl_rdrip.c
	gl_post.c gl_rmtest.c gl_caps.c gl_buffer.c gl_program.c gl_vstate.c
	gl_selftest.c mikktspace.c gl_logstats.c gl_clarity.c gl_crash.c
	${REF_GL_RESOURCE}
	)

if(WIN32)
	add_library(ref_gl SHARED ${REF_GL_SOURCES})
else()
	# no window and GL layer outside Windows yet: the sources are compiled, nothing is linked
	add_library(ref_gl OBJECT ${REF_GL_SOURCES})
	# qgl.h takes the OpenGL declarations from SDL3's header outside Windows: SDL3's headers only, no library yet
	find_package(SDL3 CONFIG QUIET COMPONENTS Headers)
	if(NOT SDL3_FOUND)
		message(FATAL_ERROR "SDL3 not found. Outside Windows the renderer needs the SDL3 development files (SDL3Config.cmake "
			"and the headers). Ubuntu 26.04 and later: apt install libsdl3-dev. Systems without an SDL3 package (Ubuntu 24.04 "
			"and older): build and install SDL3 from its source release, then configure again with "
			"-DCMAKE_PREFIX_PATH=<SDL3 install prefix>.")
	endif()
	message(STATUS "SDL3 ${SDL3_VERSION} (headers): ${SDL3_DIR}")
	target_link_libraries(ref_gl PRIVATE SDL3::Headers)
endif()
add_dependencies(ref_gl ref_buildid)
target_include_directories(ref_gl PRIVATE "$<$<COMPILE_LANGUAGE:RC>:${CMAKE_CURRENT_SOURCE_DIR}>" "${REF_GEN_DIR}")
if(WIN32)
	target_link_libraries(ref_gl PRIVATE kernel32 user32 gdi32 winmm advapi32)
endif()
# ref_gl.dll on every platform (no "lib" prefix), and no ref_gl_EXPORTS define: ref_gl.def names the exports
set_target_properties(ref_gl PROPERTIES
	PREFIX ""
	DEFINE_SYMBOL "")
if(NOT MSVC)
	# mikktspace.c is third-party code, kept as published (MSVC is silent at /W3): Clang flags two counters in it that are
	# set and never read
	set_source_files_properties(mikktspace.c PROPERTIES COMPILE_OPTIONS "-Wno-unused-but-set-variable")
endif()
