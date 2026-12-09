# Compiler and linker settings shared by the engine and the renderer. Include after project().
#
# MSVC (x86): the flags below are the complete set, whatever CMAKE_BUILD_TYPE says, and release builds are reproducible
# (the same commit and compiler give the same binary and a matching PDB). CMake's own defaults (/MD, /Ob2, /RTC1, /EHsc,
# /DWIN32 /D_WINDOWS, /machine, /INCREMENTAL, the default libraries, the embedded manifest) are cleared.
#   kp_target_flags(<target>): compile, warning and link flags for one exe or DLL; the PDB and the map file go beside
#   the binary, and the binary names its PDB without a path.

if(MSVC)
	foreach(_lang C RC)
		set(CMAKE_${_lang}_FLAGS "")
		foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
			set(CMAKE_${_lang}_FLAGS_${_cfg} "")
		endforeach()
		# objects named after their source (cl_main.obj, not cl_main.c.obj); the map file and the PDB record the names
		set(CMAKE_${_lang}_OUTPUT_EXTENSION_REPLACE 1)
	endforeach()
	set(CMAKE_C_STANDARD_LIBRARIES "")
	foreach(_kind EXE SHARED)
		set(CMAKE_${_kind}_LINKER_FLAGS "")
		foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
			set(CMAKE_${_kind}_LINKER_FLAGS_${_cfg} "")
		endforeach()
	endforeach()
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
endif()

# Warnings: level 3 without the four the Quake II code base trips over everywhere (implicit float / double / int
# narrowing, signed / unsigned compares, the CRT's "unsafe function" notices). The builds must stay free of warnings:
# fix the code rather than adding to this list.
function(kp_target_flags target)
	if(MSVC)
		target_compile_options(${target} PRIVATE
			$<$<COMPILE_LANGUAGE:C>:/O2 /Oi /GL /GS- /arch:SSE2 /fp:precise /Brepro /W3 /wd4244 /wd4305 /wd4018 /wd4996>)
		target_compile_definitions(${target} PRIVATE
			$<$<COMPILE_LANGUAGE:C>:NDEBUG WIN32 _WINDOWS _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE>)
		# /Brepro: a rebuild of the same commit with the same compiler gives the same binary and a matching PDB.
		# /MANIFEST:NO: no embedded manifest, which would change how Windows treats the binaries.
		target_link_options(${target} PRIVATE
			/LTCG /OPT:REF /OPT:ICF /DEBUG /INCREMENTAL:NO /PDBALTPATH:${target}.pdb /Brepro /machine:X86 /safeseh:no
			/MANIFEST:NO /map:$<TARGET_FILE_DIR:${target}>/${target}.map)
	endif()
endfunction()
