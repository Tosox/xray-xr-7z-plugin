# Games for Test-XrFiles.ps1. Copy this file to games.psd1 and set each Root; remove the
# games you don't have. The other paths are relative to Root and describe the game's layout:
#
#   Exe        the engine                       Cwd      its working directory ('' = Root)
#   AppData    where it writes logs and user.ltx
#   Config     default_controls.ltx inside the game's archives, the file the test marks
#   ConfigArchive  the archive that holds Config
#   Version    dbver of the marker archive
#   New        a new archive the game mounts after its own: the marker archive
#   XrArchives the archives that hold the game's .xr files, in the order the game mounts them
#   GameData   the folder of loose files ('gamedata'); its .xr files take precedence
#   LooseParticles  optional: the engine loads loose .pe and .pg files from GameData\particles
#   UserLtx    optional: written to AppData\user.ltx for the run
#   RunAsInvoker  optional: start the game without the administrator rights its exe asks for
@{
  soc = @{
    Root = 'C:\Games\S.T.A.L.K.E.R. Shadow of Chernobyl'
    Exe = 'bin\XR_3DA.exe'; Cwd = 'bin'; AppData = 'bin\appdata'
    Config = 'config\default_controls.ltx'; ConfigArchive = 'gamedata.dbb'; Version = '2947ww'
    New = 'gamedata.dbe'; XrArchives = @('gamedata.db0', 'gamedata.dba'); GameData = 'gamedata'
  }
  cs = @{
    Root = 'C:\Games\S.T.A.L.K.E.R. Clear Sky'
    Exe = 'bin\xrEngine.exe'; Cwd = ''; AppData = 'appdata'
    Config = 'configs\default_controls.ltx'; ConfigArchive = 'resources\configs.db'; Version = 'xdb'
    New = 'patches\xpatch_zz_xrtest.db'; XrArchives = @('resources\resources.db0', 'patches\xpatch_10.db'); GameData = 'gamedata'
    # Clear Sky only runs default_controls.ltx at startup when user.ltx says so
    UserLtx = 'default_controls'
  }
  cop = @{
    Root = 'C:\Games\S.T.A.L.K.E.R. Call of Pripyat'
    Exe = 'bin\xrEngine.exe'; Cwd = ''; AppData = 'appdata'
    Config = 'configs\default_controls.ltx'; ConfigArchive = 'resources\configs.db'; Version = 'xdb'
    New = 'patches\xpatch_zz_xrtest.db'; XrArchives = @('resources\resources.db0', 'patches\xpatch_02.db'); GameData = 'gamedata'
  }
  # Lost Alpha's exe asks for administrator rights; started elevated, the script couldn't stop it
  la = @{
    Root = 'C:\Games\S.T.A.L.K.E.R. Lost Alpha DC'
    Exe = 'bins\XR_3DA.exe'; Cwd = ''; AppData = 'appdata'
    Config = 'config\default_controls.ltx'; ConfigArchive = 'gamedata.db0'; Version = '2947ww'
    New = 'gamedata.db3'; XrArchives = @('gamedata.db1', 'mods\ladc_prm_weapon_pack.xdb0'); GameData = 'gamedata'
    RunAsInvoker = $true
  }
  gamma = @{
    Root = 'C:\Games\S.T.A.L.K.E.R. Gamma'
    Exe = 'bin\AnomalyDX11.exe'; Cwd = ''; AppData = 'appdata'
    Config = 'configs\default_controls.ltx'; ConfigArchive = 'db\configs\configs.db0'; Version = 'xdb'
    New = 'db\mods\zzz_xrtest.db0'; XrArchives = @('db\files.db0'); GameData = 'gamedata'
    LooseParticles = $true
  }
  rttn = @{
    Root = 'C:\Games\S.T.A.L.K.E.R. Road To The North'
    Exe = 'bin\xrEngine.exe'; Cwd = ''; AppData = 'appdata'
    Config = 'configs\default_controls.ltx'; ConfigArchive = 'database\config\configs.db'; Version = 'xdb'
    New = 'database\patch\zz_xrtest.db'; XrArchives = @('database\config\xr.db'); GameData = 'gamedata'
  }
  # default_controls.ltx is in configs.xdb0 and xtra.xdb0; the engine uses the later one
  deadair = @{
    Root = 'C:\Games\S.T.A.L.K.E.R. Dead Air'
    Exe = 'xrEngine.exe'; Cwd = ''; AppData = 'appdata'
    Config = 'configs\default_controls.ltx'; ConfigArchive = 'database\xtra.xdb0'; Version = 'xdb'
    New = 'database\zz_xrtest.xdb0'; XrArchives = @('database\configs.xdb0'); GameData = 'gamedata'
  }
  cotz = @{
    Root = 'C:\Games\S.T.A.L.K.E.R. Call of The Zone'
    Exe = 'bin\xrEngine.exe'; Cwd = ''; AppData = 'appdata'
    Config = 'configs\default_controls.ltx'; ConfigArchive = 'database\configs\configs.db'; Version = 'xdb'
    New = 'database\patchs\zz_xrtest.db'; XrArchives = @('database\configs\xr.db'); GameData = 'gamedata'
  }
  # Radiophobia 3 v1.18 (OGSR engine). Its engine can load loose particles, but its fsgame.ltx
  # doesn't set up $game_particles$.
  rp3 = @{
    Root = 'C:\Games\S.T.A.L.K.E.R. Radiophobia 3 v1.18'
    Exe = 'bin_x64\xrEngine.exe'; Cwd = ''; AppData = '_appdata_'
    Config = 'config\default_controls.ltx'; ConfigArchive = 'gamedata.db_base_configs'; Version = '2947ru'
    New = 'gamedata.db_zz_xrtest'; XrArchives = @('gamedata.db_base_configs'); GameData = 'gamedata'
  }
}
