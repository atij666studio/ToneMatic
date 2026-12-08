# Packages a Release build of Tonematic for Windows:
#   build-win\dist\Tonematic-<version>-win64\        the app, ready to run from any folder
#   build-win\dist\Tonematic-<version>-win64.zip     the same, zipped (portable)
#   build-win\dist\Tonematic-<version>-setup.exe     an installer, when Inno Setup 6 is installed
#                                          (tools\tonematic.iss; https://jrsoftware.org/isinfo.php)
#
# Build first:  cmake --build build-win --config Release --target Tonematic --parallel
# Then:         powershell -ExecutionPolicy Bypass -File tools\package-windows.ps1
param(
    [string] $BuildDir = "build-win",
    [string] $OutDir = "",   # default: <BuildDir>\dist (ignored by git, like the build)
    [switch] $NoZip
)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$release = Join-Path $repo "$BuildDir\Tonematic_artefacts\Release"
$exe = Join-Path $release "Tonematic.exe"

if (-not (Test-Path $exe)) { throw "No Release build at $exe -- build it first." }

# The version Tonematic reports (Main.cpp getApplicationVersion).
$main = Get-Content (Join-Path $repo "src\Main.cpp") -Raw
$version = if ($main -match 'getApplicationVersion\(\)\s*override\s*\{\s*return\s*"([^"]+)"') { $Matches[1] } else { "0.0.0" }

$name = "Tonematic-$version-win64"
$dist = if ($OutDir) { $OutDir } else { Join-Path $repo "$BuildDir\dist" }
$stage = Join-Path $dist $name
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force $stage | Out-Null

# The app and what it loads from beside itself.
Copy-Item $exe $stage

# The linker map, kept (not shipped) under the exe's link timestamp -- the "build"
# line of a user's crash.log -- so tools\crashmap.py can resolve that crash later.
$map = Join-Path $release "Tonematic.map"
if (Test-Path $map) {
    $bytes = [System.IO.File]::ReadAllBytes($exe)
    $pe = [BitConverter]::ToInt32($bytes, 0x3C)
    $stamp = "{0:x8}" -f [BitConverter]::ToUInt32($bytes, $pe + 8)
    $symbols = Join-Path $dist "symbols"
    New-Item -ItemType Directory -Force $symbols | Out-Null
    Copy-Item $map (Join-Path $symbols "Tonematic-$version-$stamp.map")
} else {
    Write-Warning "Tonematic.map is missing; crashes from this package can't be resolved to function names."
}
# Safe Mode's plugin host (src/sandbox/): plugins run in it when asked, beside Tonematic.exe.
$hostExe = Join-Path $release "TonematicPluginHost.exe"
if (Test-Path $hostExe) { Copy-Item $hostExe $stage } else { Write-Warning "TonematicPluginHost.exe is missing; Safe Mode won't be available." }
# ONNX Runtime, for the Stem Splitter (delay-loaded from beside Tonematic.exe).
foreach ($dll in "onnxruntime.dll", "onnxruntime_providers_shared.dll") {
    $src = Join-Path $release $dll
    if (Test-Path $src) { Copy-Item $src $stage } else { Write-Warning "$dll is missing; Split into Stems won't work." }
}
$guide = Join-Path $release "User Guide.html"
if (Test-Path $guide) { Copy-Item $guide $stage } else { Write-Warning "User Guide.html is missing from the build." }
foreach ($dir in "Plugins", "Sounds", "AirwindowsDocs") {
    $src = Join-Path $release $dir
    if (Test-Path $src) { Copy-Item $src (Join-Path $stage $dir) -Recurse }
    else { Write-Warning "$dir is missing from the build; the package won't have it." }
}

# The Visual C++ runtime the bundled JUCE plugins (BYOD, ChowTape, IEM, Surge XT,
# Dexed) link to. Next to Tonematic.exe, Windows finds them for every plugin it
# loads, so no redistributable install is needed (Microsoft allows this app-local copy).
$crt = Get-ChildItem "C:\Program Files\Microsoft Visual Studio\*\*\VC\Redist\MSVC\*\x64\Microsoft.VC14*.CRT" -Directory -ErrorAction SilentlyContinue |
       Sort-Object FullName -Descending | Select-Object -First 1
if ($crt) {
    foreach ($dll in "msvcp140.dll", "msvcp140_1.dll", "vcruntime140.dll", "vcruntime140_1.dll") { Copy-Item (Join-Path $crt.FullName $dll) $stage }
} else {
    Write-Warning "Visual C++ runtime DLLs not found (Visual Studio's VC\Redist). Users would need the VC++ 2015-2022 redistributable."
}

# Licences of everything bundled.
$licences = Join-Path $stage "Licences"
New-Item -ItemType Directory -Force $licences | Out-Null
Get-ChildItem (Join-Path $repo "third_party") -Directory | ForEach-Object {
    $files = Get-ChildItem $_.FullName -File | Where-Object { $_.Name -match '^(LICEN[CS]E|COPYING)' }
    foreach ($f in $files) { Copy-Item $f.FullName (Join-Path $licences ("{0} - {1}" -f $_.Name, $f.Name)) }
}
$tsf = Get-Content (Join-Path $repo "third_party\tinysoundfont\tsf.h") -TotalCount 45 | Select-Object -Skip 20
Set-Content (Join-Path $licences "tinysoundfont - LICENSE.txt") $tsf -Encoding utf8
# ARA SDK (Apache 2.0): its licence and notice sit one level down.
Copy-Item (Join-Path $repo "third_party/ARA_SDK/ARA_API/LICENSE.txt") (Join-Path $licences "ARA_SDK - LICENSE.txt")
Copy-Item (Join-Path $repo "third_party/ARA_SDK/NOTICE.txt") (Join-Path $licences "ARA_SDK - NOTICE.txt")
# JUCE (AGPLv3), inside Tracktion Engine.
Copy-Item (Join-Path $repo "third_party/tracktion_engine/modules/juce/LICENSE.md") (Join-Path $licences "juce - LICENSE.md")
# Tonematic's own (AGPLv3), and the list of everything above.
Copy-Item (Join-Path $repo "LICENSE") (Join-Path $stage "LICENSE.txt")
Copy-Item (Join-Path $repo "THIRD_PARTY_NOTICES.md") (Join-Path $licences "THIRD_PARTY_NOTICES.md")

@"
ToneMatic $version (Windows, 64-bit)

Run Tonematic.exe. Nothing needs installing; the folder can live anywhere
(keep its contents together: Plugins, Sounds and the runtime DLLs are loaded
from beside the exe).

Your settings, recent sessions and your own plugins folder are in
%APPDATA%\Tonematic.

Bundled: open-source plugins in Plugins\ (Airwindows, Chowdhury DSP, Dexed,
Dragonfly Reverb, IEM, LSP, Surge XT, x42, ZAM), the GeneralUser GS sound set
in Sounds\, and the Microsoft Visual C++ runtime. Their licences are in
Licences\.

ToneMatic is free software under the GNU Affero General Public License v3
(LICENSE.txt). Its complete source code is on its releases page:
https://github.com/atij666studio/Tonematic/releases
"@ | Set-Content (Join-Path $stage "README.txt") -Encoding utf8

$size = (Get-ChildItem $stage -Recurse -File | Measure-Object Length -Sum).Sum / 1MB
Write-Host ("Staged {0} ({1:N0} MB)" -f $stage, $size)

if (-not $NoZip) {
    $zip = Join-Path $dist "$name.zip"
    if (Test-Path $zip) { Remove-Item $zip -Force }
    Compress-Archive -Path $stage -DestinationPath $zip -CompressionLevel Optimal
    Write-Host ("Zipped  {0} ({1:N0} MB)" -f $zip, ((Get-Item $zip).Length / 1MB))
}

# Tonematic's own installer (src/setup): TonematicSetup.exe with the zip appended,
# then the zip's length (8 bytes, little-endian) and "TMSETUP1".
$setupExe = Get-ChildItem (Join-Path $repo "$BuildDir\TonematicSetup_artefacts") -Recurse -Filter "Tonematic Setup.exe" -ErrorAction SilentlyContinue |
            Sort-Object LastWriteTime -Descending | Select-Object -First 1
$zipFile = Join-Path $dist "$name.zip"
if ($setupExe -and (Test-Path $zipFile)) {
    $out = Join-Path $dist "Tonematic-$version-installer.exe"   # (not "-Setup": Inno's "-setup" below is the same name to Windows)
    if (Test-Path $out) { Remove-Item $out -Force }
    $stream = [System.IO.File]::Create($out)
    try {
        foreach ($part in @($setupExe.FullName, $zipFile)) {
            $in = [System.IO.File]::OpenRead($part)
            try { $in.CopyTo($stream) } finally { $in.Dispose() }
        }
        $length = (Get-Item $zipFile).Length
        $stream.Write([BitConverter]::GetBytes([Int64]$length), 0, 8)
        $magic = [System.Text.Encoding]::ASCII.GetBytes("TMSETUP1")
        $stream.Write($magic, 0, 8)
    } finally { $stream.Dispose() }
    Write-Host ("Setup   {0} ({1:N0} MB)" -f $out, ((Get-Item $out).Length / 1MB))
} elseif (-not $setupExe) {
    Write-Warning "Tonematic Setup.exe isn't built (cmake --build build-win --config Release --target TonematicSetup); no installer made."
}

# The installer, if Inno Setup is there.
$iscc = @(Get-Command iscc -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source) +
        @("${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe", "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe") |
        Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if ($iscc) {
    & $iscc "/DAppVersion=$version" "/DStageDir=$stage" "/DOutDir=$dist" (Join-Path $PSScriptRoot "tonematic.iss")
} else {
    Write-Host "Inno Setup 6 not found -- skipped the installer (the zip is complete on its own)."
}
