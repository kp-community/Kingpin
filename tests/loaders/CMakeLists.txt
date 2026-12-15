# The loader tests: the Construct formats and the cases made from them (tests/README.md, "The loader tests").
#   loader.selftest      the formats against the generated maps
#   loader.cases         writes the cases (the files and the manifest) into the build folder
#   loader.ref.<group>   kploader (the renderer's loaders on an OpenGL that draws nothing) on a group, then the check
#   loader.engine.<group>  kphost --loader-cases (the engine's loaders; not on Windows) on a group, then the check
#   loader.coverage      every partition id of the tables this stage declares has a case
# kploader builds on every platform.

set(_run "${CMAKE_CURRENT_SOURCE_DIR}/run.py")
set(_cases "${CMAKE_CURRENT_BINARY_DIR}/cases")
file(GLOB_RECURSE _loader_py CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_loader_py})

# ---- kploader: the renderer's own sources (all of ref_gl's but its window and GL binding) on refgl.c's OpenGL ----

get_target_property(_ref_sources ref_gl SOURCES)
get_target_property(_ref_dir ref_gl SOURCE_DIR)
set(_kploader_sources)
foreach(_s IN LISTS _ref_sources)
	if(NOT _s MATCHES "(^|/)(glw_imp|glw_sdl|qgl_win|qgl_sdl)\\.c$" AND NOT _s MATCHES "\\.(rc|def)$")
		list(APPEND _kploader_sources "${_ref_dir}/${_s}")
	endif()
endforeach()

# the entry points beyond OpenGL 1.1 the renderer declares, as stubs
file(GLOB _ref_headers CONFIGURE_DEPENDS "${_ref_dir}/*.h" "${_ref_dir}/gl_caps.c" "${_ref_dir}/gl_fx.c")
set(_glstubs "${CMAKE_CURRENT_BINARY_DIR}/gen/loader_glstubs.h")
add_custom_command(OUTPUT "${_glstubs}"
	COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/gen"
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/glstubs.py" "${_glstubs}" "${_ref_dir}"
	DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/glstubs.py" ${_ref_headers}
	VERBATIM)

# codec.c and the engine's sound file readers (client/snd_codec.c, with no engine dependencies) are the wav and ogg loaders
add_executable(kploader ref.c refgl.c codec.c sidecar.c gltf.c "${CMAKE_CURRENT_SOURCE_DIR}/../../client/cl_casingcore.c" "${CMAKE_CURRENT_SOURCE_DIR}/../../client/snd_set.c" "${CMAKE_CURRENT_SOURCE_DIR}/../../client/snd_codec.c" ${_kploader_sources} "${_glstubs}")
add_dependencies(kploader ref_buildid)
target_include_directories(kploader PRIVATE "${_ref_dir}" "${CMAKE_CURRENT_BINARY_DIR}/gen"
	$<TARGET_PROPERTY:ref_gl,INCLUDE_DIRECTORIES>)
target_compile_definitions(kploader PRIVATE $<TARGET_PROPERTY:ref_gl,COMPILE_DEFINITIONS>)
if(WIN32)
	target_link_libraries(kploader PRIVATE kernel32 user32 gdi32 winmm)
else()
	find_package(Threads REQUIRED)
	target_link_libraries(kploader PRIVATE m Threads::Threads)
endif()
if(NOT MSVC)
	set_source_files_properties("${_ref_dir}/mikktspace.c" PROPERTIES COMPILE_OPTIONS "-Wno-unused-but-set-variable")
endif()
set_target_properties(kploader PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# ---- the tests ----

add_test(NAME loader.selftest COMMAND "${Python3_EXECUTABLE}" -B "${_run}" selftest)
add_test(NAME loader.cases COMMAND "${Python3_EXECUTABLE}" -B "${_run}" cases "${_cases}")
add_test(NAME loader.coverage COMMAND "${Python3_EXECUTABLE}" -B "${_run}" coverage)
set_tests_properties(loader.selftest loader.cases loader.coverage PROPERTIES LABELS "loader;generated" TIMEOUT 120)
set_tests_properties(loader.cases PROPERTIES FIXTURES_SETUP loader_cases)

# one test for each group (a cases/<group>.py file); a group added or removed configures again
execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${_run}" list --names OUTPUT_VARIABLE _groups COMMAND_ERROR_IS_FATAL ANY)
string(REPLACE "\n" ";" _groups "${_groups}")
foreach(_group IN LISTS _groups)
	if(NOT _group)
		continue()
	endif()
	add_test(NAME loader.ref.${_group}
		COMMAND "${Python3_EXECUTABLE}" -B "${_run}" check --side ref --exe $<TARGET_FILE:kploader> --cases "${_cases}" --group ${_group})
	set_tests_properties(loader.ref.${_group} PROPERTIES FIXTURES_REQUIRED loader_cases LABELS "loader;unit;generated" TIMEOUT 120)
	# the engine's loaders run in the headless test host, which builds outside Windows
	if(NOT WIN32)
		add_test(NAME loader.engine.${_group}
			COMMAND "${Python3_EXECUTABLE}" -B "${_run}" check --side engine --exe $<TARGET_FILE:kphost> --cases "${_cases}" --group ${_group})
		set_tests_properties(loader.engine.${_group} PROPERTIES FIXTURES_REQUIRED loader_cases LABELS "loader;unit;generated" TIMEOUT 300)
	endif()
endforeach()

# the files at the loaders' limits: each is made, loaded and checked by a test of its own (label worst); the timeout is
# three times the longest run on any preset (at least 10 seconds: most of a short run is the interpreter starting)
execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${_run}" list --worst OUTPUT_VARIABLE _worst COMMAND_ERROR_IS_FATAL ANY)
string(REPLACE "\n" ";" _worst "${_worst}")
set(_worst_seconds_tga_rle 10)
set(_worst_seconds_mdx_frames 10)
set(_worst_seconds_mdx_verts 10)
set(_worst_seconds_wav_long 10)
set(_worst_seconds_map_collision 20)
set(_worst_seconds_map_render 30)
set(_worst_seconds_pak_4096 20)
foreach(_name IN LISTS _worst)
	if(NOT _name)
		continue()
	endif()
	add_test(NAME loader.worst.${_name}
		COMMAND "${Python3_EXECUTABLE}" -B "${_run}" worst ${_name} --dir "${CMAKE_CURRENT_BINARY_DIR}/worst/${_name}" --side ref --exe $<TARGET_FILE:kploader>)
	set_tests_properties(loader.worst.${_name} PROPERTIES LABELS "worst;generated" TIMEOUT ${_worst_seconds_${_name}})
	# the engine's loaders run in the headless test host, which builds outside Windows
	if(NOT WIN32)
		add_test(NAME loader.worst.${_name}.engine
			COMMAND "${Python3_EXECUTABLE}" -B "${_run}" worst ${_name} --dir "${CMAKE_CURRENT_BINARY_DIR}/worst/${_name}-engine" --side engine --exe $<TARGET_FILE:kphost>)
		set_tests_properties(loader.worst.${_name}.engine PROPERTIES LABELS "worst;generated" TIMEOUT ${_worst_seconds_${_name}})
	endif()
endforeach()
