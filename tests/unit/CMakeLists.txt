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
	add_executable(test_${name} test_${name}.c ${_fakes} ../../game/q_shared.c ../../qcommon/kplogonce.c ${KU_UNPARSED_ARGUMENTS})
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
kp_unit_test(cmobox ../../qcommon/cmobox.c ../../qcommon/cmhull.c)
kp_unit_test(cmsphere ../../qcommon/cmsphere.c ../../qcommon/cmhull.c)
# an entity's own shape in collision: its sweep, bounds and frame (cmodel.c, with the map's loader and checksum, and
# fakes_fs.c's files for a map) and the ball (cmsphere.c)
kp_unit_test(cmentshape ../../qcommon/cmbsp.c ../../qcommon/bsplump.c ../../qcommon/cmhull.c
	../../qcommon/cmobox.c ../../qcommon/cmsphere.c ../../qcommon/md4.c fakes_fs.c)
# the BSPX lighting lumps' checks, layout and lookup (the light grid)
kp_unit_test(bspx ../../ref_gl/gl_bspx.c)
# the sanitizers print an undefined-behaviour report and go on unless told to stop: these tests must not pass with one
set_tests_properties(unit.bsplump unit.cmbsp unit.bspx PROPERTIES ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1")
if(WIN32)
	kp_unit_test(qshwin NOFAKES ../../win32/q_shwin.c ../../ref_gl/q_shwin.c)
	target_link_libraries(test_qshwin PRIVATE winmm)
else()
	kp_unit_test(qshunix NOFAKES ../../unix/q_shunix.c ../../ref_gl/q_shunix.c ../../unix/sys_rename.c)
	target_link_libraries(test_qshunix PRIVATE Threads::Threads)
endif()
kp_unit_test(netchan ../../qcommon/net_chan.c ../../qcommon/msg.c)
kp_unit_test(master ../../client/cl_master.c ../../client/cl_srvlist.c fake_tcp.c)
kp_unit_test(srvlist ../../client/cl_srvlist.c)
kp_unit_test(msg_tent ../../qcommon/msg_tent.c ../../qcommon/msg.c)
# the write log and the item reader of the message buffers (GAMEDATA)
kp_unit_test(msgitems ../../qcommon/msg.c)
kp_unit_test(world ../../client/cl_world.c ../../qcommon/cmobox.c ../../qcommon/cmhull.c fakes_cm.c)
# the two worlds of a movement module's shaped traces, the server's and the client's, on one collision model
kp_unit_test(shape_agree ../../client/cl_world.c ../../server/sv_world.c ../../server/sv_shapes.c ../../qcommon/cmobox.c
	../../qcommon/cmhull.c fakes_cm.c)
# each entity's own shape on the server: the store (sv_shapes.c) and what collides with it (sv_world.c)
kp_unit_test(svshapes ../../server/sv_shapes.c ../../server/sv_world.c ../../server/sv_antilag.c ../../server/sv_lagcore.c
	../../qcommon/cmobox.c ../../qcommon/cmhull.c fakes_cm.c)
kp_unit_test(predcore ../../client/cl_predcore.c ../../qcommon/pmove.c)
# an entity's direction as the scene draws it: the lerp and the angles of a player's own parts
kp_unit_test(dircore ../../qcommon/cmobox.c ../../qcommon/cmhull.c)
# the client's prediction watch, with a fake world and the fake log
kp_unit_test(predwatch ../../client/cl_predwatch.c ../../qcommon/movewatch.c)
# the golden movement test: its lines are in data/pmove_golden.txt, which test_pmove --bless writes
kp_unit_test(pmove ../../qcommon/pmove.c)
target_compile_definitions(test_pmove PRIVATE "KP_PMOVE_GOLDEN=\"${CMAKE_CURRENT_SOURCE_DIR}/data/pmove_golden.txt\"")
kp_unit_test(kpframe ../../client/kpframe.c)
kp_unit_test(kpframes ../../qcommon/kpframes.c)
kp_unit_test(kplogonce)
kp_unit_test(kpscreen ../../client/kpscreen.c)
# the console's notify lines: what clears them, and chat keeping its time (test_console.c includes console.c, so no source is listed)
kp_unit_test(console)
kp_unit_test(kpassets ../../qcommon/kpassets.c)
kp_unit_test(svext ../../server/sv_ext.c)
kp_unit_test(svgamefile ../../server/sv_gamefile.c)
# a game library's sounds: the server's side of the extension (sv_sound.c) and its sending (sv_send.c), against a fake
# registry, level and KPNP send
kp_unit_test(svsound ../../server/sv_sound.c ../../server/sv_send.c ../../qcommon/msg.c)
# the sections of the GameSpy query reply (test_svgamespy.c includes sv_gamespy.c, so no source is listed; on Windows its
# sockets need ws2_32)
kp_unit_test(svgamespy)
if(WIN32)
	target_link_libraries(test_svgamespy PRIVATE ws2_32)
endif()
# a player's HUD elements: the set's rules, room and changes (hudset), and the server's table (svhud) against a fake set
kp_unit_test(hudset ../../qcommon/hudset.c)
kp_unit_test(svhud ../../server/sv_hud.c ../../qcommon/hudstat.c fakes_hudset.c)
# a stat binding's rules, value and wire text (hudstat), and the client's bound stats in a frame (clhudstat) against fakes
# of the movement module
kp_unit_test(hudstat ../../qcommon/hudstat.c)
kp_unit_test(clhudstat ../../client/cl_hudstat.c ../../qcommon/hudstat.c fakes_clhudstat.c)
# wide levels: the wide calls of the movement extension (sv_movewide.c) with the engine's move, against fakes of the
# server
kp_unit_test(movewide ../../server/sv_movewide.c ../../qcommon/pmove.c fakes_movewide.c)
# wide resource tables: the server's side of the extension (sv_widetables.c) and the client's tables (cl_tables.c)
kp_unit_test(widetables ../../server/sv_widetables.c ../../qcommon/restable.c fakes_widetables.c)
kp_unit_test(cltables ../../client/cl_tables.c ../../qcommon/restable.c)
# the level's junior lights: a light stored at its slot, the lights an entity's bits name, and the clear each level
kp_unit_test(cljuniors ../../client/cl_juniors.c)
kp_unit_test(lagcore ../../server/sv_lagcore.c)
# the stock channels' allocation (S_PickChannel)
kp_unit_test(snddma ../../client/snd_dma.c ../../client/snd_dsp.c)
kp_unit_test(kppose ../../client/kppose.c)
kp_unit_test(sndmix ../../client/snd_mix.c ../../client/snd_reverb.c ../../client/snd_dsp.c fakes_cm.c)
# the core of each voice's processing (snd_dsp.c), which needs nothing of the engine
kp_unit_test(snddsp ../../client/snd_dsp.c)
# each voice's targets (snd_spatial.c), against a fake core and a fake world that record what they are asked
kp_unit_test(sndspatial ../../client/snd_spatial.c)

# the movement modules: the check, the bridge and the runtime seam with the runtime (fakes_fs.c: zone memory and files);
# the determinism test (movecode_tape) runs a test module; movelevel picks the movement each side runs
set(_movecode ../../qcommon/movecode.c ../../qcommon/movecode_check.c ../../qcommon/movecode_wamr.c
	../../qcommon/sha256.c fakes_fs.c)
kp_wamr_include(../../qcommon/movecode_wamr.c)
kp_unit_test(movecode ${_movecode})
kp_unit_test(movecode_tape ${_movecode})
# the server's movement watch (its events' keys, the rate limit of the log's events), with a fake world and the fake log
kp_unit_test(movewatch ../../qcommon/movewatch.c)
kp_unit_test(movelevel ../../qcommon/movelevel.c ../../qcommon/movewatch.c ${_movecode} ../../qcommon/pmove.c)
# the movement extension for game libraries (sv_move.c) with the real movelevel and bridge; the example vehicle
# module's tape (movecode_vehicle)
kp_unit_test(svmove ../../server/sv_move.c ../../qcommon/movelevel.c ../../qcommon/movewatch.c ${_movecode} ../../qcommon/pmove.c)
kp_unit_test(movecode_vehicle ${_movecode})
# the entity extension's table for game libraries (sv_entity.c): its name, size and members, and the end of a frame
kp_unit_test(sventity ../../server/sv_entity.c)
# an entity's direction for game libraries (sv_entdir.c): the calls' statuses, the level and a drop, with the
# extension registry and its entity check (sv_ext.c)
kp_unit_test(sventdir ../../server/sv_entdir.c ../../server/sv_ext.c)
# an entity's own shape for game libraries (sv_entshape.c): the calls' checks and statuses, with the registry
kp_unit_test(entshape ../../server/sv_entshape.c ../../server/sv_collision.c ../../server/sv_ext.c)
# an entity's part layout: the engine's record and its rules and text (partlayout.c), and the layout calls for game
# libraries (sv_partlayout.c, sv_entnumbers.c) with the extensions' entity check (sv_ext.c) and a settable budget
# (fakes_tablesfit.c, fakes_partlayout.c)
kp_unit_test(partlayout ../../qcommon/partlayout.c)
kp_unit_test(svpartlayout ../../server/sv_partlayout.c ../../server/sv_entnumbers.c ../../server/sv_ext.c
	../../qcommon/partlayout.c fakes_partlayout.c fakes_tablesfit.c)
# an entity's lights: the engine's record, its rule and its texts (kplight.c), and the light calls for game libraries
# (sv_entlight.c, sv_entnumbers.c) with the extensions' entity check (sv_ext.c) and the server's own services as fakes
# (fakes_tablesfit.c, fakes_entlight.c)
kp_unit_test(kplight ../../qcommon/kplight.c)
kp_unit_test(sventlight ../../server/sv_entlight.c ../../server/sv_entnumbers.c ../../server/sv_ext.c
	../../qcommon/kplight.c fakes_entlight.c fakes_tablesfit.c)
# a light placed as the scene draws it, and a map's kp_light entities read (client/cl_lightcore.c)
kp_unit_test(cllightcore ../../client/cl_lightcore.c ../../qcommon/kplight.c ../../qcommon/cmobox.c ../../qcommon/cmhull.c)
foreach(_t movecode movecode_tape movelevel svmove movecode_vehicle)
	target_link_libraries(test_${_t} PRIVATE kp_wamr)
endforeach()
# the test module's header is made from its sources: stale when they changed, rebuilt and compared where its clang is
add_test(NAME unit.movecode_module COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/movecode/build.py" --check)
set_tests_properties(unit.movecode_module PROPERTIES LABELS unit SKIP_RETURN_CODE 77)

# the entity pose data's pure renderer files (rposecore: the checks and the posing; rposejoin: where the pieces join)
kp_unit_test(rposecore ../../ref_gl/gl_rposecore.c)
kp_unit_test(rposejoin ../../ref_gl/gl_rposejoin.c)
# the checks of the scene's lights (ref_gl/gl_rlightcore.c)
kp_unit_test(rlightcore ../../ref_gl/gl_rlightcore.c)
# the renderer's matrix maths (ref_gl/gl_matcore.c)
kp_unit_test(glmatrix ../../ref_gl/gl_matcore.c)
# the rounds of the world's deferred draws (ref_gl/gl_rwround.c)
kp_unit_test(rwround ../../ref_gl/gl_rwround.c)
# a level's files: their names, the offer rule, the client's answers (with the path a movement module is stored under)
# and the cache of file hashes
kp_unit_test(dlnames ../../qcommon/dlnames.c)
kp_unit_test(svfiles ../../server/sv_files.c ../../qcommon/dlnames.c ../../qcommon/restable.c)
kp_unit_test(clfiles ../../client/cl_files.c ../../qcommon/dlnames.c ../../qcommon/movecode_check.c ../../qcommon/sha256.c)
kp_unit_test(fshash ../../qcommon/fs_hash.c)
# SHA-256, each method against the published examples and the portable method
kp_unit_test(sha256 ../../qcommon/sha256.c)
# KPNP's classes and tables, against libkpnp (cmake/kpnp.cmake)
if(KP_KPNP_DIR)
	kp_unit_test(msg_kpnp ../../qcommon/msg_kpnp.c ../../qcommon/net_kpnp.c ../../qcommon/msg.c ../../qcommon/restable.c)
	target_link_libraries(test_msg_kpnp PRIVATE ${KP_KPNP_LIBRARIES})
	# the units and the HUD elements the server gives a KPNP client, against a fake library: libkpnp's headers, not its
	# code
	kp_unit_test(svkpnp ../../server/sv_kpnp.c ../../server/sv_kpnphud.c ../../server/sv_lagcore.c
		../../qcommon/hudset.c ../../qcommon/msg.c ../../qcommon/msg_tent.c ../../qcommon/sha256.c fakes_svkpnp.c)
	target_include_directories(test_svkpnp PRIVATE $<TARGET_PROPERTY:kpnp::kpnp,INTERFACE_INCLUDE_DIRECTORIES>)
	target_compile_definitions(test_svkpnp PRIVATE $<TARGET_PROPERTY:kpnp::kpnp,INTERFACE_COMPILE_DEFINITIONS>)
	add_dependencies(test_svkpnp kp_buildid)		# kp_build.h holds the release the build reads from qcommon.h
	# the KPNP clock of qcommon/net_kpnp.c: a step counts at most a second, and under fixedtime the frames' game time
	kp_unit_test(netkpnp_clock ../../qcommon/net_kpnp.c)
	target_link_libraries(test_netkpnp_clock PRIVATE ${KP_KPNP_LIBRARIES})
	# the extensions a KPNP shell offers, in the engine's own net_kpnp.c
	kp_unit_test(netkpnp_ext ../../qcommon/net_kpnp.c)
	target_link_libraries(test_netkpnp_ext PRIVATE ${KP_KPNP_LIBRARIES})
endif()
