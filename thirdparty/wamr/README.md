# WAMR, the WebAssembly Micro Runtime

The runtime the movement modules run in (`qcommon/movecode_wamr.c`), built into the engine by `cmake/wamr.cmake`.

- Version: WAMR 2.4.6, release tag `WAMR-2.4.6`, commit 0fa421193212b3fb45c7f59ec53662cc2851fcc7, from
  https://github.com/bytecodealliance/wasm-micro-runtime/archive/refs/tags/WAMR-2.4.6.tar.gz (SHA-256
  6a8de3f74671a72698b4bd61a96c1ce8966db077b2adad7b720757cfd9caff62).
- Licence: Apache-2.0 with the LLVM exception (`LICENSE`); `ATTRIBUTIONS.md` is the release's list of the code it
  reuses from other projects. Both are copied unchanged.

## What is here

Only the files the build compiles or includes, at their paths in the release and unchanged: the fast interpreter, its
loader and the shared runtime (`core/iwasm/common`, `core/iwasm/interpreter`, `core/iwasm/include`), the memory
allocator (`core/shared/mem-alloc`), the utilities (`core/shared/utils`), and the Windows and Linux platform files
(`core/shared/platform`). `core/iwasm/aot/aot_runtime.h` and `core/iwasm/compilation/aot.h` are here because the
runtime's sources include them, though AOT is off.

Left out: the classic interpreter, the AOT runtime and compiler, both JITs, WASI and the libc wrappers, threads and
shared memory support, the debugger, the other platforms, WAMR's own build scripts, samples, tests, tools and
documentation. `cmake/wamr.cmake` lists the sources compiled and the features switched off.

## Updating

1. Unpack the new release over this folder, so that every file here is replaced by the release's.
2. Build the presets win32-release, win64, linux-gcc and linux-clang with `-DKP_BUILD_TESTS=ON`. Correct the source
   list in `cmake/wamr.cmake` if the release moved or added a source file.
3. Keep only the files the builds read: the sources `cmake/wamr.cmake` names and the headers they include (on Ninja,
   `ninja -C build/<preset> -t deps` lists them per object), with `LICENSE` and `ATTRIBUTIONS.md` (a `NOTICE` file too,
   if the release has one) and this README. Delete the rest.
4. Change the version above, the line in `CREDITS.md`, and run the movement module tests (`tests/README.md`).

WAMR's own files are never edited here: a fix goes to WAMR, and comes in with its next release.
