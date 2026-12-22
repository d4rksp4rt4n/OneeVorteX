# Builds the setup and packs the release zip: OneeVorteXSetup.exe with recomplauncher.json beside it
# (RecompLauncher reads it from the top of the zip). Upload the zip to the setup-v<version> release:
# the setup builds the source at that tag when RecompLauncher runs it.
$ErrorActionPreference = 'Stop'
& cmd /c "`"$PSScriptRoot\build.bat`""
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$version = [regex]::Match((Get-Content "$PSScriptRoot\OneeVorteXSetup.cs" -Raw), 'Version = "([0-9.]+)"').Groups[1].Value
$zip = "$PSScriptRoot\OneeVorteXSetup_v$version.zip"
Compress-Archive -Force -DestinationPath $zip -Path "$PSScriptRoot\OneeVorteXSetup.exe", "$PSScriptRoot\..\recomplauncher.json"
Write-Host "Packed $zip"
