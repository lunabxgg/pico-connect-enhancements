param([string]$Compiler = 'g++.exe')
$ErrorActionPreference = 'Stop'
foreach($module in @('hand','sdk')) {
    & (Join-Path $PSScriptRoot ($module+'\Build.ps1')) -Compiler $Compiler
    if($LASTEXITCODE -ne 0){throw ('Build failed: '+$module)}
}
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'hand\driver_pico.dll') -Destination (Join-Path $PSScriptRoot 'app\hand-module.dll') -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'sdk\ps_pico_connect_external_sdk.dll') -Destination (Join-Path $PSScriptRoot 'app\desktop-module.dll') -Force
& (Join-Path $PSScriptRoot 'app\Build.ps1')
if($LASTEXITCODE -ne 0){throw 'Application build failed'}
Write-Host ('Built: '+(Join-Path $PSScriptRoot 'app\build\PicoEnhancements.exe'))
