# Compiler and linker settings for every target, the engine and the renderer. Include after project().
#
# MSVC: the flags below are the complete set. CMake's own defaults for the build type, its default libraries and
# the embedded manifest are cleared. Release builds are reproducible: the same commit and compiler give the same binary
# and a matching PDB. The PDB and the map file go beside the binary, which names its PDB without a path.
# GCC and Clang: C11 with GNU extensions (not the compiler's default, which can be C23, where true and false are
# keywords), -O2 -g whatever CMAKE_BUILD_TYPE says, and code generation kept close to MSVC's: no type-based alias
# analysis (the code reads floats through int pointers), no fused multiply-add (/fp:precise does not contract either),
# signed overflow wraps. No -ffast-math.
# KP_WARNING_OPTIONS: the warning flags alone, which cmake/kpnp.cmake keeps out of libkpnp (it sets its own).

string(TOUPPER "${CMAKE_BUILD_TYPE}" _cfg)
if(MSVC)
	foreach(_v C_FLAGS RC_FLAGS EXE_LINKER_FLAGS SHARED_LINKER_FLAGS)
		set(CMAKE_${_v} "")
		set(CMAKE_${_v}_${_cfg} "")
	endforeach()
	set(CMAKE_C_STANDARD_LIBRARIES "")
	# objects named after their source (cl_main.obj, not cl_main.c.obj); the map file and the PDB record the names
	set(CMAKE_C_OUTPUT_EXTENSION_REPLACE 1)
	set(CMAKE_RC_OUTPUT_EXTENSION_REPLACE 1)
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")        # /MT
	set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "Embedded")    # /Z7: debug information in the objects, no compile PDB
	# link.exe is run directly. CMake's default wraps it in "cmake -E vs_link_exe", which hides the linker's warnings
	# (link-time code generation reports some) and adds /implib and /version.
	# The PDB is deleted before each link: link.exe updates an existing one, and the binary then differs from a clean build's.
	set(CMAKE_C_LINK_EXECUTABLE
		"<CMAKE_COMMAND> -E rm -f <TARGET_PDB>"
		"<CMAKE_LINKER> /nologo <OBJECTS> ${CMAKE_START_TEMP_FILE}/out:<TARGET> /pdb:<TARGET_PDB> <LINK_FLAGS> <LINK_LIBRARIES>${CMAKE_END_TEMP_FILE}")
	# the same for a DLL; the import library and the export file go beside it
	set(CMAKE_C_CREATE_SHARED_LIBRARY
		"<CMAKE_COMMAND> -E rm -f <TARGET_PDB>"
		"<CMAKE_LINKER> /nologo /dll <OBJECTS> ${CMAKE_START_TEMP_FILE}/out:<TARGET> /implib:<TARGET_IMPLIB> /pdb:<TARGET_PDB> <LINK_FLAGS> <LINK_LIBRARIES>${CMAKE_END_TEMP_FILE}")

	# The x86 build is the one that ships. x64 (preset win64) is a compile and link check only: SSE2 is its baseline (no
	# /arch:SSE2), it has no SafeSEH, and it leaves out C4267 (size_t to int), which fires on every strlen stored in an
	# int; the pointer truncation warnings (C4311, C4312) stay on.
	if(CMAKE_SIZEOF_VOID_P EQUAL 8)
		set(_kp_arch_c "")
		set(_kp_arch_wd ";/wd4267")
		set(_kp_arch_link /machine:X64)
	else()
		set(_kp_arch_c ";/arch:SSE2")
		set(_kp_arch_wd "")
		# /safeseh: only handlers in the binary's table can run
		set(_kp_arch_link /machine:X86 /safeseh)
	endif()
	# Warnings: level 3 without the four the Quake II code base trips over everywhere (implicit float / double / int
	# narrowing, signed / unsigned compares, the CRT's "unsafe function" notices). The builds must stay free of warnings:
	# fix the code rather than adding to this list.
	set(KP_WARNING_OPTIONS "$<$<COMPILE_LANGUAGE:C>:/W3;/wd4244;/wd4305;/wd4018;/wd4996${_kp_arch_wd}>")
	add_compile_options(
		"$<$<COMPILE_LANGUAGE:C>:/std:c11;/experimental:c11atomics;/O2;/Oi;/GL;/GS${_kp_arch_c};/fp:precise;/Brepro>"
		"${KP_WARNING_OPTIONS}")
	add_compile_definitions(
		"$<$<COMPILE_LANGUAGE:C>:NDEBUG;WIN32;_WINDOWS;_CRT_SECURE_NO_WARNINGS;_CRT_NONSTDC_NO_DEPRECATE>")
	# /MANIFEST:NO: no embedded manifest, which would change how Windows treats the binaries
	add_link_options(/LTCG /OPT:REF /OPT:ICF /DEBUG /INCREMENTAL:NO /PDBALTPATH:%_PDB% /Brepro ${_kp_arch_link}
		/MANIFEST:NO /map)
else()
	set(CMAKE_C_FLAGS_${_cfg} "")
	set(CMAKE_C_STANDARD 11)
	set(CMAKE_C_STANDARD_REQUIRED ON)
	set(CMAKE_C_EXTENSIONS ON)

	# Warnings: -Wall -Wextra without
	#   -Wsign-compare                 signed / unsigned compares (MSVC's 4018, off above)
	#   -Wunused-parameter             the function tables give every handler the same parameters
	#   -Wmissing-field-initializers   tables written as { value, 0 } or { 0 }
	#   -Wmissing-braces               arrays of vectors initialised as one flat list of numbers
	# The builds must stay free of warnings: fix the code rather than adding to this list.
	set(KP_WARNING_OPTIONS
		"$<$<COMPILE_LANGUAGE:C>:-Wall;-Wextra;-Wno-sign-compare;-Wno-unused-parameter;-Wno-missing-field-initializers;-Wno-missing-braces>")
	add_compile_options(
		"$<$<COMPILE_LANGUAGE:C>:-O2;-g;-fno-strict-aliasing;-ffp-contract=off;-fwrapv>"
		"${KP_WARNING_OPTIONS}")
	add_compile_definitions("$<$<COMPILE_LANGUAGE:C>:NDEBUG>")

	# KP_SANITIZE is also read by ref_gl/CMakeLists.txt
	if("${CMAKE_C_FLAGS} ${CMAKE_SHARED_LINKER_FLAGS}" MATCHES "-fsanitize")
		set(KP_SANITIZE ON)
	else()
		set(KP_SANITIZE OFF)
	endif()
	# Hardening: stack canary, checked string and memory functions where the size is known (not under the sanitizers),
	# imports resolved at start-up and then read-only
	add_compile_options("$<$<COMPILE_LANGUAGE:C>:-fstack-protector-strong>")
	if(NOT KP_SANITIZE)
		add_compile_options("$<$<COMPILE_LANGUAGE:C>:-U_FORTIFY_SOURCE;-D_FORTIFY_SOURCE=3>")
	endif()
	add_link_options("LINKER:-z,relro,-z,now")
endif()
