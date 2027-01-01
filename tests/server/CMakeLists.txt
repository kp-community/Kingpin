# The server scenarios (tests/README.md, "The server scenarios"): the scripted clients' library, which kphost links, the
# server diff's own tests and a test per scenario, on Linux and on Windows x86 (tests/README.md, "On Windows x86").

# a client's KPNP side (the option kpnp) with libkpnp, a stand-in without it
if(KP_KPNP_DIR)
	set(_svkpnp svkpnp.c)
else()
	set(_svkpnp svkpnp_null.c)
endif()
add_library(kpsvclient STATIC svclient.c svin.c ${_svkpnp})
# compiled as the engine is: its definitions and its generated headers
target_compile_definitions(kpsvclient PRIVATE $<TARGET_PROPERTY:kingpin,COMPILE_DEFINITIONS>)
target_include_directories(kpsvclient PRIVATE $<TARGET_PROPERTY:kingpin,INCLUDE_DIRECTORIES>)
add_dependencies(kpsvclient kp_buildid)
target_link_libraries(kpsvclient PRIVATE ${KP_KPNP_LIBRARIES})

set(_svplay "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/svplay.py")
set(_game "${CMAKE_CURRENT_BINARY_DIR}/../host/game")
# A 32-bit build checks the hash files, blessed on Linux x86-64, but for their trace line, which holds the sizes of the
# stub game's edicts and clients (gi TagMalloc), which follow the pointer size. On Windows the scenarios run before a
# release (label prerelease), as do the twin runs; server.game_library, the x86 game library, on every pull request.
set(_hash_check)
set(_scenario_labels "server;generated;scenarios")
set(_twin_labels twin)
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
	set(_hash_check --no-trace-hash)
endif()
if(WIN32)
	string(APPEND _scenario_labels ";prerelease")
	string(APPEND _twin_labels ";prerelease")
endif()

add_test(NAME server.diff COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_svdiff.py")
set_tests_properties(server.diff PROPERTIES LABELS "server;generated;selftest" TIMEOUT 60)
# one test per scenario (svscenes.py); a scenario added or removed configures again
execute_process(COMMAND ${_svplay} scenario --names OUTPUT_VARIABLE _scenarios COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/svscenes.py")
string(REPLACE "\n" ";" _scenarios "${_scenarios}")
# the name prefixes of the scenarios of KPNP, of wide movement and of wide tables, which set sv_kpnp themselves
set(_kpnp_prefixes "(kpnp|wide|tables)_")
# the scenarios that need a build with libkpnp (cmake/kpnp.cmake): those above, those of an entity's own shape that
# play a KPNP client (all but entity_shape_p32_off), and those of an entity's part layout and lights (KPNP clients'
# lines)
if(NOT KP_KPNP_DIR)
	list(FILTER _scenarios EXCLUDE REGEX "^(${_kpnp_prefixes}|part_layout|entity_light|entity_shape(_p32|_antilag.*|_capsule)?$)")
endif()
foreach(_scenario IN LISTS _scenarios)
	if(_scenario)
		add_test(NAME server.scenario.${_scenario}
			COMMAND ${_svplay} scenarios --kphost $<TARGET_FILE:kphost> --game "${_game}"
				--out "${CMAKE_CURRENT_BINARY_DIR}/out/scenarios" --hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes"
				--only ${_scenario} ${_hash_check})
		set_tests_properties(server.scenario.${_scenario} PROPERTIES FIXTURES_REQUIRED host_data
			LABELS "${_scenario_labels}" TIMEOUT 60)
	endif()
endforeach()
# a build with libkpnp plays every protocol 32 scenario a second time with sv_kpnp 1: the same hashes, but for the key
# kpnp a status reply then holds, which the play leaves out. Not the scenarios of a level that is not open: with sv_kpnp 1
# a refusal carries KPNP's ending and the console's line names KPNP clients, and those scenarios have KPNP twins of their
# own; nor those of wide movement, tables, an entity's own shape, its part layout or its lights, which set sv_kpnp
# themselves
set(_kpnp_differ closed_level_refusal closed_level_by_areas closed_level_by_lightmap closed_level_short_request
	closed_level_change closed_level_change_quiet)
if(KP_KPNP_DIR)
	foreach(_scenario IN LISTS _scenarios)
		if(_scenario AND NOT _scenario MATCHES "^(${_kpnp_prefixes}|entity_shape|part_layout|entity_light)"
			AND NOT _scenario IN_LIST _kpnp_differ)
			add_test(NAME server.scenario.${_scenario}.sv_kpnp
				COMMAND ${_svplay} scenarios --kphost $<TARGET_FILE:kphost> --game "${_game}"
					--out "${CMAKE_CURRENT_BINARY_DIR}/out/scenarios_sv_kpnp" --hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes"
					--only ${_scenario} --set sv_kpnp 1 --drop-kpnp ${_hash_check})
			set_tests_properties(server.scenario.${_scenario}.sv_kpnp PROPERTIES FIXTURES_REQUIRED host_data
				LABELS "${_scenario_labels}" TIMEOUT 60)
		endif()
	endforeach()
endif()
# the twin runs: the same scripted play over protocol 32 and over KPNP at several client counts, with the figures of
# each; only in the label twin, so that the server and scenes runs leave it out
if(KP_KPNP_DIR)
	add_test(NAME server.twin
		COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/svtwin.py" --kphost $<TARGET_FILE:kphost>
			--game "${_game}" --out "${CMAKE_CURRENT_BINARY_DIR}/out/twin")
	set_tests_properties(server.twin PROPERTIES FIXTURES_REQUIRED host_data LABELS "${_twin_labels}" TIMEOUT 3600)
	# the local twin: the same scripted KPNP play with its client once local and once remote, whose server logs must
	# agree but for the client's address (svlocaltwin.py, localtwin.rules); on every pull request
	add_test(NAME server.local_twin
		COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/svlocaltwin.py" --kphost $<TARGET_FILE:kphost>
			--game "${_game}" --out "${CMAKE_CURRENT_BINARY_DIR}/out/local_twin")
	set_tests_properties(server.local_twin PROPERTIES FIXTURES_REQUIRED host_data LABELS "server;generated" TIMEOUT 600
		SKIP_RETURN_CODE 77)
endif()
# join_leave against the stub game loaded as a game library: the same hashes as with the stub game linked in. The
# library is also the probe of the extension interface (KP-RFC 0002): kphost registers a test extension, the library's
# Init ends the scenario if a lookup gave a wrong answer, and SetGameExtensions changes nothing the scenario sees
add_test(NAME server.game_library
	COMMAND ${_svplay} scenarios --kphost $<TARGET_FILE:kphost> --game "${_game}"
		--out "${CMAKE_CURRENT_BINARY_DIR}/out/game_library" --hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes"
		--only join_leave --game-library $<TARGET_FILE:kpgame> ${_hash_check})
set_tests_properties(server.game_library PROPERTIES ENVIRONMENT_MODIFICATION "KP_EXTPROBE=unset:"
	FIXTURES_REQUIRED host_data LABELS "server;generated" TIMEOUT 60)
