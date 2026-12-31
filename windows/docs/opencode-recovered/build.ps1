# Build the Phase 0 prototype (Release x64 C++20).
# Prereqs: VS2022 Build Tools with VC.Tools.x86.x64 + Windows 11 SDK.
# Downloads the pinned WebView2 SDK nupkg once into windows\.sdk (no production flags are used anywhere).
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$wvVersion = '1.0.4443.33'
$sdkDir = Join-Path $root ".sdk\webview2"

if (-not (Test-Path "$sdkDir\build\native\include\WebView2.h")) {
    Write-Host "Downloading WebView2 SDK $wvVersion ..."
    New-Item -ItemType Directory -Force "$root\.sdk" | Out-Null
    $nupkg = Join-Path $env:TEMP "webview2-$wvVersion.nupkg"
    curl.exe -L --fail -o $nupkg "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$wvVersion/microsoft.web.webview2.$wvVersion.nupkg"
    Expand-Archive -Force $nupkg $sdkDir
}
$includeDir = "$sdkDir\build\native\include"
$loaderLib = Get-ChildItem "$sdkDir\build\native" -Recurse -Filter WebView2LoaderStatic.lib | Select-Object -First 1 -ExpandProperty FullName
if (-not $loaderLib) { throw "WebView2LoaderStatic.lib not found under $sdkDir\build\native" }
Write-Host "SDK include: $includeDir"
Write-Host "Loader lib : $loaderLib"

# Locate VS2022 via vswhere
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = $null
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
}
if (-not $vsPath) { $vsPath = 'C:\Program Files\Microsoft Visual Studio\2022\BuildTools' }
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) { throw "vcvars64.bat not found at $vcvars - install VS2022 Build Tools VC.Tools.x86.x64 first" }

New-Item -ItemType Directory -Force "$root\build" | Out-Null
$src = Join-Path $root 'src\main.cpp'
$manifest = Join-Path $root 'src\app.manifest'
$exe = Join-Path $root 'build\SearchProto.exe'
$clLine = "cl /nologo /std:c++20 /O2 /EHsc /W4 /DUNICODE /D_UNICODE /I`"$includeDir`" `"$src`" /Fe:`"$exe`" /Fo:`"$root\build\`" /link /SUBSYSTEM:WINDOWS /MANIFEST /MANIFESTINPUT:`"$manifest`" `"$loaderLib`" user32.lib gdi32.lib shell32.lib ole32.lib oleaut32.lib comctl32.lib shlwapi.lib"
Write-Host $clLine
cmd.exe /c "`"call `"$vcvars`" >nul && $clLine"
if ($LASTEXITCODE -ne 0) { throw "cl failed with exit code $LASTEXITCODE" }
Write-Host "Built: $exe"
