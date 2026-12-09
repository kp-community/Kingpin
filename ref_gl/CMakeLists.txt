# kp-refgl: the renderer (ref_gl.dll) for Kingpin: Life of Crime.
#
# Built two ways:
# - with the engine, from the repository's top-level CMakeLists.txt (add_subdirectory(ref_gl)); the DLL goes to the
#   build tree's ref_gl folder;
# - on its own, from an environment where the x86 compiler is found (tools/vc14env.cmd):
#     cmake -G Ninja -S ref_gl -B ref_gl/build/cmake-win32 -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl
#     cmake --build ref_gl/build/cmake-win32
#   On Windows the DLL, its PDB, map file, import library and export file then go to ref_gl/build/ref_gl, where
#   the renderer's own build puts them. On its own, the build reads only this folder, ../cmake and ../qcommon/*.h.
# Options: -DKP_BUILDID_OVERRIDE=<text> writes <text> as the build's commit (to compare two builds file for file);
# -DREF_GL_OUTPUT_DIR=<folder> puts the DLL and its companions elsewhere.

cmake_minimum_required(VERSION 3.28)
project(ref_gl LANGUAGES C)
if(WIN32)
	enable_language(RC)
endif()

if(PROJECT_IS_TOP_LEVEL)
	list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../cmake")
	if(WIN32)
		set(_ref_out "${CMAKE_CURRENT_SOURCE_DIR}/build/ref_gl")
	else()
		set(_ref_out "${CMAKE_CURRENT_BINARY_DIR}")
	endif()
else()
	set(_ref_out "${CMAKE_CURRENT_BINARY_DIR}")
endif()
set(REF_GL_OUTPUT_DIR "${_ref_out}" CACHE PATH "Folder for ref_gl.dll, its PDB, map file and import library")

include(compiler)
include(warnings)
include(buildid)

set(REF_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/gen")

# the commit the build comes from and whether tracked files differ from it, for gl_crash.c and the version resource
kp_buildid_target(ref_buildid ref "${REF_GEN_DIR}/ref_build.h")

# In link order.
set(REF_GL_SOURCES
	gl_draw.c gl_image.c gl_light.c gl_mesh.c gl_model.c
	gl_rmain.c gl_rmisc.c gl_rsurf.c gl_warp.c
	)
if(WIN32)
	list(APPEND REF_GL_SOURCES glw_imp.c)
endif()
list(APPEND REF_GL_SOURCES
	q_shared.c)
if(WIN32)
	list(APPEND REF_GL_SOURCES q_shwin.c qgl_win.c)
endif()
list(APPEND REF_GL_SOURCES
	gl_envmap.c gl_sprfx.c gl_part.c gl_mlight.c gl_refl.c gl_lpaint.c
	gl_prof.c gl_fx.c gl_glstate.c gl_fxtest.c gl_mdigest.c gl_imgdec.c
	gl_imgenc.c gl_rmload.c gl_rmhd.c gl_rmgltf.c gl_rmmd3.c gl_rmskel.c gl_rmanim.c gl_rmprops.c
	gl_cgltf.c gl_rmdraw.c gl_rmgpu.c gl_rworld.c gl_rovl.c gl_rdrip.c
	gl_post.c gl_rmtest.c gl_caps.c gl_buffer.c gl_program.c gl_vstate.c
	gl_selftest.c mikktspace.c gl_logstats.c gl_clarity.c gl_crash.c)
if(WIN32)
	list(APPEND REF_GL_SOURCES ref_gl.rc)
endif()

add_library(ref_gl SHARED ${REF_GL_SOURCES})
add_dependencies(ref_gl ref_buildid)
kp_target_flags(ref_gl ref_gl)
kp_warnings(ref_gl)
target_include_directories(ref_gl PRIVATE "$<$<COMPILE_LANGUAGE:RC>:${CMAKE_CURRENT_SOURCE_DIR}>" "${REF_GEN_DIR}")
if(WIN32)
	target_link_libraries(ref_gl PRIVATE kernel32 user32 gdi32 winmm advapi32)
	set_source_files_properties(ref_gl.rc PROPERTIES OBJECT_DEPENDS "${REF_GEN_DIR}/ref_build.h")
endif()
if(MSVC)
	# the exports: GetRefAPI, GetRefAPIEx, GetRefVersion
	target_link_options(ref_gl PRIVATE "/def:${CMAKE_CURRENT_SOURCE_DIR}/ref_gl.def")
	set_property(TARGET ref_gl APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/ref_gl.def")
endif()
set_target_properties(ref_gl PROPERTIES
	PREFIX ""
	DEFINE_SYMBOL ""
	RUNTIME_OUTPUT_DIRECTORY "${REF_GL_OUTPUT_DIR}"
	LIBRARY_OUTPUT_DIRECTORY "${REF_GL_OUTPUT_DIR}"
	ARCHIVE_OUTPUT_DIRECTORY "${REF_GL_OUTPUT_DIR}"
	PDB_OUTPUT_DIRECTORY "${REF_GL_OUTPUT_DIR}")
