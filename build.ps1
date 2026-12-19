# Usage: .\build.ps1 [relwithdebinfo|release]
param([string]$Config = 'relwithdebinfo')
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\vsdevshell.ps1"
Set-Location $PSScriptRoot
# Patched SDK built from tools\rexglue-src by build-sdk.ps1, with the patches in patches\.
$sdk = "$PSScriptRoot/../tools/rexglue-src/out/install/win-amd64"
cmake --preset win-amd64 -DCMAKE_PREFIX_PATH="$sdk" -Drexglue_DIR="$sdk/lib/cmake/rexglue" @CMakeArgs `
  -DCMAKE_MAP_IMPORTED_CONFIG_DEBUG=RelWithDebInfo  # the SDK has no Debug build
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build --preset "win-amd64-$Config"
exit $LASTEXITCODE
