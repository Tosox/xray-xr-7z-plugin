# Building and testing

## Build

1. **Fetch submodules**
   ```pwsh
   git submodule update --init --recursive
   ```
2. **Configure, build and test**
   ```pwsh
   cmake -S . -B _build/x64 -G "Visual Studio 17 2022" -A x64
   cmake --build _build/x64 --config Release
   ctest --test-dir _build/x64 -C Release
   ```
   * Win32 build: replace `-A x64` with `-A Win32` and use `_build/Win32`.
   * Tested generators: `Visual Studio 17 2022`, `Visual Studio 18 2026`.
   * The tests download GoogleTest during configuration. Pass `-DXR_BUILD_TESTS=OFF` to skip them.

3. **Result**
   - `_build/x64/bin/Release/XR_x64.dll`
   - `_build/Win32/bin/Release/XR_x86.dll`

### Linux

With gcc and CMake 3.21 or later:

```sh
git submodule update --init --recursive
cmake -S . -B _build/linux
cmake --build _build/linux --parallel
ctest --test-dir _build/linux
```

The result is `_build/linux/bin/XR_x64.so`. The release's `.so` is built on Ubuntu 24.04.

**Distribution notes:** no code or build step is specific to a distribution, CachyOS included. All
Linux-only parts are behind `#ifndef _WIN32` in the code and `if(NOT WIN32)` or `else()` in CMake.
Something that only one distribution needs should get a comment that names it, and a line here.

## Tests

- `ctest` runs the unit tests: every kind of file is built from its description, opened, shown
  as text, compiled back and updated through the same calls 7-Zip makes, along with damaged
  files and wrong text.
- To also run them against real game files, set `XR_TEST_FILES` to a semicolon-separated list of
  `.xr` files or folders, which are searched for `*.xr`. The game files are copyrighted and can't
  be kept in the repository; they are in the games' `.db` archives (open them with the
  [DB plugin](https://github.com/Tosox/xray-db-7z-plugin)) and in mods. For each file, the tests
  check that:
  - every entry is shown as text;
  - an update without changes, and saving each entry's text back over it, give the original bytes;
  - a new file built from the texts shows the same texts again (and, for all kinds but shaders and
    particles, has the original bytes);
  - for particles, that compiling each effect's actions gives the stored action list, wherever the
    list belongs to the actions.

  ```pwsh
  $env:XR_TEST_FILES = "C:\Games\STALKER\unpacked;C:\Software\X-Ray CoP SDK\editors\gamedata"
  ctest --test-dir _build/x64 -C Release --output-on-failure
  ```
- To check that installed games load the `.xr` files the plugin writes, see
  [`tests/game`](../tests/game/README.md).

## Layout

- `CPP/7zip/Archive/Xr` - plugin sources
  - `XrHandler.*`, `XrHandlerOut.cpp` - the 7-Zip handler: listing, extraction, properties, updating
  - `XrFormat.*` - the kinds of files, entries, names, and the code they share
  - `XrText.*`, `XrChunks.*` - the text form (INI-like, exact numbers) and binary chunks
  - `XrParticles.cpp`, `XrParticleActions.*` - `particles.xr`, and its actions and their compiler
  - `XrGameMtl.cpp`, `XrShaders.cpp`, `XrLanims.cpp`, `XrSenvironment.cpp`, `XrShadersXrlc.cpp` - the other kinds
  - `XrRegister.cpp` - format registration and the options for the fork's dialog
  - `XrExports.cpp`, `Xr.def` (Windows), `Xr.map` (Linux) - what the plugin exports
  - `Cp1251.*` - the code page of the names and texts
- `docs/xr-format.md` - description of the file formats
- `tests` - unit tests (GoogleTest); `tests/game` - tests against installed games
- `third_party/7zip` - upstream 7‑Zip sources
