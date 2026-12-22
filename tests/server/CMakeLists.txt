# The server scenarios (tests/README.md, "The server scenarios"): the scripted clients' library, which kphost links, the
# server diff's own tests and a test per scenario.

add_library(kpsvclient STATIC svclient.c svin.c)
# compiled as the engine is: its definitions and its generated headers
target_compile_definitions(kpsvclient PRIVATE $<TARGET_PROPERTY:kingpin,COMPILE_DEFINITIONS>)
target_include_directories(kpsvclient PRIVATE $<TARGET_PROPERTY:kingpin,INCLUDE_DIRECTORIES>)
add_dependencies(kpsvclient kp_buildid)

set(_svplay "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/svplay.py")
set(_game "${CMAKE_CURRENT_BINARY_DIR}/../host/game")

add_test(NAME server.diff COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_svdiff.py")
set_tests_properties(server.diff PROPERTIES LABELS "server;generated;selftest" TIMEOUT 60)
# one test per scenario (svscenes.py); a scenario added or removed configures again
execute_process(COMMAND ${_svplay} scenario --names OUTPUT_VARIABLE _scenarios COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/svscenes.py")
string(REPLACE "\n" ";" _scenarios "${_scenarios}")
foreach(_scenario IN LISTS _scenarios)
	if(_scenario)
		add_test(NAME server.scenario.${_scenario}
			COMMAND ${_svplay} scenarios --kphost $<TARGET_FILE:kphost> --game "${_game}"
				--out "${CMAKE_CURRENT_BINARY_DIR}/out/scenarios" --hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes"
				--only ${_scenario})
		set_tests_properties(server.scenario.${_scenario} PROPERTIES FIXTURES_REQUIRED host_data
			LABELS "server;generated;scenarios" TIMEOUT 60)
	endif()
endforeach()
# join_leave against the stub game loaded as a game library: the same hashes as with the stub game linked in. The
# library is also the probe of the extension interface (KP-RFC 0002): kphost registers a test extension, the library's
# Init ends the scenario if a lookup gave a wrong answer, and the exchange changes nothing the scenario sees, whether
# the library answers a valid base table, a larger one (KP_EXTPROBE=large) or declines (KP_EXTPROBE=decline)
set(_extprobe_game_library "KP_EXTPROBE=unset:")
set(_extprobe_extension_large "KP_EXTPROBE=set:large")
set(_extprobe_extension_decline "KP_EXTPROBE=set:decline")
foreach(_test game_library extension_large extension_decline)
	add_test(NAME server.${_test}
		COMMAND ${_svplay} scenarios --kphost $<TARGET_FILE:kphost> --game "${_game}"
			--out "${CMAKE_CURRENT_BINARY_DIR}/out/${_test}" --hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes"
			--only join_leave --game-library $<TARGET_FILE:kpgame>)
	set_tests_properties(server.${_test} PROPERTIES ENVIRONMENT_MODIFICATION "${_extprobe_${_test}}"
		FIXTURES_REQUIRED host_data LABELS "server;generated" TIMEOUT 60)
endforeach()
