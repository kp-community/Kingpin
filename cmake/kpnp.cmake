# libkpnp, the Kingpin Network Protocol library (KP-RFC 0003), built into the engine when KP_KPNP_DIR names a checkout of
# it. Empty (the default) leaves it out.
# Include after cmake/compiler.cmake. KP_KPNP_SOURCES are the engine's KPNP files (the server's, the client's, the ports
# both sides give the library and the classes both declare; the null files without the library), KP_KPNP_LIBRARIES what
# a target that has it links (empty without the library).

set(KP_KPNP_DIR "" CACHE PATH "A libkpnp checkout to build the KPNP server into the engine (empty: without KPNP)")

if(KP_KPNP_DIR)
	# The library takes the engine's code generation (it is part of the shipped binary) but not its warning flags: it
	# builds with the compiler's default warnings (its own stricter set, KPNP_WARNINGS, is off when it is not the top
	# project). The warning flags are one entry of the directory's options (cmake/compiler.cmake), left out while the
	# library is added.
	get_directory_property(_kp_opts COMPILE_OPTIONS)
	string(REPLACE ";${KP_WARNING_OPTIONS}" "" _kp_lib_opts "${_kp_opts}")
	set_directory_properties(PROPERTIES COMPILE_OPTIONS "${_kp_lib_opts}")
	add_subdirectory("${KP_KPNP_DIR}" "${CMAKE_BINARY_DIR}/kpnp" EXCLUDE_FROM_ALL)
	set_directory_properties(PROPERTIES COMPILE_OPTIONS "${_kp_opts}")
	message(STATUS "libkpnp: ${KP_KPNP_DIR}")
	set(KP_KPNP_SOURCES server/sv_kpnp.c server/sv_kpnphud.c server/sv_kpnpsnap.c qcommon/net_kpnp.c qcommon/msg_kpnp.c client/cl_kpnp.c
		client/cl_kpnpstate.c client/cl_kpnpdemo.c)
	set(KP_KPNP_LIBRARIES kpnp::kpnp)
else()
	set(KP_KPNP_SOURCES server/sv_kpnp_null.c client/cl_kpnp_null.c)
	set(KP_KPNP_LIBRARIES "")
endif()
