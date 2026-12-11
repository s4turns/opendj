<#
    Build OpenDJ in Release and pack it into a zip that runs on any 64-bit
    Windows 10 or 11, with nothing else to install.

    Usage:  pwsh scripts/package-windows.ps1 [-SkipTests] [-Clean]

    Leaves dist\OpenDJ-<version>-windows-x64.zip and the folder it was made
    from. The build goes in build-release\, so the everyday build\ is left
    alone.

    The zip carries:
      - OpenDJ.exe and the controller mappings beside it, where it looks first;
      - OpenVINO's libraries, when the build found OpenVINO, for stem
        separation on the CPU or an Intel GPU;
      - the Visual C++ runtime, so a machine that never installed it still
        starts the program.

    ONNX Runtime with CUDA is left out on purpose: its provider is 190 MB and
    does nothing without NVIDIA's own libraries, which setup-windows.ps1
    installs and a release cannot. The stem models are not in it either; they
    are the user's to fetch (see the README).
#>
[CmdletBinding()]
param(
    [switch]$SkipTests,
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $repoRoot 'build-release'
$distDir = Join-Path $repoRoot 'dist'

# The version comes from the one place it is written down.
$project = Select-String -Path (Join-Path $repoRoot 'CMakeLists.txt') -Pattern '^\s*VERSION\s+(\d+\.\d+\.\d+)' |
    Select-Object -First 1
if (-not $project) { throw 'Could not read the version from CMakeLists.txt.' }
$version = $project.Matches[0].Groups[1].Value
$name = "OpenDJ-$version-windows-x64"

$buildArgs = @{ Config = 'Release'; BuildDir = $buildDir; NoOnnxRuntime = $true }
if (-not $SkipTests) { $buildArgs.Test = $true }
if ($Clean) { $buildArgs.Clean = $true }
& (Join-Path $PSScriptRoot 'build.ps1') @buildArgs

$artefacts = Join-Path $buildDir 'OpenDJ_artefacts\Release'
if (-not (Test-Path (Join-Path $artefacts 'OpenDJ.exe'))) {
    throw "The build finished but $artefacts\OpenDJ.exe is not there."
}

$stage = Join-Path $distDir $name
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force $stage | Out-Null

# The program and every library the build put beside it (OpenVINO's, when it
# was found). A Release build has no .pdb or .ilk to leave behind, but the
# filter keeps it that way if one turns up.
Get-ChildItem $artefacts -File |
    Where-Object { $_.Extension -in '.exe', '.dll', '.xml' } |
    Copy-Item -Destination $stage

# The Visual C++ runtime, copied in beside the program as Microsoft allows,
# rather than asking for the redistributable to be installed. Taken from the
# same Build Tools that compiled it, so the versions match.
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$crt = Get-ChildItem (Join-Path $vsPath 'VC\Redist\MSVC') -Directory |
    Where-Object { $_.Name -match '^\d+\.' } |
    Sort-Object { [version]$_.Name } -Descending |
    ForEach-Object { Get-ChildItem (Join-Path $_.FullName 'x64') -Directory -Filter 'Microsoft.VC*.CRT' -ErrorAction SilentlyContinue } |
    Select-Object -First 1
if (-not $crt) { throw "No Visual C++ runtime was found under $vsPath\VC\Redist\MSVC." }
Copy-Item (Join-Path $crt.FullName '*.dll') $stage

Copy-Item -Recurse (Join-Path $repoRoot 'mappings') (Join-Path $stage 'mappings')
Get-ChildItem (Join-Path $stage 'mappings') -Recurse -File |
    Where-Object { $_.Extension -ne '.json' } | Remove-Item

Copy-Item (Join-Path $repoRoot 'LICENSE') (Join-Path $stage 'LICENSE.txt')

@"
OpenDJ $version for Windows (64-bit)

Unzip anywhere and run OpenDJ.exe. Nothing needs installing, and nothing is
written outside %APPDATA%\OpenDJ, where the settings and library live.

Windows may say it protected the PC the first time, because this build is not
code signed: choose More info, then Run anyway.

Controller mappings are in the mappings folder; your own go in
%APPDATA%\OpenDJ\mappings and take precedence over these.

Visuals need MilkDrop presets, which are not included. Stem separation needs
a model, which is not included either. The README explains both:
https://github.com/s4turns/opendj

OpenDJ is free software under the GNU General Public License version 3; see
LICENSE.txt.
"@ | Set-Content -Encoding utf8 (Join-Path $stage 'README.txt')

$zip = Join-Path $distDir "$name.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path $stage -DestinationPath $zip -CompressionLevel Optimal

$hash = (Get-FileHash -Algorithm SHA256 $zip).Hash.ToLowerInvariant()
"$hash  $name.zip" | Set-Content -Encoding ascii "$zip.sha256"

$size = '{0:N0} MB' -f ((Get-Item $zip).Length / 1MB)
Write-Host "Packed $zip ($size)" -ForegroundColor Green
