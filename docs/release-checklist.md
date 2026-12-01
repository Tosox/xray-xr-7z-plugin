# Release checklist

What to check before a release, once the changes are merged into `master`. The automated parts
come first; the rest are checks in 7-Zip that no test covers.

## 1. Tests

- [ ] CI is green on `master` (x64 and Win32 builds, `ctest`).
- [ ] `ctest` passes locally with `XR_TEST_FILES` set to real `.xr` files of every kind, ideally
      from several games (see [building.md](building.md#tests)).
- [ ] `tests\game\Test-XrFiles.ps1 -Game all` passes in every game you have
      (see [`tests/game`](../tests/game/README.md)).

## 2. In 7-Zip

Use a portable 7-Zip with the built `XR_x64.dll` in its `Formats` folder, next to the DB plugin's
`XDB_x64.dll`. Check stock 7-Zip and the [Tosox/7zip](https://github.com/Tosox/7zip) fork.

**Reading**
- [ ] `7z i` lists both formats, `xdb` and `xr`.
- [ ] A file of each kind opens; Properties shows **XR-Type**; Test reports no errors.
- [ ] A renamed copy (`particles.xr.bak`) opens; an `.ltx` config doesn't open as `.xr`.

**Editing in place** (7-Zip File Manager)
- [ ] An F4 edit of a material, a blender and a particle effect is there after reopening.
- [ ] A rename (F2) of a material renames its pairs; a delete removes the entry.
- [ ] A rename onto a name already in use is refused with "Cannot create a file when that file
      already exists", and nothing is lost.
- [ ] A text with a typo is refused with "The data is invalid", and the file is unchanged.

**Creating** (Add to Archive, format `xr`)
- [ ] Extracted `.pe`/`.pg` files packed into a new file give the same texts when reopened.
- [ ] Stock only: another "Number of CPU threads" or compression level gives no error.
- [ ] Fork only: compression level, CPU threads, both memory rows and Split to volumes are greyed
      out, and there is no **Format options...** button.

## 3. Release

- [ ] The README matches the release: supported files, limitations.
- [ ] `CHANGELOG.md` has a `## <tag>` section (e.g. `## v1.0.0`) that lists every change users
      will notice, breaking ones first. It becomes the release notes.
- [ ] `project(xr_plugin VERSION ...)` in `CMakeLists.txt` matches the tag without the `v`.
- [ ] Run the **Create Release** workflow (Actions) on `master` with the new tag, e.g. `v1.0.0`.
      It stops if it runs on another branch, the version doesn't match, the changelog has no
      section for the tag, or a file is missing from the zip.
- [ ] The release shows the changelog section and a zip with `bin\XR_x64.dll`, `bin\XR_x86.dll`,
      `LICENSE`, `NOTICE` and `licenses\`.
- [ ] The DLL's file properties (Details tab) show the new version.
