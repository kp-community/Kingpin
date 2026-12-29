# Downstream modules: code of another project built into the engine and the renderer without editing their files.
#
# The build input KP_DOWNSTREAM_DIRS is a list of outside folders (relative entries are relative to this source
# folder), read in order; empty by default, and then nothing below adds a file or makes a call. Each folder holds a
# build file, kp-downstream.cmake, that calls kp_downstream_module() once:
#
#   kp_downstream_module(<name>                  lower case, digits and _; unique across the folders
#       ENGINE          <file>...               the module's files in the engine
#       ENGINE_CALLS    <identifier>            a const kpmodule_t in those files (qcommon/kpmodule.h)
#       RENDERER        <file>...               the module's files in the renderer
#       RENDERER_CALLS  <identifier>            a const refmodule_t in those files
#       INCLUDE_DIRS    <folder>...             for the module's own files only; may lie outside the folder
#       DEFINITIONS     <name[=value]>...       for the module's own files only
#       LIBRARIES       <library>...            linked into each program the module has files in
#       ENGINE_INCLUDE_DIRS, ENGINE_DEFINITIONS, ENGINE_LIBRARIES, RENDERER_INCLUDE_DIRS, RENDERER_DEFINITIONS,
#       RENDERER_LIBRARIES                      the same for one program only, after those for both
#       DEFAULTS        <file>.cfg)             its defaults file: run after default.cfg, before config.cfg
#
# One build file may also call kp_downstream_identity() (a second is refused):
#
#   kp_downstream_identity(
#       NAME            <text>                  the product name (required)
#       ICON            <file>.ico              the programs' icon (Windows)
#       WINDOW_TITLE    <text>                  the game window's title; the name when not given
#       VERSION_SUFFIX  <text>                  up to 24 characters, after the release where it is shown
#       FILE_TAG        <tag>)                  up to 8 lower-case letters and digits, in place of "kpc" in the
#                                               file names of the programs and of the SDL3 library
#
# The build input, the build file's name and kp_downstream_module and kp_downstream_identity are source-stable (KP-RFC
# 0001, section 8.1); the other functions here are internal to this project's build.
#
# File and folder paths are relative to the module's folder. Files and the icon lie inside it; include folders may lie
# anywhere (a library's headers), and must exist. A module's files are compiled as the program's own
# (its definitions and include folders, with this source folder added for "qcommon/kpmodule.h"), and its own
# INCLUDE_DIRS, DEFINITIONS and LIBRARIES reach only its files. The build generates, for each program, the list of
# the modules' calls in the order of the build input: kp_modules.h (engine, KP_ENGINE_MODULE_LIST) and ref_modules.h
# (renderer, REF_MODULE_LIST), read by qcommon/kpmodule.c and ref_gl/gl_module.c.
#
# Used by CMakeLists.txt (kp_downstream_read, then kp_downstream_program for kingpin), ref_gl/CMakeLists.txt
# (kp_downstream_program for ref_gl), tests/host/CMakeLists.txt and tests/loaders/CMakeLists.txt (kp_downstream_link for
# the test host and the loader tests' renderer, which compile the programs' sources again). The
# reading and checking also run under cmake -P (the tests of the checks), with no targets.

set(KP_DOWNSTREAM_DIRS "" CACHE STRING
	"Outside folders with downstream modules, each with a kp-downstream.cmake (a list; relative to the source folder)")

set(_kp_dm_build_file "kp-downstream.cmake")

# the program target, its list header and the list macro, by part
set(_kp_dm_ENGINE_target kingpin)
set(_kp_dm_ENGINE_type kpmodule_t)
set(_kp_dm_ENGINE_macro KP_ENGINE_MODULE_LIST)
set(_kp_dm_RENDERER_target ref_gl)
set(_kp_dm_RENDERER_type refmodule_t)
set(_kp_dm_RENDERER_macro REF_MODULE_LIST)

# an error in a build file: the folder and the reason
function(_kp_dm_fail)
	get_property(_dir GLOBAL PROPERTY KP_DM_CURRENT_DIR)
	list(JOIN ARGN "" _msg)
	message(FATAL_ERROR "Downstream folder ${_dir}: ${_msg}")
endfunction()

# <out>: the files <paths>, made absolute against the module's folder and required to exist inside it
function(_kp_dm_paths out what)
	get_property(_dir GLOBAL PROPERTY KP_DM_CURRENT_DIR)
	set(_abs)
	foreach(_p IN LISTS ARGN)
		cmake_path(ABSOLUTE_PATH _p BASE_DIRECTORY "${_dir}" NORMALIZE OUTPUT_VARIABLE _a)
		cmake_path(IS_PREFIX _dir "${_a}" NORMALIZE _inside)
		if(NOT _inside)
			_kp_dm_fail("${what} ${_p} is outside the folder")
		endif()
		if(NOT EXISTS "${_a}")
			_kp_dm_fail("${what} ${_p} does not exist")
		endif()
		list(APPEND _abs "${_a}")
	endforeach()
	set(${out} "${_abs}" PARENT_SCOPE)
endfunction()

# the absolute paths of include folders, relative to the module's folder; each must be a folder, anywhere
function(_kp_dm_folders out)
	get_property(_dir GLOBAL PROPERTY KP_DM_CURRENT_DIR)
	set(_abs)
	foreach(_p IN LISTS ARGN)
		cmake_path(ABSOLUTE_PATH _p BASE_DIRECTORY "${_dir}" NORMALIZE OUTPUT_VARIABLE _a)
		if(NOT IS_DIRECTORY "${_a}")
			_kp_dm_fail("include folder ${_p} is not a folder")
		endif()
		list(APPEND _abs "${_a}")
	endforeach()
	set(${out} "${_abs}" PARENT_SCOPE)
endfunction()

# one part of a module: its files and its calls
function(_kp_dm_part name part sources calls)
	if(NOT calls STREQUAL "" AND sources STREQUAL "")
		_kp_dm_fail("${part}_CALLS without ${part} files")
	endif()
	if(NOT calls STREQUAL "" AND NOT calls MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
		_kp_dm_fail("${part}_CALLS ${calls} is not a C identifier")
	endif()
	_kp_dm_paths(_files "${part} file" ${sources})
	set_property(GLOBAL PROPERTY KP_DM_${name}_${part} "${_files}")
	set_property(GLOBAL PROPERTY KP_DM_${name}_${part}_CALLS "${calls}")
endfunction()

function(kp_downstream_module name)
	set(_lists ENGINE RENDERER INCLUDE_DIRS DEFINITIONS LIBRARIES ENGINE_INCLUDE_DIRS ENGINE_DEFINITIONS ENGINE_LIBRARIES
		RENDERER_INCLUDE_DIRS RENDERER_DEFINITIONS RENDERER_LIBRARIES)
	cmake_parse_arguments(PARSE_ARGV 1 _a "" "ENGINE_CALLS;RENDERER_CALLS;DEFAULTS" "${_lists}")
	get_property(_count GLOBAL PROPERTY KP_DM_CURRENT_COUNT)
	get_property(_names GLOBAL PROPERTY KP_DM_NAMES)
	if(_count)
		_kp_dm_fail("${_kp_dm_build_file} calls kp_downstream_module more than once")
	endif()
	if(_a_UNPARSED_ARGUMENTS)
		_kp_dm_fail("kp_downstream_module: unknown arguments ${_a_UNPARSED_ARGUMENTS}")
	endif()
	if(NOT name MATCHES "^[a-z][a-z0-9_]*$")
		_kp_dm_fail("module name \"${name}\": lower-case letters, digits and _, starting with a letter")
	endif()
	if(name IN_LIST _names)
		_kp_dm_fail("module name ${name} is already used by another folder")
	endif()
	_kp_dm_part(${name} ENGINE "${_a_ENGINE}" "${_a_ENGINE_CALLS}")
	_kp_dm_part(${name} RENDERER "${_a_RENDERER}" "${_a_RENDERER_CALLS}")
	# each program's include folders, definitions and libraries: those for both, then its own
	foreach(_part ENGINE RENDERER)
		_kp_dm_folders(_inc ${_a_INCLUDE_DIRS} ${_a_${_part}_INCLUDE_DIRS})
		set_property(GLOBAL PROPERTY KP_DM_${name}_${_part}_INCLUDE_DIRS "${_inc}")
		set_property(GLOBAL PROPERTY KP_DM_${name}_${_part}_DEFINITIONS "${_a_DEFINITIONS};${_a_${_part}_DEFINITIONS}")
		set_property(GLOBAL PROPERTY KP_DM_${name}_${_part}_LIBRARIES "${_a_LIBRARIES};${_a_${_part}_LIBRARIES}")
	endforeach()
	_kp_dm_defaults("${_a_DEFAULTS}")
	set_property(GLOBAL PROPERTY KP_DM_${name}_DEFAULTS "${_a_DEFAULTS}")
	set_property(GLOBAL APPEND PROPERTY KP_DM_NAMES ${name})
	set_property(GLOBAL PROPERTY KP_DM_CURRENT_COUNT 1)
endfunction()

# a defaults file's name: a bare .cfg name found in the game folders, not one of upstream's own configuration files
function(_kp_dm_defaults file)
	if(file STREQUAL "")
		return()
	endif()
	if(NOT file MATCHES "^[A-Za-z0-9_][A-Za-z0-9_.-]*[.]cfg$")
		_kp_dm_fail("DEFAULTS ${file}: a file name ending in .cfg, of letters, digits, _, . and -, with no folder")
	endif()
	string(TOLOWER "${file}" _lower)
	if(_lower STREQUAL "default.cfg" OR _lower STREQUAL "config.cfg" OR _lower STREQUAL "autoexec.cfg")
		_kp_dm_fail("DEFAULTS ${file} is one of upstream's own configuration files")
	endif()
endfunction()

# <value> of identity field <field>, as it goes into C and resource strings (written with file(CONFIGURE), which
# replaces @...@): printable ASCII without ", \ or @, at most <max> characters
function(_kp_dm_text field value max)
	string(LENGTH "${value}" _len)
	if(_len GREATER max)
		_kp_dm_fail("${field} is longer than ${max} characters")
	endif()
	if(NOT value MATCHES "^[ -~]*$" OR value MATCHES "[\"\\\\@]")
		_kp_dm_fail("${field} \"${value}\": printable ASCII only, without \", \\ or @")
	endif()
endfunction()

function(kp_downstream_identity)
	cmake_parse_arguments(PARSE_ARGV 0 _a "" "NAME;ICON;WINDOW_TITLE;VERSION_SUFFIX;FILE_TAG" "")
	get_property(_set GLOBAL PROPERTY KP_DM_ID_DIR SET)
	if(_set)
		get_property(_other GLOBAL PROPERTY KP_DM_ID_DIR)
		_kp_dm_fail("a second identity block, after the one in ${_other}: a build has at most one")
	endif()
	if(_a_UNPARSED_ARGUMENTS)
		_kp_dm_fail("kp_downstream_identity: unknown arguments ${_a_UNPARSED_ARGUMENTS}")
	endif()
	if("${_a_NAME}" STREQUAL "")
		_kp_dm_fail("kp_downstream_identity needs a NAME")
	endif()
	if("${_a_WINDOW_TITLE}" STREQUAL "")
		set(_a_WINDOW_TITLE "${_a_NAME}")
	endif()
	_kp_dm_text(NAME "${_a_NAME}" 63)
	_kp_dm_text(WINDOW_TITLE "${_a_WINDOW_TITLE}" 63)
	_kp_dm_text(VERSION_SUFFIX "${_a_VERSION_SUFFIX}" 24)
	if(NOT "${_a_FILE_TAG}" STREQUAL "")
		if(NOT _a_FILE_TAG MATCHES "^[a-z0-9]+$" OR _a_FILE_TAG MATCHES "^.........")
			_kp_dm_fail("FILE_TAG ${_a_FILE_TAG}: 1 to 8 lower-case letters and digits")
		endif()
		if(_a_FILE_TAG STREQUAL "kpc")
			_kp_dm_fail("FILE_TAG kpc is upstream's own")
		endif()
	endif()
	set(_icon "")
	if(_a_ICON)
		if(NOT _a_ICON MATCHES "[.][iI][cC][oO]$")
			_kp_dm_fail("ICON ${_a_ICON} is not an .ico file")
		endif()
		_kp_dm_paths(_icon "ICON" "${_a_ICON}")
		_kp_dm_text(ICON "${_icon}" 260)
	endif()
	get_property(_dir GLOBAL PROPERTY KP_DM_CURRENT_DIR)
	set_property(GLOBAL PROPERTY KP_DM_ID_DIR "${_dir}")
	foreach(_f NAME WINDOW_TITLE VERSION_SUFFIX FILE_TAG)
		set_property(GLOBAL PROPERTY KP_DM_ID_${_f} "${_a_${_f}}")
	endforeach()
	set_property(GLOBAL PROPERTY KP_DM_ID_ICON "${_icon}")
endfunction()

# <out>: the identity block's file tag, or upstream's own ("kpc"), for the programs' file names (CMakeLists.txt)
function(kp_downstream_file_tag out)
	get_property(_tag GLOBAL PROPERTY KP_DM_ID_FILE_TAG)
	if("${_tag}" STREQUAL "")
		set(_tag kpc)
	endif()
	set(${out} ${_tag} PARENT_SCOPE)
endfunction()

# Writes the identity block to <header> (kp_identity.h, read through qcommon/kpidentity.h): a comment alone when no
# folder gives one. The icon, when there is one, becomes a dependency of <rc>, the engine's resource script.
function(kp_downstream_identity_header header rc)
	set(_text "// generated by the build from KP_DOWNSTREAM_DIRS (cmake/downstream.cmake): do not edit\n")
	get_property(_dir GLOBAL PROPERTY KP_DM_ID_DIR)
	if(_dir)
		foreach(_f NAME WINDOW_TITLE VERSION_SUFFIX ICON)
			get_property(_v GLOBAL PROPERTY KP_DM_ID_${_f})
			if(NOT "${_v}" STREQUAL "")
				string(APPEND _text "#define KP_ID_${_f}\t\"${_v}\"\n")
			endif()
		endforeach()
		get_property(_icon GLOBAL PROPERTY KP_DM_ID_ICON)
		if(_icon)
			set_source_files_properties("${rc}" PROPERTIES OBJECT_DEPENDS "${_icon}")
		endif()
		message(STATUS "Downstream identity: ${_dir}")
	endif()
	_kp_dm_write("${header}" "${_text}")
endfunction()

# the build file runs in this function's scope: the variables it sets stay here
function(_kp_dm_include file)
	include("${file}")
endfunction()

# Reads every folder of KP_DOWNSTREAM_DIRS (relative to <base>, default the project's source folder) in order.
function(kp_downstream_read)
	set(_base "${PROJECT_SOURCE_DIR}")
	if(ARGC GREATER 0)
		set(_base "${ARGV0}")
	endif()
	set_property(GLOBAL PROPERTY KP_DM_NAMES "")
	foreach(_d IN LISTS KP_DOWNSTREAM_DIRS)
		cmake_path(ABSOLUTE_PATH _d BASE_DIRECTORY "${_base}" NORMALIZE OUTPUT_VARIABLE _dir)
		string(REGEX REPLACE "/$" "" _dir "${_dir}")
		set_property(GLOBAL PROPERTY KP_DM_CURRENT_DIR "${_dir}")
		set_property(GLOBAL PROPERTY KP_DM_CURRENT_COUNT 0)
		if(NOT IS_DIRECTORY "${_dir}")
			_kp_dm_fail("not a folder")
		endif()
		if(NOT EXISTS "${_dir}/${_kp_dm_build_file}")
			_kp_dm_fail("no ${_kp_dm_build_file}")
		endif()
		_kp_dm_include("${_dir}/${_kp_dm_build_file}")
		get_property(_count GLOBAL PROPERTY KP_DM_CURRENT_COUNT)
		if(NOT _count)
			_kp_dm_fail("${_kp_dm_build_file} does not call kp_downstream_module")
		endif()
		get_property(_names GLOBAL PROPERTY KP_DM_NAMES)
		list(GET _names -1 _name)
		message(STATUS "Downstream module ${_name}: ${_dir}")
	endforeach()
endfunction()

# writes <text> to <file>, as buildid.cmake does: CRLF on Windows (the PDB records a header's checksum), and an
# unchanged file is left untouched
function(_kp_dm_write file text)
	set(_style UNIX)
	if(CMAKE_HOST_WIN32)
		set(_style CRLF)
	endif()
	file(CONFIGURE OUTPUT "${file}" CONTENT "${text}" @ONLY NEWLINE_STYLE ${_style})
endfunction()

# <part>'s object library for module <name>, made once: compiled as the program's own files, with the module's own
# include folders and definitions on it alone
function(_kp_dm_objects name part out)
	set(_lib kpdm_${name}_${part})
	string(TOLOWER "${_lib}" _lib)
	if(NOT TARGET ${_lib})
		set(_prog ${_kp_dm_${part}_target})
		get_property(_files GLOBAL PROPERTY KP_DM_${name}_${part})
		get_property(_inc GLOBAL PROPERTY KP_DM_${name}_${part}_INCLUDE_DIRS)
		get_property(_defs GLOBAL PROPERTY KP_DM_${name}_${part}_DEFINITIONS)
		get_property(_libs GLOBAL PROPERTY KP_DM_${name}_${part}_LIBRARIES)
		add_library(${_lib} OBJECT ${_files})
		target_compile_definitions(${_lib} PRIVATE "$<TARGET_PROPERTY:${_prog},COMPILE_DEFINITIONS>" ${_defs})
		target_include_directories(${_lib} PRIVATE "$<TARGET_PROPERTY:${_prog},INCLUDE_DIRECTORIES>" "${PROJECT_SOURCE_DIR}"
			${_inc})
		target_link_libraries(${_lib} PRIVATE ${_libs})
		if(part STREQUAL "ENGINE")
			add_dependencies(${_lib} kp_buildid)
			set_target_properties(${_lib} PROPERTIES C_VISIBILITY_PRESET hidden)
		else()
			add_dependencies(${_lib} ref_buildid)
			set_target_properties(${_lib} PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
		endif()
	endif()
	set(${out} ${_lib} PARENT_SCOPE)
endfunction()

# Adds the <part> (ENGINE or RENDERER) files of every module to <target>, with the modules' libraries.
function(kp_downstream_link target part)
	get_property(_names GLOBAL PROPERTY KP_DM_NAMES)
	foreach(_name IN LISTS _names)
		get_property(_files GLOBAL PROPERTY KP_DM_${_name}_${part})
		if(_files)
			_kp_dm_objects(${_name} ${part} _lib)
			get_property(_libs GLOBAL PROPERTY KP_DM_${_name}_${part}_LIBRARIES)
			# link items, not sources: the program's SOURCES stay its own files (tests/loaders compiles ref_gl's again)
			target_link_libraries(${target} PRIVATE "$<TARGET_OBJECTS:${_lib}>")
			foreach(_l IN LISTS _libs)
				target_link_libraries(${target} PRIVATE "$<LINK_ONLY:${_l}>")
			endforeach()
		endif()
	endforeach()
endfunction()

# For a test host that compiles the <part> program's sources again (tests/host's kphost, tests/loaders' kploader): the
# modules' files when the build has the example downstream (tests/downstream), whose files use only what the test hosts
# have; with any other modules, none, and the host is built with KP_NO_DOWNSTREAM_MODULES (no list of calls), so a real
# downstream's files need not link into the test hosts.
function(kp_downstream_test_host target part)
	get_property(_names GLOBAL PROPERTY KP_DM_NAMES)
	if(_names STREQUAL "" OR _names STREQUAL "example;example_second")
		kp_downstream_link(${target} ${part})
	else()
		target_compile_definitions(${target} PRIVATE KP_NO_DOWNSTREAM_MODULES)
	endif()
endfunction()

# For the program of <part> (ENGINE: kingpin, RENDERER: ref_gl): writes its list of calls to <header> and adds the
# modules' files to it.
function(kp_downstream_program part header)
	set(_decl "")
	set(_list "")
	get_property(_names GLOBAL PROPERTY KP_DM_NAMES)
	foreach(_name IN LISTS _names)
		get_property(_calls GLOBAL PROPERTY KP_DM_${_name}_${part}_CALLS)
		if(NOT _calls STREQUAL "")
			string(APPEND _decl "extern const ${_kp_dm_${part}_type}\t${_calls};\t// module ${_name}\n")
			string(APPEND _list " &${_calls},")
		endif()
	endforeach()
	string(CONCAT _text
		"// generated by the build from KP_DOWNSTREAM_DIRS (cmake/downstream.cmake): do not edit\n"
		"${_decl}"
		"#define ${_kp_dm_${part}_macro}${_list}\n")
	if(part STREQUAL "ENGINE")
		# the modules' defaults files, in list order (Qcommon_Init runs them)
		set(_files "")
		foreach(_name IN LISTS _names)
			get_property(_def GLOBAL PROPERTY KP_DM_${_name}_DEFAULTS)
			if(NOT _def STREQUAL "")
				string(APPEND _files " \"${_def}\",")
			endif()
		endforeach()
		string(APPEND _text "#define KP_ENGINE_MODULE_DEFAULTS${_files}\n")
	endif()
	_kp_dm_write("${header}" "${_text}")
	kp_downstream_link(${_kp_dm_${part}_target} ${part})
endfunction()
