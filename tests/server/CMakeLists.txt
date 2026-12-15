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
set_tests_properties(server.diff PROPERTIES LABELS "server;generated" TIMEOUT 60)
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
# join_leave against the stub game loaded as a game library: the same hashes as with the stub game linked in
add_test(NAME server.game_library
	COMMAND ${_svplay} scenarios --kphost $<TARGET_FILE:kphost> --game "${_game}"
		--out "${CMAKE_CURRENT_BINARY_DIR}/out/game_library" --hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes"
		--only join_leave --game-library $<TARGET_FILE:kpgame>)
set_tests_properties(server.game_library PROPERTIES FIXTURES_REQUIRED host_data LABELS "server;generated" TIMEOUT 60
	ENVIRONMENT_MODIFICATION "KP_EXTPROBE=unset:")
# the same game library is the probe of the extension interface (KP-RFC 0001): the exchange changes nothing the scenario
# sees, whether the module answers a larger table or declines; the module's Init ends the scenario if a check failed
foreach(_mode large decline)
	add_test(NAME server.extension_${_mode}
		COMMAND ${_svplay} scenarios --kphost $<TARGET_FILE:kphost> --game "${_game}"
			--out "${CMAKE_CURRENT_BINARY_DIR}/out/extension_${_mode}" --hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes"
			--only join_leave --game-library $<TARGET_FILE:kpgame>)
	set_tests_properties(server.extension_${_mode} PROPERTIES ENVIRONMENT KP_EXTPROBE=${_mode}
		FIXTURES_REQUIRED host_data LABELS "server;generated" TIMEOUT 60)
endforeach()
# the file service extension on a real search path: a game folder with a pak file and loose files, probed by the same library
add_test(NAME server.file_probe
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/fileprobe.py" --svplay "${CMAKE_CURRENT_SOURCE_DIR}/svplay.py"
		--kphost $<TARGET_FILE:kphost> --kpgame $<TARGET_FILE:kpgame> --game "${_game}"
		--out "${CMAKE_CURRENT_BINARY_DIR}/out/file_probe")
set_tests_properties(server.file_probe PROPERTIES FIXTURES_REQUIRED host_data LABELS "server;generated" TIMEOUT 120)
# the entity collision query extension on the generated map, probed by the same library in its first frame; the entities it
# adds are in the snapshots, so the scenario's hashes are not compared
add_test(NAME server.collision_probe
	COMMAND ${_svplay} scenarios --kphost $<TARGET_FILE:kphost> --game "${_game}"
		--out "${CMAKE_CURRENT_BINARY_DIR}/out/collision_probe"
		--only join_leave --game-library $<TARGET_FILE:kpgame>)
set_tests_properties(server.collision_probe PROPERTIES ENVIRONMENT KP_EXTPROBE=collision
	FIXTURES_REQUIRED host_data LABELS "server;generated" TIMEOUT 60)
# the server's side: the registry, the names, the exchange and what the server says about a table it rejects
add_executable(svext svext.c ../../server/sv_ext.c)
target_compile_definitions(svext PRIVATE $<TARGET_PROPERTY:kingpin,COMPILE_DEFINITIONS>)
target_include_directories(svext PRIVATE $<TARGET_PROPERTY:kingpin,INCLUDE_DIRECTORIES>)
add_dependencies(svext kp_buildid)
set_target_properties(svext PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME server.extensions COMMAND svext)
set_tests_properties(server.extensions PROPERTIES LABELS "server" TIMEOUT 60)
# the entity collision query extension: sv_collision.c over a world made up in the test
add_executable(svcollision svcollision.c ../../server/sv_collision.c ../../server/sv_ext.c)
target_compile_definitions(svcollision PRIVATE $<TARGET_PROPERTY:kingpin,COMPILE_DEFINITIONS>)
target_include_directories(svcollision PRIVATE $<TARGET_PROPERTY:kingpin,INCLUDE_DIRECTORIES>)
add_dependencies(svcollision kp_buildid)
set_target_properties(svcollision PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME server.entity_collision COMMAND svcollision)
set_tests_properties(server.entity_collision PROPERTIES LABELS "server" TIMEOUT 60)
# the file service extension: sv_file.c over a search path made up in the test
add_executable(svfile svfile.c ../../server/sv_file.c ../../server/sv_ext.c)
target_compile_definitions(svfile PRIVATE $<TARGET_PROPERTY:kingpin,COMPILE_DEFINITIONS>)
target_include_directories(svfile PRIVATE $<TARGET_PROPERTY:kingpin,INCLUDE_DIRECTORIES>)
add_dependencies(svfile kp_buildid)
set_target_properties(svfile PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME server.file_service COMMAND svfile)
set_tests_properties(server.file_service PROPERTIES LABELS "server" TIMEOUT 120)
