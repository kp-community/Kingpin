# kp-refgl: the renderer (ref_gl.dll) for Kingpin: Life of Crime. A target of the repository's top-level
# CMakeLists.txt (add_subdirectory(ref_gl)), which puts the DLL beside kingpin.exe.

set(REF_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/gen")

# the commit the build comes from and whether tracked files differ from it, for gl_crash.c and the version resource
kp_buildid_target(ref_buildid ref "${REF_GEN_DIR}/ref_build.h")

# the window and OpenGL binding, the platform layer, the version resource and the exports (ref_gl.def: GetRefAPI,
# GetRefAPIEx, GetRefVersion). On Windows both window paths: glw_imp.c (Win32 and wgl) and glw_sdl.c (SDL3, for a host
# that offers it)
if(WIN32)
	set(REF_GL_WINDOW_SOURCES glw_imp.c glw_sdl.c)
	set(REF_GL_PLATFORM_SOURCES q_shwin.c qgl_win.c)
	set(REF_GL_RESOURCE ref_gl.rc ref_gl.def)
else()
	set(REF_GL_WINDOW_SOURCES glw_sdl.c)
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
	# the engine's SHA-256 (qcommon/sha256.c), for gl_rovl.c's check of the map the overlay was made for
	../qcommon/sha256.c
	)

if(WIN32)
	add_library(ref_gl SHARED ${REF_GL_SOURCES})
else()
	# no window and GL layer outside Windows yet: the sources are compiled, nothing is linked
	add_library(ref_gl OBJECT ${REF_GL_SOURCES})
	find_package(OpenGL)
	if(NOT OPENGL_INCLUDE_DIR)
		message(FATAL_ERROR "OpenGL headers (GL/gl.h) not found. Outside Windows the renderer needs the OpenGL development "
			"files. Debian and Ubuntu: apt install libgl-dev.")
	endif()
	target_include_directories(ref_gl PRIVATE "${OPENGL_INCLUDE_DIR}")
	target_link_libraries(ref_gl PRIVATE SDL3::Headers)
endif()
add_dependencies(ref_gl ref_buildid)
target_include_directories(ref_gl PRIVATE "$<$<COMPILE_LANGUAGE:RC>:${CMAKE_CURRENT_SOURCE_DIR}>" "${REF_GEN_DIR}")
if(WIN32)
	target_link_libraries(ref_gl PRIVATE kernel32 user32 gdi32 winmm)
	# SDL3.dll is delay-loaded: ref_gl.dll loads without it (the original kingpin.exe has none), and glw_sdl.c calls it
	# only after finding the host's copy in the process
	target_link_libraries(ref_gl PRIVATE SDL3::SDL3 delayimp)
	target_link_options(ref_gl PRIVATE "/DELAYLOAD:SDL3.dll")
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
