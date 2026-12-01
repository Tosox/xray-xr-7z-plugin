# Tests against installed games

`Test-XrFiles.ps1` checks that the real X-Ray engines load `.xr` files written by the plugin.
The unit and real-file tests can't show that: they only show that the plugin gives back the
bytes it read, not that a game accepts what the plugin compiles. Run it before a release, or
after a change to how `.xr` files are written.

It needs the games installed and a desktop session, so it is not part of `ctest` or CI.

## How it works

The engines load loose files from `gamedata` before those in their archives, so each case puts
the `.xr` files it tests there. To see that the game got far enough, a marker archive holds a
marked copy of the game's `default_controls.ltx`: it ends with an unknown console command,
which the engine logs, and `quit`. The engine runs that file early but quits only after it has
created the render device, and by then it has loaded every `.xr` file. A case passes when:

- the marker is in the log,
- the game exits by itself,
- the log ends with a clean shutdown ("Destroying Direct3D") and has no crash ("stack trace:",
  "FATAL ERROR").

The control cases put a broken file where the others put a good one. They show that the game
reads the files a case puts there; without them, a game that ignored `gamedata` would pass every
case. They pass when the game does **not** shut down cleanly: a crash or an error. A game that
loads normally or doesn't react within the timeout fails them.

| Case | What it puts into `gamedata` | Passes when |
|---|---|---|
| `rebuilt` | every `.xr` file of the game, rebuilt by the plugin from its extracted text alone (leftover bytes are zeros, particle actions compiled by the plugin) | the game loads and quits cleanly |
| `edited` | every `.xr` file with one entry changed through its text | the same |
| `control` | a cut-off `shaders.xr` | the game crashes or reports an error |
| `loose` | every effect and group of `particles.xr` as a loose `.pe` or `.pg` in `gamedata\particles` | the game loads and quits cleanly |
| `loose-control` | the same plus one broken `.pe` | the game crashes or reports an error |

The `loose` cases only run for games with `LooseParticles = $true`: engines that load loose
particles, with a `$game_particles$` folder in their `fsgame.ltx`.

The edited values are small (a friction of 0.75, a frame rate of 12.5, ...): the test shows that
the game loads the changed file, not that the change looks right in the game.

## What it changes in a game folder

While a case runs, it:
- adds the marker archive to the folder the game mounts patches from;
- adds `.xr` files to `gamedata`, and `.pe`/`.pg` files to `gamedata\particles`, creating the
  folders if needed;
- creates `user.ltx` in the game's appdata folder (Clear Sky only);
- replaces the game's logs.

The control cases make some engines write a crash report (`XRayEngine_error_report_*.zip`) into
`%TEMP%`; the script leaves them there.

Every file it changes is backed up into the work folder first. Afterwards it is restored and
checked against the original SHA-256 hashes, and the folders it created are removed.

## Running it

1. Build the plugin (`_build/x64/bin/Release/XR_x64.dll`) and install 64-bit 7-Zip with the
   [DB plugin](https://github.com/Tosox/xray-db-7z-plugin), which the script uses to read the
   game's archives and write the marker archive. The script makes its own copy of 7-Zip with
   the built plugin, so an installed `XR_x64.dll` is never tested by mistake.
2. Copy `games.example.psd1` to `games.psd1` (ignored by git), set each `Root`, and remove the
   games you don't have.
3. Close the games, then run:
   ```pwsh
   .\tests\game\Test-XrFiles.ps1 -Game cop -Case rebuilt
   .\tests\game\Test-XrFiles.ps1 -Game all              # every game, every case
   ```
   Each case takes up to 45 s (`-TimeoutSec`). The script exits with 0 only if every case
   passes. The game logs of each run are kept in `%TEMP%\xr-game-tests\logs\<date-time>`.

Lost Alpha's exe asks for administrator rights. With `RunAsInvoker = $true` in its entry, the
script starts it without them, so it can stop the game and close its error windows.

Other parameters: `-Plugin` (another DLL), `-SevenZip` (the folder with `7z.exe` and `7z.dll`),
`-DbPlugin` (default: `XDB_x64.dll` in its `Formats` folder), `-Config`, `-WorkRoot` (default
`%TEMP%\xr-game-tests`).

## If a run was interrupted

When the console is closed or the PC loses power during a case, the game folder may still hold
the test files. The backups and `manifest.json` stay in `%TEMP%\xr-game-tests\<game>`, and the
script won't start another case on that game until they are restored:

```pwsh
.\tests\game\Test-XrFiles.ps1 -Game cop -Restore
```
