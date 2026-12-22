# The unit tests (tests/README.md, "Unit tests"): one program per unit, each built from the unit's own source file or files
# and the fakes of the engine services it calls (fakes.c), written with Acutest (acutest.h). They run on every platform and
# every compiler and carry the label "unit".

# a unit test program: kp_unit_test(NAME [NOFAKES] UNIT_SOURCES...); the test file is test_<NAME>.c and the CTest name
# unit.<NAME>. NOFAKES: fakes.c is not linked (the unit defines what fakes.c would, the clock for one); the test supplies the
# engine services the unit calls.
function(kp_unit_test name)
	cmake_parse_arguments(PARSE_ARGV 1 KU "NOFAKES" "" "")
	set(_fakes fakes.c)
	if(KU_NOFAKES)
		set(_fakes "")
	endif()
	add_executable(test_${name} test_${name}.c ${_fakes} ../../game/q_shared.c ${KU_UNPARSED_ARGUMENTS})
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

kp_unit_test(qmath)
kp_unit_test(qvec)
kp_unit_test(qtext)
kp_unit_test(qinfo)
kp_unit_test(qrand)
kp_unit_test(qbytes)
kp_unit_test(skins ../../client/cl_skins.c)
kp_unit_test(bsplump ../../qcommon/bsplump.c)
kp_unit_test(cmbsp ../../qcommon/cmbsp.c ../../qcommon/bsplump.c)
# the sanitizers print an undefined-behaviour report and go on unless told to stop: this test must not pass with one
set_tests_properties(unit.bsplump unit.cmbsp PROPERTIES ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1")
if(WIN32)
	kp_unit_test(qshwin NOFAKES ../../win32/q_shwin.c ../../ref_gl/q_shwin.c)
	target_link_libraries(test_qshwin PRIVATE winmm)
else()
	kp_unit_test(qshunix NOFAKES ../../unix/q_shunix.c ../../ref_gl/q_shunix.c)
	target_link_libraries(test_qshunix PRIVATE Threads::Threads)
endif()
kp_unit_test(netchan ../../qcommon/net_chan.c ../../qcommon/msg.c)
kp_unit_test(master ../../client/cl_master.c ../../client/cl_srvlist.c fake_tcp.c)
kp_unit_test(srvlist ../../client/cl_srvlist.c)
kp_unit_test(msg_tent ../../qcommon/msg_tent.c ../../qcommon/msg.c)
kp_unit_test(world ../../client/cl_world.c fakes_cm.c)
kp_unit_test(predcore ../../client/cl_predcore.c ../../qcommon/pmove.c)
kp_unit_test(kpframe ../../client/kpframe.c)
kp_unit_test(kpscreen ../../client/kpscreen.c)
kp_unit_test(kpassets ../../qcommon/kpassets.c)
kp_unit_test(svext ../../server/sv_ext.c)
kp_unit_test(lagcore ../../server/sv_lagcore.c)
kp_unit_test(kppose ../../client/kppose.c)

# the entity pose data's pure renderer files, each with the renderer's copy of q_shared.c (rposecore: the checks and the
# posing; rposejoin: where the pieces join)
kp_unit_program(rposecore test_rposecore.c ref_gl ../../ref_gl/gl_rposecore.c)
target_include_directories(test_rposecore PRIVATE ../../ref_gl)
kp_unit_program(rposejoin test_rposejoin.c ref_gl ../../ref_gl/gl_rposejoin.c)
target_include_directories(test_rposejoin PRIVATE ../../ref_gl)
