# Windows, PowerShell 7. Offline with respect to the clock. No device address or upload.
param([Parameter(Mandatory)][string]$Archive)
$ErrorActionPreference = 'Stop'
$zip = (Resolve-Path -LiteralPath $Archive).Path
$pio = (Get-Command pio -ErrorAction SilentlyContinue | Select-Object -First 1).Source
if (!$pio) { $pio = "$HOME/.platformio/penv/Scripts/pio.exe" }
if (!(Test-Path -LiteralPath $pio)) { throw 'PlatformIO Core nebylo nalezeno.' }
if (!(Test-Path "$HOME/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")) {
    throw 'Chybí platformio/toolchain-gccmingw32. Postup je v docs/upgrade-sv12.md.'
}
Push-Location "$PSScriptRoot/.."
try {
    & $pio run -e in12-lab -e in12-trial
    if ($LASTEXITCODE) { throw 'Sestavení firmware selhalo.' }
    $expected='382104874800f7a2d9035fa532d6b321c21f0792f2533a5838516666bced6410'
    if ((Get-FileHash .pio/build/in12-lab/firmware.bin).Hash -ne $expected) {
        throw 'Výsledek neodpovídá referenčnímu BIN 2.0.3. Zkontrolujte verze nástrojů a konce řádků webu.'
    }
    ./test.ps1
    py -B -X utf8 tools/prepare_local.py $zip
    if ($LASTEXITCODE) { throw 'Kontrola původního archivu nebo BIN selhala.' }
    ./tools/test_trial.ps1
    py -B -X utf8 tests/transition_loopback.py
    if ($LASTEXITCODE) { throw 'Místní zkouška přenosu selhala.' }
    py -B -X utf8 -c "import sys; sys.path.insert(0,'tools'); import build_trial; build_trial.verified_transition()"
    if ($LASTEXITCODE) { throw 'Opakovaná kontrola obrazu selhala.' }
    Write-Output 'Příprava dokončena. Hodiny nebyly kontaktovány. Pokračujte podle docs/upgrade-sv12.md.'
} finally { Pop-Location }
