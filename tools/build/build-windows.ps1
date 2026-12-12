# Build Music Studio on this PC and install it for the current user, in one command (ADR-0071).
#
# What it does:
#   1. Updates this copy of the repository to the newest main (skipped with -NoPull).
#   2. Loads the Visual Studio C++ tools and builds incrementally with Ninja in build-local\:
#      only files that changed since the last run are compiled again, and ccache (if
#      installed) reuses earlier results across branches.
#   3. Installs to %LOCALAPPDATA%\Programs\Music Studio (no administrator rights needed) and
#      adds a Start menu shortcut "Music Studio (local build)". A setup installed from a CI
#      download stays where it is, with its own shortcut.
#
# Use (from the repository folder, in PowerShell):
#   powershell -ExecutionPolicy Bypass -File tools\build\build-windows.ps1
#   ... -Test       also build and run the test suite first
#   ... -NoPull     build the files exactly as they are now
#   ... -Lto        release-grade link-time optimisation (slower)
#   ... -Clean      delete build-local\ and start fresh
#   ... -NoOpen     do not launch the app afterwards
#
# First time: install the tools in docs\BUILDING.md (Visual Studio 2022 Build Tools with the
# C++ workload, Git). Works in Windows PowerShell 5.1 and PowerShell 7.
param(
    [switch]$Test,
    [switch]$NoPull,
    [switch]$Lto,
    [switch]$Clean,
    [switch]$NoOpen
)

$ErrorActionPreference = 'Stop'
function Fail([string]$message) { Write-Host "Music Studio build: $message" -ForegroundColor Red; exit 1 }
function Say([string]$message) { Write-Host $message }

$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$build = Join-Path $root 'build-local'
$started = Get-Date

if (-not (Get-Command git -ErrorAction SilentlyContinue)) { Fail 'Git is missing. See docs\BUILDING.md (winget install Git.Git).' }

# 1. Newest main. Refuses to touch uncommitted changes rather than guess what to do with them.
if (-not $NoPull) {
    Push-Location $root
    try {
        if (git status --porcelain --untracked-files=no) { Fail 'this copy has uncommitted changes. Commit or stash them, or run with -NoPull.' }
        Say 'Updating to the newest main'
        git fetch --quiet origin main
        if ($LASTEXITCODE -ne 0) { Fail 'could not reach GitHub. Run with -NoPull to build offline.' }
        if ((git rev-parse --abbrev-ref HEAD) -ne 'main') {
            git checkout --quiet main
            if ($LASTEXITCODE -ne 0) { Fail 'could not switch to main.' }
        }
        git merge --quiet --ff-only origin/main
        if ($LASTEXITCODE -ne 0) { Fail 'local main has commits that are not on GitHub. Resolve that, or run with -NoPull.' }
    } finally { Pop-Location }
}
$commit = (git -C $root rev-parse --short=7 HEAD).Trim()
Say "Building commit $commit"

# 2. The Visual Studio C++ environment (cl, link, and the CMake and Ninja that ship with it).
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { Fail 'Visual Studio Build Tools are missing. See docs\BUILDING.md.' }
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { Fail 'the Visual Studio C++ tools are missing. Add the "Desktop development with C++" workload (docs\BUILDING.md).' }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
cmd /c "`"$vcvars`" >nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($matches[1])" -Value $matches[2] }
}
foreach ($tool in 'cl', 'cmake', 'ninja') {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        Fail "$tool is missing. Add 'C++ CMake tools for Windows' to the Build Tools (docs\BUILDING.md)."
    }
}

if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }
$configure = @('-S', $root, '-B', $build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
    '-DCMAKE_C_COMPILER=cl', '-DCMAKE_CXX_COMPILER=cl',
    "-DMS_LTO=$(if ($Lto) { 'ON' } else { 'OFF' })",
    "-DMS_BUILD_TESTS=$(if ($Test) { 'ON' } else { 'OFF' })",
    "-DMS_BUILD_ID=$commit")
if (Get-Command ccache -ErrorAction SilentlyContinue) {
    $configure += '-DCMAKE_C_COMPILER_LAUNCHER=ccache', '-DCMAKE_CXX_COMPILER_LAUNCHER=ccache'
} else {
    Say 'Tip: winget install Ccache.Ccache makes rebuilds after switching branches much faster.'
}
cmake @configure
if ($LASTEXITCODE -ne 0) { Fail 'configure failed. Run again with -Clean; if it still fails, see docs\BUILDING.md.' }

if ($Test) {
    cmake --build $build
    if ($LASTEXITCODE -ne 0) { Fail 'build failed.' }
    ctest --test-dir $build --output-on-failure --parallel $env:NUMBER_OF_PROCESSORS
    if ($LASTEXITCODE -ne 0) { Fail 'tests failed. Nothing was installed.' }
} else {
    cmake --build $build --target MusicStudio
    if ($LASTEXITCODE -ne 0) { Fail 'build failed.' }
}

$release = Join-Path $build 'src\app\MusicStudio_artefacts\Release'
foreach ($item in 'Music Studio.exe', 'Sounds', 'Licences') {
    if (-not (Test-Path (Join-Path $release $item))) { Fail "the build did not produce $item." }
}

# 3. Install for this user: stage a full copy, check it starts, then swap it in.
$dest = Join-Path $env:LOCALAPPDATA 'Programs\Music Studio'
$running = Get-Process -Name 'Music Studio' -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -and $_.Path.StartsWith($dest, [StringComparison]::OrdinalIgnoreCase) }
if ($running) { Fail 'Music Studio (local build) is open. Close it and run this again.' }

$staged = "$dest.installing"
if (Test-Path $staged) { Remove-Item -Recurse -Force $staged }
New-Item -ItemType Directory -Force $staged | Out-Null
Copy-Item (Join-Path $release 'Music Studio.exe') $staged
Copy-Item -Recurse (Join-Path $release 'Sounds') $staged
Copy-Item -Recurse (Join-Path $release 'Licences') $staged

$versionFile = Join-Path $env:TEMP "musicstudio-version-$PID.txt"
Start-Process -Wait (Join-Path $staged 'Music Studio.exe') -ArgumentList '--version', "`"$versionFile`""
if (-not (Select-String -Quiet "build $commit" $versionFile -ErrorAction SilentlyContinue)) {
    Remove-Item -Recurse -Force $staged
    Fail 'the new build did not start correctly. Nothing was changed.'
}
$version = (Get-Content $versionFile -TotalCount 1)
Remove-Item -Force $versionFile

if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
Move-Item $staged $dest
$exe = Join-Path $dest 'Music Studio.exe'

$shortcutPath = Join-Path ([Environment]::GetFolderPath('Programs')) 'Music Studio (local build).lnk'
$shell = New-Object -ComObject WScript.Shell
$shortcut = $shell.CreateShortcut($shortcutPath)
$shortcut.TargetPath = $exe
$shortcut.WorkingDirectory = $dest
$shortcut.Save()

$seconds = [int]((Get-Date) - $started).TotalSeconds
Say "Installed: $exe ($version) in $seconds s"
if (-not $NoOpen) { Start-Process $exe }
