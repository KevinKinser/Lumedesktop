@echo off
REM Local build of the integrated source. Requires the toolchain from BUILDING.md:
REM   VS 2022 Build Tools (MSVC 14.44, x86+x64), Windows SDK 10.0.26100.0,
REM   CMake >= 3.25, Ninja, Inno Setup 6, innounp, Node 24.15.0.
REM Run from "x64 Native Tools Command Prompt for VS 2022" or adjust VCVARS below.
setlocal
chcp 65001 >nul
set "ROOT=%~dp0.."
if "%VCVARS%"=="" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if exist "%VCVARS%" call "%VCVARS%"

cd /d "%ROOT%\lume-src\native-rebuild" || exit /b 1
cmake --preset windows-release || exit /b 1
cmake --build --preset windows-release || exit /b 1

echo.
echo [OK] Binaries in build-artifacts\native-rebuild\release\
echo      Overwrite these into an existing Lume 1.1.6 install to use the PR fixes.
echo      For a real Setup.exe run scripts\package-local.cmd instead.
endlocal
