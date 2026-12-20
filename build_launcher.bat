@echo off
rem Builds launcher\KeroseneLauncher.cs into build\Kerosene-Launcher.exe with the C# compiler Windows ships with
rem (.NET Framework 4, present on every Windows 10 and 11): no SDK, nothing to install.
setlocal
cd /d "%~dp0"
if not exist build mkdir build
set "CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
if not exist "%CSC%" set "CSC=%WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe"
"%CSC%" /nologo /target:winexe /optimize+ /codepage:65001 /win32icon:launcher\kerosene.ico /out:build\Kerosene-Launcher.exe /r:System.dll /r:System.Core.dll /r:System.Web.Extensions.dll /r:System.Drawing.dll /r:System.Windows.Forms.dll /r:System.IO.Compression.dll /r:System.IO.Compression.FileSystem.dll launcher\KeroseneLauncher.cs
if errorlevel 1 (echo Launcher build failed & exit /b 1)
echo Built build\Kerosene-Launcher.exe
