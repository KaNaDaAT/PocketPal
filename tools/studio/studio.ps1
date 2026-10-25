# Runs Pal Studio in its own virtual environment, creating it on first use and updating it when
# requirements.txt changes.
# Example: .\tools\studio\studio.ps1 placeholder --deploy
$venv = Join-Path $PSScriptRoot '.venv'
$python = Join-Path $venv 'Scripts\python.exe'
$requirements = Join-Path $PSScriptRoot 'requirements.txt'
$stamp = Join-Path $venv 'requirements.txt'
if (-not (Test-Path $python)) {
    python -m venv $venv
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
if (-not (Test-Path $stamp) -or (Get-FileHash $stamp).Hash -ne (Get-FileHash $requirements).Hash) {
    & $python -m pip install -q --disable-pip-version-check -r $requirements
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    Copy-Item $requirements $stamp
}
$env:PYTHONPATH = $PSScriptRoot
& $python -m studio @args
exit $LASTEXITCODE
