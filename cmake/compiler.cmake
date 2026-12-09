# Compiler and linker settings shared by the engine and the renderer. Include after project().
#
# MSVC (x86): the release flags of the engine and the renderer, and nothing else. CMake's own defaults (/MD, /Ob2, /RTC1,
# /EHsc, /DWIN32 /D_WINDOWS, /machine, /INCREMENTAL, the default libraries, the embedded manifest) are cleared here, so
# a CMake build gives the same binaries as the makefile build did.
#   kp_target_flags(<target> <output name>): compile and link flags for one exe or DLL; the PDB and the map file go
#   beside the binary, and the binary names its PDB without a path.

if(MSVC)
	# no configuration-specific flags: the flags below are the whole set, whatever CMAKE_BUILD_TYPE says
	foreach(_lang C CXX RC)
		set(CMAKE_${_lang}_FLAGS "")
		foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
			set(CMAKE_${_lang}_FLAGS_${_cfg} "")
		endforeach()
		set(CMAKE_${_lang}_STANDARD_LIBRARIES "")
	endforeach()
	foreach(_kind EXE SHARED MODULE STATIC)
		set(CMAKE_${_kind}_LINKER_FLAGS "")
		foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
			set(CMAKE_${_kind}_LINKER_FLAGS_${_cfg} "")
		endforeach()
	endforeach()
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")        # /MT
	set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "Embedded")    # /Z7: debug information in the objects, no compile PDB
	# link.exe run directly, with the makefile build's arguments: CMake's default wraps it in "cmake -E vs_link_exe", which
	# hides the linker's warnings (link-time code generation reports some) and adds /implib and /version
	# The PDB is deleted before each link: link.exe updates an existing one, and the binary then differs from a clean build's.
	set(CMAKE_C_LINK_EXECUTABLE
		"<CMAKE_COMMAND> -E rm -f <TARGET_PDB>"
		"<CMAKE_LINKER> /nologo <OBJECTS> ${CMAKE_START_TEMP_FILE}/out:<TARGET> /pdb:<TARGET_PDB> <LINK_FLAGS> <LINK_LIBRARIES>${CMAKE_END_TEMP_FILE}")
	# the same for a DLL; the import library and the export file go beside it, as when link.exe names them itself
	set(CMAKE_C_CREATE_SHARED_LIBRARY
		"<CMAKE_COMMAND> -E rm -f <TARGET_PDB>"
		"<CMAKE_LINKER> /nologo /dll <OBJECTS> ${CMAKE_START_TEMP_FILE}/out:<TARGET> /implib:<TARGET_IMPLIB> /pdb:<TARGET_PDB> <LINK_FLAGS> <LINK_LIBRARIES>${CMAKE_END_TEMP_FILE}")
	# objects named like the makefile build's (cl_main.obj, not cl_main.c.obj), which the map file and the PDB record
	foreach(_lang C CXX RC)
		set(CMAKE_${_lang}_OUTPUT_EXTENSION_REPLACE 1)
	endforeach()
endif()

function(kp_target_flags target name)
	if(MSVC)
		target_compile_options(${target} PRIVATE
			$<$<COMPILE_LANGUAGE:C,CXX>:/O2 /Oi /GL /GS- /arch:SSE2 /fp:precise /Brepro>)
		target_compile_definitions(${target} PRIVATE
			$<$<COMPILE_LANGUAGE:C,CXX>:NDEBUG WIN32 _WINDOWS _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE>)
		# /Brepro: a rebuild of the same commit with the same compiler gives the same binary and a matching PDB.
		# /MANIFEST:NO: the makefile builds carried no manifest, and an embedded one changes how Windows treats them.
		target_link_options(${target} PRIVATE
			/LTCG /OPT:REF /OPT:ICF /DEBUG /INCREMENTAL:NO /PDBALTPATH:${name}.pdb /Brepro /machine:X86 /safeseh:no
			/MANIFEST:NO /map:$<TARGET_FILE_DIR:${target}>/${name}.map)
		set_target_properties(${target} PROPERTIES
			OUTPUT_NAME ${name}
			PDB_NAME ${name})
	endif()
endfunction()
