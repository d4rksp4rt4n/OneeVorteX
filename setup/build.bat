@echo off
rem Builds OneeVorteXSetup.exe with the .NET Framework 4 C# compiler that ships with Windows.
setlocal
set FW=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319
if not exist "%FW%\csc.exe" set FW=%WINDIR%\Microsoft.NET\Framework\v4.0.30319
"%FW%\csc.exe" /nologo /codepage:65001 /target:winexe /optimize+ /out:"%~dp0OneeVorteXSetup.exe" /win32icon:"%~dp0art\icon.ico" /win32manifest:"%~dp0app.manifest" ^
  /resource:"%~dp0art\banner.jpg",banner.jpg /resource:"%~dp0..\get-toolchain.ps1",get-toolchain.ps1 /resource:"%~dp0art\logo.png",logo.png ^
  /resource:"%~dp0SetupWindow.xaml",SetupWindow.xaml ^
  /lib:"%FW%\WPF" /r:PresentationFramework.dll /r:PresentationCore.dll /r:WindowsBase.dll /r:System.Xaml.dll /r:System.dll /r:System.Core.dll ^
  "%~dp0OneeVorteXSetup.cs" "%~dp0SetupWindow.cs" "%~dp0SetupControls.cs"
