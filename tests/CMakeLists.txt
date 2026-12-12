# The renderer tests (KP_BUILD_TESTS): kpreplay, the replay host, plays generated recordings (tests/replay) into the
# ref_gl of this build tree; CTest generates the content and the scenes, then checks each scene's expectation:
#   cmake --preset win32-release -DKP_BUILD_TESTS=ON -DKP_MESA_DIR=<Mesa 26.2.4 folder for x86>
#   cmake --build --preset win32-release
#   ctest --test-dir build/win32-release
# Picture scenes are checked against the hash files in tests/replay/hashes/windows (the same for x86 and x64), which were
# made on Mesa 26.2.4 llvmpipe (LLVM 23.1.2): KP_MESA_DIR is the folder with its opengl32.dll and libgallium_wgl.dll for
# this target. Without it they show as disabled, and the other scenes run on the system's OpenGL.
# The retail scenes draw the Kingpin 1.21 data of KP_GAME_DIR (the game's folder) and are checked against
# tests/replay/hashes/windows-retail. Without KP_GAME_DIR they show as skipped.

if(NOT WIN32)
	message(STATUS "KP_BUILD_TESTS: the replay host has no platform layer outside Windows yet, so no tests are built")
	return()
endif()

find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)

set(KP_MESA_DIR "" CACHE PATH "Mesa 26.2.4 llvmpipe for this target (opengl32.dll, libgallium_wgl.dll): the picture scenes run on it")
set(KP_GAME_DIR "" CACHE PATH "A Kingpin 1.21 folder (with main/pak0.pak): the retail scenes run on its data")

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
	if(NOT EXISTS "${KP_GAME_DIR}/main")
		message(FATAL_ERROR "KP_GAME_DIR: no main folder in ${KP_GAME_DIR}")
	endif()
	list(APPEND _retail --retail-game "${KP_GAME_DIR}")
endif()

add_test(NAME replay.content COMMAND "${Python3_EXECUTABLE}" -B "${_run}" content "${_work}/game")
add_test(NAME replay.scenes COMMAND "${Python3_EXECUTABLE}" -B "${_run}" scenes "${_work}/scenes")
set_tests_properties(replay.content replay.scenes PROPERTIES FIXTURES_SETUP replay_data LABELS replay TIMEOUT 120)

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
