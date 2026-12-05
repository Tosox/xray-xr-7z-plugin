<#
.SYNOPSIS
  Checks that installed S.T.A.L.K.E.R. games load .xr files written by the xr plugin.

.DESCRIPTION
  Each case puts .xr files written by the plugin into the game's gamedata folder, where they take
  precedence over those in the game's archives, and a marker archive with a marked copy of the
  game's default_controls.ltx: an unknown console command (the engine logs it) followed by
  "quit". The engine runs that config early, but quits only after it has created the render
  device, which loads shaders, particles and light animations (materials and sound environments
  load before). So a case passes when the marker is in the log, the game exits by itself, and the
  log ends with a clean shutdown ("Destroying Direct3D"), without a crash.

    rebuilt        every .xr file of the game, rebuilt by the plugin from its extracted text
                   alone: bytes the SDK left uninitialized are zeros, particle action lists are
                   compiled by the plugin
    edited         every .xr file with one entry changed through its text, compiled by the plugin
    control        a cut-off shaders.xr: the game must not shut down cleanly. This shows that
                   the game reads the .xr files of gamedata at all.
    loose          (LooseParticles games) every effect and group of particles.xr as a loose
                   .pe or .pg file in gamedata\particles, as the plugin extracts them
    loose-control  the same plus one broken .pe: the game must not shut down cleanly. This shows
                   that the game reads the loose files.

  Every file a case changes is backed up first and restored afterwards, verified by SHA-256;
  folders it creates are removed. See README.md before running it.
#>
param(
  [Parameter(Mandatory)] [string]$Game,   # a key of the config, or "all"
  [ValidateSet("all", "rebuilt", "edited", "control", "loose", "loose-control")] [string]$Case = "all",
  [string]$Config,     # default: games.psd1 next to this script
  [string]$Plugin,     # default: the Release build of XR_x64.dll
  [string]$SevenZip = (Join-Path $env:ProgramFiles "7-Zip"),   # folder with 7z.exe and 7z.dll
  [string]$DbPlugin,   # the DB plugin, for the game's archives; default: XDB_x64.dll in SevenZip\Formats
  [string]$WorkRoot = (Join-Path $env:TEMP "xr-game-tests"),
  [int]$TimeoutSec = 45,
  [switch]$Restore   # restore the files of an interrupted run, then exit
)

$ErrorActionPreference = "Stop"
# Windows PowerShell leaves $PSScriptRoot empty in parameter defaults under -File.
if (-not $Config) { $Config = Join-Path $PSScriptRoot "games.psd1" }
if (-not $Plugin) { $Plugin = Join-Path $PSScriptRoot "..\..\_build\x64\bin\Release\XR_x64.dll" }
if (-not $DbPlugin) { $DbPlugin = Join-Path $SevenZip "Formats\XDB_x64.dll" }
$AllCases = @("rebuilt", "edited", "control", "loose", "loose-control")
$LooseCases = @("loose", "loose-control")
$Cp1251 = [Text.Encoding]::GetEncoding(1251)
# the game logs of this run, so they're never mixed up with an earlier one
$LogRoot = Join-Path $WorkRoot ("logs\" + (Get-Date -Format "yyyyMMdd-HHmmss"))

Add-Type @"
using System; using System.Collections.Generic; using System.Runtime.InteropServices; using System.Text;
public static class GameWindows {
  delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  // "class|title" of each visible top-level window of a process
  public static List<string> Of(int pid) {
    var r = new List<string>();
    EnumWindows((h, l) => {
      uint p; GetWindowThreadProcessId(h, out p);
      if (p == pid && IsWindowVisible(h)) {
        var t = new StringBuilder(256); var c = new StringBuilder(256);
        GetWindowText(h, t, 256); GetClassName(h, c, 256);
        r.Add(c + "|" + t);
      }
      return true; }, IntPtr.Zero);
    return r;
  }
  [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr SendMessageTimeout(IntPtr h, uint m, IntPtr w, StringBuilder l, uint f, uint t, out IntPtr r);
  // The texts inside the titled dialog boxes of a process, one per line. WM_GETTEXT, as
  // GetWindowText can't read the controls of another process.
  public static string DialogText(int pid) {
    var r = new StringBuilder();
    EnumWindows((h, l) => {
      uint p; GetWindowThreadProcessId(h, out p);
      var c = new StringBuilder(256); GetClassName(h, c, 256);
      var t = new StringBuilder(256); GetWindowText(h, t, 256);
      if (p == pid && IsWindowVisible(h) && c.ToString() == "#32770" && t.Length > 0) {
        EnumChildWindows(h, (ch, l2) => {
          var s = new StringBuilder(4096); IntPtr res;
          SendMessageTimeout(ch, 0x000D, (IntPtr)4096, s, 2, 1000, out res);
          if (s.Length > 0) r.AppendLine(s.ToString());
          return true; }, IntPtr.Zero);
      }
      return true; }, IntPtr.Zero);
    return r.ToString();
  }
}
"@

# ---- setup ---------------------------------------------------------------------------

function Read-Games {
  if (-not (Test-Path -LiteralPath $Config)) { throw "no $Config; copy games.example.psd1 to games.psd1 and set each Root" }
  $games = Import-PowerShellDataFile -LiteralPath $Config
  foreach ($key in $games.Keys) {
    foreach ($field in "Root", "Exe", "AppData", "Config", "ConfigArchive", "Version", "New", "XrArchives", "GameData") {
      if (-not $games[$key][$field]) { throw "games.psd1: '$key' has no $field" }
    }
  }
  $games
}

# A private portable 7-Zip with the plugin under test and the DB plugin, so an installed xr
# plugin is never used.
function New-SevenZip {
  $dir = Join-Path $WorkRoot "7zip"
  foreach ($f in (Join-Path $SevenZip "7z.exe"), (Join-Path $SevenZip "7z.dll"), $Plugin, $DbPlugin) {
    if (-not (Test-Path -LiteralPath $f)) { throw "not found: $f" }
  }
  New-Item -ItemType Directory -Force (Join-Path $dir "Formats") | Out-Null
  Copy-Item -LiteralPath (Join-Path $SevenZip "7z.exe"), (Join-Path $SevenZip "7z.dll") $dir -Force
  Copy-Item -LiteralPath $Plugin, $DbPlugin (Join-Path $dir "Formats") -Force
  Join-Path $dir "7z.exe"
}

function Invoke-SevenZip($dir, [string[]]$arguments) {
  Push-Location -LiteralPath $dir
  try { $out = & $script:Zip @arguments 2>&1 } finally { Pop-Location }
  if (($out -join "`n") -notmatch "Everything is Ok") { throw "7-Zip failed ($($arguments -join ' ')): $out" }
}

# ---- backup and restore --------------------------------------------------------------

# Copies everything a case may change into (work) and writes manifest.json there.
function Backup-Files($g, $work, [string[]]$xrNames) {
  $root = $g.Root
  $gameData = Join-Path $root $g.GameData
  $paths = @((Join-Path $root $g.New), (Join-Path $root "$($g.AppData)\user.ltx")) +
      @($xrNames | ForEach-Object { Join-Path $gameData $_ })
  $i = 0
  $files = foreach ($path in $paths) {
    $entry = [ordered]@{ Path = $path; Existed = (Test-Path -LiteralPath $path); Hash = $null; Backup = $null }
    if ($entry.Existed) {
      $entry.Hash = (Get-FileHash -LiteralPath $path).Hash
      $entry.Backup = Join-Path $work ("backup_" + ($i++) + "_" + [IO.Path]::GetFileName($path))
      Copy-Item -LiteralPath $path $entry.Backup
    }
    [pscustomobject]$entry
  }
  # folders a case may create; they are removed if they didn't exist
  $dirs = foreach ($path in $gameData, (Join-Path $gameData "particles")) {
    [pscustomobject]@{ Path = $path; Existed = (Test-Path -LiteralPath $path) }
  }
  $logDir = Join-Path $root "$($g.AppData)\logs"
  $manifest = [pscustomobject]@{
    Files = @($files); Dirs = @($dirs); LogDir = $logDir; LogsExisted = (Test-Path -LiteralPath $logDir)
    LogsBackup = (Join-Path $work "logs")
  }
  if ($manifest.LogsExisted) { Copy-Item -LiteralPath $logDir $manifest.LogsBackup -Recurse }
  $manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $work "manifest.json")
  $manifest
}

# Puts every file back as it was; returns $true if all of them are verified.
function Restore-Files($manifest) {
  foreach ($e in $manifest.Files) {
    if ($e.Existed) { Copy-Item -LiteralPath $e.Backup $e.Path -Force }
    elseif (Test-Path -LiteralPath $e.Path) { Remove-Item -LiteralPath $e.Path -Force }
  }
  # deepest first
  foreach ($d in @($manifest.Dirs) | Sort-Object { $_.Path.Length } -Descending) {
    if (-not $d.Existed -and (Test-Path -LiteralPath $d.Path)) { Remove-Item -LiteralPath $d.Path -Recurse -Force }
  }
  if (Test-Path -LiteralPath $manifest.LogDir) { Remove-Item -LiteralPath $manifest.LogDir -Recurse -Force }
  if ($manifest.LogsExisted) { Copy-Item -LiteralPath $manifest.LogsBackup $manifest.LogDir -Recurse }

  $ok = $true
  foreach ($e in $manifest.Files) {
    if ($e.Existed -and (Get-FileHash -LiteralPath $e.Path).Hash -ne $e.Hash) { $ok = $false; Write-Warning "restore mismatch: $($e.Path)" }
    if (-not $e.Existed -and (Test-Path -LiteralPath $e.Path)) { $ok = $false; Write-Warning "restore leftover: $($e.Path)" }
  }
  foreach ($d in $manifest.Dirs) {
    if (-not $d.Existed -and (Test-Path -LiteralPath $d.Path)) { $ok = $false; Write-Warning "restore leftover: $($d.Path)" }
  }
  $ok
}

# The engine runs under the name of its exe. An elevated engine can't be killed from a normal
# user process (access denied), so wait for the user to close it: restoring needs the files
# unlocked. RunAsInvoker in games.psd1 avoids this for games whose exe asks for elevation.
function Stop-Engine($g) {
  $name = [IO.Path]::GetFileNameWithoutExtension($g.Exe)
  Get-Process -Name $name -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
  for ($i = 0; $i -lt 10 -and (Get-Process -Name $name -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Milliseconds 500 }
  if (Get-Process -Name $name -ErrorAction SilentlyContinue) {
    Write-Host "  could not stop $name; close the game to continue"
    while (Get-Process -Name $name -ErrorAction SilentlyContinue) { Start-Sleep 1 }
    Start-Sleep 1
  }
}

# ---- test files ----------------------------------------------------------------------

# The game's .xr files as it loads them: from its archives, later ones replacing earlier ones.
function Get-GameXrFiles($g, $dir) {
  New-Item -ItemType Directory -Force $dir | Out-Null
  foreach ($a in $g.XrArchives) {
    & $script:Zip e -y -txdb "-o$dir" (Join-Path $g.Root $a) "*.xr" *> $null
  }
  @(Get-ChildItem -LiteralPath $dir -Filter *.xr | ForEach-Object Name)
}

# The marker archive: a marked copy of the game's default_controls.ltx.
function New-MarkerArchive($g, $work, $marker) {
  & $script:Zip e -y -txdb "-o$work\orig" (Join-Path $g.Root $g.ConfigArchive) $g.Config *> $null
  $origPath = Join-Path "$work\orig" ([IO.Path]::GetFileName($g.Config))
  if (-not (Test-Path -LiteralPath $origPath)) { throw "could not extract $($g.Config) from $($g.ConfigArchive)" }
  $original = [IO.File]::ReadAllText($origPath, $Cp1251)
  $stage = Join-Path $work "marker"
  $file = Join-Path $stage $g.Config
  New-Item -ItemType Directory -Force (Split-Path $file) | Out-Null
  [IO.File]::WriteAllText($file, $original.TrimEnd() + "`r`n" + $marker + "`r`nquit`r`n", $Cp1251)
  $target = Join-Path $g.Root $g.New
  New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
  Invoke-SevenZip $stage @("a", "-txdb", $target, $g.Config, "-mdbver=$($g.Version)")
}

# A new .xr file built from nothing but the texts the plugin extracts from (source).
function New-RebuiltXr($source, $target, $work) {
  $texts = Join-Path $work ("texts_" + [IO.Path]::GetFileNameWithoutExtension($source))
  & $script:Zip x -y -txr "-o$texts" $source *> $null
  if (-not (Get-ChildItem -LiteralPath $texts -Recurse -File)) { throw "no texts from $source" }
  Invoke-SevenZip $texts @("a", "-txr", $target, "*")
}

# The paths of an .xr file's entries.
function Get-Entries($xr) {
  @(& $script:Zip l -slt -txr $xr | Select-String "^Path = " | Select-Object -Skip 1 | ForEach-Object { "$_".Substring(7) })
}

# Changes one value of one entry through its text: (entryFilter) picks the entry, (pattern) the
# line, (replacement) its new text. Checks that the change is in the file afterwards.
function Edit-Xr($xr, $work, $entryFilter, $pattern, $replacement) {
  $stage = Join-Path $work ("edit_" + [IO.Path]::GetFileNameWithoutExtension($xr))
  foreach ($entry in Get-Entries $xr | Where-Object { $_ -like $entryFilter }) {
    & $script:Zip e -y -txr "-o$stage" $xr $entry *> $null
    $file = Join-Path $stage ([IO.Path]::GetFileName($entry))
    $text = [IO.File]::ReadAllText($file, $Cp1251)
    if ($text -notmatch $pattern) { continue }
    $edited = ([regex]$pattern).Replace($text, $replacement, 1)
    $place = Join-Path $stage "place"
    New-Item -ItemType Directory -Force (Join-Path $place (Split-Path $entry)) | Out-Null
    [IO.File]::WriteAllText((Join-Path $place $entry), $edited, $Cp1251)
    Invoke-SevenZip $place @("u", "-txr", $xr, $entry)
    $check = & $script:Zip e -so -txr $xr $entry
    if (($check -join "`n") -notmatch [regex]::Escape(($replacement -replace '\$\d', ''))) { throw "the edit of $entry isn't in $xr" }
    return $entry
  }
  throw "no entry of $xr matches $entryFilter and $pattern"
}

# One change per kind of file, each one that the plugin must compile.
function Edit-GameXr($name, $xr, $work) {
  switch -Wildcard ($name) {
    "gamemtl.xr"       { Edit-Xr $xr $work "*.ltx" "(?m)^friction = .*$" "friction = 0.75" }
    "lanims.xr"        { Edit-Xr $xr $work "*.ltx" "(?m)^fps = .*$" "fps = 12.5" }
    "senvironment*.xr" { Edit-Xr $xr $work "*.ltx" "(?m)^decay_time = .*$" "decay_time = 1.25" }
    "shaders.xr"       { Edit-Xr $xr $work "blenders*.ltx" "(?m)^computer = .*$" "computer = XRTEST" }
    "shaders_xrlc.xr"  { Edit-Xr $xr $work "*.ltx" "(?m)^lm_density = .*$" "lm_density = 0.5" }
    # an action's float, so its list is compiled again
    "particles*.xr"    { Edit-Xr $xr $work "*.pe" "(?m)^flt_0000 = [^;\r\n]*" "flt_0000 = 0.375 " }
  }
}

# ---- the game ------------------------------------------------------------------------

# Starts the game and waits until it exits, logs a fatal error or shows an error window.
function Invoke-Game($g, $logDir) {
  if (Test-Path -LiteralPath $logDir) { Get-ChildItem -LiteralPath $logDir -Filter "xray_*.log" | Remove-Item -Force }
  $cwd = if ($g.Cwd) { Join-Path $g.Root $g.Cwd } else { $g.Root }
  # Windows skips the exe's request for elevation when this is set at launch
  if ($g.RunAsInvoker) { $env:__COMPAT_LAYER = "RunAsInvoker" }
  try { $proc = Start-Process -FilePath (Join-Path $g.Root $g.Exe) -WorkingDirectory $cwd -ArgumentList "-nointro" -PassThru }
  finally { if ($g.RunAsInvoker) { Remove-Item Env:__COMPAT_LAYER -ErrorAction SilentlyContinue } }
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $started = Get-Date
  $run = [pscustomobject]@{ StopReason = "timeout"; Seconds = 0; Windows = @{}; Log = ""; ExitCode = $null; DialogText = "" }
  while ($sw.Elapsed.TotalSeconds -lt $TimeoutSec) {
    Start-Sleep -Milliseconds 500
    if ($proc.HasExited) { $run.ExitCode = $proc.ExitCode; $run.StopReason = "exited (code $($proc.ExitCode))"; break }
    $windows = [GameWindows]::Of($proc.Id)
    foreach ($w in $windows) { $run.Windows[$w] = $true }
    # a titled dialog box (the untitled #32770 is the splash screen) or a crash reporter
    $dialog = $windows | Where-Object { $_ -match "^#32770\|.+|error|crash|bugtrap|fatal" } | Select-Object -First 1
    if ($dialog) {
      # BugTrap fills in the error details a moment after its window appears
      for ($i = 0; $i -lt 10; $i++) {
        Start-Sleep -Milliseconds 300
        $run.DialogText = [GameWindows]::DialogText($proc.Id)
        if ($run.DialogText -match "Expression|Description") { break }
      }
      $run.StopReason = "dialog: $dialog"; break
    }
    # Windows' own crash report runs in a process of its own
    $report = @(Get-Process -Name WerFault -ErrorAction SilentlyContinue | Where-Object { try { $_.StartTime -gt $started -and $_.MainWindowTitle } catch { $false } })
    if ($report) {
      $run.StopReason = "Windows crash report"
      $report | Stop-Process -Force -ErrorAction SilentlyContinue
      break
    }
    $log = Get-ChildItem -LiteralPath $logDir -Filter "xray_*.log" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($log -and $log.Length -gt 0 -and (Get-Content -LiteralPath $log.FullName -Raw -ErrorAction SilentlyContinue) -match "FATAL ERROR") {
      $run.StopReason = "fatal error in the log"; break
    }
  }
  $run.Seconds = [Math]::Round($sw.Elapsed.TotalSeconds, 1)
  Stop-Engine $g
  $log = Get-ChildItem -LiteralPath $logDir -Filter "xray_*.log" -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($log) { $run.Log = Get-Content -LiteralPath $log.FullName -Raw }
  $run
}

# The lines from the first FATAL ERROR on, joined, or $null.
function Get-FatalError($log) {
  $lines = $log -split "`n"
  $at = [array]::FindIndex($lines, [Predicate[string]]{ param($l) $l -match "FATAL ERROR" })
  if ($at -lt 0) { return $null }
  ($lines[$at..([Math]::Min($at + 8, $lines.Count - 1))] | Where-Object { $_.Trim() } | ForEach-Object { $_.Trim() }) -join " | "
}

# "Expression: ..., Description: ..." from an engine error, or its first line.
function Get-ErrorSummary($text) {
  $parts = foreach ($field in "Expression", "Description", "Arguments") {
    if ($text -match "(?m)^\s*(\[error\])?$field\s*:\s*(.+?)\s*$" -and $Matches[2] -ne "<no expression>") { "${field}: $($Matches[2])" }
  }
  if ($parts) { return $parts -join ", " }
  (($text -split "`n") | Where-Object { $_.Trim() } | Select-Object -First 1).Trim()
}

# Whether the log shows a crash: X-Ray's crash handler writes a stack trace, the debug engines
# a FATAL ERROR.
function Test-Crash($log) { $log -match "stack trace:|FATAL ERROR" }

# Whether the engine shut down after creating the render device, so after loading the .xr files.
function Test-CleanShutdown($log) { ($log -match "Destroying Direct3D") -and -not (Test-Crash $log) }

# How a control case ended. Every outcome but the first two means the engine stopped on the
# broken file, which is what these cases need to see.
function Get-ControlOutcome($run, $fatal) {
  if (Test-CleanShutdown $run.Log) { return "loaded normally" }
  # The crash handler's dialog waits for a click, so a crash can also end in a timeout
  if ($run.Log -match "stack trace:") { return "engine crashed (stack trace in the log)" }
  if ($run.StopReason -eq "timeout") { return "no reaction" }
  $text = "$($run.DialogText)`n$fatal"
  if ($run.ExitCode -eq -1073741819 -or $text -match "access violation|unhandled exception") { return "engine crashed (access violation)" }
  if ($run.StopReason -eq "Windows crash report") { return "engine crashed (Windows crash report)" }
  if ($run.DialogText.Trim() -or $fatal) { return "engine error: " + (Get-ErrorSummary $text.Trim()) }
  if ($null -ne $run.ExitCode) { return "engine stopped (exit code $($run.ExitCode))" }
  "no reaction"
}

# ---- one case ------------------------------------------------------------------------

function Invoke-Case($key, $g, $case) {
  $work = Join-Path $WorkRoot $key
  if (Test-Path -LiteralPath (Join-Path $work "manifest.json")) {
    throw "an earlier run on '$key' was interrupted; run with -Restore -Game $key first"
  }
  if (Get-Process -Name ([IO.Path]::GetFileNameWithoutExtension($g.Exe)) -ErrorAction SilentlyContinue) {
    throw "'$key' is running; close it first"
  }
  if (Test-Path -LiteralPath (Join-Path $g.Root $g.New)) { throw "$($g.New) already exists in '$key'; refusing to overwrite it" }
  $userLtx = Join-Path $g.Root "$($g.AppData)\user.ltx"
  if ($g.UserLtx -and (Test-Path -LiteralPath $userLtx)) { throw "$userLtx exists; refusing to replace it" }
  $gameData = Join-Path $g.Root $g.GameData
  if ($LooseCases -contains $case -and (Test-Path -LiteralPath (Join-Path $gameData "particles"))) {
    throw "$($g.GameData)\particles exists in '$key'; refusing to change it"
  }

  if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }   # no manifest: nothing to restore
  New-Item -ItemType Directory -Force $work | Out-Null
  # read the game's files before anything is changed
  $names = Get-GameXrFiles $g "$work\xr"
  if (-not $names) { throw "no .xr files in $($g.XrArchives -join ', ')" }
  $manifest = Backup-Files $g $work $names
  try {
    $marker = "xr_plugin_test_${key}_$(Get-Random -Maximum 99999)"
    New-MarkerArchive $g $work $marker
    New-Item -ItemType Directory -Force $gameData | Out-Null
    $detail = @()
    switch ($case) {
      "rebuilt" {
        foreach ($n in $names) { New-RebuiltXr "$work\xr\$n" (Join-Path $gameData $n) $work }
        $detail += "rebuilt: " + ($names -join ", ")
      }
      "edited" {
        $edits = foreach ($n in $names) {
          $target = Join-Path $gameData $n
          Copy-Item -LiteralPath "$work\xr\$n" $target
          "$n`: " + (Edit-GameXr $n $target $work)
        }
        $detail += "edited: " + ($edits -join "; ")
      }
      "control" {
        $bytes = [IO.File]::ReadAllBytes("$work\xr\shaders.xr")
        [IO.File]::WriteAllBytes((Join-Path $gameData "shaders.xr"), $bytes[0..([int]($bytes.Length / 2))])
      }
      default {   # the loose cases
        if (-not $g.LooseParticles) { return [pscustomobject]@{ Game = $key; Case = $case; Result = "SKIP"; Outcome = ""; Detail = "no loose particles in this game" } }
        $particles = Join-Path $gameData "particles"
        & $script:Zip x -y -txr "-o$particles" "$work\xr\particles.xr" *> $null
        $count = @(Get-ChildItem -LiteralPath $particles -Recurse -File).Count
        $detail += "$count loose .pe and .pg files"
        if ($case -eq "loose-control") {
          # max_particles and action_count are missing
          [IO.File]::WriteAllText((Join-Path $particles "xr_test_broken.pe"), "[_effect]`r`nversion = 1`r`nflags = 0`r`n", $Cp1251)
        }
      }
    }
    if ($g.UserLtx) { Set-Content -LiteralPath $userLtx $g.UserLtx -Encoding ascii }

    $run = Invoke-Game $g $manifest.LogDir
    $hasMarker = $run.Log -match [regex]::Escape($marker)
    $exited = $run.StopReason -like "exited*"
    $fatal = Get-FatalError $run.Log
    $control = $case -eq "control" -or $case -eq "loose-control"
    $clean = Test-CleanShutdown $run.Log
    $outcome = if ($control) { Get-ControlOutcome $run $fatal } else { "" }
    $pass = if ($control) { $outcome -ne "loaded normally" -and $outcome -ne "no reaction" } else { $hasMarker -and $exited -and $clean }
    $detail += "$($run.StopReason) after $($run.Seconds) s; marker: $hasMarker; clean shutdown: $clean"
    if ($outcome) { $detail += "outcome: $outcome" }
    if ($fatal -and -not $control) { $detail += "log: $fatal" }
    if (-not $pass) { $detail += "windows: " + (($run.Windows.Keys | Sort-Object) -join "; ") }
    if ($run.Log) {
      New-Item -ItemType Directory -Force $LogRoot | Out-Null
      Set-Content -LiteralPath (Join-Path $LogRoot "$key-$case.log") $run.Log
    }
    [pscustomobject]@{ Game = $key; Case = $case; Result = $(if ($pass) { "PASS" } else { "FAIL" }); Outcome = $outcome; Detail = $detail -join "`n    " }
  }
  finally {
    Stop-Engine $g
    if (Restore-Files $manifest) { Remove-Item -LiteralPath $work -Recurse -Force }
    else { Write-Warning "'$key' was NOT fully restored; the backups are in $work" }
  }
}

# ---- main ----------------------------------------------------------------------------

$games = Read-Games
$keys = if ($Game -eq "all") { @($games.Keys | Sort-Object) } else { @($Game) }
foreach ($key in $keys) { if (-not $games.ContainsKey($key)) { throw "no game '$key' in $Config" } }
New-Item -ItemType Directory -Force $WorkRoot | Out-Null

if ($Restore) {
  foreach ($key in $keys) {
    $work = Join-Path $WorkRoot $key
    $file = Join-Path $work "manifest.json"
    if (-not (Test-Path -LiteralPath $file)) { "${key}: nothing to restore"; continue }
    Stop-Engine $games[$key]
    if (Restore-Files (Get-Content -LiteralPath $file -Raw | ConvertFrom-Json)) { Remove-Item -LiteralPath $work -Recurse -Force; "${key}: restored and verified" }
    else { "${key}: NOT fully restored; the backups are in $work" }
  }
  return
}

$script:Zip = New-SevenZip
$cases = if ($Case -eq "all") { $AllCases } else { @($Case) }
$results = @()
foreach ($key in $keys) {
  foreach ($c in $cases) {
    if ($LooseCases -contains $c -and -not $games[$key].LooseParticles) { continue }
    Write-Host "$key / $c"
    try { $r = Invoke-Case $key $games[$key] $c }
    catch {
      # go on with the next case only if this one left the game as it was
      if (Test-Path -LiteralPath (Join-Path $WorkRoot "$key\manifest.json")) { throw }
      $r = [pscustomobject]@{ Game = $key; Case = $c; Result = "ERROR"; Outcome = ""; Detail = "$_" }
    }
    Write-Host "  $($r.Result): $($r.Detail)"
    $results += $r
  }
}
$results | Format-Table Game, Case, Result, Outcome -AutoSize
if (Test-Path -LiteralPath $LogRoot) { "game logs: $LogRoot" }
$failed = @($results | Where-Object { $_.Result -ne "PASS" }).Count
"$($results.Count - $failed) of $($results.Count) passed"
exit $(if ($failed) { 1 } else { 0 })
