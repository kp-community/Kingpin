# The test movement module

The movement modules' tests (`tests/unit/test_movecode_tape.c`, `tests/host/movelocal.py`) run one module, built from
the sources in this folder:

| File | What |
|---|---|
| `move.c` | the module's entry points: `kp_io_offset` and `kp_move`, which fills a `pmove_t` from the input record of `qcommon/kpmovecode.h`, runs `PM_Step` and writes the output record; the world's two functions are the module's two imports |
| `kmath.c` | the module's own sin, cos and atan2 (derived from fdlibm, whose notice is in the file) and the memory functions the compiler calls: the module uses no host library |
| `sysinc/` | declarations of the C library functions `pmove.c` and `game/q_shared.c` name, so they compile for a target that has no C library |
| `build.py` | builds the module and writes `move_wasm.h` |
| `move_wasm.h` | the built module as a C header: `move_wasm` (its bytes), `MOVE_WASM_LENGTH` and `MOVE_WASM_SHA256`; its first comment says which sources and which clang and wasm-ld made it, and the SHA-256 of its sources and switches |
| `modfile.py` | gives a Python test the module's bytes from the header (checked against its length and SHA-256) |

The module is the engine's own `qcommon/pmove.c` and `game/q_shared.c` (the linker keeps the few functions `pmove.c`
calls) compiled to WebAssembly, so it moves a player as `Pmove` does, and so is GPL v2 or later, as the engine is; `kmath.c` carries
fdlibm's notice.

It is committed as a C header so that every compiler's test gets the same bytes. After a change to `move.c`, `kmath.c`,
`qcommon/pmove.c`, `game/q_shared.c`, `qcommon/kpmovecode.h` or `sysinc/`, rebuild and commit the header
(`unit.movecode_module` fails until then), and bless the digest of `test_movecode_tape.c` again (`tests/README.md`, "The
movement module tests"):

```
python tests/movecode/build.py            # clang with the wasm32 target and wasm-ld (CLANG, WASM_LD or PATH)
python tests/movecode/build.py --check    # 1 when the sources changed; then rebuilds and compares (77 without that clang)
```
