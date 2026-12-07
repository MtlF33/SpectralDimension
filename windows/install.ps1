# Copies the built "Spectral Dimension.vst3" into the standard Windows VST3 folder (quick install while developing;
# the real installer is SpectralDimension.iss). That folder needs administrator rights, so the script relaunches
# itself elevated if needed. Everything is logged to %TEMP%\spectraldimension-install.log; on error the window stays open.

$bundle = "Spectral Dimension.vst3"
$source = Join-Path $PSScriptRoot "..\build\SpectralDimension_artefacts\Release\VST3\$bundle"
$target = "C:\Program Files\Common Files\VST3"
$log    = Join-Path $env:TEMP "spectraldimension-install.log"

if (-not (Test-Path $source)) {
    Write-Host "Plugin introuvable : compile d'abord (voir README.md)." -ForegroundColor Red
    exit 1
}

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
    Start-Process powershell -Verb RunAs -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    exit 0
}

Start-Transcript -Path $log -Force | Out-Null
$ok = $true
try {
    $existing = Join-Path $target $bundle
    if (Test-Path $existing) {
        Remove-Item -Recurse -Force $existing -ErrorAction Stop
    }
    Copy-Item -Recurse -Force $source $target -ErrorAction Stop
    Write-Host "Spectral Dimension installe dans $target" -ForegroundColor Green
}
catch {
    $ok = $false
    Write-Host "ERREUR : $($_.Exception.Message)" -ForegroundColor Red
    Write-Host "(FL Studio a peut-etre Spectral Dimension charge sur une piste : ferme FL et relance.)" -ForegroundColor Yellow
}
Stop-Transcript | Out-Null

if ($ok) { Start-Sleep -Seconds 2 } else { Read-Host "Appuie sur Entree pour fermer" }
