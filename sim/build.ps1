# Builds the simulator with MSYS2 UCRT64 (gcc, SDL2, CMake, Ninja).
# Set MSYS2_ROOT if MSYS2 is not installed in C:\msys64.
# Extra arguments go to the simulator, for example: .\build.ps1 -Run --snapshot out.png
param([switch]$Run, [Parameter(ValueFromRemainingArguments)]$SimArgs)

$msys = if ($env:MSYS2_ROOT) { $env:MSYS2_ROOT } else { 'C:\msys64' }
$env:PATH = "$msys\ucrt64\bin;$env:PATH"
$build = Join-Path $PSScriptRoot 'build'

cmake -S $PSScriptRoot -B $build -G Ninja -DCMAKE_BUILD_TYPE=Debug
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build $build
if ($LASTEXITCODE) { exit $LASTEXITCODE }

if ($Run) {
    & (Join-Path $build 'pocketpal_sim.exe') @SimArgs
    exit $LASTEXITCODE
}
