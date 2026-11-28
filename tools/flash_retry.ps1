# Retry `make flash` (pyOCD, no chip erase) for a short while, at a slow SWD clock that tolerates
# a poor contact. Shows every attempt live.   .\tools\flash_retry.ps1 [seconds] [swd_hz]
param([int]$Seconds = 30, [int]$Hz = 240000)
Set-Location (Split-Path $PSScriptRoot -Parent)
# The MindMotion pack is passed explicitly: some shells (e.g. the desktop app's terminal) don't see
# pyOCD's installed-pack cache. Copy it once from %LOCALAPPDATA%\cmsis-pack-manager if missing.
if (-not (Test-Path build/MM32F103x8xB_DFP.pack)) {
    Write-Host "build/MM32F103x8xB_DFP.pack missing (copy MindMotion MM32F103x8xB_DFP 1.4.8.pack there)" -ForegroundColor Red; exit 2
}
$end = (Get-Date).AddSeconds($Seconds)
$n = 0
while ((Get-Date) -lt $end) {
    $n++
    Write-Host "=== attempt $n ($([int]($end - (Get-Date)).TotalSeconds) s left) ===" -ForegroundColor Cyan
    python -m pyocd cmd -t mm32f103rbt -f $Hz --pack build/MM32F103x8xB_DFP.pack -x tools/pyocd_flash.txt
    if ($LASTEXITCODE -eq 0) { Write-Host "FLASHED OK after $n attempt(s)" -ForegroundColor Green; exit 0 }
}
Write-Host "not flashed after $n attempt(s)" -ForegroundColor Red
exit 1
