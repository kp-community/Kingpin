# kp-refgl: the renderer (ref_gl.dll) for Kingpin: Life of Crime. A target of the repository's top-level
# CMakeLists.txt (add_subdirectory(ref_gl)); the DLL goes to the build tree's ref_gl folder.

set(REF_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/gen")

# the commit the build comes from and whether tracked files differ from it, for gl_crash.c and the version resource
kp_buildid_target(ref_buildid ref "${REF_GEN_DIR}/ref_build.h")

# the window and OpenGL binding, the platform layer and the version resource
if(WIN32)
	set(REF_GL_WINDOW_SOURCES glw_imp.c)
	set(REF_GL_PLATFORM_SOURCES q_shwin.c qgl_win.c)
	set(REF_GL_RESOURCE ref_gl.rc)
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

add_library(ref_gl SHARED ${REF_GL_SOURCES})
add_dependencies(ref_gl ref_buildid)
kp_target_flags(ref_gl)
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
# ref_gl.dll on every platform (no "lib" prefix), and no ref_gl_EXPORTS define: ref_gl.def names the exports
set_target_properties(ref_gl PROPERTIES
	PREFIX ""
	DEFINE_SYMBOL "")
