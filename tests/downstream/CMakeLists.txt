# The downstream modules (cmake/downstream.cmake) and the example downstream (tests/downstream/README.md).

# each public header (those DOWNSTREAM.md lists) compiled alone, as the only header of a source file, and all of them
# together, each twice (header_together.c)
add_library(kpmodule_header OBJECT header_alone.c header_alone_q_shared.c header_alone_qcommon.c header_alone_client.c
	header_alone_kpframe.c header_alone_kpscreen.c header_alone_kppose.c header_alone_kpassets.c header_alone_kppost.c
	header_alone_rlights.c header_together.c)
target_include_directories(kpmodule_header PRIVATE "${PROJECT_SOURCE_DIR}")

# the build's checks of downstream folders, under cmake -P: each refusal matched on its message (CMake wraps a long
# message, so a space in the phrase matches any run of spaces and line ends)
function(kp_downstream_check name dirs phrase)
	string(REPLACE " " "[ \n]+" _re "${phrase}")
	add_test(NAME downstream.check.${name}
		COMMAND "${CMAKE_COMMAND}" -DDIRS=${dirs} -P "${CMAKE_CURRENT_SOURCE_DIR}/check.cmake")
	set_tests_properties(downstream.check.${name} PROPERTIES PASS_REGULAR_EXPRESSION "${_re}" LABELS "downstream;unit"
		TIMEOUT 60)
endfunction()
kp_downstream_check(example example,example-second "Downstream module example_second:")
kp_downstream_check(two_identities bad/identity-a,bad/identity-b "a second identity block")
kp_downstream_check(no_build_file bad/no-build-file "no kp-downstream.cmake")
kp_downstream_check(no_folder bad/missing "not a folder")
kp_downstream_check(no_module bad/no-module "does not call kp_downstream_module")
kp_downstream_check(bad_name bad/bad-name "module name \"Bad-Name\"")
kp_downstream_check(same_name example,example "is already used by another folder")
kp_downstream_check(bad_text bad/bad-text "printable ASCII only")
kp_downstream_check(calls_only bad/calls-only "ENGINE_CALLS without ENGINE files")
kp_downstream_check(outside bad/outside "is outside the folder")
kp_downstream_check(include_missing bad/include-missing "include folder no-such-folder is not a folder")
kp_downstream_check(include_outside include-outside "Downstream module include_outside:")
kp_downstream_check(twice bad/twice "calls kp_downstream_module more than once")
kp_downstream_check(unknown_argument bad/unknown-argument "unknown arguments SOURCES")
kp_downstream_check(no_name bad/no-name "kp_downstream_identity needs a NAME")
kp_downstream_check(text_long bad/text-long "VERSION_SUFFIX is longer than 24 characters")
kp_downstream_check(calls_name bad/calls-name "ENGINE_CALLS not-an-identifier is not a C identifier")
kp_downstream_check(defaults_upstream bad/defaults-upstream "is one of upstream's own configuration files")
kp_downstream_check(defaults_path bad/defaults-path "a file name ending in .cfg")
kp_downstream_check(file_tag_upstream bad/file-tag-upstream "FILE_TAG kpc is upstream's own")
kp_downstream_check(file_tag_long bad/file-tag-long "1 to 8 lower-case letters and digits")
kp_downstream_check(icon_type bad/icon-type "is not an .ico file")
kp_downstream_check(icon_upper_case bad/icon-upper-case "ICON missing.ICO does not exist")

# The calls, run when the build has the example downstream (both its folders, in order) or no modules at all; any other
# set of modules is not the example's.
get_property(_names GLOBAL PROPERTY KP_DM_NAMES)
if(NOT _names STREQUAL "" AND NOT _names STREQUAL "example;example_second")
	return()
endif()
list(JOIN _names "," _modules)
set(_run "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/modules.py")
set(_out "${CMAKE_CURRENT_BINARY_DIR}/out")

if(NOT WIN32)
	# the dedicated server on the test host's generated content
	add_test(NAME downstream.dedicated
		COMMAND ${_run} dedicated --kingpin $<TARGET_FILE:kingpin> --game "${CMAKE_BINARY_DIR}/tests/host/game"
			--out "${_out}" --modules "${_modules}")
	set_tests_properties(downstream.dedicated PROPERTIES FIXTURES_REQUIRED host_data LABELS "downstream;host;generated"
		TIMEOUT 120)
	return()
endif()

# the engine with the null renderer, and the renderer through the recorded video restart, on the replay tests' content
set(_replay "${CMAKE_BINARY_DIR}/tests/replay")
add_test(NAME downstream.engine
	COMMAND ${_run} engine --kingpin $<TARGET_FILE:kingpin> --renderer $<TARGET_FILE:ref_null>
		--sdl "$<TARGET_FILE_DIR:kingpin>/${KP_SDL_NAME}.dll" --game "${_replay}/game" --out "${_out}/engine"
		--modules "${_modules}")
set_tests_properties(downstream.engine PROPERTIES FIXTURES_REQUIRED replay_data LABELS "downstream;host;generated"
	TIMEOUT 300)
if(KP_MESA_DIR)
	# the engine with the real renderer on Mesa, for the order between the engine's calls and the renderer's
	add_test(NAME downstream.engine_gl
		COMMAND ${_run} engine --kingpin $<TARGET_FILE:kingpin> --renderer $<TARGET_FILE:ref_gl>
			--sdl "$<TARGET_FILE_DIR:kingpin>/${KP_SDL_NAME}.dll" --gl-driver "${KP_MESA_DIR}/opengl32.dll"
			--game "${_replay}/game" --out "${_out}/engine_gl" --modules "${_modules}")
	set_tests_properties(downstream.engine_gl PROPERTIES FIXTURES_REQUIRED replay_data
		LABELS "downstream;host;replay;generated" TIMEOUT 300)
	add_test(NAME downstream.renderer
		COMMAND ${_run} renderer --kpreplay $<TARGET_FILE:kpreplay> --renderer $<TARGET_FILE:ref_gl>
			--scenes "${_replay}/scenes" --game "${_replay}/game" --gl-driver "${KP_MESA_DIR}/opengl32.dll"
			--out "${_out}/renderer" --modules "${_modules}")
	set_tests_properties(downstream.renderer PROPERTIES FIXTURES_REQUIRED replay_data LABELS "downstream;replay;generated"
		TIMEOUT 300)
endif()
