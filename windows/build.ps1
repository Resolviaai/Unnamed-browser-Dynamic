# Release x64: Full Search for Windows (Direct2D/DirectWrite + WebView2) or core tests.
param(
    [switch]$CoreTests,
    [switch]$AllTests,
    [switch]$ExtensionSmoke,
    [switch]$Bench,
    [switch]$Prod,
    [string]$SdkPackage,
    [ValidatePattern("^[A-Za-z0-9_-]+\.exe$")][string]$OutputName = "Search.exe"
)
$ErrorActionPreference = 'Stop'
if ($Bench -and $Prod) { throw 'Choose either a benchmark build or a production build.' }
if ($Bench -and !$PSBoundParameters.ContainsKey('OutputName')) { $OutputName = 'Search-bench.exe' }
$root = $PSScriptRoot
$version = '1.0.4443.33'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$candidates = @()
if (Test-Path $vswhere) {
    $candidates += @(& $vswhere -all -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)
}
$candidates += @(
    "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools",
    "$env:ProgramFiles\Microsoft Visual Studio\2022\BuildTools",
    "$env:ProgramFiles\Microsoft Visual Studio\2022\Community",
    "$env:ProgramFiles\Microsoft Visual Studio\2022\Professional",
    "$env:ProgramFiles\Microsoft Visual Studio\2022\Enterprise"
)
$vcvars = $candidates | ForEach-Object { Join-Path $_ 'VC\Auxiliary\Build\vcvars64.bat' } |
    Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (!$vcvars) { throw 'MSVC x64 build tools missing. Install VS2022 Desktop development with C++ and Windows SDK.' }
$build = Join-Path $root 'build'
New-Item -ItemType Directory -Force -Path $build | Out-Null
if ($AllTests -or $CoreTests) {
    $suites = @('prototype_core')
    if ($AllTests) { $suites += @('data_profiles','privacy_security','downloads_lifecycle','extensions') }
    $batch = Join-Path $build 'compile-tests.cmd'
    $commands = @('@echo off', ('call "' + $vcvars + '"'), 'if errorlevel 1 exit /b 1')
    foreach ($suite in $suites) {
        $target = Join-Path $build ($suite + '_tests.exe')
        $source = Join-Path $root ('tests\' + $suite + '_tests.cpp')
        $object = Join-Path $build ($suite + '_tests.obj')
        $line = 'cl.exe /nologo /std:c++20 /O2 /MT /EHsc /W4 /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE "' +
            $source + '" /Fe:"' + $target + '" /Fo:"' + $object +
            '" /link winhttp.lib bcrypt.lib crypt32.lib ole32.lib user32.lib shell32.lib shlwapi.lib advapi32.lib runtimeobject.lib webauthn.lib'
        $commands += @($line, 'if errorlevel 1 exit /b 1', ('"' + $target + '"'), 'if errorlevel 1 exit /b 1')
    }
    $commands | Set-Content -LiteralPath $batch -Encoding ascii
    & cmd.exe /d /c ('"' + $batch + '"')
    if ($LASTEXITCODE -ne 0) { throw 'Test build or suite failed.' }
    return
} else {
    $sdk = if ($SdkPackage -and (Test-Path -LiteralPath $SdkPackage)) { $SdkPackage } else { Join-Path $root ".sdk\webview2-$version" }
    $header = Join-Path $sdk 'build\native\include\WebView2.h'
    $lib = Join-Path $sdk 'build\native\x64\WebView2LoaderStatic.lib'
    if (!(Test-Path -LiteralPath $header) -or !(Test-Path -LiteralPath $lib)) {
        throw "WebView2 SDK missing at $sdk"
    }
    if ($ExtensionSmoke) {
        $target = Join-Path $build 'extensions_runtime.exe'
        $batch = Join-Path $build 'compile-runtime.cmd'
        $line = 'cl.exe /nologo /std:c++20 /O2 /MT /EHsc /W4 /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /I"' +
            (Split-Path $header) + '" "' + (Join-Path $root 'tests\extensions_runtime.cpp') + '" /Fe:"' + $target +
            '" /Fo:"' + (Join-Path $build 'extensions_runtime.obj') + '" /link "' + $lib +
            '" ole32.lib oleaut32.lib user32.lib shlwapi.lib advapi32.lib winhttp.lib shell32.lib version.lib'
        @('@echo off', ('call "' + $vcvars + '"'), 'if errorlevel 1 exit /b 1', $line, 'exit /b %errorlevel%') |
            Set-Content -LiteralPath $batch -Encoding ascii
        & cmd.exe /d /c ('"' + $batch + '"')
        if ($LASTEXITCODE -ne 0) { throw 'Extension smoke compilation failed.' }
        $temp = Join-Path $build ('runtime-' + [guid]::NewGuid().ToString('N'))
        & $target $temp
        if ($LASTEXITCODE -ne 0) { throw 'Extension smoke test failed.' }
        return
    }
    $target = Join-Path $build $OutputName
    $iconRes = Join-Path $build 'search-icon.res'
    $rcLine = 'rc.exe /nologo /I "' + (Join-Path $root 'resources') + '" /fo "' + $iconRes + '" "' + (Join-Path $root 'src\search.rc') + '"'
    $libs = 'winhttp.lib bcrypt.lib runtimeobject.lib d2d1.lib dwrite.lib crypt32.lib webauthn.lib dwmapi.lib comdlg32.lib ole32.lib oleaut32.lib comctl32.lib shlwapi.lib shell32.lib user32.lib gdi32.lib advapi32.lib'
    $mode = if ($Bench) { '/DSEARCH_BENCH=1' } else { '/DSEARCH_PRODUCTION=1' }
    $line = 'cl.exe ' + $mode + ' /nologo /std:c++20 /O2 /MT /EHsc /W4 /guard:cf /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /I"' +
        (Split-Path $header) + '" "' + (Join-Path $root 'src\main.cpp') + '" /Fe:"' + $target + '" /Fo:"' +
        (Join-Path $build 'main.obj') + '" /link /guard:cf /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /CETCOMPAT /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:"' +
        (Join-Path $root 'src\app.manifest') + '" "' + $lib + '" "' + $iconRes + '" ' + $libs
}
$batch = Join-Path $build 'compile.cmd'
$commands = @('@echo off', ('call "' + $vcvars + '"'), 'if errorlevel 1 exit /b 1')
$commands += @($rcLine, 'if errorlevel 1 exit /b 1')
$commands += @($line, 'exit /b %errorlevel%')
$commands | Set-Content -LiteralPath $batch -Encoding ascii
& cmd.exe /d /c ('"' + $batch + '"')
if ($LASTEXITCODE -ne 0) { throw "Compiler/linker failed ($LASTEXITCODE)." }
if ($Bench) {
    $hello = Join-Path $build 'hello'
    New-Item -Type Directory -Force -Path $hello | Out-Null
    $helloSrc = Join-Path $root 'tests\hello\index.html'
    if (Test-Path -LiteralPath $helloSrc) {
        Copy-Item -LiteralPath $helloSrc -Destination (Join-Path $hello 'index.html') -Force
    }
}
Write-Host "Built: $target"
