## script for creating the release binaries on Windows
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$formats = @(
    @{ Dir = "VST";        Pattern = "*.dll" },
    @{ Dir = "VST3";       Pattern = "*.vst3" },
    @{ Dir = "LV2";        Pattern = "*.lv2" },
    @{ Dir = "AAX";        Pattern = "*.aaxplugin" },
    @{ Dir = "Standalone"; Pattern = "*.exe" }
)

foreach ($dir in @("build") + $formats.Dir) {
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
}

# IEM_POST_BUILD_INSTALL=NO: otherwise JUCE copies the plug-ins to Program Files, which requires admin rights
# CMAKE_POLICY_VERSION_MINIMUM=3.5: fftw requires a CMake version < 3.5, which is rejected by CMake >= 4.0
cmake -B build -DIEM_BUILD_VST3=ON -DIEM_BUILD_VST2=ON "-DVST2SDKPATH=src/VST_SDK/VST2_SDK/" -DIEM_BUILD_LV2=ON -DIEM_BUILD_STANDALONE=ON -DIEM_BUILD_AAX=ON -DIEM_POST_BUILD_INSTALL=NO "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"
if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed" }

cmake --build build --config Release --parallel 8
if ($LASTEXITCODE -ne 0) { throw "Build failed" }

foreach ($format in $formats) {
    New-Item -ItemType Directory $format.Dir | Out-Null
    Get-ChildItem "build/*/*_artefacts/Release/$($format.Dir)/$($format.Pattern)" |
        Copy-Item -Destination $format.Dir -Recurse
}
