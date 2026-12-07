# S.T.A.L.K.E.R. .xr file formats

This describes the six kinds of `.xr` files as the plugin reads and writes them. The sources are
the X-Ray engine and SDK (the loaders and savers in
[xray-monolith](https://github.com/themrdemonized/xray-monolith) and the SDK editors in
[IX-Ray](https://github.com/ixray-team/ixray-1.6-stcop)), stkutils, and the files of the games.

All integers are little-endian. Strings are NUL-terminated and in Windows-1251. `float` is a
32-bit IEEE float.

## Chunks

All kinds but `shaders_xrlc.xr` are made of chunks:

```
u32 id
u32 size      payload size in bytes
u8  payload[size]
```

A list is a chunk whose payload is chunks with ids 0, 1, 2, ...; the engine reads them in order
and stops at the first missing id, so a writer must number them without gaps.

## particles.xr

| Chunk | Contents |
|---|---|
| `1` | u16 version = 1 |
| `2` | first-generation particles; not in any known file, not supported |
| `3` | list of effects |
| `4` | list of groups |

**Effect** (PED): chunks in this order; those in brackets are there if and only if the flag is
set.

| Chunk | Contents |
|---|---|
| `0x01` | u16 version = 1 |
| `0x02` | name |
| `0x23` | owner (SoC-era files): string created by, string modified by, u32 created, u32 modified. Either here or before `0x24`. |
| `0x03` | u32 max particles |
| `0x04` | compiled action list (below) |
| `0x05` | u32 flags: sprite 0, framed 10, animated 11, random frame 12, random playback 13, time limit 14, align to path 15, collision 16, collision delete 17, velocity scale 18, dynamic collision 19, world align 20, face align 21, culling 22, cull CCW 23 |
| [`0x07` sprite] | string shader, string texture |
| [`0x06` framed] | float tex_size[2], float reserved[2], s32 dim_x, s32 frame_count, float speed |
| [`0x08` time limit] | float |
| [`0x21` collision] | float one minus friction, resilience, cutoff² |
| [`0x22` velocity scale] | float[3] |
| [`0x25` align to path] | float[3] default rotation |
| `0x24` | editor actions (below) |

**Editor actions** (`0x24`): u32 count, then for each action:

```
u32    type
u32    version     1; 0 from the SoC-era SDK
string name
u32    flags       1 = enabled, 2 = draw
float  floats[]    the type's float parameters, sorted by name
float  vectors[][3]
domain domains[]   u32 type, float v[9]
u8     bools[]
s32    ints[]
```

The parameters of each type, and their names, are in `XrParticleActions.cpp`. The SDK keeps them
in maps, so each kind is in the order of the names; the `.pe` keys `flt_NNNN`, `vec_NNNN`,
`bool_NNNN`, `int_NNNN` and the sections `domain_action_NNNN_MMMM` count in that order. Version 0
actions have the same layout, except Target Color, whose floats are only Alpha and Scale.

**Compiled action list** (`0x04`): u32 count, then for each enabled action u32 type, u32 flags,
u32 type and the runtime action's fields. The plugin builds it as the SDK's `CPEDef::Compile`:

- a domain is the runtime `pDomain` (68 bytes: type, p1, p2, u, v, radius1, radius2, radius1²,
  radius2²) computed from the editor's nine values; fields the domain type doesn't use were left
  uninitialized by the SDK, so they hold random bytes in the files;
- `Target Rotate D` and `Target Velocity D` compile to the plain types;
- a version 0 Target Color compiles without the two time fields (20 bytes instead of 28), as the
  SoC-era runtime has none;
- older SDKs left bit 0 of the flags uninitialized.

**Group** (PGD):

| Chunk | Contents |
|---|---|
| `1` | u16 version (3) |
| `2` | name |
| `3` | u32 flags |
| `4` | u32 count, then per effect: string effect, string on play child, string on birth child, string on death child, float time0, float time1, u32 flags (deferred stop 0, on play child 1, enabled 2, on play child rewind 4, on birth child 5, on death child 6) |
| `5` | float time limit |
| `6` | owner (SoC-era files), as in effects |

The `.pe` and `.pg` texts follow `CPEDef::Save2` and `CPGDef::Save2`, with exact numbers, with
the child names of groups always written, and with the owner as an `[_owner]` section.

## gamemtl.xr

| Chunk | Contents |
|---|---|
| `0x1000` | u16 version = 1 |
| `0x1001` | u32 next material ID, u32 next pair ID |
| `0x1002` | list of materials |
| `0x1003` | list of pairs |

**Material**, chunks in this order, those in brackets optional:

| Chunk | Contents |
|---|---|
| `0x1000` | u32 ID, string name |
| [`0x1005`] | string description |
| `0x1001` | u32 flags |
| `0x1002` | float friction, damping, spring, bounce start velocity, bouncing |
| `0x1003` | float shoot factor, bounce damage factor, visibility transparency factor, sound occlusion factor |
| [`0x1008`] | float shoot factor for multiplayer |
| [`0x1004`] | float flotation factor |
| [`0x1006`] | float injurious speed |
| [`0x1007`] | float density factor |

**Pair**: `0x1000` u32 material 1 ID, u32 material 2 ID, u32 ID, u32 parent ID (`0xFFFFFFFF`
for none), u32 own properties; `0x1002` string breaking sounds; `0x1003` string step sounds;
`0x1005` string collide sounds, string collide particles, string collide marks.

Every two materials of which one has the `dynamic` flag (`0x100`) have a pair, and no two others
do: the SDK's library editor asserts it when it saves, and the game's footstep code uses the pair
of the surface without checking that there is one. The SDK creates a missing pair with no parent,
all properties its own and empty strings, the earlier material of the list first.

In all known files, the next IDs are the highest ID + 1. The plugin writes the larger of the old
value and the highest ID + 1.

## shaders.xr

| Chunk | Contents |
|---|---|
| `0` | constants: name, then 4 waveforms (r, g, b, a) |
| `1` | matrices: name, u32 mode, u32 tcm flags, 5 waveforms (scale u, scale v, rotate, scroll u, scroll v) |
| `2` | list of blenders |
| `3` | u32 count, then the blenders' names; read by the SDK's Shader Editor |

A waveform is u32 function (constant, sin, triangle, square, sawtooth, inverse sawtooth) and
float offset, amplitude, phase, frequency.

**Blender**: a 176-byte header: the class as an 8-character `CLASS_ID` (a u64, so reversed, padded
with spaces), char name[128], char computer[32], u32 time, u16 version, 2 bytes padding. Then
the properties until the end of the chunk, each u32 type, string name and the value:

| Type | Value |
|---|---|
| 0 marker | none |
| 1 matrix, 2 constant, 3 texture | char[64] |
| 4 integer | s32 value, min, max |
| 5 float | float value, min, max |
| 6 bool | u32 |
| 7 token | u32 selected, u32 count, then per item u32 ID (0, 1, ...) and char[64] |

The fixed-size fields hold leftovers of older strings after their NUL.

## lanims.xr

Chunk `0`: u16 version = 1. Chunk `1`: the list of animations, each with chunk `1` (name, float
fps, u32 frame count) and chunk `2` (u32 count, then u32 frame and u32 color pairs; colors are
A8R8G8B8). Version 0 files store colors in another byte order; the plugin doesn't read them.

## senvironment.xr

Chunks `0`, `1`, ... are the environments: u32 version (4), name, then float room, room HF, room
rolloff factor, decay time, decay HF ratio, reflections, reflections delay, reverb, reverb delay,
environment size, environment diffusion, air absorption HF, and u32 EAX environment. Records of
other versions are shown as `.bin`.

## shaders_xrlc.xr

No header and no chunks: records of 144 bytes, char name[128], u32 flags (collision 0, rendering
1, optimize UV 2, vertex light 3, cast shadow 4, sharp 5), float vertex translucency, vertex
ambient, light map density. Many names have leftovers after their NUL.
