# The renderer tests (KP_BUILD_TESTS): kpreplay, the replay host, plays renderer call recordings (tests/replay) into a
# ref_gl library:
#   cmake --preset win32-release -DKP_BUILD_TESTS=ON
#   cmake --build --preset win32-release

if(NOT WIN32)
	message(STATUS "KP_BUILD_TESTS: the replay host has no platform layer outside Windows yet, so no tests are built")
	return()
endif()

add_executable(kpreplay
	replay/main.c replay/imports.c replay/readback.c replay/recording.c replay/refrec.c
	replay/replay.c replay/sha256.c replay/sys_win.c)
target_link_libraries(kpreplay PRIVATE kernel32 user32)
set_target_properties(kpreplay PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
