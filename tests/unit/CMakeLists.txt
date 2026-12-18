# The unit tests (tests/README.md, "Unit tests"): one program per unit, each built from the unit's own source file or files
# and the fakes of the engine services it calls (fakes.c), written with Acutest (acutest.h). They run on every platform and
# every compiler and carry the label "unit".

# a unit test program: kp_unit_program(NAME TEST_FILE COPY UNIT_SOURCES...) builds test_<NAME> from the test file, fakes.c,
# COPY/q_shared.c (COPY is game, the engine's copy, or ref_gl, the renderer's) and the unit's sources; the CTest name is
# unit.<NAME>
function(kp_unit_program name test_file copy)
	add_executable(test_${name} ${test_file} fakes.c ../../${copy}/q_shared.c ${ARGN})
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

# a unit test of the engine: kp_unit_test(NAME UNIT_SOURCES...); the test file is test_<NAME>.c
function(kp_unit_test name)
	kp_unit_program(${name} test_${name}.c game ${ARGN})
endfunction()

# the shared maths (test_qmath.c) against each copy of q_shared.c, with that copy's q_shared.h, which holds the macro and
# the dot product: qmath_game and qmath_ref_gl
foreach(copy game ref_gl)
	kp_unit_program(qmath_${copy} test_qmath.c ${copy})
	target_include_directories(test_qmath_${copy} PRIVATE ../../${copy})
endforeach()

# the rest of the shared base (the vector, text, info string and random functions) against each copy of q_shared.c the same
# way: each case where the copies differ is left out of the renderer's (#ifndef KP_UNIT_REF_COPY) until the function converges
foreach(_t qvec qtext qinfo qrand)
	foreach(copy game ref_gl)
		kp_unit_program(${_t}_${copy} test_${_t}.c ${copy})
		target_include_directories(test_${_t}_${copy} PRIVATE ../../${copy})
	endforeach()
	target_compile_definitions(test_${_t}_ref_gl PRIVATE KP_UNIT_REF_COPY)
endforeach()
kp_unit_test(qbytes)

kp_unit_test(netchan ../../qcommon/net_chan.c ../../qcommon/msg.c)
kp_unit_test(master ../../client/cl_master.c ../../client/cl_srvlist.c fake_tcp.c)
kp_unit_test(srvlist ../../client/cl_srvlist.c)
kp_unit_test(msg_tent ../../qcommon/msg_tent.c ../../qcommon/msg.c)
kp_unit_test(world ../../client/cl_world.c fakes_cm.c)
kp_unit_test(predcore ../../client/cl_predcore.c ../../qcommon/pmove.c)
