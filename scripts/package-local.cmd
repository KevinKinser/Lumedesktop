@echo off
REM Build the full Inno Setup installer from the integrated source.
REM Prerequisites: build-local.cmd toolchain + Inno Setup 6 + innounp + Node 24.15.0 on PATH
REM + the pinned wallpaper runtime (mpv.exe / d3dcompiler_43.dll) extracted from the
REM official 1.1.6 installer into build-artifacts\native-rebuild\wallpaper-runtime\.
setlocal
chcp 65001 >nul
set "ROOT=%~dp0.."
set "VCVARS=%VCVARS%"
if "%VCVARS%"=="" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if exist "%VCVARS%" call "%VCVARS%"
if "%LUME_ISCC%"=="" set "LUME_ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"

cd /d "%ROOT%\lume-src\native-rebuild" || exit /b 1
if not exist "%ROOT%\installer-out" mkdir "%ROOT%\installer-out"
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\scripts\package-original-pages.ps1 ^
  -IncludeWallpaperValidationRuntime -WallpaperValidationOnly -VerificationMode Quick ^
  -AllowDirtySource -OutputDirectory "%ROOT%\installer-out" || exit /b 1

echo.
echo [OK] Installer: %ROOT%\installer-out\LumeSetup-1.1.6.exe
echo      NOTE: unsigned. SmartScreen will warn. Rename before redistributing (AGPL trademark clause).
endlocal
