@echo off
setlocal EnableExtensions DisableDelayedExpansion

set "UE_VER=%~1"
if not defined UE_VER set "UE_VER=5.5"

rem Use a fresh package directory. BuildPlugin clears the directory passed to it.
set "STAMP="
for /f %%I in ('powershell.exe -NoProfile -NonInteractive -Command "if ($env:UE_VER -match '^5\.\d+$') { Get-Date -Format yyyyMMdd-HHmmssfff }"') do set "STAMP=%%I"
if not defined STAMP (
    echo Usage: BuildPlugin.bat 5.9 [PackageRoot]
    exit /b 1
)

rem Launcher installations do not always have a registry entry for every version.
set "UE_DIR="
for /f "tokens=2,*" %%A in ('reg.exe query "HKLM\SOFTWARE\EpicGames\Unreal Engine\%UE_VER%" /v InstalledDirectory 2^>nul') do if /i "%%A"=="REG_SZ" set "UE_DIR=%%B"
if not exist "%UE_DIR%\Engine\Binaries\DotNET\AutomationTool\AutomationTool.exe" (
    set "UE_DIR="
    for /f "delims=" %%I in ('powershell.exe -NoProfile -NonInteractive -Command "$file = Join-Path $env:ProgramData 'Epic\UnrealEngineLauncher\LauncherInstalled.dat'; if (Test-Path -LiteralPath $file) { (Get-Content -Raw -LiteralPath $file | ConvertFrom-Json).InstallationList | Where-Object AppName -EQ ('UE_' + $env:UE_VER) | Select-Object -First 1 -ExpandProperty InstallLocation }"') do set "UE_DIR=%%I"
)
rem Newer Launcher installs can have a per-app manifest only. Skip partial installs and stale paths.
if not exist "%UE_DIR%\Engine\Binaries\DotNET\AutomationTool\AutomationTool.exe" (
    set "UE_DIR="
    for /f "delims=" %%I in ('powershell.exe -NoProfile -NonInteractive -Command ^
        "$dir = Join-Path $env:ProgramData 'Epic\EpicGamesLauncher\Data\Manifests';" ^
        "foreach ($file in Get-ChildItem -LiteralPath $dir -Filter '*.item' -File -ErrorAction SilentlyContinue) {" ^
        "    try { $app = Get-Content -LiteralPath $file.FullName -Raw -Encoding UTF8 -ErrorAction Stop | ConvertFrom-Json -ErrorAction Stop } catch { continue }" ^
        "    if ($app.AppName -ne ('UE_' + $env:UE_VER) -or $app.bIsIncompleteInstall -ne $false -or !$app.InstallLocation) { continue }" ^
        "    if (Test-Path -LiteralPath (Join-Path $app.InstallLocation 'Engine\Binaries\DotNET\AutomationTool\AutomationTool.exe') -PathType Leaf) { $app.InstallLocation; break }" ^
        "}"') do set "UE_DIR=%%I"
)
set "UAT=%UE_DIR%\Engine\Binaries\DotNET\AutomationTool\AutomationTool.exe"
if not defined UE_DIR goto missing
if not exist "%UAT%" goto missing
echo Using Unreal Engine %UE_VER% at "%UE_DIR%"

rem Some versions of UBT reject intermediate action paths longer than 260 characters.
rem Keep the host project out of the checkout, which may already be deeply nested.
set "PACKAGE_ROOT=%~2"
if not defined PACKAGE_ROOT set "PACKAGE_ROOT=%LOCALAPPDATA%\LG"
set "OUT=%PACKAGE_ROOT%\%UE_VER%_%STAMP%\LookingGlass"
if exist "%OUT%" exit /b 1
echo Packaging Looking Glass for Unreal Engine %UE_VER% in "%OUT%"
"%UAT%" BuildPlugin "-Plugin=%~dp0Plugins\LookingGlass\LookingGlass.uplugin" "-Package=%OUT%" -TargetPlatforms=Win64
if errorlevel 1 exit /b %errorlevel%
echo Plugin package ready in "%OUT%"
exit /b 0

:missing
echo Could not find AutomationTool for Unreal Engine %UE_VER%.
exit /b 1
