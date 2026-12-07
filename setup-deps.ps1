# Downloads the library Spectral Dimension is built with (JUCE), at the exact version it was developed with.
# It is not stored in Git (it is big and can always be fetched again): run this once after
# getting the project on a new PC, then build as described in README.md.

$root = $PSScriptRoot
$deps = @(
    @{ Folder = "JUCE"; Url = "https://github.com/juce-framework/JUCE.git"; Tag = "8.0.17-security" }
)

foreach ($d in $deps) {
    $path = Join-Path $root $d.Folder
    if (Test-Path $path) {
        Write-Host "$($d.Folder) : deja present" -ForegroundColor DarkGray
        continue
    }
    Write-Host "$($d.Folder) : telechargement de $($d.Tag)..." -ForegroundColor Cyan
    git clone --depth 1 --branch $d.Tag $d.Url $path
    if ($LASTEXITCODE -ne 0) { Write-Host "Echec pour $($d.Folder)" -ForegroundColor Red; exit 1 }
}
Write-Host "Bibliotheques pretes." -ForegroundColor Green
