$ErrorActionPreference = 'Stop'
$previousPath = $env:PATH
Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Force build | Out-Null
    $packages = Join-Path $HOME '.platformio\packages'
    $native = Join-Path $packages 'toolchain-gccmingw32\bin\g++.exe'
    $esp = Join-Path $packages 'toolchain-xtensa\bin\xtensa-lx106-elf-g++.exe'
    $env:PATH = "$(Split-Path $native);$(Split-Path $esp);$previousPath"
    $flags = @('-std=c++11','-Wall','-Wextra','-Werror','-Iinclude')
    $core = Join-Path $packages 'framework-arduinoespressif8266'
    $includes = @("-I$core/cores/esp8266","-I$core/tools/sdk/include","-I$core/variants/generic","-I$core/tools/sdk/lwip2/include")
    & $esp @flags @includes -std=gnu++17 -DICACHE_FLASH -DESP8266 -DMMU_IRAM_SIZE=0x8000UL -DF_CPU=80000000L -DARDUINO=10819 -Os -mtext-section-literals -mlongcalls -fno-exceptions -fno-rtti -c src/display_esp8266.cpp -o build/display.o
    if ($LASTEXITCODE) {throw 'ESP8266 display build failed'}
    $dump = Join-Path (Split-Path $esp) 'xtensa-lx106-elf-objdump.exe'
    $sections = (& $dump -d build/display.o | Out-String) -split 'Disassembly of section '
    $isr = @($sections | Where-Object { $_ -match '^\.iram\.text\.' -and $_ -match 'refreshEv>:' })
    if ($LASTEXITCODE -or $isr.Count -ne 1 -or $isr[0] -match '\bcallx?0\b') {
        throw 'Expected a self-contained refresh callback in IRAM'
    }
    # Compile each portable module once, then link each test against all of them.
    $modules = @(Get-ChildItem src/*.cpp | Where-Object { $_.BaseName -notin @('main','display_esp8266') })
    $objects = @()
    foreach ($module in $modules) {
        $obj = "build/$($module.BaseName)-native.o"
        & $native @flags -c $module.FullName -o $obj
        if ($LASTEXITCODE) {throw "Native $module failed"}
        $objects += $obj
        & $esp @flags -Os -fno-exceptions -fno-rtti -c $module.FullName -o "build/$($module.BaseName).o"
        if ($LASTEXITCODE) {throw "Xtensa $module failed"}
    }
    # The Winsock peer is run separately with espota.py (docs/arduino_channel.md).
    foreach ($test in Get-ChildItem tests/*.cpp -Exclude arduino_channel_loopback.cpp) {
        $exe = "build/$($test.BaseName)-test.exe"
        # Avoid Windows legacy installer detection for this plain console test.
        if ($test.BaseName -eq 'wifi_setup') { $exe = 'build/wifi-test.exe' }
        if ($test.BaseName -eq 'update_plan') { $exe = 'build/plan-test.exe' }
        & $native @flags -static $test.FullName @objects -o $exe
        if ($LASTEXITCODE) {throw "Build of $test failed"}
        $runner = [System.Diagnostics.ProcessStartInfo]::new()
        $runner.FileName = (Resolve-Path -LiteralPath $exe).Path
        $runner.UseShellExecute = $false
        $process = [System.Diagnostics.Process]::Start($runner)
        try {
            if (!$process.WaitForExit(60000)) {
                $process.Kill()
                throw "Test timed out in $test"
            }
            if ($process.ExitCode -ne 0) {throw "Tests failed in $test"}
        } finally { $process.Dispose() }
        Write-Output "OK $($test.BaseName)"
    }
    Write-Output 'OK native tests, ESP8266 objects and IRAM check'
} finally { $env:PATH = $previousPath; Pop-Location }
