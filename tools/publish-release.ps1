# Publishes a release of ToneMatic on GitHub -- where the website's download
# and source buttons and Help > Check for Updates (src/UpdateCheck.h) look:
#   https://github.com/atij666studio/ToneMatic/releases
#
# The release is tagged v<version> (Main.cpp getApplicationVersion), so raise
# that version first (and CMakeLists.txt's), or nobody's Tonematic will see the
# new one as newer. Its files:
#   Tonematic-v<version>-Windows-x64-Setup.exe   the installer (tools\package-windows.ps1)
#   Tonematic-v<version>-User-Guide.html         docs\UserGuide.html
#   Tonematic-v<version>-User-Guide.pdf          the same, printed by Microsoft Edge
#   Tonematic-v<version>-Source.zip              the complete source, submodules included
#                                                (GitHub's own "Source code" zip leaves them out)
#
# Run it in the public repository, with HEAD committed and pushed:
#   powershell -ExecutionPolicy Bypass -File tools\publish-release.ps1 -Notes "What's new, in a line or two."
# or, for longer notes (or notes with quotes in them), -NotesFile notes.md.
# Needs the GitHub CLI (gh), signed in to the account that owns the repository.
param(
    [string] $Notes,
    [string] $NotesFile,
    [string] $Repository = "atij666studio/ToneMatic",
    [string] $BuildDir = "build-win"
)

$ErrorActionPreference = "Stop"
if (-not $Notes -and -not $NotesFile) { throw "Give the release notes: -Notes or -NotesFile." }
# Windows' own tar (bsdtar): it writes .zip; a Git or MSYS tar earlier on PATH doesn't.
$tarExe = Join-Path $env:SystemRoot "System32\tar.exe"
$repo = Split-Path -Parent $PSScriptRoot

$main = Get-Content (Join-Path $repo "src\Main.cpp") -Raw
if ($main -notmatch 'getApplicationVersion\(\)\s*override\s*\{\s*return\s*"([^"]+)"') { throw "No version found in src\Main.cpp." }
$version = $Matches[1]
$tag = "v$version"

$setup = Join-Path $repo "$BuildDir\dist\Tonematic-$version-setup.exe"
if (-not (Test-Path $setup)) { throw "No installer at $setup -- run tools\package-windows.ps1 first." }

if (git -C $repo status --porcelain --untracked-files=no --ignore-submodules=dirty) { throw "Uncommitted changes: the source zip is made from HEAD -- commit and push first." }

# ("release not found" on stderr is the answer hoped for: Windows PowerShell would stop on it)
$ErrorActionPreference = "Continue"
gh release view $tag --repo $Repository --json tagName 2>&1 | Out-Null
$exists = $LASTEXITCODE -eq 0
$ErrorActionPreference = "Stop"
if ($exists) { throw "$Repository already has $tag -- raise the version in src\Main.cpp (and CMakeLists.txt) first." }

$stage = Join-Path $repo "$BuildDir\dist\release-$tag"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force $stage | Out-Null

$installer = Join-Path $stage "Tonematic-$tag-Windows-x64-Setup.exe"
$guide = Join-Path $stage "Tonematic-$tag-User-Guide.html"
Copy-Item $setup $installer
Copy-Item (Join-Path $repo "docs\UserGuide.html") $guide

# The guide as a PDF too (the website's download window lists PDFs as the
# manual), printed with the guide's own print styles by Edge, headless.
$guidePdf = Join-Path $stage "Tonematic-$tag-User-Guide.pdf"
$edge = @("${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe",
          "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $edge) { throw "Microsoft Edge not found: it prints the User Guide to PDF." }
$guideUrl = ([Uri] (Join-Path $repo "docs\UserGuide.html")).AbsoluteUri
$edgeProfile = Join-Path $stage "edge-profile"
Start-Process $edge -Wait -ArgumentList "--headless", "--disable-gpu", "--no-pdf-header-footer",
    "--user-data-dir=`"$edgeProfile`"", "--print-to-pdf=`"$guidePdf`"", "`"$guideUrl`""
Remove-Item $edgeProfile -Recurse -Force -ErrorAction SilentlyContinue
if (-not (Test-Path $guidePdf)) { throw "Edge didn't print the User Guide to PDF." }

# The complete source: this repository at HEAD, and every submodule (Tracktion
# Engine, and JUCE inside it) at the commit it's pinned to, in one folder.
$name = "Tonematic-$tag-Source"
$tree = Join-Path $stage $name
New-Item -ItemType Directory -Force $tree | Out-Null

function Add-Archive([string] $from, [string] $into) {
    New-Item -ItemType Directory -Force $into | Out-Null
    $tar = Join-Path $stage "part.tar"
    git -C $from archive --format=tar -o $tar HEAD
    if ($LASTEXITCODE -ne 0) { throw "git archive failed in $from." }
    & $tarExe -xf $tar -C $into
    Remove-Item $tar
}

Add-Archive $repo $tree
foreach ($sub in (git -C $repo submodule foreach --quiet --recursive 'echo $displaypath')) {
    Add-Archive (Join-Path $repo $sub) (Join-Path $tree $sub)
}

$source = Join-Path $stage "$name.zip"
& $tarExe -a -cf $source -C $stage $name
if ($LASTEXITCODE -ne 0) { throw "Couldn't zip the source." }
# (the zip is made; a file still held open -- by a virus scanner, say -- can stay behind)
Remove-Item $tree -Recurse -Force -ErrorAction SilentlyContinue

# The notes go to gh in a file: Windows PowerShell passes quotes inside an
# argument to programs unescaped, which splits it.
if (-not $NotesFile) {
    $NotesFile = Join-Path $stage "notes.md"
    [IO.File]::WriteAllText($NotesFile, $Notes)
}
gh release create $tag $installer $guide $guidePdf $source --repo $Repository --target (git -C $repo rev-parse HEAD) `
    --title "ToneMatic $tag" --notes-file $NotesFile --latest
if ($LASTEXITCODE -ne 0) { throw "The release wasn't created." }

Write-Host "Published: https://github.com/$Repository/releases/tag/$tag"
