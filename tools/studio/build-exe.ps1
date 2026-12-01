# Builds dist\PalStudio.exe, the editor as one Windows program that needs no Python, with the
# default packs in dist\Packs, the example pictures in dist\Examples and the guide in
# dist\Guide.md and dist\Guide.pdf. Ship the dist folder.
# Uses its own virtual environment (.venv-build) with requirements-build.txt.
$ErrorActionPreference = 'Stop'
$venv = Join-Path $PSScriptRoot '.venv-build'
$python = Join-Path $venv 'Scripts\python.exe'
if (-not (Test-Path $python)) {
    python -m venv $venv
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
& $python -m pip install -q --disable-pip-version-check -r (Join-Path $PSScriptRoot 'requirements-build.txt')
if ($LASTEXITCODE) { exit $LASTEXITCODE }

Push-Location $PSScriptRoot
try {
    $env:PYTHONPATH = $PSScriptRoot
    & $python -m studio.icon build\palstudio.ico
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    & $python -m PyInstaller --noconfirm --clean --workpath build\pyinstaller --distpath dist palstudio.spec
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    # The default packs go next to the exe. With a Packs folder there, the exe keeps all its files
    # in its own folder. Generating them with the exe itself also checks that it runs.
    New-Item -ItemType Directory -Force dist\Packs | Out-Null
    $gen = Start-Process dist\PalStudio.exe -ArgumentList 'placeholder', '-o', (Resolve-Path dist\Packs) -Wait -PassThru
    if ($gen.ExitCode) { Write-Error "PalStudio.exe placeholder failed ($($gen.ExitCode))"; exit 1 }
    Get-ChildItem dist\Packs -Directory | ForEach-Object { "default pack: $($_.Name)" }
    # Example pictures and the step-by-step guide that uses them.
    $gen = Start-Process dist\PalStudio.exe -ArgumentList 'examples', '-o', (Join-Path (Resolve-Path dist) 'Examples') -Wait -PassThru
    if ($gen.ExitCode) { Write-Error "PalStudio.exe examples failed ($($gen.ExitCode))"; exit 1 }
    $docs = Join-Path $PSScriptRoot '..\..\docs'
    Copy-Item (Join-Path $docs 'make-your-own.md') dist\Guide.md
    Copy-Item (Join-Path $docs 'pack-format.md') dist\pack-format.md
    New-Item -ItemType Directory -Force dist\images | Out-Null
    Copy-Item -Recurse -Force (Join-Path $docs 'images\make-your-own') dist\images\
    & $python -m studio.guide_pdf (Join-Path $docs 'make-your-own.md') dist\Guide.pdf
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    "examples and Guide.md in dist"
    exit 0
} finally {
    Pop-Location
}
