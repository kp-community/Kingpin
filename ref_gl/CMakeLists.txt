# Community Kingpin's renderer for Kingpin: Life of Crime (KP_REF_NAME: ref_kpc.dll, ref_kpc64.dll, ref_kpc64.so). A
# target of the repository's top-level CMakeLists.txt (add_subdirectory(ref_gl)), which names the files and puts the
# library beside the engine.

set(REF_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/gen")

# the commit the build comes from and whether tracked files differ from it, for gl_crash.c and the version resource
kp_buildid_target(ref_buildid ref "${REF_GEN_DIR}/ref_build.h")

# the GLSL sources as C strings (cmake/shaders.cmake), for the files that build programs
file(GLOB REF_SHADER_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.glsl")
kp_shaders_target(ref_shaders "${REF_GEN_DIR}/ref_shaders.h" ${REF_SHADER_SOURCES})

# the window and OpenGL binding, the platform layer, the version resource and the exports (GetRefAPI, GetRefAPIEx,
# GetRefVersion: ref_gl.def on Windows, ref_gl.ver elsewhere). On Windows both window paths: glw_imp.c (Win32 and wgl)
# and glw_sdl.c (SDL3, for a host that offers it); elsewhere SDL3 only, with the OpenGL library loaded through SDL3
# (qgl_sdl.c). On both, the engine's platform file (win32/q_shwin.c, unix/q_shunix.c) beside the renderer's own
if(WIN32)
	set(REF_GL_WINDOW_SOURCES glw_imp.c glw_sdl.c)
	set(REF_GL_PLATFORM_SOURCES q_shwin.c ../win32/q_shwin.c qgl_win.c ../win32/sys_sdldll.c)
	set(REF_GL_RESOURCE ref_gl.rc ref_gl.def)
else()
	set(REF_GL_WINDOW_SOURCES glw_sdl.c)
	set(REF_GL_PLATFORM_SOURCES q_shunix.c ../unix/q_shunix.c qgl_sdl.c)
endif()

# In link order.
set(REF_GL_SOURCES
	gl_draw.c gl_image.c gl_light.c gl_mesh.c gl_model.c gl_bsp.c gl_bspx.c
	gl_rmain.c gl_rmisc.c gl_rsurf.c gl_warp.c
	${REF_GL_WINDOW_SOURCES}
	../game/q_shared.c
	${REF_GL_PLATFORM_SOURCES}
	gl_envmap.c gl_sprfx.c gl_part.c gl_mlight.c gl_refl.c gl_lpaint.c
	gl_prof.c gl_fx.c gl_glstate.c gl_matrix.c gl_matcore.c gl_fxtest.c gl_mdigest.c
	gl_imgenc.c gl_rmload.c gl_rmhd.c gl_rmgltf.c gl_rmgltfcheck.c gl_rmgltfmat.c gl_rmgltfmorph.c gl_rmgltfskin.c gl_rmmd3.c gl_rmskel.c gl_rmanim.c gl_rmprops.c
	gl_rlight.c gl_rlightfx.c gl_rlightcore.c gl_rpose.c gl_rposecore.c gl_rposejoin.c
	gl_target.c kppost.c
	gl_cgltf.c gl_rmdraw.c gl_rmgpu.c gl_rworld.c gl_rwround.c gl_rovl.c gl_rdrip.c
	gl_post.c gl_rmtest.c gl_caps.c gl_buffer.c gl_program.c gl_vstate.c gl_ublock.c gl_env.c gl_quad.c
	gl_selftest.c mikktspace.c gl_logstats.c gl_debug.c gl_clarity.c gl_crash.c gl_imgasync.c gl_module.c
	${REF_GL_RESOURCE}
	# the engine's SHA-256 (qcommon/sha256.c), for gl_rovl.c's check of the map the overlay was made for
	../qcommon/sha256.c
	# the image decoders the engine shares (qcommon/fmt_image.c, with stb_image.h)
	../qcommon/fmt_image.c
	# the header and lump facts of a map file (qcommon/bsplump.c), the same source the engine's collision loader reads
	../qcommon/bsplump.c
	# the X.frames parser (qcommon/kpframes.c), which the engine compiles too
	../qcommon/kpframes.c
	# the keys of the lines printed once (qcommon/kplogonce.c), which the engine compiles too; each keeps its own keys
	../qcommon/kplogonce.c
	)

add_library(ref_gl SHARED ${REF_GL_SOURCES})
add_dependencies(ref_gl ref_buildid ref_shaders)
# the test-only GL state checks (../CMakeLists.txt, KP_GL_CHECKS)
if(KP_GL_CHECKS)
	target_compile_definitions(ref_gl PRIVATE KP_GL_CHECKS)
endif()
# KP_GEN_DIR: kp_files.h, the Windows file names (../CMakeLists.txt), and kp_identity.h (cmake/downstream.cmake)
target_include_directories(ref_gl PRIVATE "$<$<COMPILE_LANGUAGE:RC>:${CMAKE_CURRENT_SOURCE_DIR}>" "${REF_GEN_DIR}"
	"${KP_GEN_DIR}")
# the downstream modules' renderer files, and the list of their calls (ref_modules.h, for gl_module.c)
kp_downstream_program(RENDERER "${REF_GEN_DIR}/ref_modules.h")
if(WIN32)
	target_link_libraries(ref_gl PRIVATE kernel32 user32 gdi32 winmm)
	# SDL3 is delay-loaded, under its new name (../win32/sys_sdldll.c): the renderer loads without it (the original
	# kingpin.exe has none), and glw_sdl.c calls it only after finding the host's copy in the process
	target_link_libraries(ref_gl PRIVATE SDL3::SDL3 delayimp)
	target_link_options(ref_gl PRIVATE "/DELAYLOAD:SDL3.dll")
else()
	# The library exports what ref_gl.ver lists and takes nothing from the executable: every symbol is resolved at link
	# time, except under the sanitizers, whose run time the executable carries. OpenGL is not linked: qgl_sdl.c has SDL3
	# load it. SDL3 is found beside the library first (the run path $ORIGIN): the library is beside the engine, where the
	# build copies libSDL3.so.0 for both, and the engine has already loaded it when it loads the renderer. The threads
	# library is for unix/q_shunix.c's lock.
	find_package(OpenGL)
	if(NOT OPENGL_INCLUDE_DIR)
		message(FATAL_ERROR "OpenGL headers (GL/gl.h) not found. Outside Windows the renderer needs the OpenGL development "
			"files. Debian and Ubuntu: apt install libgl-dev.")
	endif()
	target_include_directories(ref_gl PRIVATE "${OPENGL_INCLUDE_DIR}")
	find_package(Threads REQUIRED)
	target_link_libraries(ref_gl PRIVATE SDL3::SDL3 m Threads::Threads)
	target_link_options(ref_gl PRIVATE "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/ref_gl.ver")
	if(NOT KP_SANITIZE)
		target_link_options(ref_gl PRIVATE LINKER:--no-undefined)
	endif()
	set_target_properties(ref_gl PROPERTIES
		LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/ref_gl.ver"
		BUILD_RPATH "$ORIGIN"
		INSTALL_RPATH "$ORIGIN")
endif()
# no "lib" prefix, and no ref_gl_EXPORTS define: ref_gl.def or ref_gl.ver names the exports
set_target_properties(ref_gl PROPERTIES
	OUTPUT_NAME "${KP_REF_NAME}"
	PREFIX ""
	DEFINE_SYMBOL "")
if(NOT MSVC)
	# mikktspace.c is third-party code, kept as published (MSVC is silent at /W3): Clang flags two counters in it that are
	# set and never read
	set_source_files_properties(mikktspace.c PROPERTIES COMPILE_OPTIONS "-Wno-unused-but-set-variable")
endif()
