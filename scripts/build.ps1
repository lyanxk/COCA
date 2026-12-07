param(
    [ValidateSet('Release', 'RelWithDebInfo', 'Debug')]
    [string]$BuildType = 'Release',
    [string]$Target = '',
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'

$RootDir = Split-Path -Parent $PSScriptRoot
$BuildDir = Join-Path $RootDir 'build'

$VsVars64 = 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
$CmakeExe = 'C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$NinjaExe = 'C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'

foreach ($required in @($VsVars64, $CmakeExe, $NinjaExe)) {
    if (-not (Test-Path $required)) {
        Write-Error "Required build tool not found: $required"
        exit 1
    }
}

if ($Clean -and (Test-Path $BuildDir)) {
    Write-Host "Cleaning build directory: $BuildDir"
    Remove-Item -Recurse -Force $BuildDir
}

Write-Host "Activating VS 2022 x64 environment..."
$envOutput = & cmd.exe /c "call `"$VsVars64`" >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) {
    Write-Error "Failed to initialize vcvars64.bat (exit code $LASTEXITCODE)"
    exit $LASTEXITCODE
}

foreach ($line in $envOutput) {
    $idx = $line.IndexOf('=')
    if ($idx -gt 0) {
        $name = $line.Substring(0, $idx)
        $value = $line.Substring($idx + 1)
        [System.Environment]::SetEnvironmentVariable($name, $value, 'Process')
    }
}

Write-Host "Configuring CMake (Ninja, $BuildType)..."
& $CmakeExe -S $RootDir -B $BuildDir -G Ninja "-DCMAKE_MAKE_PROGRAM=$NinjaExe" "-DCMAKE_BUILD_TYPE=$BuildType"
if ($LASTEXITCODE -ne 0) {
    Write-Error "CMake configure failed with exit code $LASTEXITCODE"
    exit $LASTEXITCODE
}

Write-Host "Building targets..."
$buildArgs = @('--build', $BuildDir, '--parallel')
if (-not [string]::IsNullOrWhiteSpace($Target)) {
    $buildArgs += @('--target', $Target)
}

& $CmakeExe @buildArgs
if ($LASTEXITCODE -ne 0) {
    Write-Error "Build failed with exit code $LASTEXITCODE"
    exit $LASTEXITCODE
}

Write-Host "Build succeeded."
exit 0
