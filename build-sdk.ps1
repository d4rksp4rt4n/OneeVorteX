# Builds the patched ReXGlue SDK (Release for its tools, RelWithDebInfo for the game; no Debug) into ..\tools\rexglue-src\out\install\win-amd64 (used by build.ps1).
# On first run it clones ReXGlue v0.13.1 there; it applies the patches\*.patch not applied yet on a local branch.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\vsdevshell.ps1"  # also puts the toolchain's Git on PATH
$src = "$PSScriptRoot\..\tools\rexglue-src"
if (-not (Test-Path $src)) {
  git clone --depth 1 --branch v0.13.1 --recurse-submodules --shallow-submodules https://github.com/rexglue/rexglue-sdk.git $src
  if ($LASTEXITCODE) { exit $LASTEXITCODE }
  git -C $src checkout -b oneevortex/generate-missing-mips
}
# Each patch is one commit on top of v0.13.1, so the patches past that count are new (an older
# setup's SDK gets the ones added since).
$patches = @(Get-ChildItem "$PSScriptRoot\patches\*.patch" | Sort-Object Name | ForEach-Object FullName)
$applied = [int](git -C $src rev-list --count v0.13.1..HEAD)
if ($LASTEXITCODE) { exit $LASTEXITCODE }
if ($applied -lt $patches.Count) {
  git -C $src -c user.name=OneeVorteX -c user.email=setup@oneevortex.invalid am $patches[$applied..($patches.Count - 1)]
  if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
Set-Location $src
cmake --preset win-amd64 @CMakeArgs
if ($LASTEXITCODE) { exit $LASTEXITCODE }
foreach ($config in 'Release', 'RelWithDebInfo') {
  cmake --build out/build/win-amd64 --config $config --target install
  if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
