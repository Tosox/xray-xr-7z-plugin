<h1 align="center">Xray XR 7z Plugin</h1>

<p align="center">
  Open and edit S.T.A.L.K.E.R. <code>.xr</code> files in 7-Zip as text.
</p>

<p align="center">
  <a href="https://github.com/Tosox/xray-xr-7z-plugin/actions/workflows/build.yml"><img src="https://github.com/Tosox/xray-xr-7z-plugin/actions/workflows/build.yml/badge.svg" alt="Build"></a>
  <a href="https://github.com/Tosox/xray-xr-7z-plugin/blob/master/LICENSE"><img src="https://img.shields.io/badge/license-GPLv3-blue.svg" alt="License: GPL v3"></a>
  <a href="https://github.com/Tosox/xray-xr-7z-plugin/releases"><img src="https://img.shields.io/github/downloads/Tosox/xray-xr-7z-plugin/total.svg?label=downloads&color=green" alt="Downloads"></a>
  <img src="https://img.shields.io/badge/platform-Windows-0078D6.svg" alt="Platform: Windows">
</p>

S.T.A.L.K.E.R. keeps materials, particles, shaders and a few other libraries in binary `.xr`
files, which used to need the SDK or command-line decompilers to change. With this plugin,
7-Zip opens an `.xr` file like an archive: every material, particle effect or shader is a text
file you can read, edit with **F4**, copy, rename or delete, and the `.xr` file is updated in
place.

The text converts back to exactly the same bytes. Opening a file and saving it unchanged, or
saving an entry's own text back over it, gives the original file.

## 🎮 Supported files

| File | What it holds | Shown as |
|---|---|---|
| `particles.xr` | particle effects and groups | `name.pe` and `name.pg`, the format in which Anomaly and OGSR load loose particles |
| `gamemtl.xr` | game materials, and what happens when two of them meet | `creatures\human.ltx`, `pairs\creatures\human\materials\earth.ltx` |
| `shaders.xr` | render shaders | `blenders\...`, `constants\...`, `matrices\...` |
| `lanims.xr` | light animations | `name.ltx` with the color keys |
| `senvironment.xr` | sound environments (EAX reverb) | `name.ltx` |
| `shaders_xrlc.xr` | shaders of the SDK's level compiler | `name.ltx` |

Files are recognized by their contents, so renamed copies such as `particles_cop.xr` open too.
The plugin is checked against the files of Shadow of Chernobyl, Clear Sky, Call of Pripyat and
its SDK, and of GAMMA, EFP, Dead Air, Call of The Zone, Lost Alpha, Radiophobia 3 and Road to the
North: 107 files, all read as text and written back unchanged.

## 📦 Installation

1. Download the latest zip from [Releases](https://github.com/Tosox/xray-xr-7z-plugin/releases).
2. Copy `XR_x64.dll` into 7-Zip's `Formats` folder, for example `C:\Program Files\7-Zip\Formats`.
   Create the folder if it isn't there. Use `XR_x86.dll` for 32-bit 7-Zip.
3. Open an `.xr` file, for example with right-click → **7-Zip** → **Open archive**.

Works with 7-Zip 19.00 and later. It can be installed next to the
[DB plugin](https://github.com/Tosox/xray-db-7z-plugin), which opens the game's `.db` archives.

## ✏️ Editing

- **F4** opens an entry in your editor; after you save, 7-Zip offers to update the `.xr` file.
- Drag text files in to add or replace entries, rename them (F2) to rename the material, effect
  or shader, and delete them.
- To build a new `.xr` file, add the text files to a new archive of the **xr** format: the first
  section of the text says which kind of file it becomes.

Text is in Windows-1251 (Cyrillic), like the game's configs. An editor that saves UTF-8 must save
it **with BOM** ("UTF-8 with BOM" in Notepad); the plugin converts that.

The [usage guide](docs/usage.md) describes each kind of file and what to watch out for.

## 📚 Documentation

- [Usage](docs/usage.md): each kind of file, editing and creating, error messages, limitations
- [File formats](docs/xr-format.md): how the six kinds of files are laid out
- [Building and testing](docs/building.md): building the DLLs and running the tests
- [Changelog](CHANGELOG.md)

## 🙏 Acknowledgements

- **GSC Game World** for S.T.A.L.K.E.R., the X-Ray engine and its SDK. The plugin's knowledge of
  the formats comes from the engine and SDK sources published as
  [xray-monolith](https://github.com/themrdemonized/xray-monolith) and
  [IX-Ray](https://github.com/ixray-team/ixray-1.6-stcop); thanks to their maintainers.
- **bardak** and **K.D.** for [stkutils](https://xray-engine.org/index.php?title=stkutils), the
  decompilers that first made these files editable.
- **Igor Pavlov** for [7-Zip](https://www.7-zip.org) and its plugin interface.

## 📄 License

* Plugin-specific code: GNU GPL v3 or later (see `LICENSE`)
* Third-party code keeps its own licenses (see `NOTICE`)

---

<p align="center">
  <em>🤖 Built with substantial help from Claude Code · verified by the <a href="tests">unit tests</a> and against real game files</em>
</p>
