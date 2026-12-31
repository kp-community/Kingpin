# The loader tests: the Construct formats and the cases made from them (tests/README.md, "The loader tests").
#   loader.selftest      the formats against the generated maps
#   loader.cases         writes the cases (the files and the manifest) into the build folder
#   loader.ref.<group>   kploader (the renderer's loaders on an OpenGL that draws nothing) on a group, then the check
#   loader.engine.<group>  kphost --loader-cases (the engine's loaders; not on Windows) on a group, then the check
#   loader.cmodel.<group>  kpcmodel (the collision cases, on every platform) on a cm_* group, then the check
#   loader.coverage      every declared partition id has a case
#   loader.qbsp_twins    each map case up to 16 KiB and its QBSP twin give the same results in kploader and kpcmodel
#   loader.qbsp_twins_all  the same for the maps of any size (label prerelease)
#   loader.retail.ctrace the collision answers on the original game's maps (with KP_GAME_DIR)
# kploader and kpcmodel build on every platform.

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
file(GLOB _ref_headers CONFIGURE_DEPENDS "${_ref_dir}/*.h" "${_ref_dir}/gl_caps.c" "${_ref_dir}/gl_debug.c" "${_ref_dir}/gl_fx.c")
set(_glstubs "${CMAKE_CURRENT_BINARY_DIR}/gen/loader_glstubs.h")
add_custom_command(OUTPUT "${_glstubs}"
	COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/gen"
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/glstubs.py" "${_glstubs}" "${_ref_dir}"
	DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/glstubs.py" ${_ref_headers}
	VERBATIM)

# codec.c and the engine's sound file readers (client/snd_codec.c, with no engine dependencies) are the wav and ogg loaders
add_executable(kploader ref.c refgl.c codec.c sidecar.c gltf.c manifest.c "${CMAKE_CURRENT_SOURCE_DIR}/../../client/cl_casingcore.c" "${CMAKE_CURRENT_SOURCE_DIR}/../../client/snd_set.c" "${CMAKE_CURRENT_SOURCE_DIR}/../../client/snd_codec.c" ${_kploader_sources} "${_glstubs}")
add_dependencies(kploader ref_buildid ref_shaders)
# the downstream modules' renderer files, which the renderer's list of calls (gl_module.c) names
kp_downstream_test_host(kploader RENDERER)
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

# ---- kpcmodel: the collision cases (cm_* groups) on the engine's own cmodel.c, md4.c, sha256.c and q_shared.c, compiled as
# the engine's (kphost runs the same cases, on Linux only); cmfakes.c stands in for the files, variables and errors of the
# rest of the engine ----

add_executable(kpcmodel cmrun.c cmapcase.c cmfakes.c cmquery.c manifest.c "${PROJECT_SOURCE_DIR}/qcommon/bsplump.c" "${PROJECT_SOURCE_DIR}/qcommon/cmbsp.c" "${PROJECT_SOURCE_DIR}/qcommon/cmhull.c" "${PROJECT_SOURCE_DIR}/qcommon/cmobox.c" "${PROJECT_SOURCE_DIR}/qcommon/cmodel.c" "${PROJECT_SOURCE_DIR}/qcommon/cmsphere.c" "${PROJECT_SOURCE_DIR}/qcommon/md4.c"
	"${PROJECT_SOURCE_DIR}/qcommon/sha256.c" "${PROJECT_SOURCE_DIR}/game/q_shared.c")
target_compile_definitions(kpcmodel PRIVATE $<TARGET_PROPERTY:kingpin,COMPILE_DEFINITIONS>)
target_include_directories(kpcmodel PRIVATE $<TARGET_PROPERTY:kingpin,INCLUDE_DIRECTORIES>)
add_dependencies(kpcmodel kp_buildid)
if(NOT WIN32)
	target_link_libraries(kpcmodel PRIVATE m)
endif()
set_target_properties(kpcmodel PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# ---- kpbspfacts: the facts qcommon/bsplump.c reports for the map files of the cases, checked by run.py bspfacts ----

add_executable(kpbspfacts bspfacts.c "${PROJECT_SOURCE_DIR}/qcommon/bsplump.c")
target_compile_definitions(kpbspfacts PRIVATE $<TARGET_PROPERTY:kingpin,COMPILE_DEFINITIONS>)
target_include_directories(kpbspfacts PRIVATE $<TARGET_PROPERTY:kingpin,INCLUDE_DIRECTORIES>)
if(NOT WIN32)
	target_link_libraries(kpbspfacts PRIVATE m)
endif()
set_target_properties(kpbspfacts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# ---- the tests ----

# a loader program still running after this long is stopped by run.py, which then reports the cases it did not reach; the
# test's own timeout leaves room for the interpreter, making a worst-case file and the check. Generous: a group takes
# seconds alone, but tens of seconds on a loaded machine or under a sanitizer. A group or file with no case for the side is
# reported as skipped (run.py exits with its SKIPPED). The three tests below take the same timeout: loader.cases and
# loader.coverage take about a minute alone, and more than two beside the rest of the suite under ctest -j 8.
set(_loader_seconds 300)
math(EXPR _test_seconds "${_loader_seconds} + 60")
set(_skipped 77)
# COST: with no timings of its own (a new CI runner), ctest starts the costliest tests first; the slow tests below, and
# loader.cases, which most wait for, are given their seconds

add_test(NAME loader.selftest COMMAND "${Python3_EXECUTABLE}" -B "${_run}" selftest --cases "${_cases}")
add_test(NAME loader.cases COMMAND "${Python3_EXECUTABLE}" -B "${_run}" cases "${_cases}")
add_test(NAME loader.coverage COMMAND "${Python3_EXECUTABLE}" -B "${_run}" coverage --cases "${_cases}")
set_tests_properties(loader.selftest loader.cases loader.coverage PROPERTIES TIMEOUT ${_test_seconds})
set_tests_properties(loader.cases PROPERTIES LABELS "loader;generated" FIXTURES_SETUP loader_cases COST 60)
# the two that run no loader, only Python (tests/README.md, "CI"); they read the cases loader.cases wrote, and the
# self-test reads the map files, so it takes turns with the cache case of bsp_header (below)
set_tests_properties(loader.selftest loader.coverage PROPERTIES LABELS "loader;generated;selftest"
	FIXTURES_REQUIRED loader_cases)
set_tests_properties(loader.selftest PROPERTIES RESOURCE_LOCK loader_cmap_cache COST 30)
# a WorkerPool's worker (pool.py, the self-test's pool) stops when the program that started it is killed
add_test(NAME loader.pool COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_pool.py")
set_tests_properties(loader.pool PROPERTIES LABELS "loader;selftest" TIMEOUT 60)

# the header and lump facts of every map case, in both layouts, and of its QBSP twin (run.py bspfacts); the sanitizers stop on
# undefined behaviour here as in unit.bsplump
add_test(NAME loader.bspfacts COMMAND "${Python3_EXECUTABLE}" -B "${_run}" bspfacts --exe $<TARGET_FILE:kpbspfacts> --cases "${_cases}")
set_tests_properties(loader.bspfacts PROPERTIES FIXTURES_REQUIRED loader_cases LABELS "loader;unit;generated" TIMEOUT ${_test_seconds}
	ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1")
# the cache case of bsp_header moves its map file aside and puts it back (tests/loaders/cmapcase.c): the tests that read
# that file, this one and loader.selftest (every map of the cases) and each program's run of bsp_header, take turns
set_tests_properties(loader.bspfacts PROPERTIES RESOURCE_LOCK loader_cmap_cache COST 30)

# each map case and its QBSP twin, loaded by the renderer's loader (kploader) and the collision loader (kpcmodel), give the
# same results (run.py twins-compare): the maps up to 16 KiB, and in loader.qbsp_twins_all those of any size (the larger
# ones are the counts at their limits; label prerelease, tests/README.md, "CI"). Each makes the cases it loads in a folder
# of its own, so neither waits for loader.cases.
add_test(NAME loader.qbsp_twins
	COMMAND "${Python3_EXECUTABLE}" -B "${_run}" twins-compare --dir "${CMAKE_CURRENT_BINARY_DIR}/twins"
		--ref-exe $<TARGET_FILE:kploader> --cm-exe $<TARGET_FILE:kpcmodel> --timeout ${_loader_seconds})
add_test(NAME loader.qbsp_twins_all
	COMMAND "${Python3_EXECUTABLE}" -B "${_run}" twins-compare --all --dir "${CMAKE_CURRENT_BINARY_DIR}/twins-all"
		--ref-exe $<TARGET_FILE:kploader> --cm-exe $<TARGET_FILE:kpcmodel> --timeout ${_loader_seconds})
set_tests_properties(loader.qbsp_twins PROPERTIES LABELS "loader;unit;generated" COST 40)
set_tests_properties(loader.qbsp_twins_all PROPERTIES LABELS "loader;unit;generated;prerelease" COST 60)
set_tests_properties(loader.qbsp_twins loader.qbsp_twins_all PROPERTIES TIMEOUT ${_test_seconds} SKIP_RETURN_CODE ${_skipped})

# one test for each group (a cases/<group>.py file); a group added or removed configures again
execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${_run}" list --names OUTPUT_VARIABLE _groups COMMAND_ERROR_IS_FATAL ANY)
string(REPLACE "\n" ";" _groups "${_groups}")
foreach(_group IN LISTS _groups)
	if(NOT _group)
		continue()
	endif()
	add_test(NAME loader.ref.${_group}
		COMMAND "${Python3_EXECUTABLE}" -B "${_run}" check --side ref --exe $<TARGET_FILE:kploader> --cases "${_cases}" --group ${_group} --timeout ${_loader_seconds})
	set_tests_properties(loader.ref.${_group} PROPERTIES FIXTURES_REQUIRED loader_cases LABELS "loader;unit;generated" TIMEOUT ${_test_seconds}
		SKIP_RETURN_CODE ${_skipped})
	# the collision cases (cm_*) and the map loader cases of the collision map (bsp_header, bsp_collision, entities) run in
	# kpcmodel on every platform
	if(_group MATCHES "^cm_|^(bsp_header|bsp_collision|entities)$")
		add_test(NAME loader.cmodel.${_group}
			COMMAND "${Python3_EXECUTABLE}" -B "${_run}" check --side engine --exe $<TARGET_FILE:kpcmodel> --cases "${_cases}" --group ${_group} --timeout ${_loader_seconds})
		set_tests_properties(loader.cmodel.${_group} PROPERTIES FIXTURES_REQUIRED loader_cases LABELS "loader;unit;generated"
			TIMEOUT ${_test_seconds} SKIP_RETURN_CODE ${_skipped})
		if(_group STREQUAL "bsp_header")
			set_tests_properties(loader.cmodel.${_group} PROPERTIES RESOURCE_LOCK loader_cmap_cache)
		endif()
	endif()
	# the engine's loaders run in the headless test host, which builds outside Windows
	if(NOT WIN32)
		add_test(NAME loader.engine.${_group}
			COMMAND "${Python3_EXECUTABLE}" -B "${_run}" check --side engine --exe $<TARGET_FILE:kphost> --cases "${_cases}" --group ${_group} --timeout ${_loader_seconds})
		set_tests_properties(loader.engine.${_group} PROPERTIES FIXTURES_REQUIRED loader_cases LABELS "loader;unit;generated"
			TIMEOUT ${_test_seconds} SKIP_RETURN_CODE ${_skipped})
		if(_group STREQUAL "bsp_header")
			set_tests_properties(loader.engine.${_group} PROPERTIES RESOURCE_LOCK loader_cmap_cache)
		endif()
	endif()
endforeach()

# the files at the loaders' limits: each is made, loaded and checked by a test of its own (label worst)
execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${_run}" list --worst OUTPUT_VARIABLE _worst COMMAND_ERROR_IS_FATAL ANY)
string(REPLACE "\n" ";" _worst "${_worst}")
foreach(_name IN LISTS _worst)
	if(NOT _name)
		continue()
	endif()
	add_test(NAME loader.worst.${_name}
		COMMAND "${Python3_EXECUTABLE}" -B "${_run}" worst ${_name} --dir "${CMAKE_CURRENT_BINARY_DIR}/worst/${_name}" --side ref --exe $<TARGET_FILE:kploader> --timeout ${_loader_seconds})
	set_tests_properties(loader.worst.${_name} PROPERTIES LABELS "worst;generated" TIMEOUT ${_test_seconds} SKIP_RETURN_CODE ${_skipped})
	# the engine's loaders run in the headless test host, which builds outside Windows
	if(NOT WIN32)
		add_test(NAME loader.worst.${_name}.engine
			COMMAND "${Python3_EXECUTABLE}" -B "${_run}" worst ${_name} --dir "${CMAKE_CURRENT_BINARY_DIR}/worst/${_name}-engine" --side engine --exe $<TARGET_FILE:kphost> --timeout ${_loader_seconds})
		set_tests_properties(loader.worst.${_name}.engine PROPERTIES LABELS "worst;generated" TIMEOUT ${_test_seconds}
			SKIP_RETURN_CODE ${_skipped})
	endif()
endforeach()

# the collision answers on the original game's maps (retail.py, tests/README.md): kpcmodel on every platform and kphost
# where it builds; skipped without a game folder holding the retail pak
set(_retail "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/retail.py" check "--game=${KP_GAME_DIR}"
	--timeout ${_loader_seconds})
add_test(NAME loader.retail.ctrace COMMAND ${_retail} --exe $<TARGET_FILE:kpcmodel> --out "${CMAKE_CURRENT_BINARY_DIR}/retail")
set_tests_properties(loader.retail.ctrace PROPERTIES LABELS "loader;retail" TIMEOUT ${_test_seconds} SKIP_RETURN_CODE ${_skipped})
if(NOT WIN32)
	add_test(NAME loader.retail.ctrace.engine
		COMMAND ${_retail} --exe $<TARGET_FILE:kphost> --out "${CMAKE_CURRENT_BINARY_DIR}/retail-engine")
	set_tests_properties(loader.retail.ctrace.engine PROPERTIES LABELS "loader;retail" TIMEOUT ${_test_seconds}
		SKIP_RETURN_CODE ${_skipped})
endif()
