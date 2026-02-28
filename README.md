# Xray XR 7z Plugin
[![](https://img.shields.io/github/downloads/Tosox/xray-xr-7z-plugin/total?label=Downloads&style=for-the-badge&color=green)](https://github.com/Tosox/xray-xr-7z-plugin/releases)

## 📜 Description

Xray XR 7z Plugin lets you work with S.T.A.L.K.E.R. `.xr` files in 7-Zip like regular archives. You can browse them, extract them, edit them in place and create new archives without switching to a separate tool.

## 📋 Features

- Open, extract and create S.T.A.L.K.E.R. `.xr` archives directly with 7-Zip
- Supports `shaders.xr`, `lanims.xr`, `senvironment.xr`, `gamemtl.xr` `particles.xr`, and `shaders_xrlc.xr`
- Two working modes: `ltx` for editable text views, `bin` for raw binary views

## 📦 Installation

1. Download the latest release from GitHub
2. Pick the DLL that matches your 7-Zip install:
   - `XR_x64.dll` for 64-bit 7-Zip (most installs)
   - `XR_x86.dll` only if you explicitly run 32‑bit 7‑Zip
3. Copy the DLL into your 7-Zip `Formats` directory (e.g., `C:\Program Files\7-Zip\Formats`). Create the `Formats` folder folder if it isn’t there.

## 🛠 Build

1. **Fetch submodules**
   ```pwsh
   git submodule update --init --recursive
   ```
2. **Configure & build**
   ```pwsh
   cmake -S . -B _build/x64 -G "Visual Studio 17 2022" -A x64
   cmake --build _build/x64 --config Release
   ```
   * Win32 build: replace `-A x64` with `-A Win32` and use `_build/Win32`.

   * Tested supported generators:
     - `Visual Studio 17 2022`
     - `Visual Studio 18 2026`

3. **Result**
   - `_build/x64/bin/Release/XR_x64.dll`
   - `_build/Win32/bin/Release/XR_x86.dll`

## 🧭 Usage in 7-Zip

Parameters:
- `xr_mode=ltx|bin` (default `ltx`)
  - `ltx`: shows supported data as editable text files and compiles edits back into the archive
  - `bin`: shows raw binary payloads for exact binary-level editing

Examples:
- Add to `Parameters` field: `xr_mode=ltx`
- `7z.exe`: `7z l shaders.xr -tXR -mxr_mode=ltx`
- `7z.exe`: `7z a shaders.xr .\BLENDERS\ .\CONSTANTS\ .\MATRICES\ -tXR -mxr_mode=ltx`
- `7z.exe`: `7z a particles.xr .\*.fg .\*.pe .\*.pg -tXR -mxr_mode=bin`

Archive properties shown in 7-Zip:
- `Format`: detected XR family (for example `XR shaders` or `XR particles`)
- `Mode`: current view mode (`ltx` or `bin`)

## 💡 Notes

- The generated control files `game_materials.ltx`, `particles.ltx` and `shaders_xrlc.ltx` can be edited, but they cannot be renamed or deleted because those names are virtual views created by the plugin.
- New archives are detected from the files you add. For example, adding `BLENDERS\...`, `CONSTANTS\...` and `MATRICES\...` creates a `shaders.xr` layout.

## 📂 Layout

- `CPP/7zip/Archive/Xr` - plugin sources
- `third_party/7zip` - bundled 7-Zip sources

## 📄 License

- Plugin-specific code: MIT (see `LICENSE`)
- Third-party code keeps its own licenses (see `NOTICE`)
