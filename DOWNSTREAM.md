# Building on the engine: the downstream guide

A downstream is a project that builds its own engine and renderer from this repository's source plus files of its own.
The rules are [KP-RFC 0001](rfc/kp-rfc-0001-downstream-interface.txt): what is frozen (section 4.1), the promise
levels (section 4), editing upstream files (section 6), extension points and how to ask for one (section 7), the build
entry (section 8), naming (section 9) and the registry (section 16). This guide holds the lists those rules refer to.
Both are drafts under review.

## Source-stable functions

Interface number: none yet; it is published as a macro in a public header with the first release that carries this
list.

| Header | Functions | Types |
|---|---|---|
| `client/cl_predcore.h` | `CL_Predict`, `CL_PredictCheck`, `CL_PredictClearError` | `predin_t`, `prediction_t` |
| `client/cl_world.h` | `CL_WorldTrace`, `CL_WorldTraceThroughAlpha`, `CL_WorldPointContents` | `cl_world_t`, `cl_clip_t` |
| `qcommon/msg_tent.h` | `MSG_ReadTEnt`, `MSG_ReadMuzzleFlash` | `tent_t`, `mflash_t` |

## Provisional extension points

None yet.

## Build entry

Not available yet.

## Prefix registry ("Downstream Prefixes")

| Prefix | Holder | Source | Added |
|---|---|---|---|
| KP | Community Kingpin | this repository | 2026-12-18 |
| EXAMPLE | Community Kingpin (the example downstream and examples in documents) | this repository | 2026-12-18 |

## Tolerated edits

| Prefix | File and function | What the edit does | Why it is needed | Retired by |
|---|---|---|---|---|

None.

## Changes

### Next release

None yet.
