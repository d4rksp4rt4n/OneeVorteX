# Downloads the portable build toolchain into ..\tools\toolchain (about 1.6 GB to download, 2 GB on disk).
# build-sdk.ps1 and build.ps1 use it instead of Visual Studio. It holds LLVM (Clang, lld), CMake, Ninja,
# Python and MinGit, plus the MSVC C++ runtime libraries and Windows SDK, which xwin fetches from Microsoft.
# Those are Microsoft's and come under its license, https://go.microsoft.com/fwlink/?LinkId=2086102:
# pass -AcceptMicrosoftLicense to accept it. No administrator rights are needed.
param([switch]$AcceptMicrosoftLicense)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'  # Invoke-WebRequest is very slow with its progress bar
if (-not $AcceptMicrosoftLicense) {
  Write-Host 'The toolchain includes Microsoft''s C++ runtime libraries and Windows SDK, under the license at'
  Write-Host 'https://go.microsoft.com/fwlink/?LinkId=2086102. Run again with -AcceptMicrosoftLicense to accept it.'
  exit 2
}
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$tc = [IO.Path]::GetFullPath("$PSScriptRoot\..\tools\toolchain")
$dl = "$tc\_dl"
New-Item -ItemType Directory -Force $dl | Out-Null

$llvm = 'clang+llvm-22.1.8-x86_64-pc-windows-msvc'
$files = @(
  @{ Dir = 'llvm';   Url = "https://github.com/llvm/llvm-project/releases/download/llvmorg-22.1.8/$llvm.tar.xz";
     Sha = 'd96c2cc1736f4eb7fa43cb9bbdf56d93551a9ae0a9aadb9c99c3c3b2b712a234' }
  @{ Dir = 'xwin';   Url = 'https://github.com/Jake-Shadle/xwin/releases/download/0.10.0/xwin-0.10.0-x86_64-pc-windows-msvc.tar.gz';
     Sha = '96e83665ef5c1406aabd0be603a8d08e67e604f36fda630b6807ee948a614e26' }
  @{ Dir = 'cmake';  Url = 'https://github.com/Kitware/CMake/releases/download/v4.5.2/cmake-4.5.2-windows-x86_64.zip';
     Sha = '146cb18047db605762c0ac1297fc52236d6d03ac0b866a40bbd680534d96d01d' }
  @{ Dir = 'ninja';  Url = 'https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip';
     Sha = '07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65' }
  @{ Dir = 'git';    Url = 'https://github.com/git-for-windows/git/releases/download/v2.56.1.windows.2/MinGit-2.56.1.2-64-bit.zip';
     Sha = 'e9a9cad9be796c049d2bf709aadb728d85615011675b8e0c67548bda66f30d28' }
  @{ Dir = 'python'; Url = 'https://www.python.org/ftp/python/3.13.5/python-3.13.5-embed-amd64.zip';
     Sha = '7d2650fd9d1b9d002d4a315d5f354247fd6a44f30517c7ef577b08f57a0fb6d9' }
)

# Downloads (or reuses) each archive, checks its SHA-256, and unpacks the zips. Order matters:
# Python unpacks the LLVM archive, which Windows' tar can't (no xz).
foreach ($f in $files | Sort-Object { $_.Dir -eq 'llvm' }) {
  $out = "$tc\$($f.Dir)"
  if (Test-Path "$out\.done") { continue }
  $file = Join-Path $dl ([IO.Path]::GetFileName($f.Url))
  if (-not (Test-Path $file) -or (Get-FileHash $file -Algorithm SHA256).Hash -ne $f.Sha) {
    Write-Host "Downloading $([IO.Path]::GetFileName($f.Url))..."
    Invoke-WebRequest $f.Url -OutFile $file -UseBasicParsing
    if ((Get-FileHash $file -Algorithm SHA256).Hash -ne $f.Sha) { Remove-Item $file; throw "$file doesn't match its SHA-256." }
  }
  if (Test-Path $out) { Remove-Item -Recurse -Force $out }
  New-Item -ItemType Directory $out | Out-Null
  Write-Host "Unpacking $($f.Dir)..."
  if ($file.EndsWith('.zip')) {
    Expand-Archive $file $out
    $only = @(Get-ChildItem $out)  # CMake's zip has one top folder: lift its contents
    if ($only.Count -eq 1 -and $only[0].PSIsContainer) {
      Get-ChildItem $only[0].FullName | Move-Item -Destination $out
      Remove-Item $only[0].FullName
    }
  } elseif ($file.EndsWith('.tar.gz')) {
    & "$env:SystemRoot\System32\tar.exe" -xzf $file -C $out --strip-components=1
    if ($LASTEXITCODE) { throw "Couldn't unpack $file." }
  } else {
    # Only the tools the build runs, and Clang's own headers: the whole archive is several GB.
    $keep = 'clang.exe clang++.exe lld-link.exe llvm-ar.exe llvm-ranlib.exe llvm-rc.exe llvm-mt.exe llvm-nm.exe llvm-objcopy.exe llvm-objdump.exe llvm-readobj.exe'
    & "$tc\python\python.exe" -I -c @"
import sys, tarfile
out, keep = sys.argv[1], set(sys.argv[2].split())
with tarfile.open(sys.argv[3]) as t:
    for m in t:
        p = m.name.split('/', 1)[-1]
        if (p.startswith('bin/') and p[4:] in keep) or p.startswith('lib/clang/'):
            m.name = p
            t.extract(m, out, filter='data')
"@ $out $keep $file
    if ($LASTEXITCODE) { throw "Couldn't unpack $file." }
  }
  New-Item "$out\.done" | Out-Null
}

# The MSVC C++ runtime and Windows SDK, pinned to the versions the port is built with.
if (-not (Test-Path "$tc\msvc\.done")) {
  Write-Host 'Downloading the MSVC runtime libraries and Windows SDK from Microsoft...'
  # Microsoft's server sometimes drops the connection mid-file; the cache keeps finished files, so a rerun resumes.
  foreach ($try in 1..3) {
    if ($try -gt 1) { Write-Host "Connection dropped, retrying ($try of 3)..."; Start-Sleep 5 }
    if (Test-Path "$tc\msvc") { Remove-Item -Recurse -Force "$tc\msvc" }
    & "$tc\xwin\xwin.exe" --accept-license --manifest-version 18 --sdk-version 10.0.26100 --crt-version 14.52 `
      --cache-dir "$dl\xwin" --http-retry 3 -L warn splat --disable-symlinks --use-winsysroot-style --output "$tc\msvc"
    if (-not $LASTEXITCODE) { break }
  }
  if ($LASTEXITCODE) { throw 'xwin failed.' }
  Remove-Item -Recurse -Force "$dl\xwin"
  New-Item "$tc\msvc\.done" | Out-Null
}
Remove-Item -Recurse -Force $dl -ErrorAction SilentlyContinue
Write-Host "Toolchain ready in $tc."
