# Compiler and linker settings for every target, the engine and the renderer. Include after project().
#
# MSVC (x86): the flags below are the complete set. CMake's own defaults for the build type, its default libraries and
# the embedded manifest are cleared. Release builds are reproducible: the same commit and compiler give the same binary
# and a matching PDB. The PDB and the map file go beside the binary, which names its PDB without a path.

if(MSVC)
	string(TOUPPER "${CMAKE_BUILD_TYPE}" _cfg)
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

	# Warnings: level 3 without the four the Quake II code base trips over everywhere (implicit float / double / int
	# narrowing, signed / unsigned compares, the CRT's "unsafe function" notices). The builds must stay free of warnings:
	# fix the code rather than adding to this list.
	add_compile_options(
		"$<$<COMPILE_LANGUAGE:C>:/std:c11;/experimental:c11atomics;/O2;/Oi;/GL;/GS-;/arch:SSE2;/fp:precise;/Brepro;/W3;/wd4244;/wd4305;/wd4018;/wd4996>")
	add_compile_definitions(
		"$<$<COMPILE_LANGUAGE:C>:NDEBUG;WIN32;_WINDOWS;_CRT_SECURE_NO_WARNINGS;_CRT_NONSTDC_NO_DEPRECATE>")
	# /MANIFEST:NO: no embedded manifest, which would change how Windows treats the binaries
	add_link_options(/LTCG /OPT:REF /OPT:ICF /DEBUG /INCREMENTAL:NO /PDBALTPATH:%_PDB% /Brepro /machine:X86 /safeseh:no
		/MANIFEST:NO /map)
endif()
