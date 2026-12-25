# Changelog

## v1.1.0

The plugin now also runs on Linux, for the `7z` command.

### Added
- Linux support: `XR_x64.so` for the `7z` command on 64-bit systems. The
  [usage guide](https://github.com/Tosox/xray-xr-7z-plugin/blob/master/docs/usage.md#linux)
  explains the installation and requirements.

### Changed
- Windows and Linux have separate downloads.

## v1.0.0

A rewrite of the plugin, tested against every file type it reads and in nine games.
To upgrade, replace the DLL in 7-Zip's `Formats` folder.

### Breaking changes
- There is one view: the `xr_mode` parameter and the `bin` mode are gone. Only an entry that
  can't be shown as text exactly appears with its bytes, as `.bin`; none of the tested files has one.
- Entries have new names and texts, so text files extracted with v0.1.0 don't fit:
  - `particles.xr`: effects are `name.pe` and groups `name.pg`, as text in the format of the
    engine's loose particles. `particles.ltx` is gone.
  - `gamemtl.xr`: materials are under their own names (`creatures\human.ltx`), pairs under the
    names of their materials (`pairs\creatures\human\materials\earth.ltx`). `game_materials.ltx`
    is gone; the next free IDs follow from the entries.
  - `shaders.xr`: `blenders\`, `constants\` and `matrices\` instead of the uppercase folders, with
    the blenders' properties typed and in their order.
  - `shaders_xrlc.xr`: one file per shader instead of `shaders_xrlc.ltx`.
- The plugin is now licensed under the GNU GPL v3 or later.

### Added
- Effects and groups of `particles.xr` can be edited as text: the plugin compiles their actions
  as the SDK's Particle Editor does. The `.pe` and `.pg` files are in the format of Anomaly's
  loose particles: Anomaly loads them from `gamedata\particles`, and such files can be added to
  a `particles.xr`.
- Comments in the text name the particle editor's parameters and flags, and each pair's parent.
- Text saved as UTF-8 with BOM is converted to the game's code page.
- With the [Tosox/7zip](https://github.com/Tosox/7zip) fork, the Add dialog greys out the
  settings that don't apply to `.xr` files.
- The DLL shows its version in its file properties.

### Changed
- Nothing is lost between a file and its text any more. With v0.1.0, every tested file packed
  from its extracted text differed from the original, and `gamemtl.xr` lost about 16 KB.
- Unchanged entries keep their bytes, and their order is kept.
- Changes that would break a file are refused with a reason: two entries with the same name, a
  pair whose material is missing, an ID used twice, a name the game can't store.

### Fixed
- The plugin can be installed together with the
  [DB plugin](https://github.com/Tosox/xray-db-7z-plugin): both registered the same format ID, so
  7-Zip used only one of them.
- Adding to and editing `.xr` files no longer fails in 7-Zip 19.00 to 21.07.
- The plugin no longer adds a second "Copy" codec and "CRC32" hasher to 7-Zip.
- 7-Zip no longer tries the format on every file of unknown type by reading it whole.

## v0.1.0

First release: open, extract and create S.T.A.L.K.E.R. `.xr` files in 7-Zip, as editable text
(`ltx` mode) or raw (`bin` mode), and edit them in place.
