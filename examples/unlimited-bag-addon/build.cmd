@echo off
setlocal
set "ADDON_ROOT=%~dp0"
if not defined KEROSENE_SDK if exist "%ADDON_ROOT%..\..\include\kerosene_addon.h" set "KEROSENE_SDK=%ADDON_ROOT%..\.."
if not defined KEROSENE_SDK set "KEROSENE_SDK=%ADDON_ROOT%..\Kerosene"
if not exist "%KEROSENE_SDK%\include\kerosene_addon.h" goto missing_sdk
if not exist "%KEROSENE_SDK%\sdk\vicehook\ViceHook.def" goto missing_sdk
if not exist "%ADDON_ROOT%build" mkdir "%ADDON_ROOT%build"

if /I "%VSCMD_ARG_TGT_ARCH%"=="x64" goto compiler_ready
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto missing_compiler
set "VS_ROOT="
"%VSWHERE%" -all -prerelease -products * -property installationPath > "%ADDON_ROOT%build\vs-install.txt"
set /p VS_ROOT=<"%ADDON_ROOT%build\vs-install.txt"
del "%ADDON_ROOT%build\vs-install.txt"
if not defined VS_ROOT goto missing_compiler
if not exist "%VS_ROOT%\VC\Auxiliary\Build\vcvars64.bat" goto missing_compiler
call "%VS_ROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto missing_compiler

:compiler_ready
pushd "%ADDON_ROOT%build"
if /I "%~1"=="test" goto test
lib.exe /NOLOGO /MACHINE:X64 /DEF:"%KEROSENE_SDK%\sdk\vicehook\ViceHook.def" /OUT:ViceHook.lib || goto failed
cl.exe /nologo /std:c++17 /W4 /WX /O2 /EHsc /MT /LD /I"%KEROSENE_SDK%\include" /I"%KEROSENE_SDK%\sdk\vicehook\inc" "%ADDON_ROOT%unlimited_bag.cpp" ViceHook.lib /Fe:OneLootBag.asi /link /NOLOGO /MACHINE:X64 || goto failed
popd
echo Built OneLootBag.asi
exit /b 0

:test
cl.exe /nologo /std:c++17 /W4 /WX /EHsc /MT /I"%KEROSENE_SDK%\include" /I"%KEROSENE_SDK%\sdk\vicehook\inc" "%ADDON_ROOT%test_capacity.cpp" /Fe:OneLootBagTest.exe /link /NOLOGO /MACHINE:X64 || goto failed
OneLootBagTest.exe || goto failed
popd
exit /b 0

:failed
popd
exit /b 1

:missing_compiler
echo The Visual Studio x64 C++ tools were not found.
exit /b 1

:missing_sdk
echo Put this folder beside the Kerosene source checkout, or set KEROSENE_SDK to that checkout.
exit /b 1
