# Changelog

## v1.0.0

A rewrite of the plugin: every entry of an `.xr` file is a text file that converts back to
exactly the same bytes, checked against 107 files of eleven games, the Call of Pripyat SDK and
mods. To upgrade, replace the DLL in 7-Zip's `Formats` folder.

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
  as the SDK's Particle Editor does. Its `.pe` and `.pg` files are in the format in which Anomaly
  and OGSR load loose particles, and the files those engines export can be added to a
  `particles.xr`.
- Files open whatever their name, for example `particles_cop.xr` or a renamed backup: the kind of
  file is recognized by its contents.
- Comments in the text name flags, parameters and parent pairs.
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
- 7-Zip versions before 22.00 can update `.xr` files.
- The plugin no longer adds a second "Copy" codec and "CRC32" hasher to 7-Zip.
- 7-Zip no longer tries the format on every file of unknown type by reading it whole.
