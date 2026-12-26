# Using the plugin

- [Installation](#installation)
- [Opening and editing](#opening-and-editing)
- [Creating a new .xr file](#creating-a-new-xr-file)
- [Linux](#linux)
- [Text files](#text-files)
- [The kinds of files](#the-kinds-of-files)
- [Entries shown as .bin](#entries-shown-as-bin)
- [What 7-Zip shows](#what-7-zip-shows)
- [Error messages](#error-messages)
- [Limitations](#limitations)

## Installation

1. Download the latest `windows.zip` from [Releases](https://github.com/Tosox/xray-xr-7z-plugin/releases).
2. Pick the DLL that matches your 7‑Zip:
   - `XR_x64.dll` for 64‑bit 7‑Zip (most installs)
   - `XR_x86.dll` only if you run 32‑bit 7‑Zip
3. Copy it into 7‑Zip's `Formats` folder, for example `C:\Program Files\7-Zip\Formats`. Create the folder if it isn't there.

The plugin works with 7‑Zip 19.00 and later, and next to the
[DB plugin](https://github.com/Tosox/xray-db-7z-plugin). On Linux, see [Linux](#linux).

## Opening and editing

Open an `.xr` file in 7-Zip like any archive. 7-Zip recognizes the file by its contents, so
renamed copies (`particles_cop.xr`, `gamemtl.xr.bak`) open too. Inside, every material, particle
effect, shader and so on is a text file. You can:

- extract entries, or test the file;
- open an entry, change it and save it; 7-Zip then offers to update the `.xr` file. Windows has
  no program for `.pe` and `.pg` files and asks which one to use: pick a text editor. **File →
  Edit** opens any entry in 7-Zip's editor instead (Notepad, unless you set another in
  *Tools → Options → Editor*);
- add text files by dragging them in, replace entries, rename them (F2) and delete them.

Each change rewrites the `.xr` file and keeps everything else as it was. Unchanged entries keep
their bytes and their order; an entry whose text is saved back unchanged gets its old bytes too.
Added entries go at the end.

The game reads most `.xr` files from `gamedata`, or from the game's `.db` archives, which the
[DB plugin](https://github.com/Tosox/xray-db-7z-plugin) opens. To change a file from an archive,
extract it, edit it with this plugin, and put it into `gamedata` or back into the archive.

## Creating a new .xr file

Select the text files, then **Add to archive...** and choose the **xr** format, or from the
command line:

```pwsh
7z a particles.xr .\particles\* -txr
```

The kind of the new file is that of the first text file: its first section (`[_effect]`,
`[game_material]`, `[light_animation]`, ...) says what it is. All text files must belong to the
same kind; folders that only hold them are fine.

The order of the entries in a new file is the order in which 7-Zip adds the files, usually
alphabetical. The games look entries up by name, so the order doesn't matter to them.

## Linux

`XR_x64.so` is the same plugin for the `7z` command on 64-bit (x86-64) Linux. Download the latest
`linux.tar.gz` from [Releases](https://github.com/Tosox/xray-xr-7z-plugin/releases) and unpack it.
Put the plugin into the `Formats` folder next to `7z.so`, and create that folder if it isn't there:

```sh
sudo mkdir -p /usr/lib/7zip/Formats
sudo cp bin/XR_x64.so /usr/lib/7zip/Formats/
7z i | grep ' xr '    # shows the plugin's format if it was loaded
```

It needs:

- a `7z` that can load plugins, which is one that comes with a `7z.so`, in version 23.01 or later.
  The `7zip` packages of CachyOS, Arch, Debian 13 and Ubuntu 24.04 are; the `7zz` and `7za`
  commands aren't. `p7zip` doesn't work either: `7z i` lists the plugin there, but `7z` crashes
  when it uses it. Run `7z` alone to see which one you have;
- glibc 2.34 or later.

Everything works as described in this guide, but only on the command line. Archive managers such as
Ark don't know the format, even though some of them use `7z`. To edit an entry, extract it, change
it, and put it back:

```sh
7z x gamemtl.xr -omaterials                 # extract
cd materials
7z u ../gamemtl.xr creatures/human.ltx      # put one entry back
7z a ../new_gamemtl.xr -txr '*'             # or pack all of them into a new file
```

The names on disk must have the same upper and lower case as in the `.xr` file. 7-Zip on Linux
takes `Human.ltx` and `human.ltx` for two entries, and the plugin then refuses the update, as the
games don't distinguish them. The switch `-ssc-` makes 7-Zip ignore the case.

A new file can have its entries in another order than on Windows, as 7-Zip sorts names differently.

Editors on Linux save plain UTF-8. Convert text with Cyrillic to Windows-1251, or save it as UTF-8
with BOM; see [Text files](#text-files).

## Text files

- Lines are `key = value`; `;` starts a comment. Comments are only there to read: the plugin
  writes the names of flags, parameters and parent pairs as comments, and ignores them when it
  reads the text back.
- Numbers are written so that they read back to exactly the same value (`0.6`, `1e-05`). A few
  special values (infinite, NaN) are written as their bits, such as `0x7FC00000`.
- Values with spaces at either end or a `;` are written in quotes, for example
  `description = "Glass "`. Everything between the quotes is kept.
- Text is in Windows-1251 (Cyrillic), like the game's configs. If your editor saves UTF-8, save it
  **with BOM** ("UTF-8 with BOM" in Notepad); the plugin converts it. UTF-8 without a BOM is taken
  as Windows-1251, so Cyrillic in it would be stored wrong.
- Entry names are file names: renaming the file renames the entry. Names must be representable in
  Windows-1251; other characters, including accented Latin letters such as `ü`, are refused.

## The kinds of files

### particles.xr

Effects are `name.pe` and groups `name.pg`, in the folders their names give
(`anomaly2\effects\anomaly_shift.pe`). An effect and a group may have the same name.

The text is the format in which the SDK's Particle Editor exports particles and in which Anomaly
and OGSR load loose ones from `gamedata\particles`. Files that those engines export can be added
to a `particles.xr` as they are. Unlike the engines, the plugin writes every number exactly and
adds the names of the editor's parameters as comments:

```ini
[action_0001]
action_name = source
action_type = 21 ; Source
version = 1
flags = 1 ; enabled
flt_0003 = 15 ; Rate
```

An effect stores its actions twice: as the editor's parameters, which the text shows, and
compiled into the list of actions that the games run. When you change an effect's actions, the
plugin compiles them again as the SDK does. When you don't, the stored list is kept as it is: the
SDK left some of its bytes uninitialized, and in some mods the stored list no longer matches the
actions (they were changed with other tools without compiling them again).

Effects from Shadow of Chernobyl's SDK have version 0 actions and an `[_owner]` section with who
made the effect and when. Both are kept.

### gamemtl.xr

Materials are shown under their own names (`creatures\human.ltx`, `materials\earth.ltx`,
`default.ltx`), and a material pair under the names of its two materials:
`pairs\creatures\human\materials\earth.ltx` says what happens when a human meets earth (step
sounds, hit particles, marks). Dead Air stores a few pairs twice; the second one gets its ID
appended (`... #1700.ltx`).

- A material's `id` is how levels refer to it; keep it. A new material or pair without an `id`
  gets the next free one.
- A pair refers to its materials by their names (from its file name) and to its parent pair by
  the parent's `id`. Renaming a material renames its pairs.
- Deleting a material that pairs still use, or a pair that others have as parent, is refused.
- `own_props` lists what a pair sets itself instead of taking it from its parent (`all` for all).

### shaders.xr

Blenders are in `blenders\`, constants in `constants\` and matrices in `matrices\`. A blender's
text has its class and its properties in order, each with its type:

```ini
[properties]
marker = Base Texture
texture Name = $base0
integer Priority = 1, 0, 3          ; value, minimum, maximum
bool Strict sorting = off
token Blending = 1 ; BLEND
items = SET, BLEND, ADD, MUL
```

The engine reads a blender's properties in the order of its class, so keep them as they are;
change values, not the list. A new blender starts best as a copy of one of the same class.

The SDK wrote names into fixed-size fields without clearing them, so most blenders hold leftovers
of older names after the real ones. The text leaves them out; a blender whose text is saved back
keeps them. A new blender has none, and nothing reads them.

### lanims.xr

One file per light animation, with its frame rate, frame count and keys:

```ini
[keys]
0 = 255, 200, 120, 255   ; frame = red, green, blue, alpha
```

### senvironment.xr

One file per sound environment, with its EAX reverb values. Levels refer to environments by name.

### shaders_xrlc.xr

One file per shader of the SDK's level compiler (xrLC). Some names in the original files have
leftovers after them, which the text keeps as `name_padding`; you can delete that key.

## Entries shown as .bin

An entry that the plugin can't convert to text exactly, for example one in an unknown layout, is
shown as `name.bin` (`name.pe.bin`, `name.pg.bin` for particles) with its bytes as they are. It is
written back unchanged. None of the files the plugin was tested with has such entries.

- A `.bin` entry can be extracted, deleted and added back, but not renamed: its name is inside
  bytes that the plugin doesn't understand.
- An added `.bin` file must be an entry of the same kind of file with the same name inside.

## What 7-Zip shows

- **Size** is the size of the text, **Packed Size** that of the entry's bytes in the `.xr` file.
- **XR-Type** (in the archive's properties, the **Info** button) is the kind of file:
  `particles`, `gamemtl`, `shaders`, `lanims`, `senvironment` or `shaders_xrlc`.

## Error messages

7-Zip shows a plugin's errors with the system's messages. They mean:

| Message | Meaning |
|---|---|
| The data is invalid. | A text file doesn't compile: a missing or unknown key, a value that isn't a number, a pair whose material isn't in the file, an ID that is used twice, ... |
| Data of this type is not supported. | The file doesn't belong: another extension than `.ltx`, `.pe`, `.pg` or `.bin`, a text of another kind of `.xr` file, or, for a new file, no text that says what kind it is. |
| Cannot create a file when that file already exists. | Two entries would have the same name (the game ignores ASCII case). |
| No mapping for the Unicode character exists in the target multi-byte code page. | A name has a character that Windows-1251 can't store. |
| The filename, directory name, or volume label syntax is incorrect. | An empty name or folder name, a `.` or `..` in a name (`materials\..\earth.ltx`), a `.bin` entry whose name inside differs from its file name, or a `shaders.xr` entry outside `blenders\`, `constants\` and `matrices\`. |
| The filename or extension is too long. | A name is longer than the file allows (127 characters in `shaders_xrlc.xr`). |
| The request is not supported. | A `.bin` entry can't be renamed. |
| The parameter is incorrect. | An unknown parameter (`-m...` or the *Parameters* field). The plugin has none. |

On Linux, 7-Zip shows the messages of the system instead:

| Message | Meaning |
|---|---|
| Bad message | A text file doesn't compile ("The data is invalid" above). |
| Wrong medium type | The file doesn't belong ("Data of this type is not supported"). |
| File exists | Two entries would have the same name. |
| Invalid or incomplete multibyte or wide character | A name has a character that Windows-1251 can't store. |
| Invalid argument | An invalid entry name ("The filename, directory name, or volume label syntax is incorrect"). |
| File name too long | A name is longer than the file allows. |
| Operation not supported | A `.bin` entry can't be renamed. |
| One or more arguments are invalid | An unknown parameter. |

## What the plugin doesn't check

The plugin checks that a text compiles and that entries that refer to each other by ID are there.
It doesn't check what the SDK's editors check, so the game can still fail on a file it accepts:

- `gamemtl.xr`: every two materials of which at least one is `dynamic` need a pair, and two that
  aren't have none. The game can crash when something steps on a material that lacks its pair, so
  a new dynamic material needs a pair with every material. The SDK also refuses a pair that is its
  own parent, directly or through other pairs.
- `shaders.xr`: a blender's properties must keep the types and order of its class. One that is
  dropped, added or moved stops the game when it loads `shaders.xr`.
- `lanims.xr`: the SDK keeps `fps` from 0.1 to 1000, `frame_count` from 1 to 100000 and a key at
  frame 0. The engine's calculations for a light assume these.
- `particles.xr`: a group whose `effect_name` names an effect that isn't there stops the game when
  the group plays. Renaming or deleting an effect doesn't change the groups that use it.

## Limitations

- The plugin has no parameters. Settings of the Add dialog that don't apply (compression level,
  threads, memory) are ignored; with the [Tosox/7zip](https://github.com/Tosox/7zip) fork they are
  greyed out, as is *Split to volumes*.
- Files over 256 MiB aren't opened; the games' files are a few MiB.
- Only the layouts the games use are read: files in other layouts don't open, so that nothing is
  changed by accident. Light animations of version 0 (an older byte order of colors) aren't read;
  no game ships them.
