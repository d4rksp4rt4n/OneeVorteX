# Sets up the build environment. It uses the portable toolchain from get-toolchain.ps1 in
# ..\tools\toolchain when it's there, otherwise a Visual Studio 2026 (or newer) install that has the C++
# tools, Clang, CMake and a Windows SDK: Community, Professional, Enterprise or Build Tools.
# $CMakeArgs holds extra options for `cmake --preset`.
$tc = [IO.Path]::GetFullPath("$PSScriptRoot\..\tools\toolchain")
if (Test-Path "$tc\msvc\.done") {
  # Only the toolchain and Windows on PATH, and INCLUDE and LIB set, so nothing from a Visual Studio
  # install or another Python is picked up.
  $vc = "$tc\msvc\VC\Tools\MSVC\14.52"
  $sdk = "$tc\msvc\Windows Kits\10"
  $env:PATH = "$tc\llvm\bin;$tc\cmake\bin;$tc\ninja;$tc\python;$tc\git\cmd;$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\WindowsPowerShell\v1.0"
  $env:INCLUDE = "$vc\include;" + (('ucrt', 'shared', 'um', 'winrt' | ForEach-Object { "$sdk\Include\10.0.26100\$_" }) -join ';')
  $env:LIB = "$vc\lib\x86_64;$sdk\Lib\10.0.26100\ucrt\x86_64;$sdk\Lib\10.0.26100\um\x86_64"
  $CMakeArgs = @('-DCMAKE_LINKER_TYPE=LLD', '-DCMAKE_RC_COMPILER=llvm-rc', '-DCMAKE_MT=llvm-mt',
                 '-DCMAKE_TRY_COMPILE_CONFIGURATION=RelWithDebInfo',  # no debug CRT libraries
                 "-DPYTHON_EXECUTABLE=$tc\python\python.exe".Replace('\', '/'))
  return
}
$CMakeArgs = @()
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { throw 'No build tools: run get-toolchain.ps1, or install Visual Studio 2026.' }
$vs = & $vswhere -latest -products * -version '[18.0,' -property installationPath -requires `
  Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.Llvm.Clang `
  Microsoft.VisualStudio.Component.VC.CMake.Project
if (-not $vs) { throw 'No build tools: run get-toolchain.ps1, or install Visual Studio 2026 with the C++ tools, Clang and CMake.' }
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
