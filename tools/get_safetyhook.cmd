@echo off
rem Extract only the pinned SafetyHook source archive. Place the zip in build\ for offline builds.
setlocal EnableExtensions
cd /d "%~dp0.."
if not exist build mkdir build
set "ARCHIVE=build\safetyhook-amalgamated-zydis.zip"
set "SH_BUILD=build\safetyhook-0.7.0"
set "SH_URL=https://github.com/cursey/safetyhook/releases/download/v0.7.0/safetyhook-amalgamated-zydis.zip"
set "SH_HASH=505d4c07ec1c5b94a17f3906ca86afbe1264e738d8becaa244866694c6200c2c"
powershell.exe -NoProfile -NonInteractive -Command ^
  "$ErrorActionPreference='Stop'; $zip=$env:ARCHIVE; $sha=$env:SH_HASH;" ^
  "if (!(Test-Path -LiteralPath $zip)) {" ^
  "  $tmp=$zip+'.'+[guid]::NewGuid().ToString('N');" ^
  "  try { Invoke-WebRequest -UseBasicParsing -Uri $env:SH_URL -OutFile $tmp;" ^
  "    if ((Get-FileHash -LiteralPath $tmp -Algorithm SHA256).Hash -ne $sha) { throw 'SafetyHook archive hash mismatch' };" ^
  "    Move-Item -LiteralPath $tmp -Destination $zip" ^
  "  } finally { if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp } }" ^
  "}; if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne $sha) { throw 'Cached SafetyHook archive hash mismatch' };" ^
  "Expand-Archive -LiteralPath $zip -DestinationPath $env:SH_BUILD -Force"
if errorlevel 1 (
  echo Cannot prepare SafetyHook 0.7.0. Check %ARCHIVE% against %SH_URL%.
  exit /b 1
)
exit /b 0
