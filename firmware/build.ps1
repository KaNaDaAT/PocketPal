# Runs idf.py in this folder with the ESP-IDF environment that eim selected.
# Examples: .\build.ps1 build    .\build.ps1 -p COM5 flash monitor
# Set IDF_ACTIVATE to an activation script to use a different ESP-IDF install.
$activate = $env:IDF_ACTIVATE
if (-not $activate) {
    $eim = Get-Content 'C:\Espressif\tools\eim_idf.json' -Raw | ConvertFrom-Json
    $activate = ($eim.idfInstalled | Where-Object id -eq $eim.idfSelectedId).activationScript
}
. $activate | Out-Null

Push-Location $PSScriptRoot
try {
    idf.py @args
    exit $LASTEXITCODE
} finally {
    Pop-Location
}
