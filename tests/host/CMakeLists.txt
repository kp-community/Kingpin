# kphost, the headless test host: the engine's own sources (KP_ENGINE_SOURCES) with the host's system layer, and its
# tests (tests/README.md, "The headless test host").

# sys_unix.c and net_unix.c include these two with their clock and their packet functions replaced
set(_engine ${KP_ENGINE_SOURCES})
list(REMOVE_ITEM _engine unix/q_shunix.c unix/net_udp.c)
list(TRANSFORM _engine PREPEND "${PROJECT_SOURCE_DIR}/")

add_executable(kphost
	main.c client.c clrec.c net_unix.c ref_null.c snd_null.c sys_unix.c ../game/game.c ../replay/refrec.c ${_engine})
# compiled as the engine is: its definitions and its generated headers
target_compile_definitions(kphost PRIVATE $<TARGET_PROPERTY:kp_obj_client,COMPILE_DEFINITIONS>)
target_include_directories(kphost PRIVATE $<TARGET_PROPERTY:kp_obj_client,INCLUDE_DIRECTORIES>)
add_dependencies(kphost kp_buildid)
target_link_libraries(kphost PRIVATE m)
set_target_properties(kphost PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

set(KP_DEMO_DIR "" CACHE PATH "Demos recorded on the Kingpin 1.21 data (kp-bench's): host.retail_demos plays them")

set(_play "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/play.py")
set(_work "${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME host.content
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/../replay/run.py" content "${_work}/game")
set_tests_properties(host.content PROPERTIES FIXTURES_SETUP host_data LABELS host)
add_test(NAME host.generated_demo
	COMMAND ${_play} generated --kphost $<TARGET_FILE:kphost> --game "${_work}/game" --out "${_work}/out/generated"
		--hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes")
set_tests_properties(host.generated_demo PROPERTIES FIXTURES_REQUIRED host_data LABELS "host;generated" TIMEOUT 120)
add_test(NAME host.cldiff COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_cldiff.py")
set_tests_properties(host.cldiff PROPERTIES LABELS "host;generated" TIMEOUT 60)
add_test(NAME host.retail_demos
	COMMAND ${_play} demos --kphost $<TARGET_FILE:kphost> --game "${KP_GAME_DIR}" --demos "${KP_DEMO_DIR}"
		--out "${_work}/out/retail" --hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes/retail")
set_tests_properties(host.retail_demos PROPERTIES LABELS "host;retail" TIMEOUT 1800 SKIP_RETURN_CODE 77)
