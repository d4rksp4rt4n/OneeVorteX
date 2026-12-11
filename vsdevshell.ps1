# Enters the x64 developer environment of a Visual Studio 2026 (or newer) install that has the C++
# tools, Clang, CMake and a Windows SDK: Community, Professional, Enterprise or Build Tools.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { throw 'Visual Studio is not installed (no vswhere.exe).' }
$vs = & $vswhere -latest -products * -version '[18.0,' -property installationPath -requires `
  Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.Llvm.Clang `
  Microsoft.VisualStudio.Component.VC.CMake.Project
if (-not $vs) { throw 'No Visual Studio 2026 with the C++ tools, Clang and CMake found.' }
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
