# The tests (KP_BUILD_TESTS), registered with CTest (tests/README.md says how to run them): on Windows the renderer
# tests (kpreplay, the replay host, and a test per replay scene), the null renderer for the real engine and the server
# scenarios in the headless test host; elsewhere the headless test host (host/) with all its tests and its server
# scenarios (server/).

find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)

set(KP_GAME_DIR "" CACHE PATH "A Kingpin 1.21 folder (with main/pak0.pak): the retail tests run on its data")
if(KP_GAME_DIR AND NOT EXISTS "${KP_GAME_DIR}/main")
	message(FATAL_ERROR "KP_GAME_DIR: no main folder in ${KP_GAME_DIR}")
endif()

# the loader tests read and write the file formats with Construct (tests/requirements.txt): found here, so that a missing
# package is named when configuring
execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import construct, construct_typed" RESULT_VARIABLE _construct
	OUTPUT_QUIET ERROR_QUIET)
if(_construct)
	message(FATAL_ERROR "The loader tests need the Python packages of tests/requirements.txt (Construct) in ${Python3_EXECUTABLE}: "
		"pip install --require-hashes -r ${CMAKE_CURRENT_SOURCE_DIR}/requirements.txt, in a virtual environment, then configure "
		"with -DPython3_EXECUTABLE=<its python>")
endif()

add_subdirectory(unit)
add_subdirectory(host)
add_subdirectory(loaders)
add_subdirectory(downstream)
# the server scenarios: on Windows with the x86 build only (tests/README.md, "On Windows x86")
if(NOT WIN32 OR CMAKE_SIZEOF_VOID_P EQUAL 4)
	add_subdirectory(server)
endif()
if(NOT WIN32)
	return()
endif()

set(KP_MESA_DIR "" CACHE PATH "Mesa 26.2.4 llvmpipe for this target (opengl32.dll, libgallium_wgl.dll): the picture scenes run on it")

add_executable(kpreplay
	replay/main.c replay/imports.c replay/readback.c replay/recording.c replay/refrec.c
	replay/replay.c ../qcommon/sha256.c replay/sys_win.c)
target_link_libraries(kpreplay PRIVATE kernel32 user32)
set_target_properties(kpreplay PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

set(_hashes "${CMAKE_CURRENT_SOURCE_DIR}/replay/hashes/windows")
set(_run "${CMAKE_CURRENT_SOURCE_DIR}/replay/run.py")
set(_work "${CMAKE_CURRENT_BINARY_DIR}/replay")
set(_gl)
if(KP_MESA_DIR)
	file(TO_CMAKE_PATH "${KP_MESA_DIR}/opengl32.dll" _mesa)
	if(NOT EXISTS "${_mesa}")
		message(FATAL_ERROR "KP_MESA_DIR: no opengl32.dll in ${KP_MESA_DIR}")
	endif()
	file(TO_NATIVE_PATH "${_mesa}" _mesa)
	set(_gl --gl-driver "${_mesa}")
endif()
set(_retail --retail-hashes "${CMAKE_CURRENT_SOURCE_DIR}/replay/hashes/windows-retail")
if(KP_GAME_DIR)
	list(APPEND _retail --retail-game "${KP_GAME_DIR}")
endif()

add_test(NAME replay.content COMMAND "${Python3_EXECUTABLE}" -B "${_run}" content "${_work}/game")
add_test(NAME replay.scenes COMMAND "${Python3_EXECUTABLE}" -B "${_run}" scenes "${_work}/scenes")
set_tests_properties(replay.content replay.scenes PROPERTIES FIXTURES_SETUP replay_data LABELS replay TIMEOUT 120)
add_test(NAME replay.bsp COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/replay/test_bsp.py")
set_tests_properties(replay.bsp PROPERTIES LABELS "replay;generated;selftest" TIMEOUT 60)
# the draw-path map against the renderer's sources (tests/README.md, "The draw-path map"), and its own tests
add_test(NAME replay.drawpaths COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/replay/drawpaths_check.py" check)
add_test(NAME replay.drawpaths_selftest COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/replay/test_drawpaths.py")
set_tests_properties(replay.drawpaths replay.drawpaths_selftest PROPERTIES LABELS "replay;generated;selftest" TIMEOUT 60
	SKIP_RETURN_CODE 77)

# one test per scene file; a scene file added or removed configures again
execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${_run}" list --names OUTPUT_VARIABLE _scenes COMMAND_ERROR_IS_FATAL ANY)
file(GLOB_RECURSE _scene_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/replay/scenes/*.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_run}" ${_scene_files})
string(REPLACE "\n" ";" _scenes "${_scenes}")
foreach(_line IN LISTS _scenes)
	if(NOT _line)
		continue()
	endif()
	string(REPLACE " " ";" _line "${_line}")
	list(GET _line 0 _name)
	list(GET _line 1 _kind)
	list(GET _line 2 _game)
	add_test(NAME replay.${_name}
		COMMAND "${Python3_EXECUTABLE}" -B "${_run}" play --kpreplay $<TARGET_FILE:kpreplay> --renderer $<TARGET_FILE:ref_gl>
			--game "${_work}/game" --scenes "${_work}/scenes" --hashes "${_hashes}" --out "${_work}/out" --only ${_name} ${_gl} ${_retail})
	set_tests_properties(replay.${_name} PROPERTIES FIXTURES_REQUIRED replay_data LABELS "replay;${_game}" TIMEOUT 120
		SKIP_RETURN_CODE 77)
	if(_kind STREQUAL "picture" AND NOT KP_MESA_DIR)
		set_tests_properties(replay.${_name} PROPERTIES DISABLED TRUE)
	endif()
endforeach()
