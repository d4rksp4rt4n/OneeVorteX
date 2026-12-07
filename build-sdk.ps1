# Builds the patched ReXGlue SDK into ..\tools\rexglue-src\out\install\win-amd64 (used by build.ps1).
# On first run it clones ReXGlue v0.13.1 there and applies patches\*.patch on a local branch.
$ErrorActionPreference = 'Stop'
$src = "$PSScriptRoot\..\tools\rexglue-src"
if (-not (Test-Path $src)) {
  git clone --depth 1 --branch v0.13.1 --recurse-submodules --shallow-submodules https://github.com/rexglue/rexglue-sdk.git $src
  if ($LASTEXITCODE) { exit $LASTEXITCODE }
  git -C $src checkout -b oneevortex/generate-missing-mips
  git -C $src am (Get-ChildItem "$PSScriptRoot\patches\*.patch" | Sort-Object Name | ForEach-Object FullName)
  if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
& 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\Launch-VsDevShell.ps1' -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
Set-Location $src
cmake --preset win-amd64
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build out/build/win-amd64 --target install
exit $LASTEXITCODE
