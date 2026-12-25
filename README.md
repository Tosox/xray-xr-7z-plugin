<h1 align="center">Xray XR 7z Plugin</h1>

<p align="center">
  Open, edit and pack S.T.A.L.K.E.R. <code>.xr</code> files in 7-Zip.
</p>

<p align="center">
  <a href="https://github.com/Tosox/xray-xr-7z-plugin/actions/workflows/build.yml"><img src="https://github.com/Tosox/xray-xr-7z-plugin/actions/workflows/build.yml/badge.svg" alt="Build"></a>
  <a href="https://github.com/Tosox/xray-xr-7z-plugin/blob/master/LICENSE"><img src="https://img.shields.io/badge/license-GPLv3-blue.svg" alt="License: GPL v3"></a>
  <a href="https://github.com/Tosox/xray-xr-7z-plugin/releases"><img src="https://img.shields.io/github/downloads/Tosox/xray-xr-7z-plugin/total.svg?label=downloads&color=green" alt="Downloads"></a>
  <img src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-0078D6.svg" alt="Platform: Windows and Linux">
</p>

<p align="center">
  <img src="docs/images/gamemtl.png" alt="gamemtl.xr opened in 7-Zip" width="800">
</p>

S.T.A.L.K.E.R. stores its materials, particles, shaders and more in binary `.xr`
files. With this plugin, 7-Zip opens them like any zip file: every entry is a text file you can
edit and save straight back, rename, delete or add. That includes the particle effects and groups
of `particles.xr`, which become `.pe` and `.pg` text files.

## 🎮 Supported files

| File | Entries |
|---|---|
| `particles.xr` | effects (`.pe`) and groups (`.pg`) |
| `gamemtl.xr` | materials and material pairs |
| `shaders.xr` | blenders, constants and matrices |
| `lanims.xr` | light animations |
| `senvironment.xr` | sound environments |
| `shaders_xrlc.xr` | level compiler shaders |

Tested with Shadow of Chernobyl, Clear Sky, Call of Pripyat and mods such as Anomaly, Dead Air and
Lost Alpha.

## 📦 Installation

1. Download the latest `windows.zip` from [Releases](https://github.com/Tosox/xray-xr-7z-plugin/releases).
2. Copy `XR_x64.dll` into 7-Zip's `Formats` folder, for example `C:\Program Files\7-Zip\Formats`.
   Create the folder if it isn't there. Use `XR_x86.dll` for 32-bit 7-Zip.
3. Open an `.xr` file, for example with right-click → **7-Zip** → **Open archive**.

Works with 7-Zip 19.00 and later. The games keep their `.xr` files in `.db` archives, which the
[DB plugin](https://github.com/Tosox/xray-db-7z-plugin) opens.

On Linux, the plugin works with the `7z` command. See the [usage guide](docs/usage.md#linux) for the
installation.

## 🛠️ Editing and creating

Open an entry in 7-Zip, change it and save it; 7-Zip then asks whether to update the `.xr` file.
Windows has no program for `.pe` and `.pg` files; they are text, so pick a text editor when it
asks.

To use the changed file in the game, put it into the game's `gamedata` folder or back into the
`.db` archive it came from.

To create a new `.xr` file, select the text files, then **Add to archive...** and choose the
**xr** format.

> [!NOTE]
> If you edit Cyrillic text, save the file as **ANSI** or **UTF-8 with BOM**. Plain UTF-8, the
> default in many editors, turns the Cyrillic letters into garbage in the game.

## 📚 Documentation

- [Usage](docs/usage.md): each kind of file, editing and creating, error messages, limitations
- [File formats](docs/xr-format.md): how the six kinds of files are laid out
- [Building and testing](docs/building.md): building the DLLs, the unit tests and the tests against installed games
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
