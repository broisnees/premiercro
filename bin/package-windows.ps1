# Builds Premiercro with CMake and MSVC and gathers everything it needs to
# run on another Windows machine: Qt (windeployqt), the QML it imports and
# FFmpeg's DLLs, in dist\Premiercro, zipped as Premiercro-windows-x64.zip.
#
#   bin\package-windows.ps1 -FfmpegRoot C:\ffmpeg [-BuildDir build-windows]
#
# Run it from a Developer PowerShell (cl.exe on PATH) with Qt 6's bin folder
# on PATH or -QtRoot set. FfmpegRoot is a shared FFmpeg build with include\,
# lib\ and bin\, such as BtbN's ffmpeg-*-win64-lgpl-shared.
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
    magick -background none "$Root\src\icon.svg" -define icon:auto-resize=256,128,64,48,32,16 "$BuildDir\premiercro.ico"
}

cmake -S $Root -B $BuildDir -G Ninja -DCMAKE_BUILD_TYPE=Release -DPREMIERCRO_TESTS=OFF "-DFFMPEG_ROOT=$FfmpegRoot"
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }
cmake --build $BuildDir --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed" }

$Dist = Join-Path $Root "dist\Premiercro"
if (Test-Path $Dist) { Remove-Item -Recurse -Force $Dist }
New-Item -ItemType Directory -Force -Path $Dist | Out-Null
Copy-Item "$BuildDir\premiercro.exe" $Dist

# Qt's DLLs, plugins and the QML modules the app imports.
windeployqt --release --qmldir "$Root\src\qml" --no-translations --compiler-runtime "$Dist\premiercro.exe"
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed" }

# FFmpeg: the libraries the app links, plus ffmpeg.exe for the command line.
Copy-Item "$FfmpegRoot\bin\*.dll" $Dist
if (Test-Path "$FfmpegRoot\bin\ffmpeg.exe") { Copy-Item "$FfmpegRoot\bin\ffmpeg.exe" $Dist }
Copy-Item "$Root\LICENSE" $Dist -ErrorAction SilentlyContinue

$Zip = Join-Path $Root "dist\Premiercro-windows-x64.zip"
if (Test-Path $Zip) { Remove-Item $Zip }
Compress-Archive -Path $Dist -DestinationPath $Zip
Write-Host "Packaged $Dist and $Zip"
