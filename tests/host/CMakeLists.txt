# kphost, the headless test host: the engine's own sources (KP_ENGINE_SOURCES) with the host's system layer, and its
# tests (tests/README.md, "The headless test host"). On Windows: with the x86 build, kphost and the stub game library
# for the server scenarios (tests/server), and the host's null renderer as a renderer library for the engine, with the engine's tests
# (tests/README.md, "The real engine").

set(KP_DEMO_DIR "" CACHE PATH "Demos recorded on the Kingpin 1.21 data (kp-bench's): the retail demo tests play them")
set(_play "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/play.py")
set(_work "${CMAKE_CURRENT_BINARY_DIR}")

# nullanim.c reads a model's X.frames through the renderer's gl_rmanim.c; both are compiled with the renderer's settings.
# gl_rmanim.c calls the shared parser, qcommon/kpframes.c: kphost has it among the engine's sources, and ref_null lists it below.
set(_null_anim nullanim.c "${PROJECT_SOURCE_DIR}/ref_gl/gl_rmanim.c")
set_source_files_properties(${_null_anim} PROPERTIES
	INCLUDE_DIRECTORIES "$<TARGET_PROPERTY:ref_gl,INCLUDE_DIRECTORIES>"
	COMPILE_DEFINITIONS "$<TARGET_PROPERTY:ref_gl,COMPILE_DEFINITIONS>")

# named as the engine loads its renderer, in a folder of its own; the engine looks up GetRefAPIEx in it (exported on
# Windows; outside Windows its symbols keep the default visibility)
add_library(ref_null SHARED ref_null.c ${_null_anim} ../replay/refrec.c ../../qcommon/sha256.c ../../qcommon/kpframes.c)
set_target_properties(ref_null PROPERTIES OUTPUT_NAME "${KP_REF_NAME}" PREFIX ""
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
if(WIN32)
	target_link_options(ref_null PRIVATE /EXPORT:GetRefAPIEx)
else()
	target_link_libraries(ref_null PRIVATE m)
endif()

if(WIN32)
	# the engine's files for each test: the engine, the null renderer and the SDL3 library the engine loads
	set(_engine_files --kingpin $<TARGET_FILE:kingpin> --renderer $<TARGET_FILE:ref_null>
		--sdl "$<TARGET_FILE_DIR:kingpin>/${KP_SDL_NAME}.dll")
	add_test(NAME host.engine_demos
		COMMAND ${_play} engine ${_engine_files} --game "${KP_GAME_DIR}"
			--demos "${KP_DEMO_DIR}" --out "${_work}/out/engine" --hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes/retail"
			--rules "${CMAKE_CURRENT_SOURCE_DIR}/engine.rules")
	set_tests_properties(host.engine_demos PROPERTIES LABELS "host;retail" TIMEOUT 3600 SKIP_RETURN_CODE 77)
	# a map download that loses the datagram with its last chunk, through a relay (dlloss.py): the client must get the whole file
	add_test(NAME host.engine_download_loss
		COMMAND ${Python3_EXECUTABLE} -B "${CMAKE_CURRENT_SOURCE_DIR}/dlloss.py" ${_engine_files} --game "${KP_GAME_DIR}")
	set_tests_properties(host.engine_download_loss PROPERTIES LABELS "host;retail" TIMEOUT 300 SKIP_RETURN_CODE 77)
	# a level's files fetched over KPNP (kpnpdl.py), on the retail game
	if(KP_KPNP_DIR)
		add_test(NAME host.engine_kpnp_download
			COMMAND ${Python3_EXECUTABLE} -B "${CMAKE_CURRENT_SOURCE_DIR}/kpnpdl.py" --retail ${_engine_files}
				--game "${KP_GAME_DIR}" --out "${_work}/out/engine_kpnpdl")
		set_tests_properties(host.engine_kpnp_download PROPERTIES LABELS "host;retail" TIMEOUT 600 SKIP_RETURN_CODE 77)
	endif()
	# the crash report (win32/sys_crash.c): the engine with the null renderer, started with sys_testcrash 1 and +crash, on the
	# generated content the replay tests write; no retail data
	add_test(NAME host.crash_report
		COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/crash.py" ${_engine_files}
			--game "${CMAKE_CURRENT_BINARY_DIR}/../replay/game"
			--out "${CMAKE_CURRENT_BINARY_DIR}/out/crash")
	set_tests_properties(host.crash_report PROPERTIES FIXTURES_REQUIRED replay_data LABELS "host;generated" TIMEOUT 300)
	# saves, a level change and a load in the engine on the retail game (saveplay.py): the Kingpin 1.21 save (KP_SAVE121_DIR,
	# made once by mksave121.py) is played too when it is there. Its hashes are the local game's over KPNP, so it needs a
	# build with libkpnp: without it the local game plays protocol 32, whose sign-on takes other frames
	set(KP_SAVE121_DIR "" CACHE PATH "A save made by Kingpin 1.21 (mksave121.py): the save test loads it")
	if(KP_KPNP_DIR)
		set(_orig)
		if(KP_SAVE121_DIR)
			set(_orig --original "${KP_SAVE121_DIR}")
		endif()
		add_test(NAME host.engine_saves
			COMMAND ${Python3_EXECUTABLE} -B "${CMAKE_CURRENT_SOURCE_DIR}/saveplay.py" ${_engine_files} --game "${KP_GAME_DIR}"
				--out "${_work}/out/saves"
				--hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes/retail" ${_orig})
		set_tests_properties(host.engine_saves PROPERTIES LABELS "host;retail" TIMEOUT 1800 SKIP_RETURN_CODE 77)
	endif()
	# kphost plays the server scenarios on Windows with the x86 build only (tests/README.md, "On Windows x86")
	if(CMAKE_SIZEOF_VOID_P EQUAL 8)
		return()
	endif()
endif()

# kphost: the engine's sources with the host's system layer in place of the platform's (sys_host.c, with sys_unix.c or
# sys_win.c, which include the platform's q_shunix.c or q_shwin.c with the functions they replace renamed out of the
# way), its network in place of the platform's (net_queue.c, with net_unix.c or net_win.c, which include net_udp.c or
# net_wins.c the same way), and client.c, snd_null.c and ref_null.c in place of the SDL3 layer's window, input and sound
set(_engine ${KP_ENGINE_SOURCES})
if(WIN32)
	# also the program's entry and console, its crash report, its window's focus, the joystick (unix/in_joy_null.c's
	# none instead) and the version resource
	list(REMOVE_ITEM _engine win32/q_shwin.c win32/net_wins.c win32/sys_win.c win32/conproc.c win32/sys_crash.c
		win32/sys_sdldll.c win32/win_focus.c win32/in_joy.c ${KP_RESOURCE})
	list(APPEND _engine unix/in_joy_null.c)
	set(_host_sys sys_win.c net_win.c)
else()
	# also the signal handling; unix/sys_tcp.c's threads and TCP connection are the engine's own
	list(REMOVE_ITEM _engine unix/q_shunix.c unix/net_udp.c unix/sys_signal.c unix/sys_unix.c)
	set(_host_sys sys_unix.c net_unix.c)
endif()
list(REMOVE_ITEM _engine ${KP_SDL_SOURCES})
list(TRANSFORM _engine PREPEND "${PROJECT_SOURCE_DIR}/")

add_executable(kphost
	main.c client.c frameevents.c screenlayers.c posetest.c clrec.c net_queue.c ref_null.c ${_null_anim} snd_null.c sys_host.c ${_host_sys} ../game/game.c ../replay/refrec.c
	../replay/rrfields.c ../server/svrec.c ../server/gitrace.c ../loaders/engine.c ../loaders/assets.c ../loaders/cmapcase.c ../loaders/cmquery.c ../loaders/manifest.c ../loaders/sound.c ${_engine})
# kphost's release, in place of qcommon/qcommon.h's, so that nothing kphost records follows the real release. It has
# the form of a real one because a game library may read the userinfo "ver" (major * 100 + minor).
# tests/server/svplay.py reads it from this line
set(KP_TEST_RELEASE "1.99.0")
# compiled as the engine is: its definitions (with that release), its generated headers and hidden symbols
target_compile_definitions(kphost PRIVATE $<TARGET_PROPERTY:kingpin,COMPILE_DEFINITIONS> KP_RELEASE="${KP_TEST_RELEASE}")
target_include_directories(kphost PRIVATE $<TARGET_PROPERTY:kingpin,INCLUDE_DIRECTORIES>)
add_dependencies(kphost kp_buildid)
# the WebAssembly runtime of the movement modules, as in the engine
target_link_libraries(kphost PRIVATE kp_wamr)
kp_wamr_include("${PROJECT_SOURCE_DIR}/qcommon/movecode_wamr.c")
# the downstream modules' engine files, which the engine's list of calls names (cmake/downstream.cmake)
kp_downstream_test_host(kphost ENGINE)
if(WIN32)
	# the system libraries the engine's files call here (no SDL3, no window), and iphlpapi for Host_OpenSockets
	target_link_libraries(kphost PRIVATE kpsvclient winmm ws2_32 iphlpapi kernel32)
else()
	target_link_libraries(kphost PRIVATE kpsvclient m ${CMAKE_DL_LIBS} Threads::Threads)
	if(KP_KPNP_DIR)
		# the server's tables as the host declares them, the map's area count as it states it, the player's position,
		# the levels' movement, the player's state words, a table declared late, a part's model index, an entity's
		# direction and shape, a part layout's text and a sound's KP_sound values as the server sends them, the marks of a
		# tick and when a client's snapshot is due
		# (kpnptables.c): for the client scenes, which run on Linux only (GNU ld's --wrap)
		target_sources(kphost PRIVATE kpnptables.c)
		target_link_options(kphost PRIVATE -Wl,--wrap=MSG_KpnpTableDescs -Wl,--wrap=CM_NumAreas
			-Wl,--wrap=MSG_KpnpPlayerRow -Wl,--wrap=kpnp_server_level_begin -Wl,--wrap=MSG_KpnpClasses
			-Wl,--wrap=kpnp_server_tick -Wl,--wrap=MSG_KpnpEntityRow -Wl,--wrap=MSG_KpnpDirectionRow
			-Wl,--wrap=MSG_KpnpShapeRow -Wl,--wrap=PL_LayoutText
			-Wl,--wrap=SV_KpnpUnit -Wl,--wrap=kpnp_server_table_set -Wl,--wrap=kpnp_server_snapshot_due)
	endif()
endif()
target_link_libraries(kphost PRIVATE ${KP_KPNP_LIBRARIES})
set_target_properties(kphost PROPERTIES C_VISIBILITY_PRESET hidden RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
# the stub game as a game library of its own, which server.game_library and host.dedicated_console load; on Windows its
# exports are named as the engine looks them up
add_library(kpgame MODULE ../game/game.c ../game/gamelib.c ../../game/q_shared.c)
target_compile_definitions(kpgame PRIVATE $<TARGET_PROPERTY:kingpin,COMPILE_DEFINITIONS>)
target_include_directories(kpgame PRIVATE $<TARGET_PROPERTY:kingpin,INCLUDE_DIRECTORIES>)
if(WIN32)
	target_link_options(kpgame PRIVATE /EXPORT:GetGameAPI /EXPORT:SetGameExtensions)
endif()
set_target_properties(kpgame PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# the generated game folder, which the host's tests and the server scenarios play on
add_test(NAME host.content
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/../replay/run.py" content "${_work}/game")
set_tests_properties(host.content PROPERTIES FIXTURES_SETUP host_data LABELS host)
# the host's own tests run on Linux; on Windows kphost plays the server scenarios (tests/server)
if(WIN32)
	return()
endif()

add_test(NAME host.generated_demo
	COMMAND ${_play} generated --kphost $<TARGET_FILE:kphost> --game "${_work}/game" --out "${_work}/out/generated"
		--hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes")
set_tests_properties(host.generated_demo PROPERTIES FIXTURES_REQUIRED host_data LABELS "host;generated" TIMEOUT 120)
# the dedicated server's console and its exits: the engine's own program, the stub game its game library, commands piped
# in, the error command, a crash signal. As unix/sys_signal.c, an address, memory or thread sanitizer keeps the signals
set(_ded_sanitizer)
if(CMAKE_C_FLAGS MATCHES "-fsanitize=[^ ]*(address|memory|thread)")
	set(_ded_sanitizer --sanitizer)
endif()
add_test(NAME host.dedicated_console
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/dedicated.py" --kingpin $<TARGET_FILE:kingpin>
		--game-library $<TARGET_FILE:kpgame> --game "${_work}/game" --out "${_work}/out/dedicated" ${_ded_sanitizer})
set_tests_properties(host.dedicated_console PROPERTIES FIXTURES_REQUIRED host_data LABELS "host;generated" TIMEOUT 180)
# a level's files fetched over KPNP (kpnpdl.py): the engine program as a dedicated server with the stub game and as a
# client with the null renderer, on generated content; no retail data. Under a minute in a release build; the
# sanitizer builds take several times that
if(KP_KPNP_DIR)
	add_test(NAME host.kpnp_download
		COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/kpnpdl.py" --generated --kingpin $<TARGET_FILE:kingpin>
			--renderer $<TARGET_FILE:ref_null> --game-library $<TARGET_FILE:kpgame> --out "${_work}/out/kpnpdl")
	set_tests_properties(host.kpnp_download PROPERTIES LABELS "host;generated" TIMEOUT 1800 SKIP_RETURN_CODE 77)
	# a game's stuffed text (gamewords.py): the engine program as a dedicated server with the stub game and as a client
	# with the null renderer, over KPNP and over protocol 32, on generated content; the client must run the same words
	add_test(NAME host.game_words
		COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/gamewords.py" --generated
			--kingpin $<TARGET_FILE:kingpin> --renderer $<TARGET_FILE:ref_null> --game-library $<TARGET_FILE:kpgame>
			--out "${_work}/out/gamewords")
	set_tests_properties(host.game_words PROPERTIES LABELS "host;generated" TIMEOUT 180 SKIP_RETURN_CODE 77)
	# a KPNP demo recorded and played by the engine (kpnpdemo.py), on the generated content the replay tests write
	add_test(NAME host.kpnp_demo
		COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/kpnpdemo.py" --kphost $<TARGET_FILE:kphost>
			--kingpin $<TARGET_FILE:kingpin> --renderer $<TARGET_FILE:ref_null> --game-library $<TARGET_FILE:kpgame>
			--game "${_work}/game" --out "${_work}/out/kpnpdemo")
	set_tests_properties(host.kpnp_demo PROPERTIES FIXTURES_REQUIRED host_data LABELS "host;generated" TIMEOUT 1200
		SKIP_RETURN_CODE 77)
	# a server's movement module fetched over KPNP (kpnpmove.py): the engine as a dedicated server with the stub game and
	# as a client with the null renderer, on the generated content; the client stores the module, predicts with it and
	# holds it on the next connection, and with cl_movecode 0 fetches nothing and does not predict
	add_test(NAME host.kpnp_movecode
		COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/kpnpmove.py" --kingpin $<TARGET_FILE:kingpin>
			--renderer $<TARGET_FILE:ref_null> --game-library $<TARGET_FILE:kpgame> --game "${_work}/game"
			--out "${_work}/out/kpnpmove")
	set_tests_properties(host.kpnp_movecode PROPERTIES FIXTURES_REQUIRED host_data LABELS "host;generated" TIMEOUT 900
		SKIP_RETURN_CODE 77)
	# a recording of a client with the module, played where the module is not: a demo never refuses for its movement.
	# Skipped while libkpnp's demo player refuses a recording with the extension (kp-network-protocol issue #1)
	add_test(NAME host.kpnp_movecode_demo
		COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/kpnpmove.py" --demo --kingpin $<TARGET_FILE:kingpin>
			--renderer $<TARGET_FILE:ref_null> --game-library $<TARGET_FILE:kpgame> --game "${_work}/game"
			--out "${_work}/out/kpnpmove_demo")
	set_tests_properties(host.kpnp_movecode_demo PROPERTIES FIXTURES_REQUIRED host_data LABELS "host;generated"
		TIMEOUT 600 SKIP_RETURN_CODE 77)
	# the engine and a built kpnp-peer (libkpnp's tests) talking to each other; skipped unless one is named
	set(KP_KPNP_PEER "" CACHE FILEPATH "a built kpnp-peer (libkpnp's tests) for the interoperability test")
	if(KP_KPNP_PEER)
		add_test(NAME host.kpnp_peer
			COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/kpnppeer.py" --kingpin $<TARGET_FILE:kingpin>
				--renderer $<TARGET_FILE:ref_null> --game-library $<TARGET_FILE:kpgame> --peer "${KP_KPNP_PEER}"
				--out "${_work}/out/kpnppeer")
		set_tests_properties(host.kpnp_peer PROPERTIES FIXTURES_REQUIRED host_data LABELS "host;generated;peer" TIMEOUT 900
			SKIP_RETURN_CODE 77)
	endif()
	# the local twin (play.py localtwin): each classic scene in a local game over protocol 32 and over KPNP, whose
	# client-state logs must agree but for what KPNP sends more finely; every scene before a release, and on every pull
	# request the scenes play.py names for it (--pr)
	add_test(NAME host.local_twin
		COMMAND ${_play} localtwin --kphost $<TARGET_FILE:kphost> --game "${_work}/game" --out "${_work}/out/localtwin")
	set_tests_properties(host.local_twin PROPERTIES FIXTURES_REQUIRED host_data LABELS "host;generated;twin;prerelease"
		TIMEOUT 3600 SKIP_RETURN_CODE 77)
	add_test(NAME host.local_twin_pr
		COMMAND ${_play} localtwin --pr --kphost $<TARGET_FILE:kphost> --game "${_work}/game"
			--out "${_work}/out/localtwin_pr")
	set_tests_properties(host.local_twin_pr PROPERTIES FIXTURES_REQUIRED host_data LABELS "host;generated;scenes"
		TIMEOUT 600 SKIP_RETURN_CODE 77)
endif()
# a movement module on a listen server (movelocal.py): the server runs it and a variant of it, the local client predicts
# with it, a damaged one is refused, and with none the client and the server are as without modules
add_test(NAME host.movecode_local
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/movelocal.py" --kphost $<TARGET_FILE:kphost>
		--game "${_work}/game" --out "${_work}/out/movecode_local")
set_tests_properties(host.movecode_local PROPERTIES FIXTURES_REQUIRED host_data LABELS "host;generated" TIMEOUT 300
	SKIP_RETURN_CODE 77)
add_test(NAME host.casepath_threads COMMAND kphost --home "${_work}/casepath" --casepath-test)
set_tests_properties(host.casepath_threads PROPERTIES LABELS "host;generated" TIMEOUT 120)
add_test(NAME host.cldiff COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_cldiff.py")
set_tests_properties(host.cldiff PROPERTIES LABELS "host;generated;selftest" TIMEOUT 60)
add_test(NAME host.twinstats COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_twinstats.py")
set_tests_properties(host.twinstats PROPERTIES LABELS "host;generated;selftest" TIMEOUT 60)
# one test per client scene (clscenes.py). Adding or removing a scene configures again. play.py exits with 77 to skip a
# scene that links to a file this system does not have (/dev/full outside Linux)
execute_process(COMMAND ${_play} scene --names OUTPUT_VARIABLE _scenes COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/clscenes.py")
string(REPLACE "\n" ";" _scenes "${_scenes}")
# the KPNP scenes need a build with libkpnp (cmake/kpnp.cmake)
if(NOT KP_KPNP_DIR)
	list(FILTER _scenes EXCLUDE REGEX "^kpnp_")
endif()
foreach(_scene IN LISTS _scenes)
	if(_scene)
		add_test(NAME host.scene.${_scene}
			COMMAND ${_play} scenes --kphost $<TARGET_FILE:kphost> --game "${_work}/game" --out "${_work}/out/scenes"
				--hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes/scenes" --only ${_scene})
		set_tests_properties(host.scene.${_scene} PROPERTIES FIXTURES_REQUIRED host_data LABELS "host;generated;scenes"
			TIMEOUT 60 SKIP_RETURN_CODE 77)
	endif()
endforeach()
# gen_deep: each trace of qbsp_deep_walk goes down a chain of 131,078 nodes, which takes several times the minute of
# the other scenes under the sanitizers
set_tests_properties(host.scene.qbsp_deep_walk PROPERTIES TIMEOUT 900)
add_test(NAME host.retail_demos
	COMMAND ${_play} demos --kphost $<TARGET_FILE:kphost> --game "${KP_GAME_DIR}" --demos "${KP_DEMO_DIR}"
		--out "${_work}/out/retail" --hashes "${CMAKE_CURRENT_SOURCE_DIR}/hashes/retail")
set_tests_properties(host.retail_demos PROPERTIES LABELS "host;retail" TIMEOUT 1800 SKIP_RETURN_CODE 77)
