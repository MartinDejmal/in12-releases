# Offline only. Requires test.ps1 and the in12-trial application build.
$ErrorActionPreference = 'Stop'
$previousPath = $env:PATH
Push-Location (Split-Path $PSScriptRoot)
try {
    py -B -X utf8 tools/build_trial.py
    if ($LASTEXITCODE) {throw 'Trial assembly failed'}
    ./build/local_image-test.exe --lab .pio/build/in12-lab/firmware.bin --legacy build/I2c/IN12-SV1.2.bin --reject .pio/build/in12-trial/firmware.bin --reject build/I2e/IN12-I2e.trial
    if ($LASTEXITCODE) {throw 'Existing image validator accepted trial or rejected a control'}
    $packages = if ($env:PLATFORMIO_CORE_DIR) {Join-Path $env:PLATFORMIO_CORE_DIR 'packages'} else {Join-Path $HOME '.platformio/packages'}
    $native = Join-Path $packages 'toolchain-gccmingw32/bin/g++.exe'
    $env:PATH = "$(Split-Path $native);$previousPath"
    Set-Location build/I2e
    & $native -I. -O2 -Wall -Wextra -Werror -std=c++11 ../../boot/simulate.cpp -o simulate.exe
    if ($LASTEXITCODE) {throw 'ROM simulation build failed'}
    $before = (Get-FileHash IN12-I2e.trial -Algorithm SHA256).Hash
    ./simulate.exe
    if ($LASTEXITCODE) {throw 'ROM simulation failed'}
    if ($before -ne (Get-FileHash IN12-I2e.trial -Algorithm SHA256).Hash) {throw 'Trial changed during test'}
    Set-Content -LiteralPath simulation.sha256 -Encoding ascii -Value $before.ToLowerInvariant()
} finally {
    $env:PATH = $previousPath
    Pop-Location
}
