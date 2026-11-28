param(
    [ValidateSet('all', 'tests', 'smoke', 'configure')][string]$Target = 'all',
    [ValidateSet('Auto', 'MSVC', 'MinGW')][string]$Toolchain = 'Auto',
    [ValidateRange(1, 64)][int]$Jobs = 4,
    [string]$JuceDir = $env:PITCHLINE_JUCE_DIR
)

$ErrorActionPreference = 'Stop'
$siblingTools = Join-Path $PSScriptRoot '../SightLine/.tools'
$mingw = [IO.Path]::GetFullPath((Join-Path $siblingTools 'mingw64/bin')).Replace('\', '/')
$bundledCmake = Join-Path $siblingTools 'cmake-3.31.6-windows-x86_64/bin/cmake.exe'
$hasMinGW = (Test-Path "$mingw/c++.exe") -and (Test-Path $bundledCmake)
if ($Toolchain -eq 'Auto') { $Toolchain = if ($hasMinGW) { 'MinGW' } else { 'MSVC' } }

$savedPath = $env:PATH
$savedCxxFlags = $env:CXXFLAGS
$savedManifest = $env:SIGHTLINE_MANIFEST_RC
try {
    if ($Toolchain -eq 'MinGW') {
        if (!$hasMinGW) { throw "The sibling MinGW toolchain was not found under $siblingTools." }
        $cmake = $bundledCmake
        $env:PATH = "$mingw;$savedPath"
        $shim = (Join-Path $PSScriptRoot 'Source/platform/mingw_uia_shim.h').Replace('\', '/')
        $env:CXXFLAGS = "-include utility -include cstring -include cstdint -include cstdio -include `"$shim`" -static"
        $env:SIGHTLINE_MANIFEST_RC = (Join-Path $PSScriptRoot 'Source/platform/app.rc').Replace('\', '/')
        $generatorArgs = @('-G', 'MinGW Makefiles', '-DCMAKE_BUILD_TYPE=Release',
            "-DCMAKE_C_COMPILER=$mingw/gcc.exe", "-DCMAKE_CXX_COMPILER=$mingw/c++.exe",
            "-DCMAKE_RC_COMPILER=$mingw/windres.exe", "-DCMAKE_MAKE_PROGRAM=$mingw/mingw32-make.exe",
            "-DCMAKE_CXX_FLAGS=$env:CXXFLAGS", "-DCMAKE_RC_FLAGS=--include-dir=$PSScriptRoot/Source/platform")
    } else {
        $cmake = (Get-Command cmake.exe -CommandType Application).Source
        $generatorArgs = @('-G', 'Visual Studio 17 2022', '-A', 'x64', '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded')
    }

    $build = Join-Path $PSScriptRoot "build/windows-$($Toolchain.ToLowerInvariant())"
    if ($Target -eq 'tests') { $build += '-dsp' }
    $options = @("-DPITCHLINE_DSP_ONLY=$($Target -eq 'tests')")
    if ($JuceDir) {
        $options += '-DPITCHLINE_JUCE_DIR=' + $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($JuceDir)
    }
    & $cmake -S $PSScriptRoot -B $build @generatorArgs @options
    if ($LASTEXITCODE) { throw "Configure failed ($LASTEXITCODE)." }
    if ($Target -eq 'configure') { return }

    $targets = @(switch ($Target) {
        tests { 'PitchlineTests' }
        smoke { 'PitchlineSmoke' }
        all { 'Pitchline_VST3'; 'Pitchline_Standalone'; 'PitchlineTests'; 'PitchlineSmoke' }
    })
    & $cmake --build $build --config Release --parallel $Jobs --target @targets
    if ($LASTEXITCODE) { throw "Build failed ($LASTEXITCODE)." }

    if ($Target -eq 'smoke') {
        $exeDir = if ($Toolchain -eq 'MSVC') { Join-Path $build 'Release' } else { $build }
        & (Join-Path $exeDir 'PitchlineSmoke.exe') --screenshots (Join-Path $PSScriptRoot 'docs/screenshots')
    } else {
        $ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
        & $ctest --test-dir $build -C Release --output-on-failure
    }
    if ($LASTEXITCODE) { throw "Verification failed ($LASTEXITCODE)." }

    if ($Target -eq 'all') {
        $artifacts = Join-Path $build 'Pitchline_artefacts/Release'
        Write-Host "VST3 $artifacts/VST3/pitchline.vst3"
        Write-Host "Standalone $artifacts/Standalone/pitchline.exe"
    }
} finally {
    $env:PATH = $savedPath
    $env:CXXFLAGS = $savedCxxFlags
    $env:SIGHTLINE_MANIFEST_RC = $savedManifest
}
