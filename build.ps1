# Usage: .\build.ps1 [debug|release|relwithdebinfo]
param([string]$Config = 'debug')
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\vsdevshell.ps1"
Set-Location $PSScriptRoot
# Patched SDK built from tools\rexglue-src by tools\build-sdk.ps1 (adds gpu.xenos.generate_missing_mips).
$sdk = "$PSScriptRoot/../tools/rexglue-src/out/install/win-amd64"
cmake --preset win-amd64 -DCMAKE_PREFIX_PATH="$sdk" -Drexglue_DIR="$sdk/lib/cmake/rexglue"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build --preset "win-amd64-$Config"
exit $LASTEXITCODE
