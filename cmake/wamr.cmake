# The WebAssembly runtime the movement modules run in (qcommon/movecode_wamr.c): WAMR 2.4.6, the WebAssembly Micro
# Runtime of the Bytecode Alliance, release tag WAMR-2.4.6, commit 0fa421193212b3fb45c7f59ec53662cc2851fcc7, from the
# archive WAMR-2.4.6.tar.gz (SHA-256 6a8de3f74671a72698b4bd61a96c1ce8966db077b2adad7b720757cfd9caff62), its files
# untouched. Apache-2.0 with the LLVM exception (its LICENSE ships beside the engine as WAMR-LICENSE.txt).
#
# KP_WAMR_DIR is the runtime's source folder (the archive's top folder); by default thirdparty/wamr in this source tree.
# Only the fast interpreter is built: no AOT, no JIT, no WASI, no libc wrappers, no threads, no SIMD, no reference types,
# no tail calls, no bulk memory, no instruction metering, software bounds checks, and the C version of invokeNative (no
# assembler). The source list below names the files that configuration compiles, by their paths in the archive. WAMR's
# own build scripts are not used: the project's compiler flags apply to the runtime as to the rest of the engine.
#   kp_wamr                        an OBJECT library: link it into a program (target_link_libraries) for the runtime
#   kp_wamr_include(<source>...)   the sources of the calling folder that include the runtime's API (wasm_export.h)
# Include after cmake/compiler.cmake (KP_SANITIZE); this file reads nothing else of this project's build, so another
# project can include it.

set(KP_WAMR_DIR "${CMAKE_CURRENT_LIST_DIR}/../thirdparty/wamr" CACHE PATH "WAMR 2.4.6's source (the release archive's top folder)")
if(NOT EXISTS "${KP_WAMR_DIR}/core/iwasm/include/wasm_export.h")
	message(FATAL_ERROR "KP_WAMR_DIR: no WAMR source in ${KP_WAMR_DIR} (core/iwasm/include/wasm_export.h). Unpack WAMR "
		"2.4.6's release archive (WAMR-2.4.6.tar.gz, from the wasm-micro-runtime project's releases) and configure with "
		"-DKP_WAMR_DIR=<its top folder>.")
endif()

set(_kp_wamr_core
	core/iwasm/common/arch/invokeNative_general.c core/iwasm/common/wasm_blocking_op.c core/iwasm/common/wasm_c_api.c
	core/iwasm/common/wasm_exec_env.c core/iwasm/common/wasm_loader_common.c core/iwasm/common/wasm_memory.c
	core/iwasm/common/wasm_native.c core/iwasm/common/wasm_runtime_common.c core/iwasm/common/wasm_shared_memory.c
	core/iwasm/interpreter/wasm_interp_fast.c core/iwasm/interpreter/wasm_loader.c core/iwasm/interpreter/wasm_runtime.c
	core/shared/mem-alloc/ems/ems_alloc.c core/shared/mem-alloc/ems/ems_gc.c core/shared/mem-alloc/ems/ems_hmu.c
	core/shared/mem-alloc/ems/ems_kfc.c core/shared/mem-alloc/mem_alloc.c
	core/shared/utils/bh_assert.c core/shared/utils/bh_bitmap.c core/shared/utils/bh_common.c core/shared/utils/bh_hashmap.c
	core/shared/utils/bh_leb128.c core/shared/utils/bh_list.c core/shared/utils/bh_log.c core/shared/utils/bh_queue.c
	core/shared/utils/bh_vector.c core/shared/utils/runtime_timer.c)
if(WIN32)
	set(_kp_wamr_platform windows)
	set(_kp_wamr_platform_sources
		core/shared/platform/windows/platform_init.c core/shared/platform/windows/win_clock.c
		core/shared/platform/windows/win_malloc.c core/shared/platform/windows/win_memmap.c
		core/shared/platform/windows/win_socket.c core/shared/platform/windows/win_thread.c
		core/shared/platform/windows/win_time.c core/shared/platform/windows/win_util.c
		core/shared/platform/common/memory/mremap.c)
	set(_kp_wamr_platform_defs BH_PLATFORM_WINDOWS HAVE_STRUCT_TIMESPEC _WINSOCK_DEPRECATED_NO_WARNINGS)
else()
	# glibc has mremap
	set(_kp_wamr_platform linux)
	set(_kp_wamr_platform_sources
		core/shared/platform/linux/platform_init.c core/shared/platform/common/posix/posix_blocking_op.c
		core/shared/platform/common/posix/posix_malloc.c core/shared/platform/common/posix/posix_memmap.c
		core/shared/platform/common/posix/posix_sleep.c core/shared/platform/common/posix/posix_thread.c
		core/shared/platform/common/posix/posix_time.c)
	set(_kp_wamr_platform_defs BH_PLATFORM_LINUX WASM_HAVE_MREMAP=1 _GNU_SOURCE)
endif()
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
	set(_kp_wamr_target BUILD_TARGET_X86_64)
else()
	set(_kp_wamr_target BUILD_TARGET_X86_32)
endif()

set(_kp_wamr_sources ${_kp_wamr_core} ${_kp_wamr_platform_sources})
list(TRANSFORM _kp_wamr_sources PREPEND "${KP_WAMR_DIR}/")
add_library(kp_wamr OBJECT ${_kp_wamr_sources})
target_include_directories(kp_wamr PRIVATE
	"${KP_WAMR_DIR}/core/iwasm/interpreter" "${KP_WAMR_DIR}/core/iwasm/include" "${KP_WAMR_DIR}/core/iwasm/common"
	"${KP_WAMR_DIR}/core/shared/platform/${_kp_wamr_platform}" "${KP_WAMR_DIR}/core/shared/platform/include"
	"${KP_WAMR_DIR}/core/shared/mem-alloc" "${KP_WAMR_DIR}/core/shared/utils")
# The features a module can use are set here, also where the runtime's own default is already off, so that the sandbox's
# feature set is stated in this file and survives a version change: no libc wrappers, WASI, threads, SIMD, reference
# types, tail calls or bulk memory.
# MODULE_INST_CONTEXT: without it the instance's common extra record has no member in this configuration, which MSVC's
# C compiler refuses; it only adds the embedder's context slots. Set on every platform, for one runtime everywhere.
# The two HW_BOUND_CHECK switches are required, not a choice of speed: the bridge abandons a call left by longjmp and
# makes a new instance (qcommon/movecode.c), which is sound only while the runtime keeps no per-thread record of the
# running call and installs no fault handler of its own beside the engine's (unit.movecode's run_abandoned).
# HOST_SOCKET_INIT: the runtime starts nothing of the platform's sockets (on Windows, no WSAStartup); a module can reach
# no socket call.
# The two API macros are empty: the runtime is linked into the program, and nothing of it is exported.
target_compile_definitions(kp_wamr PRIVATE ${_kp_wamr_target} ${_kp_wamr_platform_defs}
	BH_MALLOC=wasm_runtime_malloc BH_FREE=wasm_runtime_free
	WASM_ENABLE_INTERP=1 WASM_ENABLE_FAST_INTERP=1 WASM_ENABLE_INSTRUCTION_METERING=0 WASM_ENABLE_MINI_LOADER=0
	WASM_ENABLE_LIBC_BUILTIN=0 WASM_ENABLE_LIBC_WASI=0 WASM_ENABLE_THREAD_MGR=0 WASM_ENABLE_SIMD=0 WASM_ENABLE_REF_TYPES=0
	WASM_ENABLE_TAIL_CALL=0 WASM_ENABLE_MULTI_MODULE=0 WASM_ENABLE_SHARED_MEMORY=0 WASM_ENABLE_BULK_MEMORY=0
	WASM_ENABLE_EXTENDED_CONST_EXPR=0 WASM_ENABLE_SHRUNK_MEMORY=0 WASM_ENABLE_QUICK_AOT_ENTRY=0 WASM_ENABLE_AOT_INTRINSICS=0
	WASM_ENABLE_MODULE_INST_CONTEXT=1 WASM_DISABLE_HW_BOUND_CHECK=1 WASM_DISABLE_STACK_HW_BOUND_CHECK=1
	WASM_DISABLE_WAKEUP_BLOCKING_OP=0 WASM_ENABLE_HOST_SOCKET_INIT=1
	WASM_RUNTIME_API_EXTERN= WASM_API_EXTERN=)
if(MSVC)
	# the runtime's headers mark its allocator (wasm_runtime_malloc, wasm_runtime_free) for import from a DLL whenever
	# _MSC_BUILD is defined, or for export when it builds that DLL; linked into the program, it is neither
	target_compile_options(kp_wamr PRIVATE /U_MSC_BUILD)
endif()
# the sanitizers' alignment check is off for the runtime alone, never for the engine's files: the runtime reads its
# translated code, its operand stack and the module's memory at any alignment, which x86 and x86-64 allow (each access is
# one scalar load or store, bounds-checked first). A port to a CPU that needs aligned access would build the runtime with
# WASM_CPU_SUPPORTS_UNALIGNED_ADDR_ACCESS=0; that switch alone does not clear these reports
if(KP_SANITIZE)
	target_compile_options(kp_wamr PRIVATE -fno-sanitize=alignment)
endif()
# AddressSanitizer's fake stack is off for the runtime alone: the runtime checks the native stack left by comparing the
# address of a local with the thread's stack, and a local on the fake stack (use-after-return detection) is not on it
if(KP_SANITIZE AND "${CMAKE_C_FLAGS}" MATCHES "-fsanitize=[a-z,]*address")
	if(CMAKE_C_COMPILER_ID MATCHES "Clang")
		target_compile_options(kp_wamr PRIVATE -fsanitize-address-use-after-return=never)
	else()
		target_compile_options(kp_wamr PRIVATE --param=asan-use-after-return=0)
	endif()
endif()
if(WIN32)
	# win_clock.c calls NtQueryTimerResolution; win_socket.c's functions are compiled, though nothing starts them
	target_link_libraries(kp_wamr INTERFACE ntdll ws2_32)
else()
	find_package(Threads REQUIRED)
	target_link_libraries(kp_wamr INTERFACE Threads::Threads m)
endif()

# the runtime's API for the sources named (of the calling folder): its include folder, and its export macro empty
function(kp_wamr_include)
	set_source_files_properties(${ARGN} PROPERTIES
		INCLUDE_DIRECTORIES "${KP_WAMR_DIR}/core/iwasm/include"
		COMPILE_DEFINITIONS "WASM_RUNTIME_API_EXTERN=")
endfunction()
