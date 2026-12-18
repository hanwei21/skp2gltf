@echo off
setlocal EnableExtensions
rem Assembles dist\skp2gltf-win64\ (portable folder) and dist\skp2gltf-win64.zip.
rem Requires build\skp2gltf.exe from build.cmd.

set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "DISTROOT=%ROOT%\dist"
set "DIST=%DISTROOT%\skp2gltf-win64"
set "ZIP=%DISTROOT%\skp2gltf-win64.zip"

if not exist "%ROOT%\build\skp2gltf.exe" (
  echo [skp2gltf] ERROR: build\skp2gltf.exe missing, run build.cmd first.
  exit /b 1
)
if not exist "%DIST%" mkdir "%DIST%"
copy /y "%ROOT%\build\skp2gltf.exe" "%DIST%\" >nul || exit /b 1
copy /y "%ROOT%\third_party\sketchup-sdk\lib\SketchUpAPI.dll" "%DIST%\" >nul || exit /b 1
copy /y "%ROOT%\third_party\sketchup-sdk\lib\SketchUpCommonPreferences.dll" "%DIST%\" >nul || exit /b 1
copy /y "%ROOT%\packaging\drag_convert.cmd" "%DIST%\" >nul || exit /b 1
copy /y "%ROOT%\packaging\README.txt" "%DIST%\" >nul || exit /b 1

rem VC runtime DLLs required by SketchUpAPI.dll; ship app-local so no VC redist is needed.
set "CRT_FILES=msvcp140.dll msvcp140_codecvt_ids.dll vcruntime140.dll vcruntime140_1.dll"
if defined VCToolsRedistDir (
  for %%f in (%CRT_FILES%) do (
    if exist "%VCToolsRedistDir%x64\Microsoft.VC*.CRT\%%f" copy /y "%VCToolsRedistDir%x64\Microsoft.VC*.CRT\%%f" "%DIST%\" >nul
  )
)
for %%f in (%CRT_FILES%) do (
  if not exist "%DIST%\%%f" (
    if exist "%SystemRoot%\System32\%%f" (
      copy /y "%SystemRoot%\System32\%%f" "%DIST%\" >nul
    ) else (
      echo [skp2gltf] WARNING: missing runtime DLL %%f
    )
  )
)

if exist "%ZIP%" del /f /q "%ZIP%"
powershell -NoProfile -ExecutionPolicy Bypass -Command "Compress-Archive -Path '%DIST%' -DestinationPath '%ZIP%' -Force"
if errorlevel 1 (
  echo [skp2gltf] ERROR: failed to create zip
  exit /b 1
)
echo [skp2gltf] dist ok: %DIST%
echo [skp2gltf] zip  ok: %ZIP%
exit /b 0
