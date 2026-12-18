# The unit tests (tests/README.md, "Unit tests"): one program per unit, each built from the unit's own source file or files
# and the fakes of the engine services it calls (fakes.c), written with Acutest (acutest.h). They run on every platform and
# every compiler and carry the label "unit".

# a unit test program: kp_unit_test(NAME UNIT_SOURCES...); the test file is test_<NAME>.c, the CTest name unit.<NAME>
function(kp_unit_test name)
	add_executable(test_${name} test_${name}.c fakes.c ../../game/q_shared.c ${ARGN})
	# compiled as the engine is: its definitions and its include folders
	target_compile_definitions(test_${name} PRIVATE $<TARGET_PROPERTY:kingpin,COMPILE_DEFINITIONS>)
	target_include_directories(test_${name} PRIVATE $<TARGET_PROPERTY:kingpin,INCLUDE_DIRECTORIES>)
	if(NOT WIN32)
		target_link_libraries(test_${name} PRIVATE m)
	endif()
	set_target_properties(test_${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
	add_test(NAME unit.${name} COMMAND test_${name})
	set_tests_properties(unit.${name} PROPERTIES LABELS unit TIMEOUT 60)
endfunction()

kp_unit_test(netchan ../../qcommon/net_chan.c ../../qcommon/msg.c)
kp_unit_test(master ../../client/cl_master.c ../../client/cl_srvlist.c fake_tcp.c)
kp_unit_test(srvlist ../../client/cl_srvlist.c)
kp_unit_test(msg_tent ../../qcommon/msg_tent.c ../../qcommon/msg.c)
kp_unit_test(world ../../client/cl_world.c fakes_cm.c)
kp_unit_test(predcore ../../client/cl_predcore.c ../../qcommon/pmove.c)
kp_unit_test(kpframes ../../qcommon/kpframes.c)
