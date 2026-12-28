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
types, 16 a car and 17 a bike, nine movement values (power in kilowatts, weight in kilograms, grip in thousandths; the
skid sound; a handling preset, 0 or 1; a grip override; 0 is the default; then the bike's status-bar stat's three, which
the step does not read) and a state record of 21 float and 3 integer words; `vehicle.c`'s first comment says what each
word and value holds. It imports `kp_trace` (the box that draws the vehicle between its steps), `kp_trace_oriented` and
`kp_trace_sphere`. The module sweeps its body as a box turned with
the vehicle (`kp_trace_oriented`: its heading and the ground's pitch and roll). Its wheels are spheres of radius 8,
each swept straight down (`kp_trace_sphere`): the ground under a wheel is where its sphere comes to rest, which rises
smoothly over a kerb's lip or a crest, with a normal that turns, where a ray would jump; a wheel rolls onto an edge
lower than its hub, and an edge as high as the hub or higher is a step too high. The bike's rider has a head, a sphere
of radius 12 above the body's box, swept along each step, so a beam the box passes under stops the bike where the head
meets it. A crash is the module's own decision from a sweep's fraction and normal: when the head, or a wheel at a step
too high, meets a surface faster than 250 units a second into it (the impact speed, minus the velocity along the
normal), the vehicle stops, its record's crash bit is set and it is held for a second; slower, its velocity is turned
along the surface and the rest of that step's travel is not made. The step's `mins` and `maxs` stay an upright box inside the turned one, which other entities and the stuck
watch see, so another player can stand in the turned body's corners. The bike declares view rules too: its
first-person view rolls with its lean and pitches with the ground, and its chase camera follows its heading (record
word 0):

| File | What |
|---|---|
| `vehicle/vehicle.c` | the module: its declaration, `kp_io_offset`, `kp_decl_offset` and `kp_move`, a bicycle model with slip on wheels that are spheres swept down (`kp_trace_sphere`), the body swept as a box turned with the vehicle (`kp_trace_oriented`), the bike rider's head swept as a sphere, and the crash |
| `vehicle/vmath.c`, `vmath.h` | its sin, cos and atan2 (written for it; their accuracy is in `vmath.c`); sqrt and floor are WebAssembly instructions |
| `vehicle/vehicle_wasm.h` | the built module as a C header: `vehicle_wasm`, `VEHICLE_WASM_LENGTH` and `VEHICLE_WASM_SHA256`, with the same first comment |

The module integrates at a fixed 8 ms step, so it handles the same at any command rate: a command adds its time to the
carry (the time left over, an integer word of the record) and runs every whole step the carry then holds, at most 32.
It writes the step's `s.origin` between its last two steps' positions by the carry over 8 ms, so the drawn position is
one step behind and never ahead of what the sweep found clear, and keeps the true position and the previous one in the
record as their differences from the origin written. The same ride in commands of 8, 13, 16 or 33 ms ends in the same
state (`command_rates`).

It also declares what the client presents: 27 local words a step fills for the engine (speeds, yaw rate, slip angles and
slip, the camera's shake, the engine's and the skid's pitch and volume, lean, gear, the car's four list voices' pitch,
volume and sound-list entry, contact bits) and a presentation for each type, which reads them: the chase camera
(distance, height, follow and spring rates by speed, the course the camera takes, the roll), the field of view by speed,
the look into a turn, the shake, the wheels' smoke, the voices and the camera's turn to the player's aim (held 0.6 s
after the player stops aiming, followed at 12 a second). The bike has two voices (the engine on the rider's entity loop
sound, the skid on the sound of movement value 3).

The car's engine is recorded in layers, on load and off load, and plays on two cross-fading pairs of list voices. The
module declares a sound list of six names, as the game registers them: `gen/on0.wav` to `gen/on2.wav` (entries 0 to 2,
the engine on the throttle, recorded at 2000, 4000 and 6000 revolutions a minute) and `gen/off0.wav` to `gen/off2.wav`
(entries 3 to 5, off the throttle). Voices 0 and 1 play the layers on load and voices 4 and 5 those off load, each voice
`KPM_VOICE_LIST` with a pitch, a volume and an entry of its own in the local words (14 to 21 the pitch and volume of the
four voices in turn, 23 to 26 their entries); the skid is voice 2. Between layers k and k + 1 of a pair, layer k plays
on the voice of k's parity with the share 1 - t and layer k + 1 on the other with the share t, where t runs from 0 at
layer k's engine speed to 1 at layer k + 1's; each plays at the engine's speed over its layer's. The pair on load plays
at the load (the throttle that drives the car the way its gear points) and the pair off load at what is left of it. A
voice's entry moves only in a command in which its volume is 0, and the second voice of each pair holds layer 1 from the
first step. While the engine speed climbs or falls smoothly, a voice is already silent when it moves. When the speed
jumps past a layer in one command (a gear change), the voice that must move is silent for that command and the client
cross-fades its two sounds. The record does not change: the layers follow from the engine speed it already holds. The
numbers are starting values, each within the ranges of `qcommon/kpmovecode.h`; a ride settles them. The bike's
presentation also has a status-bar stat (`KPM_PRESENT_STAT`) whose numbers are in movement values 6 to 8, which the game
sets: the stat, the record word, the levels, the limit, the hold and the first picture. The module has no grip signal of
its own, so the scene that tests it names a record word that only stands in for one (the lean, word 12).

Both modules are committed as C headers so that every compiler's test gets the same bytes. After a change to `move.c`,
`kmath.c`, `qcommon/pmove.c`, `game/q_shared.c`, `qcommon/kpmovecode.h` or `sysinc/`, or to a file in `vehicle/`,
rebuild and commit the headers (`unit.movecode_module` fails until then), and bless the digest of the tape the module
runs in again (`test_movecode_tape.c`, `test_movecode_vehicle.c`; `tests/README.md`, "The movement module tests"):

```
python tests/movecode/build.py            # clang with the wasm32 target and wasm-ld (CLANG, WASM_LD or PATH)
python tests/movecode/build.py --check    # 1 when either's sources changed; then rebuilds both and compares (77 without that clang)
```
