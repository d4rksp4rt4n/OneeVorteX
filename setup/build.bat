@echo off
rem Builds OneeVorteXSetup.exe with the .NET Framework 4 C# compiler that ships with Windows.
setlocal
set CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe
if not exist "%CSC%" set CSC=%WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe
"%CSC%" /nologo /codepage:65001 /target:winexe /optimize+ /out:"%~dp0OneeVorteXSetup.exe" /win32icon:"%~dp0art\icon.ico" /win32manifest:"%~dp0app.manifest" ^
  /resource:"%~dp0art\banner.jpg",banner.jpg /resource:"%~dp0..\get-toolchain.ps1",get-toolchain.ps1 /resource:"%~dp0art\logo.png",logo.png ^
  /r:System.dll /r:System.Core.dll /r:System.Drawing.dll /r:System.Windows.Forms.dll ^
  "%~dp0OneeVorteXSetup.cs"
