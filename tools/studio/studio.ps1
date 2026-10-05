# Runs Pal Studio in its own virtual environment, creating it on first use.
# Example: .\tools\studio\studio.ps1 placeholder --deploy
$venv = Join-Path $PSScriptRoot '.venv'
$python = Join-Path $venv 'Scripts\python.exe'
if (-not (Test-Path $python)) {
    python -m venv $venv
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    & $python -m pip install -q --disable-pip-version-check -r (Join-Path $PSScriptRoot 'requirements.txt')
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
$env:PYTHONPATH = $PSScriptRoot
& $python -m studio @args
exit $LASTEXITCODE
