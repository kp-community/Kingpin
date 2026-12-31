# The test movement modules

The movement modules' tests run two modules, built from the sources in this folder. The test module
(`tests/unit/test_movecode_tape.c`, `tests/host/movelocal.py`) is the engine's own movement as a module:

| File | What |
|---|---|
| `move.c` | the module's entry points: `kp_io_offset` and `kp_move`, which fills a `pmove_t` from the input record of `qcommon/kpmovecode.h`, runs `PM_Step` and writes the output record; the world's two functions are the module's two imports |
| `kmath.c` | the module's own sin, cos and atan2 (derived from fdlibm, whose notice is in the file) and the memory functions the compiler calls: the module uses no host library |
| `sysinc/` | declarations of the C library functions `pmove.c` and `game/q_shared.c` name, so they compile for a target that has no C library |
| `build.py` | builds both modules (a table of targets) and writes `move_wasm.h` and `vehicle/vehicle_wasm.h` |
| `move_wasm.h` | the built module as a C header: `move_wasm` (its bytes), `MOVE_WASM_LENGTH` and `MOVE_WASM_SHA256`; its first comment says which sources and which clang and wasm-ld made it, and the SHA-256 of its sources and switches |
| `modfile.py` | gives a Python test a module's bytes from its header (checked against its length and SHA-256): `module_bytes()`, `vehicle_bytes()` |

The test module is the engine's own `qcommon/pmove.c` and `game/q_shared.c` (the linker keeps the few functions `pmove.c`
calls) compiled to WebAssembly, so it moves a player as `Pmove` does, and so is GPL v2 or later, as the engine is; `kmath.c` carries
fdlibm's notice.

The example vehicle module (`tests/unit/test_movecode_vehicle.c`, the vehicle scenes) is in `vehicle/`, under the MIT
licence and with maths of its own, so it can be copied as the start of a module of one's own. It declares two movement
types, 16 a car and 17 a bike, three movement values (power in kilowatts, weight in kilograms, grip in thousandths; 0
is the default) and a state record of 15 float and 2 integer words; `vehicle.c`'s first comment says what each word
holds. It imports `kp_trace_oriented` and `kp_trace_sphere`. The module sweeps its body as a box turned with the
vehicle (`kp_trace_oriented`: its heading and the ground's pitch and roll). Its wheels are spheres of radius 13, each
swept straight down (`kp_trace_sphere`): the ground under a wheel is where its sphere comes to rest, which rises
smoothly over a kerb's lip or a crest, with a normal that turns, where a ray would jump; a wheel rolls onto an edge
lower than its hub, and an edge as high as the hub or higher is a step too high. The bike's rider has a head, a sphere
of radius 12 above the body's box, swept along each substep, so a beam the box passes under stops the bike where the
head meets it. A crash is the module's own decision from a sweep's fraction and normal: when the head, or a wheel at a
step too high, meets a surface faster than 250 units a second into it (the impact speed, minus the velocity along the
normal), the vehicle stops, its record's crash bit is set and it is held for a second; slower, its velocity is turned
along the surface and the rest of that substep's travel is not made. The step's `mins` and `maxs` stay an upright box
inside the turned one, which other entities and the stuck watch see, so another player can stand in the turned body's
corners:

| File | What |
|---|---|
| `vehicle/vehicle.c` | the module: its declaration, `kp_io_offset`, `kp_decl_offset` and `kp_move`, a bicycle model with slip on wheels that are spheres swept down (`kp_trace_sphere`), the body swept as a box turned with the vehicle (`kp_trace_oriented`), the bike rider's head swept as a sphere, and the crash |
| `vehicle/vmath.c`, `vmath.h` | its sin, cos and atan2 (written for it; their accuracy is in `vmath.c`); sqrt and floor are WebAssembly instructions |
| `vehicle/vehicle_wasm.h` | the built module as a C header: `vehicle_wasm`, `VEHICLE_WASM_LENGTH` and `VEHICLE_WASM_SHA256`, with the same first comment |

Both modules are committed as C headers so that every compiler's test gets the same bytes. After a change to `move.c`,
`kmath.c`, `qcommon/pmove.c`, `game/q_shared.c`, `qcommon/kpmovecode.h` or `sysinc/`, or to a file in `vehicle/`,
rebuild and commit the headers (`unit.movecode_module` fails until then), and bless the digest of the tape the module
runs in again (`test_movecode_tape.c`, `test_movecode_vehicle.c`; `tests/README.md`, "The movement module tests"):

```
python tests/movecode/build.py            # clang with the wasm32 target and wasm-ld (CLANG, WASM_LD or PATH)
python tests/movecode/build.py --check    # 1 when either's sources changed; then rebuilds both and compares (77 without that clang)
```
