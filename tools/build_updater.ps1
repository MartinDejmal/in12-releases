$ErrorActionPreference = 'Stop'
Push-Location "$PSScriptRoot/.."
try {
    [IO.Directory]::CreateDirectory("$PWD/build") | Out-Null
    $fx = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319"
    & "$fx/csc.exe" /nologo /optimize /codepage:65001 /r:System.Web.Extensions.dll /r:System.Windows.Forms.dll /out:build\IN12-Update.exe tools\Updater.cs
    if ($LASTEXITCODE) {throw 'Build failed'}
} finally { Pop-Location }
