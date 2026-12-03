# Builds A1Edit with CMake and MSVC and gathers everything it needs to
# run on another Windows machine: Qt (windeployqt), the QML it imports and
# FFmpeg's DLLs, in dist\A1Edit, zipped as A1Edit-windows-x64.zip, and an
# installer, A1Edit-<version>-windows-x64-setup.exe, when Inno Setup's iscc
# is on PATH.
#
#   bin\package-windows.ps1 -FfmpegRoot C:\ffmpeg [-BuildDir build-windows]
#
# Run it from a Developer PowerShell (cl.exe on PATH) with Qt 6's bin folder
# on PATH or -QtRoot set. FfmpegRoot is a shared FFmpeg build with include\,
# lib\ and bin\, such as BtbN's ffmpeg-*-win64-gpl-shared.
param(
    [Parameter(Mandatory = $true)][string]$FfmpegRoot,
    [string]$BuildDir = "build-windows",
    [string]$QtRoot = ""
)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
if ($QtRoot -ne "") { $env:PATH = "$QtRoot\bin;$env:PATH" }
if (-not [System.IO.Path]::IsPathRooted($BuildDir)) { $BuildDir = Join-Path $Root $BuildDir }

# An .ico from the SVG when ImageMagick is around; CMake picks it up.
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null
if (Get-Command magick -ErrorAction SilentlyContinue) {
    magick -background none "$Root\src\icon.svg" -define icon:auto-resize=256,128,64,48,32,16 "$BuildDir\a1edit.ico"
}

cmake -S $Root -B $BuildDir -G Ninja -DCMAKE_BUILD_TYPE=Release -DA1EDIT_TESTS=OFF "-DFFMPEG_ROOT=$FfmpegRoot"
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }
cmake --build $BuildDir --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed" }

$Dist = Join-Path $Root "dist\A1Edit"
if (Test-Path $Dist) { Remove-Item -Recurse -Force $Dist }
New-Item -ItemType Directory -Force -Path $Dist | Out-Null
Copy-Item "$BuildDir\a1edit.exe" $Dist

# Qt's DLLs, plugins and the QML modules the app imports.
windeployqt --release --qmldir "$Root\src\qml" --no-translations --compiler-runtime "$Dist\a1edit.exe"
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed" }

# FFmpeg: the libraries the app links, plus ffmpeg.exe and ffprobe.exe,
# which exports, previews, proxies and media scans run.
Copy-Item "$FfmpegRoot\bin\*.dll" $Dist
foreach ($tool in "ffmpeg.exe", "ffprobe.exe") {
    if (Test-Path "$FfmpegRoot\bin\$tool") { Copy-Item "$FfmpegRoot\bin\$tool" $Dist }
}
Copy-Item "$Root\LICENSE" $Dist -ErrorAction SilentlyContinue
# FFmpeg's own license travels with its DLLs.
if (Test-Path "$FfmpegRoot\LICENSE.txt") { Copy-Item "$FfmpegRoot\LICENSE.txt" "$Dist\FFMPEG-LICENSE.txt" }

$Zip = Join-Path $Root "dist\A1Edit-windows-x64.zip"
if (Test-Path $Zip) { Remove-Item $Zip }
Compress-Archive -Path $Dist -DestinationPath $Zip
Write-Host "Packaged $Dist and $Zip"

if (Get-Command iscc -ErrorAction SilentlyContinue) {
    $Version = (Select-String -Path "$Root\CMakeLists.txt" -Pattern 'project\(a1edit VERSION ([0-9.]+)').Matches[0].Groups[1].Value
    iscc /Q "/DAppVersion=$Version" "/DSourceDir=$Dist" "/DOutputDir=$Root\dist" "$Root\bin\a1edit.iss"
    if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed" }
    Write-Host "Packaged dist\A1Edit-$Version-windows-x64-setup.exe"
}
